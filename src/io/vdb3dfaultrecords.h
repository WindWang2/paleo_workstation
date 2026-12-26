// 层：数据
#pragma once

#include <QByteArray>
#include <QString>
#include <QVector>

namespace paleo::io::vdbrecords {

struct Vdb3DFaultPoint {
  double x = 0.0;
  double y = 0.0;
  double z = 0.0;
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

// 解析 VDB_302 深度域三维断层 JSON 数组（字段：Fault_Name、Survey_Name、Index、X、Y、Z）。
// 兼容 X/Y/Z 为数字或十进制字符串、Index 为整数或字符串；遇到非有限值或空集合显式返回失败。
bool parseVdb3DFaultJson(const QByteArray &jsonBytes, Vdb3DFaultData *out, QString *error = nullptr);

} // namespace paleo::io::vdbrecords
