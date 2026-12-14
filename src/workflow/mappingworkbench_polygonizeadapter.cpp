// 层：功能
// 相栅格转面 façade/宿主适配：MappingWorkbench 公共 API 原样保留，作业状态机、
// 工程世代与后台编排全部委托 MappingPolygonizeService（#978 批 6）。本 TU 不
// 恢复宿主地图类型；source URI/CRS 经 QgisLayerService 的类型擦除窄口读取。
// 组件内部使用 paleo::Result；只有在本 adapter 边界才翻译回既有 public
// QString* error 契约，不向新组件头继续扩散 legacy 错误 API。
#include "mappingworkbench.h"

#include "../qgis/qgislayerservice.h"
#include "../qgis/qgisprocessingservice.h"
#include "../services/paleotaskservice.h"

#include <utility>

namespace {

constexpr const char kPolygonizeFailedCode[] = "mapping_polygonize_failed";

QVariantMap hookContext(const QString &operation, const QString &stage,
                        const QString &layerId = {}, const QString &horizon = {}) {
  QVariantMap context{{QStringLiteral("operation"), operation},
                      {QStringLiteral("stage"), stage}};
  if (!layerId.isEmpty()) context.insert(QStringLiteral("layerId"), layerId);
  if (!horizon.isEmpty()) context.insert(QStringLiteral("horizon"), horizon);
  return context;
}

paleo::VoidResult okVoid() {
  return paleo::VoidResult::ok(paleo::Unit{});
}

paleo::VoidResult voidHookError(const QString &message, QVariantMap context) {
  return paleo::VoidResult::error(QString::fromLatin1(kPolygonizeFailedCode),
                                  message, std::move(context));
}

template <typename T>
paleo::Result<T> valueHookError(const QString &message, QVariantMap context) {
  return paleo::Result<T>::error(QString::fromLatin1(kPolygonizeFailedCode),
                                 message, std::move(context));
}

bool legacyBool(const paleo::VoidResult &result, QString *error) {
  if (!result && error)
    *error = result.message();
  return static_cast<bool>(result);
}

} // namespace

void MappingWorkbench::wirePolygonizeService() {
  m_polygonizeService = std::make_unique<MappingPolygonizeService>(this);
  MappingPolygonizeService::Hooks hooks;
  hooks.ready = [this](const QString &horizon) {
    QString error;
    if (readyForAnalysisResult(horizon, &error))
      return okVoid();
    return voidHookError(error, hookContext(QStringLiteral("preparePolygonize"),
                                            QStringLiteral("ready"), {}, horizon));
  };
  hooks.declaration = [this](const QString &layerId) {
    return declaration(layerId);
  };
  hooks.rasterSnapshot = [this](const QString &layerId)
      -> paleo::Result<MappingPolygonizeService::RasterSnapshot> {
    using Snapshot = MappingPolygonizeService::RasterSnapshot;
    Snapshot snapshot;
    QString error;
    if (m_layers->instantiateRuntimeInfo(layerId, nullptr, &snapshot.crsWkt,
                                         &snapshot.sourceUri, &error))
      return paleo::Result<Snapshot>::ok(snapshot);
    return valueHookError<Snapshot>(
        error, hookContext(QStringLiteral("preparePolygonize"),
                     QStringLiteral("raster_snapshot"), layerId));
  };
  hooks.facies = [this](const QString &horizon) { return facies(horizon); };
  hooks.ensureInputVersion = [this](const QString &layerId) {
    QString error;
    const QString versionId = ensureInputVersion(layerId, &error);
    if (!versionId.isEmpty())
      return paleo::Result<QString>::ok(versionId);
    return valueHookError<QString>(
        error, hookContext(QStringLiteral("preparePolygonize"),
                     QStringLiteral("ensure_input_version"), layerId));
  };
  hooks.record = [this](const QString &path, const QString &horizon,
                        const QString &kind, const QString &title,
                        const QStringList &parents, const QVariantMap &extra,
                        const QString &suffix,
                        const DerivedFileFingerprint &fingerprint) {
    QString error;
    const QString productId = record(path, horizon, kind, title, "vector", parents,
                                     extra, &error, suffix, {}, &fingerprint);
    if (!productId.isEmpty())
      return paleo::Result<QString>::ok(productId);
    return valueHookError<QString>(
        error, hookContext(QStringLiteral("commitPolygonize"),
                     QStringLiteral("record"), {}, horizon));
  };
  // #768/#769 家族同型点：compute 在池线程执行，裸服务指针在 drainTasks
  // 先拆的窗口悬垂——QPointer 捕获，computePolygonize 对 null 有显式失败
  // 路径（「处理服务不可用」），与 constraintfactorjobs 的 PW-031 口径一致。
  const QPointer<QgisProcessingService> processing = m_processing;
  hooks.compute = [processing](MappingPolygonizeService::PolygonizeJob &job,
                               const std::function<bool()> &cancel,
                               const std::function<void(double)> &progress) {
    return MappingPolygonizeService::computePolygonize(job, cancel, progress,
                                                       processing.data());
  };
  m_polygonizeService->setHooks(hooks);
  connect(m_polygonizeService.get(), &MappingPolygonizeService::polygonizeFinished,
          this, &MappingWorkbench::polygonizeFinished);
}

bool MappingWorkbench::preparePolygonize(const QString &layerId,
                                         PolygonizeJob *job, QString *error) {
  return legacyBool(m_polygonizeService->preparePolygonize(layerId, job), error);
}

bool MappingWorkbench::computePolygonize(
    PolygonizeJob &job, const std::function<bool()> &cancelled,
    const std::function<void(double)> &progress,
    QgisProcessingService *processing) {
  return MappingPolygonizeService::computePolygonize(job, cancelled, progress,
                                                     processing);
}

bool MappingWorkbench::commitPolygonize(PolygonizeJob &job, QString *error) {
  return legacyBool(m_polygonizeService->commitPolygonize(job), error);
}

QString MappingWorkbench::polygonize(const QString &layerId, QString *error) {
  const auto result = m_polygonizeService->polygonize(layerId);
  if (!result) {
    if (error)
      *error = result.message();
    return {};
  }
  return result.value();
}

bool MappingWorkbench::startPolygonize(const QString &layerId, QString *error) {
  return legacyBool(m_polygonizeService->startPolygonize(layerId, m_taskSvc.data()),
                    error);
}

bool MappingWorkbench::polygonizeBusy() const {
  return m_polygonizeService && m_polygonizeService->busy();
}

void MappingWorkbench::cancelPolygonize() {
  if (m_polygonizeService)
    m_polygonizeService->cancelPolygonize();
}
