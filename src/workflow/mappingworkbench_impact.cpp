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

#include <QFileInfo>
#include <QHash>
#include <QSet>
#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <qgsexpression.h>
#include <qgsfeatureiterator.h>
#include <qgsfeaturerequest.h>
#include <qgsgeometry.h>
#include <qgsmaplayer.h>
#include <qgsrasterblock.h>
#include <qgsrasterdataprovider.h>
#include <qgsrasterlayer.h>
#include <qgsspatialindex.h>
#include <qgsvectorlayer.h>

namespace {
constexpr qint64 kImpactMaxGridCells = 4000000; // 与 composeRaster 上限同口径

void fail(QString *error, const QString &text) {
  if (error)
    *error = text;
}

// 组件公开边界的 QObject 句柄在本 TU（且只在本 TU）恢复为 QgsMapLayer。
// aliasing shared_ptr 保留原所有权，不把 QObject 拷贝/切片进计算面。
std::shared_ptr<QgsMapLayer> mapLayerHandle(const std::shared_ptr<QObject> &hold) {
  if (!hold)
    return {};
  auto *layer = qobject_cast<QgsMapLayer *>(hold.get());
  if (!layer)
    return {};
  return std::shared_ptr<QgsMapLayer>(hold, layer);
}

// 像元级 diff：同一网格上重放两次，返回变化像元与范围。
struct GridDiff {
  bool valid = false;
  qint64 changedCells = 0, totalCells = 0;
  QgsRectangle changedExtent;
  QVector<QgsPointXY> changedCenters; // 有界采样，供图斑归属（下界）
  int samplingStride = 1;             // >1 时 affected_features 是采样下界
};
GridDiff diffGrids(const paleo::attribution::GridReplay &before,
                   const paleo::attribution::GridReplay &after) {
  GridDiff diff;
  // 网格口径必须完全一致（与 compareVersions 同防御）：分辨率相同但范围
  // 漂移时逐下标比较的是空间错位的像元，结论会伪造——退化为潜在影响。
  if (!before.valid || !after.valid || before.cols != after.cols ||
      before.rows != after.rows || before.extent != after.extent)
    return diff;
  diff.valid = true;
  diff.totalCells = qint64(before.cols) * before.rows;
  const double cw = before.extent.width() / before.cols;
  const double ch = before.extent.height() / before.rows;
  const int stride = std::max<int>(1, int(std::sqrt(double(before.cols * before.rows) / 20000.0)));
  bool firstChangedSeeded = false;
  for (int y = 0; y < before.rows; ++y) {
    for (int x = 0; x < before.cols; ++x) {
      const int i = y * before.cols + x;
      if (before.codes[i] == after.codes[i])
        continue;
      ++diff.changedCells;
      // 保证至少采样到一个变化像元：子格点采样可能全部落在格点之间，
      // 否则「有变化像元却无受影响图斑」是误导性结论。
      const bool sampled = (x % stride == 0 && y % stride == 0) || !firstChangedSeeded;
      if (sampled) {
        firstChangedSeeded = true;
        const QgsPointXY center(before.extent.xMinimum() + (x + .5) * cw,
                                before.extent.yMaximum() - (y + .5) * ch);
        diff.changedCenters << center;
        diff.changedExtent.combineExtentWith(
            QgsRectangle(center.x() - cw / 2, center.y() - ch / 2,
                         center.x() + cw / 2, center.y() + ch / 2));
      }
    }
  }
  diff.samplingStride = stride;
  return diff;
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
      const auto hold = mapLayerHandle(
          opener ? opener(cv) : std::shared_ptr<QObject>());
      auto *layer = qobject_cast<QgsVectorLayer *>(hold.get());
      if (!layer)
        continue;
      QgsFeatureRequest request;
      request.setFlags(Qgis::FeatureRequestFlag::NoGeometry);
      QgsFeature f;
      auto it = layer->getFeatures(request);
      while (it.nextFeature(f)) {
        if (++scanned > 5000) {
          truncated = true;
          break;
        }
        QVariantMap interpretation;
        QString parseError;
        QString status;
        if (paleo::evidence::decodeInterpretation(
                f.attribute("paleo_interpretation").toString(),
                &interpretation, &parseError))
          status = interpretation.value("status").toString();
        const int uidField = f.fields().indexOf("paleo_feature_uid");
        count(status,
              uidField < 0 ? QString() : f.attribute(uidField).toString(),
              cv.id, childKind, uidField < 0);
      }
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
    QList<paleo::attribution::ResolvedInput> inputs;
    for (const auto &spec : specs) {
      paleo::attribution::ResolvedInput input;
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
        // 声明口径的栅格位：文件缺失时也已知（网格重建不依赖能否打开）。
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
          input.hold = mapLayerHandle(opener(v));
          input.layer = input.hold.get();
          if (!input.layer) {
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
    const auto beforeGrid = paleo::attribution::replayGrid(
        baseInputs, product.facies, product.thresholds, kImpactMaxGridCells,
        product.grid);
    // 变更后版本按新输入重建网格（composeRaster 同规则：新定网格栅格或新的
    // 合并范围）。沿用旧冻结网格会让「范围变了」的重算被错认成同口径 diff。
    const auto afterGrid = paleo::attribution::replayGrid(
        subInputs, product.facies, product.thresholds, kImpactMaxGridCells,
        paleo::attribution::FrozenGrid{});
    const auto diff = diffGrids(beforeGrid, afterGrid);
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
                   QVariantList{diff.changedExtent.xMinimum(),
                                diff.changedExtent.yMinimum(),
                                diff.changedExtent.xMaximum(),
                                diff.changedExtent.yMaximum()});
      // 变化像元 → 相面图斑归属（有界）。口径 = 下游闭包内全部相面与人工
      // 编辑成果：解释/复核记录保存在 edited_facies 后代版本（转面子版本的
      // 下游），只看直接 facies_polygons 子版本会让确认数恒为 0（X7）。
      QVariantList affected;
      constexpr int kMaxAffectedFeatures = 5000; // 每成果行数上界
      bool affectedTruncated = false;
      for (const auto &cv : product.children) {
        if (cancel && cancel()) {
          job.error = tr("已取消");
          return false;
        }
        const auto child = cv.id;
        const auto childKind = cv.extra.value("kind").toString();
        const auto childHold = mapLayerHandle(opener(cv));
        auto *layer = qobject_cast<QgsVectorLayer *>(childHold.get());
        if (!layer) {
          unresolvedOut << QVariantMap{{"version_id", child},
                                       {"reason", tr("相面版本无法打开，图斑归属不可用")}};
          continue;
        }
        struct FeatureInfo {
          QString uid, reviewStatus, interpretationId;
          QgsGeometry geometry;
        };
        QgsSpatialIndex index;
        QHash<QgsFeatureId, FeatureInfo> infos;
        {
          QgsFeature f;
          auto it = layer->getFeatures();
          while (it.nextFeature(f)) {
            if (cancel && cancel()) {
              job.error = tr("已取消");
              return false;
            }
            if (f.geometry().isEmpty())
              continue;
            QgsFeature indexed(f.id());
            indexed.setGeometry(f.geometry());
            index.addFeature(indexed);
            FeatureInfo info;
            const int field = f.fields().indexOf("paleo_feature_uid");
            info.uid = field < 0 ? QString() : f.attribute(field).toString();
            // 建索引时一次性读取解释（本图层每要素一次；N1 纪律）。
            QVariantMap interpretation;
            QString parseError;
            if (paleo::evidence::decodeInterpretation(
                    f.attribute("paleo_interpretation").toString(),
                    &interpretation, &parseError)) {
              info.reviewStatus = interpretation.value("status").toString();
              info.interpretationId = interpretation.value("id").toString();
            }
            info.geometry = f.geometry();
            infos.insert(f.id(), info);
          }
        }
        QSet<QString> seen;
        for (const auto &center : diff.changedCenters) {
          const auto candidates = index.intersects(
              QgsRectangle(center.x(), center.y(), center.x(), center.y()));
          for (const auto id : candidates) {
            const auto info = infos.value(id);
            // #199：uid 缺失（无 paleo_feature_uid 字段或空值）时静默跳过，
            // 会让受影响清单与保护计数归零，影响分析据此宣称「无人工解释受
            // 影响」的假象。用图层内行号构造替代键（seen 按子图层重建，层内
            // 唯一），并如实标注身份缺失——「无图元身份」是可见事实。
            // #1108：身份与几何已在建索引时读入 infos。先看 seen，再判定包含，
            // 同一图斑盖住多个变化中心时不重复读要素。
            const bool identityMissing = info.uid.isEmpty();
            const QString identityKey =
                identityMissing ? QStringLiteral("row:%1").arg(id) : info.uid;
            if (seen.contains(identityKey))
              continue;
            if (!info.geometry.contains(center.x(), center.y()))
              continue;
            seen.insert(identityKey);
            affected << QVariantMap{
                {"feature_uid", info.uid},
                {"identity_key", identityKey},
                {"identity_missing", identityMissing},
                {"layer_id", cv.extra.value("layer_id")},
                {"product_version", child},
                {"kind", childKind},
                {"review_status", info.reviewStatus.isEmpty()
                                      ? QStringLiteral("none")
                                      : info.reviewStatus},
                {"interpretation_id", info.interpretationId}};
            if (affected.size() >= kMaxAffectedFeatures) {
              affectedTruncated = true;
              break;
            }
          }
          if (affectedTruncated)
            break;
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
  const auto beforeHold = mapLayerHandle(opener(job.oldVersion));
  const auto afterHold = mapLayerHandle(opener(job.newVersion));
  auto *before = qobject_cast<QgsRasterLayer *>(beforeHold.get());
  auto *after = qobject_cast<QgsRasterLayer *>(afterHold.get());
  if (!before || !after) {
    job.error = tr("对比需要两个可读的栅格成果版本");
    return false;
  }
  // 坐标系不同则逐下标比较的像元不在同一空间口径——如实拒绝而不是错位
  // 对比（与网格口径防御同理；两侧图层同源打开时 CRS 表示一致）。
  if (before->crs() != after->crs()) {
    job.error = tr("两版本坐标系不同，无法像元级对比");
    return false;
  }
  if (before->width() != after->width() || before->height() != after->height() ||
      before->extent() != after->extent()) {
    job.error = tr("两版本网格口径不同（范围或分辨率不一致），无法像元级对比");
    return false;
  }
  const int cols = before->width(), rows = before->height();
  if (qint64(cols) * rows > kImpactMaxGridCells) {
    job.error = tr("网格超出对比上限");
    return false;
  }
  std::unique_ptr<QgsRasterBlock> beforeBlock(
      before->dataProvider()->block(1, before->extent(), cols, rows));
  std::unique_ptr<QgsRasterBlock> afterBlock(
      after->dataProvider()->block(1, after->extent(), cols, rows));
  if (!beforeBlock || !beforeBlock->isValid() || !afterBlock || !afterBlock->isValid()) {
    job.error = tr("无法读取成果栅格");
    return false;
  }
  qint64 changed = 0, unchanged = 0, total = 0;
  QHash<QString, qint64> matrix; // "from>to" → cells
  const qint64 blockCells =
      qint64(beforeBlock->width()) * beforeBlock->height();
  for (qint64 i = 0; i < blockCells; ++i) {
    if (cancel && ((i & 0xFFFF) == 0) && cancel()) {
      job.error = tr("已取消");
      return false;
    }
    if ((i & 0x3FFFF) == 0 && progress)
      progress(blockCells > 0 ? 100.0 * i / blockCells : 0.0,
               QStringLiteral("scan"));
    const bool nodataBefore = beforeBlock->isNoData(i);
    const bool nodataAfter = afterBlock->isNoData(i);
    if (nodataBefore && nodataAfter)
      continue;
    ++total;
    const int codeBefore =
        nodataBefore ? -9999 : int(std::round(beforeBlock->value(i)));
    const int codeAfter = nodataAfter ? -9999 : int(std::round(afterBlock->value(i)));
    if (codeBefore == codeAfter) {
      ++unchanged;
      continue;
    }
    ++changed;
    matrix[QStringLiteral("%1>%2").arg(codeBefore).arg(codeAfter)]++;
  }
  QVariantList codeMatrix;
  for (auto it = matrix.cbegin(); it != matrix.cend(); ++it)
    codeMatrix << QVariantMap{{"transition", it.key()},
                              {"cells", QVariant::fromValue(it.value())}};
  QVariantMap out{{"method", QStringLiteral("cell_diff")},
                  {"old_version", job.oldVersionId},
                  {"new_version", job.newVersionId},
                  {"cells_changed", QVariant::fromValue(changed)},
                  {"cells_unchanged", QVariant::fromValue(unchanged)},
                  {"total_cells", QVariant::fromValue(total)},
                  {"code_matrix", codeMatrix}};
  // 相面统计：两版本各自相面子版本的图斑数。图斑身份在重算后重新生成，
  // 不做跨版本一一匹配——空间对应以像元转移矩阵为准。
  const auto polygonCount = [&opener](const QVector<CatalogVersion> &children) {
    for (const auto &cv : children) {
      const auto hold = mapLayerHandle(opener(cv));
      auto *layer = qobject_cast<QgsVectorLayer *>(hold.get());
      return layer ? int(layer->featureCount()) : -1;
    }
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
    return attributionLayer(version.id);
  };
  hooks.openVersionLayer = [](const QString &projectDir,
                              const CatalogVersion &version) -> std::shared_ptr<QObject> {
    return openVersionLayer(projectDir, version);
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
