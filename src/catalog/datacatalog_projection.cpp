// 层：数据
#include "datacatalog.h"
#include "catalogindex.h"
#include "catalogresult_internal.h"

namespace {
paleo::VoidResult reviewWriteFailure(const paleo::VoidResult &failure,
                                     const char *operation,
                                     const QString &assetId,
                                     int index)
{
  auto context = failure.context();
  context.insert(QStringLiteral("operation"), QString::fromLatin1(operation));
  context.insert(QStringLiteral("assetId"), assetId);
  context.insert(QStringLiteral("index"), index);
  return paleo::VoidResult::error(failure.code(), failure.message(), context);
}
}

QJsonObject CatalogProjectionCheckpoint::toJson() const {
  return {{"schema",1},{"storeId",storeId},{"generation",generation},{"sequence",QString::number(sequence)}};
}
bool CatalogProjectionCheckpoint::fromJson(const QJsonObject &json,CatalogProjectionCheckpoint &result) {
  result={};bool ok=false;
  if (!json.value("schema").isDouble() || json.value("schema").toDouble()!=1 ||
      !json.value("sequence").isString() || !json.value("storeId").isString() || !json.value("generation").isString())return false;
  result.storeId=json.value("storeId").toString();result.generation=json.value("generation").toString();
  result.sequence=json.value("sequence").toString().toLongLong(&ok);
  if (!ok || !result.valid() || result.storeId.size()>256 || result.generation.size()>256) {result={};return false;}
  return true;
}
bool validProjectionCheckpoints(const QJsonObject &json) {
  if (json.size()>32)return false;
  for(auto it=json.begin();it!=json.end();++it) {
    CatalogProjectionCheckpoint checkpoint;
    if(it.key().isEmpty() || it.key().size()>128 || !it.value().isObject() ||
       !CatalogProjectionCheckpoint::fromJson(it.value().toObject(),checkpoint))return false;
  }
  return true;
}
CatalogProjectionCheckpoint DataCatalog::projectionCheckpoint(const QString &projection) const {
  CatalogProjectionCheckpoint result;
  if(noteRead("projectionCheckpoint"))CatalogProjectionCheckpoint::fromJson(m_projectionCheckpoints.value(projection).toObject(),result);
  return result;
}
paleo::VoidResult DataCatalog::setProjectionCheckpoint(const QString &projection,
                                                       const CatalogProjectionCheckpoint &checkpoint) {
  auto context=paleo::catalog_detail::catalogContext("setProjectionCheckpoint");
  context.insert(QStringLiteral("projection"),projection);
  context.insert(QStringLiteral("storeId"),checkpoint.storeId);
  context.insert(QStringLiteral("generation"),checkpoint.generation);
  context.insert(QStringLiteral("sequence"),checkpoint.sequence);
  if(const auto failure=writePrecheckFailure("setProjectionCheckpoint",context))return *failure;
  const auto previous=m_projectionCheckpoints;
  auto candidate=previous;candidate.insert(projection,checkpoint.toJson());
  if(!validProjectionCheckpoints(candidate)) {
    return paleo::catalog_detail::catalogError(QStringLiteral("catalog_invalid_argument"),
                                               QStringLiteral("投影水位格式无效"),context);
  }
  const auto old=projectionCheckpoint(projection);
  if(old.valid() && old.storeId==checkpoint.storeId && old.generation==checkpoint.generation && checkpoint.sequence<old.sequence) {
    return paleo::catalog_detail::catalogError(QStringLiteral("catalog_conflict"),
                                               QStringLiteral("投影水位不能回退"),context);
  }
  if(old==checkpoint)return paleo::catalog_detail::catalogOk();
  m_projectionCheckpoints=candidate;
  QString saveError;
  if(!save(&saveError)) {m_projectionCheckpoints=previous;return saveWriteFailure(saveError,context);}
  CatalogOp operation;operation.kind=CatalogOp::Kind::SetProjectionCheckpoint;operation.id=projection;operation.extraValue=checkpoint.toJson().toVariantMap();recordOp(std::move(operation));
  return paleo::catalog_detail::catalogOk();
}
QVector<CatalogEntity> DataCatalog::storedEntities(const QString &entityType) const {
  if(!noteRead("storedEntities"))return {};
  if(entityType.isEmpty())return m_entities;
  QVector<CatalogEntity> result;
  for(int row:m_idx->entityRowsByType(entityType))result.append(m_entities.at(row));
  return result;
}
paleo::VoidResult DataCatalog::reviewAssetLinks(const QString &assetId) {
  auto context=paleo::catalog_detail::catalogContext("reviewAssetLinks");
  context.insert(QStringLiteral("assetId"),assetId);
  if(const auto failure=writePrecheckFailure("reviewAssetLinks",context))return *failure;
  for(int row:m_idx->linkRowsForAsset(assetId)) {
    auto link=m_links.at(row);
    if(link.unresolved)continue;
    link.note=QStringLiteral("模型来源已停用或删除，原关联需复核（%1）").arg(link.entityId);
    link.entityId.clear();link.unresolved=true;link.isPrimary=false;
    const auto write=updateLinkResult(row,link);
    if(!write)return reviewWriteFailure(write,"reviewAssetLinks",assetId,row);
  }
  return paleo::catalog_detail::catalogOk();
}
paleo::VoidResult DataCatalog::reviewMissingModelLinks(const QString &assetId,const QSet<QString> &available) {
  auto context=paleo::catalog_detail::catalogContext("reviewMissingModelLinks");
  context.insert(QStringLiteral("assetId"),assetId);
  if(const auto failure=writePrecheckFailure("reviewMissingModelLinks",context))return *failure;
  static const QSet<QString> roles{"well_log","tops","time_depth","trajectory","core","lab_analysis","reference","interpretation","seismic_volume","horizon"};
  for(int row:m_idx->linkRowsForAsset(assetId)) {
    auto link=m_links.at(row);
    if(link.unresolved || !roles.contains(link.role) || available.contains(link.role+QLatin1Char('\x1f')+link.entityId))continue;
    link.note+=QStringLiteral("\n模型资料角色已移除，原关联需复核（%1）").arg(link.entityId);
    link.entityId.clear();link.unresolved=true;link.isPrimary=false;
    const auto write=updateLinkResult(row,link);
    if(!write)return reviewWriteFailure(write,"reviewMissingModelLinks",assetId,row);
  }
  return paleo::catalog_detail::catalogOk();
}
