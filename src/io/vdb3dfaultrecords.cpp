// 层：数据
#include "vdb3dfaultrecords.h"

#include "../domain/wellnumeric.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QMap>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <limits>

namespace paleo::io::vdbrecords {
namespace {

// 空值哨兵复用全工程统一词表（domain/wellnumeric.h：-99999 / -999.25 / -9999 / -999），
// 精确匹配口径与井表解析一致：词表不全（如漏 -999.0）会把空值点当真实断层点放进构网。
bool isNullSentinel(double v)
{
  return paleo::wellnumeric::isNull(v);
}

bool readNumber(const QJsonValue &val, double *out, bool *wasSentinel)
{
  if (!out)
    return false;
  if (wasSentinel)
    *wasSentinel = false;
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
  if (isNullSentinel(v)) {
    if (wasSentinel)
      *wasSentinel = true;
    return false;
  }
  *out = v;
  return true;
}

QString readStickId(const QJsonObject &obj)
{
  const QJsonValue v = obj.value(QLatin1String("Index"));
  if (v.isDouble()) {
    const double d = v.toDouble();
    if (!std::isfinite(d))
      return {};
    return QString::number(static_cast<qint64>(std::llround(d)));
  }
  if (v.isString()) {
    return v.toString().trimmed();
  }
  return {};
}

struct FaultAccumulator {
  Vdb3DFaultData data;
  QMap<QString, Vdb3DFaultStick> grouped;
};

} // namespace

paleo::Result<QVector<Vdb3DFaultData>> parseVdb3DFaultJsonMulti(const QByteArray &jsonBytes)
{
  QJsonParseError parseErr;
  const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &parseErr);
  if (parseErr.error != QJsonParseError::NoError || !doc.isArray()) {
    return paleo::Result<QVector<Vdb3DFaultData>>::error(
        QStringLiteral("vdb3dfault.parse_error"),
        QStringLiteral("三维断层 JSON 解析失败：%1")
            .arg(parseErr.error != QJsonParseError::NoError
                     ? parseErr.errorString()
                     : QStringLiteral("根节点必须为数组")));
  }

  const QJsonArray arr = doc.array();
  if (arr.isEmpty()) {
    return paleo::Result<QVector<Vdb3DFaultData>>::error(
        QStringLiteral("vdb3dfault.empty"),
        QStringLiteral("三维断层数据为空"));
  }

  QVector<QString> faultOrder;
  QHash<QString, FaultAccumulator> byFault;

  for (int i = 0; i < arr.size(); ++i) {
    if (!arr[i].isObject()) {
      return paleo::Result<QVector<Vdb3DFaultData>>::error(
          QStringLiteral("vdb3dfault.invalid_record"),
          QStringLiteral("第 %1 条断层记录不是 JSON 对象").arg(i + 1));
    }
    const QJsonObject obj = arr[i].toObject();
    double x = 0.0, y = 0.0, z = 0.0;
    bool sx = false, sy = false, sz = false;
    if (!readNumber(obj.value(QLatin1String("X")), &x, &sx) ||
        !readNumber(obj.value(QLatin1String("Y")), &y, &sy) ||
        !readNumber(obj.value(QLatin1String("Z")), &z, &sz)) {
      if (sx || sy || sz) {
        return paleo::Result<QVector<Vdb3DFaultData>>::error(
            QStringLiteral("vdb3dfault.null_sentinel"),
            QStringLiteral("第 %1 条断层记录包含空值哨兵坐标").arg(i + 1));
      }
      return paleo::Result<QVector<Vdb3DFaultData>>::error(
          QStringLiteral("vdb3dfault.invalid_coord"),
          QStringLiteral("第 %1 条断层记录缺少合法的 X/Y/Z 坐标").arg(i + 1));
    }

    const QString sid = readStickId(obj);
    if (sid.isEmpty()) {
      return paleo::Result<QVector<Vdb3DFaultData>>::error(
          QStringLiteral("vdb3dfault.missing_index"),
          QStringLiteral("第 %1 条断层记录缺少合法的 Index 断层棒编号").arg(i + 1));
    }

    const QString faultName = obj.value(QLatin1String("Fault_Name")).toString().trimmed();
    const QString surveyName = obj.value(QLatin1String("Survey_Name")).toString().trimmed();
    const QString faultKey = faultName;

    auto it = byFault.find(faultKey);
    if (it == byFault.end()) {
      FaultAccumulator acc;
      acc.data.faultName = faultName;
      acc.data.surveyName = surveyName;
      acc.data.xMin = acc.data.yMin = acc.data.zMin = std::numeric_limits<double>::max();
      acc.data.xMax = acc.data.yMax = acc.data.zMax = std::numeric_limits<double>::lowest();
      it = byFault.insert(faultKey, std::move(acc));
      faultOrder.append(faultKey);
    } else if (it->data.surveyName.isEmpty() && !surveyName.isEmpty()) {
      it->data.surveyName = surveyName;
    }

    Vdb3DFaultPoint pt;
    pt.x = x;
    pt.y = y;
    pt.z = z;
    double lon = 0.0, lat = 0.0;
    if (readNumber(obj.value(QLatin1String("Longitude")), &lon, nullptr) &&
        readNumber(obj.value(QLatin1String("Latitude")), &lat, nullptr)) {
      pt.lon = lon;
      pt.lat = lat;
      pt.hasLonLat = true;
    }
    const auto readTextId = [](const QJsonValue &v) -> QString {
      if (v.isString()) return v.toString().trimmed();
      if (v.isDouble() && std::isfinite(v.toDouble()))
        return QString::number(static_cast<qint64>(std::llround(v.toDouble())));
      return {};
    };
    pt.inlineId = readTextId(obj.value(QLatin1String("Inline")));
    pt.crosslineId = readTextId(obj.value(QLatin1String("Crossline")));

    Vdb3DFaultStick &stick = it->grouped[sid];
    if (stick.stickId.isEmpty())
      stick.stickId = sid;
    stick.points.append(std::move(pt));

    it->data.xMin = std::min(it->data.xMin, x);
    it->data.xMax = std::max(it->data.xMax, x);
    it->data.yMin = std::min(it->data.yMin, y);
    it->data.yMax = std::max(it->data.yMax, y);
    it->data.zMin = std::min(it->data.zMin, z);
    it->data.zMax = std::max(it->data.zMax, z);
    ++it->data.pointCount;
  }

  QVector<Vdb3DFaultData> result;
  result.reserve(faultOrder.size());
  for (const QString &key : faultOrder) {
    FaultAccumulator &acc = byFault[key];
    for (auto it = acc.grouped.begin(); it != acc.grouped.end(); ++it)
      acc.data.sticks.append(std::move(it.value()));
    if (acc.data.sticks.size() < 2) {
      const QString label = acc.data.faultName.isEmpty() ? QStringLiteral("<未命名>") : acc.data.faultName;
      return paleo::Result<QVector<Vdb3DFaultData>>::error(
          QStringLiteral("vdb3dfault.too_few_sticks"),
          QStringLiteral("断层 %1 的有效三维断层棒不足 2 根（当前 %2 根）")
              .arg(label)
              .arg(acc.data.sticks.size()));
    }
    result.append(std::move(acc.data));
  }

  return paleo::Result<QVector<Vdb3DFaultData>>::ok(std::move(result));
}

paleo::Result<Vdb3DFaultData> parseVdb3DFaultJson(const QByteArray &jsonBytes)
{
  const auto multi = parseVdb3DFaultJsonMulti(jsonBytes);
  if (!multi)
    return paleo::Result<Vdb3DFaultData>::error(multi.code(), multi.message(), multi.context());

  const QVector<Vdb3DFaultData> &faults = multi.value();
  if (faults.size() > 1) {
    QStringList names;
    names.reserve(faults.size());
    for (const Vdb3DFaultData &f : faults)
      names.append(f.faultName.isEmpty() ? QStringLiteral("<未命名>") : f.faultName);
    return paleo::Result<Vdb3DFaultData>::error(
        QStringLiteral("vdb3dfault.multiple_faults"),
        QStringLiteral("三维断层 JSON 包含 %1 条不同断层（%2），请拆分为单断层或改用多断层解析接口")
            .arg(faults.size())
            .arg(names.join(QStringLiteral("、"))));
  }

  return paleo::Result<Vdb3DFaultData>::ok(faults.first());
}

} // namespace paleo::io::vdbrecords
