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
// generation（工程/缓存上下文代次）在 resetForProject() 清空缓存与依据时递增；
// basisRevision（依据修订号）只在依据内容实际改变时递增，LRU 命中/写入不推进 basisRevision。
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
