// 层：QGIS 封装
#pragma once
#include "metadata/paleoprojectfile.h"
#include <qgscoordinatetransformcontext.h>
#include <qgscoordinatereferencesystem.h>
#include <qgsrectangle.h>
#include <qgspointxy.h>
#include <qgsunittypes.h>
#include <QtMath>
#include <algorithm>
#include <cmath>

class QgsProject;
class QgsRasterLayer;
class QgsVectorLayer;
class QColor;
class QObject;

namespace paleo::mapreference {
// 原始图层保持 ENGCRS，由工程的显式坐标操作负责显示和反向拾取。
bool configure(QgsProject *project, const std::optional<PaleoGeoreference> &reference,
               const QString &mapCrs, QString *error = nullptr);
QString mbtilesUri(const QString &path);
QgsRasterLayer *offlineBasemap(const QString &path, const QString &title,
                              QObject *parent = nullptr);
// 工程已确认的测区 CRS：paleo/georeference 声明的投影 CRS；地理 CRS 或
// 缺声明时回落 EPSG:32650（与导入侧「无声明即 32650」同口径——缺坐标系
// 不得阻断来源功能）。测区全景画布、井位层、工区范围共用它。
QgsCoordinateReferenceSystem confirmedSurveyCrs(QgsProject *project);
QgsVectorLayer *areaRangeLayer(const QgsRectangle &extent,const QgsCoordinateReferenceSystem &crs,
                              const QString &name,const QColor &stroke,QObject *owner);
bool writeAreaRange(const QString &path,const QgsRectangle &extent,
                    const QgsCoordinateReferenceSystem &crs,QString *error);

// 米制缓冲 → CRS 坐标跨度（X-CRS-01-F04）：地理 CRS 按 111320 m/度换算
// （经度再按中心纬度 cos 修正），投影 CRS 按 mapUnits 换算（米/英尺等）；
// 非法 CRS 回退原米制常量。零宽包络取景统一走此口径，避免把米直接加到
// 度/英尺坐标上。
inline double crsUnitsForMetres(const QgsCoordinateReferenceSystem &crs, double metres)
{
  if (!crs.isValid())
    return metres;
  if (crs.isGeographic())
    return metres / 111320.0;
  const double factor =
      QgsUnitTypes::fromUnitToUnitFactor(Qgis::DistanceUnit::Meters, crs.mapUnits());
  if (!(factor > 0.0) || !std::isfinite(factor))
    return metres; // 单位未知：回退米制常量，避免零外扩
  return metres * factor;
}

inline void growExtentByMetres(QgsRectangle &extent, const QgsCoordinateReferenceSystem &crs,
                               double metres)
{
  const double dy = crsUnitsForMetres(crs, metres);
  double dx = dy;
  if (crs.isValid() && crs.isGeographic())
  {
    const double lat = std::clamp(extent.center().y(), -80.0, 80.0);
    dx = dy / std::max(std::cos(qDegreesToRadians(lat)), 0.01);
  }
  extent.setXMinimum(extent.xMinimum() - dx);
  extent.setXMaximum(extent.xMaximum() + dx);
  extent.setYMinimum(extent.yMinimum() - dy);
  extent.setYMaximum(extent.yMaximum() + dy);
}
}
