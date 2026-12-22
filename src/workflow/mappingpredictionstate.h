// 层：功能
#pragma once

#include "domain/paleoexport.h"
#include "../ai/remotepredictionservice.h"
#include "wellpredictionservice.h"

#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <atomic>
#include <memory>

class PaleoTask;
struct ClusterWellPreview;

// 预测会话状态：请求、参数和取消令牌同生命周期（定义自 MappingWorkbench 原样迁入本头，
// 字段、方法、布局与全局类型名完全不变，既有包含方经 mappingworkbench.h 自动获得同一类型）。
struct MappingPredictionSession
{
  RemotePredictionRequest request;
  QVariantMap parameters;
  std::shared_ptr<std::atomic_bool> mockCancelled;
  std::shared_ptr<std::atomic_bool> prepareCancelled;

  bool busy() const { return !request.id.isEmpty(); }
  bool current(const QString &id) const { return !id.isEmpty() && request.id == id; }
  void cancel()
  {
    if (mockCancelled)
      mockCancelled->store(true);
    if (prepareCancelled)
      prepareCancelled->store(true);
  }
  void reset()
  {
    request = {};
    parameters.clear();
    mockCancelled.reset();
    prepareCancelled.reset();
  }
};

// #978：预测/就绪/任务行/聚类预览会话状态组件。集中持有原散落在 MappingWorkbench 上的 9 组预测相关字段，
// 自带会话代次（每次新会话开始、显式取消活跃会话或工程重置时推进）；
// 取消令牌与 request 会话标识共同提供晚到回调的代次/ID 双重过期判据。无 QGIS 图层或 DataCatalog 成员。
class PALEO_DOMAIN_MAPPING_WF_EXPORT MappingPredictionState
{
  public:
    MappingPredictionState() = default;
    ~MappingPredictionState() = default;

    quint64 generation() const { return m_generation; }

    QPointer<RemotePredictionService> &remote() { return m_remote; }
    const QPointer<RemotePredictionService> &remote() const { return m_remote; }

    QPointer<WellPredictionService> &wellRemote() { return m_wellRemote; }
    const QPointer<WellPredictionService> &wellRemote() const { return m_wellRemote; }

    std::shared_ptr<ClusterWellPreview> &cluster() { return m_clusterPreview; }
    const std::shared_ptr<ClusterWellPreview> &cluster() const { return m_clusterPreview; }

    QString &readyId() { return m_readinessId; }
    const QString &readyId() const { return m_readinessId; }

    QString &readyHor() { return m_readinessHorizon; }
    const QString &readyHor() const { return m_readinessHorizon; }

    QStringList &missing() { return m_readinessMissing; }
    const QStringList &missing() const { return m_readinessMissing; }

    MappingPredictionSession &session() { return m_session; }
    const MappingPredictionSession &session() const { return m_session; }

    QPointer<PaleoTask> &task() { return m_task; }
    const QPointer<PaleoTask> &task() const { return m_task; }

    QString &hint() { return m_predictionHint; }
    const QString &hint() const { return m_predictionHint; }

    // 开始新会话/接受新请求前调用：递增代次并复位 readiness 匹配键（供需要纯代次过滤的调用方与测试使用）。
    void beginSessionEpoch();
    // 取消当前会话代次：取消在飞令牌、清空会话请求与就绪匹配键并推进代次（纯状态，不触碰外部服务指针）。
    void invalidateSessionEpoch();
    // 工程切换/释放：清空会话、就绪键与聚类预览引用并推进代次（外部服务指针不删除）。
    void resetForProject();

  private:
    QPointer<RemotePredictionService> m_remote;
    QPointer<WellPredictionService> m_wellRemote;
    std::shared_ptr<ClusterWellPreview> m_clusterPreview;
    QString m_readinessId;
    QString m_readinessHorizon;
    QStringList m_readinessMissing;
    MappingPredictionSession m_session;
    QPointer<PaleoTask> m_task;
    QString m_predictionHint;
    quint64 m_generation = 0;
};
