// 层：功能
// MappingImpactAnalyzer 的 QGIS 依赖计算面：像元重放 diff、受影响图斑归属、
// 保护计数扫描与版本栅格对比。#978 批 3 特意保留这个历史文件名——它是
// qgs-audit/qgis-spread 初冻基线中的既有债面；本批只换组件实现，不因文件
// 改名/拆分而扩大 Qgs 散布文件数。façade 与作业生命周期编排见
// mappingimpactanalyzer.cpp / mappingworkbench_impactadapter.cpp。
#include "mappingimpactanalyzer.h"
#include "../catalog/datacatalog.h"
#include "mappingworkbench.h"

#include "../domain/interpretationevidence.h"
#include "../domain/singlefactorrequest.h"
#include "../qgis/mappingimpactops.h"

#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

namespace {
constexpr qint64 kImpactMaxGridCells = 4000000; // 与 composeRaster 上限同口径

void fail(QString *error, const QString &text) {
  if (error)
    *error = text;
}

// 重算计划保护计数：determined 行直接消费 analyzeImpact 已带出的
// review_status；无法局部化的 whole_product 才扫全部下游相面/人工编辑成果
//（有界 5000 要素、review_required 有界 500）。helper 不碰组件成员，图层只经
// 调用方在 owner 线程准备好的 opener 进入。
QVariantMap recomputeProtection(
    const DataCatalog *catalog,
    const std::function<std::shared_ptr<QObject>(const CatalogVersion &)> &opener,
    const QString &vid, const QVariantList &rows, bool wholeProduct) {
  int confirmed = 0, review = 0;
  QVariantList reviewRequired;
  bool truncated = false;
  const auto count = [&](const QString &status, const QString &uid,
                         const QString &product, const QString &kind,
                         bool identityMissing = false) {
    const bool needsReview = status == QLatin1String("NeedsReview") ||
                             status == QLatin1String("Disputed") ||
                             status == QLatin1String("Proposed");
    if (status == QLatin1String("Confirmed"))
      ++confirmed;
    if (needsReview)
      ++review;
    // review_required 收所有带解释结论的图斑（含 Confirmed）——确认解释
    // 不自动迁移，新版本上这些图斑都需要人工复核后才算数。
    if (!status.isEmpty() && status != QLatin1String("none") &&
        reviewRequired.size() < 500)
      reviewRequired << QVariantMap{{"feature_uid", uid},
                                    {"identity_missing", identityMissing},
                                    {"product_version", product},
                                    {"kind", kind},
                                    {"review_status", status}};
  };
  if (!wholeProduct) {
    for (const auto &value : rows) {
      const auto row = value.toMap();
      count(row.value("review_status").toString(),
            row.value("feature_uid").toString(),
            row.value("product_version").toString(),
            row.value("kind").toString(),
            row.value("identity_missing").toBool());
    }
  } else {
    int scanned = 0;
    for (const auto &cv : catalog->downstreamClosure(vid)) {
      const auto childKind = cv.extra.value("kind").toString();
      if (childKind != QLatin1String("facies_polygons") &&
          childKind != QLatin1String("edited_facies"))
        continue;
      paleo::qgis::scanVectorInterpretationRows(
          opener ? opener(cv) : std::shared_ptr<QObject>(), 5000, &scanned, &truncated,
          [&](const paleo::qgis::ImpactFeatureMeta &meta) {
            QVariantMap interpretation;
            QString parseError;
            QString status;
            if (paleo::evidence::decodeInterpretation(meta.interpretationRaw, &interpretation, &parseError))
              status = interpretation.value("status").toString();
            count(status, meta.uid, cv.id, childKind, !meta.hasUidField);
          });
      if (truncated)
        break;
    }
  }
  QVariantMap protection{
      {"confirmed_features", confirmed},
      {"needs_review_features", review},
      {"review_required", reviewRequired},
      {"scope", wholeProduct ? QStringLiteral("whole_product")
                             : QStringLiteral("affected")}};
  if (truncated)
    protection.insert("scan_truncated", true);
  return protection;
}
} // namespace

bool MappingImpactAnalyzer::computeImpactWith(
    ImpactJob &job, const std::function<bool()> &cancel,
    const std::function<void(double, const QString &)> &progress,
    const VersionLayerOpener &opener) {
  QVariantMap out = job.result;
  QVariantList potential = out.value("potential_products").toList();
  QVariantList determined;
  QVariantList unresolvedOut = out.value("unresolved").toList();
  // 快照输入规格 → 重放输入（口径 = resolveFrozenCompose：目录删除 →
  // 路径存在性 → 打开，missing 分类与原因逐字一致；图层经 opener 拿，
  // sync 路径是 GUI 线程 LRU，worker 路径是本作业独立打开的层）。
  const auto resolveInputs = [&job, &opener](
                                 const QList<ImpactJob::Input> &specs,
                                 QVariantList *unresolved) {
    QList<paleo::qgis::ImpactReplayInputSpec> inputs;
    for (const auto &spec : specs) {
      paleo::qgis::ImpactReplayInputSpec input;
      input.layerId = spec.layerId;
      input.versionId = spec.versionId;
      input.priority = spec.priority;
      const auto &v = spec.effective;
      input.title = v.extra.value("title").toString();
      input.assetId = v.assetId;
      const auto kind = v.extra.value("kind").toString();
      const auto valueSource = v.extra.value("value_source").toString();
      input.continuous =
          input.layerId.startsWith(QLatin1String("factor.")) ||
          v.extra.contains("factor_id") ||
          paleo::singlefactor::isAnalysisFactorRaster(kind, valueSource);
      if (v.id.isEmpty()) {
        input.missing = true;
        input.catalogMissing = true;
        input.missingReason =
            tr("输入版本 %1 已从目录删除").arg(spec.effectiveId);
      } else {
        const auto path = DataCatalog::resolvedVersionPath(job.dir, v) +
                          v.extra.value("source_suffix").toString();
        const auto file = path.section('|', 0, 0);
        input.raster =
            v.extra.value("layer_type").toString() ==
                QLatin1String("raster") ||
            file.endsWith(QLatin1String(".tif"), Qt::CaseInsensitive) ||
            file.endsWith(QLatin1String(".tiff"), Qt::CaseInsensitive);
        if (path.isEmpty() || !QFileInfo::exists(file)) {
          input.missing = true;
          input.missingReason =
              tr("冻结输入文件缺失（版本 %1）").arg(spec.effectiveId);
        } else {
          input.hold = opener(v);
          if (!input.hold) {
            input.missing = true;
            input.missingReason = tr("冻结输入无法按保存时状态打开（版本 %1）")
                                      .arg(spec.effectiveId);
          }
        }
      }
      if (input.missing)
        *unresolved << QVariantMap{{"layer_id", input.layerId},
                                   {"version_id", input.versionId},
                                   {"reason", input.missingReason}};
      inputs << input;
    }
    return inputs;
  };
  int done = 0;
  const int total = job.products.size();
  for (const auto &product : job.products) {
    if (cancel && cancel()) {
      job.error = tr("已取消");
      return false;
    }
    if (!product.potentialReason.isEmpty()) {
      potential << QVariantMap{{"version_id", product.versionId},
                               {"reason", product.potentialReason}};
      continue;
    }
    if (!product.candidate)
      continue;
    if (progress)
      progress(total > 0 ? 100.0 * done / qMax(1, total) : 0.0,
               QStringLiteral("scan"));
    QVariantList baseUnresolved = product.frozenUnresolved;
    QVariantList subUnresolved = product.frozenUnresolved;
    const auto baseInputs = resolveInputs(product.baseInputs, &baseUnresolved);
    const auto subInputs = resolveInputs(product.subInputs, &subUnresolved);
    if (!baseUnresolved.isEmpty() || !subUnresolved.isEmpty()) {
      unresolvedOut << QVariantMap{
          {"version_id", product.versionId},
          {"reason", baseUnresolved + subUnresolved}};
      potential << QVariantMap{{"version_id", product.versionId},
                               {"reason", tr("冻结输入不完整，退化为潜在影响")}};
      ++done;
      continue;
    }
    const auto diff = paleo::qgis::diffImpactReplayGrids(
        baseInputs, subInputs, product.facies, product.thresholds,
        kImpactMaxGridCells, product.grid);
    if (!diff.valid) {
      unresolvedOut << QVariantMap{
          {"version_id", product.versionId},
          {"reason", tr("网格口径不同或超出像元上限，无法像元级对比")}};
      potential << QVariantMap{{"version_id", product.versionId},
                               {"reason", tr("整体可能受影响（无法局部化）")}};
      ++done;
      continue;
    }
    QVariantMap entry{{"product_version", product.versionId},
                      {"algorithm", QStringLiteral("priority-first-valid; "
                                                   "categorical-nearest; "
                                                   "threshold-classification")},
                      {"changed_cells", QVariant::fromValue(diff.changedCells)},
                      {"total_cells", QVariant::fromValue(diff.totalCells)},
                      {"affected_features", QVariantList{}}};
    if (diff.changedCells > 0) {
      entry.insert("changed_extent",
                   QVariantList{diff.xMin, diff.yMin, diff.xMax, diff.yMax});
      QVariantList affected;
      constexpr int kMaxAffectedFeatures = 5000;
      bool affectedTruncated = false;
      for (const auto &cv : product.children) {
        if (cancel && cancel()) {
          job.error = tr("已取消");
          return false;
        }
        const auto child = cv.id;
        const auto childKind = cv.extra.value("kind").toString();
        QSet<QString> seen;
        bool opened = false, wasCancelled = false;
        paleo::qgis::locateImpactFeaturesAtCenters(
            opener(cv), diff.changedCenters, cancel,
            [&](const paleo::qgis::ImpactFeatureMeta &meta) -> bool {
              const bool identityMissing = meta.uid.isEmpty();
              const QString identityKey =
                  identityMissing ? QStringLiteral("row:%1").arg(meta.fid) : meta.uid;
              if (seen.contains(identityKey))
                return true;
              seen.insert(identityKey);
              QVariantMap interpretation;
              QString parseError;
              QString reviewStatus, interpretationId;
              if (paleo::evidence::decodeInterpretation(
                      meta.interpretationRaw, &interpretation, &parseError)) {
                reviewStatus = interpretation.value("status").toString();
                interpretationId = interpretation.value("id").toString();
              }
              affected << QVariantMap{
                  {"feature_uid", meta.uid},
                  {"identity_key", identityKey},
                  {"identity_missing", identityMissing},
                  {"layer_id", cv.extra.value("layer_id")},
                  {"product_version", child},
                  {"kind", childKind},
                  {"review_status", reviewStatus.isEmpty() ? QStringLiteral("none") : reviewStatus},
                  {"interpretation_id", interpretationId}};
              if (affected.size() >= kMaxAffectedFeatures) {
                affectedTruncated = true;
                return false;
              }
              return true;
            },
            &opened, &wasCancelled);
        if (wasCancelled) {
          job.error = tr("已取消");
          return false;
        }
        if (!opened) {
          unresolvedOut << QVariantMap{{"version_id", child},
                                       {"reason", tr("相面版本无法打开，图斑归属不可用")}};
          continue;
        }
        if (affectedTruncated)
          break;
      }
      entry.insert("affected_features", affected);
      if (affectedTruncated)
        entry.insert("affected_features_truncated", true);
      if (diff.samplingStride > 1)
        entry.insert("affected_features_note",
                     tr("受影响图斑为 %1 步长采样下界，非全量清单")
                         .arg(diff.samplingStride));
    }
    determined << entry;
    ++done;
  }
  out.insert("potential_products", potential);
  out.insert("determined", determined);
  out.insert("unresolved", unresolvedOut);
  out.insert("status", determined.isEmpty() && potential.isEmpty()
                           ? QStringLiteral("no_impact")
                           : QStringLiteral("ok"));
  job.result = out;
  return true;
}

QVariantMap MappingImpactAnalyzer::recomputePlan(const QVariantMap &impactResult,
                                            QString *error) {
  if (!m_catalog || !m_catalog->isOpen()) {
    fail(error, tr("请先打开工程再生成重算计划"));
    return {};
  }
  const auto afterVersion =
      impactResult.value("source_after_version").toString();
  // X5：计划绑定生成它的影响报告快照（变化类型、前后版本、资产、目录修订
  // 号）。执行时按绑定判定报告是否已过期，不静默按更新后的输入重算。
  QVariantMap plan{
      {"created_at", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
      {"impact_report", impactResult.value("report_path")},
      {"binding",
       QVariantMap{{"kind", impactResult.value("kind")},
                   {"source_before_version",
                    impactResult.value("source_before_version")},
                   {"source_after_version", afterVersion},
                   {"source_asset_id",
                    m_catalog->versionById(afterVersion).assetId},
                   {"report_path", impactResult.value("report_path")},
                   {"analyzed_at", impactResult.value("analyzed_at")},
                   {"catalog_revision", m_catalog->catalogRevision()}}},
      {"entries", QVariantList{}}};
  QVariantList entries;
  const auto determined = impactResult.value("determined").toList();
  const auto potential = impactResult.value("potential_products").toList();
  QSet<QString> planned;
  const auto currentOf = [this](const QString &frozen) {
    const auto fv = m_catalog->versionById(frozen);
    return fv.id.isEmpty() ? QString()
                           : m_catalog->currentVersion(fv.assetId).id;
  };
  // X6：确定与潜在条目同一口径重建 inputs（冻结 → 当前版本对照）。旧实现
  // 对 potential 直接复制 ordered_inputs（冻结的 product 版本 id），执行
  // 时拾取的是旧输入——产出与旧版相同的「新版本」，伪装完成重算。
  const auto buildInputs = [&currentOf](const CatalogVersion &v,
                                        int *inputsChanged) {
    QVariantList inputs;
    *inputsChanged = 0;
    for (const auto &inputValue : v.extra.value("ordered_inputs").toList()) {
      const auto input = inputValue.toMap();
      const auto frozen = input.value("version_id").toString();
      const auto current = currentOf(frozen);
      if (current != frozen)
        ++(*inputsChanged);
      inputs << QVariantMap{
          {"layer_id", input.value("layer_id")},
          {"frozen_version", frozen},
          {"current_version", current},
          // 重算入口：ordered_inputs 里的 layer_id 可能是冻结当时的 product
          // id（永远指向旧版本）；重算必须用当前版本的 product 声明 id。
          {"rerun_layer_id",
           current.isEmpty() ? input.value("layer_id")
                             : QStringLiteral("product.%1").arg(current)}};
    }
    return inputs;
  };
  // 保护口径的具体扫描/计数收口在匿名命名空间 helper；这里只补本类
  // 上下文的政策文案，保持 tr() 语境仍是 MappingImpactAnalyzer。
  const auto opener = ownerOpener(m_projectDir);
  const auto protectionFor = [this, &opener](const QString &vid,
                                             const QVariantList &rows,
                                             bool wholeProduct) {
    QVariantMap protection = recomputeProtection(
        m_catalog.data(), opener, vid, rows, wholeProduct);
    protection.insert("policy", tr("已确认解释保留在旧版本；新版本需人工复核后迁移"));
    return protection;
  };
  for (const auto &value : determined) {
    const auto entry = value.toMap();
    const auto vid = entry.value("product_version").toString();
    if (vid.isEmpty() || planned.contains(vid))
      continue;
    const auto v = m_catalog->versionById(vid);
    if (v.id.isEmpty() ||
        v.extra.value("kind").toString() != QLatin1String("composed_facies"))
      continue;
    int inputsChanged = 0;
    const auto inputs = buildInputs(v, &inputsChanged);
    const auto changedCells = entry.value("changed_cells").toLongLong();
    QString mode, reason;
    if (changedCells == 0) {
      mode = QStringLiteral("no_change");
      reason = tr("像元级重放证明结果不变，无需重算");
    } else if (inputsChanged == 0) {
      mode = QStringLiteral("blocked_upstream");
      reason = tr("输入尚无新版本：需先重算上游（如单因素）后再重算本成果");
    } else {
      mode = QStringLiteral("local_rerun");
      // 口径如实：局部证明只用于定位影响范围，执行仍是整幅网格同口径重算。
      reason = tr("已证明局部变化 %1 像元；为保证同口径仍按整幅网格重算")
                   .arg(changedCells);
    }
    QVariantMap out{
        {"target_version", vid},
        {"horizon", v.extra.value("horizon")},
        {"mode", mode},
        {"reason", reason},
        {"inputs", inputs},
        {"inputs_changed", inputsChanged},
        {"parameters", v.extra.value("algorithm_parameters")},
        {"protection",
         protectionFor(vid, entry.value("affected_features").toList(), false)}};
    if (mode == QLatin1String("local_rerun"))
      out.insert("execution_scope", QStringLiteral("full_grid"));
    entries << out;
    planned.insert(vid);
  }
  for (const auto &value : potential) {
    const auto row = value.toMap();
    const auto vid = row.value("version_id").toString();
    if (vid.isEmpty() || planned.contains(vid))
      continue;
    const auto v = m_catalog->versionById(vid);
    if (v.id.isEmpty() ||
        v.extra.value("kind").toString() != QLatin1String("composed_facies"))
      continue;
    int inputsChanged = 0;
    const auto inputs = buildInputs(v, &inputsChanged);
    QString mode, reason;
    if (inputsChanged == 0) {
      mode = QStringLiteral("blocked_upstream");
      reason = tr("输入尚无新版本：需先重算上游（如单因素）后再重算本成果");
    } else {
      mode = QStringLiteral("whole_rerun");
      reason = row.value("reason").toString().isEmpty()
                   ? tr("无法局部化：按整幅网格整体重算")
                   : row.value("reason").toString();
    }
    entries << QVariantMap{
        {"target_version", vid},
        {"horizon", v.extra.value("horizon")},
        {"mode", mode},
        {"reason", reason},
        {"inputs", inputs},
        {"inputs_changed", inputsChanged},
        {"parameters", v.extra.value("algorithm_parameters")},
        {"protection", protectionFor(vid, {}, true)}};
    planned.insert(vid);
  }
  plan.insert("entries", entries);
  plan.insert("status",
              entries.isEmpty() ? QStringLiteral("empty") : QStringLiteral("ok"));
  return plan;
}

bool MappingImpactAnalyzer::computeVersionCompareWith(
    CompareJob &job, const std::function<bool()> &cancel,
    const std::function<void(double, const QString &)> &progress,
    const VersionLayerOpener &opener) {
  QVariantMap stats;
  if (const auto r = paleo::qgis::compareVersionRasterLayers(
          opener(job.oldVersion), opener(job.newVersion), kImpactMaxGridCells,
          cancel, progress, &stats); !r) {
    const QString errorKey = r.context().value(QStringLiteral("errorKey")).toString();
    if (errorKey == QLatin1String("need_raster"))
      job.error = tr("对比需要两个可读的栅格成果版本");
    else if (errorKey == QLatin1String("crs_mismatch"))
      job.error = tr("两版本坐标系不同，无法像元级对比");
    else if (errorKey == QLatin1String("grid_mismatch"))
      job.error = tr("两版本网格口径不同（范围或分辨率不一致），无法像元级对比");
    else if (errorKey == QLatin1String("grid_too_large"))
      job.error = tr("网格超出对比上限");
    else if (errorKey == QLatin1String("cancelled"))
      job.error = tr("已取消");
    else
      job.error = tr("无法读取成果栅格");
    return false;
  }
  QVariantMap out{{"method", QStringLiteral("cell_diff")},
                  {"old_version", job.oldVersionId},
                  {"new_version", job.newVersionId}};
  for (auto it = stats.cbegin(); it != stats.cend(); ++it)
    out.insert(it.key(), it.value());
  const auto polygonCount = [&opener](const QVector<CatalogVersion> &children) {
    for (const auto &cv : children)
      return paleo::qgis::vectorLayerFeatureCountObj(opener(cv));
    return -1;
  };
  out.insert("polygon_counts",
             QVariantMap{{"before", polygonCount(job.oldPolygons)},
                         {"after", polygonCount(job.newPolygons)}});
  out.insert("note", tr("重算后图斑身份重新生成，不做跨版本图斑一一匹配；"
                        "空间对应以像元级转移矩阵为准"));
  job.result = out;
  return true;
}

void MappingWorkbench::wireImpactAnalyzer() {
  // #978 批 3：组件持有影响分析/版本对比作业状态；这里只注入宿主已有的
  // 版本身份解析、owner 线程 LRU、worker 纯打开器和 compose 执行入口。
  // 本 TU 已在 qgs-spread 初冻基线内，shared_ptr<QgsMapLayer> → QObject 的
  // 类型擦除在这里完成，避免 façade/组件头新增 Qgs 散布文件。
  m_impactAnalyzer = std::make_unique<MappingImpactAnalyzer>(this);
  MappingImpactAnalyzer::Hooks hooks;
  hooks.versionForLayer = [this](const QString &layerId) {
    return versionForLayer(layerId);
  };
  hooks.composedAncestorVersion = [this](const QString &layerId) {
    return composedAncestorVersion(layerId);
  };
  hooks.ownerLayer = [this](const CatalogVersion &version) -> std::shared_ptr<QObject> {
    return attributionLayerObj(version.id);
  };
  hooks.openVersionLayer = [](const QString &projectDir,
                              const CatalogVersion &version) -> std::shared_ptr<QObject> {
    return openVersionLayerObj(projectDir, version);
  };
  hooks.startCompose = [this](const QString &horizon, const QStringList &layerIds,
                              const QVariantMap &params, QString *error) {
    return startCompose(horizon, layerIds, params, error);
  };
  m_impactAnalyzer->setHooks(hooks);
  connect(m_impactAnalyzer.get(), &MappingImpactAnalyzer::impactAnalysisReady,
          this, &MappingWorkbench::impactAnalysisReady);
  connect(m_impactAnalyzer.get(), &MappingImpactAnalyzer::versionCompareReady,
          this, &MappingWorkbench::versionCompareReady);
}
