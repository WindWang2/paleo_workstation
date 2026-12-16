// 层：数据
#include "catalogquery.h"

#include "datacatalog.h"

CatalogQuery::CatalogQuery(const DataCatalog *catalog) noexcept
    : m_catalog(catalog)
{
}

CatalogQuery::CatalogQuery(const QPointer<DataCatalog> &catalog) noexcept
    : CatalogQuery(catalog.data())
{
}

CatalogQuery::CatalogQuery(const QPointer<const DataCatalog> &catalog) noexcept
    : CatalogQuery(catalog.data())
{
}

const DataCatalog *CatalogQuery::data() const noexcept
{
  return m_catalog.data();
}

const DataCatalog *CatalogQuery::get() const noexcept
{
  return m_catalog.get();
}

const DataCatalog *CatalogQuery::operator->() const noexcept
{
  return m_catalog.operator->();
}

const DataCatalog &CatalogQuery::operator*() const noexcept
{
  return m_catalog.operator*();
}

CatalogQuery::operator const DataCatalog *() const noexcept
{
  return data();
}
