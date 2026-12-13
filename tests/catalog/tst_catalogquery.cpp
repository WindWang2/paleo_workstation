#include <QtTest>
#include "../support/paleo_qtest_batch.h"

#include <type_traits>
#include <utility>

#include "../../src/catalog/catalogquery.h"
#include "../../src/catalog/datacatalog.h"

// #977：CatalogQuery 是视图侧的只读 catalog 能力。这里钉住两件事：
// 1) operator->()/get() 只暴露 const DataCatalog，且不能隐式回升成可写指针；
// 2) 句柄不拥有 catalog，但目录销毁后随 QPointer 自动回空。
class TestCatalogQuery : public QObject
{
  Q_OBJECT

private slots:
  void exposesOnlyConstCatalog()
  {
    using Pointed = std::remove_pointer_t<decltype(std::declval<CatalogQuery>().get())>;
    static_assert(std::is_const_v<Pointed>, "CatalogQuery must expose const DataCatalog only");
    static_assert(!std::is_convertible_v<CatalogQuery, DataCatalog *>,
                  "CatalogQuery must not recover mutable catalog access");
    static_assert(std::is_convertible_v<CatalogQuery, const DataCatalog *>,
                  "CatalogQuery should interoperate with existing read-only helpers");
    static_assert(std::is_constructible_v<CatalogQuery, QPointer<DataCatalog>>,
                  "CatalogQuery should narrow existing mutable QPointer holders");
    static_assert(std::is_constructible_v<CatalogQuery, QPointer<const DataCatalog>>,
                  "CatalogQuery should accept existing const QPointer holders");

    DataCatalog catalog;
    const CatalogQuery query(&catalog);
    QVERIFY(query);
    QCOMPARE(query.get(), static_cast<const DataCatalog *>(&catalog));
    QVERIFY(!query->isOpen()); // 查询面转发（未 open 的目录如实报 false）

    const DataCatalog *readOnly = query; // 只读 helper / Qt connect 的互操作面
    QCOMPARE(readOnly, static_cast<const DataCatalog *>(&catalog));

    const QPointer<DataCatalog> mutableWeak(&catalog);
    const CatalogQuery fromMutableWeak(mutableWeak);
    QCOMPARE(fromMutableWeak.get(), static_cast<const DataCatalog *>(&catalog));
    const QPointer<const DataCatalog> constWeak(&catalog);
    const CatalogQuery fromConstWeak(constWeak);
    QCOMPARE(fromConstWeak.get(), static_cast<const DataCatalog *>(&catalog));
  }

  void tracksCatalogLifetimeWithoutOwningIt()
  {
    CatalogQuery query;
    QVERIFY(!query);
    auto *catalog = new DataCatalog;
    query = CatalogQuery(catalog);
    QVERIFY(query);
    QCOMPARE(query.get(), static_cast<const DataCatalog *>(catalog));
    delete catalog;
    QVERIFY(query.isNull());
    QVERIFY(!query);
  }
};

PALEO_QTEST_MAIN(TestCatalogQuery)
#include "tst_catalogquery.moc"
