// 层：数据
#pragma once

#include "stratigraphicunit.h"

#include <QRectF>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

// domain/seismicclustercontracts.h — 地震相聚类、井校准与层段分析的纯值契约。
// 供 paleo_domain / paleo_qgis_map / paleo_services_seismic 共享值结构，
// 避免 qgis 封装层反向依赖 services 实现库。

struct SeismicClusterResult {
  QVector<int> cells;
  QRectF extent;
  int columns = 64, rows = 64;
  int validCells = 0;
  QString crsWkt;
  QString error;
  // 覆盖缩水的如实留痕（B-06）：读取失败的 inline 整条缺席，与「本来没有」
  // 不可区分——调用方应把 warnings 呈现给用户/QC。
  QStringList warnings;
  QVariantList clusterMapping, supportingWells;
  QStringList wellVersionIds;
  QVariantMap parameters; // Actual native volume, frozen unit and feature-window provenance.
};

struct SeismicClusterWell {
  QString id, versionId;
  double x = 0, y = 0; // already transformed to the output grid CRS
  int code = 0;
  QString coordinateSource, name;
};

namespace paleo::strat {

struct SeismicUnitInput {
  UnitSelection unit;
  QVector<float> samples; // native layer-window RMS; NaN is outside coverage
  QRectF extent;
  QString crs, sourcePath, error;
  int rows = 64, columns = 64, validCells = 0;
};

} // namespace paleo::strat
