// 层：数据
#include "areamodelpath.h"
#include "areasource_delta_internal.h"
#include "areawellprojection.h"
#include "../domain/projectclassifier.h"
#include "../domain/shaequals.h"
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMutex>
#include <QMutexLocker>
#include <cmath>

namespace paleo::area_projection {
std::shared_ptr<Cache> cacheFor(DataCatalog &catalog,const QString &generation,AreaSourceProjectionStats *stats) {
  static QMutex mutex;
  static QHash<DataCatalog*,std::shared_ptr<Cache>> caches;
  QMutexLocker lock(&mutex);
  for(auto it=caches.begin();it!=caches.end();) {if(!it.value()->owner)it=caches.erase(it);else ++it;}
  auto &entry=caches[&catalog];
  if(entry && entry->owner==&catalog && entry->generation==generation && entry->path==catalog.projectDir() && entry->mutationSequence==catalog.mutationSeq())return entry;
  entry=std::make_shared<Cache>();entry->owner=&catalog;entry->generation=generation;entry->path=catalog.projectDir();
  for(const auto &version:catalog.versions()) {
    const auto id=version.extra.value("areaModelSourceId").toLongLong();
    if(id>0 && version.stage==QLatin1String("RAW") && version.extra.value("areaModelGeneration").toString()==generation)entry->sources.insert(id,version.id);
  }
  for(const auto &entity:catalog.storedEntities()) {
    const auto entityGeneration=entity.extra.value("areaModelGeneration").toString();
    const bool currentGeneration=entityGeneration==generation;
    if(entity.entityType==QLatin1String("well")) {
      // Independent well registration may create the card before journal replay.
      const auto wellId=entity.extra.value("areaModelWellId").toLongLong();
      if(wellId>0 && (currentGeneration || (entityGeneration.isEmpty() && !entry->wells.contains(wellId))))
        entry->wells.insert(wellId,entity.id);
    }
    if(currentGeneration && entity.entityType==QLatin1String("seismic_survey"))
      entry->surveys.insert(entity.extra.value("areaModelVolumeId").toLongLong(),entity.id);
  }
  entry->mutationSequence=catalog.mutationSeq();if(stats)++stats->cacheBuilds;
  return entry;
}
namespace {
QString text(const std::string &value){return QString::fromUtf8(value);}
qint64 id(const QJsonValue &value) {bool ok=false;if(!value.isString())return -1;const auto result=value.toString().toLongLong(&ok);return ok?result:-1;}
QString role(const QString &kind) {
  static const QHash<QString,QString> roles{{"curves","well_log"},{"intervals","tops"},{"time_depth","time_depth"},
    {"trajectories","trajectory"},{"core_photos","core"},{"samples","lab_analysis"},{"attachments","reference"},{"markers","interpretation"}};
  return roles.value(kind);
}
ProjectClassification classification(const QJsonObject &source,const QJsonArray &objects) {
  QSet<QString> kinds;for(const auto &object:objects)kinds.insert(object.toObject().value("kind").toString());
  auto result=classifyProjectPath(source.value("path").toString());
  for(const auto &pair:QVector<QPair<QString,QString>>{{"volumes","seismic"},{"horizons","horizon"},{"curves","well_log"},
      {"intervals","well_stratification"},{"time_depth","time_depth"},{"trajectories","well_deviation"},{"core_photos","image_reference"}})
    if(kinds.contains(pair.first)){result.type=pair.second;break;}
  if(result.format.isEmpty())result.format=QFileInfo(source.value("path").toString()).suffix().toLower();
  return result;
}
QVariantMap itemFacts(const paleo::data::ModelChangeItem &item,qint64 sequence=-1) {
  QVariantMap context{{QStringLiteral("itemKind"),text(item.kind)},
      {QStringLiteral("objectId"),qlonglong(item.objectId)},{QStringLiteral("sourceId"),qlonglong(item.sourceId)}};
  if(sequence>=0)context.insert(QStringLiteral("sequence"),sequence);
  return context;
}
paleo::VoidResult invalid(const QString &message,const QString &operation,QVariantMap context={}) {
  return projectionError(QStringLiteral("area_projection_invalid_argument"),message,operation,std::move(context));
}
paleo::VoidResult ensureWell(DataCatalog &catalog,Cache &cache,qint64 modelId,const QString &name) {
  if(modelId<=0)return invalid(QStringLiteral("日志井标识无效"),QStringLiteral("applyItem"));
  if(cache.wells.contains(modelId))return ok();
  CatalogEntity entity;entity.id=catalog.nextEntityId("well");entity.entityType="well";entity.name=name;
  entity.kb=qQNaN();entity.td=qQNaN();entity.hasSurface=false;entity.coordinateStatus="missing";
  entity.extra={{"areaModelWellId",modelId},{"areaModelGeneration",cache.generation}};
  const auto write=catalog.addEntityResult(entity);
  if(!write)return write;
  cache.wells.insert(modelId,entity.id);return ok();
}
paleo::VoidResult addLink(DataCatalog &catalog,const CatalogVersion &version,const QString &entityId,const QString &roleName) {
  if(entityId.isEmpty() || roleName.isEmpty())return ok();
  bool primary=true;int ordinal=-1;
  for(const auto &link:catalog.linksForEntity(entityId)) {
    if(link.assetId==version.assetId && link.role==roleName && !link.unresolved)return ok();
    if(link.role==roleName){primary=primary && !(link.isPrimary && !link.unresolved);ordinal=qMax(ordinal,link.ordinal);}
  }
  EntityAssetLink link;link.entityId=entityId;link.entityType=catalog.storedEntityById(entityId).entityType;
  link.assetId=version.assetId;link.role=roleName;link.isPrimary=primary;link.ordinal=ordinal+1;
  return catalog.addLinkResult(link);
}
paleo::VoidResult applyWell(DataCatalog &catalog,Cache &cache,const QJsonObject &image,bool deleted) {
  const auto modelId=id(image.value("id"));
  if(modelId<=0)return invalid(QStringLiteral("井日志缺少精确标识"),QStringLiteral("applyItem"));
  if(deleted) {
    if(!cache.wells.contains(modelId))return ok();
    auto entity=catalog.storedEntityById(cache.wells.value(modelId));entity.extra["areaModelWellActive"]=false;
    return catalog.updateEntityResult(entity);
  }
  const auto value=image.value("value").toObject();
  if(const auto ensured=ensureWell(catalog,cache,modelId,value.value("name").toString());!ensured)return ensured;
  CatalogEntity model;
  model.name=value.value("name").toString();
  model.hasSurface=value.value("x").isDouble() && value.value("y").isDouble();
  model.surfaceX=value.value("x").toDouble();model.surfaceY=value.value("y").toDouble();
  model.coordinateStatus=model.hasSurface?"untransformed":"missing";
  model.td=value.value("totalDepth").toDouble(qQNaN());
  model.extra={{"areaModelGeneration",cache.generation},{"areaModelWellActive",true},
      {"wellCoordinatesCrs",value.value("crs").toString()},{"wellCoordinateUnit",value.value("unit").toString()},
      {"wellType",value.value("wellType").toString()},{"fieldName",value.value("fieldName").toString()},
      {"wellRemark",value.value("remark").toString()}};
  return catalog.updateEntityResult(overlayAreaWell(catalog.storedEntityById(cache.wells.value(modelId)),model));
}
paleo::VoidResult ensureSurvey(DataCatalog &catalog,Cache &cache,const QJsonObject &row,const QString &operation) {
  const auto modelId=id(row.value("id"));
  if(modelId<=0)return invalid(QStringLiteral("测区日志标识无效"),operation);
  auto entity=catalog.storedEntityById(cache.surveys.value(modelId));const bool exists=!entity.id.isEmpty();
  if(!exists){entity.id=catalog.nextEntityId("survey");entity.entityType="seismic_survey";}
  entity.name=row.value("name").toString();entity.extra["areaModelVolumeId"]=modelId;entity.extra["areaModelGeneration"]=cache.generation;
  const auto geometry=QJsonDocument::fromJson(row.value("geometry").toString().toUtf8()).object();
  const auto sampling=QJsonDocument::fromJson(row.value("sampling").toString().toUtf8()).object();
  entity.inlineMin=geometry.value("inlineMin").toDouble();entity.inlineMax=geometry.value("inlineMax").toDouble();
  entity.xlineMin=geometry.value("crosslineMin").toDouble();entity.xlineMax=geometry.value("crosslineMax").toDouble();
  const auto samplingNumber=[&](const char *key){const auto value=sampling.value(QLatin1String(key));return value.isDouble()?value.toDouble():qQNaN();};
  const auto axis=assignSurveyTimeAxis(sampling.value("timeUnit").toString(),samplingNumber("sampleInterval"),
      samplingNumber("firstTime"),&entity.sampleIntervalUs,&entity.startTimeMs);
  if(!axis)return axis;
  entity.extra["areaModelGeometry"]=geometry.toVariantMap();entity.extra["areaModelSampling"]=sampling.toVariantMap();
  const auto write=exists?catalog.updateEntityResult(entity):catalog.addEntityResult(entity);
  if(!write)return write;
  cache.surveys.insert(modelId,entity.id);return ok();
}
paleo::VoidResult applySource(DataCatalog &catalog,Cache &cache,const paleo::data::ModelChangeItem &item,const QJsonObject &image,qint64 sequence) {
  const auto source=image.value("source").toObject();const auto modelId=item.sourceId>0?item.sourceId:item.objectId;
  if(modelId<=0 || (!item.deleted && id(source.value("id"))!=modelId))
    return invalid(QStringLiteral("来源日志身份不符"),QStringLiteral("applyItem"),itemFacts(item,sequence));
  auto previous=catalog.versionById(cache.sources.value(modelId));
  const bool active=!item.deleted && source.value("active").isBool() && source.value("active").toBool() &&
      source.value("status").toString()!=QLatin1String("failed") && source.value("status").toString()!=QLatin1String("ignored");
  QVariantMap observation{{"active",active},{"sequence",QString::number(sequence)},{"status",source.value("status").toString()},
      {"message",source.value("message").toString().left(4096)}};
  if(!active) {
    if(previous.id.isEmpty())return ok();
    if(const auto write=catalog.updateVersionExtraResult(previous.id,"areaModelObservation",observation);!write)return write;
    if(catalog.currentVersion(previous.assetId).id!=previous.id)return ok();
    return catalog.reviewAssetLinks(previous.assetId);
  }
  for(const auto &key:{"wells","objects","volumes","horizons"})
    if(!image.value(key).isArray())
      return invalid(QStringLiteral("来源日志缺少完整元数据集合"),QStringLiteral("applyItem"),itemFacts(item,sequence));
  const auto path=source.value("path").toString(),sha=source.value("sha256").toString();
  auto stored=source.value("storedPath").toString();if(stored.isEmpty())stored=path;
  const auto root=paleo::catalog::areaModelAbsolutePath(catalog.projectDir());
  if(!QFileInfo(stored).isAbsolute())stored=QDir(root).absoluteFilePath(stored);
  CatalogVersion version=previous;
  const bool replacement=previous.id.isEmpty() ||
      !(paleo::domain::shaEquals(previous.sha256,sha) || (previous.sha256.isEmpty() && sha.isEmpty())) ||
      QDir::cleanPath(previous.path)!=QDir::cleanPath(stored);
  if(replacement) {
    auto kinds=image.value("objects").toArray();
    for(const auto &kind:{"volumes","horizons"})if(!image.value(kind).toArray().isEmpty())kinds.append(QJsonObject{{"kind",kind}});
    const auto cls=classification(source,kinds);CatalogAsset asset;
    asset.id=previous.id.isEmpty()?catalog.nextAssetId():previous.assetId;asset.type=cls.type;asset.format=cls.format;asset.displayName=QFileInfo(path).fileName();
    if(previous.id.isEmpty()) {
      const auto write=catalog.addAssetResult(asset);
      if(!write)return write;
    }
    version={};version.id=catalog.nextVersionId();version.assetId=asset.id;version.stage="RAW";version.managed=false;
    version.path=QDir::cleanPath(stored);version.sourceUri=path;version.fileName=QFileInfo(path).fileName();version.sha256=sha;
    version.extra={{"areaModelSourceId",qlonglong(modelId)},{"areaModelGeneration",cache.generation},{"areaModelSourceKind",source.value("kind").toString()},
      {"areaModelObservation",observation}};
    if(!previous.id.isEmpty()){version.versionNumber=catalog.currentVersion(asset.id).versionNumber+1;version.parentVersionIds={previous.id};}
    inheritRelocatedSourceBindings(previous,version);
    const auto write=catalog.addVersionResult(version);
    if(!write)return write;
    cache.sources.insert(modelId,version.id);
  } else {
    const auto write=catalog.updateVersionExtraResult(previous.id,"areaModelObservation",observation);
    if(!write)return write;
  }
  QSet<QString> available;
  for(const auto &well:image.value("wells").toArray())
    if(const auto ensured=ensureWell(catalog,cache,id(well.toObject().value("id")),well.toObject().value("name").toString());!ensured)return ensured;
  for(const auto &value:image.value("objects").toArray()) {
    const auto row=value.toObject();
    if(id(row.value("sourceId"))!=modelId)
      return invalid(QStringLiteral("对象日志归属来源不符"),QStringLiteral("applyItem"),itemFacts(item,sequence));
    const auto wellId=id(row.value("wellId"));const auto roleName=role(row.value("kind").toString());
    if(wellId>0 && !roleName.isEmpty()) {
      available.insert(roleName+QLatin1Char('\x1f')+cache.wells.value(wellId));
      if(!cache.wells.contains(wellId))
        return invalid(QStringLiteral("对象日志缺少所属井卡片"),QStringLiteral("applyItem"),itemFacts(item,sequence));
      if(const auto linked=addLink(catalog,version,cache.wells.value(wellId),roleName);!linked)return linked;
    }
  }
  for(const auto &value:image.value("volumes").toArray()) {
    const auto row=value.toObject();
    if(id(row.value("sourceId"))!=modelId)
      return invalid(QStringLiteral("测区日志归属来源不符"),QStringLiteral("applyItem"),itemFacts(item,sequence));
    if(const auto ensured=ensureSurvey(catalog,cache,row,QStringLiteral("applyItem"));!ensured)return ensured;
    if(const auto linked=addLink(catalog,version,cache.surveys.value(id(row.value("id"))),"seismic_volume");!linked)return linked;
    available.insert(QStringLiteral("seismic_volume\x1f")+cache.surveys.value(id(row.value("id"))));
  }
  for(const auto &value:image.value("horizons").toArray()) {
    const auto row=value.toObject();
    if(id(row.value("sourceId"))!=modelId)
      return invalid(QStringLiteral("层位日志归属来源不符"),QStringLiteral("applyItem"),itemFacts(item,sequence));
    const auto survey=cache.surveys.value(id(row.value("volumeId")));
    if(!survey.isEmpty()) {
      if(const auto linked=addLink(catalog,version,survey,"horizon");!linked)return linked;
      available.insert(QStringLiteral("horizon\x1f")+survey);
    }
  }
  if(catalog.currentVersion(version.assetId).id!=version.id)return ok();
  return catalog.reviewMissingModelLinks(version.assetId,available);
}
}
paleo::VoidResult prepareItem(DataCatalog &catalog,Cache &cache,const paleo::data::ModelChangeItem &item) {
  if(item.kind!="source" || item.deleted)return ok();
  if(item.metadataJson.size()>8*1024*1024)
    return projectionError(QStringLiteral("area_projection_budget_exceeded"),QStringLiteral("来源日志卡片超过预算"),
                           QStringLiteral("prepareItem"),itemFacts(item));
  const auto document=QJsonDocument::fromJson(QByteArray::fromStdString(item.metadataJson));
  if(!document.isObject() || document.object().value("schema").toInt()!=1)
    return invalid(QStringLiteral("来源日志格式无效"),QStringLiteral("prepareItem"),itemFacts(item));
  const auto source=document.object().value("source").toObject();
  const bool active=source.value("active").isBool() && source.value("active").toBool() &&
      source.value("status").toString()!=QLatin1String("failed") && source.value("status").toString()!=QLatin1String("ignored");
  if(!active)return ok();
  for(const auto &value:document.object().value("volumes").toArray())
    if(const auto ensured=ensureSurvey(catalog,cache,value.toObject(),QStringLiteral("prepareItem"));!ensured)return ensured;
  return ok();
}
paleo::VoidResult applyItem(DataCatalog &catalog,Cache &cache,const paleo::data::ModelChangeItem &item,qint64 sequence) {
  if(item.metadataJson.size()>8*1024*1024)
    return projectionError(QStringLiteral("area_projection_budget_exceeded"),QStringLiteral("来源日志卡片超过预算"),
                           QStringLiteral("applyItem"),itemFacts(item,sequence));
  const auto document=QJsonDocument::fromJson(QByteArray::fromStdString(item.metadataJson));const auto image=document.object();
  if(!document.isObject() || !image.value("schema").isDouble() || image.value("schema").toDouble()!=1)
    return invalid(QStringLiteral("来源日志元数据格式无效"),QStringLiteral("applyItem"),itemFacts(item,sequence));
  if(image.value("requiresRebuild").toBool())
    return projectionError(QStringLiteral("area_projection_rebuild_required"),QStringLiteral("ModelProjectionRebuildRequired"),
                           QStringLiteral("applyItem"),itemFacts(item,sequence));
  if(item.kind=="source")return applySource(catalog,cache,item,image,sequence);
  if(item.kind=="well")return applyWell(catalog,cache,image,item.deleted);
  if(item.sourceId>0)return ok(); // the batch must also carry its authoritative source image
  return projectionError(QStringLiteral("area_projection_rebuild_required"),QStringLiteral("ModelProjectionRebuildRequired"),
                         QStringLiteral("applyItem"),itemFacts(item,sequence));
}
}
