// 层：数据
#include "analysisunitcontext.h"
#include "subintervalfactors.h"
#include "stratigraphicsubintervals.h"
#include "io/areamodel.h"
#include <paleo_data/service.h>
#include <QJsonObject>
#include <cmath>
#include <algorithm>
#include "domain/wellcompositemodel.h"

namespace paleo::strat {
namespace fw=paleo::data::framework;
QString analysisProjectCrs(const QString &project,QString *error){
  paleo::data::DataService ds;paleo::data::ProjectCoordinates coordinates;std::string detail;
  if(!ds.openProjectReadOnly(area_model::directory(project).toStdString(),detail)||!ds.readProjectCoordinates(coordinates,detail)||coordinates.coordinateUnit!="m"){
    if(error)*error=QString::fromStdString(detail.empty()?"分析需要工区米制坐标系":detail);return {};
  }
  return QString::fromStdString(coordinates.coordinateSystem);
}
bool freezeAnalysisUnit(const QString &project,const UnitSelection &requested,UnitSelection &frozen,
                        QString *error){
  frozen={};if(error)error->clear();
  const auto fail=[&](const QString &reason){if(error)*error=reason;return false;};
  if(!requested.isValid())
    return fail(QStringLiteral("请先选择相邻地震层位之间的层段"));
  paleo::data::DataService ds;std::string detail;paleo::data::StratigraphicScheme scheme;
  if(!ds.openProjectReadOnly(area_model::directory(project).toStdString(),detail)||
     !ds.readStratigraphicScheme(requested.schemeId.toStdString(),requested.revision.toStdString(),scheme,detail))
    return fail(QString::fromStdString(detail));
  const auto *interval=fw::findInterval(scheme,{requested.intervalId.toStdString()});
  if(!interval||interval->status!="valid")return fail(QStringLiteral("所选地震层位单元不存在或顶底关系无效"));
  frozen=makeSelection(scheme,requested.intervalId);
  if(!frozen.isValid()||frozen.revision.isEmpty())return false;
  if(requested.isSecondaryInterval()){
    if(requested.secondaryTop==requested.secondaryBottom)
      return fail(QStringLiteral("二级层段的顶底界面不能相同"));
    frozen.secondaryTop=requested.secondaryTop;
    frozen.secondaryBottom=requested.secondaryBottom;
    frozen.displayName=requested.displayName.isEmpty()
        ?requested.secondaryTop+QStringLiteral("–")+requested.secondaryBottom
        :requested.displayName;
  }
  return true;
}
paleo::Result<QPair<qlonglong, qlonglong>> resolveSecondaryHorizonIds(
    paleo::data::DataService &ds, const UnitSelection &unit) {
  if (!unit.isSecondaryInterval())
    return paleo::Result<QPair<qlonglong, qlonglong>>::error(
        QStringLiteral("strat.not_secondary"), QStringLiteral("当前层段不是二级地震层段"));
  if (unit.secondaryTop.compare(unit.secondaryBottom, Qt::CaseInsensitive) == 0)
    return paleo::Result<QPair<qlonglong, qlonglong>>::error(
        QStringLiteral("strat.secondary_same_boundary"), QStringLiteral("二级层段的顶底界面不能相同"));
  std::vector<paleo::data::DataEntry> entries;
  std::string detail;
  if (!ds.listData("horizons", 0, entries, detail))
    return paleo::Result<QPair<qlonglong, qlonglong>>::error(
        QStringLiteral("strat.horizons_list_failed"),
        QString::fromStdString(detail.empty() ? "无法读取工区地震层位清单" : detail));
  auto findOne = [&](const QString &target, const char *label) -> paleo::Result<qlonglong> {
    const QString trimmed = target.trimmed();
    QVector<qlonglong> hits;
    for (const auto &entry : entries) {
      if (QString::fromUtf8(entry.name.c_str()).trimmed().compare(trimmed, Qt::CaseInsensitive) == 0)
        hits.append(entry.id);
    }
    if (hits.isEmpty())
      return paleo::Result<qlonglong>::error(
          QStringLiteral("strat.secondary_horizon_missing"),
          QStringLiteral("未在工区中找到二级%1界层位：%2").arg(QString::fromUtf8(label), trimmed));
    if (hits.size() > 1)
      return paleo::Result<qlonglong>::error(
          QStringLiteral("strat.secondary_horizon_ambiguous"),
          QStringLiteral("工区中存在多个同名二级%1界层位：%2").arg(QString::fromUtf8(label), trimmed));
    return paleo::Result<qlonglong>::ok(hits.front());
  };
  const auto topRes = findOne(unit.secondaryTop, "顶");
  if (!topRes)
    return paleo::Result<QPair<qlonglong, qlonglong>>::error(topRes.code(), topRes.message());
  const auto botRes = findOne(unit.secondaryBottom, "底");
  if (!botRes)
    return paleo::Result<QPair<qlonglong, qlonglong>>::error(botRes.code(), botRes.message());
  return paleo::Result<QPair<qlonglong, qlonglong>>::ok({topRes.value(), botRes.value()});
}
bool analysisUnitGeometryCurrent(const QString &project,const UnitSelection &unit,QString *error){
  return analysisUnitGeometryCurrentFor(project,unit,AnalysisGeometryDependency::LegacyGlobal,0,error);
}
bool analysisUnitGeometryCurrentFor(const QString &project,const UnitSelection &unit,
    AnalysisGeometryDependency dependency,qlonglong wellId,QString *error){
  paleo::data::DataService ds;std::string detail;paleo::data::StratigraphicScheme old,head;
  if(!unit.isValid()||unit.revision.isEmpty()||
     !ds.openProjectReadOnly(area_model::directory(project).toStdString(),detail)||
     !ds.readStratigraphicScheme(unit.schemeId.toStdString(),unit.revision.toStdString(),old,detail)||
     !ds.readStratigraphicScheme(unit.schemeId.toStdString(),{},head,detail)){
    if(error)*error=QString::fromStdString(detail.empty()?"分析层段身份不完整":detail);return false;
  }
  if(unit.isSecondaryInterval()){
    if(dependency==AnalysisGeometryDependency::WellRange){
      if(error)*error=QStringLiteral("二级地震层段无法换算为 MD 井深度窗，请改用一级整段或地震域分析");
      return false;
    }
    const auto resolved=resolveSecondaryHorizonIds(ds,unit);
    if(!resolved){
      if(error)*error=resolved.message();
      return false;
    }
  }
  const auto *interval=fw::findInterval(old,{unit.intervalId.toStdString()});
  if(!interval ||
     (dependency==AnalysisGeometryDependency::WellRange && wellId<=0)) {
    if(error)*error=QStringLiteral("分析依赖缺少有效单元或明确井编号");return false;
  }
  paleo::data::SubIntervalResultBinding binding;
  binding.interval={unit.intervalId.toStdString()};
  binding.aggregate=true;binding.wellId=wellId;
  if(dependency==AnalysisGeometryDependency::WellRange)binding.kind="well_facies";
  else if(dependency==AnalysisGeometryDependency::SeismicSurface)binding.kind="seismic_facies";
  const auto expected=fw::resultGeometryFingerprint(old,binding);
  const bool current=!expected.empty() && expected==fw::resultGeometryFingerprint(head,binding);
  if(!current && error)*error=QStringLiteral("分析实际依赖的层段或地震面在计算期间已修改，请重新获取或预测");
  return current;
}
paleo::data::WellSubIntervalRange analysisWellRange(const paleo::data::StratigraphicScheme &scheme,
    const UnitSelection &unit,const QString &entityId,qlonglong modelWellId){
  const bool native=modelWellId>0&&std::any_of(scheme.wellOccurrences.begin(),scheme.wellOccurrences.end(),[&](const auto &o){
    return o.wellId==modelWellId&&o.interval.value==unit.intervalId.toStdString();});
  const auto id=native||entityId.isEmpty()?modelWellId:stableWellKey(entityId);
  if(!unit.isValid()) return {};
  if(unit.isSecondaryInterval()){
    paleo::data::WellSubIntervalRange secondary;secondary.interval={unit.intervalId.toStdString()};
    secondary.reason="二级地震层段无法换算为 MD 井深度窗，请改用一级整段或地震域分析";
    return secondary;
  }
  return fw::wellIntervalRange(scheme,id,{unit.intervalId.toStdString()});
}
WellComposite::ComprehensiveWellData scopeWellData(const WellComposite::ComprehensiveWellData &data,
    const paleo::data::WellSubIntervalRange &range){
  auto scoped=data;scoped.minDepth=range.top;scoped.maxDepth=range.bottom;
  const bool valid=range.resolved&&range.depthType=="MD"&&range.depthUnit=="m"&&std::isfinite(range.top)&&std::isfinite(range.bottom)&&range.bottom>range.top;
  for(auto &curve:scoped.continuousCurves){
    const auto original=curve;curve.depths.clear();curve.values.clear();
    for(qsizetype i=0;i<original.depths.size();++i){
      const double depth=original.depths[i];
      if(!valid||!std::isfinite(depth)||depth<range.top||depth>range.bottom)continue;
      curve.depths.append(original.depths[i]);if(i<original.values.size())curve.values.append(original.values[i]);
    }
  }
  const auto clip=[&](auto &intervals){
    intervals.erase(std::remove_if(intervals.begin(),intervals.end(),[&](const auto &row){return !valid||!std::isfinite(row.topDepth)||!std::isfinite(row.bottomDepth)||row.bottomDepth<=row.topDepth||row.bottomDepth<=range.top||row.topDepth>=range.bottom;}),intervals.end());
    for(auto &row:intervals){
      row.topDepth=std::max(double(row.topDepth),range.top);
      row.bottomDepth=std::min(double(row.bottomDepth),range.bottom);
    }
  };
  clip(scoped.formationIntervals);clip(scoped.stratigraphyIntervals);clip(scoped.lithologyIntervals);
  clip(scoped.seismicIntervals);clip(scoped.seismicSubIntervals);return scoped;
}
QJsonArray scopeWellRows(const QJsonArray &rows,const paleo::data::WellSubIntervalRange &range){
  QJsonArray scoped;
  if(!range.resolved||range.depthType!="MD"||range.depthUnit!="m")return scoped;
  for(const auto &row:rows){
    const double d=row.toObject().value(QStringLiteral("深度")).toDouble(NAN);
    if(std::isfinite(d)&&d>=range.top&&d<=range.bottom)scoped.append(row);
  }
  return scoped;
}
}
