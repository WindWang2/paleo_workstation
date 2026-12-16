// 层：数据
#include "catalogquery.h"

#include "datacatalog.h"
#include "datacatalog_api.h"

CatalogQuery::CatalogQuery(const DataCatalog *catalog) noexcept
    : m_read(catalog)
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

CatalogQuery::CatalogQuery(const DataCatalogRead &read) noexcept
    : m_read(read)
{
}

const DataCatalog *CatalogQuery::data() const noexcept
{
  return m_read.data();
}

const DataCatalog *CatalogQuery::get() const noexcept
{
  return m_read.get();
}

const DataCatalogRead *CatalogQuery::operator->() const noexcept
{
  return m_read.isNull() ? nullptr : &m_read;
}

const DataCatalogRead &CatalogQuery::operator*() const noexcept
{
  return m_read;
}

CatalogQuery::operator const DataCatalog *() const noexcept
{
  return data();
}
