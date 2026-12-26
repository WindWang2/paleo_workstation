// 层：数据
#include "vdb3dfaultrecords.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMap>

#include <algorithm>
#include <cmath>
#include <limits>

namespace paleo::io::vdbrecords {
namespace {

bool readNumber(const QJsonValue &val, double *out)
{
  if (!out)
    return false;
  double v = 0.0;
  if (val.isDouble()) {
    v = val.toDouble();
  } else if (val.isString()) {
    bool ok = false;
    v = val.toString().trimmed().toDouble(&ok);
    if (!ok)
      return false;
  } else {
    return false;
  }
  if (!std::isfinite(v))
    return false;
  *out = v;
  return true;
}

QString readStickId(const QJsonObject &obj, int fallbackIndex)
{
  const QJsonValue v = obj.value(QLatin1String("Index"));
  if (v.isDouble())
    return QString::number(static_cast<qint64>(std::llround(v.toDouble())));
  if (v.isString()) {
    const QString s = v.toString().trimmed();
    if (!s.isEmpty())
      return s;
  }
  return QString::number(fallbackIndex);
}

void fail(QString *error, const QString &msg)
{
  if (error)
    *error = msg;
}

} // namespace

bool parseVdb3DFaultJson(const QByteArray &jsonBytes, Vdb3DFaultData *out, QString *error)
{
  if (!out) {
    fail(error, QStringLiteral("输出容器为空"));
    return false;
  }
  *out = {};

  QJsonParseError parseErr;
  const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &parseErr);
  if (parseErr.error != QJsonParseError::NoError || !doc.isArray()) {
    fail(error, QStringLiteral("三维断层 JSON 解析失败：%1")
                    .arg(parseErr.error != QJsonParseError::NoError
                             ? parseErr.errorString()
                             : QStringLiteral("根节点必须为数组")));
    return false;
  }

  const QJsonArray arr = doc.array();
  if (arr.isEmpty()) {
    fail(error, QStringLiteral("三维断层数据为空"));
    return false;
  }

  Vdb3DFaultData parsed;
  parsed.xMin = parsed.yMin = parsed.zMin = std::numeric_limits<double>::max();
  parsed.xMax = parsed.yMax = parsed.zMax = std::numeric_limits<double>::lowest();
  QMap<QString, Vdb3DFaultStick> grouped;

  for (int i = 0; i < arr.size(); ++i) {
    if (!arr[i].isObject()) {
      fail(error, QStringLiteral("第 %1 条断层记录不是 JSON 对象").arg(i + 1));
      return false;
    }
    const QJsonObject obj = arr[i].toObject();
    double x = 0.0, y = 0.0, z = 0.0;
    if (!readNumber(obj.value(QLatin1String("X")), &x) ||
        !readNumber(obj.value(QLatin1String("Y")), &y) ||
        !readNumber(obj.value(QLatin1String("Z")), &z)) {
      fail(error, QStringLiteral("第 %1 条断层记录缺少合法的 X/Y/Z 坐标").arg(i + 1));
      return false;
    }
    if (parsed.faultName.isEmpty())
      parsed.faultName = obj.value(QLatin1String("Fault_Name")).toString().trimmed();
    if (parsed.surveyName.isEmpty())
      parsed.surveyName = obj.value(QLatin1String("Survey_Name")).toString().trimmed();

    const QString sid = readStickId(obj, 0);
    Vdb3DFaultStick &stick = grouped[sid];
    if (stick.stickId.isEmpty())
      stick.stickId = sid;
    stick.points.append({x, y, z});

    parsed.xMin = std::min(parsed.xMin, x);
    parsed.xMax = std::max(parsed.xMax, x);
    parsed.yMin = std::min(parsed.yMin, y);
    parsed.yMax = std::max(parsed.yMax, y);
    parsed.zMin = std::min(parsed.zMin, z);
    parsed.zMax = std::max(parsed.zMax, z);
    ++parsed.pointCount;
  }

  for (auto it = grouped.begin(); it != grouped.end(); ++it)
    parsed.sticks.append(std::move(it.value()));

  if (parsed.sticks.size() < 2) {
    fail(error, QStringLiteral("有效三维断层棒不足 2 根（当前 %1 根）").arg(parsed.sticks.size()));
    return false;
  }

  *out = std::move(parsed);
  return true;
}

} // namespace paleo::io::vdbrecords
