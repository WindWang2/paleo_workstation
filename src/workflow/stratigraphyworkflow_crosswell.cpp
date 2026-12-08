// 层：功能
#include "stratigraphyworkflow_state.h"
#include "stratigraphyworkflow_seqref.h"
#include "algorithms/stratigraphy/crosswell.h"
#include "algorithms/stratigraphy/normalize.h"
#include "algorithms/stratigraphy/routing.h"
#include "algorithms/stratigraphy/sequence_engine.h"

#include <paleo_stratigraphy/core.h>

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <optional>
#include <queue>
#include <set>
#include <unordered_map>

using namespace paleo::data;
using namespace paleo::stratigraphy;
namespace cw = paleo::stratigraphy_web;
namespace seqref = paleo::stratigraphy_seqref;

namespace {

constexpr const char *kRegionalRoles[] = {"T70", "T72", "T73", "T80"};
constexpr const char *kSegmentNames[] = {"E12", "E3", "E4"};

const InterpretationBoundary *boundaryById(const WellInterpretation &well, const std::string &id) {
  for (const auto &b : well.boundaries)
    if (b.id == id)
      return &b;
  return nullptr;
}

const InterpretationBoundary *regionalBoundary(const WellInterpretation &well, const std::string &role) {
  for (const auto &b : well.boundaries)
    if ((b.role == role || b.name == role) && !b.role.starts_with("candidate:") && std::isfinite(b.md))
      return &b;
  return nullptr;
}

const WellInterpretation *findWell(const InterpretationDocument &doc, long long id) {
  for (const auto &w : doc.wells)
    if (w.wellId == id)
      return &w;
  return nullptr;
}

WellInterpretation *findWellMut(InterpretationDocument &doc, long long id) {
  for (auto &w : doc.wells)
    if (w.wellId == id)
      return &w;
  return nullptr;
}

const WellInfoRecord *findWellInfo(const std::vector<WellInfoRecord> &infos, long long id) {
  for (const auto &rec : infos)
    if (rec.id == id)
      return &rec;
  return nullptr;
}

int countRegionalBounds(const WellInterpretation &well) {
  int count = 0;
  for (const char *role : kRegionalRoles)
    if (regionalBoundary(well, role))
      ++count;
  return count;
}

std::pair<int, int> countLevels(const WellInterpretation &well) {
  int l3 = 0, l4 = 0;
  for (const auto &c : well.cycles) {
    if (c.level == 3) ++l3;
    else if (c.level == 4) ++l4;
  }
  return {l3, l4};
}

bool wantsLevel(StratigraphyCrosswellLevels mode, int level) {
  if (mode == StratigraphyCrosswellLevels::L3Only) return level == 3;
  if (mode == StratigraphyCrosswellLevels::L4Only) return level == 4;
  return level == 3 || level == 4;
}

QList<qlonglong> deduplicateIds(const QList<qlonglong> &ids) {
  QList<qlonglong> out;
  std::set<qlonglong> seen;
  for (qlonglong id : ids) {
    if (id > 0 && seen.insert(id).second)
      out.append(id);
  }
  return out;
}

// Compute a deterministic linear section order traversing the Kruskal MST of
// wellhead coordinates: double-BFS locates diameter endpoints (u, v), then a
// guided DFS visits side branches before stepping along the diameter spine so
// all N wells stay in spatially continuous order for adjacent-column tying.
QList<qlonglong> computeLinearSpatialOrder(const std::vector<cw::SpatialWell> &spatial,
                                           const QList<qlonglong> &fallbackOrder) {
  if (spatial.size() <= 2)
    return fallbackOrder;
  for (const auto &w : spatial)
    if (!std::isfinite(w.x) || !std::isfinite(w.y))
      return fallbackOrder;

  const auto mst = cw::spatialPairs(spatial);
  if (mst.size() + 1 != spatial.size())
    return fallbackOrder;

  std::map<long long, std::vector<long long>> adj;
  std::vector<long long> sortedIds;
  sortedIds.reserve(spatial.size());
  for (const auto &w : spatial) {
    const long long id = std::stoll(w.id);
    sortedIds.push_back(id);
    adj[id] = {};
  }
  std::sort(sortedIds.begin(), sortedIds.end());
  for (const auto &edge : mst) {
    const long long a = std::stoll(edge.left);
    const long long b = std::stoll(edge.right);
    adj[a].push_back(b);
    adj[b].push_back(a);
  }
  for (auto &[id, nbrs] : adj)
    std::sort(nbrs.begin(), nbrs.end());

  const auto bfs = [&](long long start) {
    std::map<long long, int> dist;
    std::map<long long, long long> parent;
    std::queue<long long> q;
    dist[start] = 0;
    parent[start] = -1;
    q.push(start);
    long long farthest = start;
    while (!q.empty()) {
      const long long cur = q.front();
      q.pop();
      if (dist[cur] > dist[farthest] || (dist[cur] == dist[farthest] && cur < farthest))
        farthest = cur;
      for (long long nxt : adj[cur]) {
        if (dist.count(nxt)) continue;
        dist[nxt] = dist[cur] + 1;
        parent[nxt] = cur;
        q.push(nxt);
      }
    }
    return std::make_pair(farthest, std::move(parent));
  };

  long long u = bfs(sortedIds.front()).first;
  auto [v, parentFromU] = bfs(u);
  std::map<long long, std::pair<double, double>> xy;
  for (const auto &w : spatial)
    xy[std::stoll(w.id)] = {w.x, w.y};
  if (xy[v].first < xy[u].first ||
      (xy[v].first == xy[u].first && (xy[v].second < xy[u].second ||
       (xy[v].second == xy[u].second && v < u)))) {
    std::swap(u, v);
    parentFromU = bfs(u).second;
  }

  std::set<long long> onSpine;
  for (long long cur = v; cur != -1; cur = parentFromU.at(cur))
    onSpine.insert(cur);

  QList<qlonglong> ordered;
  std::set<long long> visited;
  auto dfs = [&](auto &self, long long node) -> void {
    visited.insert(node);
    ordered.append(node);
    long long spineChild = -1;
    for (long long nxt : adj[node]) {
      if (visited.count(nxt)) continue;
      if (onSpine.count(nxt)) {
        spineChild = nxt;
        continue;
      }
      self(self, nxt);
    }
    if (spineChild != -1 && !visited.count(spineChild))
      self(self, spineChild);
  };
  dfs(dfs, u);
  return ordered.size() == fallbackOrder.size() ? ordered : fallbackOrder;
}

QList<qlonglong> resolveInitialTargetOrder(const InterpretationDocument &doc,
                                           const StratigraphyCrosswellRequest &request) {
  const QList<qlonglong> raw = request.wellIds.isEmpty() ? [&] {
    QList<qlonglong> ids;
    for (const auto &w : doc.wells) ids.append(w.wellId);
    return ids;
  }() : deduplicateIds(request.wellIds);

  if (request.ordering != StratigraphyCrosswellOrder::CurrentSection || doc.wells.empty())
    return raw;

  std::set<qlonglong> targetSet(raw.begin(), raw.end());
  QList<qlonglong> out;
  std::set<qlonglong> added;
  for (const auto &w : doc.wells) {
    if (targetSet.count(w.wellId) && added.insert(w.wellId).second)
      out.append(w.wellId);
  }
  for (qlonglong id : raw) {
    if (added.insert(id).second)
      out.append(id);
  }
  return out;
}

std::optional<cw::FeatureBank> buildFeatureBank(const WellInterpretation &well) {
  if (well.input.log.axis.empty() || well.input.log.values.empty())
    return std::nullopt;
  try {
    const auto normalized = cw::normalizeLogCurve(well.input.log.axis, well.input.log.values,
                                                  -20.0, 500.0);
    cw::CurveSeries curve;
    curve.depth = normalized.depth;
    curve.channels["GR"] = normalized.values;
    return cw::FeatureBank(curve);
  } catch (...) {
    return std::nullopt;
  }
}

bool isGenericCycleName(const std::string &name) {
  return name.empty() || name == "正旋回" || name == "反旋回" || name == "方向待定";
}

std::string descriptiveCycleName(const std::string &raw, const std::string &segment,
                                 const std::string &levelStr, std::size_t ordinal) {
  if (!isGenericCycleName(raw))
    return raw;
  const std::string prefix = segment.empty() ? levelStr : (segment + "-" + levelStr);
  return prefix + "-" + std::to_string(ordinal + 1);
}

struct CycleRow {
  const InterpretationCycle *cycle = nullptr;
  double topMd = 0.0;
  double bottomMd = 0.0;
  bool observedLimit = false;
  std::string displayName;
};

std::vector<CycleRow> collectLevelRows(const WellInterpretation &well, int level,
                                       const std::string &segmentFilter) {
  std::vector<CycleRow> rows;
  for (const auto &c : well.cycles) {
    if (c.level != level) continue;
    if (segmentFilter == "__OTHER__") {
      if (c.segmentId == "E12" || c.segmentId == "E3" || c.segmentId == "E4")
        continue;
    } else if (!segmentFilter.empty() && c.segmentId != segmentFilter) {
      continue;
    }
    const auto *top = boundaryById(well, c.topBoundaryId);
    const auto *bot = boundaryById(well, c.bottomBoundaryId);
    if (!top || !bot || !(bot->md > top->md))
      continue;
    rows.push_back({&c, top->md, bot->md, bot->role == "observed_limit", c.name});
  }
  std::sort(rows.begin(), rows.end(), [](const CycleRow &a, const CycleRow &b) {
    return a.topMd != b.topMd ? a.topMd < b.topMd : a.bottomMd < b.bottomMd;
  });
  for (std::size_t i = 0; i < rows.size(); ++i) {
    const std::string lvl = level == 3 ? "L3" : "L4";
    rows[i].displayName = descriptiveCycleName(rows[i].cycle->name,
                                                 rows[i].cycle->segmentId, lvl, i);
  }
  return rows;
}

bool linkCoversPair(const InterpretationLink &link, const std::string &type,
                    long long lw, const std::string &lObj,
                    long long rw, const std::string &rObj) {
  const auto &a = link.left;
  const auto &b = link.right;
  if (a.type != type || b.type != type)
    return false;
  return (a.wellId == lw && a.objectId == lObj && b.wellId == rw && b.objectId == rObj) ||
         (a.wellId == rw && a.objectId == rObj && b.wellId == lw && b.objectId == lObj);
}

struct CorrelateContext {
  InterpretationDocument *doc = nullptr;
  const StratigraphyCrosswellRequest *request = nullptr;
  QString runId;
  std::vector<cw::RouteRequest> routes;
  QJsonArray matchesJson;
  QJsonArray unmatchedJson;
  int horizonCount = 0;
  int l3Count = 0;
  int l4Count = 0;
  int skippedDuplicateCount = 0;
};

void matchHorizonPair(const WellInterpretation &left, const WellInterpretation &right,
                      int leftTrack, int rightTrack, CorrelateContext &ctx) {
  for (const char *role : kRegionalRoles) {
    const auto *lb = regionalBoundary(left, role);
    const auto *rb = regionalBoundary(right, role);
    if (!lb || !rb) continue;
    const bool dup = std::any_of(ctx.doc->links.begin(), ctx.doc->links.end(),
        [&](const auto &link) {
          return linkCoversPair(link, "boundaries", left.wellId, lb->id, right.wellId, rb->id);
        });
    if (dup) {
      ++ctx.skippedDuplicateCount;
      continue;
    }
    InterpretationLink link;
    link.id = "weblink-hor-" + std::string(role) + "-" +
              std::to_string(left.wellId) + "-" + std::to_string(right.wellId);
    link.name = role;
    link.left = {left.wellId, "boundaries", lb->id, Missing};
    link.right = {right.wellId, "boundaries", rb->id, Missing};
    link.status = "review";
    link.source = "algorithm";
    link.score = 1.0;
    // DataService validates link.level in {"L3", "L4", "local"}; horizon ties are
    // stored as "local" with "weblink-hor-" id prefix and recognized as horizons on resolve.
    link.level = "local";
    link.runId = ctx.runId.toStdString();
    ctx.doc->links.push_back(link);
    ++ctx.horizonCount;

    ctx.routes.push_back({link.id, leftTrack, rightTrack, lb->md, rb->md,
                          leftTrack * 1000.0 + 400.0, rightTrack * 1000.0 - 400.0, 2, 0.0});
    ctx.matchesJson.append(QJsonObject{
        {"id", QString::fromStdString(link.id)},
        {"leftWellId", qlonglong(left.wellId)},
        {"rightWellId", qlonglong(right.wellId)},
        {"leftWellName", QString::fromStdString(left.name)},
        {"rightWellName", QString::fromStdString(right.name)},
        {"leftSequenceId", QString::fromStdString(lb->id)},
        {"rightSequenceId", QString::fromStdString(rb->id)},
        {"leftName", QString::fromUtf8(role)},
        {"rightName", QString::fromUtf8(role)},
        {"level", QStringLiteral("horizon")},
        {"leftTopMd", lb->md},
        {"rightTopMd", rb->md},
        {"score", 1.0},
        {"matchMethod", QStringLiteral("horizon")}});
  }
}

void recordUnmatchedCycle(const WellInterpretation &well, const CycleRow &row,
                          const std::string &levelStr, CorrelateContext &ctx) {
  ctx.unmatchedJson.append(QJsonObject{
      {"wellId", qlonglong(well.wellId)},
      {"wellName", QString::fromStdString(well.name)},
      {"cycleId", QString::fromStdString(row.cycle->id)},
      {"name", QString::fromStdString(row.displayName)},
      {"level", QString::fromStdString(levelStr)},
      {"topMd", row.topMd},
      {"bottomMd", row.bottomMd}});
}

void matchCycleBucket(const WellInterpretation &left, const WellInterpretation &right,
                      const std::optional<cw::FeatureBank> &leftBank,
                      const std::optional<cw::FeatureBank> &rightBank,
                      const std::vector<CycleRow> &leftRows,
                      const std::vector<CycleRow> &rightRows,
                      int leftTrack, int rightTrack, int level,
                      CorrelateContext &ctx) {
  if (leftRows.empty() || rightRows.empty())
    return;

  const std::string levelStr = level == 3 ? "L3" : "L4";
  const bool haveBanks = leftBank.has_value() && rightBank.has_value();
  const bool useFeature =
      ctx.request->method == StratigraphyCrosswellMethod::FeatureSimilarity ||
      (ctx.request->method == StratigraphyCrosswellMethod::Auto && haveBanks);

  cw::CrosswellAlignment alignment;
  QString matchMethodTag;
  if (useFeature && haveBanks) {
    std::vector<cw::CrosswellInterval> leftIv, rightIv;
    leftIv.reserve(leftRows.size());
    rightIv.reserve(rightRows.size());
    for (const auto &r : leftRows) leftIv.push_back({r.topMd, r.bottomMd, r.observedLimit});
    for (const auto &r : rightRows) rightIv.push_back({r.topMd, r.bottomMd, r.observedLimit});
    alignment = cw::orderedIntervalMatches(leftIv, rightIv, *leftBank, *rightBank,
                                           ctx.request->minimumScore);
    matchMethodTag = QStringLiteral("feature_dp");
  } else if (ctx.request->method != StratigraphyCrosswellMethod::FeatureSimilarity) {
    const std::size_t count = std::min(leftRows.size(), rightRows.size());
    for (std::size_t i = 0; i < count; ++i) {
      double score = 1.0;
      if (haveBanks) {
        score = cw::intervalSimilarity(
            leftBank->interval(leftRows[i].topMd, leftRows[i].bottomMd),
            rightBank->interval(rightRows[i].topMd, rightRows[i].bottomMd));
      }
      alignment.matches.push_back({int(i), int(i), score});
    }
    for (std::size_t i = count; i < leftRows.size(); ++i)
      alignment.skippedLeft.push_back(int(i));
    for (std::size_t i = count; i < rightRows.size(); ++i)
      alignment.skippedRight.push_back(int(i));
    matchMethodTag = QStringLiteral("top_down");
  } else {
    return;
  }

  for (int li : alignment.skippedLeft)
    if (li >= 0 && std::size_t(li) < leftRows.size())
      recordUnmatchedCycle(left, leftRows[std::size_t(li)], levelStr, ctx);
  for (int ri : alignment.skippedRight)
    if (ri >= 0 && std::size_t(ri) < rightRows.size())
      recordUnmatchedCycle(right, rightRows[std::size_t(ri)], levelStr, ctx);

  const int prio = level == 4 ? 3 : 4;
  for (const auto &match : alignment.matches) {
    const auto &lRow = leftRows[std::size_t(match.left)];
    const auto &rRow = rightRows[std::size_t(match.right)];
    const bool dup = std::any_of(ctx.doc->links.begin(), ctx.doc->links.end(),
        [&](const auto &link) {
          return linkCoversPair(link, "cycles", left.wellId, lRow.cycle->id,
                                right.wellId, rRow.cycle->id);
        });
    if (dup) {
      ++ctx.skippedDuplicateCount;
      continue;
    }

    InterpretationLink link;
    link.id = "weblink-" + std::to_string(left.wellId) + "-" + lRow.cycle->id + "-" +
              std::to_string(right.wellId) + "-" + rRow.cycle->id;
    link.name = lRow.displayName;
    link.left = {left.wellId, "cycles", lRow.cycle->id, Missing};
    link.right = {right.wellId, "cycles", rRow.cycle->id, Missing};
    link.status = "review";
    link.source = "algorithm";
    link.score = match.score;
    link.level = levelStr;
    link.runId = ctx.runId.toStdString();
    ctx.doc->links.push_back(link);
    if (level == 3) ++ctx.l3Count;
    else ++ctx.l4Count;

    const double exitX = leftTrack * 1000.0 + 400.0;
    const double entryX = rightTrack * 1000.0 - 400.0;
    ctx.routes.push_back({link.id, leftTrack, rightTrack, lRow.topMd, rRow.topMd, exitX, entryX, prio, 0.0});
    ctx.routes.push_back({link.id + "#bot", leftTrack, rightTrack, lRow.bottomMd, rRow.bottomMd,
                          exitX, entryX, prio, 0.0});

    ctx.matchesJson.append(QJsonObject{
        {"id", QString::fromStdString(link.id)},
        {"leftWellId", qlonglong(left.wellId)},
        {"rightWellId", qlonglong(right.wellId)},
        {"leftWellName", QString::fromStdString(left.name)},
        {"rightWellName", QString::fromStdString(right.name)},
        {"leftSequenceId", QString::fromStdString(lRow.cycle->id)},
        {"rightSequenceId", QString::fromStdString(rRow.cycle->id)},
        {"leftName", QString::fromStdString(lRow.displayName)},
        {"rightName", QString::fromStdString(rRow.displayName)},
        {"level", QString::fromStdString(levelStr)},
        {"leftTopMd", lRow.topMd},
        {"leftBottomMd", lRow.bottomMd},
        {"rightTopMd", rRow.topMd},
        {"rightBottomMd", rRow.bottomMd},
        {"score", match.score},
        {"matchMethod", matchMethodTag}});
  }
}

void matchCyclesBetweenPair(const WellInterpretation &left, const WellInterpretation &right,
                            const std::optional<cw::FeatureBank> &leftBank,
                            const std::optional<cw::FeatureBank> &rightBank,
                            int leftTrack, int rightTrack, int level,
                            CorrelateContext &ctx) {
  std::vector<std::string> buckets;
  for (const char *seg : kSegmentNames) {
    if (!collectLevelRows(left, level, seg).empty() &&
        !collectLevelRows(right, level, seg).empty()) {
      buckets.emplace_back(seg);
    }
  }
  if (!buckets.empty()) {
    for (const auto &seg : buckets) {
      matchCycleBucket(left, right, leftBank, rightBank,
                       collectLevelRows(left, level, seg),
                       collectLevelRows(right, level, seg),
                       leftTrack, rightTrack, level, ctx);
    }
    const auto leftOther = collectLevelRows(left, level, "__OTHER__");
    const auto rightOther = collectLevelRows(right, level, "__OTHER__");
    if (!leftOther.empty() && !rightOther.empty()) {
      matchCycleBucket(left, right, leftBank, rightBank,
                       leftOther, rightOther, leftTrack, rightTrack, level, ctx);
    }
    return;
  }
  matchCycleBucket(left, right, leftBank, rightBank,
                   collectLevelRows(left, level, {}),
                   collectLevelRows(right, level, {}),
                   leftTrack, rightTrack, level, ctx);
}

void appendPreservedManualRoutes(const InterpretationDocument &doc,
                                 const std::unordered_map<long long, int> &trackIndex,
                                 CorrelateContext &ctx,
                                 int &preservedCount) {
  for (const auto &link : doc.links) {
    if (link.source == "algorithm" && link.status == "review")
      continue;
    const auto li = trackIndex.find(link.left.wellId);
    const auto ri = trackIndex.find(link.right.wellId);
    if (li == trackIndex.end() || ri == trackIndex.end())
      continue;
    ++preservedCount;
    const auto *lw = findWell(doc, link.left.wellId);
    const auto *rw = findWell(doc, link.right.wellId);
    if (!lw || !rw || link.dangling)
      continue;
    auto epDepth = [&](const WellInterpretation &w, const InterpretationLinkEndpoint &ep) -> double {
      if (ep.type == "depth") return ep.depth;
      if (ep.type == "boundaries") {
        if (const auto *b = boundaryById(w, ep.objectId)) return b->md;
      }
      if (ep.type == "cycles") {
        for (const auto &c : w.cycles) {
          if (c.id == ep.objectId) {
            if (const auto *b = boundaryById(w, c.topBoundaryId)) return b->md;
          }
        }
      }
      return Missing;
    };
    const double ydL = epDepth(*lw, link.left);
    const double ydR = epDepth(*rw, link.right);
    if (!std::isfinite(ydL) || !std::isfinite(ydR))
      continue;
    int lt = li->second, rt = ri->second;
    double yL = ydL, yR = ydR;
    if (lt > rt) {
      std::swap(lt, rt);
      std::swap(yL, yR);
    }
    const int prio = link.source == "manual" ? (link.status == "confirmed" ? 0 : 1) : 2;
    ctx.routes.push_back({link.id, lt, rt, yL, yR, lt * 1000.0 + 400.0, rt * 1000.0 - 400.0, prio, 0.0});
  }
}

void prepareCrosswellWells(DataService &service,
                           const std::vector<WellInfoRecord> &wellInfos,
                           const QList<qlonglong> &initialIds,
                           const StratigraphyCrosswellRequest &request,
                           const CorrelationInputRequest &preferred,
                           const std::function<bool()> &cancel,
                           InterpretationDocument &doc) {
  for (qlonglong wid : initialIds) {
    if (cancel && cancel())
      throw std::runtime_error("已取消多井连井");
    seqref::ensureWellLoadedWithGr(service, doc, wid, preferred, cancel, nullptr);
    WellInterpretation *wPtr = findWellMut(doc, wid);
    const auto *info = findWellInfo(wellInfos, wid);
    if (!wPtr) {
      WellInterpretation stub;
      stub.wellId = wid;
      stub.input.wellId = wid;
      if (info) {
        stub.name = info->value.wellName;
        stub.input.well = info->value;
      } else {
        stub.name = std::to_string(wid);
      }
      doc.wells.push_back(std::move(stub));
      wPtr = &doc.wells.back();
    } else if (info) {
      if (!std::isfinite(wPtr->input.well.wellheadX) || !std::isfinite(wPtr->input.well.wellheadY)) {
        wPtr->input.well.wellheadX = info->value.wellheadX;
        wPtr->input.well.wellheadY = info->value.wellheadY;
      }
      if (wPtr->name.empty()) wPtr->name = info->value.wellName;
    }
    if (request.seedFrameworkFromProject)
      seqref::seedMissingFrameworkBounds(service, *wPtr, false);
    if (request.importProjectManualCycles && wPtr->cycles.empty())
      seqref::importProjectManualCyclesIntoWell(service, *wPtr, true);
  }
}

QJsonObject executeCorrelateMultiWells(const std::string &modelPath,
                                       const QList<qlonglong> &initialIds,
                                       const StratigraphyCrosswellRequest &request,
                                       const CorrelationInputRequest &preferred,
                                       const std::function<bool()> &cancel,
                                       InterpretationDocument &doc,
                                       QString &reportText) {
  DataService service;
  std::string err;
  if (!service.openProject(modelPath, err))
    throw std::runtime_error(err);

  if (doc.id.empty())
    doc.id = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
  if (doc.name.empty())
    doc.name = "地层对比";
  if (doc.created.empty())
    doc.created = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();

  std::vector<WellInfoRecord> wellInfos;
  service.listWellInfos(wellInfos, err);
  prepareCrosswellWells(service, wellInfos, initialIds, request, preferred, cancel, doc);

  QList<qlonglong> orderedIds = initialIds;
  bool usedSpatial = false;
  if (request.ordering == StratigraphyCrosswellOrder::SpatialMst && initialIds.size() >= 2) {
    std::vector<cw::SpatialWell> spatial;
    bool allCoords = true;
    for (qlonglong wid : initialIds) {
      const auto *w = findWell(doc, wid);
      if (!w || !std::isfinite(w->input.well.wellheadX) || !std::isfinite(w->input.well.wellheadY)) {
        allCoords = false;
        break;
      }
      spatial.push_back({std::to_string(wid), w->input.well.wellheadX, w->input.well.wellheadY});
    }
    if (allCoords) {
      orderedIds = computeLinearSpatialOrder(spatial, initialIds);
      usedSpatial = true;
    }
  }

  std::set<long long> scopeWells;
  for (qlonglong wid : orderedIds)
    scopeWells.insert(wid);
  std::vector<WellInterpretation> reorderedWells;
  reorderedWells.reserve(doc.wells.size());
  for (qlonglong wid : orderedIds)
    if (const auto *w = findWell(doc, wid))
      reorderedWells.push_back(*w);
  for (const auto &w : doc.wells)
    if (!scopeWells.count(w.wellId))
      reorderedWells.push_back(w);
  doc.wells = std::move(reorderedWells);

  std::erase_if(doc.links, [&](const auto &link) {
    return link.source == "algorithm" && link.status == "review" &&
           scopeWells.count(link.left.wellId) && scopeWells.count(link.right.wellId);
  });

  std::unordered_map<long long, std::optional<cw::FeatureBank>> banks;
  std::unordered_map<long long, int> trackIndex;
  QJsonArray wellOrderNames;
  for (int i = 0; i < orderedIds.size(); ++i) {
    const long long wid = orderedIds[i];
    trackIndex[wid] = i;
    if (const auto *w = findWell(doc, wid)) {
      banks.emplace(wid, buildFeatureBank(*w));
      wellOrderNames.append(QString::fromStdString(w->name));
    }
  }

  CorrelateContext ctx;
  ctx.doc = &doc;
  ctx.request = &request;
  ctx.runId = QUuid::createUuid().toString(QUuid::WithoutBraces);
  int preservedManual = 0;
  appendPreservedManualRoutes(doc, trackIndex, ctx, preservedManual);

  for (int i = 0; i + 1 < orderedIds.size(); ++i) {
    if (cancel && cancel())
      throw std::runtime_error("已取消多井连井");
    const auto *left = findWell(doc, orderedIds[i]);
    const auto *right = findWell(doc, orderedIds[i + 1]);
    if (!left || !right)
      continue;
    if (request.includeHorizons)
      matchHorizonPair(*left, *right, i, i + 1, ctx);
    if (wantsLevel(request.levels, 3))
      matchCyclesBetweenPair(*left, *right, banks[left->wellId], banks[right->wellId], i, i + 1, 3, ctx);
    if (wantsLevel(request.levels, 4))
      matchCyclesBetweenPair(*left, *right, banks[left->wellId], banks[right->wellId], i, i + 1, 4, ctx);
  }

  reconcileLinkEndpoints(doc);

  const auto routing = cw::planRoutes(ctx.routes);
  std::map<std::string, const cw::Route *> routeMap;
  for (const auto &r : routing.routes)
    routeMap[r.request.id] = &r;

  QJsonArray conflictsJson;
  std::set<std::string> conflictBaseIds;
  for (const auto &c : routing.conflicts) {
    std::string baseId = c.id;
    const std::size_t suffix = baseId.rfind("#bot");
    if (suffix != std::string::npos && suffix + 4 == baseId.size())
      baseId.erase(suffix);
    if (!conflictBaseIds.insert(baseId).second)
      continue;

    const auto it = std::find_if(doc.links.begin(), doc.links.end(),
                                 [&](const auto &l) { return l.id == baseId; });
    QString linkName = QString::fromStdString(baseId);
    QString leftWellName, rightWellName;
    if (it != doc.links.end()) {
      linkName = QString::fromStdString(it->name.empty() ? it->level : it->name);
      if (const auto *lw = findWell(doc, it->left.wellId))
        leftWellName = QString::fromStdString(lw->name);
      if (const auto *rw = findWell(doc, it->right.wellId))
        rightWellName = QString::fromStdString(rw->name);
      if (it->source == "algorithm")
        it->reviewReason = c.reason;
    }
    QJsonArray withIds;
    for (const auto &w : c.conflictsWith)
      withIds.append(QString::fromStdString(w));
    conflictsJson.append(QJsonObject{
        {"id", QString::fromStdString(baseId)},
        {"name", linkName},
        {"leftWellName", leftWellName},
        {"rightWellName", rightWellName},
        {"conflictsWith", withIds},
        {"reason", QString::fromStdString(c.reason)}});
  }

  InterpretationRun run;
  run.id = ctx.runId.toStdString();
  run.kind = "crosswell";
  run.status = "complete";
  run.created = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs).toStdString();
  run.completed = run.created;
  doc.runs.push_back(std::move(run));

  const int totalCreated = ctx.horizonCount + ctx.l3Count + ctx.l4Count;
  reportText = QObject::tr("多井连井完成：新增 %1 条（大层 %2 / 三级 %3 / 四级 %4），保留人工 %5 条，冲突 %6 条")
                   .arg(totalCreated)
                   .arg(ctx.horizonCount)
                   .arg(ctx.l3Count)
                   .arg(ctx.l4Count)
                   .arg(preservedManual)
                   .arg(int(conflictsJson.size()));

  return QJsonObject{
      {"kind", QStringLiteral("crosswell")},
      {"runId", ctx.runId},
      {"schema", QStringLiteral("stratigraphy-web/crosswell-links/v1")},
      {"ordering", usedSpatial ? QStringLiteral("spatial_mst") : QStringLiteral("current_section")},
      {"method", request.method == StratigraphyCrosswellMethod::TopDownOrdinal
                     ? QStringLiteral("top_down")
                     : (request.method == StratigraphyCrosswellMethod::FeatureSimilarity
                            ? QStringLiteral("feature_dp")
                            : QStringLiteral("auto"))},
      {"orderedWellNames", wellOrderNames},
      {"matches", ctx.matchesJson},
      {"unmatched", ctx.unmatchedJson},
      {"conflicts", conflictsJson},
      {"horizonLinkCount", ctx.horizonCount},
      {"l3LinkCount", ctx.l3Count},
      {"l4LinkCount", ctx.l4Count},
      {"createdLinkCount", totalCreated},
      {"skippedDuplicateCount", ctx.skippedDuplicateCount},
      {"preservedManualCount", preservedManual},
      {"persistedLinkCount", int(doc.links.size())},
      {"acceptedRouteCount", int(routing.routes.size())},
      {"conflictCount", int(conflictsJson.size())}};
}

} // namespace

StratigraphyCrosswellPreflight StratigraphyWorkflow::preflightCrosswell(
    const StratigraphyCrosswellRequest &request) const {
  StratigraphyCrosswellPreflight out;
  QList<qlonglong> ids = resolveInitialTargetOrder(d->document, request);
  if (ids.size() < 2) {
    out.summary = tr("请至少选择或加载两口井");
    return out;
  }

  DataService service;
  std::string err;
  const bool dbOk = !d->path.isEmpty() && service.openProjectReadOnly(d->path.toStdString(), err);
  std::vector<WellInfoRecord> wellInfos;
  if (dbOk)
    service.listWellInfos(wellInfos, err);

  std::vector<cw::SpatialWell> spatial;
  bool allHaveCoords = true;

  for (qlonglong wid : ids) {
    StratigraphyCrosswellPreflightRow row;
    row.wellId = wid;
    const auto *docWell = findWell(d->document, wid);
    const auto *info = findWellInfo(wellInfos, wid);
    row.loaded = (docWell != nullptr);
    row.wellName = docWell && !docWell->name.empty()
        ? QString::fromStdString(docWell->name)
        : (info ? QString::fromStdString(info->value.wellName) : QString::number(wid));

    double wx = docWell ? docWell->input.well.wellheadX : std::numeric_limits<double>::quiet_NaN();
    double wy = docWell ? docWell->input.well.wellheadY : std::numeric_limits<double>::quiet_NaN();
    if ((!std::isfinite(wx) || !std::isfinite(wy)) && info) {
      wx = info->value.wellheadX;
      wy = info->value.wellheadY;
    }
    row.hasCoords = std::isfinite(wx) && std::isfinite(wy);
    if (!row.hasCoords) allHaveCoords = false;
    else spatial.push_back({std::to_string(wid), wx, wy});

    if (docWell) {
      row.horizonCount = countRegionalBounds(*docWell);
      const auto [l3, l4] = countLevels(*docWell);
      row.l3Count = l3;
      row.l4Count = l4;
      row.hasGr = !docWell->input.log.axis.empty() && !docWell->input.log.values.empty();
    }
    if (!row.hasGr && dbOk) {
      double gMin = 0.0, gMax = 0.0;
      row.hasGr = seqref::readWellGrDepthRange(service, d->document, wid, &gMin, &gMax);
    }

    bool willImportManual = false;
    bool willSeedHorizons = false;
    if (dbOk && request.importProjectManualCycles && (row.l3Count + row.l4Count == 0)) {
      const auto manualInfo = seqref::inspectProjectManualCycles(service, wid);
      if (manualInfo.l3Count + manualInfo.l4Count > 0) {
        row.hasProjectManualCycles = true;
        row.l3Count = manualInfo.l3Count;
        row.l4Count = manualInfo.l4Count;
        willImportManual = true;
      }
    }
    if (dbOk && request.seedFrameworkFromProject && row.horizonCount < 4) {
      WellInterpretation probe;
      if (docWell) {
        probe = *docWell;
      } else {
        probe.wellId = wid;
        probe.name = row.wellName.toStdString();
      }
      bool seeded = false;
      if (seqref::seedMissingFrameworkBounds(service, probe, false, &seeded, nullptr) && seeded) {
        row.horizonCount = countRegionalBounds(probe);
        willSeedHorizons = true;
      }
    }

    const int activeCycles =
        (wantsLevel(request.levels, 3) ? row.l3Count : 0) +
        (wantsLevel(request.levels, 4) ? row.l4Count : 0);
    const bool hasCycles = activeCycles > 0;
    const bool hasHorizons = request.includeHorizons && row.horizonCount > 0;
    if (hasCycles) ++out.cycleWellCount;
    if (hasHorizons) ++out.horizonWellCount;
    if (hasCycles || hasHorizons) ++out.readyWellCount;

    if (!hasCycles && !hasHorizons) {
      row.note = tr("无大层界线且无旋回，需先划分或导入层位");
    } else if (!hasCycles) {
      row.note = willSeedHorizons
          ? tr("无旋回；将从工区层位补齐 %1 个大层仅连大层").arg(row.horizonCount)
          : tr("无旋回；仅按 %1 个大层界面连井").arg(row.horizonCount);
    } else {
      QStringList tags;
      if (willImportManual) tags << tr("自动载入工区人工旋回");
      if (willSeedHorizons) tags << tr("补齐大层");
      if (!row.hasGr && request.method != StratigraphyCrosswellMethod::TopDownOrdinal)
        tags << tr("无 GR（序位匹配）");
      else if (row.hasGr)
        tags << tr("GR+旋回就绪");
      row.note = tags.isEmpty() ? tr("就绪") : tags.join(tr(" · "));
    }
    out.rows.append(row);
  }

  out.plannedOrder = (request.ordering == StratigraphyCrosswellOrder::SpatialMst && allHaveCoords)
      ? computeLinearSpatialOrder(spatial, ids)
      : ids;
  for (qlonglong wid : out.plannedOrder) {
    for (const auto &r : out.rows)
      if (r.wellId == wid) {
        out.plannedOrderNames.append(r.wellName);
        break;
      }
  }
  out.pairCount = std::max(0, int(out.plannedOrder.size()) - 1);

  std::set<qlonglong> targetSet(ids.begin(), ids.end());
  for (const auto &link : d->document.links) {
    if ((link.source == "manual" || link.status == "confirmed") &&
        targetSet.count(link.left.wellId) && targetSet.count(link.right.wellId)) {
      ++out.existingManualLinks;
    }
  }

  out.summary = tr("已选 %1 口井（%2 组相邻井对） · %3 口有旋回 · %4 口有大层 · 将保留 %5 条人工/已确认连线")
                    .arg(out.rows.size())
                    .arg(out.pairCount)
                    .arg(out.cycleWellCount)
                    .arg(out.horizonWellCount)
                    .arg(out.existingManualLinks);
  return out;
}

void StratigraphyWorkflow::correlateMultiWells(const StratigraphyCrosswellRequest &request) {
  if (!canEdit()) {
    emit statusChanged(tr("请打开可写工程并等待当前任务完成"));
    return;
  }
  const QList<qlonglong> targetIds = resolveInitialTargetOrder(d->document, request);
  if (targetIds.size() < 2) {
    emit statusChanged(tr("请至少加载或勾选两口井再运行多井连井"));
    return;
  }

  QList<qlonglong> existingOrder;
  for (const auto &w : d->document.wells)
    existingOrder.append(w.wellId);

  const auto finalize = [this, existingOrder](InterpretationDocument &&nextDoc,
                                              const QJsonObject &report,
                                              const QString &msg) {
    QList<qlonglong> nextOrder;
    for (const auto &w : nextDoc.wells)
      nextOrder.append(w.wellId);
    const bool sameLayout = (nextOrder == existingOrder);
    if (sameLayout) {
      d->remember();
    } else {
      d->history.clear();
      d->future.clear();
    }
    d->document = std::move(nextDoc);
    d->dirty = true;
    d->webResult = report;
    if (!sameLayout)
      emit documentReplaced();
    emit changed();
    emit statusChanged(msg);
    emit crosswellCompleted(report);
  };

  const auto path = d->path.toStdString();
  const auto preferred = d->preferred;
  if (!d->tasks) {
    try {
      InterpretationDocument work = d->document;
      QString reportText;
      const auto report = executeCorrelateMultiWells(path, targetIds, request, preferred, {}, work, reportText);
      finalize(std::move(work), report, reportText);
    } catch (const std::exception &e) {
      emit statusChanged(QString::fromUtf8(e.what()));
    }
    return;
  }

  const auto generation = d->generation;
  auto workDoc = std::make_shared<InterpretationDocument>(d->document);
  auto reportObj = std::make_shared<QJsonObject>();
  auto reportText = std::make_shared<QString>();
  auto *task = d->tasks->start(tr("多井连井"),
      [path, targetIds, request, preferred, workDoc, reportObj, reportText](PaleoTask *t) -> QString {
    try {
      *reportObj = executeCorrelateMultiWells(path, targetIds, request, preferred,
                                              [t] { return t->cancelRequested(); }, *workDoc, *reportText);
      return {};
    } catch (const std::exception &e) {
      return QString::fromUtf8(e.what());
    }
  });
  if (!task) {
    emit statusChanged(tr("无法启动多井连井任务"));
    return;
  }
  d->task = task;
  emit busyChanged(true);
  connect(task, &PaleoTask::finished, this, [this, task, workDoc, reportObj, reportText, generation, finalize] {
    if (generation != d->generation) return;
    d->task = nullptr;
    emit busyChanged(false);
    if (task->state() != PaleoTask::State::Succeeded) {
      emit statusChanged(task->errorText());
      return;
    }
    finalize(std::move(*workDoc), *reportObj, *reportText);
  });
}
