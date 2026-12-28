// 层：数据
// io 角色：解析
#pragma once

#include "../domain/result.h"

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

namespace paleo::io::vdbprops {

// VDB 井属性表与解释表（岩性 / 测井解释 / 录井解释 / 岩屑录井 / 油水解释 / 原油性质等）。
// 同时区分：
// - A01/A02 标准字段编码：VDB_6/7/8/10/11/15/17/18/2034
// - GeoScope V2.8 手册扩展编码（待官方补齐字段明细）：VDB_2205（岩性）、VDB_2206（油水解释）、VDB_2216（原油性质）
struct PropertyTable {
  QString typeCode;
  QString title;
  QString wellName;
  QString schemaSource; // "A01/A02" 或 "GeoScope V2.8 通用结构"
  QStringList columns;
  QVector<QStringList> rows;
  int wellCol = -1;
  int categoryCol = -1;
  int topDepthCol = -1;
  int bottomDepthCol = -1;
};

// 返回是否为本模块支持的井属性 / 解释 / 岩心实验 VDB 编码。
bool isVdbWellPropertyCode(const QString &typeCode);

// 返回该编码是否来自已冻结的 A01/A02 标准字段目录。
bool isOfficialSchemaPropertyCode(const QString &typeCode);

// 中文显示名（无匹配返回空串）。
QString propertyDatasetTitle(const QString &typeCode);

// 从 JSON 数组解析井属性表：
// - 严格拒绝非数组、空数组、非对象元素、JSON 语法错误；
// - 对 A01/A02 编码校核 Well_Name 及必要深度/区间字段（Top_MD <= Bottom_MD）；
// - 对 GeoScope V2.8 通用编码保留全部字段并自动探测井名、类别、顶/底深度列。
paleo::Result<PropertyTable> parsePropertyTableJson(const QString &typeCode, const QByteArray &jsonBytes);

// 将解析后的 PropertyTable 无损编回标准 JSON 数组（数值列保留原值文本，空串省略）。
// 用于平台回传复核：encode(parse(x)) 与原记录键/值一致。
paleo::Result<QByteArray> encodePropertyTableJson(const PropertyTable &table);

// 读取本地磁盘 JSON 文件并解析（若带 {"typeCode": "...", "records": [...]} 包装亦兼容）。
paleo::Result<PropertyTable> readPropertyTableFile(const QString &path, const QString &fallbackTypeCode = {});

// 写出带元信息的本地 JSON 文件（保留顶层数组格式以便直接上传 VDB）。
paleo::VoidResult writePropertyTableFile(const PropertyTable &table, const QString &path);

} // namespace paleo::io::vdbprops
