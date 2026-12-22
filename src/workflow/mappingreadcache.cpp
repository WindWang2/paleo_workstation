// 层：功能
#include "mappingreadcache.h"

void MappingReadCache::resetAll()
{
  m_indexValid = false;
  m_productsValid = false;
  m_aliasVersions.clear();
  m_pathVersions.clear();
  m_productsCache.clear();
  m_logVersion.clear();
  m_logCache = LasDoc{};
  ++m_generation;
}

void MappingReadCache::invalidateIndexAndProducts()
{
  m_indexValid = false;
  m_productsValid = false;
  ++m_generation;
}

void MappingReadCache::invalidateProducts()
{
  m_productsValid = false;
  ++m_generation;
}

bool MappingReadCache::isIndexFresh(quint64 seq, int revision) const
{
  return m_indexValid && m_indexSeq == seq && m_indexRevision == revision;
}

void MappingReadCache::beginIndexRebuild()
{
  m_aliasVersions.clear();
  m_pathVersions.clear();
  m_productsValid = false;
  ++m_generation;
}

void MappingReadCache::insertMax(QHash<QString, CatalogVersion> &index,
                                 const QString &key, const CatalogVersion &v)
{
  if (key.isEmpty()) return;
  auto it = index.find(key);
  if (it == index.end() || it->versionNumber < v.versionNumber) index.insert(key, v);
}

void MappingReadCache::insertAliasMax(const QString &key, const CatalogVersion &v)
{
  insertMax(m_aliasVersions, key, v);
}

void MappingReadCache::insertPathMax(const QString &key, const CatalogVersion &v)
{
  insertMax(m_pathVersions, key, v);
}

void MappingReadCache::markIndexFresh(quint64 seq, int revision)
{
  m_indexSeq = seq;
  m_indexRevision = revision;
  m_indexValid = true;
}

void MappingReadCache::setProductsCache(const QVariantList &rows)
{
  m_productsCache = rows;
  m_productsValid = true;
}

void MappingReadCache::setCachedLog(const QString &versionId, const LasDoc &doc)
{
  m_logVersion = versionId;
  m_logCache = doc;
}

bool MappingReadCache::setRetiredHorizons(const QSet<QString> &horizons)
{
  if (m_retiredHorizons == horizons)
    return false;
  m_retiredHorizons = horizons;
  invalidateProducts();
  return true;
}

bool MappingReadCache::isProductHorizonRetired(const QString &horizon) const
{
  return m_retiredHorizons.contains(horizon);
}
