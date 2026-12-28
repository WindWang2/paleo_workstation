// 层：数据
// io 角色：解析
#include "vdbgeologyrecords.h"

#include "../domain/wellnumeric.h"

#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>

#include <algorithm>
#include <cmath>
#include <limits>

namespace paleo::io::vdbgeo {
namespace {

bool readNum(const QJsonValue &v, double *out, bool *isSentinel = nullptr) {
  if (isSentinel) *isSentinel = false;
  double d = 0.0;
  if (v.isDouble()) d = v.toDouble();
  else if (v.isString()) {
    bool ok = false;
    d = v.toString().trimmed().toDouble(&ok);
    if (!ok) return false;
  } else return false;
  if (!std::isfinite(d)) return false;
  if (paleo::wellnumeric::isNull(d)) {
    if (isSentinel) *isSentinel = true;
    return false;
  }
  if (out) *out = d;
  return true;
}

QString readIdText(const QJsonValue &v) {
  if (v.isString()) return v.toString().trimmed();
  if (v.isDouble()) {
    const double d = v.toDouble();
    if (!std::isfinite(d)) return {};
    return QString::number(static_cast<qint64>(std::llround(d)));
  }
  return {};
}

bool sameCoord(const VdbPolygonVertex &a, const VdbPolygonVertex &b) {
  const auto close = [](double u, double v) { return std::abs(u - v) <= 1e-9; };
  if (a.hasXY && b.hasXY) return close(a.x, b.x) && close(a.y, b.y);
  if (a.hasLonLat && b.hasLonLat) return close(a.lon, b.lon) && close(a.lat, b.lat);
  return false;
}

} // namespace

bool isVdbHorizonCode(const QString &c) {
  return c == QLatin1String("VDB_313") || c == QLatin1String("VDB_314") ||
         c == QLatin1String("VDB_315") || c == QLatin1String("VDB_316");
}

bool isVdbFaultCode(const QString &c) {
  return c == QLatin1String("VDB_301") || c == QLatin1String("VDB_302") ||
         c == QLatin1String("VDB_303") || c == QLatin1String("VDB_304");
}

bool isVdbFaultPolygonCode(const QString &c) {
  return c == QLatin1String("VDB_308") || c == QLatin1String("VDB_2208");
}

bool isVdbHorizonGridCode(const QString &c) {
  return c == QLatin1String("VDB_305") || c == QLatin1String("VDB_306");
}

bool isVdbSeismicCode(const QString &c) {
  return c == QLatin1String("VDB_2067") || c == QLatin1String("VDB_2201");
}

bool isVdbWaveletCode(const QString &c) {
  return c == QLatin1String("VDB_2217") || c == QLatin1String("VDB_2268");
}

paleo::Result<VdbHorizonData> parseVdbHorizonJson(const QString &typeCode, const QByteArray &jsonBytes,
                                                  bool strictVdb314UntypedFields) {
  if (!isVdbHorizonCode(typeCode))
    return paleo::Result<VdbHorizonData>::error(QStringLiteral("vdbgeo.bad_code"),
                                                QStringLiteral("不支持的层位数据集编码：%1").arg(typeCode));
  QJsonParseError pe;
  const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &pe);
  if (pe.error != QJsonParseError::NoError || !doc.isArray() || doc.array().isEmpty())
    return paleo::Result<VdbHorizonData>::error(QStringLiteral("vdbgeo.horizon_parse"),
                                                QStringLiteral("解释层位 JSON 必须为非空数组"));
  VdbHorizonData out;
  out.typeCode = typeCode;
  const bool isDepth = typeCode == QLatin1String("VDB_314") || typeCode == QLatin1String("VDB_316");
  out.verticalDomain = isDepth ? paleo::fault::VerticalDomain::Depth : paleo::fault::VerticalDomain::TwtMs;
  out.dimension = (typeCode == QLatin1String("VDB_315") || typeCode == QLatin1String("VDB_316")) ? 2 : 3;
  out.zUnit = isDepth ? QStringLiteral("m") : QStringLiteral("ms");
  out.zMin = std::numeric_limits<double>::max();
  out.zMax = std::numeric_limits<double>::lowest();

  const QJsonArray arr = doc.array();
  out.points.reserve(arr.size());
  for (int i = 0; i < arr.size(); ++i) {
    if (!arr[i].isObject())
      return paleo::Result<VdbHorizonData>::error(QStringLiteral("vdbgeo.invalid_row"),
                                                  QStringLiteral("第 %1 条层位记录不是 JSON 对象").arg(i + 1));
    const QJsonObject o = arr[i].toObject();
    if (strictVdb314UntypedFields && typeCode == QLatin1String("VDB_314")) {
      for (const char *k : {"Inline", "Crossline", "Survey_Name"}) {
        const QJsonValue val = o.value(QLatin1String(k));
        if (!val.isUndefined() && !val.isNull() && !val.toString().trimmed().isEmpty())
          return paleo::Result<VdbHorizonData>::error(
              QStringLiteral("vdbgeo.vdb314_untyped_field"),
              QStringLiteral("VDB_314 字段 %1 线格式类型待平台确认，当前严格模式下拒绝非空值").arg(QLatin1String(k)));
      }
    }
    VdbHorizonPoint pt;
    bool sz = false;
    if (!readNum(o.value(QLatin1String("Z")), &pt.z, &sz))
      return paleo::Result<VdbHorizonData>::error(
          QStringLiteral("vdbgeo.bad_z"),
          QStringLiteral("第 %1 条层位记录缺少合法 Z 值%2").arg(i + 1).arg(sz ? QStringLiteral("（空值哨兵）") : QString()));
    double x = 0, y = 0, lon = 0, lat = 0;
    pt.hasXY = readNum(o.value(QLatin1String("X")), &x) && readNum(o.value(QLatin1String("Y")), &y);
    pt.hasLonLat = readNum(o.value(QLatin1String("Longitude")), &lon) && readNum(o.value(QLatin1String("Latitude")), &lat);
    if (!pt.hasXY && !pt.hasLonLat)
      return paleo::Result<VdbHorizonData>::error(QStringLiteral("vdbgeo.bad_coord"),
                                                  QStringLiteral("第 %1 条层位记录缺少 X/Y 或经纬度").arg(i + 1));
    pt.x = x; pt.y = y; pt.lon = lon; pt.lat = lat;
    if (out.strataName.isEmpty()) out.strataName = o.value(QLatin1String("Strata_Name")).toString().trimmed();
    pt.surveyOrLine = out.dimension == 2 ? o.value(QLatin1String("Line_Name")).toString().trimmed()
                                         : o.value(QLatin1String("Survey_Name")).toString().trimmed();
    pt.inlineId = readIdText(o.contains(QLatin1String("Inline")) ? o.value(QLatin1String("Inline"))
                                                                 : o.value(QLatin1String("Line")));
    pt.xlineOrTrace = readIdText(out.dimension == 2 ? o.value(QLatin1String("Trace"))
                                                    : (o.contains(QLatin1String("Crossline")) ? o.value(QLatin1String("Crossline"))
                                                                                               : o.value(QLatin1String("Xline"))));
    out.zMin = std::min(out.zMin, pt.z);
    out.zMax = std::max(out.zMax, pt.z);
    out.points.append(std::move(pt));
  }
  return paleo::Result<VdbHorizonData>::ok(std::move(out));
}

paleo::Result<QByteArray> encodeVdbHorizonJson(const VdbHorizonData &data) {
  if (!isVdbHorizonCode(data.typeCode) || data.points.isEmpty())
    return paleo::Result<QByteArray>::error(QStringLiteral("vdbgeo.horizon_empty"), QStringLiteral("无可导出的解释层位记录"));
  QJsonArray arr;
  for (const auto &pt : data.points) {
    QJsonObject o;
    if (!data.strataName.isEmpty()) o.insert(QStringLiteral("Strata_Name"), data.strataName);
    if (pt.hasXY) { o.insert(QStringLiteral("X"), pt.x); o.insert(QStringLiteral("Y"), pt.y); }
    if (pt.hasLonLat) { o.insert(QStringLiteral("Longitude"), pt.lon); o.insert(QStringLiteral("Latitude"), pt.lat); }
    o.insert(QStringLiteral("Z"), pt.z);
    if (data.dimension == 2) {
      if (!pt.surveyOrLine.isEmpty()) o.insert(QStringLiteral("Line_Name"), pt.surveyOrLine);
      if (!pt.xlineOrTrace.isEmpty()) o.insert(QStringLiteral("Trace"), pt.xlineOrTrace);
      if (!pt.inlineId.isEmpty()) o.insert(QStringLiteral("Line"), pt.inlineId);
    } else if (data.typeCode != QLatin1String("VDB_314")) {
      if (!pt.surveyOrLine.isEmpty()) o.insert(QStringLiteral("Survey_Name"), pt.surveyOrLine);
      if (!pt.inlineId.isEmpty()) o.insert(QStringLiteral("Inline"), pt.inlineId);
      if (!pt.xlineOrTrace.isEmpty()) o.insert(QStringLiteral("Crossline"), pt.xlineOrTrace);
    }
    arr.append(o);
  }
  return paleo::Result<QByteArray>::ok(QJsonDocument(arr).toJson(QJsonDocument::Compact) + '\n');
}

QByteArray horizonToScatterText(const VdbHorizonData &data) {
  QString out;
  out += QStringLiteral("# Horizon : %1\n").arg(data.strataName.isEmpty() ? data.typeCode : data.strataName);
  out += QStringLiteral("# VerticalDomain : %1\n").arg(data.zUnit);
  out += QStringLiteral("# Dimension : %1D\n").arg(data.dimension);
  out += QStringLiteral("X\tY\tZ\tInline\tCrossline\n");
  for (const auto &pt : data.points) {
    const double cx = pt.hasXY ? pt.x : pt.lon;
    const double cy = pt.hasXY ? pt.y : pt.lat;
    out += QStringLiteral("%1\t%2\t%3\t%4\t%5\n")
               .arg(QString::number(cx, 'f', pt.hasXY ? 3 : 6),
                    QString::number(cy, 'f', pt.hasXY ? 3 : 6),
                    QString::number(pt.z, 'f', 2),
                    pt.inlineId.isEmpty() ? QStringLiteral("0") : pt.inlineId,
                    pt.xlineOrTrace.isEmpty() ? QStringLiteral("0") : pt.xlineOrTrace);
  }
  return out.toUtf8();
}

QByteArray horizonToGeoJson(const VdbHorizonData &data) {
  QJsonArray features;
  for (const auto &pt : data.points) {
    const double cx = pt.hasXY ? pt.x : pt.lon;
    const double cy = pt.hasXY ? pt.y : pt.lat;
    QJsonObject props{
        {QStringLiteral("typeCode"), data.typeCode},
        {QStringLiteral("strataName"), data.strataName},
        {QStringLiteral("verticalDomain"), data.verticalDomain == paleo::fault::VerticalDomain::Depth ? QStringLiteral("depth") : QStringLiteral("time")},
        {QStringLiteral("zUnit"), data.zUnit},
        {QStringLiteral("dimension"), data.dimension},
        {QStringLiteral("z"), pt.z},
    };
    if (!pt.surveyOrLine.isEmpty()) props.insert(QStringLiteral("surveyOrLine"), pt.surveyOrLine);
    if (!pt.inlineId.isEmpty()) props.insert(QStringLiteral("inline"), pt.inlineId);
    if (!pt.xlineOrTrace.isEmpty()) props.insert(QStringLiteral("xlineOrTrace"), pt.xlineOrTrace);
    features.append(QJsonObject{
        {QStringLiteral("type"), QStringLiteral("Feature")},
        {QStringLiteral("geometry"), QJsonObject{{QStringLiteral("type"), QStringLiteral("Point")},
                                                 {QStringLiteral("coordinates"), QJsonArray{cx, cy, pt.z}}}},
        {QStringLiteral("properties"), props}});
  }
  return QJsonDocument(QJsonObject{{QStringLiteral("type"), QStringLiteral("FeatureCollection")},
                                   {QStringLiteral("features"), features}})
      .toJson(QJsonDocument::Compact);
}

paleo::Result<QVector<VdbFaultData>> parseVdbFaultJson(const QString &typeCode, const QByteArray &jsonBytes) {
  if (!isVdbFaultCode(typeCode))
    return paleo::Result<QVector<VdbFaultData>>::error(QStringLiteral("vdbgeo.bad_code"),
                                                       QStringLiteral("不支持的断层数据集编码：%1").arg(typeCode));
  QJsonParseError pe;
  const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &pe);
  if (pe.error != QJsonParseError::NoError || !doc.isArray() || doc.array().isEmpty())
    return paleo::Result<QVector<VdbFaultData>>::error(QStringLiteral("vdbgeo.fault_parse"),
                                                       QStringLiteral("断层 JSON 必须为非空数组"));
  const bool isDepth = typeCode == QLatin1String("VDB_302") || typeCode == QLatin1String("VDB_304");
  const int dim = (typeCode == QLatin1String("VDB_303") || typeCode == QLatin1String("VDB_304")) ? 2 : 3;
  const QString zUnit = isDepth ? QStringLiteral("m") : QStringLiteral("ms");

  struct Acc { VdbFaultData data; QMap<QString, VdbFaultStick> sticks; };
  QVector<QString> order;
  QHash<QString, Acc> byFault;
  const QJsonArray arr = doc.array();
  for (int i = 0; i < arr.size(); ++i) {
    if (!arr[i].isObject())
      return paleo::Result<QVector<VdbFaultData>>::error(QStringLiteral("vdbgeo.invalid_row"),
                                                         QStringLiteral("第 %1 条断层记录不是对象").arg(i + 1));
    const QJsonObject o = arr[i].toObject();
    VdbFaultPoint pt;
    bool sz = false;
    if (!readNum(o.value(QLatin1String("Z")), &pt.z, &sz))
      return paleo::Result<QVector<VdbFaultData>>::error(
          QStringLiteral("vdbgeo.bad_z"),
          QStringLiteral("第 %1 条断层记录缺少合法 Z%2").arg(i + 1).arg(sz ? QStringLiteral("（空值哨兵）") : QString()));
    double x = 0, y = 0, lon = 0, lat = 0;
    pt.hasXY = readNum(o.value(QLatin1String("X")), &x) && readNum(o.value(QLatin1String("Y")), &y);
    pt.hasLonLat = readNum(o.value(QLatin1String("Longitude")), &lon) && readNum(o.value(QLatin1String("Latitude")), &lat);
    if (!pt.hasXY && !pt.hasLonLat)
      return paleo::Result<QVector<VdbFaultData>>::error(QStringLiteral("vdbgeo.bad_coord"),
                                                         QStringLiteral("第 %1 条断层记录缺少 X/Y 或经纬度").arg(i + 1));
    pt.x = x; pt.y = y; pt.lon = lon; pt.lat = lat;
    pt.inlineOrLine = readIdText(o.contains(QLatin1String("Inline")) ? o.value(QLatin1String("Inline"))
                                                                     : o.value(QLatin1String("Line")));
    pt.xlineOrTrace = readIdText(dim == 2 ? o.value(QLatin1String("Trace")) : o.value(QLatin1String("Crossline")));
    const QString sid = readIdText(o.value(QLatin1String("Index")));
    if (sid.isEmpty())
      return paleo::Result<QVector<VdbFaultData>>::error(QStringLiteral("vdbgeo.missing_index"),
                                                         QStringLiteral("第 %1 条断层记录缺少合法 Index").arg(i + 1));
    const QString fname = o.value(QLatin1String("Fault_Name")).toString().trimmed();
    const QString sname = dim == 2 ? o.value(QLatin1String("Line_Name")).toString().trimmed()
                                   : o.value(QLatin1String("Survey_Name")).toString().trimmed();
    auto it = byFault.find(fname);
    if (it == byFault.end()) {
      Acc a;
      a.data.typeCode = typeCode;
      a.data.faultName = fname;
      a.data.surveyOrLine = sname;
      a.data.verticalDomain = isDepth ? paleo::fault::VerticalDomain::Depth : paleo::fault::VerticalDomain::TwtMs;
      a.data.dimension = dim;
      a.data.zUnit = zUnit;
      a.data.xMin = a.data.yMin = a.data.zMin = std::numeric_limits<double>::max();
      a.data.xMax = a.data.yMax = a.data.zMax = std::numeric_limits<double>::lowest();
      it = byFault.insert(fname, std::move(a));
      order.append(fname);
    } else if (it->data.surveyOrLine.isEmpty() && !sname.isEmpty()) {
      it->data.surveyOrLine = sname;
    }
    VdbFaultStick &st = it->sticks[sid];
    if (st.stickId.isEmpty()) { st.stickId = sid; st.surveyOrLine = sname; }
    const double cx = pt.hasXY ? pt.x : pt.lon;
    const double cy = pt.hasXY ? pt.y : pt.lat;
    it->data.xMin = std::min(it->data.xMin, cx);
    it->data.xMax = std::max(it->data.xMax, cx);
    it->data.yMin = std::min(it->data.yMin, cy);
    it->data.yMax = std::max(it->data.yMax, cy);
    it->data.zMin = std::min(it->data.zMin, pt.z);
    it->data.zMax = std::max(it->data.zMax, pt.z);
    st.points.append(std::move(pt));
    ++it->data.pointCount;
  }
  QVector<VdbFaultData> out;
  for (const QString &k : order) {
    Acc &a = byFault[k];
    for (auto it = a.sticks.begin(); it != a.sticks.end(); ++it) a.data.sticks.append(std::move(it.value()));
    out.append(std::move(a.data));
  }
  return paleo::Result<QVector<VdbFaultData>>::ok(std::move(out));
}

paleo::Result<QByteArray> encodeVdbFaultJson(const QVector<VdbFaultData> &faults) {
  if (faults.isEmpty())
    return paleo::Result<QByteArray>::error(QStringLiteral("vdbgeo.fault_empty"), QStringLiteral("无可导出的断层记录"));
  QJsonArray arr;
  for (const auto &f : faults) {
    for (const auto &st : f.sticks) {
      bool okIdx = false;
      const double idxNum = st.stickId.toDouble(&okIdx);
      for (const auto &pt : st.points) {
        QJsonObject o;
        if (!f.faultName.isEmpty()) o.insert(QStringLiteral("Fault_Name"), f.faultName);
        if (okIdx) o.insert(QStringLiteral("Index"), idxNum);
        else o.insert(QStringLiteral("Index"), st.stickId);
        if (pt.hasXY) { o.insert(QStringLiteral("X"), pt.x); o.insert(QStringLiteral("Y"), pt.y); }
        if (pt.hasLonLat) { o.insert(QStringLiteral("Longitude"), pt.lon); o.insert(QStringLiteral("Latitude"), pt.lat); }
        o.insert(QStringLiteral("Z"), pt.z);
        const QString sname = st.surveyOrLine.isEmpty() ? f.surveyOrLine : st.surveyOrLine;
        if (f.dimension == 2) {
          if (!sname.isEmpty()) o.insert(QStringLiteral("Line_Name"), sname);
          if (!pt.inlineOrLine.isEmpty()) o.insert(QStringLiteral("Line"), pt.inlineOrLine);
          if (!pt.xlineOrTrace.isEmpty()) o.insert(QStringLiteral("Trace"), pt.xlineOrTrace);
        } else {
          if (!sname.isEmpty()) o.insert(QStringLiteral("Survey_Name"), sname);
          if (!pt.inlineOrLine.isEmpty()) o.insert(QStringLiteral("Inline"), pt.inlineOrLine);
          if (!pt.xlineOrTrace.isEmpty()) o.insert(QStringLiteral("Crossline"), pt.xlineOrTrace);
        }
        arr.append(o);
      }
    }
  }
  return paleo::Result<QByteArray>::ok(QJsonDocument(arr).toJson(QJsonDocument::Compact) + '\n');
}

QByteArray faultsToGeoJson(const QVector<VdbFaultData> &faults) {
  QJsonArray features;
  for (const auto &f : faults) {
    for (const auto &st : f.sticks) {
      if (st.points.isEmpty()) continue;
      QJsonArray coords;
      for (const auto &pt : st.points) {
        coords.append(QJsonArray{pt.hasXY ? pt.x : pt.lon, pt.hasXY ? pt.y : pt.lat, pt.z});
      }
      QJsonObject geom = coords.size() >= 2
                             ? QJsonObject{{QStringLiteral("type"), QStringLiteral("LineString")}, {QStringLiteral("coordinates"), coords}}
                             : QJsonObject{{QStringLiteral("type"), QStringLiteral("Point")}, {QStringLiteral("coordinates"), coords.first()}};
      features.append(QJsonObject{
          {QStringLiteral("type"), QStringLiteral("Feature")},
          {QStringLiteral("geometry"), geom},
          {QStringLiteral("properties"), QJsonObject{
              {QStringLiteral("typeCode"), f.typeCode},
              {QStringLiteral("faultName"), f.faultName},
              {QStringLiteral("stickId"), st.stickId},
              {QStringLiteral("surveyOrLine"), st.surveyOrLine.isEmpty() ? f.surveyOrLine : st.surveyOrLine},
              {QStringLiteral("verticalDomain"), f.verticalDomain == paleo::fault::VerticalDomain::Depth ? QStringLiteral("depth") : QStringLiteral("time")},
              {QStringLiteral("zUnit"), f.zUnit},
              {QStringLiteral("dimension"), f.dimension}}}});
    }
  }
  return QJsonDocument(QJsonObject{{QStringLiteral("type"), QStringLiteral("FeatureCollection")},
                                   {QStringLiteral("features"), features}})
      .toJson(QJsonDocument::Compact);
}

paleo::Result<QVector<VdbFaultPolygon>> parseVdbFaultPolygonJson(const QString &typeCode,
                                                                 const QByteArray &jsonBytes) {
  QJsonParseError pe;
  const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &pe);
  if (pe.error != QJsonParseError::NoError || !doc.isArray() || doc.array().isEmpty())
    return paleo::Result<QVector<VdbFaultPolygon>>::error(QStringLiteral("vdbgeo.poly_parse"),
                                                          QStringLiteral("断层多边形 JSON 必须为非空数组"));
  QVector<QString> order;
  QHash<QString, VdbFaultPolygon> byKey;
  const QJsonArray arr = doc.array();
  for (int i = 0; i < arr.size(); ++i) {
    if (!arr[i].isObject())
      return paleo::Result<QVector<VdbFaultPolygon>>::error(QStringLiteral("vdbgeo.invalid_row"),
                                                            QStringLiteral("第 %1 条断层多边形记录不是对象").arg(i + 1));
    const QJsonObject o = arr[i].toObject();
    const QString idx = readIdText(o.value(QLatin1String("Index")));
    if (idx.isEmpty())
      return paleo::Result<QVector<VdbFaultPolygon>>::error(QStringLiteral("vdbgeo.missing_index"),
                                                            QStringLiteral("第 %1 条断层多边形记录缺少 Index").arg(i + 1));
    VdbPolygonVertex vx;
    double x = 0, y = 0, z = 0, lon = 0, lat = 0;
    vx.hasXY = readNum(o.value(QLatin1String("X")), &x) && readNum(o.value(QLatin1String("Y")), &y);
    vx.hasLonLat = readNum(o.value(QLatin1String("Longitude")), &lon) && readNum(o.value(QLatin1String("Latitude")), &lat);
    vx.hasZ = readNum(o.value(QLatin1String("Z")), &z);
    if (!vx.hasXY && !vx.hasLonLat)
      return paleo::Result<QVector<VdbFaultPolygon>>::error(QStringLiteral("vdbgeo.bad_coord"),
                                                            QStringLiteral("第 %1 条断层多边形记录缺少坐标").arg(i + 1));
    vx.x = x; vx.y = y; vx.z = z; vx.lon = lon; vx.lat = lat;
    const QString fname = o.value(QLatin1String("Fault_Name")).toString().trimmed();
    const QString sname = o.value(QLatin1String("Strata_Name")).toString().trimmed();
    const QString key = sname + QLatin1Char('|') + fname + QLatin1Char('|') + idx;
    auto it = byKey.find(key);
    if (it == byKey.end()) {
      VdbFaultPolygon p;
      p.typeCode = typeCode;
      p.strataName = sname;
      p.faultName = fname;
      p.faultProperty = o.value(QLatin1String("Fault_Property")).toString().trimmed();
      p.indexId = idx;
      it = byKey.insert(key, std::move(p));
      order.append(key);
    }
    it->vertices.append(vx);
  }
  QVector<VdbFaultPolygon> out;
  for (const QString &k : order) {
    VdbFaultPolygon p = byKey.take(k);
    if (p.vertices.size() >= 3) p.closed = sameCoord(p.vertices.first(), p.vertices.last());
    out.append(std::move(p));
  }
  return paleo::Result<QVector<VdbFaultPolygon>>::ok(std::move(out));
}

paleo::Result<QByteArray> encodeVdbFaultPolygonJson(const QVector<VdbFaultPolygon> &polygons) {
  if (polygons.isEmpty())
    return paleo::Result<QByteArray>::error(QStringLiteral("vdbgeo.poly_empty"), QStringLiteral("无可导出的断层多边形"));
  QJsonArray arr;
  for (const auto &p : polygons) {
    bool okIdx = false;
    const int idxInt = p.indexId.toInt(&okIdx);
    for (const auto &v : p.vertices) {
      QJsonObject o;
      if (!p.strataName.isEmpty()) o.insert(QStringLiteral("Strata_Name"), p.strataName);
      if (!p.faultName.isEmpty()) o.insert(QStringLiteral("Fault_Name"), p.faultName);
      if (!p.faultProperty.isEmpty()) o.insert(QStringLiteral("Fault_Property"), p.faultProperty);
      o.insert(QStringLiteral("Index"), okIdx ? QJsonValue(idxInt) : QJsonValue(p.indexId));
      if (v.hasXY) { o.insert(QStringLiteral("X"), v.x); o.insert(QStringLiteral("Y"), v.y); }
      if (v.hasLonLat) { o.insert(QStringLiteral("Longitude"), v.lon); o.insert(QStringLiteral("Latitude"), v.lat); }
      if (v.hasZ) o.insert(QStringLiteral("Z"), v.z);
      arr.append(o);
    }
  }
  return paleo::Result<QByteArray>::ok(QJsonDocument(arr).toJson(QJsonDocument::Compact) + '\n');
}

paleo::Result<QByteArray> faultPolygonsToGeoJson(const QVector<VdbFaultPolygon> &polygons, bool preferLonLat) {
  if (polygons.isEmpty())
    return paleo::Result<QByteArray>::error(QStringLiteral("vdbgeo.poly_empty"), QStringLiteral("无可导出的断层多边形"));
  QJsonArray features;
  for (const auto &p : polygons) {
    if (p.vertices.size() < 3)
      return paleo::Result<QByteArray>::error(QStringLiteral("vdbgeo.poly_too_few"),
                                              QStringLiteral("断层多边形 %1 顶点数不足 3").arg(p.faultName));
    QJsonArray ring;
    auto pushV = [&](const VdbPolygonVertex &v) {
      const bool useLL = preferLonLat ? v.hasLonLat : !v.hasXY;
      const double x = useLL ? v.lon : v.x;
      const double y = useLL ? v.lat : v.y;
      ring.append(v.hasZ ? QJsonArray{x, y, v.z} : QJsonArray{x, y});
    };
    for (const auto &v : p.vertices) pushV(v);
    if (!sameCoord(p.vertices.first(), p.vertices.last())) pushV(p.vertices.first());
    QJsonArray polyCoords;
    polyCoords.append(ring);
    features.append(QJsonObject{
        {QStringLiteral("type"), QStringLiteral("Feature")},
        {QStringLiteral("geometry"), QJsonObject{{QStringLiteral("type"), QStringLiteral("Polygon")},
                                                 {QStringLiteral("coordinates"), polyCoords}}},
        {QStringLiteral("properties"), QJsonObject{
            {QStringLiteral("typeCode"), p.typeCode},
            {QStringLiteral("strataName"), p.strataName},
            {QStringLiteral("faultName"), p.faultName},
            {QStringLiteral("faultProperty"), p.faultProperty},
            {QStringLiteral("index"), p.indexId},
            {QStringLiteral("closed_input"), p.closed}}}});
  }
  return paleo::Result<QByteArray>::ok(
      QJsonDocument(QJsonObject{{QStringLiteral("type"), QStringLiteral("FeatureCollection")},
                                {QStringLiteral("features"), features}})
          .toJson(QJsonDocument::Compact) + '\n');
}

paleo::Result<QVector<VdbFaultPolygon>> faultPolygonsFromGeoJson(const QByteArray &geoJsonBytes,
                                                                 const QString &typeCode) {
  QJsonParseError pe;
  const QJsonDocument doc = QJsonDocument::fromJson(geoJsonBytes, &pe);
  if (pe.error != QJsonParseError::NoError || !doc.isObject())
    return paleo::Result<QVector<VdbFaultPolygon>>::error(QStringLiteral("vdbgeo.geojson_parse"),
                                                          QStringLiteral("GeoJSON 解析失败"));
  const QJsonArray features = doc.object().value(QLatin1String("features")).toArray();
  QVector<VdbFaultPolygon> out;
  for (int i = 0; i < features.size(); ++i) {
    const QJsonObject f = features[i].toObject();
    const QJsonObject props = f.value(QLatin1String("properties")).toObject();
    const QJsonArray rings = f.value(QLatin1String("geometry")).toObject().value(QLatin1String("coordinates")).toArray();
    if (rings.isEmpty()) continue;
    const QJsonArray ring = rings.first().toArray();
    if (ring.size() < 3) continue;
    VdbFaultPolygon p;
    p.typeCode = props.value(QLatin1String("typeCode")).toString(typeCode);
    p.strataName = props.value(QLatin1String("strataName")).toString();
    p.faultName = props.value(QLatin1String("faultName")).toString();
    p.faultProperty = props.value(QLatin1String("faultProperty")).toString();
    p.indexId = props.value(QLatin1String("index")).toString(QString::number(i + 1));
    for (const auto &cv : ring) {
      const QJsonArray c = cv.toArray();
      if (c.size() < 2) continue;
      VdbPolygonVertex v;
      const double x = c[0].toDouble(), y = c[1].toDouble();
      if (std::abs(x) <= 180.0 && std::abs(y) <= 90.0) { v.hasLonLat = true; v.lon = x; v.lat = y; }
      else { v.hasXY = true; v.x = x; v.y = y; }
      if (c.size() >= 3) { v.hasZ = true; v.z = c[2].toDouble(); }
      p.vertices.append(v);
    }
    p.closed = p.vertices.size() >= 4 && sameCoord(p.vertices.first(), p.vertices.last());
    out.append(std::move(p));
  }
  if (out.isEmpty())
    return paleo::Result<QVector<VdbFaultPolygon>>::error(QStringLiteral("vdbgeo.geojson_empty"),
                                                          QStringLiteral("GeoJSON 中没有有效断层多边形"));
  return paleo::Result<QVector<VdbFaultPolygon>>::ok(std::move(out));
}

paleo::Result<VdbHorizonGrid> parseVdbHorizonGridJson(const QString &typeCode, const QByteArray &jsonBytes) {
  if (!isVdbHorizonGridCode(typeCode))
    return paleo::Result<VdbHorizonGrid>::error(QStringLiteral("vdbgeo.bad_code"),
                                                QStringLiteral("不支持的层位网格编码：%1").arg(typeCode));
  QJsonParseError pe;
  const QJsonDocument doc = QJsonDocument::fromJson(jsonBytes, &pe);
  if (pe.error != QJsonParseError::NoError || !doc.isArray() || doc.array().isEmpty())
    return paleo::Result<VdbHorizonGrid>::error(QStringLiteral("vdbgeo.grid_parse"),
                                                QStringLiteral("层位网格 JSON 必须为非空数组"));
  VdbHorizonGrid g;
  g.typeCode = typeCode;
  const bool isDepth = typeCode == QLatin1String("VDB_306");
  g.verticalDomain = isDepth ? paleo::fault::VerticalDomain::Depth : paleo::fault::VerticalDomain::TwtMs;
  g.zUnit = isDepth ? QStringLiteral("m") : QStringLiteral("ms");
  g.zMin = std::numeric_limits<double>::max();
  g.zMax = std::numeric_limits<double>::lowest();
  for (const auto &v : doc.array()) {
    const QJsonObject o = v.toObject();
    if (g.horizonName.isEmpty())
      g.horizonName = o.value(QLatin1String("Strata_Name")).toString(o.value(QLatin1String("horizon_name")).toString());
    double il = 0, xl = 0, z = 0, conf = 1.0;
    if (!readNum(o.contains(QLatin1String("Inline")) ? o.value(QLatin1String("Inline")) : o.value(QLatin1String("inline")), &il) ||
        !readNum(o.contains(QLatin1String("Crossline")) ? o.value(QLatin1String("Crossline")) : o.value(QLatin1String("xline")), &xl) ||
        !readNum(o.contains(QLatin1String("Z")) ? o.value(QLatin1String("Z")) : o.value(QLatin1String("value")), &z))
      return paleo::Result<VdbHorizonGrid>::error(QStringLiteral("vdbgeo.grid_bad_cell"),
                                                  QStringLiteral("层位网格单元格缺少合法 Inline/Crossline/Z"));
    readNum(o.value(QLatin1String("confidence")), &conf);
    g.cells.append({int(std::llround(il)), int(std::llround(xl)), z, std::clamp(conf, 0.0, 1.0)});
    g.zMin = std::min(g.zMin, z);
    g.zMax = std::max(g.zMax, z);
  }
  return paleo::Result<VdbHorizonGrid>::ok(std::move(g));
}

paleo::Result<QByteArray> encodeVdbHorizonGridJson(const VdbHorizonGrid &grid) {
  if (grid.cells.isEmpty())
    return paleo::Result<QByteArray>::error(QStringLiteral("vdbgeo.grid_empty"), QStringLiteral("无可导出的层位网格"));
  QJsonArray arr;
  for (const auto &c : grid.cells) {
    QJsonObject o{{QStringLiteral("Inline"), c.inlineNumber},
                  {QStringLiteral("Crossline"), c.crosslineNumber},
                  {QStringLiteral("Z"), c.value},
                  {QStringLiteral("zUnit"), grid.zUnit},
                  {QStringLiteral("confidence"), c.confidence}};
    if (!grid.horizonName.isEmpty()) o.insert(QStringLiteral("Strata_Name"), grid.horizonName);
    arr.append(o);
  }
  return paleo::Result<QByteArray>::ok(QJsonDocument(arr).toJson(QJsonDocument::Compact) + '\n');
}

QByteArray horizonGridToCsv(const VdbHorizonGrid &grid) {
  const QString zCol = grid.verticalDomain == paleo::fault::VerticalDomain::Depth ? QStringLiteral("depth_m")
                                                                                  : QStringLiteral("twt_ms");
  QString out = QStringLiteral("inline,xline,%1,confidence\n").arg(zCol);
  for (const auto &c : grid.cells) {
    out += QStringLiteral("%1,%2,%3,%4\n")
               .arg(c.inlineNumber)
               .arg(c.crosslineNumber)
               .arg(QString::number(c.value, 'f', 3), QString::number(c.confidence, 'f', 3));
  }
  return out.toUtf8();
}

} // namespace paleo::io::vdbgeo
