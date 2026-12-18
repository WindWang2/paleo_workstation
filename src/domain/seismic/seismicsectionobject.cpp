// 层：数据
#include "domain/seismic/seismicsectionobject.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonValue>
#include <QtMath>

#include <algorithm>
#include <cmath>
#include <limits>

namespace paleo::seismicobj {
namespace {

bool optDoubleEqual(double a, double b) {
  const bool na = std::isnan(a);
  const bool nb = std::isnan(b);
  if (na || nb) return na == nb;
  return std::abs(a - b) <= 1e-9 * std::max(1.0, std::max(std::abs(a), std::abs(b)));
}

void writeOptDouble(QJsonObject &obj, const QString &key, double value) {
  if (std::isfinite(value)) obj.insert(key, value);
}

double readOptDouble(const QJsonObject &obj, const QString &key, double fallback = qQNaN()) {
  const auto it = obj.constFind(key);
  if (it == obj.constEnd() || it->isNull() || !it->isDouble()) return fallback;
  return it->toDouble(fallback);
}

QStringList readStringList(const QJsonValue &val) {
  QStringList out;
  for (const auto &v : val.toArray()) {
    const QString s = v.toString();
    if (!s.isEmpty()) out.append(s);
  }
  return out;
}

QJsonArray writeStringList(const QStringList &items) {
  QJsonArray arr;
  for (const QString &s : items) arr.append(s);
  return arr;
}

} // namespace

QString sectionKindToString(SectionKind kind) {
  switch (kind) {
    case SectionKind::Inline: return QStringLiteral("inline");
    case SectionKind::Crossline: return QStringLiteral("crossline");
    case SectionKind::ArbitraryLine: return QStringLiteral("arbitrary");
    case SectionKind::WellLine: return QStringLiteral("well_line");
    case SectionKind::TimeSlice: return QStringLiteral("time_slice");
  }
  return QStringLiteral("arbitrary");
}

SectionKind sectionKindFromString(const QString &text) {
  const QString k = text.trimmed().toLower();
  if (k == QLatin1String("inline")) return SectionKind::Inline;
  if (k == QLatin1String("crossline")) return SectionKind::Crossline;
  if (k == QLatin1String("well_line")) return SectionKind::WellLine;
  if (k == QLatin1String("time_slice")) return SectionKind::TimeSlice;
  return SectionKind::ArbitraryLine;
}

QString sectionKindDisplayName(SectionKind kind) {
  switch (kind) {
    case SectionKind::Inline: return QStringLiteral("Inline");
    case SectionKind::Crossline: return QStringLiteral("Crossline");
    case SectionKind::ArbitraryLine: return QStringLiteral("任意折线");
    case SectionKind::WellLine: return QStringLiteral("连井剖面");
    case SectionKind::TimeSlice: return QStringLiteral("时间切片");
  }
  return QStringLiteral("任意折线");
}

QJsonObject SectionPointMarker::toJsonObject() const {
  QJsonObject obj;
  obj.insert(QStringLiteral("id"), id);
  obj.insert(QStringLiteral("name"), name);
  obj.insert(QStringLiteral("category"), category);
  obj.insert(QStringLiteral("tracePos"), tracePos);
  obj.insert(QStringLiteral("traceFrac"), traceFrac);
  obj.insert(QStringLiteral("distanceM"), distanceM);
  obj.insert(QStringLiteral("twtMs"), twtMs);
  writeOptDouble(obj, QStringLiteral("depthM"), depthM);
  writeOptDouble(obj, QStringLiteral("mapX"), mapX);
  writeOptDouble(obj, QStringLiteral("mapY"), mapY);
  if (!stratumName.isEmpty()) obj.insert(QStringLiteral("stratumName"), stratumName);
  if (!note.isEmpty()) obj.insert(QStringLiteral("note"), note);
  if (!colorHex.isEmpty()) obj.insert(QStringLiteral("colorHex"), colorHex);
  obj.insert(QStringLiteral("visible"), visible);
  return obj;
}

SectionPointMarker SectionPointMarker::fromJsonObject(const QJsonObject &obj) {
  SectionPointMarker m;
  m.id = obj.value(QStringLiteral("id")).toString();
  m.name = obj.value(QStringLiteral("name")).toString();
  m.category = obj.value(QStringLiteral("category")).toString(QStringLiteral("自定义"));
  m.tracePos = obj.value(QStringLiteral("tracePos")).toDouble();
  m.traceFrac = std::clamp(obj.value(QStringLiteral("traceFrac")).toDouble(), 0.0, 1.0);
  m.distanceM = obj.value(QStringLiteral("distanceM")).toDouble();
  m.twtMs = obj.value(QStringLiteral("twtMs")).toDouble();
  m.depthM = readOptDouble(obj, QStringLiteral("depthM"));
  m.mapX = readOptDouble(obj, QStringLiteral("mapX"));
  m.mapY = readOptDouble(obj, QStringLiteral("mapY"));
  m.stratumName = obj.value(QStringLiteral("stratumName")).toString();
  m.note = obj.value(QStringLiteral("note")).toString();
  m.colorHex = obj.value(QStringLiteral("colorHex")).toString(QStringLiteral("#E53935"));
  m.visible = obj.value(QStringLiteral("visible")).toBool(true);
  return m;
}

bool SectionPointMarker::operator==(const SectionPointMarker &other) const {
  return id == other.id && name == other.name && category == other.category &&
         optDoubleEqual(tracePos, other.tracePos) &&
         optDoubleEqual(traceFrac, other.traceFrac) &&
         optDoubleEqual(distanceM, other.distanceM) &&
         optDoubleEqual(twtMs, other.twtMs) &&
         optDoubleEqual(depthM, other.depthM) &&
         optDoubleEqual(mapX, other.mapX) &&
         optDoubleEqual(mapY, other.mapY) &&
         stratumName == other.stratumName && note == other.note &&
         colorHex == other.colorHex && visible == other.visible;
}

QJsonObject SectionStratumAttribute::toJsonObject() const {
  QJsonObject obj;
  obj.insert(QStringLiteral("id"), id);
  if (!horizonId.isEmpty()) obj.insert(QStringLiteral("horizonId"), horizonId);
  obj.insert(QStringLiteral("name"), name);
  if (!topHorizonName.isEmpty()) obj.insert(QStringLiteral("topHorizonName"), topHorizonName);
  if (!bottomHorizonName.isEmpty()) obj.insert(QStringLiteral("bottomHorizonName"), bottomHorizonName);
  if (!lithology.isEmpty()) obj.insert(QStringLiteral("lithology"), lithology);
  if (!facies.isEmpty()) obj.insert(QStringLiteral("facies"), facies);
  writeOptDouble(obj, QStringLiteral("avgTwtMs"), avgTwtMs);
  writeOptDouble(obj, QStringLiteral("thicknessMs"), thicknessMs);
  writeOptDouble(obj, QStringLiteral("thicknessM"), thicknessM);
  if (!colorHex.isEmpty()) obj.insert(QStringLiteral("colorHex"), colorHex);
  if (!properties.isEmpty()) obj.insert(QStringLiteral("properties"), QJsonObject::fromVariantMap(properties));
  return obj;
}

SectionStratumAttribute SectionStratumAttribute::fromJsonObject(const QJsonObject &obj) {
  SectionStratumAttribute s;
  s.id = obj.value(QStringLiteral("id")).toString();
  s.horizonId = obj.value(QStringLiteral("horizonId")).toString();
  s.name = obj.value(QStringLiteral("name")).toString();
  s.topHorizonName = obj.value(QStringLiteral("topHorizonName")).toString();
  s.bottomHorizonName = obj.value(QStringLiteral("bottomHorizonName")).toString();
  s.lithology = obj.value(QStringLiteral("lithology")).toString();
  s.facies = obj.value(QStringLiteral("facies")).toString();
  s.avgTwtMs = readOptDouble(obj, QStringLiteral("avgTwtMs"));
  s.thicknessMs = readOptDouble(obj, QStringLiteral("thicknessMs"));
  s.thicknessM = readOptDouble(obj, QStringLiteral("thicknessM"));
  s.colorHex = obj.value(QStringLiteral("colorHex")).toString(QStringLiteral("#1B73D0"));
  if (obj.value(QStringLiteral("properties")).isObject()) {
    s.properties = obj.value(QStringLiteral("properties")).toObject().toVariantMap();
  }
  return s;
}

bool SectionStratumAttribute::operator==(const SectionStratumAttribute &other) const {
  return id == other.id && horizonId == other.horizonId && name == other.name &&
         topHorizonName == other.topHorizonName && bottomHorizonName == other.bottomHorizonName &&
         lithology == other.lithology && facies == other.facies &&
         optDoubleEqual(avgTwtMs, other.avgTwtMs) &&
         optDoubleEqual(thicknessMs, other.thicknessMs) &&
         optDoubleEqual(thicknessM, other.thicknessM) &&
         colorHex == other.colorHex && properties == other.properties;
}

void SectionPlanarGeometry::recomputeMetrics() {
  cumulativeDistancesM.clear();
  totalLengthM = 0.0;
  azimuthDeg = 0.0;
  if (polyline.isEmpty()) return;

  cumulativeDistancesM.reserve(polyline.size());
  cumulativeDistancesM.append(0.0);
  for (int i = 1; i < polyline.size(); ++i) {
    const double dx = polyline.at(i).first - polyline.at(i - 1).first;
    const double dy = polyline.at(i).second - polyline.at(i - 1).second;
    const double seg = std::hypot(dx, dy);
    totalLengthM += std::isfinite(seg) ? seg : 0.0;
    cumulativeDistancesM.append(totalLengthM);
  }
  if (polyline.size() >= 2) {
    const double dx = polyline.last().first - polyline.first().first;
    const double dy = polyline.last().second - polyline.first().second;
    if (std::hypot(dx, dy) > 1e-12) {
      // 地理方位角：正北为 0°、顺时针递增（atan2(dx, dy)）
      double deg = qRadiansToDegrees(std::atan2(dx, dy));
      if (deg < 0.0) deg += 360.0;
      azimuthDeg = deg;
    }
  }
}

bool SectionPlanarGeometry::pointAtFraction(double frac, double *outX, double *outY,
                                            double *outDistM) const {
  if (!isValid()) return false;
  if (cumulativeDistancesM.size() != polyline.size()) {
    SectionPlanarGeometry copy = *this;
    copy.recomputeMetrics();
    return copy.pointAtFraction(frac, outX, outY, outDistM);
  }

  const double f = std::clamp(frac, 0.0, 1.0);
  const double targetDist = f * totalLengthM;
  if (outDistM) *outDistM = targetDist;

  if (totalLengthM <= 1e-12) {
    if (outX) *outX = polyline.first().first;
    if (outY) *outY = polyline.first().second;
    return true;
  }

  for (int i = 1; i < polyline.size(); ++i) {
    const double d0 = cumulativeDistancesM.at(i - 1);
    const double d1 = cumulativeDistancesM.at(i);
    if (targetDist <= d1 || i == polyline.size() - 1) {
      const double seg = std::max(1e-12, d1 - d0);
      const double t = std::clamp((targetDist - d0) / seg, 0.0, 1.0);
      const auto &p0 = polyline.at(i - 1);
      const auto &p1 = polyline.at(i);
      if (outX) *outX = p0.first + t * (p1.first - p0.first);
      if (outY) *outY = p0.second + t * (p1.second - p0.second);
      return true;
    }
  }
  return false;
}

bool SectionPlanarGeometry::projectMapPoint(double x, double y, double *outFrac,
                                            double *outDistM, double *outPerpDistM,
                                            QPair<double, double> *outSnapped) const {
  if (!isValid() || !std::isfinite(x) || !std::isfinite(y)) return false;
  if (cumulativeDistancesM.size() != polyline.size()) {
    SectionPlanarGeometry copy = *this;
    copy.recomputeMetrics();
    return copy.projectMapPoint(x, y, outFrac, outDistM, outPerpDistM, outSnapped);
  }

  double bestPerp = std::numeric_limits<double>::infinity();
  double bestDist = 0.0;
  QPair<double, double> bestPt = polyline.first();

  for (int i = 1; i < polyline.size(); ++i) {
    const auto &a = polyline.at(i - 1);
    const auto &b = polyline.at(i);
    const double vx = b.first - a.first;
    const double vy = b.second - a.second;
    const double len2 = vx * vx + vy * vy;
    double t = 0.0;
    if (len2 > 1e-12) {
      t = std::clamp(((x - a.first) * vx + (y - a.second) * vy) / len2, 0.0, 1.0);
    }
    const double px = a.first + t * vx;
    const double py = a.second + t * vy;
    const double perp = std::hypot(x - px, y - py);
    if (perp < bestPerp) {
      bestPerp = perp;
      bestPt = {px, py};
      const double d0 = cumulativeDistancesM.at(i - 1);
      const double d1 = cumulativeDistancesM.at(i);
      bestDist = d0 + t * (d1 - d0);
    }
  }

  const double frac = totalLengthM > 1e-12 ? std::clamp(bestDist / totalLengthM, 0.0, 1.0) : 0.0;
  if (outFrac) *outFrac = frac;
  if (outDistM) *outDistM = bestDist;
  if (outPerpDistM) *outPerpDistM = bestPerp;
  if (outSnapped) *outSnapped = bestPt;
  return true;
}

QJsonObject SectionPlanarGeometry::toJsonObject() const {
  QJsonObject obj;
  if (!crs.isEmpty()) obj.insert(QStringLiteral("crs"), crs);
  QJsonArray pts;
  for (const auto &pt : polyline) {
    QJsonObject p;
    p.insert(QStringLiteral("x"), pt.first);
    p.insert(QStringLiteral("y"), pt.second);
    pts.append(p);
  }
  obj.insert(QStringLiteral("polyline"), pts);
  QJsonArray dists;
  for (double d : cumulativeDistancesM) dists.append(d);
  obj.insert(QStringLiteral("cumulativeDistancesM"), dists);
  obj.insert(QStringLiteral("totalLengthM"), totalLengthM);
  obj.insert(QStringLiteral("azimuthDeg"), azimuthDeg);
  return obj;
}

SectionPlanarGeometry SectionPlanarGeometry::fromJsonObject(const QJsonObject &obj) {
  SectionPlanarGeometry g;
  g.crs = obj.value(QStringLiteral("crs")).toString();
  for (const auto &val : obj.value(QStringLiteral("polyline")).toArray()) {
    const QJsonObject p = val.toObject();
    g.polyline.append({p.value(QStringLiteral("x")).toDouble(), p.value(QStringLiteral("y")).toDouble()});
  }
  for (const auto &val : obj.value(QStringLiteral("cumulativeDistancesM")).toArray()) {
    g.cumulativeDistancesM.append(val.toDouble());
  }
  g.totalLengthM = obj.value(QStringLiteral("totalLengthM")).toDouble();
  g.azimuthDeg = obj.value(QStringLiteral("azimuthDeg")).toDouble();
  if (g.polyline.size() >= 2 && g.cumulativeDistancesM.size() != g.polyline.size()) {
    g.recomputeMetrics();
  }
  return g;
}

bool SectionPlanarGeometry::operator==(const SectionPlanarGeometry &other) const {
  return crs == other.crs && polyline == other.polyline &&
         cumulativeDistancesM == other.cumulativeDistancesM &&
         optDoubleEqual(totalLengthM, other.totalLengthM) &&
         optDoubleEqual(azimuthDeg, other.azimuthDeg);
}

QJsonObject SectionProfileMeta::toJsonObject() const {
  QJsonObject obj;
  obj.insert(QStringLiteral("kind"), sectionKindToString(kind));
  if (!sourceVolumePath.isEmpty()) obj.insert(QStringLiteral("sourceVolumePath"), sourceVolumePath);
  if (!sourceAssetId.isEmpty()) obj.insert(QStringLiteral("sourceAssetId"), sourceAssetId);
  obj.insert(QStringLiteral("lineIndex"), lineIndex);
  obj.insert(QStringLiteral("traceCount"), traceCount);
  obj.insert(QStringLiteral("sampleCount"), sampleCount);
  obj.insert(QStringLiteral("startTimeMs"), startTimeMs);
  obj.insert(QStringLiteral("sampleIntervalMs"), sampleIntervalMs);
  obj.insert(QStringLiteral("endTimeMs"), endTimeMs);
  obj.insert(QStringLiteral("verticalUnit"), verticalUnit);
  if (!wellIds.isEmpty()) obj.insert(QStringLiteral("wellIds"), writeStringList(wellIds));
  if (!gridPath.isEmpty()) {
    QJsonArray arr;
    for (const auto &pt : gridPath) {
      QJsonObject g;
      g.insert(QStringLiteral("il"), pt.first);
      g.insert(QStringLiteral("xl"), pt.second);
      arr.append(g);
    }
    obj.insert(QStringLiteral("gridPath"), arr);
  }
  return obj;
}

SectionProfileMeta SectionProfileMeta::fromJsonObject(const QJsonObject &obj) {
  SectionProfileMeta m;
  m.kind = sectionKindFromString(obj.value(QStringLiteral("kind")).toString());
  m.sourceVolumePath = obj.value(QStringLiteral("sourceVolumePath")).toString();
  m.sourceAssetId = obj.value(QStringLiteral("sourceAssetId")).toString();
  m.lineIndex = obj.value(QStringLiteral("lineIndex")).toInt(-1);
  m.traceCount = obj.value(QStringLiteral("traceCount")).toInt();
  m.sampleCount = obj.value(QStringLiteral("sampleCount")).toInt();
  m.startTimeMs = obj.value(QStringLiteral("startTimeMs")).toDouble();
  m.sampleIntervalMs = obj.value(QStringLiteral("sampleIntervalMs")).toDouble(2.0);
  m.endTimeMs = obj.value(QStringLiteral("endTimeMs")).toDouble();
  m.verticalUnit = obj.value(QStringLiteral("verticalUnit")).toString(QStringLiteral("ms"));
  m.wellIds = readStringList(obj.value(QStringLiteral("wellIds")));
  for (const auto &val : obj.value(QStringLiteral("gridPath")).toArray()) {
    const QJsonObject g = val.toObject();
    m.gridPath.append({g.value(QStringLiteral("il")).toInt(), g.value(QStringLiteral("xl")).toInt()});
  }
  return m;
}

bool SectionProfileMeta::operator==(const SectionProfileMeta &other) const {
  return kind == other.kind && sourceVolumePath == other.sourceVolumePath &&
         sourceAssetId == other.sourceAssetId && lineIndex == other.lineIndex &&
         traceCount == other.traceCount && sampleCount == other.sampleCount &&
         optDoubleEqual(startTimeMs, other.startTimeMs) &&
         optDoubleEqual(sampleIntervalMs, other.sampleIntervalMs) &&
         optDoubleEqual(endTimeMs, other.endTimeMs) &&
         verticalUnit == other.verticalUnit && wellIds == other.wellIds &&
         gridPath == other.gridPath;
}

const SectionPointMarker *SeismicSectionObject::findMarker(const QString &markerId) const {
  for (const auto &m : markers) {
    if (m.id == markerId) return &m;
  }
  return nullptr;
}

SectionPointMarker *SeismicSectionObject::findMarker(const QString &markerId) {
  for (auto &m : markers) {
    if (m.id == markerId) return &m;
  }
  return nullptr;
}

const SectionStratumAttribute *SeismicSectionObject::findStratum(const QString &stratumId) const {
  for (const auto &s : strata) {
    if (s.id == stratumId) return &s;
  }
  return nullptr;
}

SectionStratumAttribute *SeismicSectionObject::findStratum(const QString &stratumId) {
  for (auto &s : strata) {
    if (s.id == stratumId) return &s;
  }
  return nullptr;
}

QJsonObject SeismicSectionObject::toJsonObject() const {
  QJsonObject obj;
  obj.insert(QStringLiteral("id"), id);
  obj.insert(QStringLiteral("name"), name);
  if (!description.isEmpty()) obj.insert(QStringLiteral("description"), description);
  if (!tags.isEmpty()) obj.insert(QStringLiteral("tags"), writeStringList(tags));
  if (!createdUtc.isEmpty()) obj.insert(QStringLiteral("createdUtc"), createdUtc);
  if (!updatedUtc.isEmpty()) obj.insert(QStringLiteral("updatedUtc"), updatedUtc);
  obj.insert(QStringLiteral("profile"), profile.toJsonObject());
  obj.insert(QStringLiteral("planar"), planar.toJsonObject());

  QJsonArray strataArr;
  for (const auto &s : strata) strataArr.append(s.toJsonObject());
  obj.insert(QStringLiteral("strata"), strataArr);

  QJsonArray markerArr;
  for (const auto &m : markers) markerArr.append(m.toJsonObject());
  obj.insert(QStringLiteral("markers"), markerArr);
  return obj;
}

SeismicSectionObject SeismicSectionObject::fromJsonObject(const QJsonObject &obj) {
  SeismicSectionObject sec;
  sec.id = obj.value(QStringLiteral("id")).toString();
  sec.name = obj.value(QStringLiteral("name")).toString();
  sec.description = obj.value(QStringLiteral("description")).toString();
  sec.tags = readStringList(obj.value(QStringLiteral("tags")));
  sec.createdUtc = obj.value(QStringLiteral("createdUtc")).toString();
  sec.updatedUtc = obj.value(QStringLiteral("updatedUtc")).toString();
  sec.profile = SectionProfileMeta::fromJsonObject(obj.value(QStringLiteral("profile")).toObject());
  sec.planar = SectionPlanarGeometry::fromJsonObject(obj.value(QStringLiteral("planar")).toObject());
  for (const auto &val : obj.value(QStringLiteral("strata")).toArray()) {
    sec.strata.append(SectionStratumAttribute::fromJsonObject(val.toObject()));
  }
  for (const auto &val : obj.value(QStringLiteral("markers")).toArray()) {
    sec.markers.append(SectionPointMarker::fromJsonObject(val.toObject()));
  }
  return sec;
}

QByteArray SeismicSectionObject::toJson() const {
  return QJsonDocument(toJsonObject()).toJson(QJsonDocument::Compact);
}

SeismicSectionObject SeismicSectionObject::fromJson(const QByteArray &data, bool *ok) {
  QJsonParseError err;
  const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
  if (err.error != QJsonParseError::NoError || !doc.isObject()) {
    if (ok) *ok = false;
    return {};
  }
  if (ok) *ok = true;
  return fromJsonObject(doc.object());
}

bool SeismicSectionObject::operator==(const SeismicSectionObject &other) const {
  return id == other.id && name == other.name && description == other.description &&
         tags == other.tags && createdUtc == other.createdUtc && updatedUtc == other.updatedUtc &&
         profile == other.profile && planar == other.planar &&
         strata == other.strata && markers == other.markers;
}

const SeismicSectionObject *SeismicSectionCollection::findById(const QString &sectionId) const {
  for (const auto &s : sections) {
    if (s.id == sectionId) return &s;
  }
  return nullptr;
}

SeismicSectionObject *SeismicSectionCollection::findById(const QString &sectionId) {
  for (auto &s : sections) {
    if (s.id == sectionId) return &s;
  }
  return nullptr;
}

void SeismicSectionCollection::upsert(const SeismicSectionObject &section) {
  for (auto &s : sections) {
    if (s.id == section.id) {
      s = section;
      return;
    }
  }
  sections.append(section);
}

bool SeismicSectionCollection::remove(const QString &sectionId) {
  for (int i = 0; i < sections.size(); ++i) {
    if (sections.at(i).id == sectionId) {
      sections.removeAt(i);
      return true;
    }
  }
  return false;
}

QByteArray SeismicSectionCollection::toJson() const {
  QJsonObject root;
  root.insert(QStringLiteral("schemaVersion"), schemaVersion);
  QJsonArray arr;
  for (const auto &s : sections) arr.append(s.toJsonObject());
  root.insert(QStringLiteral("sections"), arr);
  return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

SeismicSectionCollection SeismicSectionCollection::fromJson(const QByteArray &data, bool *ok) {
  QJsonParseError err;
  const QJsonDocument doc = QJsonDocument::fromJson(data, &err);
  if (err.error != QJsonParseError::NoError || !doc.isObject()) {
    if (ok) *ok = false;
    return {};
  }
  const QJsonObject root = doc.object();
  SeismicSectionCollection col;
  col.schemaVersion = root.value(QStringLiteral("schemaVersion")).toInt(1);
  for (const auto &val : root.value(QStringLiteral("sections")).toArray()) {
    col.sections.append(SeismicSectionObject::fromJsonObject(val.toObject()));
  }
  if (ok) *ok = true;
  return col;
}

bool SeismicSectionCollection::operator==(const SeismicSectionCollection &other) const {
  return schemaVersion == other.schemaVersion && sections == other.sections;
}

} // namespace paleo::seismicobj
