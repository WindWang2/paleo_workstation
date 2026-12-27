// 层：功能
#include "stratigraphyworkflow_state.h"
#include "stratigraphysectionlinks.h"
#include "../catalog/areawellprojection.h"
#include "../services/areawellchart.h"
#include "../services/previewdoc.h"
#include "../domain/wellcompositemodel.h"
#include "../domain/wellnumeric.h"
#include "../domain/wellsection.h"
#include "../io/lasalias.h"
#include <QHash>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <cpl_conv.h>
#include <ogr_spatialref.h>

QString canonicalizeCrsSpec(const QString &spec) {
  QString trimmed = spec.trimmed();
  if (trimmed.isEmpty()) return {};
  // 纯数字写法（"4490"）在 SET_FROM_USER_INPUT_LIMITATIONS 下拒绝解析，
  // 与 vdbexchangeworkflow 的 normalizeCrsCode 同口径补 EPSG: 前缀。
  bool digits = true;
  for (const QChar c : trimmed) {
    if (!c.isDigit()) { digits = false; break; }
  }
  if (digits) trimmed = QStringLiteral("EPSG:") + trimmed;
  OGRSpatialReference srs;
  if (srs.SetFromUserInput(trimmed.toUtf8().constData(),
                           OGRSpatialReference::SET_FROM_USER_INPUT_LIMITATIONS_get()) != OGRERR_NONE)
    return trimmed;
  const char *auth = srs.GetAuthorityName(nullptr);
  const char *code = srs.GetAuthorityCode(nullptr);
  if (auth && code)
    return QString::fromLatin1(auth) + QLatin1Char(':') + QString::fromLatin1(code);
  char *wkt = nullptr;
  if (srs.exportToWkt(&wkt) != OGRERR_NONE || !wkt) return trimmed;
  const QString out = QString::fromUtf8(wkt);
  CPLFree(wkt);
  return out.isEmpty() ? trimmed : out;
}

QList<qlonglong> StratigraphyWorkflow::documentWellIds() const {
  QList<qlonglong> ids;
  ids.reserve(qsizetype(d->document.wells.size()));
  for (const auto &w : d->document.wells)
    ids.append(w.wellId);
  return ids;
}

QVector<StratigraphyWellPoint> StratigraphyWorkflow::orderedWellCoordinates() const {
  QVector<StratigraphyWellPoint> out;
  if (d->document.wells.empty()) return out;
  QHash<qlonglong, CatalogEntity> cachedById;
  bool loadedCache = false;
  auto ensureCache = [&]() {
    if (loadedCache) return;
    loadedCache = true;
    QVector<CatalogEntity> rows;
    if (!d->project.isEmpty() && cachedAreaWellRows(d->project, rows)) {
      for (const auto &row : rows) {
        const qlonglong id = row.extra.value(QStringLiteral("areaModelWellId")).toLongLong();
        if (id > 0) cachedById.insert(id, row);
      }
    }
  };
  out.reserve(qsizetype(d->document.wells.size()));
  for (const auto &w : d->document.wells) {
    StratigraphyWellPoint pt;
    pt.wellId = w.wellId;
    pt.name = QString::fromStdString(w.name);
    if (std::isfinite(w.input.well.wellheadX) && std::isfinite(w.input.well.wellheadY)) {
      pt.x = w.input.well.wellheadX;
      pt.y = w.input.well.wellheadY;
      pt.crs = QString::fromStdString(w.input.well.coordinateSystem);
    } else {
      ensureCache();
      const auto it = cachedById.constFind(w.wellId);
      if (it != cachedById.cend() && it->hasSurface &&
          std::isfinite(it->surfaceX) && std::isfinite(it->surfaceY)) {
        pt.x = it->surfaceX;
        pt.y = it->surfaceY;
        pt.crs = it->extra.value(QStringLiteral("wellCoordinatesCrs")).toString();
      }
    }
    out.append(std::move(pt));
  }
  return out;
}

QString StratigraphyWorkflow::viewStateJson() const {
  return QString::fromStdString(d->document.viewStateJson);
}

std::vector<paleo::stratigraphy_web::SectionLink> StratigraphyWorkflow::sectionLinksForPair(
    qlonglong leftWellId, qlonglong rightWellId) const {
  return paleo::stratigraphy_web::resolveSectionLinks(d->document, leftWellId, rightWellId);
}

bool StratigraphyWorkflow::previewWellData(qlonglong well,
    WellComposite::ComprehensiveWellData *data, QString *error, bool *baseLoaded) const {
  if (!data) return false;
  const bool loaded = PreviewDocService::wellCompositeForWell(d->path, well, data, error);
  if (baseLoaded) *baseLoaded = loaded;
  if (!loaded) {
    *data = {}; data->minDepth = INFINITY; data->maxDepth = -INFINITY;
    // #827：基础模型失败不能只在这里静默清空——下面只要解释版本还有派生曲线，
    // 函数就会返回 true，用户看到的是「只有部分井道」的正常界面。把原因带进
    // dataWarnings 供面板展示，调用方另按 baseLoaded 决定是否提示。
    data->dataWarnings << tr("基础模型读取失败：%1；当前仅显示解释版本派生曲线")
                              .arg(error && !error->isEmpty() ? *error
                                                              : tr("未知原因"));
  }
  // 算法选用的冻结原始曲线及 MD 派生曲线随解释版本显示；其它井道来自共用预览服务。
  for (const auto &track : tracks()) if (track.wellId == well) {
    auto found = std::find_if(data->continuousCurves.begin(), data->continuousCurves.end(),
        [&](const auto &curve) { return curve.name == track.mnemonic; });
    WellComposite::CurveData curve;
    if (found != data->continuousCurves.end()) curve = *found;
    curve.name = track.mnemonic; curve.depths = track.depths; curve.values = track.values;
    double lo = INFINITY, hi = -INFINITY;
    for (float value : curve.values) if (std::isfinite(value)) { lo = std::min(lo,double(value)); hi = std::max(hi,double(value)); }
    if (std::isfinite(lo)) { curve.minScale = float(lo); curve.maxScale = float(hi > lo ? hi : lo+1); }
    if (found == data->continuousCurves.end()) data->continuousCurves.append(curve);
    else *found = curve;
    data->wellName = track.name;
    for (float depth : track.depths) if (std::isfinite(depth)) {
      data->minDepth = std::min(data->minDepth, double(depth)); data->maxDepth = std::max(data->maxDepth, double(depth));
    }
  }
  return !data->isEmpty();
}

bool StratigraphyWorkflow::previewSectionWell(qlonglong well, const QStringList &mnemonics,
                                              wellsection::Well *out,
                                              QVector<wellsection::Top> *referenceTops,
                                              QStringList *availableMnemonics,
                                              QString *error,
                                              bool *baseLoaded) const {
  if (!out) return false;
  WellComposite::ComprehensiveWellData comp;
  if (!previewWellData(well, &comp, error, baseLoaded)) return false;

  *out = {};
  out->id = QString::number(well);
  out->name = comp.wellName;
  if (out->name.isEmpty()) {
    for (const auto &docWell : d->document.wells)
      if (docWell.wellId == well) {
        out->name = QString::fromStdString(docWell.name);
        break;
      }
  }
  if (out->name.isEmpty()) out->name = out->id;
  out->x = comp.x;
  out->y = comp.y;

  QSet<QString> seenNames;
  for (const auto &c : comp.continuousCurves) {
    out->curves.append({c.name, c.name, c.unit, c.depths, c.values});
    if (availableMnemonics) {
      const QString upper = c.name.toUpper();
      if (!seenNames.contains(upper)) {
        seenNames.insert(upper);
        availableMnemonics->append(c.name);
      }
    }
  }

  auto &aliases = LasAliasMap::shared();
  for (const QString &req : mnemonics) {
    if (req.isEmpty() || out->curve(req) != nullptr) continue;
    const QString want = aliases.canonicalCurve(req);
    const WellComposite::CurveData *best = nullptr;
    qsizetype bestCount = -1;
    for (const auto &c : comp.continuousCurves) {
      if (aliases.canonicalCurve(c.name) != want) continue;
      const qsizetype usable = std::count_if(c.values.cbegin(), c.values.cend(), [](float v) {
        return !paleo::wellnumeric::isNullCurveValue(v);
      });
      if (usable > bestCount) {
        best = &c;
        bestCount = usable;
      }
    }
    if (best)
      out->curves.append({req, best->name, best->unit, best->depths, best->values});
  }

  if (!d->project.isEmpty())
    readAreaWellLithology(d->project, well, out->litho, nullptr);
  if (out->litho.isEmpty() && !comp.lithologyIntervals.isEmpty()) {
    for (const auto &iv : comp.lithologyIntervals) {
      if (!std::isfinite(iv.topDepth) || !std::isfinite(iv.bottomDepth) ||
          iv.bottomDepth <= iv.topDepth)
        continue;
      out->litho.append({double(iv.topDepth), double(iv.bottomDepth),
                         iv.lithoName, wellsection::LithoSource::Interpreted, QString()});
    }
  }

  if (referenceTops) {
    referenceTops->clear();
    QHash<QString, double> shallowest;
    const auto addTop = [&](const QString &name, double md) {
      if (name.isEmpty() || !std::isfinite(md)) return;
      auto it = shallowest.find(name);
      if (it == shallowest.end() || md < it.value())
        shallowest.insert(name, md);
    };
    if (!comp.seismicIntervals.isEmpty()) {
      for (const auto &iv : comp.seismicIntervals) addTop(iv.name, double(iv.topDepth));
    } else if (!comp.standardHorizons.isEmpty()) {
      for (const auto &h : comp.standardHorizons) addTop(h.second, h.first);
    } else {
      for (const auto &iv : comp.formationIntervals) addTop(iv.name, double(iv.topDepth));
    }
    for (auto it = shallowest.cbegin(); it != shallowest.cend(); ++it)
      referenceTops->append({it.key(), it.value()});
    std::sort(referenceTops->begin(), referenceTops->end(),
              [](const wellsection::Top &a, const wellsection::Top &b) {
                return a.md < b.md;
              });
  }
  return true;
}
