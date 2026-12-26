// 层：功能
#include "stratigraphyworkflow_state.h"
#include "stratigraphyworkflow_seqref.h"
#include "stratigraphygeometry.h"
#include "stratigraphywebadapter.h"
#include "algorithms/stratigraphy/normalize.h"
#include "algorithms/stratigraphy/sequence_engine.h"
#include "algorithms/stratigraphy/sequence_orchestration.h"
#include "algorithms/stratigraphy/sequence_refinement.h"
#include <paleo_stratigraphy/quick_workflow.h>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <set>

using namespace paleo::data;
using namespace paleo::stratigraphy;
namespace seqref = paleo::stratigraphy_seqref;

namespace {

const std::vector<std::tuple<std::string, std::string, std::string>> kSegments{
    {"E12", "T70", "T72"},
    {"E3", "T72", "T73"},
    {"E4", "T73", "T80"},
};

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

bool hasManualSegmentCycles(const WellInterpretation &well, const std::string &segment) {
  return std::any_of(well.cycles.begin(), well.cycles.end(), [&](const auto &c) {
    return c.segmentId == segment &&
           (c.source == "manual" || c.source == "imported_interpretation" || c.status == "confirmed");
  });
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

std::vector<QJsonObject> buildPositionalEvidence(const paleo::stratigraphy_web::OrchestratedSequence &orch) {
  std::vector<QJsonObject> out(orch.depths.size());
  size_t offset = 0;
  for (size_t si = 0; si < orch.segments.size(); ++si) {
    const auto &seg = orch.segments[si];
    const size_t count = seg.refinement.depths.size();
    for (size_t j = 0; j < count; ++j) {
      const size_t merged = offset + j;
      if (merged >= orch.depths.size() || !out[merged].isEmpty())
        continue;
      QJsonObject ev;
      ev["method"] = QString::fromStdString(seg.method);
      ev["selector"] = QString::fromStdString(seg.refinement.selected);
      ev["refined"] = seg.refinement.changed;
      ev["segmentIndex"] = int(si);
      if (j < seg.prediction.boundaries.size()) {
        const auto &b = seg.prediction.boundaries[j];
        ev["confidence"] = b.confidence;
        QJsonArray alts;
        for (const auto &alt : b.alternatives)
          alts.append(QJsonObject{{"depth", alt.depth}, {"probability", alt.probability}});
        ev["alternatives"] = alts;
      }
      out[merged] = ev;
    }
    offset += count > 0 ? count - 1 : 0;
  }
  return out;
}

void attachL3HierarchyFromReference(WellInterpretation &target,
                                    const WellInterpretation &reference,
                                    const std::vector<const InterpretationCycle *> &refL4,
                                    const std::string &segment,
                                    double rTopMd, double rBotMd,
                                    const std::vector<std::string> &boundIds,
                                    const QString &runId) {
  std::vector<const InterpretationCycle *> refL3;
  for (const auto &c : reference.cycles) {
    if (c.level != 3) continue;
    const auto *a = boundaryById(reference, c.topBoundaryId);
    const auto *b = boundaryById(reference, c.bottomBoundaryId);
    if (!a || !b || !(b->md > a->md)) continue;
    if (a->md >= rTopMd - 2.0 && b->md <= rBotMd + 2.0)
      refL3.push_back(&c);
  }
  if (refL3.empty())
    return;
  std::sort(refL3.begin(), refL3.end(), [&](const auto *l, const auto *r) {
    return boundaryById(reference, l->topBoundaryId)->md < boundaryById(reference, r->topBoundaryId)->md;
  });

  size_t childCursor = 0;
  for (size_t pIdx = 0; pIdx < refL3.size() && childCursor < refL4.size(); ++pIdx) {
    const auto *pa = boundaryById(reference, refL3[pIdx]->topBoundaryId);
    const auto *pb = boundaryById(reference, refL3[pIdx]->bottomBoundaryId);
    std::vector<size_t> matched;
    for (size_t k = childCursor; k < refL4.size(); ++k) {
      const auto *ca = boundaryById(reference, refL4[k]->topBoundaryId);
      const auto *cb = boundaryById(reference, refL4[k]->bottomBoundaryId);
      const double mid = 0.5 * (ca->md + cb->md);
      if (mid >= pa->md - 1e-6 && mid <= pb->md + 1e-6)
        matched.push_back(k);
    }
    if (matched.empty()) continue;
    const size_t first = matched.front(), last = matched.back();
    if (last + 1 >= boundIds.size()) continue;
    InterpretationCycle parent;
    parent.id = "webseq-" + runId.toStdString() + "-" + segment + "-l3-" + std::to_string(pIdx);
    parent.name = refL3[pIdx]->name.empty()
        ? (segment + " L3-" + std::to_string(pIdx + 1))
        : refL3[pIdx]->name;
    parent.segmentId = segment;
    parent.level = 3;
    parent.direction = refL3[pIdx]->direction;
    parent.topBoundaryId = boundIds[first];
    parent.bottomBoundaryId = boundIds[last + 1];
    parent.source = "algorithm";
    parent.status = "review";
    for (auto &c : target.cycles) {
      if (c.segmentId == segment && c.level == 4 && c.source == "algorithm") {
        for (size_t k = first; k <= last; ++k) {
          if (c.topBoundaryId == boundIds[k] && c.bottomBoundaryId == boundIds[k + 1])
            c.parentId = parent.id;
        }
      }
    }
    target.cycles.push_back(std::move(parent));
    childCursor = last + 1;
  }
}

bool collectSegmentAnchors(const WellInterpretation &target,
                           const std::string &topId, double topMd,
                           const std::string &endId, double effectiveEnd,
                           int templateCount, bool isOpen,
                           std::vector<paleo::stratigraphy_web::SequenceAnchor> &anchors,
                           std::map<int, std::string> &pinned) {
  anchors = {{0, topMd}, {templateCount, effectiveEnd}};
  pinned[0] = topId;
  pinned[templateCount] = endId;

  std::vector<const InterpretationBoundary *> locks;
  for (const auto &b : target.boundaries)
    if (b.locked && b.md > topMd + 1e-6 && b.md < effectiveEnd - 1e-6)
      locks.push_back(&b);
  if (locks.empty())
    return true;
  if (isOpen)
    return false;

  std::vector<const InterpretationCycle *> existing;
  for (const auto &c : target.cycles) {
    if (c.level != 4) continue;
    const auto *a = boundaryById(target, c.topBoundaryId);
    const auto *b = boundaryById(target, c.bottomBoundaryId);
    if (a && b && a->md >= topMd - 1e-6 && b->md <= effectiveEnd + 1e-6)
      existing.push_back(&c);
  }
  std::sort(existing.begin(), existing.end(), [&](const auto *l, const auto *r) {
    return boundaryById(target, l->topBoundaryId)->md < boundaryById(target, r->topBoundaryId)->md;
  });
  if (int(existing.size()) != templateCount)
    return false;
  std::vector<std::string> chain{existing.front()->topBoundaryId};
  for (const auto *c : existing) chain.push_back(c->bottomBoundaryId);
  for (size_t i = 0; i + 1 < existing.size(); ++i)
    if (existing[i]->bottomBoundaryId != existing[i + 1]->topBoundaryId)
      return false;
  for (const auto *lock : locks) {
    const auto pos = std::find(chain.begin(), chain.end(), lock->id);
    if (pos == chain.end()) return false;
    const int idx = int(pos - chain.begin());
    if (idx > 0 && idx < templateCount) {
      anchors.push_back({idx, lock->md});
      pinned[idx] = lock->id;
    }
  }
  std::sort(anchors.begin(), anchors.end(),
            [](const auto &l, const auto &r) { return l.templateIndex < r.templateIndex; });
  return true;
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
  // Boundary pointers dangle once cycles/boundaries are erased or pushed back
  // below; keep the endpoint identity by value for the whole rebuild.
  const std::string topBoundaryId = tTop->id;
  const std::string bottomBoundaryId = tBot->id;
  const double topMd = tTop->md;
  const double bottomMd = tBot->md;
  if (hasManualSegmentCycles(target, segment))
    return false;

  std::vector<const InterpretationCycle *> refL4;
  for (const auto &c : reference.cycles) {
    if (c.level != 4) continue;
    const auto *a = boundaryById(reference, c.topBoundaryId);
    const auto *b = boundaryById(reference, c.bottomBoundaryId);
    if (!a || !b || !(b->md > a->md)) continue;
    if (a->md >= rTop->md - 2.0 && b->md <= rBot->md + 2.0)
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
  const double obsMin = normTarget.depth.front(), obsMax = normTarget.depth.back();
  if (topMd < obsMin - 1e-6 || topMd >= obsMax - 2.0) {
    if (warnOut) *warnOut = QStringLiteral("顶界超出有效测井观测范围");
    return false;
  }
  const bool isOpen = bottomMd > obsMax + 1e-6;
  const double effectiveEnd = isOpen ? obsMax : bottomMd;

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
    refModel.cycles.push_back({c->id, boundaryById(reference, c->topBoundaryId)->md,
                               boundaryById(reference, c->bottomBoundaryId)->md, c->direction});
  }

  std::vector<paleo::stratigraphy_web::SequenceAnchor> anchors;
  std::map<int, std::string> pinned;
  if (!collectSegmentAnchors(target, topBoundaryId, topMd, bottomBoundaryId, effectiveEnd,
                             int(refModel.cycles.size()), isOpen, anchors, pinned)) {
    if (warnOut) *warnOut = QStringLiteral("内部保护点与参考模板数量不兼容");
    return false;
  }

  const auto orchestrated = paleo::stratigraphy_web::predictAnchoredSegments(
      targetCurve, refModel, anchors, isOpen);
  if (orchestrated.depths.size() < 2)
    return false;

  const WellInterpretation backup = target;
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

  const auto evidenceByPos = buildPositionalEvidence(orchestrated);
  std::vector<std::string> boundIds(orchestrated.depths.size());
  boundIds.front() = topBoundaryId;
  boundIds.back() = bottomBoundaryId;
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
    bool isPinned = false;
    for (const auto &anc : anchors) {
      if (anc.templateIndex > 0 && anc.templateIndex < int(refModel.cycles.size()) &&
          std::abs(orchestrated.depths[i] - anc.depth) < 1e-6 && pinned.count(anc.templateIndex) &&
          !pinned[anc.templateIndex].empty()) {
        boundIds[i] = pinned[anc.templateIndex];
        isPinned = true;
        break;
      }
    }
    if (isPinned) continue;
    InterpretationBoundary b;
    b.id = "webseq-" + runId.toStdString() + "-" + segment + "-b" + std::to_string(i);
    b.name = segment + " #" + std::to_string(i);
    b.role = "cycle";
    b.md = b.originalMd = orchestrated.depths[i];
    b.source = "algorithm";
    b.status = "review";
    if (!evidenceByPos[i].isEmpty())
      b.evidenceJson = QJsonDocument(evidenceByPos[i]).toJson(QJsonDocument::Compact).toStdString();
    target.boundaries.push_back(std::move(b));
    boundIds[i] = target.boundaries.back().id;
  }

  const size_t nCycles = boundIds.size() - 1;
  int created = 0;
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
    ++created;
  }
  if (!isOpen && nCycles == refL4.size())
    attachL3HierarchyFromReference(target, reference, refL4, segment, rTop->md, rBot->md, boundIds, runId);

  const auto issues = validateInterpretation(target);
  if (!issues.empty()) {
    target = backup;
    if (warnOut) *warnOut = QString::fromStdString(issues.front());
    return false;
  }
  if (createdOut) *createdOut += created;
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

QString runWebSemimarkovDivision(DataService &service, InterpretationDocument &doc,
                                 const QList<qlonglong> &loadedTargets,
                                 const CorrelationInputRequest &preferred,
                                 const std::vector<std::string> &segList,
                                 long long resolvedRefId, const WellInterpretation *externalRef,
                                 const QString &runId, const CancelCheck &cancel,
                                 QStringList &skipped, int &totalCreated) {
  const WellInterpretation *refPtr = nullptr;
  WellInterpretation localRef;
  if (externalRef && externalRef->wellId == resolvedRefId) {
    refPtr = externalRef;
  } else {
    auto it = std::find_if(doc.wells.begin(), doc.wells.end(),
                           [resolvedRefId](const auto &w) { return w.wellId == resolvedRefId; });
    if (it != doc.wells.end()) {
      localRef = *it;
      refPtr = &localRef;
    } else if (resolvedRefId > 0 &&
               seqref::loadStandaloneWellWithGr(service, resolvedRefId, preferred, cancel, localRef)) {
      seqref::importProjectManualCyclesIntoWell(service, localRef, false);
      refPtr = &localRef;
    }
  }
  if (!refPtr || refPtr->cycles.empty())
    return QStringLiteral("未找到可用的标准井（请先选择标准井或改用规范序列方法）");

  const WellInterpretation refCopy = *refPtr;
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
    if (!anySeg && !hasManualSegmentCycles(*targetIt, "E12"))
      wholeFallbackIds.push_back(id);
  }
  bool addedExternalRef = false;
  if (!wholeFallbackIds.empty() &&
      std::none_of(doc.wells.begin(), doc.wells.end(),
                   [resolvedRefId](const auto &w) { return w.wellId == resolvedRefId; })) {
    doc.wells.push_back(refCopy);
    addedExternalRef = true;
  }
  for (long long id : wholeFallbackIds) {
    if (std::none_of(doc.wells.begin(), doc.wells.end(),
                     [resolvedRefId](const auto &w) { return w.wellId == resolvedRefId; })) {
      skipped.append(QString::number(id) + QStringLiteral(": 标准井未载入文档，无法整井回退"));
      continue;
    }
    try {
      const auto payload = paleo::stratigraphy_web::computeSequence(
          doc, {id}, resolvedRefId, runId);
      for (const auto &rowVal : payload.value("wells").toArray()) {
        const auto rowObj = rowVal.toObject();
        if (rowObj.contains("error"))
          skipped.append(rowObj.value("error").toString());
        else
          totalCreated += std::max(0, int(rowObj.value("boundaries").toArray().size()) - 1);
      }
    } catch (const std::exception &e) {
      skipped.append(QString::number(id) + QLatin1Char(':') + QString::fromUtf8(e.what()));
    }
  }
  if (addedExternalRef)
    doc.wells.erase(std::remove_if(doc.wells.begin(), doc.wells.end(),
        [resolvedRefId](const auto &w) { return w.wellId == resolvedRefId; }), doc.wells.end());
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
    return {};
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

QString executeDivideSequences(const std::string &path, const QList<qlonglong> &targetIds,
                               const StratigraphySequenceRequest &request,
                               const CorrelationInputRequest &preferred,
                               InterpretationDocument &doc, const CancelCheck &cancel,
                               QString &reportOut) {
  DataService service;
  std::string error;
  if (!service.openProject(path, error))
    return QString::fromStdString(error);
  auto g = paleo::stratigraphy_native::geometry(service, doc.viewStateJson);

  QStringList skipped;
  QList<qlonglong> loadedTargets;
  for (const qlonglong id : targetIds) {
    QString loadErr;
    if (seqref::ensureWellLoadedWithGr(service, doc, id, preferred, cancel, &loadErr))
      loadedTargets.append(id);
    else
      skipped.append(QString::number(id) + QLatin1Char('(') + loadErr + QLatin1Char(')'));
  }
  if (loadedTargets.isEmpty())
    return StratigraphyWorkflow::tr("所选井均缺少可用曲线资料：%1")
        .arg(skipped.join(QStringLiteral("；")));

  int importedManualCycles = 0;
  for (auto &w : doc.wells) {
    if (!targetIds.contains(w.wellId) && w.wellId != request.referenceWellId) continue;
    if (request.importProjectManualCycles && w.cycles.empty()) {
      int impL4 = 0, impL3 = 0;
      seqref::importProjectManualCyclesIntoWell(service, w, false, &impL4, &impL3);
      importedManualCycles += impL4 + impL3;
    }
    if (request.seedFrameworkFromProject) seqref::seedMissingFrameworkBounds(service, w, false);
    ensureCalculationConventions(w, g);
  }
  if (doc.id.empty()) {
    doc.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    doc.name = "地层对比";
    doc.created = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
  }
  if (doc.projectId.empty()) doc.projectId = doc.snapshot.projectId;

  long long resolvedRefId = request.referenceWellId;
  if (!resolvedRefId) {
    for (const auto &w : doc.wells)
      if (std::any_of(w.cycles.begin(), w.cycles.end(), [](const auto &c) { return c.level == 4; })) {
        resolvedRefId = w.wellId;
        break;
      }
  }
  WellInterpretation externalRef;
  bool hasExternalRef = false;
  if (!resolvedRefId) {
    for (const auto &r : seqref::discoverProjectReferenceWells(service, doc, loadedTargets)) {
      if (seqref::loadStandaloneWellWithGr(service, r.wellId, preferred, cancel, externalRef) &&
          seqref::importProjectManualCyclesIntoWell(service, externalRef, true)) {
        resolvedRefId = r.wellId;
        hasExternalRef = true;
        break;
      }
    }
  } else if (std::none_of(doc.wells.begin(), doc.wells.end(),
                          [resolvedRefId](const auto &w) { return w.wellId == resolvedRefId; })) {
    if (seqref::loadStandaloneWellWithGr(service, resolvedRefId, preferred, cancel, externalRef)) {
      seqref::importProjectManualCyclesIntoWell(service, externalRef, true);
      hasExternalRef = true;
    }
  }

  StratigraphySequenceMethod effective = request.method;
  if (effective == StratigraphySequenceMethod::Auto) {
    if (!request.referenceTemplateKey.isEmpty()) effective = StratigraphySequenceMethod::UniformTemplate;
    else if (resolvedRefId > 0) effective = StratigraphySequenceMethod::WebSemimarkov;
    else effective = StratigraphySequenceMethod::CanonicalEvents;
  }
  const auto segList = requestedSegments(request.segmentScope);
  const QString runId = QUuid::createUuid().toString(QUuid::WithoutBraces);
  int totalCreated = 0;
  QString methodLabel, methodErr;
  const bool allManual = std::all_of(loadedTargets.begin(), loadedTargets.end(), [&](qlonglong id) {
    auto it = std::find_if(doc.wells.begin(), doc.wells.end(), [id](const auto &w) { return w.wellId == id; });
    return it != doc.wells.end() && !it->cycles.empty();
  });
  if (effective == StratigraphySequenceMethod::UniformTemplate) {
    methodLabel = StratigraphyWorkflow::tr("统一模板");
    methodErr = runUniformTemplateDivision(service, doc, loadedTargets, request, segList, resolvedRefId, g, cancel);
  } else if (effective == StratigraphySequenceMethod::WebSemimarkov) {
    methodLabel = StratigraphyWorkflow::tr("标准井匹配");
    if (!allManual || importedManualCycles == 0)
      methodErr = runWebSemimarkovDivision(service, doc, loadedTargets, preferred, segList, resolvedRefId,
                                           hasExternalRef ? &externalRef : nullptr, runId, cancel, skipped, totalCreated);
  } else {
    methodLabel = StratigraphyWorkflow::tr("恩平规范序列 (6/4/4)");
    if (!allManual || importedManualCycles == 0)
      methodErr = runCanonicalEventsDivision(doc, loadedTargets, request, segList, g, cancel);
  }
  if (!methodErr.isEmpty() && importedManualCycles == 0) return methodErr;

  int cycleSum = 0;
  double minMd = std::numeric_limits<double>::infinity(), maxMd = -minMd;
  for (const auto &w : doc.wells) {
    if (!targetIds.contains(w.wellId)) continue;
    cycleSum += int(w.cycles.size());
    for (const auto &c : w.cycles) {
      if (const auto *top = boundaryById(w, c.topBoundaryId)) minMd = std::min(minMd, top->md);
      if (const auto *bot = boundaryById(w, c.bottomBoundaryId)) maxMd = std::max(maxMd, bot->md);
    }
  }
  if (cycleSum == 0) {
    QString why;
    for (const auto &w : doc.wells)
      if (targetIds.contains(w.wellId) && !w.warnings.empty()) why = QString::fromStdString(w.warnings.back());
    return StratigraphyWorkflow::tr("未生成旋回（%1）%2")
        .arg(why.isEmpty() ? skipped.join(QStringLiteral("；")) : why,
             skipped.isEmpty() ? QString() : QStringLiteral(" · ") + skipped.first());
  }
  if (std::isfinite(minMd) && maxMd > minMd) {
    auto view = QJsonDocument::fromJson(QByteArray::fromStdString(doc.viewStateJson)).object();
    if (view.value("flatten").toString().isEmpty()) {
      const double pad = std::max(10.0, (maxMd - minMd) * 0.08);
      view["top"] = minMd - pad;
      view["bottom"] = maxMd + pad;
      doc.viewStateJson = QJsonDocument(view).toJson(QJsonDocument::Compact).toStdString();
    }
  }
  reportOut = StratigraphyWorkflow::tr("框架内层序完成（%1）：%2 口井共 %3 个旋回%4；请复核并保存分层版本")
                  .arg(methodLabel).arg(loadedTargets.size()).arg(cycleSum)
                  .arg(importedManualCycles > 0
                           ? StratigraphyWorkflow::tr("（含载入人工 %1 个）").arg(importedManualCycles)
                           : (skipped.isEmpty() ? QString()
                                                : StratigraphyWorkflow::tr("（部分跳过 %1 项）").arg(skipped.size())));
  return {};
}

} // namespace

StratigraphySequencePreflight StratigraphyWorkflow::preflightSequences(
    const StratigraphySequenceRequest &request) const {
  StratigraphySequencePreflight out;
  const QList<qlonglong> targetIds = request.wellIds.isEmpty() ? documentWellIds() : request.wellIds;
  const auto segments = requestedSegments(request.segmentScope);

  QSet<qlonglong> refWellIds;
  for (const auto &w : d->document.wells) {
    const int l4Count = int(std::count_if(w.cycles.begin(), w.cycles.end(),
                                          [](const auto &c) { return c.level == 4; }));
    if (l4Count > 0) {
      out.references.append({
          tr("%1（当前方案 %2 个四级旋回）").arg(QString::fromStdString(w.name)).arg(l4Count),
          w.wellId, QString(), QStringLiteral("document")});
      refWellIds.insert(w.wellId);
      out.hasManualReference = true;
    }
  }

  DataService service;
  std::string error;
  const bool dbOk = !d->path.isEmpty() && service.openProjectReadOnly(d->path.toStdString(), error);
  QList<seqref::ProjectManualWellSummary> projRefs;
  if (dbOk) {
    std::vector<InterpretationTemplate> saved;
    if (service.listReferenceTemplates(saved, error)) {
      for (const auto &t : saved)
        out.references.append({
            tr("%1 · %2（已登记模板）").arg(QString::fromStdString(t.name), QString::fromStdString(t.version)),
            t.referenceWellId, QString::fromStdString(t.id + "|" + t.version), QStringLiteral("template")});
    }
    projRefs = seqref::discoverProjectReferenceWells(service, d->document, targetIds);
    for (const auto &r : projRefs) {
      if (refWellIds.contains(r.wellId)) continue;
      out.references.append({
          tr("%1（工区人工标准井 · %2 四级 / %3 三级）")
              .arg(r.wellName).arg(r.l4Count).arg(r.l3Count),
          r.wellId, QString(), QStringLiteral("project_manual")});
      refWellIds.insert(r.wellId);
      out.hasManualReference = true;
    }
  }

  const bool allowOpenBottom = request.method == StratigraphySequenceMethod::WebSemimarkov ||
      (request.method == StratigraphySequenceMethod::Auto &&
       out.hasManualReference && request.referenceTemplateKey.isEmpty());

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
        if (b.locked && !seqref::isRegionalRole(b.role)) ++row.protectedAnchors;
    } else {
      probe.wellId = wellId;
      if (row.wellName.isEmpty()) row.wellName = QString::number(wellId);
    }

    const auto manualInfo = dbOk ? seqref::inspectProjectManualCycles(service, wellId)
                                 : seqref::ProjectManualWellSummary{};
    if (manualInfo.l4Count > 0 && request.importProjectManualCycles && row.existingCycles == 0) {
      row.hasProjectManualCycles = true;
      row.ready = true;
      for (const std::string &seg : segments) {
        const QString qs = QString::fromStdString(seg);
        if (manualInfo.readySegments.contains(qs)) row.readySegments.append(qs);
      }
      if (!row.readySegments.isEmpty()) {
        ++out.readyWellCount;
        row.note = tr("工区已有人工旋回（%1 四级 / %2 三级），将载入并保护")
                       .arg(manualInfo.l4Count).arg(manualInfo.l3Count);
        out.rows.append(row);
        continue;
      }
    }

    if (request.method == StratigraphySequenceMethod::WebSemimarkov &&
        request.referenceWellId > 0 && request.referenceWellId == wellId &&
        (!request.importProjectManualCycles || manualInfo.l4Count == 0)) {
      row.note = tr("作为标准参考井保留");
      out.rows.append(row);
      continue;
    }

    QStringList seededRoles;
    if (request.seedFrameworkFromProject && dbOk)
      seqref::seedMissingFrameworkBounds(service, probe, manualInfo.l4Count > 0,
                                         &row.seededFramework, &seededRoles);

    double obsMin = 0.0, obsMax = 0.0;
    const bool hasGr = dbOk && seqref::readWellGrDepthRange(service, d->document, wellId, &obsMin, &obsMax);
    bool anyBeyondObs = false;

    for (const std::string &seg : segments) {
      const auto segIt = std::find_if(kSegments.begin(), kSegments.end(),
                                      [&](const auto &entry) { return std::get<0>(entry) == seg; });
      if (segIt == kSegments.end()) continue;
      const auto *a = boundaryNamed(probe, std::get<1>(*segIt));
      const auto *b = boundaryNamed(probe, std::get<2>(*segIt));
      const QString qs = QString::fromStdString(seg);
      if (a && b && b->md > a->md) {
        if (!hasGr) {
          row.missingSegments.append(qs);
        } else if (a->md >= obsMin - 1e-6 && b->md <= obsMax + 1e-6) {
          row.readySegments.append(qs);
        } else if (a->md >= obsMin - 1e-6 && a->md < obsMax - 10.0 && b->md > obsMax + 1e-6) {
          if (allowOpenBottom) {
            row.openBottom = true;
            row.readySegments.append(qs + tr("(开放底)"));
          } else {
            anyBeyondObs = true;
            row.missingSegments.append(qs);
          }
        } else {
          anyBeyondObs = true;
          row.missingSegments.append(qs);
        }
      } else if (a && allowOpenBottom && hasGr && a->md >= obsMin - 1e-6 && a->md < obsMax - 10.0) {
        row.openBottom = true;
        row.readySegments.append(qs + tr("(开放底)"));
      } else {
        row.missingSegments.append(qs);
      }
    }

    row.ready = !row.readySegments.isEmpty();
    if (row.ready) {
      ++out.readyWellCount;
      if (row.openBottom)
        row.note = tr("支持开放底（观测到 %1 m）").arg(obsMax, 0, 'f', 1);
      else if (!seededRoles.isEmpty())
        row.note = tr("将从工区层位补齐 %1").arg(seededRoles.join(QStringLiteral("/")));
      else if (!row.missingSegments.isEmpty())
        row.note = tr("缺少 %1 边界，其余段可划分").arg(row.missingSegments.join(QStringLiteral("/")));
      else
        row.note = tr("就绪（%1）").arg(row.readySegments.join(QStringLiteral("/")));
    } else if (!hasGr) {
      row.note = tr("缺少可用 GR 测井曲线");
    } else if (anyBeyondObs) {
      row.note = tr("目标层段底界超出 GR 观测（%1 m），请改用「标准井匹配」或检查框架")
                     .arg(obsMax, 0, 'f', 1);
    } else {
      row.note = tr("本井不含恩平组 T70/T72/T73/T80 框架（需先建立大层框架或选择恩平组井）");
    }
    out.rows.append(row);
  }

  if (out.readyWellCount == 0 && dbOk)
    out.projectReadyWellCount = int(projRefs.size());

  QString methodDesc;
  if (request.method == StratigraphySequenceMethod::UniformTemplate || !request.referenceTemplateKey.isEmpty())
    methodDesc = tr("统一模板传播");
  else if (request.method == StratigraphySequenceMethod::WebSemimarkov ||
           (request.method == StratigraphySequenceMethod::Auto && out.hasManualReference))
    methodDesc = tr("标准井匹配（半马尔可夫 + 小波融合）");
  else
    methodDesc = tr("恩平组规范固定序列（E12 6 / E3 4 / E4 4 曲线事件解码）");

  out.summary = out.readyWellCount == 0 && out.projectReadyWellCount > 0
      ? tr("%1 · 所选井 0/%2 就绪（工区另有 %3 口恩平组人工标准井可选）")
            .arg(methodDesc).arg(out.rows.size()).arg(out.projectReadyWellCount)
      : tr("%1 · 就绪 %2/%3 口井").arg(methodDesc).arg(out.readyWellCount).arg(out.rows.size());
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
      return executeDivideSequences(path, targetIds, request, preferred, *result,
                                    [task] { return task->cancelRequested(); }, *reportText);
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
      d->advanceRevision();
    }
    d->document = std::move(*result);
    emit documentReplaced();
    emit changed();
    emit statusChanged(*reportText);
  });
}
