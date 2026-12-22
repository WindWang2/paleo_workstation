// 层：功能
#pragma once

#include "domain/paleoexport.h"

#include <QHash>
#include <QList>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariantMap>

class MappingExplanationService;

// 自动解释队列元素（原 MappingWorkbench::PendingExplainItem 移入组件；门面保留类型别名保证调用点源码不变）。
struct MappingPendingExplainItem
{
  QString layerId;
  QString featureUid;
  QString kind;
  int beforeCode = 0;
};

// #978：解释会话草稿/队列/物化两阶段缓存状态组件（worker 指针生命周期仍由门面持有管理，
// 组件集中持有原本散落在门面的 7 组可变容器与旗标，自带代次与物化两阶段规则）。
// generation 在 resetForProject() 清空工程级解释缓存时递增；普通写入缓存/队列不抖动代次。
class PALEO_DOMAIN_MAPPING_WF_EXPORT MappingExplanationState
{
  public:
    MappingExplanationState() = default;
    ~MappingExplanationState() = default;

    quint64 generation() const { return m_generation; }

    MappingExplanationService *&service() { return m_service; }
    MappingExplanationService *service() const { return m_service; }

    QList<MappingPendingExplainItem> &pending() { return m_pending; }
    const QList<MappingPendingExplainItem> &pending() const { return m_pending; }

    bool &flushFlag() { return m_explainFlushQueued; }
    const bool &flushFlag() const { return m_explainFlushQueued; }

    // 原字段为 mutable 缓存，保持 const 方法内可读写的语义。
    QHash<QString, QHash<QString, QVariantMap>> &generated() const { return m_generated; }
    QSet<QString> &loaded() const { return m_loaded; }

    QHash<QString, QStringList> &pendingUids() { return m_pendingMaterializedUids; }
    const QHash<QString, QStringList> &pendingUids() const { return m_pendingMaterializedUids; }

    QHash<QString, QVariantMap> &lastAuto() { return m_lastAuto; }
    const QHash<QString, QVariantMap> &lastAuto() const { return m_lastAuto; }

    // #1090 两阶段语义的状态容器辅助：提交前先 stage 暂存，提交成功后 take 取走并从暂存移除；失败 abort 丢弃。
    void stagePendingMaterialized(const QString &layerId, const QStringList &uids);
    QStringList takePendingMaterialized(const QString &layerId);
    void abortPendingMaterialized(const QString &layerId);

    // 工程切换（bindCatalog 解释缓存清理）：清空 generated/loaded/lastAuto（与原 bindCatalog 清项一致）并推进代次。
    void resetForProject();

  private:
    MappingExplanationService *m_service = nullptr;
    QList<MappingPendingExplainItem> m_pending;
    bool m_explainFlushQueued = false;
    mutable QHash<QString, QHash<QString, QVariantMap>> m_generated;
    mutable QSet<QString> m_loaded;
    QHash<QString, QStringList> m_pendingMaterializedUids;
    QHash<QString, QVariantMap> m_lastAuto;
    quint64 m_generation = 0;
};
