// 层：数据
#pragma once

// Catalog 实体值类型（PR-1.1：自 datacatalog_types.h 拆分）。
// 仅需井/测区/层序实体值类型的只读或域计算头可直接包含本头。

#include "catalog_ids.h"

#include <QPair>
#include <QString>
#include <QVariantMap>
#include <QVector>

#include <cmath>
#include <optional>

struct CatalogEntity
{
  QString id;
  QString entityType;   // "well" | "seismic_survey" | "sequence_boundary" | "auxiliary" | "planned"
  QString name;

  // §3 井坐标：surface_x/y 是原始坐标（本工区=局部测网米），在真投影参数出现前
  // 地图一直读它；project_x/y 仅 coordinate_status=="ok" 时才写。
  double surfaceX = 0.0, surfaceY = 0.0;
  bool hasSurface = false;
  // #890：kb/td 的唯一合规读法是 kbValue()/tdValue()（缺失 → nullopt）。
  // 内存约定：缺失 = NaN。盘上 sqlite 列 NOT NULL，缺失落为伪 0 +
  // extra '#kbMissing'/'#tdMissing' 标记（无 schema 变更）；装载侧经
  // catalog_detail::storedDepth() 还原为 NaN。不要直接读 kb/td 做显示或
  // 计算——0 可能是伪值（旧数据）也可能是真 0，NaN 也不能直接参与运算。
  double kb = 0.0, td = 0.0;
  std::optional<double> kbValue() const { return std::isfinite(kb) ? std::optional<double>(kb) : std::nullopt; }
  std::optional<double> tdValue() const { return std::isfinite(td) ? std::optional<double>(td) : std::nullopt; }
  QString coordinateStatus; // "ok" | "untransformed" | "invalid" | "missing"

  // seismic_survey 几何（打开时冻结）。
  double inlineMin = 0, inlineMax = 0, xlineMin = 0, xlineMax = 0;
  double sampleIntervalUs = 0.0, startTimeMs = 0.0;
  QVector<QPair<double, double>> corners; // survey 角点 (x,y)

  QVariantMap extra;    // 前向扩展（如图例字典等）按原样 round-trip
};
