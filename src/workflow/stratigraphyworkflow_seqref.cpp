// 层：功能
#include "stratigraphyworkflow_seqref.h"
#include "../domain/wellnumeric.h"
#include "../io/lasalias.h"
#include <paleo_stratigraphy/quick_workflow.h>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <algorithm>
#include <cmath>
#include <limits>
#include <set>
#include <tuple>
#include <vector>

using namespace paleo::data;

namespace paleo::stratigraphy_seqref {
namespace {

const std::vector<std::tuple<std::string, std::string, std::string>> kSegments{
    {"E12", "T70", "T72"},
    {"E3", "T72", "T73"},
    {"E4", "T73", "T80"},
};

void recordPick(std::map<std::string, HorizonPick> &picks, const std::string &role,
                double md, int priority, const QString &source) {
  if (!isRegionalRole(role) || !std::isfinite(md))
    return;
  auto it = picks.find(role);
  if (it == picks.end() || priority > it->second.priority ||
      (priority == it->second.priority && md < it->second.md))
    picks[role] = {md, priority, source};
}

InterpretationBoundary *mutableBoundaryNamed(WellInterpretation &well, const std::string &name) {
  for (auto &b : well.boundaries)
    if ((b.name == name || b.role == name) && std::isfinite(b.md))
      return &b;
  return nullptr;
}

const InterpretationBoundary *boundaryById(const WellInterpretation &well, const std::string &id) {
  for (const auto &b : well.boundaries)
    if (b.id == id && std::isfinite(b.md))
      return &b;
  return nullptr;
}

int parsePolarity(const GeologicalInterval &row) {
  auto scan = [](const std::string &raw) -> int {
    QString s = QString::fromStdString(raw).trimmed().toLower();
    s.remove(QRegularExpression(QStringLiteral("\\s+")));
    if (s.contains(QStringLiteral("正旋回")) || s == QStringLiteral("正") ||
        s == QStringLiteral("+1") || s == QStringLiteral("1") || s == QStringLiteral("positive"))
      return 1;
    if (s.contains(QStringLiteral("反旋回")) || s == QStringLiteral("反") ||
        s == QStringLiteral("-1") || s == QStringLiteral("negative"))
      return -1;
    return 0;
  };
  if (const int dir = scan(row.intervalName); dir != 0)
    return dir;
  for (const auto &m : row.properties) {
    const QString k = QString::fromStdString(m.measurementName).trimmed().toLower();
    if (k == QStringLiteral("方向") || k == QStringLiteral("极性") ||
        k == QStringLiteral("正反旋回") || k == QStringLiteral("符号") ||
        k == QStringLiteral("符号名称") || k == QStringLiteral("direction") ||
        k == QStringLiteral("sign")) {
      if (const int dir = scan(m.originalText); dir != 0)
        return dir;
      if (std::isfinite(m.numericValue)) {
        if (m.numericValue > 0.5) return 1;
        if (m.numericValue < -0.5) return -1;
      }
    }
  }
  return 0;
}

int trackCycleLevel(const IntervalTrack &track) {
  const QString nm = QString::fromStdString(track.trackName).trimmed().toUpper();
  const QString tp = QString::fromStdString(track.trackType).trimmed().toUpper();
  const bool isCycleType = tp.contains(QStringLiteral("旋回")) || nm.contains(QStringLiteral("旋回"));
  if (nm.contains(QStringLiteral("四级")) || nm == QLatin1String("L4") || nm == QLatin1String("LEVEL4"))
    return 4;
  if ((isCycleType || nm == QLatin1String("L3") || nm == QLatin1String("LEVEL3")) &&
      (nm.contains(QStringLiteral("三级")) || nm == QLatin1String("L3") || nm == QLatin1String("LEVEL3")))
    return 3;
  return 0;
}

bool pickGrSelection(DataService &service, long long wellId,
                     const CorrelationInputRequest &preferred,
                     CorrelationWellSelection &selOut) {
  std::vector<DataEntry> curves;
  std::string error;
  if (!service.listData("curves", wellId, curves, error))
    return false;
  auto isGr = [](const DataEntry &e) {
    return e.count > 0 &&
           LasAliasMap::shared().canonicalCurve(QString::fromStdString(e.name)) == QLatin1String("GR");
  };
  selOut = CorrelationWellSelection{};
  selOut.wellId = wellId;
  const auto pref = std::find_if(preferred.wells.begin(), preferred.wells.end(),
                                 [wellId](const auto &w) { return w.wellId == wellId; });
  if (pref != preferred.wells.end())
    selOut = *pref;
  if (!selOut.curveId || std::none_of(curves.begin(), curves.end(),
                                      [&](const auto &c) { return c.id == selOut.curveId && c.count > 0; })) {
    auto it = std::find_if(curves.begin(), curves.end(), isGr);
    if (it == curves.end())
      it = std::find_if(curves.begin(), curves.end(), [](const auto &c) { return c.count > 0; });
    if (it == curves.end())
      return false;
    selOut.curveId = it->id;
  }
  std::vector<DataEntry> tracks;
  if (service.listData("intervals", wellId, tracks, error)) {
    for (const auto &t : tracks) {
      const QString nm = QString::fromStdString(t.name).trimmed().toUpper();
      if (!selOut.intervalTrackId && (nm.contains(QStringLiteral("四级")) || nm == QLatin1String("L4")))
        selOut.intervalTrackId = t.id;
      else if (!selOut.manualLevel3TrackId && (nm.contains(QStringLiteral("三级")) || nm == QLatin1String("L3")))
        selOut.manualLevel3TrackId = t.id;
      else if (!selOut.formationTrackId && !nm.contains(QStringLiteral("三级")) &&
               !nm.contains(QStringLiteral("四级")) &&
               (nm == QStringLiteral("段") || nm.contains(QStringLiteral("组段"))))
        selOut.formationTrackId = t.id;
    }
  }
  return true;
}

void collectPlotPicks(const WellPlotData &plot, bool preferGeologicalMember,
                      std::map<std::string, HorizonPick> &picks) {
  for (const auto &group : plot.markers) {
    const double scale = depthUnitScale(group.value.depthInfo);
    if (!std::isfinite(scale)) continue;
    const QString trackName = QString::fromStdString(group.value.trackName);
    for (const auto &m : group.value.markers) {
      const QString name = QString::fromStdString(m.markerName).trimmed().toUpper();
      if (isRegionalRole(name.toStdString()) && std::isfinite(m.depthValue))
        recordPick(picks, name.toStdString(), m.depthValue * scale, 3,
                   trackName + QStringLiteral(": ") + name);
    }
  }
  for (const auto &group : plot.intervals) {
    const double scale = depthUnitScale(group.value.depthInfo);
    if (!std::isfinite(scale)) continue;
    const QString trackName = QString::fromStdString(group.value.trackName);
    const QString kind = QString::fromStdString(group.value.trackType);
    const bool isSeismic = kind.contains(QStringLiteral("地震")) || trackName.contains(QStringLiteral("地震"));
    const bool isFormationMember = kind == QStringLiteral("地层") || trackName == QStringLiteral("段");
    int prio = 1;
    if (preferGeologicalMember && isFormationMember)
      prio = 4;
    else if (isSeismic)
      prio = 2;
    for (const auto &row : group.value.intervals) {
      if (!std::isfinite(row.topDepth)) continue;
      const double topMd = row.topDepth * scale;
      const bool hasBot = row.bottomNotPenetrated != 1 && std::isfinite(row.bottomDepth) &&
                          row.bottomDepth > row.topDepth;
      parseEnpingIntervalTops(QString::fromStdString(row.intervalName), trackName, topMd,
                              hasBot ? row.bottomDepth * scale : 0.0, hasBot, prio, picks);
    }
  }
}

struct ParsedManualInterval {
  int level = 0;
  int direction = 0;
  double topMd = 0.0;
  double bottomMd = 0.0;
  QString name;
  std::string segmentId;
};

} // namespace

bool isRegionalRole(const std::string &role) {
  return role == "T70" || role == "T72" || role == "T73" || role == "T80";
}

double depthUnitScale(const DepthInfo &info) {
  const QString basis = QString::fromStdString(info.depthType).trimmed().toUpper();
  if (basis == QLatin1String("TVD") || basis == QLatin1String("TVDSS"))
    return std::numeric_limits<double>::quiet_NaN();
  const QString unit = QString::fromStdString(info.depthUnit).trimmed();
  // 唯一规范词表：空单位按遗留 LAS 无元数据视为米，未知非空单位不得按米直通。
  if (unit.isEmpty())
    return 1.0;
  return paleo::wellnumeric::depthScaleToMetres(unit).value_or(
      std::numeric_limits<double>::quiet_NaN());
}

void parseEnpingIntervalTops(const QString &rawName, const QString &trackName,
                             double topMd, double bottomMd, bool hasBottom,
                             int priority, std::map<std::string, HorizonPick> &picks) {
  QString s = rawName.trimmed().toUpper();
  s.replace(QRegularExpression(QStringLiteral("[\\s_—–~,，、]+")), QStringLiteral("-"));
  const QString compact = QString(s).remove(QLatin1Char('-'));
  const QString src = trackName + QStringLiteral(": ") + rawName;
  if (compact == QLatin1String("E12") || compact == QStringLiteral("恩平一二段") ||
      compact == QStringLiteral("恩平组一二段") || compact == QStringLiteral("恩一二段")) {
    recordPick(picks, "T70", topMd, priority, src);
    if (hasBottom) recordPick(picks, "T72", bottomMd, priority, src);
    return;
  }
  if (compact == QLatin1String("E3") || compact == QStringLiteral("恩平三段") ||
      compact == QStringLiteral("恩平组三段") || compact == QStringLiteral("恩三段")) {
    recordPick(picks, "T72", topMd, priority, src);
    if (hasBottom) recordPick(picks, "T73", bottomMd, priority, src);
    return;
  }
  if (compact == QLatin1String("E4") || compact == QStringLiteral("恩平四段") ||
      compact == QStringLiteral("恩平组四段") || compact == QStringLiteral("恩四段")) {
    recordPick(picks, "T73", topMd, priority, src);
    if (hasBottom) recordPick(picks, "T80", bottomMd, priority, src);
    return;
  }
  if (compact == QStringLiteral("恩平组") || compact == QLatin1String("ENPING")) {
    recordPick(picks, "T70", topMd, priority, src);
    if (hasBottom) recordPick(picks, "T80", bottomMd, priority, src);
    return;
  }
  const QStringList parts = s.split(QLatin1Char('-'), Qt::SkipEmptyParts);
  if (!parts.isEmpty() && isRegionalRole(parts.first().toStdString()))
    recordPick(picks, parts.first().toStdString(), topMd, priority, src);
  if (hasBottom && parts.size() >= 2 && isRegionalRole(parts.last().toStdString()))
    recordPick(picks, parts.last().toStdString(), bottomMd, priority, src);
}

bool seedMissingFrameworkBounds(DataService &service, WellInterpretation &well,
                                bool preferGeologicalMember,
                                bool *seededOut, QStringList *seededRolesOut) {
  std::map<std::string, double> existing;
  for (const char *role : {"T70", "T72", "T73", "T80"})
    if (const auto *b = mutableBoundaryNamed(well, role))
      existing[role] = b->md;
  if (existing.size() == 4)
    return false;

  WellPlotOptions opts;
  opts.includeLogs = false;
  opts.includePhotos = false;
  opts.includeIntervals = true;
  opts.includeMarkers = true;
  WellPlotData plot;
  std::string error;
  if (!service.readWellPlotData(well.wellId, opts, plot, error))
    return false;

  std::map<std::string, HorizonPick> picks;
  collectPlotPicks(plot, preferGeologicalMember, picks);
  if (picks.empty())
    return false;

  bool anySeeded = false;
  const std::vector<std::string> roles{"T70", "T72", "T73", "T80"};
  std::map<std::string, double> combined = existing;
  for (const std::string &role : roles) {
    if (combined.count(role) || !picks.count(role))
      continue;
    const double md = picks[role].md;
    bool ordered = true;
    const size_t idx = size_t(std::find(roles.begin(), roles.end(), role) - roles.begin());
    for (size_t i = 0; i < idx; ++i)
      if (combined.count(roles[i]) && !(combined[roles[i]] < md - 1e-6))
        ordered = false;
    for (size_t i = idx + 1; i < roles.size(); ++i)
      if (combined.count(roles[i]) && !(md < combined[roles[i]] - 1e-6))
        ordered = false;
    if (!ordered)
      continue;
    combined[role] = md;
    InterpretationBoundary b;
    b.id = "framework-w" + std::to_string(well.wellId) + "-" + role;
    b.name = role;
    b.role = role;
    b.md = b.originalMd = md;
    b.source = "project_interval";
    b.status = "review";
    b.locked = false;
    b.evidenceJson = QJsonDocument(QJsonObject{
        {"method", "project_interval_framework/v1"},
        {"source", picks[role].source},
    }).toJson(QJsonDocument::Compact).toStdString();
    well.boundaries.push_back(std::move(b));
    anySeeded = true;
    if (seededOut) *seededOut = true;
    if (seededRolesOut && !seededRolesOut->contains(QString::fromStdString(role)))
      seededRolesOut->append(QString::fromStdString(role));
  }
  std::sort(well.boundaries.begin(), well.boundaries.end(), [](const auto &a, const auto &b) {
    return a.md < b.md;
  });
  return anySeeded;
}

bool readWellGrDepthRange(DataService &service, const InterpretationDocument &doc,
                          long long wellId, double *minMdOut, double *maxMdOut) {
  auto finish = [&](double a, double b) {
    if (!(std::isfinite(a) && std::isfinite(b) && b > a))
      return false;
    if (minMdOut) *minMdOut = a;
    if (maxMdOut) *maxMdOut = b;
    return true;
  };
  for (const auto &w : doc.wells) {
    if (w.wellId != wellId || w.input.log.axis.size() != w.input.log.values.size() ||
        w.input.log.axis.empty())
      continue;
    if (LasAliasMap::shared().canonicalCurve(QString::fromStdString(w.input.log.name)) !=
        QLatin1String("GR"))
      continue;
    const double scale = depthUnitScale(w.input.depthInfo);
    if (!std::isfinite(scale))
      continue;
    double lo = std::numeric_limits<double>::infinity(), hi = -lo;
    for (size_t i = 0; i < w.input.log.axis.size(); ++i) {
      if (!std::isfinite(w.input.log.axis[i]) || !std::isfinite(w.input.log.values[i])) continue;
      if (i < w.input.log.quality.size() && (w.input.log.quality[i] & 5) != 0) continue;
      lo = std::min(lo, w.input.log.axis[i] * scale);
      hi = std::max(hi, w.input.log.axis[i] * scale);
    }
    if (finish(lo, hi))
      return true;
  }

  std::vector<DataEntry> curves;
  std::string error;
  if (!service.listData("curves", wellId, curves, error))
    return false;
  auto it = std::find_if(curves.begin(), curves.end(), [](const DataEntry &c) {
    return c.count > 0 &&
           LasAliasMap::shared().canonicalCurve(QString::fromStdString(c.name)) == QLatin1String("GR");
  });
  if (it == curves.end())
    it = std::find_if(curves.begin(), curves.end(), [](const DataEntry &c) { return c.count > 0; });
  if (it == curves.end())
    return false;

  CurveSlice slice;
  if (!service.readCurveSlice(it->id, paleo::data::Missing, paleo::data::Missing, true, slice, error))
    return false;
  const QString unit = QString::fromStdString(slice.depthUnit).trimmed();
  const auto parsed = paleo::wellnumeric::depthScaleToMetres(unit);
  const double scale = unit.isEmpty() ? 1.0
      : (parsed ? *parsed : std::numeric_limits<double>::quiet_NaN());
  if (!std::isfinite(scale))
    return false;
  double lo = std::numeric_limits<double>::infinity(), hi = -lo;
  for (size_t i = 0; i < slice.depths.size() && i < slice.values.size(); ++i) {
    if (!std::isfinite(slice.depths[i]) || !std::isfinite(slice.values[i])) continue;
    if (i < slice.quality.size() && (slice.quality[i] & 5) != 0) continue;
    lo = std::min(lo, slice.depths[i] * scale);
    hi = std::max(hi, slice.depths[i] * scale);
  }
  return finish(lo, hi);
}

ProjectManualWellSummary inspectProjectManualCycles(DataService &service, long long wellId) {
  ProjectManualWellSummary out;
  out.wellId = wellId;
  std::string error;
  std::vector<DataEntry> tracks;
  if (!service.listData("intervals", wellId, tracks, error))
    return out;
  const bool hasCycleTrack = std::any_of(tracks.begin(), tracks.end(), [](const DataEntry &t) {
    const QString nm = QString::fromStdString(t.name).trimmed().toUpper();
    return nm.contains(QStringLiteral("四级")) || nm.contains(QStringLiteral("三级")) ||
           nm == QLatin1String("L4") || nm == QLatin1String("L3");
  });
  if (!hasCycleTrack)
    return out;

  WellPlotOptions opts;
  opts.includeLogs = false;
  opts.includePhotos = false;
  opts.includeIntervals = true;
  opts.includeMarkers = true;
  WellPlotData plot;
  if (!service.readWellPlotData(wellId, opts, plot, error))
    return out;

  out.wellName = QString::fromStdString(plot.well.wellName);
  if (std::isfinite(plot.well.wellheadX) && std::isfinite(plot.well.wellheadY)) {
    out.wellheadX = plot.well.wellheadX;
    out.wellheadY = plot.well.wellheadY;
    out.hasCoords = true;
  }

  std::vector<DataEntry> curves;
  if (service.listData("curves", wellId, curves, error)) {
    out.hasGr = std::any_of(curves.begin(), curves.end(), [](const DataEntry &c) {
      return c.count > 0 &&
             LasAliasMap::shared().canonicalCurve(QString::fromStdString(c.name)) == QLatin1String("GR");
    });
  }

  for (const auto &group : plot.intervals) {
    const int lvl = trackCycleLevel(group.value);
    if (lvl != 3 && lvl != 4) continue;
    const double scale = depthUnitScale(group.value.depthInfo);
    if (!std::isfinite(scale)) continue;
    int validCount = 0;
    for (const auto &row : group.value.intervals) {
      if (std::isfinite(row.topDepth) && std::isfinite(row.bottomDepth) &&
          row.bottomDepth > row.topDepth)
        ++validCount;
    }
    if (lvl == 4) out.l4Count += validCount;
    if (lvl == 3) out.l3Count += validCount;
  }

  std::map<std::string, HorizonPick> picks;
  collectPlotPicks(plot, /*preferGeologicalMember=*/true, picks);
  for (const auto &entry : kSegments) {
    const auto a = picks.find(std::get<1>(entry));
    const auto b = picks.find(std::get<2>(entry));
    if (a != picks.end() && b != picks.end() && b->second.md > a->second.md)
      out.readySegments.append(QString::fromStdString(std::get<0>(entry)));
  }
  return out;
}

QList<ProjectManualWellSummary> discoverProjectReferenceWells(
    DataService &service, const InterpretationDocument &doc, const QList<qlonglong> &targetIds) {
  QList<ProjectManualWellSummary> out;
  std::vector<WellSummary> wells;
  std::string error;
  if (!service.listWells(wells, error))
    return out;
  for (const auto &w : wells) {
    if (w.tracks <= 0 || w.curves <= 0)
      continue;
    auto summary = inspectProjectManualCycles(service, w.id);
    if (summary.l4Count <= 0 || summary.readySegments.isEmpty() || !summary.hasGr)
      continue;
    if (summary.wellName.isEmpty())
      summary.wellName = QString::fromStdString(w.name);
    out.append(std::move(summary));
  }

  std::set<int> targetGroups;
  for (const auto &cl : doc.clusterings) {
    if (cl.id != doc.activeClusteringId) continue;
    for (const auto &m : cl.members)
      if (targetIds.contains(m.wellId)) targetGroups.insert(m.group);
  }
  std::map<long long, int> groupOf;
  for (const auto &cl : doc.clusterings) {
    if (cl.id != doc.activeClusteringId) continue;
    for (const auto &m : cl.members)
      groupOf[m.wellId] = m.group;
  }

  double meanX = 0.0, meanY = 0.0;
  int coordCnt = 0;
  for (const qlonglong id : targetIds) {
    WellInfo info;
    if (service.readWellInfo(id, info, error) &&
        std::isfinite(info.wellheadX) && std::isfinite(info.wellheadY)) {
      meanX += info.wellheadX;
      meanY += info.wellheadY;
      ++coordCnt;
    }
  }
  const bool hasTargetCenter = coordCnt > 0;
  if (hasTargetCenter) {
    meanX /= coordCnt;
    meanY /= coordCnt;
  }

  auto distSq = [&](const ProjectManualWellSummary &s) {
    if (!hasTargetCenter || !s.hasCoords) return std::numeric_limits<double>::infinity();
    const double dx = s.wellheadX - meanX, dy = s.wellheadY - meanY;
    return dx * dx + dy * dy;
  };
  auto sameCluster = [&](long long wid) {
    auto it = groupOf.find(wid);
    return it != groupOf.end() && targetGroups.count(it->second) > 0;
  };

  std::sort(out.begin(), out.end(), [&](const auto &a, const auto &b) {
    if (a.readySegments.size() != b.readySegments.size())
      return a.readySegments.size() > b.readySegments.size();
    const bool aCl = sameCluster(a.wellId), bCl = sameCluster(b.wellId);
    if (aCl != bCl) return aCl > bCl;
    if (a.l4Count != b.l4Count) return a.l4Count > b.l4Count;
    const double da = distSq(a), db = distSq(b);
    if (std::isfinite(da) && std::isfinite(db) && std::abs(da - db) > 1.0)
      return da < db;
    return a.wellId < b.wellId;
  });
  return out;
}

bool importProjectManualCyclesIntoWell(DataService &service, WellInterpretation &well,
                                       bool overwriteAlgorithmOnly,
                                       int *importedL4Out, int *importedL3Out, QString *warnOut) {
  WellPlotOptions opts;
  opts.includeLogs = false;
  opts.includePhotos = false;
  opts.includeIntervals = true;
  opts.includeMarkers = true;
  WellPlotData plot;
  std::string error;
  if (!service.readWellPlotData(well.wellId, opts, plot, error))
    return false;

  std::vector<ParsedManualInterval> parsed;
  for (const auto &group : plot.intervals) {
    const int lvl = trackCycleLevel(group.value);
    if (lvl != 3 && lvl != 4) continue;
    const double scale = depthUnitScale(group.value.depthInfo);
    if (!std::isfinite(scale)) continue;
    for (const auto &row : group.value.intervals) {
      if (!std::isfinite(row.topDepth) || !std::isfinite(row.bottomDepth) ||
          row.bottomDepth <= row.topDepth)
        continue;
      const QString label = QString::fromStdString(row.intervalName).trimmed();
      parsed.push_back({lvl, parsePolarity(row), row.topDepth * scale, row.bottomDepth * scale,
                        label.isEmpty() ? QStringLiteral("L%1").arg(lvl) : label, {}});
    }
  }
  if (parsed.empty())
    return false;

  WellInterpretation candidate = well;
  seedMissingFrameworkBounds(service, candidate, /*preferGeologicalMember=*/true);

  const std::vector<std::string> roles{"T70", "T72", "T73", "T80"};
  std::map<std::string, double> segTopMap, segBotMap;
  for (const auto &entry : kSegments) {
    const auto *a = mutableBoundaryNamed(candidate, std::get<1>(entry));
    const auto *b = mutableBoundaryNamed(candidate, std::get<2>(entry));
    if (a && b && b->md > a->md) {
      segTopMap[std::get<0>(entry)] = a->md;
      segBotMap[std::get<0>(entry)] = b->md;
    }
  }
  for (auto &item : parsed) {
    const double mid = 0.5 * (item.topMd + item.bottomMd);
    std::string bestSeg;
    double bestMargin = -5.0;
    for (const auto &kv : segTopMap) {
      const double lo = kv.second, hi = segBotMap[kv.first];
      const double margin = std::min(mid - lo, hi - mid);
      if (mid >= lo - 2.0 && mid <= hi + 2.0 && margin > bestMargin) {
        bestMargin = margin;
        bestSeg = kv.first;
      }
    }
    item.segmentId = bestSeg;
  }

  for (const auto &entry : kSegments) {
    const std::string &seg = std::get<0>(entry);
    double minTop = std::numeric_limits<double>::infinity(), maxBot = -minTop;
    for (const auto &item : parsed) {
      if (item.segmentId == seg) {
        minTop = std::min(minTop, item.topMd);
        maxBot = std::max(maxBot, item.bottomMd);
      }
    }
    auto *a = mutableBoundaryNamed(candidate, std::get<1>(entry));
    auto *b = mutableBoundaryNamed(candidate, std::get<2>(entry));
    if (!a || !b) continue;
    if (std::isfinite(minTop) && minTop < a->md && (a->md - minTop) <= 5.0 && !a->locked)
      a->md = minTop;
    if (std::isfinite(maxBot) && maxBot > b->md && (maxBot - b->md) <= 5.0 && !b->locked)
      b->md = maxBot;
  }

  std::vector<ParsedManualInterval> kept;
  for (const auto &item : parsed) {
    if (item.segmentId.empty()) continue;
    const auto *a = mutableBoundaryNamed(candidate, item.segmentId == "E12" ? "T70"
                                                  : item.segmentId == "E3" ? "T72" : "T73");
    const auto *b = mutableBoundaryNamed(candidate, item.segmentId == "E12" ? "T72"
                                                  : item.segmentId == "E3" ? "T73" : "T80");
    if (!a || !b || item.topMd < a->md - 1e-6 || item.bottomMd > b->md + 1e-6)
      continue;
    if (!overwriteAlgorithmOnly) {
      const bool segHasAny = std::any_of(candidate.cycles.begin(), candidate.cycles.end(),
          [&](const auto &c) { return c.segmentId == item.segmentId && c.level == item.level; });
      if (segHasAny) continue;
    }
    kept.push_back(item);
  }
  if (kept.empty())
    return false;

  std::set<std::string> touchedSegs;
  for (const auto &item : kept) touchedSegs.insert(item.segmentId);
  candidate.cycles.erase(std::remove_if(candidate.cycles.begin(), candidate.cycles.end(),
      [&](const auto &c) { return touchedSegs.count(c.segmentId) > 0 && c.source == "algorithm"; }),
      candidate.cycles.end());

  int nextB = 0;
  auto findOrAddBoundary = [&](double md) -> std::string {
    for (const auto &b : candidate.boundaries)
      if (std::isfinite(b.md) && std::abs(b.md - md) < 1e-5 && isRegionalRole(b.role))
        return b.id;
    for (const auto &b : candidate.boundaries)
      if (std::isfinite(b.md) && std::abs(b.md - md) < 1e-5)
        return b.id;
    InterpretationBoundary b;
    b.id = "manual-w" + std::to_string(candidate.wellId) + "-b" + std::to_string(++nextB);
    b.role = "cycle";
    b.md = b.originalMd = md;
    b.source = "imported_interpretation";
    b.status = "confirmed";
    b.locked = true;
    candidate.boundaries.push_back(std::move(b));
    return candidate.boundaries.back().id;
  };

  std::sort(kept.begin(), kept.end(), [](const auto &l, const auto &r) {
    if (l.level != r.level) return l.level < r.level;
    return l.topMd < r.topMd;
  });

  int l4Count = 0, l3Count = 0;
  int nextC = 0;
  for (const auto &item : kept) {
    InterpretationCycle c;
    c.id = "manual-w" + std::to_string(candidate.wellId) + "-l" + std::to_string(item.level) +
           "-" + std::to_string(++nextC);
    c.name = item.name.toStdString();
    c.segmentId = item.segmentId;
    c.level = item.level;
    c.direction = item.direction;
    c.topBoundaryId = findOrAddBoundary(item.topMd);
    c.bottomBoundaryId = findOrAddBoundary(item.bottomMd);
    c.source = "imported_interpretation";
    c.status = "confirmed";
    candidate.cycles.push_back(std::move(c));
    if (item.level == 4) ++l4Count;
    else ++l3Count;
  }

  for (const auto &p : candidate.cycles) {
    if (p.level != 3) continue;
    std::vector<InterpretationCycle *> kids;
    const auto *pa = boundaryById(candidate, p.topBoundaryId);
    const auto *pb = boundaryById(candidate, p.bottomBoundaryId);
    if (!pa || !pb) continue;
    for (auto &c : candidate.cycles) {
      if (c.level != 4 || c.segmentId != p.segmentId) continue;
      const auto *ca = boundaryById(candidate, c.topBoundaryId);
      const auto *cb = boundaryById(candidate, c.bottomBoundaryId);
      if (ca && cb && ca->md >= pa->md - 1e-6 && cb->md <= pb->md + 1e-6)
        kids.push_back(&c);
    }
    if (kids.empty()) continue;
    std::sort(kids.begin(), kids.end(), [&](const auto *l, const auto *r) {
      return boundaryById(candidate, l->topBoundaryId)->md <
             boundaryById(candidate, r->topBoundaryId)->md;
    });
    bool shared = kids.front()->topBoundaryId == p.topBoundaryId &&
                  kids.back()->bottomBoundaryId == p.bottomBoundaryId;
    for (size_t i = 1; i < kids.size() && shared; ++i)
      shared = (kids[i - 1]->bottomBoundaryId == kids[i]->topBoundaryId);
    if (shared) {
      for (auto *k : kids) k->parentId = p.id;
    }
  }

  std::sort(candidate.boundaries.begin(), candidate.boundaries.end(), [](const auto &a, const auto &b) {
    return a.md < b.md;
  });
  const auto issues = paleo::stratigraphy::validateInterpretation(candidate);
  if (!issues.empty()) {
    if (warnOut) *warnOut = QString::fromStdString(issues.front());
    return false;
  }
  well = std::move(candidate);
  if (importedL4Out) *importedL4Out = l4Count;
  if (importedL3Out) *importedL3Out = l3Count;
  return true;
}

bool ensureWellLoadedWithGr(DataService &service, InterpretationDocument &doc, long long wellId,
                            const CorrelationInputRequest &preferred,
                            const std::function<bool()> &cancel, QString *errorOut) {
  auto existing = std::find_if(doc.wells.begin(), doc.wells.end(),
                               [wellId](const auto &w) { return w.wellId == wellId; });
  const bool needRefresh = existing == doc.wells.end() ||
      existing->input.log.axis.empty() ||
      LasAliasMap::shared().canonicalCurve(QString::fromStdString(existing->input.log.name)) !=
          QLatin1String("GR");
  if (!needRefresh)
    return true;

  CorrelationWellSelection sel;
  if (!pickGrSelection(service, wellId, preferred, sel)) {
    if (errorOut) *errorOut = QStringLiteral("缺少可用测井曲线");
    return false;
  }
  if (existing != doc.wells.end() && !existing->input.log.axis.empty() &&
      existing->input.curveId == sel.curveId)
    return true;

  CorrelationInputRequest req;
  for (const auto &well : doc.wells) {
    CorrelationWellSelection item;
    if (well.wellId == wellId) {
      item = sel;
    } else if (well.input.curveId > 0) {
      item.wellId = well.input.wellId > 0 ? well.input.wellId : well.wellId;
      item.curveId = well.input.curveId;
      item.timeDepthId = well.input.timeDepthId;
      item.trajectoryId = well.input.trajectoryId;
      item.processed = well.input.processed;
      item.confirmedVertical = well.input.confirmedVertical;
      item.intervalTrackId = well.input.intervalTrackId;
      item.formationTrackId = well.input.formationTrackId;
      item.manualLevel3TrackId = well.input.manualLevel3TrackId;
    } else {
      continue;
    }
    req.wells.push_back(item);
  }
  if (existing == doc.wells.end())
    req.wells.push_back(sel);
  for (const auto &horizon : doc.snapshot.horizons)
    if (horizon.resourceId > 0 && !horizon.role.empty())
      req.horizons.push_back({horizon.resourceId, horizon.role});
  CorrelationInputSnapshot snap;
  std::string detail;
  if (!service.captureCorrelationInputs(req, snap, detail, cancel) || snap.wells.empty()) {
    if (errorOut) *errorOut = QString::fromStdString(detail.empty() ? "无法读取井曲线快照" : detail);
    return false;
  }
  for (const auto &input : snap.wells) {
    auto found = std::find_if(doc.wells.begin(), doc.wells.end(),
                              [&](const auto &w) { return w.wellId == input.wellId; });
    if (found != doc.wells.end()) {
      found->input = input;
      if (found->name.empty())
        found->name = input.well.wellName;
      for (const auto &warning : input.warnings)
        if (std::find(found->warnings.begin(), found->warnings.end(), warning) ==
            found->warnings.end())
          found->warnings.push_back(warning);
    } else {
      WellInterpretation w;
      w.wellId = input.wellId;
      w.name = input.well.wellName;
      w.input = input;
      w.warnings = input.warnings;
      doc.wells.push_back(std::move(w));
    }
  }
  doc.snapshot = std::move(snap);
  if (doc.projectId.empty())
    doc.projectId = doc.snapshot.projectId;
  return true;
}

bool loadStandaloneWellWithGr(DataService &service, long long wellId,
                              const CorrelationInputRequest &preferred,
                              const std::function<bool()> &cancel,
                              WellInterpretation &outWell, QString *errorOut) {
  CorrelationWellSelection sel;
  if (!pickGrSelection(service, wellId, preferred, sel)) {
    if (errorOut) *errorOut = QStringLiteral("缺少可用测井曲线");
    return false;
  }
  CorrelationInputRequest req;
  req.wells.push_back(sel);
  CorrelationInputSnapshot snap;
  std::string detail;
  if (!service.captureCorrelationInputs(req, snap, detail, cancel) || snap.wells.empty()) {
    if (errorOut) *errorOut = QString::fromStdString(detail.empty() ? "无法读取标准井快照" : detail);
    return false;
  }
  outWell = WellInterpretation{};
  outWell.wellId = snap.wells.front().wellId;
  outWell.name = snap.wells.front().well.wellName;
  outWell.input = snap.wells.front();
  outWell.warnings = outWell.input.warnings;
  return true;
}

} // namespace paleo::stratigraphy_seqref
