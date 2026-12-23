// 层：数据
#include "domain/seismic/seismicsectionexport.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStringList>

#include <cmath>

namespace paleo::seismicobj {
namespace {

QString csvEscape(const QString &field) {
  if (field.contains(QLatin1Char(',')) || field.contains(QLatin1Char('"')) ||
      field.contains(QLatin1Char('\n')) || field.contains(QLatin1Char('\r'))) {
    QString out = field;
    out.replace(QLatin1Char('"'), QStringLiteral("\"\""));
    return QLatin1Char('"') + out + QLatin1Char('"');
  }
  return field;
}

QString fmtNum(double v, int prec = 3) {
  return std::isfinite(v) ? QString::number(v, 'f', prec) : QString();
}

void appendSectionFeatures(const SeismicSectionObject &sec,
                           bool visibleOnly,
                           QJsonArray &features) {
  if (visibleOnly && !sec.planar.visibleOnMap) return;
  if (sec.planar.isValid()) {
    QJsonArray coords;
    for (const auto &pt : sec.planar.polyline) {
      coords.append(QJsonArray{pt.first, pt.second});
    }
    QJsonObject props;
    props.insert(QStringLiteral("featureType"), QStringLiteral("section_line"));
    props.insert(QStringLiteral("sectionId"), sec.id);
    props.insert(QStringLiteral("lineCode"), sec.lineCode);
    props.insert(QStringLiteral("name"), sec.name);
    props.insert(QStringLiteral("kind"), sectionKindToString(sec.profile.kind));
    props.insert(QStringLiteral("startLabel"), sec.planar.startLabel);
    props.insert(QStringLiteral("endLabel"), sec.planar.endLabel);
    props.insert(QStringLiteral("totalLengthM"), sec.planar.totalLengthM);
    props.insert(QStringLiteral("azimuthDeg"), sec.planar.azimuthDeg);
    props.insert(QStringLiteral("crs"), sec.planar.crs);
    props.insert(QStringLiteral("markerCount"), static_cast<int>(sec.markers.size()));
    props.insert(QStringLiteral("zoneCount"), static_cast<int>(sec.zones.size()));
    features.append(QJsonObject{
        {QStringLiteral("type"), QStringLiteral("Feature")},
        {QStringLiteral("geometry"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("LineString")},
                     {QStringLiteral("coordinates"), coords}}},
        {QStringLiteral("properties"), props}});
  }

  for (const auto &z : sec.zones) {
    if (visibleOnly && !z.visible) continue;
    if (!sec.planar.isValid()) continue;
    const auto nz = z.normalized();
    double x0 = 0.0, y0 = 0.0, x1 = 0.0, y1 = 0.0;
    if (!sec.planar.pointAtFraction(nz.startFrac, &x0, &y0) ||
        !sec.planar.pointAtFraction(nz.endFrac, &x1, &y1)) {
      continue;
    }
    QJsonObject props;
    props.insert(QStringLiteral("featureType"), QStringLiteral("section_zone"));
    props.insert(QStringLiteral("zoneId"), z.id);
    props.insert(QStringLiteral("sectionId"), sec.id);
    props.insert(QStringLiteral("lineCode"), sec.lineCode);
    props.insert(QStringLiteral("name"), z.name);
    props.insert(QStringLiteral("category"), z.category);
    props.insert(QStringLiteral("startFrac"), nz.startFrac);
    props.insert(QStringLiteral("endFrac"), nz.endFrac);
    if (std::isfinite(z.topTwtMs)) props.insert(QStringLiteral("topTwtMs"), z.topTwtMs);
    if (std::isfinite(z.bottomTwtMs)) props.insert(QStringLiteral("bottomTwtMs"), z.bottomTwtMs);
    props.insert(QStringLiteral("note"), z.note);
    features.append(QJsonObject{
        {QStringLiteral("type"), QStringLiteral("Feature")},
        {QStringLiteral("geometry"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("LineString")},
                     {QStringLiteral("coordinates"),
                      QJsonArray{QJsonArray{x0, y0}, QJsonArray{x1, y1}}}}},
        {QStringLiteral("properties"), props}});
  }

  for (const auto &mk : sec.markers) {
    if (visibleOnly && !mk.visible) continue;
    double mx = mk.mapX;
    double my = mk.mapY;
    if ((!std::isfinite(mx) || !std::isfinite(my)) && sec.planar.isValid()) {
      sec.planar.pointAtFraction(mk.traceFrac, &mx, &my);
    }
    if (!std::isfinite(mx) || !std::isfinite(my)) continue;
    QJsonObject props;
    props.insert(QStringLiteral("featureType"), QStringLiteral("section_marker"));
    props.insert(QStringLiteral("markerId"), mk.id);
    props.insert(QStringLiteral("sectionId"), sec.id);
    props.insert(QStringLiteral("lineCode"), sec.lineCode);
    props.insert(QStringLiteral("name"), mk.name);
    props.insert(QStringLiteral("category"), mk.category);
    props.insert(QStringLiteral("symbolShape"), markerSymbolShapeToString(mk.symbolShape));
    props.insert(QStringLiteral("twtMs"), mk.twtMs);
    if (std::isfinite(mk.depthM)) props.insert(QStringLiteral("depthM"), mk.depthM);
    props.insert(QStringLiteral("stratumName"), mk.stratumName);
    props.insert(QStringLiteral("evidenceId"), mk.evidenceId);
    props.insert(QStringLiteral("note"), mk.note);
    features.append(QJsonObject{
        {QStringLiteral("type"), QStringLiteral("Feature")},
        {QStringLiteral("geometry"),
         QJsonObject{{QStringLiteral("type"), QStringLiteral("Point")},
                     {QStringLiteral("coordinates"), QJsonArray{mx, my}}}},
        {QStringLiteral("properties"), props}});
  }
}

QByteArray finalizeCsv(const QStringList &rows) {
  QByteArray out("\xEF\xBB\xBF");
  out.append(rows.join(QLatin1Char('\n')).toUtf8());
  out.append('\n');
  return out;
}

} // namespace

QByteArray exportCollectionToGeoJson(const SeismicSectionCollection &collection,
                                     bool visibleOnly) {
  QJsonArray features;
  for (const auto &sec : collection.sections) {
    appendSectionFeatures(sec, visibleOnly, features);
  }
  const QJsonObject root{{QStringLiteral("type"), QStringLiteral("FeatureCollection")},
                         {QStringLiteral("features"), features}};
  return QJsonDocument(root).toJson(QJsonDocument::Indented);
}

QByteArray exportSectionToGeoJson(const SeismicSectionObject &section) {
  SeismicSectionCollection col;
  col.sections.append(section);
  return exportCollectionToGeoJson(col, false);
}

QByteArray exportMarkersToCsv(const SeismicSectionCollection &collection) {
  QStringList rows;
  rows << (QStringLiteral("section_id,line_code,section_name,marker_id,name,category,symbol,")
            + QStringLiteral("trace_frac,twt_ms,depth_m,map_x,map_y,stratum,evidence_id,visible,note,")
            + QStringLiteral("unit_path,top_horizon,bottom_horizon,relative_position,strat_mode,strat_stale"));
  for (const auto &sec : collection.sections) {
    for (const auto &mk : sec.markers) {
      QString modeTxt = QStringLiteral("unbound");
      if (mk.strat.mode == StratBindingMode::Auto) modeTxt = QStringLiteral("auto");
      else if (mk.strat.mode == StratBindingMode::Manual) modeTxt = QStringLiteral("manual");
      QStringList fields = {
          sec.id, sec.lineCode, sec.name, mk.id, mk.name, mk.category,
          markerSymbolShapeToString(mk.symbolShape),
          fmtNum(mk.traceFrac, 5), fmtNum(mk.twtMs, 2), fmtNum(mk.depthM, 2),
          fmtNum(mk.mapX, 3), fmtNum(mk.mapY, 3),
          mk.stratumName, mk.evidenceId,
          mk.visible ? QStringLiteral("true") : QStringLiteral("false"),
          mk.note,
          mk.strat.unitPath.isEmpty() ? mk.strat.unitId : mk.strat.unitPath, mk.strat.topHorizonName, mk.strat.bottomHorizonName,
          fmtNum(mk.strat.relativePosition, 4), modeTxt,
          mk.strat.stale ? QStringLiteral("true") : QStringLiteral("false")};
      for (auto &f : fields) f = csvEscape(f);
      rows << fields.join(QLatin1Char(','));
    }
  }
  return finalizeCsv(rows);
}

QByteArray exportStrataToCsv(const SeismicSectionCollection &collection) {
  QStringList rows;
  rows << QStringLiteral("section_id,line_code,section_name,stratum_id,name,top_horizon,bottom_horizon,avg_twt_ms,min_twt_ms,max_twt_ms,thickness_m,lithology,facies");
  for (const auto &sec : collection.sections) {
    for (const auto &st : sec.strata) {
      QStringList fields = {
          sec.id, sec.lineCode, sec.name, st.id, st.name,
          st.topHorizonName, st.bottomHorizonName,
          fmtNum(st.avgTwtMs, 2), fmtNum(st.minTwtMs, 2), fmtNum(st.maxTwtMs, 2),
          fmtNum(st.thicknessM, 2), st.lithology, st.facies};
      for (auto &f : fields) f = csvEscape(f);
      rows << fields.join(QLatin1Char(','));
    }
  }
  return finalizeCsv(rows);
}

QByteArray exportZonesToCsv(const SeismicSectionCollection &collection) {
  QStringList rows;
  rows << QStringLiteral("section_id,line_code,section_name,zone_id,name,category,start_frac,end_frac,top_twt_ms,bottom_twt_ms,stratum,visible,note");
  for (const auto &sec : collection.sections) {
    for (const auto &z : sec.zones) {
      QStringList fields = {
          sec.id, sec.lineCode, sec.name, z.id, z.name, z.category,
          fmtNum(z.startFrac, 5), fmtNum(z.endFrac, 5),
          fmtNum(z.topTwtMs, 2), fmtNum(z.bottomTwtMs, 2),
          z.stratumName, z.visible ? QStringLiteral("true") : QStringLiteral("false"),
          z.note};
      for (auto &f : fields) f = csvEscape(f);
      rows << fields.join(QLatin1Char(','));
    }
  }
  return finalizeCsv(rows);
}

paleo::VoidResult writeExportBytes(const QString &filePath, const QByteArray &bytes) {
  if (filePath.trimmed().isEmpty()) {
    return paleo::VoidResult::error(QStringLiteral("export.empty_path"),
                                    QStringLiteral("Export file path is empty."));
  }
  QDir().mkpath(QFileInfo(filePath).absolutePath());
  QSaveFile file(filePath);
  if (!file.open(QIODevice::WriteOnly)) {
    return paleo::VoidResult::error(QStringLiteral("export.open_failed"), file.errorString());
  }
  if (file.write(bytes) != bytes.size() || !file.commit()) {
    return paleo::VoidResult::error(QStringLiteral("export.write_failed"), file.errorString());
  }
  return paleo::VoidResult::ok({});
}

} // namespace paleo::seismicobj
