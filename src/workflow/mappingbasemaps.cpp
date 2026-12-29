// 层：功能
#include "mappingworkbench.h"
#include "../catalog/datacatalog.h"
#include "../domain/singlefactorrequest.h"
#include "../domain/singlefactordef.h"
#include "../qgis/faciesmapboundary.h"
#include "../qgis/layervocabulary.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/sourcesinkbridge.h"
#include <QFileInfo>

namespace {
bool isStudyBoundary(const LayerDeclaration &layer) {
  return layer.type == "vector" && (layer.layerId == "survey.area" || layer.layerId.startsWith("boundary."));
}
QString stripSourceSinkPrefix(const QString &id) {
  return id.startsWith(QLatin1String("sourcesink.")) ? id.mid(11) : id;
}
bool sourceSinkMatchesHorizon(const QVariantMap &row, const QString &horizon) {
  if (horizon.isEmpty()) return false;
  return row.value("horizon").toString() == horizon ||
         row.value("top_horizon").toString() == horizon ||
         row.value("base_horizon").toString() == horizon;
}
bool sourceSinkMatchesUnit(const QVariantMap &row, const paleo::strat::UnitSelection &unit) {
  if (!unit.isValid()) return false;
  const QString token = paleo::strat::layerToken(unit);
  if (!token.isEmpty() && row.value("unit_id").toString() == token) return true;
  const QVariantMap params = row.value("parameters").toMap();
  if (params.contains(QStringLiteral("unitSelection"))) {
    const auto rowUnit = paleo::strat::fromMap(params.value(QStringLiteral("unitSelection")).toMap());
    if (rowUnit.isValid()) {
      return rowUnit.schemeId == unit.schemeId &&
             rowUnit.intervalId == unit.intervalId &&
             rowUnit.secondaryTop == unit.secondaryTop &&
             rowUnit.secondaryBottom == unit.secondaryBottom;
    }
  }
  const int stratLevel = params.value(QStringLiteral("stratLevel")).toInt(0);
  if (stratLevel == 0 && !unit.isSecondaryInterval() &&
      !unit.topBoundary.isEmpty() && !unit.bottomBoundary.isEmpty()) {
    return row.value("top_horizon").toString() == unit.topBoundary &&
           row.value("base_horizon").toString() == unit.bottomBoundary;
  }
  return false;
}
}

QVariantList MappingWorkbench::mapBoundaries() const {
  QVariantList result;
  if (!m_layers) return result;
  for (const auto &decl : m_layers->declared())
    if (isStudyBoundary(decl))
      result << QVariantMap{{"id", decl.layerId}, {"name", decl.title}};
  return result;
}

QVariantMap MappingWorkbench::prepareMapBoundary(const QString &id, QString *error) const {
  if (!m_layers || !isStudyBoundary(m_layers->declaration(id))) {
    if (error) *error = tr("所选工区边界已失效。");
    return {};
  }
  auto *layer = m_layers->instantiate(id, error);
  if (!layer) return {};
  auto boundary = FaciesMapBoundary::inspect(layer, error);
  if (!boundary.isEmpty()) boundary.insert("layer", id);
  return boundary;
}

bool MappingWorkbench::seedMapBoundary(const QString &draft, const QVariantMap &boundary, int code, QString *error) {
  return FaciesMapBoundary::seed(m_layers ? m_layers->layer(draft) : nullptr, boundary, code, error);
}

QVariantList MappingWorkbench::sourceSinkProductRows() const {
  QVariantList out;
  if (!m_catalog) return out;
  for (const auto &a : m_catalog->assets()) {
    if (a.type != QLatin1String("source_sink_system")) continue;
    const auto v = m_catalog->currentVersion(a.id);
    if (v.id.isEmpty()) continue;
    const QString gpkgAbs = DataCatalog::resolvedVersionPath(m_dir, v);
    if (gpkgAbs.isEmpty() || !QFileInfo::exists(gpkgAbs)) continue;
    QVariantMap extra = v.extra;
    extra.insert(QStringLiteral("kind"), QStringLiteral("source_sink_system"));
    const QString topH = extra.value(QStringLiteral("topHorizon")).toString();
    const QString baseH = extra.value(QStringLiteral("baseHorizon")).toString();
    const QString explicitH = extra.value(QStringLiteral("horizon")).toString();
    const QString hor = explicitH.isEmpty() ? topH : explicitH;
    const QString title = extra.value(QStringLiteral("title"), a.displayName).toString();
    out << QVariantMap{{"id", QStringLiteral("sourcesink.%1").arg(a.id)},
                       {"name", title.isEmpty() ? a.id : title},
                       {"horizon", hor},
                       {"top_horizon", topH},
                       {"base_horizon", baseH},
                       {"unit_id", extra.value(QStringLiteral("unitId"))},
                       {"unit_path", extra.value(QStringLiteral("unitPath"))},
                       {"type", QStringLiteral("vector")},
                       {"version", v.versionNumber},
                       {"unregistered_product", false},
                       {"version_id", v.id},
                       {"asset_id", a.id},
                       {"parents", v.parentVersionIds},
                       {"parent_names", QStringList{}},
                       {"children", QStringList{}},
                       {"kind", QStringLiteral("source_sink_system")},
                       {"mock", false},
                       {"path", gpkgAbs},
                       {"method", v.sourceUri},
                       {"parameters", extra},
                       {"draft", false}};
  }
  return out;
}

LayerDeclaration MappingWorkbench::sourceSinkDeclaration(const QString &id) const {
  if (!m_catalog) return {};
  const QString assetId = stripSourceSinkPrefix(id);
  const auto a = m_catalog->assetById(assetId);
  if (a.id.isEmpty() || a.type != QLatin1String("source_sink_system")) return {};
  const auto v = m_catalog->currentVersion(assetId);
  if (v.id.isEmpty()) return {};
  const QString gpkgAbs = DataCatalog::resolvedVersionPath(m_dir, v);
  if (gpkgAbs.isEmpty() || !QFileInfo::exists(gpkgAbs)) return {};
  LayerDeclaration decl;
  decl.layerId = QStringLiteral("sourcesink.%1").arg(a.id);
  decl.type = QStringLiteral("vector");
  decl.source = gpkgAbs + QStringLiteral("|layername=sources");
  decl.title = v.extra.value(QStringLiteral("title"), a.displayName).toString();
  const QString topH = v.extra.value(QStringLiteral("topHorizon")).toString();
  decl.horizon = v.extra.value(QStringLiteral("horizon"), topH).toString();
  decl.group = PaleoLayerVocabulary::kSourceSinkRefGroup;
  return decl;
}

CatalogVersion MappingWorkbench::sourceSinkVersionForLayer(const QString &id) const {
  if (!m_catalog) return {};
  return m_catalog->currentVersion(stripSourceSinkPrefix(id));
}

QVariantList MappingWorkbench::sourceSinkCandidatesForCurrentScope(const QString &horizon) const {
  const auto rows = sourceSinkProductRows();
  const auto unit = analysisUnit();
  QVariantList unitMatches, horizonMatches;
  for (const auto &v : rows) {
    auto row = v.toMap();
    const bool uMatch = sourceSinkMatchesUnit(row, unit);
    const bool hMatch = unit.isValid()
                            ? (row.value("horizon").toString() == horizon ||
                               (!unit.isSecondaryInterval() && sourceSinkMatchesHorizon(row, horizon)))
                            : sourceSinkMatchesHorizon(row, horizon);
    if (!uMatch && !hMatch) continue;
    const QString uid = row.value(QStringLiteral("unit_id")).toString();
    const QString baseKey = uid.isEmpty() ? row.value(QStringLiteral("asset_id")).toString() : uid;
    const bool overlaid = m_layers && (m_layers->layer(QStringLiteral("source_sink.%1.sources").arg(baseKey)) != nullptr ||
                                       m_layers->layer(QStringLiteral("source_sink.%1.ref.sources").arg(baseKey)) != nullptr);
    row.insert(QStringLiteral("unit_match"), uMatch);
    row.insert(QStringLiteral("already_overlaid"), overlaid);
    if (uMatch) unitMatches << row;
    else horizonMatches << row;
  }
  return unitMatches + horizonMatches;
}

paleo::VoidResult MappingWorkbench::overlaySourceSinkReference(const QString &assetIdOrLayerId) {
  if (!m_catalog || !m_layers)
    return paleo::VoidResult::error(QStringLiteral("workbench.not_ready"), tr("工程目录或图层服务未就绪，无法叠加源汇参考。"));
  const QString assetId = stripSourceSinkPrefix(assetIdOrLayerId);
  const auto asset = m_catalog->assetById(assetId);
  if (asset.id.isEmpty() || asset.type != QLatin1String("source_sink_system"))
    return paleo::VoidResult::error(QStringLiteral("workbench.sourcesink_not_found"), tr("未找到指定的源汇系统资产。"));
  const auto ver = m_catalog->currentVersion(assetId);
  const QString gpkgAbs = DataCatalog::resolvedVersionPath(m_dir, ver);
  if (ver.id.isEmpty() || gpkgAbs.isEmpty() || !QFileInfo::exists(gpkgAbs))
    return paleo::VoidResult::error(QStringLiteral("workbench.sourcesink_missing_file"), tr("源汇系统数据文件不存在或版本无效。"));
  const QString rawUnit = ver.extra.value(QStringLiteral("unitId")).toString();
  const QString baseUnitId = rawUnit.isEmpty() ? asset.id : rawUnit;
  QString loadUnitId = baseUnitId;
  const QString srcKey = QStringLiteral("source_sink.%1.sources").arg(baseUnitId);
  if (m_layers->declaration(srcKey).group == PaleoLayerVocabulary::kSourceSinkGroup)
    loadUnitId = baseUnitId + QStringLiteral(".ref");
  const QString title = ver.extra.value(QStringLiteral("title"), asset.displayName).toString();
  const auto loaded = SourceSink::loadIntoProjectHeadless(gpkgAbs, title, loadUnitId, nullptr, m_layers, true);
  if (!loaded)
    return paleo::VoidResult::error(loaded.code(), loaded.message(), loaded.context());
  emit changed();
  return paleo::VoidResult::ok({});
}

QVariantList MappingWorkbench::baseMapCandidates(const QString &horizon, const QString &referenceBoundary) const {
  QVariantList out;
  const bool includeReference = !horizon.isEmpty() && !referenceBoundary.isEmpty() && referenceBoundary != horizon;
  auto candidates = products(horizon);
  if (includeReference) candidates += products(referenceBoundary);
  for (const auto &value : candidates) {
    auto row = value.toMap();
    const auto sourceHorizon = row.value("horizon").toString();
    const auto metadata = row.value("parameters").toMap(); const auto kind = row.value("kind").toString();
    const bool isSourceSink = kind == QLatin1String("source_sink_system");
    const bool sourceSinkScope = isSourceSink && (sourceSinkMatchesHorizon(row, horizon) || sourceSinkMatchesUnit(row, analysisUnit()));
    const bool reference = includeReference && sourceHorizon == referenceBoundary && kind == "existing_paleomap";
    if (!sourceSinkScope && sourceHorizon != horizon && !reference) continue;
    QString category, title, action;
    if (isSourceSink) { category = QStringLiteral("source_sink"); title = tr("源汇系统"); }
    else if (kind == "existing_paleomap" && metadata.value("spatial").toBool()) { category = "existing"; title = tr("现有古地理图"); }
    else if (paleo::singlefactor::isAnalysisFactorRaster(kind, metadata.value("value_source").toString())) {
      const auto factor = metadata.value("factor_id").toString(); category = "factor:" + factor;
      title = tr("单因素／%1").arg(SingleFactorRegistry::titleFor(factor)); action = "compose";
    } else if (kind == "seismic_prediction") { category = "seismic"; title = tr("地震相图"); }
    else if (QStringList{"facies_polygons", "composed_facies", "edited_facies"}.contains(kind)) { category = "facies"; title = tr("其他相图"); }
    else continue;
    if (!isSourceSink && !reference && action.isEmpty() && !metadata.value("facies").toList().isEmpty())
      action = row.value("type") == "raster" ? "polygonize" : "copy";
    if (reference) row.insert("reference_boundary", sourceHorizon);
    row.insert("category", category); row.insert("category_title", title); row.insert("start_action", action);
    row.insert("reference_only", action.isEmpty()); out << row;
  }
  return out;
}
