// 层：功能
#include "stratigraphyworkflow_state.h"
#include "stratigraphygeometry.h"
#include "stratigraphywebadapter.h"
#include "../io/lasalias.h"
#include "algorithms/stratigraphy/normalize.h"
#include "algorithms/stratigraphy/sequence_engine.h"
#include "algorithms/stratigraphy/sequence_orchestration.h"
#include "algorithms/stratigraphy/sequence_refinement.h"
#include <paleo_stratigraphy/quick_workflow.h>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

using namespace paleo::data;
using namespace paleo::stratigraphy;

namespace {

const std::vector<std::tuple<std::string, std::string, std::string>> kSegments{
    {"E12", "T70", "T72"},
    {"E3", "T72", "T73"},
    {"E4", "T73", "T80"},
};

bool isRegionalRole(const std::string &role) {
  return role == "T70" || role == "T72" || role == "T73" || role == "T80";
}

const InterpretationBoundary *boundaryNamed(const WellInterpretation &well, const std::string &name) {
  for (const auto &b : well.boundaries)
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

std::vector<std::string> requestedSegments(const QString &scope) {
  if (scope == QLatin1String("E12")) return {"E12"};
  if (scope == QLatin1String("E3")) return {"E3"};
  if (scope == QLatin1String("E4")) return {"E4"};
  return {"E12", "E3", "E4"};
}

double depthUnitScale(const DepthInfo &info) {
  const QString basis = QString::fromStdString(info.depthType).trimmed().toUpper();
  if (basis == QLatin1String("TVD") || basis == QLatin1String("TVDSS"))
    return std::numeric_limits<double>::quiet_NaN();
  const QString unit = QString::fromStdString(info.depthUnit).trimmed().toLower();
  if (unit.isEmpty() || unit == QLatin1String("m") || unit == QLatin1String("meter") ||
      unit == QLatin1String("meters"))
    return 1.0;
  if (unit == QLatin1String("ft") || unit == QLatin1String("feet"))
    return 0.3048;
  return std::numeric_limits<double>::quiet_NaN();
}

struct HorizonCandidatePick {
  double md = 0.0;
  int priority = 0;
  QString source;
};

void recordPick(std::map<std::string, HorizonCandidatePick> &picks, const std::string &role,
                double md, int priority, const QString &source) {
  if (!isRegionalRole(role) || !std::isfinite(md))
    return;
  auto it = picks.find(role);
  if (it == picks.end() || priority > it->second.priority ||
      (priority == it->second.priority && md < it->second.md))
    picks[role] = {md, priority, source};
}

void parseIntervalTops(const QString &rawName, const QString &trackName, double topMd, double bottomMd,
                       bool hasBottom, int priority, std::map<std::string, HorizonCandidatePick> &picks) {
  QString s = rawName.trimmed().toUpper();
  s.replace(QRegularExpression(QStringLiteral("[\\s_—–~]+")), QStringLiteral("-"));
  const QString compact = QString(s).remove(QLatin1Char('-'));
  const QString src = trackName + QStringLiteral(": ") + rawName;
  if (compact == QLatin1String("E12") || compact == QStringLiteral("恩平一二段") ||
      compact == QStringLiteral("恩平组一二段") || compact == QStringLiteral("恩平一、二段")) {
    recordPick(picks, "T70", topMd, priority, src);
    if (hasBottom) recordPick(picks, "T72", bottomMd, priority, src);
    return;
  }
  if (compact == QLatin1String("E3") || compact == QStringLiteral("恩平三段") ||
      compact == QStringLiteral("恩平组三段")) {
    recordPick(picks, "T72", topMd, priority, src);
    if (hasBottom) recordPick(picks, "T73", bottomMd, priority, src);
    return;
  }
  if (compact == QLatin1String("E4") || compact == QStringLiteral("恩平四段") ||
      compact == QStringLiteral("恩平组四段")) {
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

bool seedMissingFrameworkBounds(DataService &service, WellInterpretation &well, bool *seededOut,
                                QStringList *seededRolesOut) {
  std::map<std::string, double> existing;
  for (const char *role : {"T70", "T72", "T73", "T80"})
    if (const auto *b = boundaryNamed(well, role))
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

  std::map<std::string, HorizonCandidatePick> picks;
  for (const auto &group : plot.markers) {
    const double scale = depthUnitScale(group.value.depthInfo);
    if (!std::isfinite(scale))
      continue;
    const QString trackName = QString::fromStdString(group.value.trackName);
    for (const auto &m : group.value.markers) {
      const QString name = QString::fromStdString(m.markerName).trimmed().toUpper();
      if (isRegionalRole(name.toStdString()) && std::isfinite(m.depthValue))
        recordPick(picks, name.toStdString(), m.depthValue * scale, 3, trackName + QStringLiteral(": ") + name);
    }
  }
  for (const auto &group : plot.intervals) {
    const double scale = depthUnitScale(group.value.depthInfo);
    if (!std::isfinite(scale))
      continue;
    const QString trackName = QString::fromStdString(group.value.trackName);
    const QString kind = QString::fromStdString(group.value.trackType);
    const bool isSeismic = kind.contains(QStringLiteral("地震")) || trackName.contains(QStringLiteral("地震"));
    const int prio = isSeismic ? 2 : 1;
    for (const auto &row : group.value.intervals) {
      if (!std::isfinite(row.topDepth))
        continue;
      const double topMd = row.topDepth * scale;
      const bool hasBot = row.bottomNotPenetrated != 1 && std::isfinite(row.bottomDepth) &&
                          row.bottomDepth > row.topDepth;
      parseIntervalTops(QString::fromStdString(row.intervalName), trackName, topMd,
                        hasBot ? row.bottomDepth * scale : 0.0, hasBot, prio, picks);
    }
  }
  if (picks.empty())
    return false;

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
    if (seededOut) *seededOut = true;
    if (seededRolesOut && !seededRolesOut->contains(QString::fromStdString(role)))
      seededRolesOut->append(QString::fromStdString(role));
  }
  std::sort(well.boundaries.begin(), well.boundaries.end(), [](const auto &a, const auto &b) {
    return a.md < b.md;
  });
  return seededOut && *seededOut;
}

std::vector<long long> pickCurveIdForWell(DataService &service, long long wellId,
                                          const CorrelationInputRequest &preferred,
                                          CorrelationWellSelection *selOut) {
  std::vector<DataEntry> curves;
  std::string error;
  if (!service.listData("curves", wellId, curves, error))
    return {};
  auto isGr = [](const DataEntry &e) {
    return e.count > 0 && LasAliasMap::shared().canonicalCurve(QString::fromStdString(e.name)) == QLatin1String("GR");
  };
  CorrelationWellSelection sel;
  sel.wellId = wellId;
  const auto pref = std::find_if(preferred.wells.begin(), preferred.wells.end(),
                                 [wellId](const auto &w) { return w.wellId == wellId; });
  if (pref != preferred.wells.end())
    sel = *pref;
  if (!sel.curveId || std::none_of(curves.begin(), curves.end(),
                                   [&](const auto &c) { return c.id == sel.curveId && c.count > 0; })) {
    auto it = std::find_if(curves.begin(), curves.end(), isGr);
    if (it == curves.end())
      it = std::find_if(curves.begin(), curves.end(), [](const auto &c) { return c.count > 0; });
    if (it == curves.end())
      return {};
    sel.curveId = it->id;
  }
  std::vector<DataEntry> tracks;
  if (service.listData("intervals", wellId, tracks, error)) {
    for (const auto &t : tracks) {
      const QString nm = QString::fromStdString(t.name).trimmed().toUpper();
      if (!sel.intervalTrackId && (nm.contains(QStringLiteral("四级")) || nm == QLatin1String("L4")))
        sel.intervalTrackId = t.id;
      else if (!sel.manualLevel3TrackId && (nm.contains(QStringLiteral("三级")) || nm == QLatin1String("L3")))
        sel.manualLevel3TrackId = t.id;
      else if (!sel.formationTrackId && !nm.contains(QStringLiteral("三级")) &&
               !nm.contains(QStringLiteral("四级")) &&
               (nm == QStringLiteral("段") || nm.contains(QStringLiteral("组段"))))
        sel.formationTrackId = t.id;
    }
  }
  if (selOut)
    *selOut = sel;
  return {wellId};
}

bool ensureWellInDocument(DataService &service, InterpretationDocument &doc, long long wellId,
                          const CorrelationInputRequest &preferred, const CancelCheck &cancel,
                          QString *errorOut) {
  auto existing = std::find_if(doc.wells.begin(), doc.wells.end(),
                               [wellId](const auto &w) { return w.wellId == wellId; });
  const bool needCurveRefresh = existing == doc.wells.end() ||
      existing->input.log.axis.empty() ||
      LasAliasMap::shared().canonicalCurve(QString::fromStdString(existing->input.log.name)) != QLatin1String("GR");
  if (!needCurveRefresh)
    return true;

  CorrelationWellSelection sel;
  if (pickCurveIdForWell(service, wellId, preferred, &sel).empty()) {
    if (errorOut) *errorOut = QStringLiteral("缺少可用测井曲线");
    return false;
  }
  if (existing != doc.wells.end() && !existing->input.log.axis.empty() &&
      existing->input.curveId == sel.curveId)
    return true;

  CorrelationInputRequest req;
  req.wells.push_back(sel);
  CorrelationInputSnapshot snap;
  std::string detail;
  if (!service.captureCorrelationInputs(req, snap, detail, cancel) || snap.wells.empty()) {
    if (errorOut) *errorOut = QString::fromStdString(detail.empty() ? "无法读取井曲线快照" : detail);
    return false;
  }
  if (existing == doc.wells.end()) {
    WellInterpretation w;
    w.wellId = snap.wells.front().wellId;
    w.name = snap.wells.front().well.wellName;
    w.input = snap.wells.front();
    w.warnings = w.input.warnings;
    doc.wells.push_back(std::move(w));
    doc.snapshot.wells.push_back(snap.wells.front());
  } else {
    existing->input = snap.wells.front();
    for (auto &sw : doc.snapshot.wells)
      if (sw.wellId == wellId) sw = snap.wells.front();
  }
  return true;
}

InterpretationTemplate canonicalEnpingTemplate() {
  InterpretationTemplate t;
  t.id = "canonical-enping-v1";
  t.version = "1";
  t.name = "恩平组规范固定序列 (6/4/4)";
  t.status = "approved";
  t.referenceWellId = 0;

  const struct {
    const char *seg;
    std::vector<int> dirs;
  } defs[] = {
      {"E12", {1, 1, -1, 1, -1, 1}},
      {"E3", {-1, 1, -1, 1}},
      {"E4", {-1, 1, -1, 1}},
  };
  for (const auto &d : defs) {
    InterpretationTemplateSegment s;
    s.segmentId = d.seg;
    s.directions = d.dirs;
    const size_t n = d.dirs.size();
    s.boundaryFractions.reserve(n + 1);
    for (size_t i = 0; i <= n; ++i)
      s.boundaryFractions.push_back(double(i) / double(n));
    for (size_t i = 0; i < n; ++i)
      s.sequenceIdentities.push_back(
          std::string(d.seg) + "-" + (i + 1 < 10 ? "0" : "") + std::to_string(i + 1));
    t.segments.push_back(std::move(s));
  }
  return t;
}

bool hasManualSegmentCycles(const WellInterpretation &well, const std::string &segment) {
  return std::any_of(well.cycles.begin(), well.cycles.end(), [&](const auto &c) {
    return c.segmentId == segment &&
           (c.source == "manual" || c.source == "imported_interpretation" || c.status == "confirmed");
  });
}

void ensureCalculationConventions(WellInterpretation &well, GeometryOptions &g) {
  if (well.input.log.axisKind.empty() && well.input.depthInfo.depthType.empty() &&
      g.confirmedLogDepthType.empty()) {
    g.confirmedLogDepthType = "MD";
    if (g.confirmedDepthType.empty()) g.confirmedDepthType = "MD";
  }
  if (well.input.log.axisUnit.empty() && well.input.depthInfo.depthUnit.empty() &&
      g.confirmedDepthUnit.empty()) {
    g.confirmedDepthUnit = "m";
  }
}

bool runWebSemimarkovSegment(WellInterpretation &target, const WellInterpretation &reference,
                             const std::string &segment, const std::string &topName,
                             const std::string &bottomName, const QString &runId,
                             int *createdOut, QString *warnOut) {
  const auto *tTop = boundaryNamed(target, topName);
  const auto *tBot = boundaryNamed(target, bottomName);
  const auto *rTop = boundaryNamed(reference, topName);
  const auto *rBot = boundaryNamed(reference, bottomName);
  if (!tTop || !tBot || !(tBot->md > tTop->md) || !rTop || !rBot || !(rBot->md > rTop->md))
    return false;
  if (hasManualSegmentCycles(target, segment))
    return false;

  std::vector<const InterpretationCycle *> refL4;
  for (const auto &c : reference.cycles) {
    if (c.level != 4) continue;
    const auto *a = boundaryById(reference, c.topBoundaryId);
    const auto *b = boundaryById(reference, c.bottomBoundaryId);
    if (!a || !b || !(b->md > a->md)) continue;
    if (a->md >= rTop->md - 1e-6 && b->md <= rBot->md + 1e-6)
      refL4.push_back(&c);
  }
  std::sort(refL4.begin(), refL4.end(), [&](const auto *l, const auto *r) {
    return boundaryById(reference, l->topBoundaryId)->md < boundaryById(reference, r->topBoundaryId)->md;
  });
  if (refL4.empty())
    return false;

  const auto normTarget = paleo::stratigraphy_web::normalizeLogCurve(
      target.input.log.axis, target.input.log.values, -20.0, 500.0);
  if (normTarget.depth.size() < 10) {
    if (warnOut) *warnOut = QStringLiteral("有效 GR 采样不足");
    return false;
  }
  const double obsMin = normTarget.depth.front();
  const double obsMax = normTarget.depth.back();
  if (tTop->md < obsMin - 1e-6 || tTop->md >= obsMax - 2.0) {
    if (warnOut) *warnOut = QStringLiteral("顶界超出有效测井观测范围");
    return false;
  }
  const bool isOpen = tBot->md > obsMax + 1e-6;
  const double effectiveEnd = isOpen ? obsMax : tBot->md;

  paleo::stratigraphy_web::CurveSeries targetCurve;
  targetCurve.depth = normTarget.depth;
  targetCurve.channels["GR"] = normTarget.values;

  const auto normRef = paleo::stratigraphy_web::normalizeLogCurve(
      reference.input.log.axis, reference.input.log.values, -20.0, 500.0);
  paleo::stratigraphy_web::ReferenceWell refModel;
  refModel.curve.depth = normRef.depth;
  refModel.curve.channels["GR"] = normRef.values;
  refModel.formationTop = rTop->md;
  refModel.formationBottom = rBot->md;
  for (const auto *c : refL4) {
    const auto *a = boundaryById(reference, c->topBoundaryId);
    const auto *b = boundaryById(reference, c->bottomBoundaryId);
    refModel.cycles.push_back({c->id, a->md, b->md, c->direction});
  }

  std::vector<paleo::stratigraphy_web::SequenceAnchor> anchors{
      {0, tTop->md},
      {int(refModel.cycles.size()), effectiveEnd},
  };
  const auto orchestrated = paleo::stratigraphy_web::predictAnchoredSegments(
      targetCurve, refModel, anchors, isOpen);
  if (orchestrated.depths.size() < 2)
    return false;

  target.cycles.erase(std::remove_if(target.cycles.begin(), target.cycles.end(), [&](const auto &c) {
    return c.segmentId == segment && c.source == "algorithm";
  }), target.cycles.end());
  {
    std::set<std::string> usedIds;
    for (const auto &c : target.cycles) {
      usedIds.insert(c.topBoundaryId);
      usedIds.insert(c.bottomBoundaryId);
    }
    target.boundaries.erase(std::remove_if(target.boundaries.begin(), target.boundaries.end(),
        [&](const auto &b) {
          return (b.id.rfind("webseq-", 0) == 0 || b.role == "cycle") &&
                 b.source == "algorithm" && !usedIds.count(b.id);
        }), target.boundaries.end());
  }

  std::vector<std::string> boundIds(orchestrated.depths.size());
  boundIds.front() = tTop->id;
  boundIds.back() = tBot->id;
  if (isOpen) {
    InterpretationBoundary endB;
    endB.id = "webseq-" + runId.toStdString() + "-" + segment + "-end";
    endB.name = "观测终点";
    endB.role = "observed_limit";
    endB.md = endB.originalMd = orchestrated.depths.back();
    endB.source = "observed_limit";
    endB.status = "review";
    boundIds.back() = endB.id;
    target.boundaries.push_back(std::move(endB));
  }
  for (size_t i = 1; i + 1 < orchestrated.depths.size(); ++i) {
    InterpretationBoundary b;
    b.id = "webseq-" + runId.toStdString() + "-" + segment + "-b" + std::to_string(i);
    b.name = segment + " #" + std::to_string(i);
    b.role = "cycle";
    b.md = b.originalMd = orchestrated.depths[i];
    b.source = "algorithm";
    b.status = "review";
    target.boundaries.push_back(std::move(b));
    boundIds[i] = target.boundaries.back().id;
  }

  const size_t nCycles = boundIds.size() - 1;
  for (size_t i = 0; i < nCycles; ++i) {
    InterpretationCycle c;
    c.id = "webseq-" + runId.toStdString() + "-" + segment + "-c" + std::to_string(i);
    c.name = (i < refL4.size() && !refL4[i]->name.empty())
        ? refL4[i]->name
        : (segment + "-" + (i + 1 < 10 ? "0" : "") + std::to_string(i + 1));
    c.segmentId = segment;
    c.level = 4;
    c.direction = i < orchestrated.signs.size() ? orchestrated.signs[i] : 0;
    c.topBoundaryId = boundIds[i];
    c.bottomBoundaryId = boundIds[i + 1];
    c.source = "algorithm";
    c.status = "review";
    target.cycles.push_back(std::move(c));
    if (createdOut) ++(*createdOut);
  }
  return true;
}

QString runUniformTemplateDivision(DataService &service, InterpretationDocument &doc,
                                   const QList<qlonglong> &loadedTargets,
                                   const StratigraphySequenceRequest &request,
                                   const std::vector<std::string> &segList,
                                   long long resolvedRefId, const GeometryOptions &g,
                                   const CancelCheck &cancel) {
  std::string error;
  auto discovery = discoverQuickReferences(service, g, cancel, 2.0);
  std::vector<InterpretationTemplate> stored;
  if (service.listReferenceTemplates(stored, error))
    stored.insert(stored.end(), discovery.templates.begin(), discovery.templates.end());
  for (const auto &cand : stored)
    if (std::none_of(doc.templates.begin(), doc.templates.end(),
                     [&](const auto &t) { return t.id == cand.id && t.version == cand.version; }))
      doc.templates.push_back(cand);
  std::vector<TemplateAssignment> assignments;
  if (!request.referenceTemplateKey.isEmpty()) {
    const auto parts = request.referenceTemplateKey.split(QLatin1Char('|'));
    if (parts.size() == 2) {
      InterpretationTemplate tpl;
      if (!service.readReferenceTemplate(parts[0].toStdString(), parts[1].toStdString(), tpl, error))
        return QString::fromStdString(error);
      if (tpl.status == "adopted") tpl.status = "approved";
      for (const qlonglong id : loadedTargets)
        if (id != tpl.referenceWellId)
          for (const std::string &seg : segList)
            assignments.push_back({id, seg, tpl});
    }
  } else {
    auto plan = planQuickTemplates(doc, g, resolvedRefId, request.segmentScope.toStdString(),
                                   2.0, discovery.manualReferences);
    if (!plan.ready()) {
      QStringList errs;
      for (const auto &iss : plan.issues)
        if (iss.blocking) errs.append(QString::fromStdString(iss.message));
      return errs.isEmpty() ? QStringLiteral("无可用统一模板") : errs.join(QStringLiteral("；"));
    }
    assignments = std::move(plan.assignments);
  }
  doc = propagateTemplates(doc, assignments, g, cancel, {}, request.segmentScope.toStdString());
  return {};
}

QString runWebSemimarkovDivision(InterpretationDocument &doc, const QList<qlonglong> &loadedTargets,
                                 const std::vector<std::string> &segList, long long resolvedRefId,
                                 const QString &runId, QStringList &skipped, int &totalCreated) {
  auto refIt = std::find_if(doc.wells.begin(), doc.wells.end(),
                            [resolvedRefId](const auto &w) { return w.wellId == resolvedRefId; });
  if (refIt == doc.wells.end())
    return QStringLiteral("未找到可用的标准井（请先选择标准井或改用规范序列方法）");
  const WellInterpretation refCopy = *refIt;
  std::vector<long long> wholeFallbackIds;
  for (const qlonglong id : loadedTargets) {
    if (id == resolvedRefId) continue;
    auto targetIt = std::find_if(doc.wells.begin(), doc.wells.end(),
                                 [id](const auto &w) { return w.wellId == id; });
    if (targetIt == doc.wells.end()) continue;
    bool anySeg = false;
    for (const auto &entry : kSegments) {
      const std::string &seg = std::get<0>(entry);
      if (std::find(segList.begin(), segList.end(), seg) == segList.end()) continue;
      QString warn;
      try {
        if (runWebSemimarkovSegment(*targetIt, refCopy, seg, std::get<1>(entry),
                                    std::get<2>(entry), runId, &totalCreated, &warn))
          anySeg = true;
        else if (!warn.isEmpty())
          skipped.append(QString::fromStdString(targetIt->name) + QLatin1Char('/') +
                         QString::fromStdString(seg) + QLatin1Char(':') + warn);
      } catch (const std::exception &e) {
        skipped.append(QString::fromStdString(targetIt->name) + QLatin1Char(':') +
                       QString::fromUtf8(e.what()));
      }
    }
    if (!anySeg)
      wholeFallbackIds.push_back(id);
  }
  if (!wholeFallbackIds.empty() && totalCreated == 0) {
    const auto payload = paleo::stratigraphy_web::computeSequence(
        doc, wholeFallbackIds, resolvedRefId, runId);
    for (const auto &rowVal : payload.value("wells").toArray()) {
      const auto rowObj = rowVal.toObject();
      if (rowObj.contains("error"))
        skipped.append(rowObj.value("error").toString());
      else
        totalCreated += std::max(0, int(rowObj.value("boundaries").toArray().size()) - 1);
    }
  }
  paleo::stratigraphy::reconcileLinkEndpoints(doc);
  return {};
}

QString runCanonicalEventsDivision(InterpretationDocument &doc, const QList<qlonglong> &loadedTargets,
                                   const StratigraphySequenceRequest &request,
                                   const std::vector<std::string> &segList,
                                   const GeometryOptions &g, const CancelCheck &cancel) {
  const InterpretationTemplate canonical = canonicalEnpingTemplate();
  std::vector<TemplateAssignment> assignments;
  std::vector<TemplateAssignment> fallbackAssignments;
  for (const qlonglong id : loadedTargets) {
    auto it = std::find_if(doc.wells.begin(), doc.wells.end(),
                           [id](const auto &w) { return w.wellId == id; });
    if (it == doc.wells.end()) continue;
    for (const auto &entry : kSegments) {
      const std::string &seg = std::get<0>(entry);
      if (std::find(segList.begin(), segList.end(), seg) == segList.end()) continue;
      const auto *a = boundaryNamed(*it, std::get<1>(entry));
      const auto *b = boundaryNamed(*it, std::get<2>(entry));
      if (!a || !b || !(b->md > a->md)) continue;
      if (hasManualSegmentCycles(*it, seg)) continue;
      assignments.push_back({id, seg, canonical});
    }
  }
  if (assignments.empty())
    return QStringLiteral("所选井缺少可用于划段的 T70/T72/T73/T80 顶底界面，请先补齐大层框架");
  doc = propagateTemplates(doc, assignments, g, cancel, {}, request.segmentScope.toStdString());
  for (const auto &a : assignments) {
    auto it = std::find_if(doc.wells.begin(), doc.wells.end(),
                           [&](const auto &w) { return w.wellId == a.wellId; });
    if (it == doc.wells.end()) continue;
    const bool hasSegCycles = std::any_of(it->cycles.begin(), it->cycles.end(),
        [&](const auto &c) { return c.segmentId == a.segmentId && c.level == 4; });
    if (!hasSegCycles)
      fallbackAssignments.push_back(a);
  }
  if (!fallbackAssignments.empty()) {
    const bool savedAllow = doc.profile.allowTemplateGuidedCandidates;
    doc.profile.allowTemplateGuidedCandidates = true;
    doc = propagateTemplates(doc, fallbackAssignments, g, cancel, {},
                             request.segmentScope.toStdString());
    doc.profile.allowTemplateGuidedCandidates = savedAllow;
  }
  return {};
}

} // namespace

StratigraphySequencePreflight StratigraphyWorkflow::preflightSequences(
    const StratigraphySequenceRequest &request) const {
  StratigraphySequencePreflight out;
  const QList<qlonglong> targetIds = request.wellIds.isEmpty() ? documentWellIds() : request.wellIds;
  const auto segments = requestedSegments(request.segmentScope);

  for (const auto &w : d->document.wells) {
    int l4Count = 0;
    for (const auto &c : w.cycles)
      if (c.level == 4) ++l4Count;
    if (l4Count > 0) {
      out.references.append({
          tr("%1（当前方案 %2 个四级旋回）").arg(QString::fromStdString(w.name)).arg(l4Count),
          w.wellId, QString(), QStringLiteral("document")});
      out.hasManualReference = true;
    }
  }

  DataService service;
  std::string error;
  const bool dbOk = !d->path.isEmpty() && service.openProjectReadOnly(d->path.toStdString(), error);
  if (dbOk) {
    std::vector<InterpretationTemplate> saved;
    if (service.listReferenceTemplates(saved, error)) {
      for (const auto &t : saved)
        out.references.append({
            tr("%1 · %2（已登记模板）").arg(QString::fromStdString(t.name), QString::fromStdString(t.version)),
            t.referenceWellId, QString::fromStdString(t.id + "|" + t.version), QStringLiteral("template")});
    }
  }

  for (const qlonglong wellId : targetIds) {
    StratigraphySequencePreflightRow row;
    row.wellId = wellId;
    for (const auto &w : d->wells)
      if (w.id == wellId) row.wellName = w.name;
    auto it = std::find_if(d->document.wells.begin(), d->document.wells.end(),
                           [wellId](const auto &w) { return w.wellId == wellId; });
    WellInterpretation probe;
    if (it != d->document.wells.end()) {
      probe = *it;
      if (row.wellName.isEmpty()) row.wellName = QString::fromStdString(probe.name);
      row.existingCycles = int(probe.cycles.size());
      for (const auto &b : probe.boundaries)
        if (b.locked && !isRegionalRole(b.role)) ++row.protectedAnchors;
    } else {
      probe.wellId = wellId;
      if (row.wellName.isEmpty()) row.wellName = QString::number(wellId);
    }

    QStringList seededRoles;
    if (request.seedFrameworkFromProject && dbOk)
      seedMissingFrameworkBounds(service, probe, &row.seededFramework, &seededRoles);

    for (const std::string &seg : segments) {
      const auto segIt = std::find_if(kSegments.begin(), kSegments.end(),
                                      [&](const auto &entry) { return std::get<0>(entry) == seg; });
      if (segIt == kSegments.end()) continue;
      const auto *a = boundaryNamed(probe, std::get<1>(*segIt));
      const auto *b = boundaryNamed(probe, std::get<2>(*segIt));
      if (a && b && b->md > a->md)
        row.readySegments.append(QString::fromStdString(seg));
      else
        row.missingSegments.append(QString::fromStdString(seg));
    }

    if (request.method == StratigraphySequenceMethod::WebSemimarkov &&
        request.referenceWellId > 0 && request.referenceWellId == wellId) {
      row.note = tr("作为标准参考井保留");
      out.rows.append(row);
      continue;
    }

    row.ready = !row.readySegments.isEmpty();
    if (row.ready) {
      ++out.readyWellCount;
      if (!seededRoles.isEmpty())
        row.note = tr("将从工区层位补齐 %1").arg(seededRoles.join(QStringLiteral("/")));
      else if (!row.missingSegments.isEmpty())
        row.note = tr("缺少 %1 边界，其余段可划分").arg(row.missingSegments.join(QStringLiteral("/")));
      else
        row.note = tr("就绪（%1）").arg(row.readySegments.join(QStringLiteral("/")));
    } else {
      row.note = tr("缺少段顶底界（T70/T72/T73/T80），需先建立大层框架或补充层位");
    }
    out.rows.append(row);
  }

  QString methodDesc;
  if (request.method == StratigraphySequenceMethod::UniformTemplate || !request.referenceTemplateKey.isEmpty())
    methodDesc = tr("统一模板传播");
  else if (request.method == StratigraphySequenceMethod::WebSemimarkov ||
           (request.method == StratigraphySequenceMethod::Auto && out.hasManualReference))
    methodDesc = tr("标准井匹配（Web 半马尔可夫 + 小波融合）");
  else
    methodDesc = tr("恩平组规范固定序列（E12 6 / E3 4 / E4 4 曲线事件解码）");

  out.summary = tr("%1 · 就绪 %2/%3 口井").arg(methodDesc).arg(out.readyWellCount).arg(out.rows.size());
  return out;
}

void StratigraphyWorkflow::divideFrameworkSequences(const StratigraphySequenceRequest &request) {
  if (d->task || isWebRunning() || !d->tasks || d->path.isEmpty() || d->readOnly) {
    emit statusChanged(tr("请打开可写工程并等待当前任务完成"));
    return;
  }
  const QList<qlonglong> targetIds = request.wellIds.isEmpty() ? documentWellIds() : request.wellIds;
  if (targetIds.isEmpty()) {
    emit statusChanged(tr("请先勾选参与框架内层序划分的井"));
    return;
  }

  std::set<qlonglong> docIds;
  for (const auto &w : d->document.wells) docIds.insert(w.wellId);
  const bool sameWells = std::all_of(targetIds.begin(), targetIds.end(),
                                     [&](qlonglong id) { return docIds.count(id) > 0; });

  const auto path = d->path.toStdString();
  const auto generation = d->generation;
  const auto preferred = d->preferred;
  auto result = std::make_shared<InterpretationDocument>(d->document);
  auto reportText = std::make_shared<QString>();

  auto *task = d->tasks->start(tr("框架内层序"),
      [path, targetIds, request, preferred, result, reportText](PaleoTask *task) -> QString {
    try {
      DataService service;
      std::string error;
      if (!service.openProject(path, error))
        return QString::fromStdString(error);
      auto g = paleo::stratigraphy_native::geometry(service, result->viewStateJson);
      const CancelCheck cancel = [task] { return task->cancelRequested(); };

      QStringList skipped;
      QList<qlonglong> loadedTargets;
      for (const qlonglong id : targetIds) {
        QString loadErr;
        if (ensureWellInDocument(service, *result, id, preferred, cancel, &loadErr))
          loadedTargets.append(id);
        else
          skipped.append(QString::number(id) + QStringLiteral("(") + loadErr + QStringLiteral(")"));
      }
      if (request.referenceWellId > 0) {
        QString refErr;
        ensureWellInDocument(service, *result, request.referenceWellId, preferred, cancel, &refErr);
      }
      if (loadedTargets.isEmpty())
        return tr("所选井均缺少可用曲线资料：%1").arg(skipped.join(QStringLiteral("；")));

      for (auto &w : result->wells) {
        if (!targetIds.contains(w.wellId) && w.wellId != request.referenceWellId)
          continue;
        if (request.seedFrameworkFromProject)
          seedMissingFrameworkBounds(service, w, nullptr, nullptr);
        ensureCalculationConventions(w, g);
      }

      if (result->id.empty()) {
        result->id = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
        result->name = "地层对比";
        result->created = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
      }
      if (result->projectId.empty())
        result->projectId = result->snapshot.projectId;

      const auto segList = requestedSegments(request.segmentScope);
      const QString runId = QUuid::createUuid().toString(QUuid::WithoutBraces);

      long long resolvedRefId = request.referenceWellId;
      if (!resolvedRefId) {
        for (const auto &w : result->wells)
          if (std::any_of(w.cycles.begin(), w.cycles.end(), [](const auto &c) { return c.level == 4; })) {
            resolvedRefId = w.wellId;
            break;
          }
      }

      StratigraphySequenceMethod effective = request.method;
      if (effective == StratigraphySequenceMethod::Auto) {
        if (!request.referenceTemplateKey.isEmpty())
          effective = StratigraphySequenceMethod::UniformTemplate;
        else if (resolvedRefId > 0)
          effective = StratigraphySequenceMethod::WebSemimarkov;
        else
          effective = StratigraphySequenceMethod::CanonicalEvents;
      }

      int totalCreated = 0;
      QString methodLabel;
      QString methodErr;

      if (effective == StratigraphySequenceMethod::UniformTemplate) {
        methodLabel = tr("统一模板");
        methodErr = runUniformTemplateDivision(service, *result, loadedTargets, request, segList,
                                               resolvedRefId, g, cancel);
      } else if (effective == StratigraphySequenceMethod::WebSemimarkov) {
        methodLabel = tr("标准井匹配");
        methodErr = runWebSemimarkovDivision(*result, loadedTargets, segList, resolvedRefId, runId,
                                             skipped, totalCreated);
      } else {
        methodLabel = tr("恩平规范序列 (6/4/4)");
        methodErr = runCanonicalEventsDivision(*result, loadedTargets, request, segList, g, cancel);
      }
      if (!methodErr.isEmpty())
        return methodErr;

      int cycleSum = 0;
      double minMd = std::numeric_limits<double>::infinity(), maxMd = -minMd;
      for (const auto &w : result->wells) {
        if (!targetIds.contains(w.wellId)) continue;
        cycleSum += int(w.cycles.size());
        for (const auto &c : w.cycles) {
          if (const auto *top = boundaryById(w, c.topBoundaryId)) minMd = std::min(minMd, top->md);
          if (const auto *bot = boundaryById(w, c.bottomBoundaryId)) maxMd = std::max(maxMd, bot->md);
        }
      }
      if (cycleSum == 0) {
        QString why;
        for (const auto &w : result->wells)
          if (targetIds.contains(w.wellId) && !w.warnings.empty())
            why = QString::fromStdString(w.warnings.back());
        return tr("未生成旋回（%1）%2")
            .arg(why.isEmpty() ? skipped.join(QStringLiteral("；")) : why,
                 skipped.isEmpty() ? QString() : QStringLiteral(" · ") + skipped.first());
      }
      if (std::isfinite(minMd) && maxMd > minMd) {
        auto view = QJsonDocument::fromJson(QByteArray::fromStdString(result->viewStateJson)).object();
        if (view.value("flatten").toString().isEmpty()) {
          const double pad = std::max(10.0, (maxMd - minMd) * 0.08);
          view["top"] = minMd - pad;
          view["bottom"] = maxMd + pad;
          result->viewStateJson = QJsonDocument(view).toJson(QJsonDocument::Compact).toStdString();
        }
      }
      *reportText = tr("框架内层序完成（%1）：%2 口井共 %3 个旋回%4；请复核并保存分层版本")
                        .arg(methodLabel)
                        .arg(loadedTargets.size())
                        .arg(cycleSum)
                        .arg(skipped.isEmpty() ? QString()
                                               : tr("（部分跳过 %1 项，见诊断）").arg(skipped.size()));
      return {};
    } catch (const std::exception &e) {
      return QString::fromUtf8(e.what());
    }
  });

  if (!task) {
    emit statusChanged(tr("无法启动框架内层序任务"));
    return;
  }
  d->task = task;
  emit busyChanged(true);
  connect(task, &PaleoTask::finished, this, [this, task, result, reportText, generation, sameWells] {
    if (generation != d->generation) return;
    d->task = nullptr;
    emit busyChanged(false);
    if (task->state() != PaleoTask::State::Succeeded) {
      emit statusChanged(task->errorText());
      return;
    }
    if (sameWells)
      d->remember();
    else {
      d->history.clear();
      d->future.clear();
    }
    d->document = std::move(*result);
    d->dirty = true;
    emit documentReplaced();
    emit changed();
    emit statusChanged(*reportText);
  });
}
