// 层：功能
// 编辑副本与资产生命周期：copyForEditing/saveEditingVersion/removalProducts/removeProduct/snapshotConstraints/importConstraints/importBoundaryLayer。
// 从 mappingworkbench.cpp 析出——行为守恒平移（goal/core-deepening A-R2）：
// 函数体逐字未动，仅按子域归位到独立 TU。
#include "mappingworkbench.h"
#include "mapediteventhistory.h"
#include "workflows_internal.h"
#include "../algorithms/faciesmapping/formationdominance.h"
#include "../catalog/purgelease.h"
#include "../domain/faciescatalog.h"
#include "../domain/facieshierarchy.h"
#include "../domain/faciestaxonomy.h"
#include "../domain/mappinghorizons.h"
#include "../domain/singlefactorrequest.h"
#include "../io/constraintstore.h"
#include "../io/lasparser.h"
#include "../qgis/facieshierarchyrenderer.h"
#include "../qgis/faciespartitioneditor.h"
#include "../qgis/faciespartitionstate.h"
#include "../qgis/factorstylewriter.h"
#include "../qgis/layervocabulary.h"
#include "../qgis/mappingartifactwriter.h"
#include "../qgis/qgisdeferreddelete.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgisprocessingservice.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/qgisstyleservice.h"
#include "../qgis/wellattributestore.h"
#include "../services/futuretask.h"
#include "../services/jobrunner.h"
#include "../services/paleotaskservice.h"
#include "assetops.h"
#include "constraintimport.h"
#include "derivedassets.h"
#include "evidencerecord.h"
#include "../domain/interpretationevidence.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include "../qgis/mappingfeatureidentity.h"
#include "services/projectdata.h"
#include "services/seismichorizoncluster.h"
#include "wellpredictionservice.h"
#include "workflows.h"
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QSet>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSaveFile>
#include <QScopedValueRollback>
#include <QSet>
#include <QSignalBlocker>
#include <qgsvectorfilewriter.h>
#include <QTemporaryDir>
#include <QUuid>
#include <QtConcurrent>
#include <algorithm>
#include <cmath>
#include <gdal.h>
#include <limits>
#include <qgscoordinatereferencesystem.h>
#include <qgseditorwidgetsetup.h>
#include <qgsgeometry.h>
#include <qgsmaplayer.h>
#include <qgsproject.h>
#include <qgsrasterlayer.h>
#include <qgsunittypes.h>
#include <qgsvectorlayer.h>

namespace {
void fail(QString *error, const QString &text) {
  if (error)
    *error = text;
}
QString uid() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }
QString filePath(const QString &source) { return source.section('|', 0, 0); }
// 导入坐标门（P0-1 pr457-closure 的有意分叉，与画布写入门的契约不同）：
// 画布绘制（toStoreWkt）只认「同一 CRS」或有显式坐标操作——交互几何来源
// CRS 可证。批量导入是用户显式断言「该文件坐标就在本工程局部网格」的动作：
// 米制工程 CRS（LOCAL_CS/ENGCRS）照收（#457 既有工作流，测试固化），但断言
// 必须留痕——来源 CRS 与工程网格不同一时，导入 provenance 记
// crs_verified=false + crs_source（坐标仅按用户断言推测，非核实）。
// 带基准的投影/地理 CRS 仍拒绝（那种文件应该配准/投影，不该猜）。
bool isLocalGridCrs(const QgsCoordinateReferenceSystem &c) {
  return c.isValid() && !c.isGeographic() &&
         c.mapUnits() == Qgis::DistanceUnit::Meters &&
         c.type() == Qgis::CrsType::Engineering;
}
bool isProjectLocalGridCrs(const QgsCoordinateReferenceSystem &c) {
  const auto local = QgsCoordinateReferenceSystem::fromWkt(
      DataCatalog::localGridCrsWkt());
  return c == local || (c.isValid() && local.isValid() && c.toWkt() == local.toWkt());
}
bool acceptsLocalGrid(const QgsCoordinateReferenceSystem &c) {
  return isProjectLocalGridCrs(c) || isLocalGridCrs(c);
}
// 导入 provenance：坐标含义是「已核实」（文件 CRS 与工程网格同一）还是
// 「用户断言推测」（外来米制工程 CRS）。req：历史/外来坐标不得静默当作已核实。
QVariantMap importCrsProvenance(const QgsCoordinateReferenceSystem &crs) {
  QVariantMap meta;
  meta.insert(QStringLiteral("crs_source"),
              crs.isValid() ? crs.userFriendlyIdentifier() : QString());
  meta.insert(QStringLiteral("crs_verified"), isProjectLocalGridCrs(crs));
  if (!isProjectLocalGridCrs(crs))
    meta.insert(QStringLiteral("crs_note"),
                QStringLiteral("source CRS is not the project local grid; "
                               "coordinates stored as-is per explicit import"));
  return meta;
}
QVariantList wellAttributeUpdates(const QVariantList &points, const QVariantList &schema,
                                  const QString &horizon, bool predicted, const QString &method = {}, const QString &jobId = {}) {
  QVariantList updates;
  for (const auto &v : points) {
    const auto point = v.toMap();
    if (point.value("depth_mock").toBool()) continue; // 合成深度只供旧结果展示，不能维护真实井段。
    const auto intervals = QJsonDocument::fromJson(point.value("facies_intervals").toString().toUtf8()).toVariant().toList();
    for (const auto &value : intervals) {
      const auto interval = value.toMap();
      const auto code = interval.value("code");
      const auto name = FaciesCatalog::find(schema, code).value("name").toString();
      const auto hierarchy = FaciesCatalog::attributes(schema, code);
      QVariantMap row{{"well_id", point.value("id")}, {"horizon", horizon},
        {"top_md", interval.value("top")}, {"base_md", interval.value("bottom")},
        {"facies_code", code}, {"facies", hierarchy.value("facies_name")},
        {"sub_facies", hierarchy.value("subfacies")},
        {"micro_facies", hierarchy.value("microfacies")}, {"facies_pattern", QStringLiteral("")}};
      if (predicted) { row.insert("predicted_facies", name); row.insert("model", point.value("prediction_model", method)); row.insert("job_id", point.value("prediction_job_id", jobId)); }
      if (predicted && point.contains("prediction_status")) {
        row.insert("prediction_status", point.value("prediction_status"));
        row.insert("prediction_reason", point.value("prediction_reason"));
      }
      updates << row;
    }
  }
  return updates;
}
} // namespace

namespace {
// 相类固定随版本记录带入：图层上有固定属性（含显式清空 "{}"）以图层为准，
// 否则沿用来源版本记录，保证未经 styleLayer 的图层也不会丢失固定。
QString carriedPins(const QgsMapLayer *layer, const QVariantMap &sourceExtra) {
  const auto property = layer->customProperty(QStringLiteral("paleo/faciesPinnedLevels"));
  return FaciesHierarchy::encodePins(FaciesHierarchy::parsePins(
      property.isValid() ? property.toString() : sourceExtra.value(QStringLiteral("pinned_levels")).toString()));
}
} // namespace
QString MappingWorkbench::copyForEditing(const QString &id,
                                         const QStringList &references,
                                         QString *error, bool requireEvidence) {
  return copyForEditing(id, references, error, requireEvidence, nullptr);
}

QString MappingWorkbench::copyForEditing(const QString &id,
                                         const QStringList &references,
                                         QString *error, bool requireEvidence,
                                         CopyFeatureIdentity *identity) {
  // 输入快照、版本登记和工作副本都可能同步上图；整个编辑转换保留视图。
  QScopedValueRollback<bool> preserveView(m_preserveEditingView, true);
  auto d = declaration(id);
  if (!ready(d.horizon, error))
    return {};
  if (d.type != "vector") {
    fail(error, tr("请先将相栅格转为矢量面，再创建编辑副本"));
    return {};
  }
  auto *layer =
      qobject_cast<QgsVectorLayer *>(m_layers->instantiate(id, error));
  if (!layer)
    return {};
  if (layer->fields().indexOf("facies_code") < 0) {
    fail(error,
         tr("编辑底图需要 facies_code 相编码字段；请选择相面或预测相点"));
    return {};
  }
  // P5 W5：复制前按 provider 迭代顺序记录源要素（fid 序 + 已有 UID）——
  // 快照按同顺序写出，副本 fid 顺序与之对齐；不改来源、不猜几何。
  QVector<QPair<qint64, QString>> sourceOrder; // {source fid, source uid（可空）}
  if (identity) {
    identity->sourceLayerId = id;
    identity->copyFidBySourceUid.clear();
    identity->copyFidBySourceFid.clear();
    identity->ambiguousSourceUids.clear();
    QHash<QString, int> uidCounts;
    auto it = layer->getFeatures();
    QgsFeature f;
    while (it.nextFeature(f)) {
      sourceOrder.append({f.id(), MappingFeatureIdentity::uid(f)});
      if (!sourceOrder.last().second.isEmpty())
        ++uidCounts[sourceOrder.last().second];
    }
    for (auto uit = uidCounts.cbegin(); uit != uidCounts.cend(); ++uit)
      if (uit.value() > 1)
        identity->ambiguousSourceUids.append(uit.key());
  }
  QStringList parents;
  QVariantList referenceVersions;
  auto parent = ensureInputVersion(id, error);
  if (parent.isEmpty())
    return {};
  parents << parent;
  for (const auto &ref : references) {
    auto version = ensureInputVersion(ref, error);
    if (version.isEmpty())
      return {};
    parents << version;
    referenceVersions << QVariantMap{{"version_id", version}, {"role", "REFERENCES"}, {"tombstone", false}};
  }
  const auto source = m_catalog->versionById(parent);
  QVariantList schema;
  if (!FaciesTaxonomy::normalize(source.extra.value("facies", facies(d.horizon)).toList(), &schema, error)) return {};
  if (!FaciesHierarchyRenderer::validateTopology(layer, error)) return {};
  const auto polygonLayer = layer->geometryType() == Qgis::GeometryType::Polygon;
  // #541 子项 2：零要素相面（从零手绘的起点）没有覆盖范围可冻结——footprint
  // 留空、install() 不写冻结范围；非空图层的空结果仍是真失败（几何无效等）。
  const auto partitionFootprint = polygonLayer && layer->featureCount() != 0
      ? FaciesPartitionEditor::footprint(layer, error) : QString();
  if (polygonLayer && partitionFootprint.isEmpty() && layer->featureCount() != 0) return {};
  const auto draft = QStringLiteral("draft.%1").arg(uid());
  const auto relative =
      QStringLiteral("artifacts/working/%1/features.gpkg").arg(draft);
  const auto path = QDir(m_dir).filePath(relative);
  QDir().mkpath(QFileInfo(path).absolutePath());
  auto dropWorkingFiles = [&] {
    QDir(QFileInfo(path).absolutePath()).removeRecursively();
  };
  if (!MappingArtifactWriter::vectorSnapshot(layer, path, error)) {
    dropWorkingFiles();
    return {};
  }
  {
    QgsVectorLayer copy(path + "|layername=features", "copy", "ogr");
    if (!MappingFeatureIdentity::ensure(&copy, error)) { dropWorkingFiles(); return {}; }
    if (!MappingArtifactWriter::syncFaciesAttributes(
            &copy, schema,
            error)) {
      dropWorkingFiles();
      return {};
    }
    // P5 W5：副本侧同一次遍历建立映射——UID 命中优先（快照携带原 UID，ensure
    // 只补缺失/fork 重复）；无 UID 历史来源按快照写出顺序一一配对。顺序或
    // 数量对不上（provider 重排/并发改动）时对应项缺省，调用方明确拒绝。
    if (identity) {
      QVector<qint64> copyOrder;
      auto it = copy.getFeatures();
      QgsFeature f;
      while (it.nextFeature(f)) copyOrder.append(f.id());
      if (copyOrder.size() == sourceOrder.size())
        for (int i = 0; i < sourceOrder.size(); ++i)
          identity->copyFidBySourceFid.insert(sourceOrder[i].first, copyOrder[i]);
      for (const auto &entry : sourceOrder) {
        if (entry.second.isEmpty() ||
            identity->ambiguousSourceUids.contains(entry.second))
          continue;
        const auto found = MappingFeatureIdentity::find(&copy, entry.second);
        if (found.isValid())
          identity->copyFidBySourceUid.insert(entry.second, found.id());
      }
    }
  }
  // #540 子项 2：冻结覆盖范围走 sidecar 文件（与工作副本同目录，随
  // artifacts/working/<draft>/ 一并回收），extra 只留路径 + 可读摘要；不再把
  // GEOS/WKB base64 钉进 catalog 版本 extra。
  const auto footprintExtra = partitionFootprint.isEmpty()
      ? QVariantMap{}
      : FaciesPartitionState::saveFootprint(m_dir, relative, partitionFootprint, error);
  if (!partitionFootprint.isEmpty() && footprintExtra.isEmpty()) { dropWorkingFiles(); return {}; }
  QVariantMap extra{
      {"draft_id", draft},
      {"requires_edit_evidence", requireEvidence},
      {"computational_parent_versions", QStringList{parent}},
      {"interpretation_reference_versions", referenceVersions},
      {"working_path", relative},
      {"facies", schema},
      {"reference_layers", references},
      {"display_mode", displayMode(id)},
      {"pinned_levels", carriedPins(layer, source.extra)},
      {"hierarchy_model", "shared-polygon-partition-v1"},
      {"mock", source.extra.value("mock")},
      {"result_scope", layer->fields().indexOf("facies_intervals") >= 0 ? QStringLiteral("current_formation") : source.extra.value("result_scope").toString()},
      {"result_kind", layer->fields().indexOf("facies_intervals") >= 0 ? QStringLiteral("formation_prediction") : source.extra.value("result_kind").toString()},
      {"method", "manual-edit-copy"}};
  for (const auto *key : {"cluster_raster_version", "cluster_patches_version", "schema_version", "unitSelection"})
    if (source.extra.contains(key)) extra.insert(key, source.extra.value(key));
  for (auto it = footprintExtra.constBegin(); it != footprintExtra.constEnd(); ++it)
    extra.insert(it.key(), it.value());
  const auto editTitle = layer->fields().indexOf("facies_intervals") >= 0
                             ? tr("%1 测井预测相修订").arg(d.horizon)
                             : tr("%1 相图修订").arg(d.horizon);
  const auto snapshot =
      record(path, d.horizon, "edited_facies", editTitle, "vector", parents,
             extra, error, "|layername=features", draft);
  if (snapshot.isEmpty()) {
    dropWorkingFiles();
    return {};
  }
  d.layerId = draft;
  d.source = path + "|layername=features";
  d.title = editTitle + tr(" · 工作副本");
  d.group = "05_PaleoMap";
  if (!m_layers->declare(d, error)) {
    // #1096：声明失败必须撤回已登记版本和工作副本，口径与 createBlankMap 一致。
    const auto registered = versionForLayer(snapshot);
    m_layers->removeDeclaration(snapshot);
    if (m_catalog && !registered.assetId.isEmpty()) {
      QString dropError;
      m_catalog->removeAsset(registered.assetId, &dropError);
      const QString bytes = DataCatalog::resolvedVersionPath(m_dir, registered);
      if (!bytes.isEmpty()) {
        QFile::setPermissions(bytes, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
        QFile::remove(bytes);
      }
    }
    dropWorkingFiles();
    if (error && error->isEmpty())
      *error = tr("编辑副本已撤回：图层声明失败");
    return {};
  }
  emit productReady(d.horizon, draft);
  return draft;
}
QString MappingWorkbench::committedWorkingRevision(const QString &id) const {
  auto *live = qobject_cast<QgsVectorLayer *>(m_layers->layer(id));
  if (live && !live->isEditable()) return MappingFeatureIdentity::layerRevision(live);
  const auto source = live ? live->source() : declaration(id).source;
  QgsVectorLayer committed(source, id, QStringLiteral("ogr"));
  return committed.isValid() ? MappingFeatureIdentity::layerRevision(&committed) : QString();
}

bool MappingWorkbench::isWorkingLayerEditing(const QString &id) const {
  auto *layer = qobject_cast<QgsVectorLayer *>(m_layers->layer(id));
  return layer && layer->isEditable();
}

bool MappingWorkbench::registerEditingVersion(const QString &id, const QString &token, QString *error) {
  if (!id.startsWith("draft.")) {
    fail(error, tr("只有人工编辑副本可以保存编辑版本"));
    return false;
  }
  const auto d = declaration(id);
  if (!ready(d.horizon, error))
    return false;
  auto *layer =
      qobject_cast<QgsVectorLayer *>(m_layers->instantiate(id, error));
  if (!layer)
    return false;
  if (layer->isEditable()) {
    fail(error, tr("请先点击“保存编辑”提交当前编辑，再保存图件版本"));
    return false;
  }
  if (!MappingFeatureIdentity::ensure(layer, error)) return false;
  if (!FaciesHierarchyRenderer::validateTopology(layer, error))
    return false;
  const auto previous = versionForLayer(id);
  if (previous.id.isEmpty()) {
    fail(error, tr("找不到编辑副本的来源版本"));
    return false;
  }
  QVariantList schema;
  if (!FaciesTaxonomy::normalize(previous.extra.value("facies").toList(), &schema, error)) return false;
  // 画上与既有图件相同的相（全局相册定义完整、只是没进本图件历史版本相表）
  // 是正常编辑：并入相表随新版本发布，不拦保存。相册里也没有的编码仍按
  // 「未定义」拒绝（下面的 complete 校验兜底）。
  {
    QSet<int> known;
    for (const auto &entry : schema) known.insert(entry.toMap().value("code").toInt());
    auto painted = layer->getFeatures();
    QgsFeature paintedFeature;
    while (painted.nextFeature(paintedFeature)) {
      bool codeOk = false;
      const int code = paintedFeature.attribute("facies_code").toInt(&codeOk);
      if (!codeOk || known.contains(code)) continue;
      const auto leaf = FaciesCatalog::find(FaciesCatalog::defaults(), code);
      if (!FaciesTaxonomy::complete(leaf)) continue;
      schema << leaf;
      known.insert(code);
    }
  }
  auto features = layer->getFeatures();
  QgsFeature feature;
  while (features.nextFeature(feature)) {
    bool ok = false;
    const double code = feature.attribute("facies_code").toDouble(&ok);
    if ((!feature.attribute("facies_code").isNull() &&
         (!ok || !std::isfinite(code) || code < 1 || code > 32767 ||
          code != std::round(code) ||
          !FaciesTaxonomy::complete(FaciesCatalog::find(schema, int(code))))) ||
        feature.geometry().isEmpty() || !feature.geometry().isGeosValid()) {
      fail(error, tr("工作副本含空几何、无效几何或非法、未定义的微相编码。请修正属性 / "
                     "几何后再保存图件版本；历史版本未改变。"));
      return false;
    }
  }
  auto *observer = MappingFeatureIdentity::Observer::of(layer);
  const auto spatialChanges = observer ? observer->changes() : QVariantList{};
  if (!MappingArtifactWriter::syncFaciesAttributes(
          layer, schema, error))
    return false;
  auto extra = previous.extra;
  // #540 子项 2：冻结覆盖范围不再进 extra。此前存的旧字段 partition_footprint_wkb
  // 在保存时迁到 sidecar（覆盖范围已被 validate 钉住，重算等价）；两者皆无的
  // 旧副本按当前覆盖范围补一份。读取侧见 FaciesPartitionState::loadFootprint。
  if (layer->geometryType() == Qgis::GeometryType::Polygon && layer->featureCount() != 0 &&
      extra.value(QString::fromLatin1(FaciesPartitionState::kFootprintPathKey)).toString().isEmpty()) {
    const auto legacy = extra.value(QString::fromLatin1(FaciesPartitionState::kLegacyFootprintWkbKey)).toString();
    const auto footprint = legacy.isEmpty() ? FaciesPartitionEditor::footprint(layer, error) : legacy;
    if (footprint.isEmpty()) return false;
    const auto entries = FaciesPartitionState::saveFootprint(
        m_dir, extra.value(QStringLiteral("working_path")).toString(), footprint, error);
    if (entries.isEmpty()) return false;
    for (auto it = entries.constBegin(); it != entries.constEnd(); ++it)
      extra.insert(it.key(), it.value());
    extra.remove(QString::fromLatin1(FaciesPartitionState::kLegacyFootprintWkbKey));
  }
  extra.remove(QStringLiteral("evidence")); // rebuild this generation; historical versions stay frozen
  extra.insert("facies", schema);
  extra.insert("method", "manual-edit-save");
  extra.insert("display_mode", displayMode(id));
  // 相类固定随版本记录（catalog extra）带入新版本；存储仍以图层属性为准。
  extra.insert("pinned_levels", carriedPins(layer, previous.extra));
  extra.insert("hierarchy_model", "shared-polygon-partition-v1");
  QStringList evidenceParents{previous.id};
  QSet<QString> parentIds{previous.id}, referenceKeys;
  QVariantList referenceVersions;
  const auto rememberReference = [&](const QString &source, const QVariant &roleValue, bool tombstone) {
    if (!parentIds.contains(source)) { parentIds.insert(source); evidenceParents << source; }
    const QString role = roleValue.toString();
    const QString key = source + QChar(0x1f) + role + QChar(0x1f) + QString::number(tombstone);
    if (!referenceKeys.contains(key)) {
      referenceKeys.insert(key);
      referenceVersions << QVariantMap{{"version_id", source}, {"role", role}, {"tombstone", tombstone}};
    }
  };
  QHash<QString, int> qualityCounts;
  QHash<QString, int> stateCounts;
  qint64 evidenceCount = 0;
  auto drafts = loadDraftExplanations(id);
  const auto draftsAtLoad = drafts;
  const auto archivedDrafts = previous.extra.value("auto_explanations").toMap();
  for (auto it = drafts.begin(); it != drafts.end(); ++it)
    if (it->value("pending_adoption").toBool()) it.value() = archivedDrafts.value(it.key()).toMap();
  QVariantMap currentDrafts;
  if (!drafts.value(QStringLiteral("__map__")).isEmpty())
    currentDrafts.insert(QStringLiteral("__map__"), drafts.value(QStringLiteral("__map__")));
  auto evidenceFeatures = layer->getFeatures(); QgsFeature evidenceFeature;
  while (evidenceFeatures.nextFeature(evidenceFeature)) {
    const auto uid = MappingFeatureIdentity::uid(evidenceFeature);
    QVariantList records; QVariantMap interpretation;
    if (layer->fields().indexOf("facies_evidence") >= 0 &&
        !paleo::evidence::decodeRecords(evidenceFeature.attribute("facies_evidence").toString(), &records, error)) return false;
    if (layer->fields().indexOf("paleo_interpretation") >= 0 &&
        !paleo::evidence::decodeInterpretation(evidenceFeature.attribute("paleo_interpretation").toString(), &interpretation, error)) return false;
    if (!interpretation.isEmpty() &&
        (interpretation.value("feature_uid").toString() != uid ||
         interpretation.value("horizon").toString() != d.horizon)) {
      fail(error, tr("解释身份或层位与当前图斑不一致，请先复核")); return false;
    }
    ++stateCounts[interpretation.value("status", "Proposed").toString()];
    const QVariantMap target{{"feature_uid", uid},
                            {"horizon", d.horizon},
                            {"geometry_hash", MappingFeatureIdentity::geometryFingerprint(evidenceFeature)}};
    const auto draft = drafts.constFind(uid);
    if (draft != drafts.cend() && draft->value("geometry_hash") == target.value("geometry_hash") &&
        draft->value("facies_code").toInt() == evidenceFeature.attribute("facies_code").toInt())
      currentDrafts.insert(uid, *draft);
    for (const auto &finding : paleo::evidence::check(records, interpretation, target)) {
      const auto severity = finding.toMap().value("severity").toString();
      ++qualityCounts[severity];
      if (severity == "Blocking") {
        fail(error, finding.toMap().value("message").toString()); return false;
      }
    }
    evidenceCount += records.size();
    for (const auto &entry : records) {
      const auto row = entry.toMap();
      const auto source = row.value("source_version").toString();
      if (source.isEmpty()) continue;
      if (m_catalog->versionById(source).id.isEmpty()) {
        fail(error, tr("证据引用的来源版本缺失：%1").arg(source)); return false;
      }
      rememberReference(source, row.value("role", "REFERENCES"),
                        row.value("unlinked", row.value("tombstone", false)).toBool());
    }
  }
  QVariantList spatialEvents;
  if (observer) {
    const auto operation = uid();
    const QString actor = localOperator();
    for (const auto &change : spatialChanges) {
      auto event = change.toMap();
      QVariantList previousEvidence;
      if (!paleo::evidence::decodeRecords(event.value("before_evidence").toString(), &previousEvidence, error)) return false;
      for (const auto &entry : previousEvidence) {
        const auto row = entry.toMap(); const auto source = row.value("source_version").toString();
        if (source.isEmpty()) continue;
        if (m_catalog->versionById(source).id.isEmpty()) {
          fail(error, tr("已编辑或删除图斑的历史来源版本缺失：%1").arg(source)); return false;
        }
        rememberReference(source, row.value("role", "REFERENCES"), event.value("deleted", false).toBool());
      }
      if (event.contains("before_interpretation")) {
        QVariantMap beforeInterpretation;
        const auto serialized = event.value("before_interpretation");
        if (serialized.typeId() == QMetaType::QVariantMap) {
          beforeInterpretation = serialized.toMap();
          if (!paleo::evidence::validateInterpretation(beforeInterpretation, error)) return false;
        } else if (!paleo::evidence::decodeInterpretation(serialized.toString(), &beforeInterpretation, error)) return false;
        // A removed/merged feature can hold newer unsaved audit records than its
        // last version. Preserve all referenced sources from that captured journal.
        QVector<QVariant> pending{beforeInterpretation};
        int visited = 0;
        while (!pending.isEmpty()) {
          if (++visited > 100000) {
            fail(error, tr("历史解释引用超过安全读取范围，请先整理并保存独立版本")); return false;
          }
          const auto value = pending.takeLast();
          if (value.typeId() == QMetaType::QVariantMap) {
            const auto object = value.toMap();
            const auto source = object.value("source_version").toString();
            if (!source.isEmpty()) {
              if (m_catalog->versionById(source).id.isEmpty()) {
                fail(error, tr("已删除图斑解释历史的来源版本缺失：%1").arg(source)); return false;
              }
              rememberReference(source, object.value("role", "REFERENCES"), true);
            }
            for (auto it = object.cbegin(); it != object.cend(); ++it)
              if (it.value().typeId() == QMetaType::QVariantMap || it.value().typeId() == QMetaType::QVariantList)
                pending << it.value();
          } else if (value.typeId() == QMetaType::QVariantList) {
            for (const auto &item : value.toList()) pending << item;
          }
        }
      }
      event.insert("event_id", uid()); event.insert("operation_id", operation);
      event.insert("actor_id", actor); event.insert("reason", tr("保存原生地图几何编辑；空间关联需重新复核"));
      event.insert("timestamp", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
      event.insert("target_object_id", event.value("before_uid").toString().isEmpty()
                       ? event.value("after_uid") : event.value("before_uid"));
      event.insert("target_object_type", "MapFeature");
      event.insert("action", event.value("deleted").toBool() ? "delete_geometry" : "revise_geometry");
      event.insert("before_version_id", previous.id);
      event.insert("before_revision", previous.versionNumber);
      spatialEvents << event;
    }
  }
  extra.insert("spatial_edit_events", spatialEvents);
  extra.insert("spatial_edit_history", paleo::mapedit::spatialEditHistoryLink(previous));
  extra.insert("computational_parent_versions", QStringList{previous.id});
  extra.insert("interpretation_reference_versions", referenceVersions);
  QVariantMap states, severities;
  for (auto it = stateCounts.cbegin(); it != stateCounts.cend(); ++it) states.insert(it.key(), it.value());
  for (auto it = qualityCounts.cbegin(); it != qualityCounts.cend(); ++it) severities.insert(it.key(), it.value());
  extra.insert("feature_summary", QVariantMap{{"feature_count", layer->featureCount()},
                                              {"evidence_count", evidenceCount}, {"statuses", states},
                                              {"quality_counts", severities}});
  extra.remove(QStringLiteral("auto_explanations"));
  if (!currentDrafts.isEmpty())
    extra.insert(QStringLiteral("auto_explanations"), currentDrafts);
  // #1095：版本 extra 只保留仍与当前图斑匹配的草稿。内存/sidecar 只删
  // 收集时已确认过期的键；保存过程中新到达的后台解释（保存后才完成的 AI）
  // 必须保留，不能按收集开始时的快照误删。
  QSet<QString> staleDraftKeys;
  for (auto it = draftsAtLoad.cbegin(); it != draftsAtLoad.cend(); ++it) {
    if (currentDrafts.contains(it.key()))
      continue;
    // pending_adoption 草稿会在上方被换成已归档副本（可能为空）——那只影响
    // 写入版本 extra，不能据此删掉尚未采纳的内存/sidecar 解释。
    if (it->value("pending_adoption").toBool())
      continue;
    staleDraftKeys.insert(it.key());
  }
  if (!staleDraftKeys.isEmpty() && m_generatedExplanations.contains(id)) {
    auto &stored = m_generatedExplanations[id];
    for (auto it = stored.begin(); it != stored.end(); ) {
      if (staleDraftKeys.contains(it.key()))
        it = stored.erase(it);
      else
        ++it;
    }
    if (stored.isEmpty())
      m_generatedExplanations.remove(id);
    saveDraftExplanations(id, nullptr);
  }
  extra.insert("feature_identity", QStringLiteral("paleo_feature_uid"));
  const auto revision = MappingFeatureIdentity::layerRevision(layer);
  if (!revision.isEmpty() && previous.extra.value("edit_revision").toString() == revision &&
      previous.extra.value("auto_explanations").toMap() == currentDrafts &&
      previous.extra.value("pinned_levels") == extra.value("pinned_levels") &&
      previous.extra.value("display_mode") == extra.value("display_mode")) {
    if (observer) observer->acknowledge();
    return true;
  }
  extra.insert("edit_revision", revision);
  extra.insert("edit_save_token", token);
  extra.insert("sync_well_attributes", layer->fields().indexOf("facies_intervals") >= 0);
  const auto snapshotPath = m_dir + "/artifacts/staging/" + uid() + ".gpkg";
  if (!QDir().mkpath(QFileInfo(snapshotPath).absolutePath())) {
    fail(error, tr("无法创建编图版本暂存目录")); return false;
  }
  if (!MappingArtifactWriter::vectorSnapshot(layer, snapshotPath, error))
    return false;
  // record() 同步发 productReady → 重新上图；用户正看着这张图，保持尺度。
  suppressNextProductZoom();
  const auto output =
      record(snapshotPath, d.horizon, "edited_facies",
             previous.extra.value("title").toString(), "vector",
             evidenceParents, extra, error, "|layername=features", id);
  if (output.isEmpty())
    clearSuppressedProductZoom(); // 未发 productReady，别让标记殃及下次显示。
  if (!output.isEmpty()) {
    // #465：本批 spatial_edit_events 已随不可变版本 output 入档；重试时
    // versionForLayer(id) 返回的正是 output，事件经 previous.extra 继承。
    // 若推迟到井属性合并成功后才 acknowledge，合并失败→重试会把同一批观察
    // 记录再追加一遍（新 event_id，无法判重）。故版本登记成功即确认。
    if (observer) observer->acknowledge();
    styleLayer(id);
  }
  return !output.isEmpty();
}

bool MappingWorkbench::syncSavedWellAttributes(const CatalogVersion &version, QString *error) {
  if (!version.extra.value("sync_well_attributes").toBool()) return true;
  for (const auto &id : {WellAttributeStore::intervalLayerId(), WellAttributeStore::formationLayerId()}) {
    auto *attributes = qobject_cast<QgsVectorLayer *>(m_layers->layer(id));
    if (attributes && attributes->isEditable()) {
      fail(error, tr("测井属性表正在编辑，请先保存或放弃编辑"));
      return false;
    }
  }
  const auto path = DataCatalog::resolvedVersionPath(m_dir, version);
  QgsVectorLayer layer(path + QStringLiteral("|layername=features"), version.id, QStringLiteral("ogr"));
  if (!layer.isValid() || layer.fields().indexOf("facies_intervals") < 0) {
    fail(error, tr("无法读取已登记版本的测井属性快照"));
    return false;
  }
  QVariantList points;
  auto it = layer.getFeatures(); QgsFeature feature;
  while (it.nextFeature(feature)) {
    QVariantMap point;
    for (const auto &field : {"id", "facies_intervals", "depth_mock", "formation_intervals"})
      if (layer.fields().indexOf(field) >= 0) point.insert(field, feature.attribute(field));
    points << point;
  }
  const auto schema = version.extra.value("facies").toList();
  return WellAttributeStore::mergeIntervals(m_catalog, m_dir, m_layers,
             wellAttributeUpdates(points, schema, version.extra.value("horizon").toString(), false), error) &&
         WellAttributeStore::mergeFormations(m_catalog, m_dir, m_layers,
             wellFormationUpdates(points, schema, false), error);
}
QVariantList MappingWorkbench::removalProducts(const QString &layerId, QString *error) const {
  if (!layerId.startsWith("product.") && !layerId.startsWith("draft.")) {
    fail(error, tr("只有生成的图件与编辑副本可在此删除"));
    return {};
  }
  if (!m_catalog || m_catalog->refusesWrites() || !m_layers) {
    fail(error, tr("请先打开可写工程"));
    return {};
  }
  const auto target = versionForLayer(layerId);
  if (target.assetId.isEmpty()) {
    QVector<LayerDeclaration> declarations;
    if (!m_layers->tryDeclared(&declarations, error)) return {};
    const auto found = std::find_if(declarations.cbegin(), declarations.cend(),
        [&layerId](const auto &d) { return d.layerId == layerId; });
    if (found == declarations.cend()) {
      fail(error, tr("所选图件已不存在，请刷新图件列表"));
      return {};
    }
    // A stale declaration has no catalogue ownership proof. Remove its
    // project reference only; never infer ownership from a filename/path.
    return {QVariantMap{{"layer_id", layerId}, {"title", found->title.isEmpty() ? layerId : found->title},
        {"source", found->source}, {"versions", 0}, {"declaration_only", true}}};
  }
  // 一次建反向谱系，按资产广度遍历；每条版本边只处理一次。
  QHash<QString, QVector<CatalogVersion>> childrenByAsset;
  for (const auto &child : m_catalog->versions()) {
    QSet<QString> parents;
    for (const auto &parent : child.parentVersionIds) {
      const auto asset = m_catalog->versionById(parent).assetId;
      if (!asset.isEmpty()) parents.insert(asset);
    }
    for (const auto &asset : parents) childrenByAsset[asset] << child;
  }
  QStringList assets{target.assetId};
  QSet<QString> selected{target.assetId};
  for (qsizetype i = 0; i < assets.size(); ++i)
    for (const auto &child : childrenByAsset.value(assets[i])) {
      if (selected.contains(child.assetId)) continue;
      if (!child.extra.value("mapping_product").toBool()) {
        fail(error, tr("图件被数据管理中的「%1」引用，请先处理该派生资产")
                        .arg(m_catalog->assetById(child.assetId).displayName));
        return {};
      }
      selected.insert(child.assetId);
      assets << child.assetId;
    }
  QVariantList products;
  for (const auto &asset : assets) {
    const auto version = m_catalog->currentVersion(asset);
    products << QVariantMap{{"asset_id", asset},
      {"title", version.extra.value("title", m_catalog->assetById(asset).displayName)},
      {"versions", m_catalog->versionsForAsset(asset).size()}};
  }
  return products;
}
bool MappingWorkbench::removeProduct(const QString &layerId, QString *error, bool includeDerived) {
  if (m_catalog && CatalogPurgeLease::isHeld(m_catalog->catalogPath())) {
    fail(error, tr("受管文件正在清理，请完成后再删除图件"));
    return false;
  }
  const auto products = removalProducts(layerId, error);
  if (products.isEmpty()) return false;
  if (products.first().toMap().value("declaration_only").toBool()) {
    if (!m_layers->removeDeclaration(layerId, error)) return false;
    paleo::qgis::releaseDeferredLayerHandles();
    if (m_project && !m_project->projectPath().isEmpty() && !m_project->writeProject())
      emit errorOccurred(tr("图件已移除，但工程视图保存失败：%1")
                             .arg(m_project->lastErrors().join("；")));
    return true;
  }
  if (products.size() > 1 && !includeDerived) {
    fail(error, tr("下游图件「%1」以它为来源，请确认同时删除关联派生图件")
                    .arg(products[1].toMap().value("title").toString()));
    return false;
  }
  QStringList assetIds, workingPaths;
  for (const auto &product : products) {
    const auto assetId = product.toMap().value("asset_id").toString();
    assetIds << assetId;
    for (const auto &version : m_catalog->versionsForAsset(assetId)) {
      const auto working = version.extra.value("working_path").toString();
      CatalogVersion check; check.path = working; check.managed = true;
      const auto resolved = DataCatalog::resolvedVersionPath(m_dir, check);
      if (!resolved.isEmpty() && QDir::cleanPath(resolved).startsWith(
              QDir(m_dir).absoluteFilePath("artifacts/working/")))
        workingPaths << QFileInfo(resolved).absolutePath();
    }
  }
  // 同资产的全部声明一并下架（同一资产多版本各自成行）。
  QVector<LayerDeclaration> declared;
  if (!m_layers->tryDeclared(&declared, error)) return false;
  QVector<LayerDeclaration> declarations;
  QStringList declIds;
  const QSet<QString> selectedAssets(assetIds.begin(), assetIds.end());
  for (const auto &d : declared)
    if (selectedAssets.contains(versionForLayer(d.layerId).assetId)) {
      declarations << d;
      declIds << d.layerId;
    }
  // 编辑中的实例不可销毁（removeDeclaration 自身也拦，前置校验让整组
  // 声明要么全下架要么不动）。
  const QSet<QString> selectedDeclarations(declIds.begin(), declIds.end());
  if (auto *project = m_project ? m_project->project() : nullptr)
    for (auto *layer : project->mapLayers())
      if (selectedDeclarations.contains(
              layer->customProperty("paleoLayerId").toString()))
        if (auto *vector = qobject_cast<QgsVectorLayer *>(layer);
            vector && vector->isEditable()) {
          fail(error, tr("请先保存或取消该图层的编辑，再删除图件"));
          return false;
        }
  // 先下架声明、释放 provider，再原子删除整套资产；目录提交失败恢复
  // 声明，避免留下消失的列表项或下次打开又冒出的图件。
  const auto restoreDeclarations = [this, &declarations] {
    for (const auto &d : declarations) m_layers->declare(d);
    emit changed();
  };
  if (!m_layers->removeDeclarations(declIds, error)) return false;
  // #499：层实例经 deleteLater 下架——主线程落地 DeferredDelete 前 OGR 句
  // 柄仍打开，紧随其后的（同步 catalog 清理 + 后台线程）文件删除在 Windows
  // 上会竞态失败。先确定性销毁层实例，再进入任何文件删除路径。
  paleo::qgis::releaseDeferredLayerHandles();
  const auto outcome = paleo::assetops::purgeAssets(m_catalog, m_dir, assetIds, true, true);
  if (outcome.purgedAssetIds.size() != assetIds.size()) {
    restoreDeclarations();
    fail(error, outcome.failedAssets.isEmpty() ? tr("图件删除失败") : outcome.failedAssets.constFirst());
    return false;
  }
  // 主线程只提交目录并释放 QGIS provider。物理清理使用值快照，后台不访问活 catalog。
  if (layerId.startsWith("draft."))
    workingPaths << QDir(m_dir).filePath(QStringLiteral("artifacts/working/") + layerId);
  workingPaths.removeDuplicates();
  const auto projectDir = m_dir;
  const auto retained = m_catalog->versions();
  const auto lease = CatalogPurgeLease::acquire(m_catalog->catalogPath());
  if (!lease) {
    emit errorOccurred(tr("图件记录已删除，后台文件清理未启动，请检查残留文件"));
  } else {
    auto *cleanup = new QFutureWatcher<paleo::assetops::PurgeOutcome>(this);
    connect(cleanup, &QFutureWatcher<paleo::assetops::PurgeOutcome>::finished, this,
        [this, cleanup, projectDir] {
          const auto result = cleanup->result();
          cleanup->deleteLater();
          if (!result.leftoverFiles.isEmpty()) {
            const auto message = tr("图件记录已删除，以下受管文件未能移除：%1").arg(result.leftoverFiles.join("；"));
            if (m_dir == projectDir) emit errorOccurred(message);
            else qWarning("%s", qPrintable(message));
          }
        });
    const auto future = QtConcurrent::run(
        paleo::tasks::pool(m_taskSvc),
        [projectDir, paths = outcome.pendingFiles, retained, workingPaths,
         lease] {
          auto result =
              paleo::assetops::purgeManagedFiles(projectDir, paths, retained);
          for (const auto &working : workingPaths)
            if (QDir(working).exists() && !QDir(working).removeRecursively())
              result.leftoverFiles << working;
          return result;
        });
    paleo::tasks::track(
        m_taskSvc, cleanup, future, tr("回收已删除图件的文件"), false,
        [future] {
          return future.result().leftoverFiles.isEmpty()
                     ? QString()
                     : QStringLiteral("部分图件文件未能回收");
        },
        false);
    cleanup->setFuture(future);
  }
  emit changed();
  if (m_project && !m_project->projectPath().isEmpty() &&
      !m_project->writeProject())
    emit errorOccurred(tr("图件已删除，但工程视图保存失败：%1")
                           .arg(m_project->lastErrors().join("；")));
  return true;
}
namespace {
QString constraintRowsHash(const QVector<QVariantMap> &rows) {
  QStringList lines;
  for (const QVariantMap &row : rows) {
    const auto params = row.value(QStringLiteral("params"));
    const QString paramText = params.metaType().id() == QMetaType::QVariantMap
        ? QString::fromUtf8(QJsonDocument(QJsonObject::fromVariantMap(params.toMap()))
                                .toJson(QJsonDocument::Compact))
        : params.toString();
    lines << row.value(QStringLiteral("id")).toString() + QLatin1Char('\t') +
                 row.value(QStringLiteral("horizon")).toString() + QLatin1Char('\t') +
                 row.value(QStringLiteral("type")).toString() + QLatin1Char('\t') +
                 row.value(QStringLiteral("wkt")).toString() + QLatin1Char('\t') + paramText;
  }
  lines.sort();
  return QString::fromLatin1(
      QCryptographicHash::hash(lines.join(QLatin1Char('\n')).toUtf8(), QCryptographicHash::Sha256).toHex());
}
} // namespace

QString MappingWorkbench::snapshotConstraints(const QString &h,
                                              const QStringList &parents,
                                              QString *error) {
  if (!ready(h, error))
    return {};
  if (!m_constraints->saveConstraintEdits(h, error)) {
    return {};
  }
  auto *store = m_constraints->constraintStore();
  const auto liveRows = m_constraints->loadConstraints(h);
  if (!store || liveRows.isEmpty())
    return {};
  // 二轮 A3：层位名含 '|' 等无法安全进入 subset 的字符时如实失败——绝不
  // 静默退化为无过滤全表层（否则快照会把所有层位的约束一起带走）。
  QString subsetError;
  const QString subsetSuffix = paleo::workflow_detail::constraintHorizonSubsetSuffix(h, &subsetError);
  if (subsetSuffix.isEmpty()) {
    fail(error, subsetError);
    return {};
  }
  const QString liveHash = constraintRowsHash(liveRows);
  if (m_catalog) {
    const QString display = h + QStringLiteral("-constraint_snapshot");
    for (const auto &asset : m_catalog->assets()) {
      if (asset.type != QLatin1String("constraint_snapshot") || asset.displayName != display)
        continue;
      const auto current = m_catalog->currentVersion(asset.id);
      if (current.extra.value(QStringLiteral("content_hash")).toString() != liveHash)
        break;
      const auto path = DataCatalog::resolvedVersionPath(m_dir, current);
      if (path.isEmpty() || !QFile::exists(path))
        break;
      m_constraints->setConstraintSnapshotPath(h, path); // L-01：typed 通道
      return current.extra.value(QStringLiteral("layer_id"),
                                 QStringLiteral("product.%1").arg(current.id))
          .toString();
    }
  }
  QgsVectorLayer layer(store->gpkgPath() + "|layername=constraints" + subsetSuffix,
                       "constraints", "ogr");
  layer.setCrs(
      QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt()));
  QDir().mkpath(m_dir + "/artifacts/staging");
  const auto path = m_dir + "/artifacts/staging/" + uid() + ".gpkg";
  if (!MappingArtifactWriter::vectorSnapshot(&layer, path, error))
    return {};
  int auditEvents = 0;
  if (!store->copyAudit(path, h, error, &auditEvents)) {
    QFile::remove(path);
    return {};
  }
  QStringList upstream = parents;
  const auto old = m_constraints->constraintSnapshotPath(h); // L-01：typed 通道
  if (!old.isEmpty())
    upstream
        << DerivedAssetRegistrar(m_catalog, m_dir).parentVersionIdsFor({old});
  QVariantMap snapshotExtra{{"method", "constraint-snapshot"},
                            {"content_hash", liveHash}};
  if (auditEvents > 0)
    snapshotExtra.insert(QStringLiteral("constraint_audit_events"), auditEvents);
  const auto id =
      record(path, h, "constraint_snapshot", tr("%1 约束过程").arg(h), "vector",
             upstream, snapshotExtra, error,
             "|layername=features");
  if (!id.isEmpty()) {
    m_constraints->setConstraintSnapshotPath( // L-01：typed 通道替代动态属性
        h, filePath(declaration(id).source));
    const QString display = h + QStringLiteral("-constraint_snapshot");
    for (const auto &asset : m_catalog->assets()) {
      if (asset.type != QLatin1String("constraint_snapshot") || asset.displayName != display)
        continue;
      for (const auto &version : m_catalog->versionsForAsset(asset.id)) {
        const QString layerId = version.extra.value(QStringLiteral("layer_id")).toString();
        if (!layerId.isEmpty() && layerId != id)
          m_layers->removeDeclaration(layerId);
      }
    }
  }
  return id;
}
bool MappingWorkbench::importConstraints(const QString &h, const QString &path,
                                         const QString &role, QString *error,
                                         paleo::ConstraintImportFailure *failure) {
  if (!ready(h, error))
    return false;
  // 与既有导入同一坐标门：约束几何必须落在本工程局部米制网格。
  QVariantMap importMeta;
  {
    QgsVectorLayer probe(path, QStringLiteral("constraints"),
                         QStringLiteral("ogr"));
    if (probe.isValid() && !acceptsLocalGrid(probe.crs())) {
      fail(error, tr("约束线必须采用本工程的局部米制坐标；请先完成配准"));
      return false;
    }
    if (probe.isValid())
      importMeta = importCrsProvenance(probe.crs());
  }
  const auto records =
      paleo::readConstraintImportFeatures(path, role, nullptr, error, {}, failure);
  if (records.isEmpty())
    return false;
  // Copy the entire source into a managed GPKG (including shapefile sidecars).
  QgsVectorLayer source(path, "constraints", "ogr");
  QDir().mkpath(m_dir + "/artifacts/staging");
  const auto input = m_dir + "/artifacts/staging/" + uid() + ".gpkg";
  if (!MappingArtifactWriter::vectorSnapshot(&source, input, error))
    return false;
  return publishConstraintImport(h, input, path, records, error, nullptr, importMeta);
}

bool MappingWorkbench::publishConstraintImport(
    const QString &h, const QString &input, const QString &path,
    const QVector<paleo::ImportedConstraintRecord> &records, QString *error,
    const DerivedFileFingerprint *fingerprint, const QVariantMap &importMeta) {
  // L-01：快照路径走 typed 通道（ARCH-02/06 家族动态属性暗道的替代）；
  // 旧值未设时为空串，rollback 还原同口径（空串即移除）。
  const auto previousSnapshot = m_constraints->constraintSnapshotPath(h);
  DataCatalog::BatchSave transaction(m_catalog);
  QVariantMap importExtra{{"source_file", path}, {"method", "constraint-import"}};
  for (auto it = importMeta.cbegin(); it != importMeta.cend(); ++it)
    importExtra.insert(it.key(), it.value());
  const auto inputId = record(input, h, "constraint_source", tr("%1 导入约束").arg(h), "vector", {},
                              importExtra, error,
                              "|layername=features", {}, fingerprint);
  if (inputId.isEmpty()) { transaction.abort(); return false; }
  const auto source = versionForLayer(inputId);
  QSignalBlocker workflowSignals(m_constraints);
  QSignalBlocker layerSignals(m_layers);
  // P5 W4：一次批量预验证 + 一次存储事务 + 一次内存/视图同步（不再逐条
  // addConstraint 造成 N 次全量扫描与 N 个事务）。
  QStringList created;
  bool ok = m_constraints->importConstraintBatch(h, records, error, &created);
  const auto rollback = [&] {
    if (auto *store = m_constraints->constraintStore())
      for (const auto &cid : created) store->remove(cid);
    transaction.abort();
    m_constraints->setConstraintSnapshotPath(h, previousSnapshot);
    m_layers->removeDeclaration(inputId);
    // #499：先落地层析构释放 OGR 句柄，再删受管文件（Windows 删除竞态）。
    paleo::qgis::releaseDeferredLayerHandles();
    const auto sourcePath = DataCatalog::resolvedVersionPath(m_dir, source);
    QFile::setPermissions(sourcePath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QFile::remove(sourcePath);
    m_constraints->loadConstraints(h);
  };
  if (!ok) { rollback(); return false; }
  const auto snapshot = snapshotConstraints(h, {source.id}, error);
  if (snapshot.isEmpty()) { rollback(); return false; }
  const auto snapshotVersion = versionForLayer(snapshot);
  if (!transaction.flush(error)) {
    m_layers->removeDeclaration(snapshot);
    // #499：同 rollback——句柄释放先行，文件删除随后。
    paleo::qgis::releaseDeferredLayerHandles();
    const auto snapshotPath = DataCatalog::resolvedVersionPath(m_dir, snapshotVersion);
    QFile::setPermissions(snapshotPath, QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    QFile::remove(snapshotPath);
    rollback(); return false;
  }
  const bool saved = true;
  layerSignals.unblock();
  workflowSignals.unblock();
  emit m_layers->layerDeclared(QStringLiteral("constraints.%1").arg(h));
  emit m_constraints->constraintLineUpdated(QString());
  emit changed();
  return saved;
}

// 测区范围/成图边界导入（WS-B/WS-C）：面图层快照进 artifacts/layers/，
// 声明为 horizon 无关的 00_Data 共享层（图层树布局器置顶）。layerId 按
// 文件名稳定——同名重导是原位更新（declare upsert 换源重挂），不同名
// 边界并存供切换。
bool MappingWorkbench::importBoundaryLayer(const QString &path,
                                           QString *error) {
  if (!m_catalog || !m_catalog->isOpen() || m_dir.isEmpty()) {
    fail(error, tr("请先打开可写工程"));
    return false;
  }
  QgsVectorLayer source(path, QStringLiteral("boundary"), QStringLiteral("ogr"));
  if (!source.isValid()) {
    fail(error, tr("边界文件无法读取：%1").arg(path));
    return false;
  }
  if (source.geometryType() != Qgis::GeometryType::Polygon) {
    fail(error, tr("测区边界必须是面图层（多边形）"));
    return false;
  }
  if (!acceptsLocalGrid(source.crs())) {
    fail(error, tr("测区边界必须采用本工程的局部米制坐标；请先完成配准"));
    return false;
  }
  QDir().mkpath(m_dir + "/artifacts/layers");
  const QString copy = QDir(m_dir).filePath(
      QStringLiteral("artifacts/layers/boundary-%1.gpkg").arg(uid().left(8)));
  if (!MappingArtifactWriter::vectorSnapshot(&source, copy, error))
    return false;

  QString stem = QFileInfo(path).completeBaseName();
  stem.replace(QRegularExpression(QStringLiteral("[^A-Za-z0-9_-]")),
               QStringLiteral("_"));
  LayerDeclaration decl;
  decl.layerId = QStringLiteral("boundary.%1").arg(
      stem.isEmpty() ? uid().left(8) : stem);
  decl.horizon.clear();          // 共享层——不随层位切换释放
  decl.type = QStringLiteral("vector");
  decl.source = copy;
  decl.group = QStringLiteral("00_Data");
  decl.title = QFileInfo(path).completeBaseName();
  if (decl.title.isEmpty())
    decl.title = tr("测区边界");
  if (!m_layers->declare(decl, error))
    return false;
  auto *layer = qobject_cast<QgsVectorLayer *>(
      m_layers->instantiate(decl.layerId, error));
  if (!layer)
    return false;
  QgisStyleService::applyBoundaryLayerStyle(layer);
  layer->triggerRepaint();
  emit changed();
  if (m_project && !m_project->projectPath().isEmpty() &&
      !m_project->writeProject())
    emit errorOccurred(tr("边界已导入，但工程视图保存失败：%1")
                           .arg(m_project->lastErrors().join("；")));
  return true;
}

bool MappingWorkbench::startConstraintImport(const QString &h, const QString &path,
                                             const QString &role, QString *error) {
  if (!ready(h, error))
    return false;
  if (!m_constraints) {
    fail(error, tr("约束工作流未绑定"));
    return false;
  }
  // #1019：约束导入与单因素计算分槽，互不因 factorBusy 互斥。
  if (m_constraintImportTask) {
    fail(error, tr("已有约束导入任务"));
    return false;
  }
  if (!m_taskSvc)
    return importConstraints(h, path, role, error);
  struct Import {
    QString path;
    QVector<paleo::ImportedConstraintRecord> records;
    DerivedFileFingerprint fingerprint;
    QVariantMap crsMeta; // 导入 provenance（crs_verified/crs_source）
  };
  auto job = std::make_shared<Import>();
  QDir().mkpath(m_dir + "/artifacts/staging");
  job->path = m_dir + "/artifacts/staging/" + uid() + ".gpkg";
  const auto catalog = m_catalog;
  const QString projectDir = m_dir;
  auto *task = m_taskSvc->start(
      tr("%1 · 导入%2").arg(h, role == QLatin1String("barrier") ? tr("间隔线") : tr("方向线")),
      [job, path, role](PaleoTask *running) {
        const auto cancelled = [running] { return running && running->cancelRequested(); };
        if (running)
          running->reportStage("parse", 5);
        QgsVectorLayer source(path, QStringLiteral("constraints"), QStringLiteral("ogr"));
        if (!source.isValid())
          return tr("请选择有效的线矢量文件");
        if (!acceptsLocalGrid(source.crs()))
          return tr("约束线必须采用本工程的局部米制坐标；请先完成配准");
        if (cancelled())
          return tr("导入已取消");
        QgsVectorFileWriter::SaveVectorOptions options;
        options.driverName = "GPKG";
        options.layerName = "features";
        QString workError;
        if (QgsVectorFileWriter::writeAsVectorFormatV3(&source, job->path,
                                                       QgsCoordinateTransformContext(), options,
                                                       &workError) != QgsVectorFileWriter::NoError)
          return workError.isEmpty() ? tr("约束文件保存失败") : workError;
        if (running)
          running->reportStage("parse", 50);
        job->records = paleo::readConstraintImportFeatures(job->path + "|layername=features", role,
                                                           nullptr, &workError, cancelled);
        if (job->records.isEmpty())
          return workError.isEmpty() ? tr("约束文件没有可导入的线") : workError;
        if (running)
          running->reportStage("hash", 90);
        job->fingerprint = DerivedFileFingerprint::read(job->path, cancelled, &workError);
        job->crsMeta = importCrsProvenance(source.crs());
        return workError;
      });
  if (!task) {
    QFile::remove(job->path);
    fail(error, tr("无法启动约束导入任务"));
    return false;
  }
  m_constraintImportTask = task;
  connect(task, &PaleoTask::finished, this,
          [this, task, job, h, path, catalog, projectDir] {
            const QPointer<MappingWorkbench> self(this);
            auto clearSlot = [self, job] {
              if (self && self->m_constraintImportTask)
                self->m_constraintImportTask.clear();
              QFile::remove(job->path);
            };
            if (task->state() != PaleoTask::State::Succeeded) {
              if (task->state() == PaleoTask::State::Failed)
                emit errorOccurred(task->errorText());
              clearSlot();
              return;
            }
            if (catalog != m_catalog || m_dir != projectDir || !m_constraints ||
                (m_taskSvc && task->session() != m_taskSvc->session())) {
              task->discardPublication();
              clearSlot();
              return;
            }
            QString publishError;
            if (!publishConstraintImport(h, job->path, path, job->records, &publishError,
                                         &job->fingerprint, job->crsMeta)) {
              task->failPublication(publishError.isEmpty() ? tr("约束导入发布失败") : publishError);
              emit errorOccurred(task->errorText());
            }
            clearSlot();
          });
  return true;
}
