// 层：数据
#include "timedepthalignment.h"
#include "../catalog/datacatalog.h"
#include "timedepthdependencies.h"
#include "../catalog/datacatalog_api.h"
#include "io/areamodel.h"
#include <paleo_data/service.h>
#include <paleo_data/object_descriptor.h>
#include <QSet>
#include <cmath>

namespace paleo {
QVariantMap timeDepthAlignmentOptions(DataCatalog *catalog,const QStringList &ids,QString *error){
  if(error)error->clear();if(!catalog||!catalog->isOpen())return {};
  data::DataService service;std::string detail;
  const auto fail=[&]{if(error)*error=QString::fromStdString(detail);return QVariantMap{};};
  if(!service.openProjectReadOnly(area_model::directory(catalog->projectDir()).toStdString(),detail))return fail();
  QSet<qlonglong> wells;for(const auto &id:ids)wells.insert(catalog->entityById(id).extra.value("areaModelWellId").toLongLong());
  std::vector<data::DataEntry> entries;std::vector<data::SourceIndexEntry> sources;
  if(!service.listData("time_depth",0,entries,detail)||!service.listSourceIndexEntries(sources,detail))return fail();
  QSet<qlonglong> included;QVariantList choices,volumes;
  for(const auto &entry:entries){
    if((!ids.isEmpty()&&!wells.contains(entry.wellId))||included.contains(entry.sourceId))continue;
    data::TimeDepthTable table;if(!service.readTimeDepth(entry.id,table,detail))return fail();
    included.insert(entry.sourceId);int relations=0,negative=0;double lo=INFINITY,hi=-INFINITY;
    for(const auto &other:entries)relations+=other.sourceId==entry.sourceId;
    for(const auto &point:table.depthTimePairs)if(std::isfinite(point.timeValue)){
      lo=std::min(lo,point.timeValue);hi=std::max(hi,point.timeValue);negative+=point.timeValue<0;
    }
    QString path;for(const auto &source:sources)if(source.id==entry.sourceId){path=QString::fromStdString(source.path);break;}
    choices<<QVariantMap{{"id",entry.id},{"name",QString::fromStdString(entry.name)},{"path",path},{"relations",relations},
      {"unit",QString::fromStdString(table.timeUnit)},{"type",QString::fromStdString(table.timeType)},
      {"reference",QString::fromStdString(table.timeReference)},{"negate",table.timeSign=="negated"},
      {"samples",int(table.depthTimePairs.size())},{"negative",negative},{"minTime",lo},{"maxTime",hi}};
  }
  if(!service.listData("volumes",0,entries,detail))return fail();
  for(const auto &entry:entries){data::SeismicVolume volume;if(!service.readVolume(entry.id,volume,detail))return fail();
    volumes<<QVariantMap{{"id",entry.id},{"name",QString::fromStdString(volume.volumeName)},
      {"unit",QString::fromStdString(volume.sampling.timeUnit)},{"type",QString::fromStdString(volume.sampling.timeType)},
      {"reference",QString::fromStdString(volume.sampling.timeReference)}};
  }
  return {{"sources",choices},{"volumes",volumes},{"writable",!catalog->refusesWrites()}};
}
bool saveTimeDepthAlignment(DataCatalog *catalog,const QVariantMap &selection,QString *error){
  if(error)error->clear();
  if(!catalog||!catalog->isOpen()||catalog->refusesWrites()){
    if(error)*error=QStringLiteral("工程未打开或为只读，不能保存时深口径");return false;
  }
  data::DataService service;std::string detail;
  if(!service.openProject(area_model::directory(catalog->projectDir()).toStdString(),detail)){
    if(error)*error=QString::fromStdString(detail);return false;
  }
  std::vector<long long> ids;for(const auto &id:selection.value("sources").toList())ids.push_back(id.toLongLong());
  const auto volumeId=selection.value("volume").toLongLong();
  QSet<qlonglong> sources;
  if(!catalog->timeDepthConsumers().isEmpty()) {
    for(const auto id:ids) {
      data::DataObjectDescriptor object;
      if(!service.describeDataObject(data::DataObjectKind::TimeDepth,id,object,detail)) {
        if(error)*error=QString::fromStdString(detail);
        return false;
      }
      sources.insert(object.sourceId);
    }
  }
  if(!service.confirmTimeDepthAlignment(ids,selection.value("unit").toString().toStdString(),
      selection.value("type").toString().toStdString(),selection.value("reference").toString().trimmed().toStdString(),
      selection.value("negate").toBool(),volumeId,detail)) {
    if(error)*error=QString::fromStdString(detail);
    return false;
  }
  // confirmTimeDepthAlignment 在同一 Data_service 事务内同时保存整来源的逐井优选。
  service.closeProject();
  QString projectionError;
  if(!document::refreshTimeDepthDependencies(*catalog,sources,volumeId,&projectionError) && error)
    *error=QStringLiteral("时深口径已保存，成果状态将在重新打开文档时恢复（%1）").arg(projectionError);
  return true;
}
bool refreshSeismicStratigraphyTracks(const QString &projectDir,QString *error,
                                      const std::function<bool()> &cancelled,QVariantMap *summary){
  if(error)error->clear();
  data::SeismicStratigraphyBuildReport report;QString detail;
  if(!area_model::refreshSeismicStratigraphy(projectDir,&report,&detail,cancelled)){
    if(error)*error=detail;return false;
  }
  if(summary){
    QStringList warnings;for(const auto& w:report.warnings)warnings<<QString::fromStdString(w);
    *summary=QVariantMap{{"schemeId",QString::fromStdString(report.schemeId)},
      {"revision",QString::fromStdString(report.revision.value)},{"matchedWells",report.matchedWellCount},
      {"refreshedTracks",report.refreshedTrackCount},{"tdPointsDropped",qint64(report.tdPointsDropped)},
      {"wellsWithDroppedTd",report.wellsWithDroppedTdPoints},{"warnings",warnings}};
  }
  return true;
}
}
