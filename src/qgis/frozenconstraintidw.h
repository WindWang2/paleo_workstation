// 层：QGIS 封装
#pragma once

#include <QVariantList>
#include <QVariantMap>
#include <QString>

#include <functional>

namespace paleo::qgis {

// 宿主线程上已经冻结的点与约束。不含 Qgs 类型，调用方可在功能层组装。
struct FrozenIdwJob {
  QVariantList points; // x, y, z, well_id
  QVariantList lines;  // wkt, type
  QString field = QStringLiteral("z");
  double cellSize = 0;
  double aniso = 2;
  QString outputPath;
  QString gridWkt;
  std::function<bool()> cancelled;
};

struct FrozenIdwResult {
  bool ok = false;
  bool cancelled = false; // #1022：取消只看这个标志，不看中英文消息子串
  QString code;
  QString rasterPath;
  int width = 0;
  int height = 0;
  QString receipts;
};

FrozenIdwResult runFrozenConstraintIdw(const FrozenIdwJob &job);

} // namespace paleo::qgis
