// 层：功能
// 综合编图 façade/宿主适配：MappingWorkbench 公共 API 原样保留，作业状态机、
// 工程世代与后台编排全部委托 MappingComposeService（#978 批 4）。本 TU 不恢复
// Qgs 类型；provider/CRS 运行态快照由 QgisLayerService 的类型擦除窄口提供。
#include "mappingworkbench.h"

#include "../qgis/qgislayerservice.h"
#include "../services/paleotaskservice.h"

#include "mappingcomposeservice.h"

void MappingWorkbench::wireJobComponents() {
  // 顺序保持既有装配时序：导入/影响分析先绑；polygonize 是 compose 自动
  // 转面的下游能力，先接；compose 后注入。编辑版本服务是同步状态机、无
  // 后台 runner，最后接线不改变既有异步装配次序语义。
  wireConstraintImportJob();
  wireImpactAnalyzer();
  wirePolygonizeService();
  wireComposeService();
  wireEditingVersionService();
}

void MappingWorkbench::wireComposeService() {
  // #978 批 4：组件持有综合编图作业状态；这里只注入宿主已有的准备检查、
  // 声明/版本身份解析、通用 record 发布口与转面入口。inputSnapshot 经
  // QgisLayerService 的类型擦除运行态口径读取 provider/CRS，适配层与组件
  // 边界因此都不需要 QgsMapLayer/QgsCoordinateReferenceSystem 类型。
  m_composeService = std::make_unique<MappingComposeService>(this);
  MappingComposeService::Hooks hooks;
  hooks.ready = [this](const QString &horizon, QString *error) {
    return readyForAnalysisResult(horizon, error);
  };
  hooks.facies = [this](const QString &horizon) { return facies(horizon); };
  hooks.saveFacies = [this](const QString &horizon, const QVariantList &items,
                            QString *error) {
    return saveFacies(horizon, items, error);
  };
  hooks.schemaVersion = [this](const QString &horizon) {
    return schemaVersion(horizon);
  };
  hooks.declaration = [this](const QString &layerId) {
    return declaration(layerId);
  };
  hooks.inputSnapshot = [this](const QString &layerId,
                               MappingComposeService::InputSnapshot *out,
                               QString *error) {
    if (!out)
      return false;
    return m_layers->instantiateRuntimeInfo(layerId, &out->provider,
                                            &out->crsWkt, nullptr, error);
  };
  hooks.ensureInputVersion = [this](const QString &layerId, QString *error) {
    return ensureInputVersion(layerId, error);
  };
  hooks.record = [this](const QString &path, const QString &horizon,
                        const QString &title, const QStringList &parents,
                        const QVariantMap &extra,
                        const DerivedFileFingerprint &fingerprint, QString *error) {
    return record(path, horizon, "composed_facies", title, "raster", parents,
                  extra, error, {}, {}, &fingerprint);
  };
  hooks.compute = [](MappingComposeService::ComposeJob &job,
                     const std::function<bool()> &cancel,
                     const std::function<void(double)> &progress) {
    return MappingComposeService::computeCompose(job, cancel, progress);
  };
  hooks.polygonize = [this](const QString &layerId, QString *error) {
    return polygonize(layerId, error);
  };
  hooks.startPolygonize = [this](const QString &layerId, QString *error) {
    return startPolygonize(layerId, error);
  };
  m_composeService->setHooks(hooks);
  connect(m_composeService.get(), &MappingComposeService::errorOccurred,
          this, &MappingWorkbench::errorOccurred);
}

QString MappingWorkbench::compose(const QString &h, const QStringList &ids,
                                  const QVariantMap &params, QString *error) {
  return m_composeService->compose(h, ids, params, error);
}

bool MappingWorkbench::startCompose(const QString &h, const QStringList &ids,
                                    const QVariantMap &params, QString *error) {
  return m_composeService->startCompose(h, ids, params, error, m_taskSvc.data());
}

void MappingWorkbench::publishFactorAlias(const QString &h, const QString &id) {
  const auto v = versionForLayer(id);
  auto d = declaration(id);
  const auto alias = v.extra.value("layer_id").toString();
  if (!alias.isEmpty()) {
    d.layerId = alias;
    d.title += tr(" · v%1").arg(v.versionNumber);
  }
  QString error;
  if (!d.layerId.isEmpty() && !m_layers->declare(d, &error)) {
    m_factorAliasError = error.isEmpty() ? tr("成果别名图层声明失败") : error;
    emit errorOccurred(m_factorAliasError);
    return;
  }
  m_factorAliasError.clear();
  emit changed();
  emit productReady(h, d.layerId.isEmpty() ? id : d.layerId);
}
