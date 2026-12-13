// 层：功能
// MappingComposeService 的工程上下文、prepare/commit/start 编排。宿主地图图层
// 恢复与像元融合计算保留在既有 qgis-spread 债面 TU mappingworkbench_compose.cpp；
// 本 TU 不直接出现宿主地图 API 符号。
#include "mappingcomposeservice.h"

#include "../catalog/datacatalog.h"
#include "../domain/faciestaxonomy.h"
#include "../domain/seismicclusterproduct.h"
#include "../domain/singlefactorrequest.h"
#include "../services/jobrunner.h"
#include "../services/paleotaskservice.h"

#include <QDir>
#include <QFile>
#include <QSet>
#include <QUuid>

namespace {

void fail(QString *error, const QString &text) {
  if (error)
    *error = text;
}

QString uid() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

} // namespace

MappingComposeService::MappingComposeService(QObject *parent)
    : QObject(parent) {}

MappingComposeService::~MappingComposeService() {
  if (m_composeRunner)
    m_composeRunner->requestCancel();
}

void MappingComposeService::setHooks(const Hooks &hooks) {
  m_hooks = hooks;
}

void MappingComposeService::bind(CatalogQuery catalog, const QString &projectDir) {
  if (m_composeRunner)
    m_composeRunner->requestCancel();
  ++m_generation;
  m_catalog = catalog;
  m_projectDir = projectDir;
}

bool MappingComposeService::prepareCompose(const QString &h, const QStringList &ids,
                                           const QVariantMap &params,
                                           ComposeJob &job, QString *error) {
  if (!m_catalog || !m_catalog->isOpen() || m_projectDir.isEmpty()) {
    fail(error, tr("请先打开可写工程"));
    return false;
  }
  if (!m_hooks.ready) {
    fail(error, tr("综合编图工作流未绑定"));
    return false;
  }
  if (!m_hooks.ready(h, error))
    return false;
  if (QSet<QString>(ids.cbegin(), ids.cend()).size() != ids.size()) {
    fail(error, tr("编图输入不能重复，请检查优先级列表"));
    return false;
  }
  if (ids.isEmpty()) {
    fail(error, tr("请选择编图输入，列表从上到下为优先级"));
    return false;
  }
  if (!m_hooks.facies || !m_hooks.declaration || !m_hooks.inputSnapshot ||
      !m_hooks.ensureInputVersion || !m_hooks.schemaVersion ||
      !m_hooks.saveFacies) {
    fail(error, tr("综合编图工作流未绑定"));
    return false;
  }

  job.horizon = h;
  job.ids = ids;
  job.params = params;
  job.dir = m_projectDir;
  job.catalog = m_catalog;
  job.generation = m_generation;
  if (!FaciesTaxonomy::normalize(m_hooks.facies(h), &job.facies, error))
    return false;
  QVariantList sources, orderedInputs;
  QStringList parents;
  QSet<QString> continuous;
  for (const auto &id : ids) {
    const auto d = m_hooks.declaration(id);
    if (d.horizon != h) {
      fail(error, tr("自动编图输入必须属于当前层位；其他层位可在参考窗口查看"));
      return false;
    }
    InputSnapshot input;
    if (!m_hooks.inputSnapshot(id, &input, error))
      return false;
    const auto version = m_hooks.ensureInputVersion(id, error);
    if (version.isEmpty())
      return false;
    parents << version;
    orderedInputs << QVariantMap{{"layer_id", id}, {"version_id", version},
                                {"priority", orderedInputs.size() + 1}};

    const auto v = m_catalog->versionById(version);
    const auto inputKind = v.extra.value("kind").toString();
    if (paleo::seismic::isRawClusterProduct(inputKind)) {
      fail(error, tr("请先给聚类面赋相，再用于编图"));
      return false;
    }
    const auto inputSource = v.extra.value("value_source").toString();
    if (paleo::singlefactor::rejectsQuantitativeUse(inputKind, inputSource)) {
      fail(error, tr("解释性制图工作场不能参与连续融合、分相或厚度统计"));
      return false;
    }
    if (id.startsWith("factor.") || v.extra.contains("factor_id") ||
        paleo::singlefactor::isAnalysisFactorRaster(inputKind, inputSource))
      continuous.insert(id);
    else if (v.extra.contains("facies")) {
      QVariantList inputSchema;
      if (!FaciesTaxonomy::normalize(v.extra.value("facies").toList(), &inputSchema, error))
        return false;
      if (inputSchema != job.facies) {
        fail(error, tr("输入三级相分类与当前层位定义不同，请使用对应版本的分类，或仅作为参考"));
        return false;
      }
    }
    const auto frozenId = v.extra.value("layer_id").toString();
    const auto frozen = frozenId.isEmpty() ? d : m_hooks.declaration(frozenId);
    sources << QVariantMap{{"source", frozen.source},
                           {"provider", input.provider},
                           {"type", frozen.type},
                           {"crs", input.crsWkt},
                           {"continuous", continuous.contains(id)}};
  }
  QList<double> thresholds;
  for (const auto &v : params.value("thresholds").toList()) {
    bool ok;
    double n = v.toDouble(&ok);
    if (!ok) {
      fail(error, tr("分相阈值必须为数字"));
      return false;
    }
    thresholds << n;
  }
  if (m_hooks.schemaVersion(h).isEmpty() &&
      !m_hooks.saveFacies(h, job.facies, error))
    return false;
  parents << m_hooks.schemaVersion(h);
  if (!QDir().mkpath(m_projectDir + "/artifacts/staging")) {
    fail(error, tr("无法创建暂存目录"));
    return false;
  }
  job.outputPath = m_projectDir + "/artifacts/staging/" + uid() + ".tif";
  job.params.insert("ordered_inputs", orderedInputs);
  job.params.insert("horizon", h);
  job.params.insert("crs", DataCatalog::localGridCrsWkt());
  job.sources = sources;
  job.parents = parents;
  job.thresholds = thresholds;
  return true;
}

bool MappingComposeService::commitCompose(ComposeJob &job, QString *error) {
  // 与批 3 同口径：工程代次优先于 worker 失败串，堵住 finished 已排队但
  // rebind 先到时把旧工程失败/成果串回投到新工程的窄窗。
  const bool staleContext = m_catalog.isNull() || job.catalog.isNull() ||
                            m_catalog.data() != job.catalog.data() ||
                            m_projectDir != job.dir ||
                            m_generation != job.generation;
  if (staleContext) {
    fail(error, tr("工程已切换，综合编图结果已丢弃"));
    return false;
  }
  if (!job.error.isEmpty()) {
    fail(error, job.error);
    return false;
  }
  for (const auto &parent : job.parents)
    if (m_catalog->versionById(parent).id.isEmpty()) {
      fail(error, tr("输入已删除，综合编图结果已丢弃"));
      return false;
    }
  if (!m_hooks.record) {
    fail(error, tr("综合编图工作流未绑定"));
    return false;
  }
  // 每输入实际胜出像元回执：计算事实（consumed），非地质支持关系。
  QVariantList receiptRows;
  const auto ordered = job.params.value("ordered_inputs").toList();
  for (int i = 0; i < job.ids.size() && i < job.receipt.winningCells.size(); ++i) {
    const auto entry = i < ordered.size() ? ordered[i].toMap() : QVariantMap();
    receiptRows << QVariantMap{
        {"layer_id", job.ids[i]},
        {"version_id", entry.value("version_id")},
        {"priority", entry.value("priority", i + 1)},
        {"won_cells", QVariant::fromValue(job.receipt.winningCells[i])}};
  }
  QVariantMap composeReceipt{{"inputs", receiptRows},
                             {"decided_cells", QVariant::fromValue(job.receipt.decidedCells)},
                             {"total_cells", QVariant::fromValue(job.receipt.totalCells)}};
  // X2：冻结编图网格——点输入 compose 无栅格定网格，重放必须按保存时
  // 网格逐像元复现；缺此记录的历史成果才退回按规则重建。
  const QVariantMap composeGrid{
      {"cols", job.receipt.cols},
      {"rows", job.receipt.rows},
      {"extent", QVariantList{job.receipt.xMin, job.receipt.yMin,
                              job.receipt.xMax, job.receipt.yMax}}};
  QVariantMap extra{
      {"method",
       "priority-first-valid; categorical-nearest; threshold-classification"},
      {"input_layers", job.ids},
      {"computational_parent_versions", job.parents},
      {"ordered_inputs", job.params.value("ordered_inputs")},
      {"compose_receipts", composeReceipt},
      {"compose_grid", composeGrid},
      {"crs", job.params.value("crs")},
      {"thresholds", job.params.value("thresholds")},
      {"facies", job.facies},
      {"classification_level", "micro_facies"}, {"facies_schema", "paleo_facies_hierarchy_v1"}};
  // 受控重算血缘（X13）：计划携带的 recompute 段落到版本 extra——成果从此
  // 能反查「它替代了哪一版、依据哪份影响报告」；不作为算法参数存档。
  auto storedParams = job.params;
  if (storedParams.contains("recompute")) {
    extra.insert("recompute_provenance", storedParams.value("recompute"));
    storedParams.remove("recompute");
  }
  extra.insert("algorithm_parameters", storedParams);
  job.productId = m_hooks.record(job.outputPath, job.horizon,
                                 tr("%1 综合相图").arg(job.horizon), job.parents,
                                 extra, job.fingerprint, error);
  return !job.productId.isEmpty();
}

QString MappingComposeService::compose(const QString &h, const QStringList &ids,
                                       const QVariantMap &params, QString *error) {
  if (!m_hooks.polygonize || !m_hooks.compute) {
    fail(error, tr("综合编图工作流未绑定"));
    return {};
  }
  ComposeJob job;
  if (!prepareCompose(h, ids, params, job, error))
    return {};
  if (!m_hooks.compute(job, {}, {}) || !commitCompose(job, error)) {
    QFile::remove(job.outputPath);
    if (!job.error.isEmpty())
      fail(error, job.error);
    return {};
  }
  // commitCompose 成功 = composed_facies 版本已落库、图层已上图（record 内
  // emit productReady → 视图 show）。紧随的转面失败只降级为「相面未生成」
  // 的后续提示，不得把整次编图混同为失败（#588 B.16）——返回值语义仍是
  // 相面 layerId，故如实回空串，但错误文案要点明编图本身已成功。
  const QString polygons = m_hooks.polygonize(job.productId, error);
  if (polygons.isEmpty()) {
    const QString why =
        (error && !error->isEmpty()) ? *error : job.error;
    fail(error, tr("综合相图已生成（%1），但自动转面失败：%2；可在相图页手动转面")
                   .arg(job.productId, why.isEmpty() ? tr("原因未知") : why));
    return {};
  }
  return polygons;
}

bool MappingComposeService::startCompose(const QString &h, const QStringList &ids,
                                         const QVariantMap &params, QString *error,
                                         PaleoTaskService *tasks) {
  if (busy()) {
    fail(error, tr("已有综合编图任务，请等待或在任务中心取消"));
    return false;
  }
  if (!tasks)
    return !compose(h, ids, params, error).isEmpty();
  using Runner = paleo::jobs::JobRunner<ComposeJob>;
  if (!m_composeRunner)
    m_composeRunner = std::make_unique<Runner>(this);
  m_composeRunner->setTaskService(tasks);
  if (m_composeRunner->busy()) {
    fail(error, tr("已有综合编图任务，请等待或在任务中心取消"));
    return false;
  }
  if (!m_hooks.compute) {
    fail(error, tr("综合编图工作流未绑定"));
    return false;
  }
  auto job = std::make_shared<ComposeJob>();
  if (!prepareCompose(h, ids, params, *job, error))
    return false;
  Runner::Callbacks cb;
  const auto compute = m_hooks.compute;
  cb.compute = [compute](ComposeJob &j, const paleo::jobs::CancelFn &cancel,
                         const paleo::jobs::ProgressFn &report) {
    return compute(j, cancel,
                   [report](double p) { report(p, "build"); });
  };
  cb.commit = [this](ComposeJob &j, QString *err) {
    if (!commitCompose(j, err)) {
      emit errorOccurred(err ? *err : j.error);
      return false;
    }
    QString polyError;
    // 与同步 compose() 同口径（#588 B.16）：编图已登记并上图，转面未启动
    // 只是后续产物缺失——报局部失败，仍判 committed。
    bool started = false;
    if (m_hooks.startPolygonize) {
      started = m_hooks.startPolygonize(j.productId, &polyError);
    } else {
      polyError = tr("综合编图工作流未绑定");
    }
    if (!started)
      emit errorOccurred(
          tr("综合相图已生成（%1），但自动转面未启动：%2；可在相图页手动转面")
              .arg(j.productId,
                   polyError.isEmpty() ? tr("原因未知") : polyError));
    return true;
  };
  cb.cleanup = [](ComposeJob &j) { QFile::remove(j.outputPath); };
  return m_composeRunner->start(tr("%1 综合编图").arg(h), job, cb) != nullptr;
}

bool MappingComposeService::busy() const {
  return m_composeRunner && m_composeRunner->busy();
}

void MappingComposeService::cancelCompose() {
  if (m_composeRunner)
    m_composeRunner->requestCancel();
}

MappingComposeService::ComposeJob::~ComposeJob() {
  if (!outputPath.isEmpty())
    QFile::remove(outputPath);
}
