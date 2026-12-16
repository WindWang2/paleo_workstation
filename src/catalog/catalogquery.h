// 层：数据
#pragma once

#include "datacatalog_read.h"

#include <QPointer>

class DataCatalog;

// CatalogQuery — catalog 查询侧的常量能力句柄（#977 / 模块化 P1）。
//
// operator->() 交出 const DataCatalogRead*：调用方只需本头（及其拉齐的
// datacatalog_read.h / 值类型），不必包含完整 DataCatalog 类声明即可做
// 只读查询。需要信号连接或写 API 时用 data()/get() 取出 DataCatalog*
//（调用方自行包含 datacatalog.h）。
//
// 句柄不拥有目录；QPointer 在目录销毁后自动回空。
class CatalogQuery
{
  public:
    CatalogQuery() noexcept = default;
    CatalogQuery(std::nullptr_t) noexcept {}
    CatalogQuery(const DataCatalog *catalog) noexcept;
    CatalogQuery(const QPointer<DataCatalog> &catalog) noexcept;
    CatalogQuery(const QPointer<const DataCatalog> &catalog) noexcept;
    CatalogQuery(const DataCatalogRead &read) noexcept;

    bool isNull() const noexcept { return m_read.isNull(); }
    explicit operator bool() const noexcept { return !m_read.isNull(); }
    void clear() noexcept { m_read.clear(); }

    const DataCatalog *data() const noexcept;
    const DataCatalog *get() const noexcept;
    const DataCatalogRead *operator->() const noexcept;
    const DataCatalogRead &operator*() const noexcept;
    operator const DataCatalog *() const noexcept;

  private:
    DataCatalogRead m_read;
};
