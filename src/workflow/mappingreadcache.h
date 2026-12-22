// 层：功能
#pragma once

#include "../catalog/datacatalog_api.h"
#include "../io/lasdoc.h"

#include <QHash>
#include <QSet>
#include <QString>
#include <QVariantList>
#include <QtGlobal>

// #978：MappingWorkbench 目录只读索引/产品列表/预测测井曲线缓存组件。
// 自带缓存有效性与 generation 状态，外部只经窄方法读写，不再散落 9 个 mutable 字段。
// generation 语义：在缓存失效（invalidateProducts / invalidateIndexAndProducts）、
// 索引重建开始（beginIndexRebuild）或整体重置（resetAll）时严格递增；
// 普通写入缓存值不推进 generation（避免一次重建内多次写入抖动代次）。
class MappingReadCache
{
  public:
    quint64 generation() const { return m_generation; }

    void resetAll();
    void invalidateIndexAndProducts();
    void invalidateProducts();

    bool isIndexFresh(quint64 seq, int revision) const;
    void beginIndexRebuild();
    void insertAliasMax(const QString &key, const CatalogVersion &v);
    void insertPathMax(const QString &key, const CatalogVersion &v);
    CatalogVersion aliasVersion(const QString &key) const { return m_aliasVersions.value(key); }
    CatalogVersion pathVersion(const QString &key) const { return m_pathVersions.value(key); }
    void markIndexFresh(quint64 seq, int revision);

    bool productsValid() const { return m_productsValid; }
    QVariantList productsCache() const { return m_productsCache; }
    void setProductsCache(const QVariantList &rows);

    QString cachedLogVersion() const { return m_logVersion; }
    LasDoc cachedLog() const { return m_logCache; }
    void setCachedLog(const QString &versionId, const LasDoc &doc);

    // #978：已退役分析层位过滤集（原门面 m_retiredAnalysisHorizons 迁入）。
    // setRetiredHorizons 返回是否变化；变化时内部调用 invalidateProducts() 推进代次并失效产品缓存。
    // 注意：与原门面语义一致，resetAll() 不清 m_retiredHorizons（bindCatalog 原不清该集合）。
    bool setRetiredHorizons(const QSet<QString> &horizons);
    bool isProductHorizonRetired(const QString &horizon) const;
    QSet<QString> retiredHorizons() const { return m_retiredHorizons; }

  private:
    static void insertMax(QHash<QString, CatalogVersion> &index,
                          const QString &key, const CatalogVersion &v);

    bool m_indexValid = false;
    quint64 m_indexSeq = 0;
    int m_indexRevision = 0;
    QHash<QString, CatalogVersion> m_aliasVersions;
    QHash<QString, CatalogVersion> m_pathVersions;
    QVariantList m_productsCache;
    bool m_productsValid = false;
    QString m_logVersion;
    LasDoc m_logCache;
    QSet<QString> m_retiredHorizons;
    quint64 m_generation = 0;
};
