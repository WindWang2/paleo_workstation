// 层：功能
// MappingPolygonizeService 的工程上下文、prepare/commit/start 编排。宿主地图
// 图层恢复与相栅格/聚类面地图代数保留在既有 qgs-audit/qgis-spread 债面 TU
// mappingworkbench_polygonize.cpp；本 TU 不直接出现宿主地图 API 符号。
#include "mappingpolygonizeservice.h"

#include "../catalog/datacatalog.h"
#include "../domain/singlefactorrequest.h"
#include "../services/jobrunner.h"
#include "../services/paleotaskservice.h"
#include "../services/synctaskexecutor.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace {

constexpr const char kInvalidArgumentCode[] = "mapping_polygonize_invalid_argument";
constexpr const char kUnavailableCode[] = "mapping_polygonize_unavailable";
constexpr const char kConflictCode[] = "mapping_polygonize_conflict";
constexpr const char kIoFailedCode[] = "mapping_polygonize_io_failed";
constexpr const char kFailedCode[] = "mapping_polygonize_failed";

QVariantMap polygonizeContext(const QString &operation, const QString &stage = {},
                              const QString &layerId = {}, const QString &horizon = {}) {
  QVariantMap context{{QStringLiteral("operation"), operation}};
  if (!stage.isEmpty()) context.insert(QStringLiteral("stage"), stage);
  if (!layerId.isEmpty()) context.insert(QStringLiteral("layerId"), layerId);
  if (!horizon.isEmpty()) context.insert(QStringLiteral("horizon"), horizon);
  return context;
}

paleo::VoidResult voidError(const QString &code, const QString &message,
                            QVariantMap context = {}) {
  return paleo::VoidResult::error(code, message, std::move(context));
}

template <typename T>
paleo::Result<T> valueError(const QString &code, const QString &message,
                            QVariantMap context = {}) {
  return paleo::Result<T>::error(code, message, std::move(context));
}

template <typename T>
paleo::VoidResult voidErrorFrom(const paleo::Result<T> &result) {
  return paleo::VoidResult::error(result.code(), result.message(), result.context());
}

paleo::VoidResult okVoid() {
  return paleo::VoidResult::ok(paleo::Unit{});
}

void removeStaging(const QString &path) {
  if (path.isEmpty())
    return;
  for (const auto &suffix : {"", "-wal", "-shm", "-journal"})
    QFile::remove(path + QString::fromLatin1(suffix));
}

bool prepareHooksBound(const MappingPolygonizeService::Hooks &hooks) {
  return hooks.ready && hooks.declaration && hooks.rasterSnapshot &&
         hooks.facies && hooks.ensureInputVersion;
}

} // namespace

MappingPolygonizeService::MappingPolygonizeService(QObject *parent)
    : QObject(parent) {}

MappingPolygonizeService::~MappingPolygonizeService() {
  if (m_polygonizeRunner)
    m_polygonizeRunner->requestCancel();
}

void MappingPolygonizeService::setHooks(const Hooks &hooks) {
  m_hooks = hooks;
}

void MappingPolygonizeService::bind(CatalogQuery catalog, const QString &projectDir) {
  if (m_polygonizeRunner)
    m_polygonizeRunner->requestCancel();
  ++m_generation;
  m_catalog = catalog;
  m_projectDir = projectDir;
}

paleo::VoidResult MappingPolygonizeService::preparePolygonize(
    const QString &id, PolygonizeJob *job) {
  if (!job) {
    return voidError(QString::fromLatin1(kUnavailableCode),
                     tr("相栅格转面工作流未绑定"),
                     polygonizeContext(QStringLiteral("preparePolygonize"),
                                       QStringLiteral("arguments"), id));
  }
  if (!m_catalog || !m_catalog->isOpen() || m_projectDir.isEmpty()) {
    return voidError(QStringLiteral("catalog_not_open"), tr("请先打开可写工程"),
                     polygonizeContext(QStringLiteral("preparePolygonize"),
                                       QStringLiteral("catalog"), id));
  }
  if (!prepareHooksBound(m_hooks)) {
    return voidError(QString::fromLatin1(kUnavailableCode),
                     tr("相栅格转面工作流未绑定"),
                     polygonizeContext(QStringLiteral("preparePolygonize"),
                                       QStringLiteral("hooks"), id));
  }
  const auto d = m_hooks.declaration(id);
  const paleo::VoidResult ready = m_hooks.ready(d.horizon);
  if (!ready)
    return ready;
  if (d.type != "raster") {
    return voidError(QString::fromLatin1(kInvalidArgumentCode),
                     tr("栅格转面需要选择相栅格"),
                     polygonizeContext(QStringLiteral("preparePolygonize"),
                                       QStringLiteral("declaration"), id, d.horizon));
  }
  const auto snapshotResult = m_hooks.rasterSnapshot(id);
  if (!snapshotResult)
    return voidErrorFrom(snapshotResult);
  const RasterSnapshot snapshot = snapshotResult.value();
  const auto parentResult = m_hooks.ensureInputVersion(id);
  if (!parentResult)
    return voidErrorFrom(parentResult);
  const QString parent = parentResult.value();
  if (parent.isEmpty()) {
    return voidError(QString::fromLatin1(kFailedCode), QString(),
                     polygonizeContext(QStringLiteral("preparePolygonize"),
                                       QStringLiteral("ensure_input_version"), id,
                                       d.horizon));
  }
  const auto sourceVersion = m_catalog->versionById(parent);
  const auto sourceKind = sourceVersion.extra.value("kind").toString();
  const auto valueSource = sourceVersion.extra.value("value_source").toString();
  if (id.startsWith("factor.") ||
      sourceKind == QLatin1String("single_factor_raster") ||
      paleo::singlefactor::rejectsQuantitativeUse(sourceKind, valueSource)) {
    QVariantMap context = polygonizeContext(
        QStringLiteral("preparePolygonize"), QStringLiteral("source_kind"), id,
        d.horizon);
    context.insert(QStringLiteral("versionId"), parent);
    context.insert(QStringLiteral("sourceKind"), sourceKind);
    context.insert(QStringLiteral("valueSource"), valueSource);
    return voidError(QString::fromLatin1(kInvalidArgumentCode),
                     paleo::singlefactor::rejectsQuantitativeUse(sourceKind, valueSource)
                         ? tr("解释性制图工作场不能参与分相或转面")
                         : tr("连续单因素须先按阈值分相，再转为相面"),
                     context);
  }
  if (!QDir().mkpath(m_projectDir + "/artifacts/staging")) {
    QVariantMap context = polygonizeContext(
        QStringLiteral("preparePolygonize"), QStringLiteral("staging"), id,
        d.horizon);
    context.insert(QStringLiteral("path"), m_projectDir + "/artifacts/staging");
    return voidError(QString::fromLatin1(kIoFailedCode),
                     tr("无法创建暂存目录：%1").arg(m_projectDir + "/artifacts/staging"),
                     context);
  }
  job->sourceLayerId = id;
  job->horizon = d.horizon;
  job->title = d.title;
  // worker 上独立建层：只交 URI（图层对象属主线程，不得跨线程传）。
  job->rasterUri = snapshot.sourceUri;
  job->crsWkt = snapshot.crsWkt;
  job->outputPath = m_projectDir + "/artifacts/staging/" +
                    QUuid::createUuid().toString(QUuid::WithoutBraces) + ".gpkg";
  job->parent = parent;
  job->dir = m_projectDir;
  job->rawClusters = sourceKind == QLatin1String("seismic_clusters");
  if (job->rawClusters) {
    job->rasterUri = DataCatalog::resolvedVersionPath(m_projectDir, sourceVersion);
    job->rawClusterSha256 = sourceVersion.sha256;
  } else {
    job->facies = sourceVersion.extra.value("facies", m_hooks.facies(d.horizon)).toList();
  }
  job->mock = sourceVersion.extra.value("mock");
  // 连续单因素分级的阈值 → 各编码值域（首类无下界、末类无上界，写 null）。
  {
    const auto thresholds = sourceVersion.extra.value("thresholds").toList();
    QList<int> codes;
    for (const auto &v : job->facies)
      codes << v.toMap().value("code").toInt();
    std::sort(codes.begin(), codes.end());
    if (!thresholds.isEmpty() && thresholds.size() == codes.size() - 1) {
      QJsonObject ranges;
      for (int i = 0; i < codes.size(); ++i) {
        QJsonArray pair;
        if (i > 0) pair.append(thresholds.at(i - 1).toDouble());
        else pair.append(QJsonValue());
        if (i + 1 < codes.size()) pair.append(thresholds.at(i).toDouble());
        else pair.append(QJsonValue());
        ranges.insert(QString::number(codes.at(i)), pair);
      }
      job->valueRanges = QString::fromUtf8(
          QJsonDocument(ranges).toJson(QJsonDocument::Compact));
    }
  }
  job->catalog = m_catalog;
  job->generation = m_generation;
  return okVoid();
}

paleo::VoidResult MappingPolygonizeService::commitPolygonize(PolygonizeJob &job) {
  // 与批 3/批 4 同口径：工程代次优先于 worker 失败串，堵住 finished 已排队
  // 但 rebind 先到时把旧工程失败/成果串回投到新工程的窄窗。
  const bool staleContext = m_catalog.isNull() || job.catalog.isNull() ||
                            m_catalog.data() != job.catalog.data() ||
                            m_projectDir != job.dir ||
                            m_generation != job.generation;
  if (staleContext) {
    return voidError(QString::fromLatin1(kConflictCode),
                     tr("工程已切换，转面结果已丢弃"),
                     polygonizeContext(QStringLiteral("commitPolygonize"),
                                       QStringLiteral("stale_context"),
                                       job.sourceLayerId, job.horizon));
  }
  if (!m_hooks.record) {
    return voidError(QString::fromLatin1(kUnavailableCode),
                     tr("相栅格转面工作流未绑定"),
                     polygonizeContext(QStringLiteral("commitPolygonize"),
                                       QStringLiteral("hooks"),
                                       job.sourceLayerId, job.horizon));
  }
  if (job.rawClusters) {
    const auto parent = m_catalog->versionById(job.parent);
    const QVariantMap metadata{{"cluster_raster_version", job.parent},
        {"cluster_ids", parent.extra.value("cluster_ids")},
        {"computational_parent_versions", QStringList{job.parent}},
        {"unitSelection", parent.extra.value("unitSelection")},
        {"method", "four-connected-grid-patches"}, {"result_scope", "area"}};
    auto product = m_hooks.record(job.outputPath, job.horizon,
        "seismic_cluster_patches", tr("%1 · 聚类面").arg(job.title),
        {job.parent}, metadata, "|layername=cluster_patches", job.fingerprint);
    if (!product)
      return voidErrorFrom(product);
    job.productId = product.value();
    return job.productId.isEmpty()
               ? voidError(QString::fromLatin1(kFailedCode), QString(),
                           polygonizeContext(QStringLiteral("commitPolygonize"),
                                             QStringLiteral("record"),
                                             job.sourceLayerId, job.horizon))
               : okVoid();
  }
  QVariantMap extra{{"facies", QVariant(job.facies)},
                    {"computational_parent_versions", QStringList{job.parent}},
                    {"method", "paleo:paleo_facies_polygonize"},
                    {"mock", job.mock},
                    {"source_layer", job.sourceLayerId}};
  const auto sourceKind = m_catalog->versionById(job.parent).extra.value("kind").toString();
  if (sourceKind == QLatin1String("seismic_prediction")) {
    extra.insert("prediction_family", QStringLiteral("seismic"));
    extra.insert("source_prediction_version", job.parent);
    extra.insert("result_scope", QStringLiteral("area"));
  }
  if (!job.provenance.isNull() && job.provenance.isValid())
    extra.insert("polygonize_provenance", job.provenance);
  auto product = m_hooks.record(job.outputPath, job.horizon,
      "facies_polygons", tr("%1 相面").arg(job.title), {job.parent}, extra,
      "|layername=facies_polygons", job.fingerprint);
  if (!product)
    return voidErrorFrom(product);
  job.productId = product.value();
  return job.productId.isEmpty()
             ? voidError(QString::fromLatin1(kFailedCode), QString(),
                         polygonizeContext(QStringLiteral("commitPolygonize"),
                                           QStringLiteral("record"),
                                           job.sourceLayerId, job.horizon))
             : okVoid();
}

paleo::Result<QString> MappingPolygonizeService::polygonize(const QString &id) {
  if (!m_hooks.compute) {
    return valueError<QString>(QString::fromLatin1(kUnavailableCode),
                               tr("相栅格转面工作流未绑定"),
                               polygonizeContext(QStringLiteral("polygonize"),
                                                 QStringLiteral("hooks"), id));
  }
  PolygonizeJob job;
  const paleo::VoidResult prepared = preparePolygonize(id, &job);
  if (!prepared)
    return valueError<QString>(prepared.code(), prepared.message(), prepared.context());
  if (!m_hooks.compute(job, {}, {})) {
    removeStaging(job.outputPath);
    return valueError<QString>(QString::fromLatin1(kFailedCode), job.error,
                               polygonizeContext(QStringLiteral("polygonize"),
                                                 QStringLiteral("compute"), id,
                                                 job.horizon));
  }
  const paleo::VoidResult committed = commitPolygonize(job);
  if (!committed) {
    removeStaging(job.outputPath);
    return valueError<QString>(committed.code(), committed.message(), committed.context());
  }
  return paleo::Result<QString>::ok(job.productId);
}

bool MappingPolygonizeService::busy() const {
  return m_polygonizeRunner && m_polygonizeRunner->busy();
}

void MappingPolygonizeService::cancelPolygonize() {
  if (m_polygonizeRunner)
    m_polygonizeRunner->requestCancel();
}

paleo::VoidResult MappingPolygonizeService::startPolygonize(
    const QString &id, PaleoTaskService *tasks) {
  if (!tasks) {
    return voidError(QString::fromLatin1(kUnavailableCode),
                     paleo::tasks::missingExecutor().message,
                     polygonizeContext(QStringLiteral("startPolygonize"),
                                       QStringLiteral("executor"), id));
  }
  if (!m_hooks.compute) {
    return voidError(QString::fromLatin1(kUnavailableCode),
                     tr("相栅格转面工作流未绑定"),
                     polygonizeContext(QStringLiteral("startPolygonize"),
                                       QStringLiteral("hooks"), id));
  }
  using Runner = paleo::jobs::JobRunner<PolygonizeJob>;
  if (!m_polygonizeRunner)
    m_polygonizeRunner = std::make_unique<Runner>(this);
  m_polygonizeRunner->setTaskService(tasks);
  if (m_polygonizeRunner->busy()) {
    return voidError(QString::fromLatin1(kConflictCode),
                     tr("已有相栅格转面任务在进行，请等待完成或在任务中心取消"),
                     polygonizeContext(QStringLiteral("startPolygonize"),
                                       QStringLiteral("busy"), id));
  }
  auto job = std::make_shared<PolygonizeJob>();
  const paleo::VoidResult prepared = preparePolygonize(id, job.get());
  if (!prepared)
    return prepared;

  Runner::Callbacks cb;
  const auto compute = m_hooks.compute;
  cb.compute = [compute](PolygonizeJob &j, const paleo::jobs::CancelFn &cancel,
                         const paleo::jobs::ProgressFn &report) {
    return compute(j, cancel,
                   [&report](double p) {
                     if (report)
                       report(p, p < 90.0 ? QStringLiteral("build")
                                          : QStringLiteral("publish"));
                   });
  };
  cb.commit = [this](PolygonizeJob &j, QString *err) {
    if (!j.error.isEmpty()) { // compute 失败态也进 commit：如实上报
      if (err)
        *err = j.error;
      emit polygonizeFinished(j.sourceLayerId, {}, j.error, false);
      return false;
    }
    const paleo::VoidResult committed = commitPolygonize(j);
    const bool ok = static_cast<bool>(committed);
    if (!ok) {
      removeStaging(j.outputPath);
      j.error = committed.message();
      if (err)
        *err = committed.message();
    }
    emit polygonizeFinished(j.sourceLayerId, j.productId, j.error, false);
    return ok;
  };
  cb.cleanup = [](PolygonizeJob &j) {
    if (j.productId.isEmpty())
      removeStaging(j.outputPath);
  };
  cb.onDropped = [this](PolygonizeJob &j, paleo::jobs::DropReason reason) {
    emit polygonizeFinished(j.sourceLayerId, {},
                            paleo::jobs::dropReasonText(reason), true);
  };
  const QString title = tr("相栅格转相面 · %1").arg(
      job->title.isEmpty() ? job->sourceLayerId : job->title);
  PaleoTask *task = m_polygonizeRunner->start(title, job, cb, QString(),
                                              /*quiet=*/false);
  if (!task) {
    removeStaging(job->outputPath);
    return voidError(QString::fromLatin1(kFailedCode), tr("转面任务未能启动"),
                     polygonizeContext(QStringLiteral("startPolygonize"),
                                       QStringLiteral("start"), id,
                                       job->horizon));
  }
  return okVoid();
}

MappingPolygonizeService::PolygonizeJob::~PolygonizeJob() {
  removeStaging(outputPath);
}
