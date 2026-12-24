// 层：功能
#pragma once

#include "domain/paleoexport.h"

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QStringList>
#include <QVariantMap>

#include <memory>

// #978：编辑依据（draft/session evidence）与证据解析缓存（空间适配器缓存、归因图层 LRU）状态组件。
// 代次语义（现状口径）：generation/basisRevision 仅由本组件的 resetForProject()/clearBasis()
// 推进；宿主 MappingWorkbench 目前直接经 draft()/edit()/manual() 可变引用改容器并自行清空，
// 因此生产路径上这两个代次不保证反映编辑/切工程（消费方不得据此做缓存失效）。
class PALEO_DOMAIN_MAPPING_WF_EXPORT MappingEvidenceState
{
  public:
    MappingEvidenceState() = default;
    ~MappingEvidenceState() = default;

    quint64 generation() const { return m_generation; }
    quint64 basisRevision() const { return m_basisRevision; }

    QHash<QString, QVariantMap> &draft() { return m_draftEvidence; }
    const QHash<QString, QVariantMap> &draft() const { return m_draftEvidence; }

    QVariantMap &edit() { return m_editEvidence; }
    const QVariantMap &edit() const { return m_editEvidence; }

    bool &manual() { return m_manualEvidenceRequired; }
    const bool &manual() const { return m_manualEvidenceRequired; }

    // 原字段在门面中为 mutable 缓存（const 方法内读写缓存）；返回 mutable 缓存引用与原语义一致。
    QHash<QString, QPointer<QObject>> &adapters() const { return m_evidenceSpatialAdapters; }
    QHash<QString, std::shared_ptr<QObject>> &layers() const { return m_attributionLayers; }
    QStringList &lru() const { return m_attributionLru; }

    void clearBasis();
    void clearCaches();
    // 清空依据与缓存（释放空间适配器对象）并推进 generation 与 basisRevision。
    void resetForProject();

  private:
    QHash<QString, QVariantMap> m_draftEvidence;
    QVariantMap m_editEvidence;
    bool m_manualEvidenceRequired = false;
    mutable QHash<QString, QPointer<QObject>> m_evidenceSpatialAdapters;
    mutable QHash<QString, std::shared_ptr<QObject>> m_attributionLayers;
    mutable QStringList m_attributionLru;
    quint64 m_generation = 0;
    quint64 m_basisRevision = 0;
};
