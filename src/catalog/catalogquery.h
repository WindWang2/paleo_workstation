// 层：数据
#pragma once

#include <QPointer>

class DataCatalog;

// CatalogQuery — catalog 查询侧的常量能力句柄（#977）。
//
// 视图/只读协作方拿本对象而不是 DataCatalog*：operator->() 只交出
// const DataCatalog*，编译期写不进 catalog 的 mutator。句柄不拥有目录；
// QPointer 在目录销毁后自动回空，语义与既有 UI 裸指针缓存一致但更安全。
//
// 这不是 catalog 的拷贝，也不是线程边界突破——DataCatalog 自身的 owner
// 线程读门仍然生效（见 datacatalog.h #476 注释）。
class CatalogQuery
{
  public:
    CatalogQuery() noexcept = default;
    CatalogQuery(std::nullptr_t) noexcept {}
    // 有意非 explicit：装配根/门面仍持有唯一写实例，交到只读边界时应当
    // 是无噪音的类型收窄；反过来（query → DataCatalog*）没有转换。
    CatalogQuery(const DataCatalog *catalog) noexcept;
    // QPointer 是既有 UI/workflow 弱持有方言。适配入口仍然只复制 const
    // 指针：调用方交来的是弱引用，进来的能力依旧是只读；这样迁移 leaf 面
    // 不需要为「QPointer→raw→CatalogQuery 两段用户转换不可链式发生」改动
    // 无关命令/装配调用点。实现落在 .cpp，保持本头不依赖 DataCatalog 完整类型。
    CatalogQuery(const QPointer<DataCatalog> &catalog) noexcept;
    CatalogQuery(const QPointer<const DataCatalog> &catalog) noexcept;

    bool isNull() const noexcept { return m_catalog.isNull(); }
    explicit operator bool() const noexcept { return !m_catalog.isNull(); }
    void clear() noexcept { m_catalog.clear(); }

    // 指针取出全部 out-of-line：QPointer<T>::data() 内部 static_cast 需要
    // T 完整类型；本头保持只靠前向声明可用，不把 datacatalog.h 的重量传染给
    // 仅传递/持有查询句柄的 TU（#977 的 transitivity 目标）。
    const DataCatalog *data() const noexcept;
    const DataCatalog *get() const noexcept;
    const DataCatalog *operator->() const noexcept;
    const DataCatalog &operator*() const noexcept;
    // 只读对象可以隐式退化成本地 const 指针（Qt connect/既有只读helper），
    // 但不能退化成 DataCatalog*——写能力在类型系统里不可恢复。
    operator const DataCatalog *() const noexcept;

  private:
    QPointer<const DataCatalog> m_catalog;
};
