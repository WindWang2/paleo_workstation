// 层：功能
// MappingImpactAnalyzer 的工程上下文、prepare/commit/start 与重算执行编排。
// QGIS 类型恢复与像元/图斑计算保留在既有 qgis-spread 债面 TU
// mappingworkbench_impact.cpp；本 TU 不直接出现 Qgs 符号。
#include "mappingimpactanalyzer.h"
#include "../catalog/datacatalog.h"

#include "../io/atomicwrite.h"
#include "../services/jobrunner.h"
#include "../services/paleotaskservice.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QUuid>

namespace {

constexpr int kImpactMaxProducts = 64;

void fail(QString *error, const QString &text) {
  if (error)
    *error = text;
}

// commit 期输入版本核对：live 目录里的版本与快照完全一致才发布。版本本应
// 不可变，但 updateVersionExtra 可就地改 extra（revision 同步前进）；逐字段
// 比对把「分析期间输入被动过」显式拦下，不靠 revision 单一信号。
bool versionMatches(const DataCatalog *cat, const CatalogVersion &snapshot) {
  const auto live = cat->versionById(snapshot.id);
  return live.id == snapshot.id && live.assetId == snapshot.assetId &&
         live.versionNumber == snapshot.versionNumber &&
         live.stage == snapshot.stage && live.managed == snapshot.managed &&
         live.path == snapshot.path && live.fileName == snapshot.fileName &&
         live.sha256 == snapshot.sha256 &&
         live.parentVersionIds == snapshot.parentVersionIds &&
         live.extra == snapshot.extra;
}

} // namespace

MappingImpactAnalyzer::MappingImpactAnalyzer(QObject *parent)
    : QObject(parent) {}

MappingImpactAnalyzer::~MappingImpactAnalyzer() {
  if (m_impactRunner)
    m_impactRunner->requestCancel();
  if (m_compareRunner)
    m_compareRunner->requestCancel();
}

void MappingImpactAnalyzer::setHooks(const Hooks &hooks) {
  m_hooks = hooks;
}

void MappingImpactAnalyzer::bind(CatalogQuery catalog,
                                 const QString &projectDir) {
  if (m_impactRunner)
    m_impactRunner->requestCancel();
  if (m_compareRunner)
    m_compareRunner->requestCancel();
  ++m_generation;
  m_catalog = catalog;
  m_projectDir = projectDir;
}

MappingImpactAnalyzer::VersionLayerOpener
MappingImpactAnalyzer::ownerOpener(const QString &projectDir) const {
  if (m_hooks.ownerLayer)
    return m_hooks.ownerLayer;
  const auto factory = m_hooks.openVersionLayer;
  return [factory, projectDir](const CatalogVersion &v) -> std::shared_ptr<QObject> {
    if (!factory)
      return {};
    return factory(projectDir, v);
  };
}

QVariantMap MappingImpactAnalyzer::analyzeImpact(const QVariantMap &change,
                                            QString *error) {
  ImpactJob job;
  if (!prepareImpactJob(change, QString(), job, error))
    return {};
  // 同步路径（测试壳/无任务服务）：图层经宿主注入的 GUI 线程 LRU
  // 打开——与历史行为一致（缓存跨操作保活）；无 owner hook 时退化当次打开。
  const auto opener = ownerOpener(job.dir);
  if (!computeImpactWith(job, {}, {}, opener)) {
    fail(error, job.error);
    return {};
  }
  writeImpactReport(job);
  return job.result;
}

bool MappingImpactAnalyzer::prepareImpactJob(const QVariantMap &change,
                                        const QString &layerId,
                                        ImpactJob &job, QString *error) {
  job = ImpactJob{};
  job.dir = m_projectDir;
  job.change = change;
  job.layerId = layerId;
  job.catalog = m_catalog;
  job.generation = m_generation;
  if (!m_catalog || !m_catalog->isOpen() || m_projectDir.isEmpty()) {
    fail(error, tr("请先打开工程再分析影响"));
    return false;
  }
  job.revision = m_catalog->catalogRevision();
  const QString kind = change.value("kind").toString();
  const QString before = change.value("before_version_id").toString();
  const QString after = change.value("after_version_id").toString();
  job.kind = kind;
  job.before = before;
  job.after = after;
  job.beforeSnapshot = m_catalog->versionById(before);
  job.afterSnapshot = m_catalog->versionById(after);
  if (kind.isEmpty()) {
    fail(error, tr("影响分析需要变化类型"));
    return false;
  }
  if (kind == QLatin1String("input_version") &&
      (before.isEmpty() || after.isEmpty())) {
    fail(error, tr("输入版本变化需要 before/after 版本号"));
    return false;
  }
  QVariantMap out{{"kind", kind},
                  {"source_before_version", before},
                  {"source_after_version", after},
                  {"horizon", change.value("horizon")},
                  {"analysis_method",
                   kind == QLatin1String("input_version")
                       ? QStringLiteral("deterministic_cell_replay")
                       : QStringLiteral("lineage_potential")},
                  {"analyzed_at",
                   QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                  {"scope", change.value("detail")},
                  {"unresolved", QVariantList{}},
                  {"direct_products", QVariantList{}},
                  {"potential_products", QVariantList{}},
                  {"determined", QVariantList{}}};
  // 血缘事实：变化的版本（或约束消费方）的下游闭包。
  QStringList seeds;
  if (kind == QLatin1String("input_version")) {
    seeds << before;
  } else if (kind == QLatin1String("constraint_edited")) {
    // 约束库不在 catalog 版本体系内：按回执反查实际消费过这些约束的版本。
    const auto ids = change.value("constraint_ids").toStringList();
    QSet<QString> wanted(ids.cbegin(), ids.cend());
    if (wanted.isEmpty()) {
      // 无具体 id：所有带约束回执的单因素版本都视为潜在受影响。
      for (const auto &v : m_catalog->versions())
        if (v.extra.contains("constraints_consumed"))
          seeds << v.id;
    } else {
      for (const auto &v : m_catalog->versions()) {
        for (const auto &entry : v.extra.value("constraints_consumed").toList()) {
          if (wanted.contains(entry.toMap().value("id").toString())) {
            seeds << v.id;
            break;
          }
        }
      }
    }
    if (seeds.isEmpty()) {
      out.insert("message", tr("没有成果实际消费过这些约束（修改未被使用的证据不产生下游影响）"));
    }
  } else if (!before.isEmpty()) {
    seeds << before;
  } else {
    fail(error, tr("该变化类型需要版本号"));
    return false;
  }
  QStringList downstream;
  for (const auto &seed : seeds)
    for (const auto &v : m_catalog->downstreamClosure(seed))
      downstream << v.id;
  downstream.removeDuplicates();
  if (downstream.size() > kImpactMaxProducts) {
    downstream = downstream.mid(0, kImpactMaxProducts);
    out.insert("truncated", true);
  }
  QVariantList direct;
  for (const auto &vid : downstream) {
    const auto v = m_catalog->versionById(vid);
    if (v.id.isEmpty())
      continue;
    direct << QVariantMap{{"version_id", vid},
                          {"kind", v.extra.value("kind")},
                          {"title", v.extra.value("title")}};
    // 下游成果快照：元数据 + determined 候选的冻结输入/替换输入版本 +
    // 图斑归属子层。compute 不再回读目录（跨线程读被拒且属 UB）。
    ImpactJob::Product product;
    product.versionId = vid;
    product.extra = v.extra;
    if (v.extra.value("kind").toString() == QLatin1String("composed_facies")) {
      if (kind == QLatin1String("input_version") &&
          !v.parentVersionIds.contains(before))
        product.potentialReason = tr("间接下游：无法局部证明空间影响");
      else if (kind != QLatin1String("input_version"))
        product.potentialReason = tr("上游单因素需重算后才能确定空间影响");
      else {
        product.candidate = true;
        product.facies = v.extra.value("facies").toList();
        for (const auto &t : v.extra.value("thresholds").toList())
          product.thresholds << t.toDouble();
        product.grid = paleo::attribution::frozenGridFromExtra(v.extra);
        // base = 冻结原版本；sub = before→after 替换后的重算口径。两张表
        // 必须分开：同一替换表会让两侧重放完全相同，diff 恒为零。
        const QHash<QString, QString> identity;
        const QHash<QString, QString> sub{{before, after}};
        const auto fill = [this](const QVariantList &ordered,
                                 const QHash<QString, QString> &substitute,
                                 QList<ImpactJob::Input> *inputs) {
          for (const auto &entryValue : ordered) {
            const auto entry = entryValue.toMap();
            ImpactJob::Input input;
            input.layerId = entry.value("layer_id").toString();
            input.versionId = entry.value("version_id").toString();
            input.priority = entry.value("priority").toInt();
            input.effectiveId =
                substitute.value(input.versionId, input.versionId);
            input.effective = m_catalog->versionById(input.effectiveId);
            *inputs << input;
          }
        };
        const auto ordered = v.extra.value("ordered_inputs").toList();
        fill(ordered, identity, &product.baseInputs);
        fill(ordered, sub, &product.subInputs);
        product.ordered = !ordered.isEmpty();
        if (!product.ordered)
          product.frozenUnresolved << QVariantMap{
              {"reason", tr("成果缺少 ordered_inputs 冻结记录，无法重放")}};
        // 变化像元 → 相面图斑归属（有界）：下游闭包内全部相面与人工编辑
        // 成果（解释/复核记录保存在 edited_facies 后代版本，X7）。
        for (const auto &cv : m_catalog->downstreamClosure(vid)) {
          const auto childKind = cv.extra.value("kind").toString();
          if (childKind == QLatin1String("facies_polygons") ||
              childKind == QLatin1String("edited_facies"))
            product.children << cv;
        }
      }
    }
    job.products << product;
  }
  out.insert("direct_products", direct);
  // 元数据级输出（骨架/直接依赖/截断/无消费提示）就此定稿；determined 与
  // compute 期分类的 potential/unresolved 由 computeImpactWith 收口。
  job.result = out;
  return true;
}

void MappingImpactAnalyzer::writeImpactReport(ImpactJob &job) const {
  // 历史快照：固定版本对的完整报告落盘（不建立在当前活动图层上）。
  if (QDir().mkpath(job.dir + "/artifacts/reports")) {
    QJsonDocument doc(QJsonObject::fromVariantMap(job.result));
    const auto path = job.dir + "/artifacts/reports/impact-" +
                      QUuid::createUuid().toString(QUuid::WithoutBraces).left(8) +
                      ".json";
    // 原子整写并校验：写失败（磁盘满等）不得对外宣称 report_path 可用。
    QString writeErr;
    if (paleo::writeJsonAtomic(path, doc, &writeErr))
      job.result.insert("report_path", path);
    else
      qWarning() << "impact report write failed:" << writeErr;
  }
}

bool MappingImpactAnalyzer::commitImpact(ImpactJob &job, QString *error) {
  // 先看工程代次，再看 worker 成败：finished 已排队但 rebind 先到的窄窗里，
  // 旧工程的失败串同样不得回投到新工程上下文。
  const bool stale = m_catalog.isNull() || job.catalog.isNull() ||
                     m_catalog.data() != job.catalog.data() ||
                     m_projectDir != job.dir || m_generation != job.generation;
  if (stale) {
    const auto message = tr("工程已切换，影响分析结果已丢弃");
    fail(error, message);
    emit impactAnalysisReady({}, message);
    return false;
  }
  if (!job.error.isEmpty()) {
    fail(error, job.error);
    emit impactAnalysisReady({}, job.error);
    return false;
  }
  if (m_catalog->catalogRevision() != job.revision) {
    const auto message = tr("工程目录已变化（修订 %1 → %2），影响分析结果已过期，请重新分析")
                             .arg(job.revision)
                             .arg(m_catalog->catalogRevision());
    fail(error, message);
    emit impactAnalysisReady({}, message);
    return false;
  }
  if (!versionMatches(m_catalog, job.beforeSnapshot) ||
      !versionMatches(m_catalog, job.afterSnapshot)) {
    const auto message = tr("输入版本已变化，影响分析结果已过期，请重新分析");
    fail(error, message);
    emit impactAnalysisReady({}, message);
    return false;
  }
  writeImpactReport(job);
  emit impactAnalysisReady(job.result, QString());
  return true;
}

bool MappingImpactAnalyzer::startImpactAnalysis(const QString &layerId,
                                           const QString &horizon,
                                           QString *error,
                                           PaleoTaskService *tasks) {
  if (!m_catalog || !m_catalog->isOpen() || m_projectDir.isEmpty()) {
    fail(error, tr("请先打开工程再分析影响"));
    return false;
  }
  if (!tasks) {
    fail(error, tr("后台影响分析需要任务服务"));
    return false;
  }
  // X13 版本对解析（同 analyzeLayerVersionImpact 的口径，GUI 线程完成）。
  const auto after = m_hooks.versionForLayer
                         ? m_hooks.versionForLayer(layerId)
                         : CatalogVersion{};
  if (after.id.isEmpty()) {
    fail(error, tr("所选图件尚未登记到数据管理"));
    return false;
  }
  QString before;
  int beforeNumber = 0;
  for (const auto &v : m_catalog->versionsForAsset(after.assetId)) {
    if (v.versionNumber < after.versionNumber && v.versionNumber > beforeNumber) {
      before = v.id;
      beforeNumber = v.versionNumber;
    }
  }
  if (before.isEmpty()) {
    fail(error, tr("该图件只有单一版本，没有可分析的版本变化"));
    return false;
  }
  auto job = std::make_shared<ImpactJob>();
  if (!prepareImpactJob({{QStringLiteral("kind"),
                          QStringLiteral("input_version")},
                         {QStringLiteral("before_version_id"), before},
                         {QStringLiteral("after_version_id"), after.id},
                         {QStringLiteral("horizon"), horizon}},
                        layerId, *job, error))
    return false;
  if (!m_impactRunner)
    m_impactRunner = std::make_unique<paleo::jobs::JobRunner<ImpactJob>>(this);
  m_impactRunner->setTaskService(tasks);
  if (m_impactRunner->busy()) {
    fail(error, tr("已有影响分析任务在进行"));
    return false;
  }
  const auto layerFactory = m_hooks.openVersionLayer;
  paleo::jobs::JobRunner<ImpactJob>::Callbacks cb;
  cb.compute = [layerFactory](ImpactJob &j, const std::function<bool()> &cancel,
                  const std::function<void(double, const QString &)> &progress) {
    // worker 图层面：版本 id → 本作业局部缓存（compute 结束随缓存析构），
    // 不触碰 owner 线程 LRU 与 live catalog。factory 必须是不捕获宿主的纯打开器。
    QHash<QString, std::shared_ptr<QObject>> local;
    const VersionLayerOpener workerOpener = [&local, &j, layerFactory](const CatalogVersion &v) {
      if (const auto hit = local.value(v.id))
        return hit;
      const auto layer =
          layerFactory ? layerFactory(j.dir, v) : std::shared_ptr<QObject>();
      if (layer)
        local.insert(v.id, layer);
      return layer;
    };
    return computeImpactWith(j, cancel, progress, workerOpener);
  };
  cb.commit = [this](ImpactJob &j, QString *err) { return commitImpact(j, err); };
  cb.onDropped = [this](ImpactJob &, paleo::jobs::DropReason reason) {
    // 取消/过期丢弃：不发布任何结果（半成品不登记成报告）。
    if (reason == paleo::jobs::DropReason::PrepareFailed)
      return; // 启动失败由 start 的同步 error 上报
    emit impactAnalysisReady(
        {}, reason == paleo::jobs::DropReason::Cancelled
                          ? tr("影响分析已取消")
                          : tr("影响分析已过期（工程已切换），结果未发布"));
  };
  return m_impactRunner->start(tr("影响分析（重放冻结输入）"), job, cb,
                               job->layerId) != nullptr;
}

bool MappingImpactAnalyzer::impactAnalysisBusy() const {
  return m_impactRunner && m_impactRunner->busy();
}

void MappingImpactAnalyzer::cancelImpactAnalysis() {
  if (m_impactRunner)
    m_impactRunner->requestCancel();
}

QVariantMap MappingImpactAnalyzer::executeRecompute(const QVariantMap &plan,
                                               QString *error,
                                               bool taskMode) {
  if (!m_catalog || !m_catalog->isOpen()) {
    fail(error, tr("请先打开工程再执行重算"));
    return {};
  }
  const auto binding = plan.value("binding").toMap();
  if (binding.isEmpty()) {
    fail(error, tr("计划缺少影响报告绑定，请重新分析"));
    return {};
  }
  // X5：input_version 报告绑定「分析时刻的 after = 输入资产当前版本」；
  // 输入又前进则报告过期，整个计划拒绝执行（未启动任何编图）。
  if (binding.value("kind").toString() == QLatin1String("input_version")) {
    const auto assetId = binding.value("source_asset_id").toString();
    const auto after = binding.value("source_after_version").toString();
    const auto current = m_catalog->currentVersion(assetId).id;
    if (current != after) {
      fail(error, tr("影响报告已过期：输入已更新到 %1，请重新分析影响")
                      .arg(current.isEmpty() ? tr("（输入资产已删除）")
                                             : current));
      return {};
    }
  }
  QVariantMap result{
      {"started_at", QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
      {"results", QVariantList{}}};
  QVariantList results;
  bool sawTaskStart = false;
  for (const auto &value : plan.value("entries").toList()) {
    const auto entry = value.toMap();
    const auto vid = entry.value("target_version").toString();
    const auto horizon = entry.value("horizon").toString();
    const auto mode = entry.value("mode").toString();
    const auto reason = entry.value("reason").toString();
    QVariantMap row{{"target_version", vid}, {"mode", mode}};
    const auto target = m_catalog->versionById(vid);
    if (target.id.isEmpty()) {
      row.insert("ok", false);
      row.insert("error", tr("目标成果版本已不在目录"));
      results << row;
      continue;
    }
    // 输入当前版本仍须与计划一致——计划外上游又变了等于分析过期。
    QString staleError;
    for (const auto &inputValue : entry.value("inputs").toList()) {
      const auto input = inputValue.toMap();
      const auto fv =
          m_catalog->versionById(input.value("frozen_version").toString());
      const QString actual =
          fv.id.isEmpty() ? QString()
                          : m_catalog->currentVersion(fv.assetId).id;
      if (actual != input.value("current_version").toString()) {
        staleError =
            tr("计划已过期：输入 %1 的当前版本已变化，请重新分析影响")
                .arg(input.value("layer_id").toString());
        break;
      }
    }
    if (!staleError.isEmpty()) {
      row.insert("ok", false);
      row.insert("stale", true);
      row.insert("error", staleError);
      results << row;
      continue;
    }
    // 无需执行的条目如实跳过——not ok、不启动编图、不产生新版本。
    if (mode == QLatin1String("no_change") ||
        mode == QLatin1String("blocked_upstream")) {
      row.insert("ok", false);
      row.insert("skipped", true);
      row.insert("reason", reason);
      results << row;
      continue;
    }
    // 幂等续跑：已有同一来源的重算成果（同 after 版本 + 同计划输入版本）
    // → 如实报已完成。任务模式下「再按一次继续」不再伪造第二次执行。
    QStringList plannedInputs;
    for (const auto &inputValue : entry.value("inputs").toList())
      plannedInputs << inputValue.toMap().value("current_version").toString();
    // PW-145：输入顺序决定综合优先级（ordered_inputs）——按序比较，不排序；
    // 计划参数也必须与成果存档的算法参数一致，否则不是「同一计划」。
    const QVariantMap plannedParams = entry.value("parameters").toMap();
    QString alreadyDone;
    for (const auto &cv : m_catalog->versions()) {
      if (cv.extra.value("kind").toString() != QLatin1String("composed_facies"))
        continue;
      const auto provenance = cv.extra.value("recompute_provenance").toMap();
      if (provenance.value("recompute_of").toString() != vid ||
          provenance.value("source_after_version").toString() !=
              binding.value("source_after_version").toString())
        continue;
      QStringList actual;
      for (const auto &inputValue : cv.extra.value("ordered_inputs").toList())
        actual << inputValue.toMap().value("version_id").toString();
      if (actual != plannedInputs)
        continue;
      const QVariantMap stored = cv.extra.value("algorithm_parameters").toMap();
      // 参数等集合比较（#811-1）：只遍历计划侧是单向的——成果档里多出的键
      // （例如后续版本新增的算法参数）不会被发现，于是「参数其实不同」的成果
      // 被误判为同一计划，幂等续报 already_done 而不重算。两个方向都查。
      bool sameParams = true;
      for (auto it = plannedParams.cbegin(); it != plannedParams.cend(); ++it) {
        if (it.key() == QLatin1String("recompute"))
          continue;
        // ordered_inputs 是计划携带的冻结旧版本快照，成果存档里是重算当次的
        // 新输入——输入身份已由上方 actual/plannedInputs 按序列表比对，参数
        // 快照不重复当输入比对（否则幂等命中永不成立）。
        if (it.key() == QLatin1String("ordered_inputs"))
          continue;
        if (stored.value(it.key()) != it.value()) {
          sameParams = false;
          break;
        }
      }
      if (sameParams) {
        for (auto it = stored.cbegin(); it != stored.cend(); ++it) {
          // 反向同口径：ordered_inputs 已按序比对过输入身份，不重复当参数比。
          if (it.key() == QLatin1String("recompute") ||
              it.key() == QLatin1String("ordered_inputs"))
            continue;
          if (!plannedParams.contains(it.key()) ||
              plannedParams.value(it.key()) != it.value()) {
            sameParams = false;
            break;
          }
        }
      }
      if (sameParams)
        alreadyDone = cv.id;
    }
    if (!alreadyDone.isEmpty()) {
      row.insert("ok", true);
      row.insert("already_done", true);
      row.insert("new_version", alreadyDone);
      row.insert("reason", tr("该计划已执行完成，成果版本已存在"));
      results << row;
      continue;
    }
    QStringList layerIds;
    auto params = entry.value("parameters").toMap();
    // 重算血缘写进参数 → commitCompose 落成 recompute_provenance 并存档
    //（X13 后可从成果反查「它替代了哪一版」）。
    params.insert("recompute",
                  QVariantMap{{"recompute_of", vid},
                              {"impact_report",
                               binding.value("report_path",
                                             plan.value("impact_report"))},
                              {"source_before_version",
                               binding.value("source_before_version")},
                              {"source_after_version",
                               binding.value("source_after_version")},
                              {"plan_created_at", plan.value("created_at")}});
    for (const auto &inputValue : entry.value("inputs").toList()) {
      const auto input = inputValue.toMap();
      // rerun_layer_id（当前版本的 product 声明）优先；旧计划条目回退到原
      // layer_id。
      const auto layerId = input.contains(QStringLiteral("rerun_layer_id"))
                               ? input.value("rerun_layer_id").toString()
                               : input.value("layer_id").toString();
      if (!layerId.isEmpty())
        layerIds << layerId;
    }
    if (layerIds.isEmpty()) {
      row.insert("ok", false);
      row.insert("error", tr("计划条目缺少输入图层"));
      results << row;
      continue;
    }
    QString startError;
    // 复用现有综合编图入口：同参数、当前输入版本 → 生成新版本，
    // 绝不覆盖历史版本；任务模式下异步，完成后走既有 productReady 链。
    // 任务模式下 compose runner 单飞：首个条目启动后其余条目如实报
    // 「请等待完成」，不伪装成已排队。
    if (taskMode && sawTaskStart) {
      row.insert("ok", false);
      row.insert("async", true);
      row.insert("error", tr("任务模式下逐条重算：请等待上一条完成后再次执行"));
      results << row;
      continue;
    }
    bool started = false;
    if (m_hooks.startCompose) {
      started = m_hooks.startCompose(horizon, layerIds, params, &startError);
    } else if (startError.isEmpty()) {
      startError = tr("综合编图工作流未绑定");
    }
    if (started && taskMode)
      sawTaskStart = true;
    row.insert("ok", started);
    row.insert("async", taskMode);
    row.insert(started ? "reason" : "error",
               started ? reason : startError);
    results << row;
  }
  result.insert("results", results);
  return result;
}

QVariantMap MappingImpactAnalyzer::compareVersions(const QString &oldVersionId,
                                              const QString &newVersionId,
                                              QString *error) {
  CompareJob job;
  if (!prepareVersionCompare(oldVersionId, newVersionId, QString(), job, error))
    return {};
  // 同步路径：图层经宿主注入的 owner LRU 打开（与历史行为一致）。
  const auto opener = ownerOpener(job.dir);
  if (!computeVersionCompareWith(job, {}, {}, opener)) {
    fail(error, job.error);
    return {};
  }
  return job.result;
}

bool MappingImpactAnalyzer::prepareVersionCompare(const QString &oldVersionId,
                                             const QString &newVersionId,
                                             const QString &layerId,
                                             CompareJob &job, QString *error) {
  job = CompareJob{};
  if (!m_catalog) {
    fail(error, tr("目录未绑定"));
    return false;
  }
  job.dir = m_projectDir;
  job.layerId = layerId;
  job.catalog = m_catalog;
  job.generation = m_generation;
  job.revision = m_catalog->catalogRevision();
  job.oldVersionId = oldVersionId;
  job.newVersionId = newVersionId;
  job.oldVersion = m_catalog->versionById(oldVersionId);
  job.newVersion = m_catalog->versionById(newVersionId);
  if (job.oldVersion.id.isEmpty() || job.newVersion.id.isEmpty()) {
    fail(error, tr("对比需要两个可读的栅格成果版本"));
    return false;
  }
  // 相面计数子层快照（worker 不回读目录）。
  const auto polygonChildren = [this](const QString &vid) {
    QVector<CatalogVersion> out;
    for (const auto &cv : m_catalog->downstreamClosure(vid))
      if (cv.extra.value("kind").toString() == QLatin1String("facies_polygons"))
        out << cv;
    return out;
  };
  job.oldPolygons = polygonChildren(oldVersionId);
  job.newPolygons = polygonChildren(newVersionId);
  return true;
}

void MappingImpactAnalyzer::writeCompareReport(QVariantMap *out) const {
  if (!out)
    return;
  // 对比报告落盘：与影响报告同一目录约定。写失败不伪造 report_path，
  // 但也不把计算结果本身改判失败（与提取前口径一致）。
  if (QDir().mkpath(m_projectDir + "/artifacts/reports")) {
    const auto path = m_projectDir + "/artifacts/reports/compare-" +
                      QUuid::createUuid().toString(QUuid::WithoutBraces).left(8) +
                      ".json";
    QString writeErr;
    if (paleo::writeJsonAtomic(path, QJsonDocument(QJsonObject::fromVariantMap(*out)), &writeErr))
      out->insert("report_path", path);
    else
      qWarning() << "compare report write failed:" << writeErr;
  }
}

bool MappingImpactAnalyzer::commitVersionCompare(CompareJob &job, QString *error) {
  // 同 commitImpact：工程代次优先于 worker 失败串，堵住 finished 已排队但
  // rebind 先到的跨工程回投窄窗。
  const bool staleContext = m_catalog.isNull() || job.catalog.isNull() ||
                            m_catalog.data() != job.catalog.data() ||
                            m_projectDir != job.dir ||
                            m_generation != job.generation;
  if (staleContext) {
    const auto message = tr("工程已切换，版本对比结果已丢弃");
    fail(error, message);
    emit versionCompareReady({}, message);
    return false;
  }
  if (!job.error.isEmpty()) {
    fail(error, job.error);
    emit versionCompareReady({}, job.error);
    return false;
  }
  if (m_catalog->catalogRevision() != job.revision ||
      !versionMatches(m_catalog, job.oldVersion) ||
      !versionMatches(m_catalog, job.newVersion)) {
    const auto message = tr("工程目录或对比版本已变化，对比结果已过期，请重新对比");
    fail(error, message);
    emit versionCompareReady({}, message);
    return false;
  }
  QVariantMap out = job.result;
  writeCompareReport(&out);
  job.result = out;
  emit versionCompareReady(out, QString());
  return true;
}

bool MappingImpactAnalyzer::startVersionCompare(const QString &layerId,
                                            QString *error,
                                            PaleoTaskService *tasks) {
  if (!m_catalog || !m_catalog->isOpen()) {
    fail(error, tr("请先打开工程再对比"));
    return false;
  }
  if (!tasks) {
    fail(error, tr("后台版本对比需要任务服务"));
    return false;
  }
  // 血统解析（compareWithRecomputeSource 的口径，GUI 线程完成）。
  const auto composedId = m_hooks.composedAncestorVersion
                              ? m_hooks.composedAncestorVersion(layerId)
                              : QString();
  if (composedId.isEmpty()) {
    fail(error, tr("该图件没有综合编图计算血统"));
    return false;
  }
  const auto composed = m_catalog->versionById(composedId);
  const auto provenance = composed.extra.value("recompute_provenance").toMap();
  const auto oldId = provenance.value("recompute_of").toString();
  if (oldId.isEmpty()) {
    fail(error, tr("该成果不是受控重算产物，无可对比的旧版本"));
    return false;
  }
  auto job = std::make_shared<CompareJob>();
  if (!prepareVersionCompare(oldId, composedId, layerId, *job, error))
    return false;
  if (!m_compareRunner)
    m_compareRunner = std::make_unique<paleo::jobs::JobRunner<CompareJob>>(this);
  m_compareRunner->setTaskService(tasks);
  if (m_compareRunner->busy()) {
    fail(error, tr("已有版本对比任务在进行"));
    return false;
  }
  const auto layerFactory = m_hooks.openVersionLayer;
  paleo::jobs::JobRunner<CompareJob>::Callbacks cb;
  cb.compute = [layerFactory](CompareJob &j, const std::function<bool()> &cancel,
                  const std::function<void(double, const QString &)> &progress) {
    QHash<QString, std::shared_ptr<QObject>> local;
    const VersionLayerOpener workerOpener = [&local, &j, layerFactory](const CatalogVersion &v) {
      if (const auto hit = local.value(v.id))
        return hit;
      const auto layer =
          layerFactory ? layerFactory(j.dir, v) : std::shared_ptr<QObject>();
      if (layer)
        local.insert(v.id, layer);
      return layer;
    };
    return computeVersionCompareWith(j, cancel, progress, workerOpener);
  };
  cb.commit = [this](CompareJob &j, QString *err) { return commitVersionCompare(j, err); };
  cb.onDropped = [this](CompareJob &, paleo::jobs::DropReason reason) {
    if (reason == paleo::jobs::DropReason::PrepareFailed)
      return;
    emit versionCompareReady(
        {}, reason == paleo::jobs::DropReason::Cancelled
                          ? tr("版本对比已取消")
                          : tr("版本对比已过期（工程已切换），结果未发布"));
  };
  return m_compareRunner->start(tr("成果版本对比（像元级 diff）"), job, cb,
                                job->layerId) != nullptr;
}

bool MappingImpactAnalyzer::versionCompareBusy() const {
  return m_compareRunner && m_compareRunner->busy();
}

void MappingImpactAnalyzer::cancelVersionCompare() {
  if (m_compareRunner)
    m_compareRunner->requestCancel();
}

QVariantMap MappingImpactAnalyzer::analyzeLayerVersionImpact(
    const QString &layerId, const QString &horizon, QString *error) {
  if (!m_catalog || !m_catalog->isOpen()) {
    fail(error, tr("请先打开工程再分析影响"));
    return {};
  }
  // 所选图件 = 变化后的版本；同资产的上一版 = 变化前（X13：从视图移入）。
  const auto after = m_hooks.versionForLayer
                         ? m_hooks.versionForLayer(layerId)
                         : CatalogVersion{};
  if (after.id.isEmpty()) {
    fail(error, tr("所选图件尚未登记到数据管理"));
    return {};
  }
  QString before;
  int beforeNumber = 0;
  for (const auto &v : m_catalog->versionsForAsset(after.assetId)) {
    if (v.versionNumber < after.versionNumber &&
        v.versionNumber > beforeNumber) {
      before = v.id;
      beforeNumber = v.versionNumber;
    }
  }
  if (before.isEmpty()) {
    fail(error, tr("该图件只有单一版本，没有可分析的版本变化"));
    return {};
  }
  return analyzeImpact(
      {{"kind", QStringLiteral("input_version")},
       {"before_version_id", before},
       {"after_version_id", after.id},
       {"horizon", horizon}},
      error);
}

QVariantMap MappingImpactAnalyzer::compareWithRecomputeSource(const QString &layerId,
                                                         QString *error) {
  if (!m_catalog || !m_catalog->isOpen()) {
    fail(error, tr("请先打开工程再对比"));
    return {};
  }
  const auto composedId = m_hooks.composedAncestorVersion
                              ? m_hooks.composedAncestorVersion(layerId)
                              : QString();
  if (composedId.isEmpty()) {
    fail(error, tr("该图件没有综合编图计算血统"));
    return {};
  }
  const auto composed = m_catalog->versionById(composedId);
  const auto provenance = composed.extra.value("recompute_provenance").toMap();
  const auto oldId = provenance.value("recompute_of").toString();
  if (oldId.isEmpty()) {
    fail(error, tr("该成果不是受控重算产物，无可对比的旧版本"));
    return {};
  }
  auto out = compareVersions(oldId, composedId, error);
  if (out.isEmpty())
    return {};
  writeCompareReport(&out);
  return out;
}
