// 层：功能
#include "mappingworkbench.h"
#include "mappingexplanationservice.h"
#include "workflows_internal.h"
#include "../domain/interpretationevidence.h"
#include "../domain/predictionevidence.h"
#include "../domain/evidenceconflict.h"
#include "../domain/faciescatalog.h"
#include "../domain/facieshierarchy.h"
#include "../domain/faciestaxonomy.h"
#include "../domain/singlefactorrequest.h"
#include <QDir>
#include "../qgis/mappingevidenceops.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/wellattributestore.h"
#include <QJsonDocument>
#include <QFileInfo>
#include <QCryptographicHash>
#include <QSet>
#include <QUuid>
#include <cmath>
#include <functional>
#include "../qgis/mappingimpactops.h"

namespace {
bool reject(QString *error, const QString &message) { if (error) *error = message; return false; }
QVariantList layerFaciesSchema(const CatalogVersion &version) {
  const auto stored = version.extra.value("facies").toList();
  QVariantList schema;
  QString error;
  if (FaciesTaxonomy::normalize(stored, &schema, &error)) return schema;
  if (FaciesTaxonomy::upgrade(stored, &schema)) return schema;
  return stored;
}
void appendTransientAutoExplanation(QVariantList *records, const QVariantMap &generated,
                                    const paleo::qgis::EvidenceFeatureSnapshot &feature, const QString &horizon) {
  if (!records || generated.isEmpty() || generated.value(QStringLiteral("materialized")).toBool())
    return;
  if (generated.value(QStringLiteral("geometry_hash")).toString() != feature.geometryHash ||
      generated.value(QStringLiteral("facies_code")).toInt() != feature.faciesCode)
    return;
  const QString autoId = QStringLiteral("auto:") + generated.value(QStringLiteral("request_id")).toString();
  for (const auto &entry : *records) {
    const auto row = entry.toMap();
    if (!row.value(QStringLiteral("unlinked")).toBool() &&
        row.value(QStringLiteral("id")).toString() == autoId)
      return;
  }
  const bool ai = generated.value(QStringLiteral("ai_generated")).toBool();
  const QString model = generated.value(QStringLiteral("model")).toString();
  QVariantMap row{
      {QStringLiteral("id"), autoId},
      {QStringLiteral("evidence_id"), autoId},
      {QStringLiteral("feature_id"), feature.fid},
      {QStringLiteral("feature_uid"), feature.uid},
      {QStringLiteral("horizon"), horizon},
      {QStringLiteral("level"), QStringLiteral("micro_facies")},
      {QStringLiteral("role"), QStringLiteral("REFERENCES")},
      {QStringLiteral("type"), QStringLiteral("computation")},
      {QStringLiteral("origin"), ai ? QStringLiteral("ai_auto_explanation") : QStringLiteral("auto_explanation")},
      {QStringLiteral("generator"), generated.value(QStringLiteral("generator"))},
      {QStringLiteral("model"), model},
      {QStringLiteral("text"), generated.value(QStringLiteral("text"))},
      {QStringLiteral("reason"), generated.value(QStringLiteral("reason"))},
      {QStringLiteral("created_at"), generated.value(QStringLiteral("generated_at"))},
      {QStringLiteral("source_title"), ai && !model.isEmpty()
                                           ? QObject::tr("AI 后台自动解释（%1 · 待复核）").arg(model)
                                           : ai ? QObject::tr("AI 后台自动解释（待复核）")
                                                : QObject::tr("后台自动摘要（待复核）")},
      {QStringLiteral("auto_generated"), true},
      {QStringLiteral("ai_generated"), ai},
      {QStringLiteral("pending_commit"), true},
      {QStringLiteral("needs_review"), true},
  };
  *records << row;
}
}
QString MappingWorkbench::localOperator() const {
  const auto user = qEnvironmentVariable("USER", qEnvironmentVariable("USERNAME", "operator"));
  return QStringLiteral("local:%1").arg(user.trimmed().isEmpty() ? QStringLiteral("operator") : user);
}
QVariantList MappingWorkbench::evidence(const QString &id, const QList<qint64> &ids) const {
  const auto version = versionForLayer(id);
  return paleo::qgis::collectEvidenceList(
      m_layers, id, ids, declaration(id).horizon, version.id, version.assetId,
      version.extra.value("facies").toList(), version.extra.value("facies"));
}
QVariantMap MappingWorkbench::featureEvidenceSummary(const QString &id, const QList<qint64> &ids) const {
  const auto version = versionForLayer(id);
  const auto horizon = declaration(id).horizon;
  QVariantMap out{{"layer_id", id}, {"horizon", horizon},
      {"version_id", version.id}, {"asset_id", version.assetId}, {"details_deferred", true},
      {"generation_records", version.extra.value("evidence").toMap().value("records")}};
  out.insert(QStringLiteral("spatial_edit_history"), QVariantMap{{QStringLiteral("deferred"), true},
      {QStringLiteral("version_id"), version.id}, {QStringLiteral("page_size"), 50}});
  if (ids.isEmpty()) return out;
  const auto snap = paleo::qgis::readEvidenceFeatureSnapshot(
      m_layers, id, ids.first(), horizon, version.id, version.assetId,
      version.extra.value("facies"), false);
  if (!snap.layerLoaded) return out;
  if (!snap.featureValid) { out.insert("error", tr("选中要素已不存在")); return out; }
  for (auto it = snap.identity.cbegin(); it != snap.identity.cend(); ++it) out.insert(it.key(), it.value());
  if (!snap.readError.isEmpty()) { out.insert("error", snap.readError); return out; }
  QVariantList records = snap.records;
  for (auto &value : records) {
    auto row = value.toMap();
    for (const auto *key : {"source_missing", "source_stale", "source_feature_missing", "spatial_intersection", "spatial_query", "spatial_message", "source_current_version"}) row.remove(QLatin1String(key));
    row.insert("spatial_state", "deferred"); value = row;
  }
  out.insert("feature_id", snap.fid);
  appendTransientAutoExplanation(&records,
                                 generatedExplanationForFeature(id, snap.uid),
                                 snap, horizon);
  out.insert("records", records);
  out.insert("interpretation", snap.interpretation);
  auto findings = paleo::evidence::check(records, snap.interpretation, snap.identity);
  if (snap.reviewFlag)
    findings << QVariantMap{{"severity", "Warning"}, {"code", "identity_changed"}, {"message", tr("图斑经过分割或合并，继承关系和空间证据需要复核")}};
  out.insert("quality", findings);
  return out;
}
QVariantMap MappingWorkbench::featureEvidence(const QString &id, const QList<qint64> &ids) const {
  QVariantMap out{{"layer_id", id}, {"horizon", declaration(id).horizon}, {"records", QVariantList{}}};
  const auto version = versionForLayer(id);
  out.insert("version_id", version.id); out.insert("asset_id", version.assetId);
  out.insert("generation_evidence", version.extra.value("evidence"));
  QVariantList generation = version.extra.value("evidence").toMap().value("records").toList();
  if (generation.isEmpty()) { // compatible v1 without extension records.
    for (const auto &input : version.extra.value("evidence").toMap().value("inputs").toList()) {
      auto row = input.toMap(); row.insert("id", "source:" + paleo::evidence::fingerprint(row.value("version_id")));
      row.insert("source_version", row.value("version_id")); row.insert("source_asset", row.value("asset_id"));
      row.insert("relation", row.value("role", "DERIVED_FROM")); row.insert("text", row.value("name"));
      row.insert("origin", "computed_input"); generation << row;
    }
  }
  out.insert("generation_records", generation);
  // Existing well entities provide precise navigation identities. Participation
  // in generation is distinct from a scientifically determined spatial effect.
  if (m_catalog) {
    const int limit = qMin(200, int(generation.size()));
    for (int n = 0; n < limit; ++n) {
      auto row = generation[n].toMap();
      const auto assetId = row.value("source_asset", row.value("asset_id")).toString();
      QStringList wells;
      for (const auto &link : m_catalog->linksForAsset(assetId))
        if (link.entityType == "well" && !link.unresolved) wells << link.entityId;
      wells.removeDuplicates();
      if (wells.size() == 1) {
        const auto entity = m_catalog->entityById(wells.first());
        row.insert("entity_id", entity.id); row.insert("well_name", entity.name);
        row.insert("has_coordinates", entity.hasSurface); row.insert("x", entity.surfaceX); row.insert("y", entity.surfaceY);
      } else if (!wells.isEmpty()) row.insert("entity_ids", wells);
      generation[n] = row;
    }
    out.insert("generation_records", generation);
  }
  const auto attachSpatialHistory = [&](const QString &featureUid) {
    out.insert(QStringLiteral("spatial_edit_history"), spatialEditHistory(version.id, featureUid, 50, {}));
  };
  const auto horizon = declaration(id).horizon;
  const auto snap = ids.isEmpty()
                        ? paleo::qgis::readEvidenceFeatureSnapshot(m_layers, id, -1, horizon, version.id,
                                                                   version.assetId, version.extra.value("facies"),
                                                                   false)
                        : paleo::qgis::readEvidenceFeatureSnapshot(m_layers, id, ids.first(), horizon, version.id,
                                                                   version.assetId, version.extra.value("facies"),
                                                                   false);
  if (!snap.layerLoaded || ids.isEmpty()) {
    out.insert("message", snap.layerLoaded ? tr("请在地图选择图斑以查看局部证据；以下为成果生成来源")
                                           : tr("地图要素暂不可用；可查看已保存的成果来源"));
    attachSpatialHistory({});
    return out;
  }
  if (ids.size() != 1) out.insert("message", tr("已选 %1 个要素；详情显示首个，证据列表最多显示 100 个要素").arg(ids.size()));
  if (!snap.featureValid) {
    out.insert("error", tr("选中要素已不存在"));
    attachSpatialHistory({});
    return out;
  }
  for (auto it = snap.identity.cbegin(); it != snap.identity.cend(); ++it) out.insert(it.key(), it.value());
  if (!snap.readError.isEmpty()) {
    out.insert("error", snap.readError);
    attachSpatialHistory(snap.uid);
    return out;
  }
  QVariantList records = snap.records;
  QVariantMap interpretation = snap.interpretation;
  const QVariantMap spatialTarget{{"wkb", snap.geometryWkb}, {"crs_wkt", snap.crsWkt}};
  QSet<QString> spatialSources;
  QHash<QString, QVariantMap> spatialResults;
  const auto spatial = [&](const QVariantMap &row) {
    return resolveEvidenceSource(row, spatialTarget, false, &spatialSources, &spatialResults);
  };
  const int spatialBudget = 100;
  for (int n = 0; n < records.size(); ++n) {
    if (n >= spatialBudget) {
      auto row = records[n].toMap();
      row.insert("spatial_state", "deferred");
      row.insert("spatial_message",
                 tr("证据记录较多，仅核查前 %1 条的空间关联").arg(spatialBudget));
      records[n] = row;
      continue;
    }
    records[n] = spatial(records[n].toMap());
  }
  QVariantList spatialCandidates;
  for (int n = 0; n < qMin(8, int(generation.size())); ++n) {
    auto row = spatial(generation[n].toMap()); generation[n] = row;
    for (const auto &candidate : row.value("spatial_query").toMap().value("features").toList()) {
      auto local = candidate.toMap();
      if (local.value("identity_state").toString() != "stable") continue;
      local.insert("id", "spatial:" + paleo::evidence::fingerprint(QVariantList{row.value("source_version"), local.value("feature_uid")}));
      local.insert("source_feature_uid", local.take("feature_uid")); local.insert("source_version", row.value("source_version"));
      local.insert("source_asset", row.value("source_asset")); local.insert("source_layer", row.value("source_layer"));
      local.insert("source_feature_horizon", local.value("horizon"));
      local.insert("name", tr("空间候选 · %1").arg(local.value("source_feature_uid").toString().left(12)));
      local.insert("relation", "REFERENCES"); local.insert("origin", "spatial_candidate"); local.insert("type", row.value("type", "reference"));
      spatialCandidates << local;
    }
  }
  out.insert("generation_records", generation); out.insert("spatial_candidates", spatialCandidates);
  const auto support = version.extra.value("evidence").toMap().value("support").toMap();
  if (support.contains("seismic_attributes"))
    out.insert("seismic_sources", support.value("seismic_attributes"));
  auto findings = paleo::evidence::check(records, interpretation, snap.identity);
  if (snap.reviewFlag)
    findings << QVariantMap{{"severity", "Warning"}, {"code", "identity_changed"}, {"message", tr("图斑经过分割或合并，继承关系和空间证据需要复核")}};
  appendTransientAutoExplanation(&records,
                                 generatedExplanationForFeature(id, snap.uid),
                                 snap, horizon);
  out.insert("records", records); out.insert("interpretation", interpretation); out.insert("quality", findings);
  if (snap.isPolygon) {
    out.insert("attribution", composeAttribution(id, snap.fid));
    QVariantList wellsInFeature;
    QHash<QString, QVariantMap> formationByWell;
    if (!snap.acceptsLocalGrid) {
      out.insert("wells_in_feature_unavailable",
                 tr("图斑图层坐标不是本工程局部米制网格，井口空间关联不可用"));
    } else if (m_catalog) {
      for (const auto &value : WellAttributeStore::rows(
               m_dir, m_layers, WellAttributeStore::Table::Formations, {}, horizon)) {
        const auto row = value.toMap();
        formationByWell.insert(row.value("well_id").toString(), row);
      }
      QList<paleo::qgis::WellSurfacePoint> wellPts;
      for (const auto &entity : m_catalog->entities(QStringLiteral("well"))) {
        if (!entity.hasSurface) continue;
        wellPts.push_back({entity.id, entity.name, entity.surfaceX, entity.surfaceY});
      }
      bool truncated = false;
      for (const auto &value : paleo::qgis::filterWellsInsidePolygonWkb(snap.geometryWkb, wellPts, 500, &truncated)) {
        auto row = value.toMap();
        const auto formation = formationByWell.value(row.value("entity_id").toString());
        if (!formation.isEmpty() && !formation.value("facies_code").isNull()) {
          row.insert("formation_facies_code", formation.value("facies_code"));
          row.insert("formation_dominant", formation.value("dominant_facies"));
          row.insert("formation_predicted", formation.value("predicted_dominant"));
          row.insert("formation_top_md", formation.value("top_md"));
          row.insert("formation_base_md", formation.value("base_md"));
        }
        wellsInFeature << row;
      }
      if (truncated) out.insert("wells_in_feature_truncated", true);
    }
    if (!out.contains("wells_in_feature_unavailable"))
      out.insert("wells_in_feature", wellsInFeature);
    QList<paleo::evidenceconflict::Opinion> opinions =
        paleo::evidenceconflict::opinionsFromAttribution(
            out.value("attribution").toMap());
    for (const auto &value : wellsInFeature) {
      const auto well = value.toMap();
      if (well.value("formation_facies_code").isNull())
        continue;
      paleo::evidenceconflict::Opinion opinion;
      opinion.sourceKind = QStringLiteral("well");
      opinion.label = well.value("well_name").toString();
      opinion.versionId = QStringLiteral("welllog.formations:%1").arg(well.value("entity_id").toString());
      opinion.detail = tr("井口位于图斑内（%1, %2）；本层位分层沉积微相")
                           .arg(well.value("x").toDouble(), 0, 'f', 0)
                           .arg(well.value("y").toDouble(), 0, 'f', 0);
      opinion.faciesCode = well.value("formation_facies_code").toInt();
      opinion.known = opinion.faciesCode > 0;
      opinion.extra = QVariantMap{{"entity_id", well.value("entity_id")},
                                  {"x", well.value("x")},
                                  {"y", well.value("y")},
                                  {"has_coordinates", true}};
      opinions << opinion;
    }
    out.insert("conflicts", paleo::evidenceconflict::analyze(
                                opinions, snap.faciesCode, snap.identity,
                                out.value("attribution").toMap(), findings));
  }
  out.insert("feature_id", snap.fid);
  if (snap.uid.isEmpty()) out.insert("message", tr("早期图斑无稳定身份；创建编辑副本后可建立持久关联"));
  attachSpatialHistory(snap.uid);
  return out;
}
QString MappingWorkbench::composedAncestorVersion(const QString &id) const {
  if (!m_catalog)
    return {};
  auto start = versionForLayer(id).id;
  if (start.isEmpty() && id.startsWith("product."))
    start = id.mid(8);
  if (start.isEmpty())
    return {};
  // 广度优先、深度受限：只找计算血统（parentVersionIds），不把 REFERENCES
  // 当成派生来源。
  QStringList current{start};
  QSet<QString> seen{start};
  for (int depth = 0; depth < 4 && !current.isEmpty(); ++depth) {
    QStringList next;
    for (const auto &vid : current) {
      const auto v = m_catalog->versionById(vid);
      if (v.id.isEmpty())
        continue;
      if (v.extra.value("kind").toString() == QLatin1String("composed_facies"))
        return vid;
      for (const auto &p : v.parentVersionIds)
        if (!seen.contains(p)) {
          seen.insert(p);
          next << p;
        }
    }
    current = next;
  }
  return {};
}
std::shared_ptr<QObject> MappingWorkbench::openVersionLayerObj(
    const QString &dir, const CatalogVersion &v) {
  const auto path = DataCatalog::resolvedVersionPath(dir, v) +
                    v.extra.value("source_suffix").toString();
  if (path.isEmpty() || !QFileInfo::exists(path.section('|', 0, 0)))
    return nullptr;
  const bool rasterFirst = v.extra.value("layer_type").toString() == QLatin1String("raster") ||
                           path.section('.', -1) == QLatin1String("tif");
  return paleo::qgis::openVersionLayerHandle(path, rasterFirst, DataCatalog::localGridCrsWkt());
}

std::shared_ptr<QObject> MappingWorkbench::attributionLayerObj(
    const QString &versionId) const {
  if (!m_catalog || versionId.isEmpty())
    return nullptr;
  if (const auto cached = m_attributionLayers.value(versionId)) {
    m_attributionLru.removeAll(versionId);
    m_attributionLru.append(versionId);
    return cached;
  }
  const auto v = m_catalog->versionById(versionId);
  if (v.id.isEmpty())
    return nullptr;
  auto layer = openVersionLayerObj(m_dir, v);
  if (!layer)
    return nullptr;
  while (m_attributionLru.size() >= 8)
    m_attributionLayers.remove(m_attributionLru.takeFirst());
  m_attributionLayers.insert(versionId, layer);
  m_attributionLru.append(versionId);
  return layer;
}
namespace {
QList<paleo::qgis::ReplayInputSpec> collectReplaySpecs(
    const DataCatalog *catalog,
    const QString &dir,
    const QString &composedVersionId,
    const std::function<std::shared_ptr<QObject>(const QString &)> &openCached,
    QVariantMap *composedExtraOut,
    QVariantList *unresolvedOut) {
  QList<paleo::qgis::ReplayInputSpec> out;
  if (!catalog) return out;
  const auto composed = catalog->versionById(composedVersionId);
  if (composedExtraOut) *composedExtraOut = composed.extra;
  const auto ordered = composed.extra.value("ordered_inputs").toList();
  if (ordered.isEmpty()) {
    if (unresolvedOut) *unresolvedOut << QVariantMap{{"reason", QObject::tr("成果缺少 ordered_inputs 冻结记录，无法重放")}};
    return out;
  }
  for (const auto &entryValue : ordered) {
    const auto entry = entryValue.toMap();
    paleo::qgis::ReplayInputSpec input;
    input.layerId = entry.value("layer_id").toString();
    input.versionId = entry.value("version_id").toString();
    input.priority = entry.value("priority").toInt();
    const auto v = catalog->versionById(input.versionId);
    input.title = v.extra.value("title").toString();
    input.assetId = v.assetId;
    const auto kind = v.extra.value("kind").toString();
    const auto valueSource = v.extra.value("value_source").toString();
    input.continuous = input.layerId.startsWith(QLatin1String("factor.")) ||
                       v.extra.contains("factor_id") ||
                       paleo::singlefactor::isAnalysisFactorRaster(kind, valueSource);
    if (v.id.isEmpty()) {
      input.missing = true;
      input.catalogMissing = true;
      input.missingReason = QObject::tr("输入版本 %1 已从目录删除").arg(input.versionId);
    } else {
      const auto path = DataCatalog::resolvedVersionPath(dir, v) +
                        v.extra.value("source_suffix").toString();
      const auto file = path.section('|', 0, 0);
      input.raster = v.extra.value("layer_type").toString() == QLatin1String("raster") ||
                     file.endsWith(QLatin1String(".tif"), Qt::CaseInsensitive) ||
                     file.endsWith(QLatin1String(".tiff"), Qt::CaseInsensitive);
      if (path.isEmpty() || !QFileInfo::exists(file)) {
        input.missing = true;
        input.missingReason = QObject::tr("冻结输入文件缺失（版本 %1）").arg(input.versionId);
      } else {
        input.hold = openCached ? openCached(input.versionId) : nullptr;
        if (!input.hold) {
          input.missing = true;
          input.missingReason = QObject::tr("冻结输入无法按保存时状态打开（版本 %1）").arg(input.versionId);
        }
      }
    }
    if (input.missing && unresolvedOut) {
      *unresolvedOut << QVariantMap{{"layer_id", input.layerId},
                                    {"version_id", input.versionId},
                                    {"reason", input.missingReason}};
    }
    out << input;
  }
  return out;
}
} // namespace
QVariantMap MappingWorkbench::composeAttribution(const QString &id,
                                                 qint64 fid) const {
  if (!m_catalog)
    return {{"status", "unresolved"}, {"message", tr("目录未绑定，无法归因")}};
  const auto composedId = composedAncestorVersion(id);
  if (composedId.isEmpty())
    return {{"status", "manual"},
            {"message", tr("该图斑没有综合编图计算血统（人工绘制或独立转面），"
                           "依据以人工解释记录为准")}};
  const auto snap = paleo::qgis::readEvidenceFeatureSnapshot(
      m_layers, id, fid, {}, {}, {}, {}, false);
  if (!snap.featureValid)
    return {{"status", "unresolved"}, {"message", tr("选中要素已不存在")}};
  QVariantMap composedExtra;
  QVariantList unresolved;
  const auto inputs = collectReplaySpecs(
      m_catalog, m_dir, composedId,
      [this](const QString &vid) { return attributionLayerObj(vid); },
      &composedExtra, &unresolved);
  if (inputs.isEmpty())
    return {{"status", "unresolved"},
            {"calculation_version", composedId},
            {"message", tr("早期成果缺少输入冻结记录（ordered_inputs），无法重放决策")}};
  const auto replayResult = paleo::qgis::replayFrozenComposePolygon(
      snap.geometryWkb, snap.faciesCode, inputs, composedExtra);
  auto attribution = replayResult.valueOr(QVariantMap{});
  if (!replayResult)
    attribution.insert("message", replayResult.message());
  QVariantList enrichedInputs;
  for (const auto &rowValue : attribution.value("inputs").toList()) {
    auto row = rowValue.toMap();
    const auto inputVersion = m_catalog->versionById(row.value("version_id").toString());
    QVariantMap receipts;
    for (const auto &key : {QStringLiteral("constraints_consumed"),
                            QStringLiteral("constraints_unused"),
                            QStringLiteral("engine_samples_used"),
                            QStringLiteral("engine_samples_skipped")})
      if (inputVersion.extra.contains(key))
        receipts.insert(key, inputVersion.extra.value(key));
    if (!receipts.isEmpty())
      row.insert("upstream_receipts", receipts);
    enrichedInputs << row;
  }
  attribution.insert("inputs", enrichedInputs);
  attribution.insert("calculation_version", composedId);
  attribution.insert("calculation_parameters", composedExtra.value("algorithm_parameters"));
  attribution.insert("compose_receipts", composedExtra.value("compose_receipts"));
  attribution.insert("origin", id.startsWith("draft.") ? "draft_edit" : "product");
  if (id.startsWith("draft."))
    attribution.insert("draft_note", tr("工作副本几何可能已被人工修改；归因反映的是"
                                        "基线计算版本的决策，与当前边界可能不一致"));
  return attribution;
}
QVariantMap MappingWorkbench::composeAttributionAt(const QString &id,
                                                   int faciesCode,
                                                   const QPointF &point) const {
  QVariantMap out{{"status", "unresolved"}, {"message", tr("该图层不支持局部位置归因")}};
  if (!m_catalog)
    return out;
  const auto composedId = composedAncestorVersion(id);
  if (composedId.isEmpty())
    return out;
  QVariantMap composedExtra;
  QVariantList unresolved;
  const auto inputs = collectReplaySpecs(
      m_catalog, m_dir, composedId,
      [this](const QString &vid) { return attributionLayerObj(vid); },
      &composedExtra, &unresolved);
  if (inputs.isEmpty())
    return out;
  const auto replayResult = paleo::qgis::replayFrozenComposePoint(
      point, faciesCode, inputs, composedExtra);
  auto attribution = replayResult.valueOr(QVariantMap{});
  if (!unresolved.isEmpty())
    attribution.insert("unresolved", unresolved);
  attribution.insert("calculation_version", composedId);
  return attribution;
}
QVariantMap MappingWorkbench::resolveEvidenceSource(const QVariantMap &record,
    const QVariantMap &spatialTarget, bool loadSavedSource, QSet<QString> *spatialSources,
    QHash<QString, QVariantMap> *spatialResults) const {
  auto row = record;
  // These are query results, never caller assertions or durable observations.
  for (const auto &key : {"source_missing", "source_stale", "source_horizon", "source_current_version",
      "source_facies_schema_hash", "source_feature_missing", "source_feature_horizon",
      "spatial_intersection", "spatial_state", "spatial_message", "spatial_query"}) row.remove(key);
  row.insert("spatial_state", "unknown");
  if (row.value("unlinked").toBool()) return row;
  const auto sourceId = row.value("source_version", row.value("version_id")).toString();
  const auto source = m_catalog ? m_catalog->versionById(sourceId) : CatalogVersion();
  if (!sourceId.isEmpty()) {
    row.insert("source_missing", source.id.isEmpty() || (!source.path.isEmpty() &&
        !QFileInfo::exists(DataCatalog::resolvedVersionPath(m_dir, source).section('|', 0, 0))));
    row.insert("source_stale", source.extra.value("stale").toBool());
    row.insert("source_asset", source.assetId);
    row.insert("source_horizon", source.extra.value("horizon"));
    if (m_catalog && !source.id.isEmpty()) row.insert("source_current_version", m_catalog->currentVersion(source.assetId).id);
    if (source.extra.contains("facies")) row.insert("source_facies_schema_hash", paleo::evidence::fingerprint(source.extra.value("facies")));
  }
  if (sourceId.isEmpty() && !row.value("source_asset").toString().isEmpty()) {
    // Older asset-level references retain their original identity; resolving
    // currentVersion here would silently rewrite what the reviewer accepted.
    row.insert("source_missing", !m_catalog || m_catalog->assetById(row.value("source_asset").toString()).id.isEmpty());
  }
  const auto pinnedUid = row.value("source_feature_uid").toString().trimmed();
  if (loadSavedSource && pinnedUid.isEmpty()) return row; // catalog health is enough for an unpinned reference.
  // 缓存键带上 loadSavedSource 模式：两条路径的结果形状/限额不同（saved 走
  // LIMIT 1 的精确核查，detail 走 LIMIT 20 的候选列举），不共用同一条目。
  const auto spatialKey = paleo::evidence::fingerprint(QVariantList{sourceId, pinnedUid,
      QString::fromLatin1(QCryptographicHash::hash(spatialTarget.value("wkb").toByteArray(), QCryptographicHash::Sha256).toHex()),
      spatialTarget.value("crs_wkt"),
      loadSavedSource ? QStringLiteral("saved") : QStringLiteral("detail")});
  const auto applySpatial = [&](const QString &layerId, const QVariantMap &result) {
    const auto state = result.value("state").toString();
    row.insert("source_layer", layerId); row.insert("spatial_state", state); row.insert("spatial_query", result);
    row.insert("spatial_message", result.value("message"));
    row.insert("source_feature_horizon", result.value("pinned_feature").toMap().value("horizon"));
    if (state == "intersects" || state == "disjoint") row.insert("spatial_intersection", state == "intersects");
    if (state == "missing" || state == "ambiguous") row.insert("source_feature_missing", true);
  };
  if (spatialResults && spatialResults->contains(spatialKey)) {
    const auto cached = spatialResults->value(spatialKey);
    applySpatial(cached.value("layer_id").toString(), cached.value("result").toMap()); return row;
  }
  QString sourceLayer = "product." + sourceId;
  bool loaded = m_layers && m_layers->layer(sourceLayer) != nullptr;
  if (!loaded && m_layers) {
    const auto alias = row.value("source_layer", source.extra.value("layer_id")).toString();
    if (!alias.isEmpty() && !alias.startsWith("draft.") && !sourceId.isEmpty() && versionForLayer(alias).id == sourceId) {
      if (paleo::qgis::isLayerReadOnlyAlias(m_layers, alias)) {
        sourceLayer = alias;
        loaded = true;
      }
    }
  }
  if (loadSavedSource && !loaded && !source.id.isEmpty() && m_layers) {
    QString error;
    if (source.extra.value("mapping_product").toBool())
      sourceLayer = const_cast<MappingWorkbench *>(this)->layerForVersion(sourceId, &error);
    else {
      const auto alias = row.value("source_layer", source.extra.value("layer_id")).toString();
      sourceLayer = !alias.startsWith("draft.") && !alias.isEmpty() && versionForLayer(alias).id == sourceId ? alias : QString();
      if (sourceLayer.isEmpty()) error = tr("原始来源未登记可核查的空间图层；请先加载该确切版本");
    }
    if (!sourceLayer.isEmpty()) loaded = (m_layers->instantiate(sourceLayer, &error) != nullptr);
    if (!loaded) row.insert("spatial_message", error);
  }
  if (!loaded) {
    if (row.value("spatial_message").toString().isEmpty())
      row.insert("spatial_message", tr("来源尚未加载；定位来源后可核查局部空间关联"));
    return row;
  }
  if (loadSavedSource) {
    const auto result = paleo::qgis::queryEvidenceSpatialCandidates(
        m_layers, sourceLayer, true, spatialTarget, pinnedUid, 1, nullptr, nullptr, nullptr);
    applySpatial(sourceLayer, result);
    if (spatialResults && spatialResults->size() < 1024)
      spatialResults->insert(spatialKey, {{"layer_id", sourceLayer}, {"result", result}});
    return row;
  }
  if (spatialSources && !spatialSources->contains(sourceLayer) && spatialSources->size() >= 8) {
    row.insert("spatial_message", tr("单次核查最多查询 8 个来源图层；请分组复核后重试"));
    return row;
  }
  if (spatialSources) spatialSources->insert(sourceLayer);
  QObject *cachedAdapter = m_evidenceSpatialAdapters.value(sourceLayer).data();
  if (!cachedAdapter && m_evidenceSpatialAdapters.size() >= 16) {
    const auto first = m_evidenceSpatialAdapters.begin();
    delete first.value().data();
    m_evidenceSpatialAdapters.erase(first);
  }
  QObject *createdAdapter = nullptr;
  const auto result = paleo::qgis::queryEvidenceSpatialCandidates(
      m_layers, sourceLayer, false, spatialTarget, pinnedUid, 20,
      cachedAdapter, &createdAdapter, const_cast<MappingWorkbench *>(this));
  if (createdAdapter) m_evidenceSpatialAdapters.insert(sourceLayer, createdAdapter);
  applySpatial(sourceLayer, result);
  if (spatialResults && spatialResults->size() < 1024)
    spatialResults->insert(spatialKey, {{"layer_id", sourceLayer}, {"result", result}});
  return row;
}
bool MappingWorkbench::addEvidence(const QString &id, const QList<qint64> &ids, const QVariantMap &entry, QString *error) {
  auto p = entry;
  // #442：忽略调用方传入的身份，一律写 localOperator()。
  p.insert("actor_id", localOperator());
  p.insert("reason", entry.value("reason", entry.value("text")));
  return changeEvidence(id, ids, "link", p, error);
}
bool MappingWorkbench::removeEvidence(const QString &id, const QList<qint64> &ids, const QString &evidenceId, QString *error) {
  return changeEvidence(id, ids, "unlink", {{"evidence_id", evidenceId}, {"actor_id", localOperator()}, {"reason", tr("解除错误的证据关联")}}, error);
}
bool MappingWorkbench::changeEvidence(const QString &id, const QList<qint64> &ids, const QString &action, const QVariantMap &p, QString *error) {
  if (!id.startsWith("draft.") || !ready(declaration(id).horizon, error)) return reject(error, tr("请先创建可写的编辑副本"));
  bool readOnly = true;
  if (!paleo::qgis::inspectEditableEvidenceLayer(m_layers, id, &readOnly) || readOnly || ids.isEmpty() || ids.size() > 10000)
    return reject(error, tr("请选择 1–10000 个编辑副本要素"));
  const auto version = versionForLayer(id); const auto horizon = declaration(id).horizon;
  if (p.contains("target_version") && p.value("target_version").toString() != version.id)
    return reject(error, tr("图件版本已经改变，请刷新后重试"));
  auto change = p;
  QString unsavedSource;
  if (action == "link") {
    const auto level = p.value("level", resolvedLevel(id)).toString();
    if (!FaciesHierarchy::levels().contains(level)) return reject(error, tr("请选择相解释层级"));
    change.insert("level", level);
    const auto sourceLayer = p.value("source_layer").toString();
    if (sourceLayer == id) return reject(error, tr("证据来源不能是当前工作副本"));
    if (!sourceLayer.isEmpty()) {
      const auto d = declaration(sourceLayer);
      if (!d.horizon.isEmpty() && d.horizon != horizon) return reject(error, tr("证据来源层位与图斑不一致"));
      const auto source = versionForLayer(sourceLayer);
      if (source.id.isEmpty() || sourceLayer.startsWith("draft.")) unsavedSource = sourceLayer;
      else { change.insert("source_version", source.id); change.insert("source_asset", source.assetId); }
      change.insert("source_title", d.title); change.insert("source_horizon", d.horizon);
    }
    const auto sourceId = change.value("source_version").toString();
    if (!sourceId.isEmpty() && (!m_catalog || m_catalog->versionById(sourceId).id.isEmpty())) return reject(error, tr("引用的来源版本不存在"));
  }
  QVector<QPair<qint64, QPair<QVariantList, QVariantMap>>> rows;
  QSet<qint64> seen; QSet<QString> spatialSources;
  QHash<QString, QVariantMap> spatialResults;
  const bool confirming = action == "review" && p.value("status").toString() == "Confirmed";
  for (auto fid : ids) {
    if (seen.contains(fid)) continue; seen.insert(fid);
    const auto snap = paleo::qgis::readEvidenceFeatureSnapshot(
        m_layers, id, fid, horizon, version.id, version.assetId, version.extra.value("facies"), false);
    if (!snap.featureValid) return reject(error, tr("选中要素已不存在"));
    if (!snap.readError.isEmpty()) { if (error) *error = snap.readError; return false; }
    QVariantList records = snap.records; QVariantMap interpretation = snap.interpretation;
    auto current = snap.identity;
    const QVariantMap spatialTarget{{"wkb", snap.geometryWkb}, {"crs_wkt", snap.crsWkt}};
    if (action != "unlink") for (auto &value : records) {
      auto row = resolveEvidenceSource(value.toMap(), spatialTarget, true, &spatialSources, &spatialResults);
      if (confirming && !row.value("unlinked").toBool() && !row.value("source_feature_uid").toString().isEmpty() &&
          row.value("spatial_state").toString() == "unknown")
        return reject(error, tr("来源图元核查尚未完成，不能确认解释：%1").arg(row.value("spatial_message").toString()));
      value = row;
    }
    auto featureChange = change;
    if (action == "link" && unsavedSource.isEmpty()) {
      featureChange = resolveEvidenceSource(featureChange, spatialTarget, true, &spatialSources, &spatialResults);
      auto checked = featureChange;
      if (checked.value("id", checked.value("evidence_id")).toString().isEmpty()) checked.insert("id", "pending-link");
      for (const auto &finding : paleo::evidence::check({checked}, {}, current))
        if (finding.toMap().value("severity").toString() == "Blocking")
          return reject(error, finding.toMap().value("message").toString());
    }
    if (p.contains("source_feature_uid") && (action == "link" || action == "update_evidence")) {
      auto candidate = featureChange;
      if (action == "update_evidence") for (const auto &record : records) {
        const auto row = record.toMap();
        if (row.value("id").toString() == p.value("evidence_id").toString()) {
          candidate = row;
          candidate.insert("source_feature_uid", p.value("source_feature_uid").toString().trimmed());
        }
      }
      const auto sourceUid = candidate.value("source_feature_uid").toString().trimmed();
      if (!sourceUid.isEmpty()) {
        if (!unsavedSource.isEmpty()) {
          const auto queryResult = paleo::qgis::queryUnsavedEvidenceSpatialCandidates(
              m_layers, unsavedSource, spatialTarget, sourceUid);
          if (!queryResult) { if (error) *error = queryResult.message(); return false; }
          const auto result = queryResult.value();
          candidate.insert("spatial_state", result.value("state"));
          candidate.insert("spatial_message", result.value("message"));
          candidate.insert("source_feature_horizon", result.value("pinned_feature").toMap().value("horizon"));
          candidate.insert("spatial_intersection", result.value("state") == "intersects");
        } else {
          if (candidate.value("source_version").toString().isEmpty()) return reject(error, tr("指定来源图元需要已保存的来源版本"));
          candidate = resolveEvidenceSource(candidate, spatialTarget, true, &spatialSources, &spatialResults);
        }
        const auto state = candidate.value("spatial_state").toString();
        if (state == "missing" || state == "ambiguous" || state == "unknown") return reject(error, candidate.value("spatial_message").toString());
        const auto sourceHorizon = candidate.value("source_feature_horizon").toString();
        if (!sourceHorizon.isEmpty() && sourceHorizon != horizon) return reject(error, tr("来源图元属于其他层位，不能关联当前解释"));
        featureChange.insert("source_feature_uid", sourceUid);
        featureChange.insert("source_feature_horizon", sourceHorizon);
        featureChange.insert("spatial_intersection", state == "intersects");
        featureChange.insert("source_feature_missing", false);
      } else {
        featureChange.insert("source_feature_uid", QString());
        featureChange.insert("source_feature_horizon", QString());
        featureChange.remove("spatial_intersection");
      }
    }
    if (action == "link") {
      const auto category = FaciesCatalog::find(version.extra.value("facies").toList(), snap.faciesCode);
      featureChange.insert("category_path", FaciesHierarchy::path(category).join(" / "));
      featureChange.insert("category_key", FaciesHierarchy::key(category, change.value("level").toString()));
    }
    const auto expected = p.value("expected_revisions").toMap();
    const auto uid = snap.uid;
    if (p.contains("target_feature_uid") && p.value("target_feature_uid").toString() != uid)
      return reject(error, tr("选中图斑已经改变，请刷新后重试"));
    if (p.contains("expected_revisions") && !expected.contains(uid)) return reject(error, tr("缺少选中要素的修订号，请刷新后重试"));
    const auto revisionValue = expected.contains(uid) ? expected.value(uid) : p.value("expected_revision", interpretation.value("revision", 0));
    bool revisionOk = false; const double numericRevision = revisionValue.toDouble(&revisionOk);
    if (!revisionOk || !std::isfinite(numericRevision) || numericRevision < 0 || numericRevision != std::floor(numericRevision) || numericRevision > 9007199254740991.0)
      return reject(error, tr("预期修订号无效，请刷新后重试"));
    const auto rev = revisionValue.toULongLong();
    paleo::evidence::Revision next;
    if (!paleo::evidence::revise(records, interpretation, current, action, featureChange,
        localOperator(), p.value("reason").toString(), rev, &next, error)) return false;
    rows.append({fid, {next.records, next.interpretation}});
  }
  if (!unsavedSource.isEmpty()) {
    const auto sourceVersion = ensureInputVersion(unsavedSource, error);
    if (sourceVersion.isEmpty()) return false;
    const auto savedLayer = layerForVersion(sourceVersion, error);
    if (savedLayer.isEmpty()) return false;
    auto resolved = p; resolved.insert("source_layer", savedLayer);
    return changeEvidence(id, ids, action, resolved, error);
  }
  if (const auto r = paleo::qgis::applyEvidenceRevisions(m_layers, id, rows, tr("修订解释证据与审核记录")); !r)
    return reject(error, r.message());
  emit faciesEdited(id); return true;
}
bool MappingWorkbench::recordInterpretationEdit(const QString &id, qint64 fid, int beforeCode, int afterCode, QString *error) {
  if (beforeCode == afterCode) return true;
  const auto snap = paleo::qgis::readEvidenceFeatureSnapshot(
      m_layers, id, fid, declaration(id).horizon, versionForLayer(id).id, versionForLayer(id).assetId,
      versionForLayer(id).extra.value("facies"), false);
  if (!snap.layerLoaded || !snap.editable) return reject(error, tr("解释修改需要当前 QGIS 编辑事务"));
  if (!snap.readError.isEmpty()) { if (error) *error = snap.readError; return false; }
  paleo::evidence::Revision r;
  if (!paleo::evidence::revise(snap.records, snap.interpretation, snap.identity, "edit",
      {{"before_facies_code", beforeCode}, {"facies_code", afterCode}}, localOperator(),
      tr("人工指定相类型：%1 → %2").arg(beforeCode).arg(afterCode), snap.interpretation.value("revision", 0).toULongLong(), &r, error)) return false;
  if (!paleo::qgis::writeSingleEvidenceRevision(m_layers, id, fid, r.records, r.interpretation) || !appendEditEvidence(id, fid, error)) return false;
  scheduleAutoExplanation(id, snap.uid, QStringLiteral("classification"), beforeCode);
  return true;
}
bool MappingWorkbench::recordSpatialInterpretationEdit(const QString &id, qint64 fid, const QString &kind, QString *error) {
  const auto version = versionForLayer(id);
  const auto snap = paleo::qgis::readEvidenceFeatureSnapshot(
      m_layers, id, fid, declaration(id).horizon, version.id, version.assetId,
      version.extra.value("facies"), false);
  if (!id.startsWith("draft.") || !snap.layerLoaded || !snap.editable || snap.readOnly) return reject(error, tr("空间解释修订需要可写工作副本"));
  if (!snap.featureValid) return false;
  if (!snap.readError.isEmpty()) { if (error) *error = snap.readError; return false; }
  QVariantList records = snap.records; QVariantMap i = snap.interpretation;
  const auto t = snap.identity;
  const auto currentUid = snap.uid;
  if (kind == "classification" && i.contains("facies_code") && i.value("facies_code").toInt() == snap.faciesCode) return true;
  QVariantMap faciesAttrs;
  if (kind == "classification") {
    faciesAttrs = FaciesCatalog::attributes(layerFaciesSchema(version), snap.faciesCode);
  }
  QVariantMap before;
  QVariantList parentUids, observerChanges;
  bool hasObserver = false;
  if (const auto r = paleo::qgis::syncSpatialInterpretationFeature(
          m_layers, id, fid, kind, faciesAttrs, kind == "classification",
          &before, &parentUids, &observerChanges, &hasObserver); !r)
    return reject(error, r.message());
  QVariantMap change{{"spatial_change", kind}, {"facies_code", snap.faciesCode}, {"geometry_hash", snap.geometryHash}};
  if (hasObserver) change.insert("before", before);
  auto fresh = [] { return QUuid::createUuid().toString(QUuid::WithoutBraces); };
  if (i.isEmpty() || i.value("feature_uid").toString() != currentUid) {
    // A split/merge materializes a NEW interpretation. Preserve a real parent
    // record rather than rewriting its history as a child. An empty parent is
    // not stored as an inherited object; the new identity still needs a valid shell.
    const auto inherited = i;
    i = {{"id", fresh()}, {"assertion_id", fresh()}, {"feature_uid", currentUid},
      {"horizon", t.value("horizon")}, {"status", "Proposed"}, {"revision", 0}};
    if (!inherited.isEmpty()) {
      i.insert("inherited_interpretation", inherited);
      i.insert("parent_interpretation_id", inherited.value("id"));
      change.insert("parent_interpretation_id", inherited.value("id"));
      for (auto &value : records) {
        auto row = value.toMap(); row.insert("inherited_from_feature_uid", row.value("feature_uid", inherited.value("feature_uid")));
        row.insert("feature_uid", currentUid); value = row;
      }
    }
  }
  if ((kind == "merge" || kind == "overlay" || kind == "split") && hasObserver) {
    QSet<QString> parents; for (const auto &uid : parentUids) parents.insert(uid.toString());
    QVariantList parentInterpretations, carriedEvents;
    QSet<QString> interpretationIds, seenParentUids, recordIds, carriedEventIds, ancestorIds;
    std::function<void(const QVariantMap &)> takeEvents = [&](const QVariantMap &object) {
      for (const auto &key : {QStringLiteral("history"), QStringLiteral("carried_events")}) {
        for (const auto &eventValue : object.value(key).toList()) {
          const auto event = eventValue.toMap();
          const auto eventId = event.value("event_id").toString();
          if (eventId.isEmpty() || carriedEventIds.contains(eventId)) continue;
          carriedEventIds.insert(eventId);
          carriedEvents << QVariantMap{{"event_id", eventId}, {"action", event.value("action")},
            {"actor_id", event.value("actor_id")}, {"reason", event.value("reason")},
            {"timestamp", event.value("timestamp")},
            {"target_object_id", event.value("target_object_id")},
            {"target_object_type", event.value("target_object_type")},
            {"before_revision", event.value("before_revision")},
            {"after_revision", event.value("after_revision")}};
        }
      }
      const auto interpretationId = object.value("id").toString();
      if (!interpretationId.isEmpty()) ancestorIds.insert(interpretationId);
      for (const auto &parent : object.value("parent_interpretations").toList()) takeEvents(parent.toMap());
    };
    auto acceptParent = [&](QVariantMap inherited) {
      takeEvents(inherited);
      inherited.remove("history");
      inherited.remove("carried_events");
      inherited.remove("ancestor_interpretation_ids");
      inherited.remove("parent_interpretations");
      inherited.remove("inherited_interpretation");
      inherited.remove("inherited_evidence");
      const auto parentUid = inherited.value("feature_uid").toString();
      const auto parentId = inherited.value("id").toString();
      if (parentUid.isEmpty() || !parents.contains(parentUid) || seenParentUids.contains(parentUid) ||
          parentId.isEmpty() || interpretationIds.contains(parentId)) return;
      interpretationIds.insert(parentId); seenParentUids.insert(parentUid);
      parentInterpretations << inherited;
    };
    for (const auto &value : records) recordIds.insert(value.toMap().value("id").toString());
    for (const auto &value : observerChanges) {
      const auto parent = value.toMap();
      const auto parentUid = parent.value("before_uid").toString();
      if (!parents.contains(parentUid)) continue;
      QVariantMap inherited; QVariantList inheritedRecords;
      if (!paleo::evidence::decodeInterpretation(parent.value("before_interpretation").toString(), &inherited, error) ||
          !paleo::evidence::decodeRecords(parent.value("before_evidence").toString(), &inheritedRecords, error)) return false;
      if (inherited.isEmpty()) {
        inherited = {{"id", fresh()}, {"assertion_id", fresh()}, {"feature_uid", parentUid},
          {"horizon", t.value("horizon")}, {"status", "Proposed"}, {"revision", 0},
          {"facies_code", parent.value("before_facies_code")},
          {"geometry_hash", parent.value("before_fingerprint")},
          {"synthesized_from_feature", true}};
      }
      inherited.insert("source_feature_attributes", parent.value("before_attributes"));
      acceptParent(inherited);
      if (parentUid == i.value("inherited_interpretation").toMap().value("feature_uid").toString()) continue;
      for (const auto &value : inheritedRecords) {
        auto row = value.toMap(); const auto originalId = row.value("id").toString();
        row.insert("inherited_from_feature_uid", parentUid); row.insert("feature_uid", currentUid);
        if (recordIds.contains(originalId)) {
          row.insert("evidence_id", row.value("evidence_id", originalId));
          row.insert("id", fresh());
        }
        recordIds.insert(row.value("id").toString()); records << row;
      }
    }
    acceptParent(i.value("inherited_interpretation").toMap());
    // Immediate parents stay one level deep. Unsaved review events and ancestor
    // ids are a flat, event-id-deduped log: nested copies would grow every merge,
    // and those events were never written to a saved parent version.
    i.remove("inherited_interpretation");
    i.insert("parent_interpretations", parentInterpretations);
    QStringList ancestors = ancestorIds.values();
    ancestors.sort();
    i.insert("ancestor_interpretation_ids", ancestors);
    i.insert("carried_events", carriedEvents);
    change.insert("parent_interpretation_count", parentInterpretations.size());
  }
  paleo::evidence::Revision result;
  if (!paleo::evidence::revise(records, i, t, "edit", change, localOperator(),
      tr("QGIS 原生空间编辑（%1），继承的证据需要复核").arg(kind), i.value("revision", 0).toULongLong(), &result, error)) return false;
  if (!paleo::qgis::writeSingleEvidenceRevision(m_layers, id, fid, result.records, result.interpretation) || !appendEditEvidence(id, fid, error)) return false;
  scheduleAutoExplanation(id, currentUid, kind);
  return true;
}

// 和几何、三级属性及身份写入同一个原生撤销命令；不会自动确认解释。
bool MappingWorkbench::appendEditEvidence(const QString &id, qint64 fid, QString *error) {
  const auto version = versionForLayer(id);
  const auto horizon = declaration(id).horizon;
  // A note entered before creating a map belongs to the first draft that uses it.
  if (!m_draftEvidence.contains(id) && !editEvidence(horizon).isEmpty()) {
    m_draftEvidence.insert(id, m_editEvidence);
    m_editEvidence.clear();
  }
  const auto context = editEvidenceForLayer(id);
  if (context.isEmpty())
    return !needsEditEvidence(id) ||
        reject(error, tr("请先设置本次解释说明，再绘制或修改相面"));
  const auto snap = paleo::qgis::readEvidenceFeatureSnapshot(
      m_layers, id, fid, horizon, version.id, version.assetId, version.extra.value("facies"), false);
  if (!snap.layerLoaded || !snap.editable) return reject(error, tr("解释依据需要当前编辑事务"));
  if (!snap.readError.isEmpty()) { if (error) *error = snap.readError; return false; }
  QVariantList records = snap.records; QVariantMap interpretation = snap.interpretation;
  auto entries = context.value("references").toList();
  entries << QVariantMap{{"text", context.value("text")}, {"role", "SUPPORTED_BY"}, {"type", "manual"}};
  const auto category = FaciesCatalog::find(layerFaciesSchema(version), snap.faciesCode);
  const auto current = snap.identity;
  const auto purpose = context.value("reason").toString();
  const auto auditReason = purpose.isEmpty() ? tr("记录手动解释说明") : purpose;
  auto text = context.value("text").toString();
  if (!purpose.isEmpty())
    text += "\n" + tr("本次修订：%1（修订 %2）").arg(purpose).arg(interpretation.value("revision").toULongLong());
  for (const auto &entry : entries) {
    auto link = entry.toMap();
    const auto sourceId = link.value("source_version").toString();
    if (!sourceId.isEmpty()) {
      const auto source = m_catalog->versionById(sourceId);
      if (source.id.isEmpty() || source.extra.value("horizon").toString() != horizon ||
          !QFileInfo::exists(QDir(m_dir).filePath(source.path)))
        return reject(error, tr("本次解释的参考版本已失效，请重新设置依据"));
    }
    link.insert("text", text);
    link.insert("level", "micro_facies");
    link.insert("category_path", FaciesHierarchy::path(category).join(" / "));
    link.insert("category_key", FaciesHierarchy::key(category, "micro_facies"));
    paleo::evidence::Revision next;
    if (!paleo::evidence::revise(records, interpretation, current, "link", link,
        localOperator(), auditReason, interpretation.value("revision", 0).toULongLong(), &next, error)) return false;
    records = next.records; interpretation = next.interpretation;
  }
  return paleo::qgis::writeSingleEvidenceRevision(m_layers, id, fid, records, interpretation);
}

MappingEditingVersionService::WorkingLayerState
MappingWorkbench::editingVersionLayerState(const QString &id) const {
  MappingEditingVersionService::WorkingLayerState state;
  paleo::qgis::readEditingVersionLayerState(m_layers, id, &state.editable, &state.modified, &state.observerUnpublished);
  return state;
}

bool MappingWorkbench::hasUnpublishedEdits(const QString &id) const {
  return m_editingVersionService->hasUnpublishedEdits(id);
}

bool MappingWorkbench::hasUnpublishedChanges(const QString &id) const {
  return m_editingVersionService->hasUnpublishedChanges(id);
}

bool MappingWorkbench::captureExplanationSnapshot(
    const QString &horizon, const QString &layerId, const QString &featureUid,
    const QString &kind, int beforeCode, const QStringList &referenceVersionIds,
    bool applyToEditBasis, MappingExplanationRequest *out, QString *error,
    const QHash<QString, QVariantMap> *formationByWell) const {
  if (!out)
    return reject(error, tr("缺少解释请求输出目标"));
  MappingExplanationRequest req;
  req.projectDir = m_dir;
  req.horizon = horizon;
  req.unitDisplayName = m_analysisUnit.isValid() && !m_analysisUnit.displayName.isEmpty()
                            ? m_analysisUnit.displayName
                            : horizon;
  req.layerId = layerId;
  req.operationKind = kind;
  req.beforeFaciesCode = beforeCode;
  req.referenceVersionIds = referenceVersionIds;
  req.applyToEditBasis = applyToEditBasis;
  if (m_catalog) {
    QSet<QString> seen;
    for (const auto &vid : referenceVersionIds) {
      if (vid.isEmpty() || seen.contains(vid))
        continue;
      seen.insert(vid);
      const auto version = m_catalog->versionById(vid);
      if (version.id.isEmpty())
        continue;
      const auto title = version.extra.value(QStringLiteral("title"),
          m_catalog->assetById(version.assetId).displayName).toString();
      if (!title.isEmpty())
        req.referenceTitles << tr("%1 v%2").arg(title).arg(version.versionNumber);
    }
  }
  if (!layerId.isEmpty()) {
    const auto version = versionForLayer(layerId);
    req.versionId = version.id;
    const auto schema = layerFaciesSchema(version);
    if (beforeCode != 0)
      req.beforeFaciesPath = FaciesHierarchy::path(FaciesCatalog::find(schema, beforeCode)).join(QStringLiteral(" / "));
    QStringList sources;
    for (const auto &input : version.extra.value(QStringLiteral("evidence")).toMap().value(QStringLiteral("inputs")).toList()) {
      const auto name = input.toMap().value(QStringLiteral("name")).toString().trimmed();
      if (!name.isEmpty() && !sources.contains(name))
        sources << name;
      if (sources.size() >= 4)
        break;
    }
    if (!sources.isEmpty())
      req.attributionSummary = sources.join(QStringLiteral("、"));
    qint64 featureCount = 0;
    bool featureFound = false;
    paleo::qgis::EvidenceFeatureSnapshot snap;
    if (paleo::qgis::captureExplanationFeatureSnapshot(
            m_layers, layerId, featureUid, &featureCount, &featureFound, &snap)) {
      req.featureCount = featureCount;
      if (!featureUid.isEmpty()) {
        if (!featureFound)
          return reject(error, tr("目标图斑已不存在"));
        req.featureUid = featureUid;
        req.geometryHash = snap.geometryHash;
        req.faciesCode = snap.faciesCode;
        req.faciesPath = FaciesHierarchy::path(FaciesCatalog::find(schema, req.faciesCode)).join(QStringLiteral(" / "));
        if (snap.hasGeometry) {
          if (snap.isMeterCrs)
            req.areaSqm = snap.areaSqm;
          if (snap.acceptsLocalGrid && m_catalog) {
            QHash<QString, QVariantMap> localFormations;
            const QHash<QString, QVariantMap> *formations = formationByWell;
            if (!formations) {
              for (const auto &value : WellAttributeStore::rows(
                       m_dir, m_layers, WellAttributeStore::Table::Formations, {}, horizon)) {
                const auto row = value.toMap();
                localFormations.insert(row.value(QStringLiteral("well_id")).toString(), row);
              }
              formations = &localFormations;
            }
            QList<paleo::qgis::WellSurfacePoint> wellPts;
            for (const auto &entity : m_catalog->entities(QStringLiteral("well"))) {
              if (!entity.hasSurface) continue;
              wellPts.push_back({entity.id, entity.name, entity.surfaceX, entity.surfaceY});
            }
            for (const auto &value : paleo::qgis::filterWellsInsidePolygonWkb(snap.geometryWkb, wellPts, 12, nullptr)) {
              const auto hit = value.toMap();
              QVariantMap wellRow{{QStringLiteral("well_name"), hit.value(QStringLiteral("well_name"))}};
              const auto formation = formations->value(hit.value(QStringLiteral("entity_id")).toString());
              if (!formation.isEmpty() && !formation.value(QStringLiteral("facies_code")).isNull()) {
                wellRow.insert(QStringLiteral("formation_facies_code"), formation.value(QStringLiteral("facies_code")));
                wellRow.insert(QStringLiteral("formation_dominant"), formation.value(QStringLiteral("dominant_facies")));
              }
              req.wellsInFeature << wellRow;
            }
          }
        }
      }
    }
  }
  *out = std::move(req);
  return true;
}

bool MappingWorkbench::explanationTargetMatches(const MappingExplanationResult &result) const {
  if (result.layerId.isEmpty())
    return true;
  if (!m_layers || declaration(result.layerId).horizon != result.horizon)
    return false;
  if (result.featureUid.isEmpty())
    return true;
  return paleo::qgis::explanationFeatureMatches(
      m_layers, result.layerId, result.featureUid, result.geometryHash, result.faciesCode);
}

void MappingWorkbench::materializePendingExplanations(QObject *layer, const QString &layerId) {
  if (!layer || !layerId.startsWith(QLatin1String("draft.")))
    return;
  const auto entries = loadDraftExplanations(layerId);
  if (entries.isEmpty())
    return;
  const auto version = versionForLayer(layerId);
  const auto horizon = declaration(layerId).horizon;
  const auto schema = layerFaciesSchema(version);
  const QStringList pendingUids = paleo::qgis::materializePendingExplanationsOnLayer(
      layer, entries, horizon, version.id, version.assetId, version.extra.value("facies"),
      schema, localOperator(),
      [](bool ai, const QString &model) {
        return ai && !model.isEmpty()
                   ? tr("AI 后台自动解释（%1 · 待复核）").arg(model)
                   : ai ? tr("AI 后台自动解释（待复核）")
                        : tr("后台自动摘要（待复核）");
      },
      tr("后台自动生成编图解释草稿"));
  // #1090：提交成功前不把 sidecar 标为 materialized，避免回滚后解释静默丢失。
  m_pendingMaterializedUids.insert(layerId, pendingUids);
}

void MappingWorkbench::confirmMaterializedExplanations(const QString &layerId) {
  const QStringList uids = m_pendingMaterializedUids.take(layerId);
  if (uids.isEmpty())
    return;
  loadDraftExplanations(layerId);
  auto &entries = m_generatedExplanations[layerId];
  QHash<QString, QVariantMap> previous;
  for (const QString &uid : uids) {
    if (!entries.contains(uid))
      continue;
    auto generated = entries.value(uid);
    if (generated.value(QStringLiteral("materialized")).toBool())
      continue;
    previous.insert(uid, generated);
    generated.insert(QStringLiteral("materialized"), true);
    entries.insert(uid, generated);
  }
  if (previous.isEmpty())
    return;
  QString writeError;
  if (!saveDraftExplanations(layerId, &writeError)) {
    for (auto it = previous.cbegin(); it != previous.cend(); ++it)
      entries.insert(it.key(), it.value());
    emit errorOccurred(writeError.isEmpty() ? tr("自动解释草稿未能写入") : writeError);
  }
}

void MappingWorkbench::abortPendingMaterializedExplanations(const QString &layerId) {
  m_pendingMaterializedUids.remove(layerId);
}
