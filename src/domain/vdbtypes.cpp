// 层：数据
#include "vdbtypes.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>

#include <algorithm>
#include <cmath>

// domain/vdbtypes.cpp — 线格式记录的非内联成员。值的 JSON 写法只在这里出现一次：
// 网关按标准档案读写文件，适配器只认 VdbWireValue，不自己拼 JSON。
namespace paleo::vdb {
namespace {

// 记录里的字段不多，按编码线性查找就够；编码精确匹配，和字段目录的口径一致。
// Record 可以是 const 或非 const 的 VdbWireRecord，返回的迭代器跟着带不带 const。
template <class Record> auto findField(Record &record, const QString &wireCode) -> decltype(record.fields.begin()) {
  return std::find_if(record.fields.begin(), record.fields.end(),
                      [&wireCode](const auto &field) { return field.first == wireCode; });
}

// 最短精确表示的数字，写成不带指数的十进制。不用 QString::number(v, 'g', FloatingPointShortest)：
// 那个 'g' 格式会把 1000 写成 1e+03、一百万写成 1e+06——是合法 JSON，但平台和人都不好读，整数字段
// 还会被编解码器判成不是整数；网格坐标动辄几百万，一定会碰上。指数超出 [-6, 21) 才保留指数形式，
// 和 JSON 的习惯一致。
QString shortestJsonNumber(double value) {
  // 'e' 加最短表示给出 "d.dddde±xx"：数字串和十进制指数都是现成的，不会被 'g' 的规则改写。
  const auto scientific = QString::number(value, 'e', QLocale::FloatingPointShortest);
  const auto marker = scientific.indexOf(QLatin1Char('e'));
  const int exponent = scientific.mid(marker + 1).toInt();
  QString digits = scientific.left(marker);
  bool negative = false;
  if (digits.startsWith(QLatin1Char('-'))) {
    negative = true;
    digits.remove(0, 1);
  }
  digits.remove(QLatin1Char('.'));
  const int point = exponent + 1; // 小数点落在数字串的第几位之后
  QString result;
  if (exponent < -6 || exponent >= 21) {
    result = digits.left(1);
    if (digits.size() > 1) result += QLatin1Char('.') + digits.mid(1);
    result += QLatin1Char('e') + QString::number(exponent);
  } else if (point <= 0) {
    result = QStringLiteral("0.") + QString(-point, QLatin1Char('0')) + digits;
  } else if (point >= digits.size()) {
    result = digits + QString(point - digits.size(), QLatin1Char('0'));
  } else {
    result = digits.left(point) + QLatin1Char('.') + digits.mid(point);
  }
  return negative ? QLatin1Char('-') + result : result;
}
} // namespace

QString VdbWireValue::toJson() const {
  switch (kind) {
  case Kind::Number:
    // NaN、inf 写出来不是 JSON：当空值，交给编解码器按“这个字段没有值”报出来。
    if (!std::isfinite(number)) break;
    return shortestJsonNumber(number);
  case Kind::String: {
    // 转义（引号、反斜杠、控制字符）交给 Qt：包成单元素数组序列化，去掉首尾的方括号。
    const auto wrapped = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
    return QString::fromUtf8(wrapped.mid(1, wrapped.size() - 2));
  }
  case Kind::Bool: return flag ? QStringLiteral("true") : QStringLiteral("false");
  case Kind::Null: break;
  }
  return QStringLiteral("null");
}

VdbWireValue VdbWireValue::fromJson(const QString &json) {
  // 单个值（数字、true、null）不是合法的 JSON 文档，包成数组才能交给 Qt 解析。
  const auto document = QJsonDocument::fromJson(("[" + json + "]").toUtf8());
  const auto array = document.array();
  const auto element = document.isArray() && array.size() == 1 ? array.first() : QJsonValue();
  switch (element.type()) {
  case QJsonValue::Bool: return fromBool(element.toBool());
  case QJsonValue::Double: return fromNumber(element.toDouble());
  case QJsonValue::String: return fromString(element.toString());
  // 没给值、读不出来，或给了档案里没有的复合值（数组、对象）：都当空值。
  case QJsonValue::Null:
  case QJsonValue::Array:
  case QJsonValue::Object:
  case QJsonValue::Undefined: break;
  }
  return null();
}

const VdbWireValue *VdbWireRecord::value(const QString &wireCode) const {
  const auto found = findField(*this, wireCode);
  return found == fields.cend() ? nullptr : &found->second;
}

VdbWireValue *VdbWireRecord::value(const QString &wireCode) {
  const auto found = findField(*this, wireCode);
  return found == fields.end() ? nullptr : &found->second;
}

void VdbWireRecord::set(const QString &wireCode, const VdbWireValue &fieldValue) {
  // 已有的字段原地覆盖，位置不变：记录里的列顺序只由第一次写入决定。
  if (auto *existing = value(wireCode)) {
    *existing = fieldValue;
    return;
  }
  fields.append({wireCode, fieldValue});
}

} // namespace paleo::vdb
