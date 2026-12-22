// 层：测试壳
// #978 窄依赖直测：MappingReadCache 不经 MappingWorkbench / QGIS 图层 / DataCatalog 实例即可独立测试。
#include "../src/workflow/mappingreadcache.h"
#include "../src/catalog/datacatalog_api.h"
#include "../src/io/lasdoc.h"

#include <QtTest>
#include "../support/paleo_qtest_batch.h"

class TestMappingReadCache : public QObject
{
  Q_OBJECT
  static CatalogVersion ver(const QString &id, int number)
  {
    CatalogVersion v;
    v.id = id;
    v.versionNumber = number;
    return v;
  }

private slots:
  void initialStateEmptyAndNotFresh()
  {
    const MappingReadCache c;
    QVERIFY(!c.isIndexFresh(0, 0));
    QVERIFY(!c.productsValid());
    QVERIFY(c.productsCache().isEmpty());
    QVERIFY(c.aliasVersion(QStringLiteral("missing")).id.isEmpty());
    QVERIFY(c.pathVersion(QStringLiteral("missing")).id.isEmpty());
    QVERIFY(c.cachedLogVersion().isEmpty());
    QVERIFY(!c.cachedLog().ok);
  }

  void insertMaxKeepsHighestVersionAndSkipsEmptyKey()
  {
    MappingReadCache c;
    c.insertAliasMax(QStringLiteral("layer_a"), ver(QStringLiteral("v1"), 1));
    c.insertAliasMax(QStringLiteral("layer_a"), ver(QStringLiteral("v3"), 3));
    c.insertAliasMax(QStringLiteral("layer_a"), ver(QStringLiteral("v2"), 2));
    QCOMPARE(c.aliasVersion(QStringLiteral("layer_a")).versionNumber, 3);
    QCOMPARE(c.aliasVersion(QStringLiteral("layer_a")).id, QStringLiteral("v3"));

    c.insertAliasMax(QString(), ver(QStringLiteral("v4"), 4));
    QVERIFY(c.aliasVersion(QString()).id.isEmpty());

    c.insertPathMax(QStringLiteral("p1"), ver(QStringLiteral("v1"), 1));
    c.insertPathMax(QStringLiteral("p1"), ver(QStringLiteral("v4"), 4));
    QCOMPARE(c.pathVersion(QStringLiteral("p1")).versionNumber, 4);

    c.beginIndexRebuild();
    QVERIFY(c.aliasVersion(QStringLiteral("layer_a")).id.isEmpty());
    QVERIFY(c.pathVersion(QStringLiteral("p1")).id.isEmpty());
  }

  void freshnessTracksSeqAndRevision()
  {
    MappingReadCache c;
    c.markIndexFresh(10, 2);
    QVERIFY(c.isIndexFresh(10, 2));
    QVERIFY(!c.isIndexFresh(11, 2));
    QVERIFY(!c.isIndexFresh(10, 3));
    c.markIndexFresh(11, 3);
    QVERIFY(c.isIndexFresh(11, 3));
    c.invalidateIndexAndProducts();
    QVERIFY(!c.isIndexFresh(11, 3));
    QVERIFY(!c.productsValid());
  }

  void productsCacheLifecycle()
  {
    MappingReadCache c;
    QVariantList rows;
    rows.append(QVariantMap{{QStringLiteral("horizon"), QStringLiteral("H1")}});
    c.setProductsCache(rows);
    QVERIFY(c.productsValid());
    QCOMPARE(c.productsCache(), rows);

    c.invalidateProducts();
    QVERIFY(!c.productsValid());
    // 与原 m_productsValid=false 一致：仅置失效标记，旧快照数据保留至下一次写入。
    QCOMPARE(c.productsCache(), rows);

    c.resetAll();
    QVERIFY(c.productsCache().isEmpty());
    QVERIFY(!c.productsValid());
  }

  void logDocCachePairsVersionWithDoc()
  {
    MappingReadCache c;
    LasDoc doc;
    doc.ok = true;
    doc.error = QStringLiteral("kept-note");
    c.setCachedLog(QStringLiteral("ver-1"), doc);
    QCOMPARE(c.cachedLogVersion(), QStringLiteral("ver-1"));
    QVERIFY(c.cachedLog().ok);
    QCOMPARE(c.cachedLog().error, QStringLiteral("kept-note"));

    c.setCachedLog(QStringLiteral("ver-2"), LasDoc{});
    QCOMPARE(c.cachedLogVersion(), QStringLiteral("ver-2"));
    QVERIFY(!c.cachedLog().ok);
  }

  void generationAdvancesOnInvalidationAndRebuildOnly()
  {
    MappingReadCache c;
    const quint64 g0 = c.generation();
    c.setProductsCache({QVariantMap{}});
    c.setCachedLog(QStringLiteral("v"), LasDoc{});
    c.markIndexFresh(1, 1);
    QCOMPARE(c.generation(), g0);

    c.invalidateProducts();
    const quint64 g1 = c.generation();
    QVERIFY(g1 > g0);
    c.invalidateIndexAndProducts();
    const quint64 g2 = c.generation();
    QVERIFY(g2 > g1);
    c.beginIndexRebuild();
    const quint64 g3 = c.generation();
    QVERIFY(g3 > g2);
    c.resetAll();
    QVERIFY(c.generation() > g3);
  }

  void retiredHorizonsChangeInvalidatesWithGenerationAndUnchangedSetNoop()
  {
    MappingReadCache c;
    const quint64 g0 = c.generation();
    QVERIFY(c.setRetiredHorizons(QSet<QString>{QStringLiteral("H1")}));
    QVERIFY(c.generation() > g0);
    QVERIFY(c.isProductHorizonRetired(QStringLiteral("H1")));
    QVERIFY(!c.isProductHorizonRetired(QStringLiteral("H2")));
    const quint64 g1 = c.generation();
    QVERIFY(!c.setRetiredHorizons(QSet<QString>{QStringLiteral("H1")}));
    QCOMPARE(c.generation(), g1);
  }

  void retiredHorizonsSurviveResetAllMatchingBindCatalogSemantics()
  {
    MappingReadCache c;
    QVERIFY(c.setRetiredHorizons(QSet<QString>{QStringLiteral("H7")}));
    const quint64 g1 = c.generation();
    c.resetAll();
    QVERIFY(c.generation() > g1);
    QVERIFY(c.isProductHorizonRetired(QStringLiteral("H7")));
  }
};

PALEO_QTEST_MAIN(TestMappingReadCache)
#include "tst_mappingreadcache.moc"
