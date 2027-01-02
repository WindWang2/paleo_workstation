// 层：QGIS 封装
#include "factorwellcoordinates.h"
#include "../catalog/datacatalog.h"
#include "io/areamodel.h"
#include "io/projectcoordinates.h"
#include <paleo_data/service.h>
#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransform.h>
#include <qgsgeometry.h>
#include <cmath>

namespace {
FactorWellPoint transformPoint(const FactorWellPoint &pt,
                               const QgsCoordinateReferenceSystem &source,
                               const QgsCoordinateReferenceSystem &target) {
  if (!pt.valid || !source.isValid() || !target.isValid()) return {};
  if (source == target) return pt;
  try {
    QgsCoordinateTransform transform(source, target, QgsCoordinateTransformContext{});
    if (!transform.isValid()) return {};
    const QgsPointXY out = transform.transform(QgsPointXY(pt.x, pt.y));
    if (!std::isfinite(out.x()) || !std::isfinite(out.y())) return {};
    return {true, out.x(), out.y()};
  } catch (const QgsCsException &) {
    return {};
  }
}
} // namespace

FactorWellPoint FactorWellCoordinates::resolvePoint(const QString &id,
                                                    const FactorWellPoint &point,
                                                    const QString &sourceCrsWkt) const {
  if (native.contains(id)) return native.value(id);
  return transformPoint(point,
                        QgsCoordinateReferenceSystem::fromWkt(sourceCrsWkt),
                        QgsCoordinateReferenceSystem::fromWkt(crsWkt));
}

bool readFactorWellCoordinates(const DataCatalog *catalog,
                               const QString &project,
                               FactorWellCoordinates &result,
                               QString *error) {
  result = {};
  paleo::data::DataService ds;
  paleo::data::ProjectCoordinates coordinates;
  std::vector<paleo::data::WellInfoRecord> wells;
  std::string detail;
  if (!ds.openProjectReadOnly(paleo::area_model::directory(project).toStdString(), detail) ||
      !ds.readProjectCoordinates(coordinates, detail) ||
      !ds.listWellInfos(wells, detail)) {
    if (error) *error = QString::fromStdString(detail);
    return false;
  }
  // CRS 文本来自 DataService 工区库（工程数据可控）：与 GH#1125 同纪律，
  // 经 coordinateWkt 的 SET_FROM_USER_INPUT_LIMITATIONS 解析，拒绝路径/URL。
  const auto targetWkt = paleo::io::coordinateWkt(QString::fromStdString(coordinates.coordinateSystem));
  const QgsCoordinateReferenceSystem targetCrs = QgsCoordinateReferenceSystem::fromWkt(targetWkt);
  if (!targetCrs.isValid() || coordinates.coordinateUnit != "m") {
    if (error) *error = QObject::tr("单因素需要 DataService 已声明的工区米制坐标系");
    return false;
  }
  result.crsWkt = targetCrs.toWkt();
  result.crsAuthId = targetCrs.authid();
  QHash<qlonglong, paleo::data::WellInfo> byId;
  for (const auto &well : wells) byId.insert(well.id, well.value);
  for (const auto &entity : catalog->entities("well")) {
    const auto id = entity.extra.value("areaModelWellId").toLongLong();
    if (id <= 0) continue;
    FactorWellPoint pt;
    const auto well = byId.value(id);
    const auto definition = well.coordinateSystem.empty() ? coordinates.coordinateSystem : well.coordinateSystem;
    const auto unit = well.coordinateUnit.empty() ? coordinates.coordinateUnit : well.coordinateUnit;
    const auto source = QgsCoordinateReferenceSystem::fromWkt(
        paleo::io::coordinateWkt(QString::fromStdString(definition)));
    if (source.isValid() && unit == "m" && std::isfinite(well.wellheadX) && std::isfinite(well.wellheadY)) {
      pt = transformPoint({true, well.wellheadX, well.wellheadY}, source, targetCrs);
    }
    result.native.insert(entity.id, pt);
  }
  return true;
}
