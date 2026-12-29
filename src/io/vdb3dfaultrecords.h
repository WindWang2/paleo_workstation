// 层：数据
#pragma once

#include "../domain/result.h"

#include <QByteArray>
#include <QString>
#include <QVector>

namespace paleo::io::vdbrecords {

struct Vdb3DFaultPoint {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
  double lon = 0.0;
  double lat = 0.0;
  bool hasLonLat = false;
  QString inlineId;
  QString crosslineId;
};

struct Vdb3DFaultStick {
  QString stickId;
  QVector<Vdb3DFaultPoint> points;
};

struct Vdb3DFaultData {
  QString faultName;
  QString surveyName;
  int pointCount = 0;
  double xMin = 0.0, xMax = 0.0;
  double yMin = 0.0, yMax = 0.0;
  double zMin = 0.0, zMax = 0.0;
  QVector<Vdb3DFaultStick> sticks;
};

// 解析 VDB_302 深度域三维断层 JSON 数组（字段：Fault_Name、Survey_Name、Index、X、Y、Z），
// 按 Fault_Name 与 Index 分组返回多条断层，不静默混并。
// 兼容 X/Y/Z 为数字或十进制字符串、Index 为整数或字符串；遇到缺 Index、空值哨兵、非有限值或空集合显式返回失败。
paleo::Result<QVector<Vdb3DFaultData>> parseVdb3DFaultJsonMulti(const QByteArray &jsonBytes);

// 解析单条 VDB_302 深度域三维断层 JSON；若文件包含多条不同 Fault_Name 断层则显式报错，不静默混并。
paleo::Result<Vdb3DFaultData> parseVdb3DFaultJson(const QByteArray &jsonBytes);

} // namespace paleo::io::vdbrecords
