// 层：功能
#pragma once

// MappingWorkbench 公开值类型（模块化 P1c）。
// 完整 MappingWorkbench Q_OBJECT 仍在 mappingworkbench.h。

#include "../qgis/composeattribution.h"
#include <QList>
#include <QString>
#include <QVariantList>

struct FrozenCompose {
  QString composedVersionId, horizon;
  QVariantList facies;
  QList<double> thresholds;
  paleo::attribution::FrozenGrid grid;
  QList<paleo::attribution::ResolvedInput> inputs;
  QVariantList unresolved;
};

struct ClusterWellPreview;
