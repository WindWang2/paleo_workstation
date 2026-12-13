// 层：数据
// io 角色：解析
#pragma once
#include "../domain/wellrecords.h"
#include <QVariantMap>

namespace paleo::io {
// WellTable 是纯解析结果记录；编排/持久化不得经此头反向进入 parse 闭包。
struct WellTable
{
  QString type, crs, error;
  QStringList sheets, columns;
  QVariantMap mapping;
  QVector<QStringList> preview;
  QVector<WellHeadRecord> heads;
  QVector<WellTopRecord> tops;
  WellParseReport report;
  QByteArray normalized;
  bool scanLimited = false; // Scan sample only; full validation/counting is deferred.
  bool containerBroken = false; // P1-W6：底层容器（工作簿/矢量）读取失败——与「读成功但不是井表」区分
  bool cancelled = false;       // P1-W5：取消谓词触发（error 以「已取消」开头）
};
}
