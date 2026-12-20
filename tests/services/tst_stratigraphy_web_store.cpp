// 层：测试壳
#include "../support/paleo_qtest_batch.h"
#include <QtTest/QtTest>
#include <QTemporaryDir>

#include "metadata/stratigraphywebstore.h"

class TestStratigraphyWebStore : public QObject {
  Q_OBJECT
private slots:
  void roundTripAndCas();
  void readOnlyRejectsWrite();
};

void TestStratigraphyWebStore::roundTripAndCas() {
  QTemporaryDir directory(QStringLiteral("stratigraphy-web-store-XXXXXX"));
  QVERIFY2(directory.isValid(), qPrintable(directory.errorString()));
  const QString path = directory.filePath("project.sqlite");
  metadata::StratigraphyWebStore store(path);
  QVERIFY2(store.open(), "open failed");
  QJsonObject payload{{"kind", "partition"}, {"count", 2}};
  metadata::StratigraphyWebRecord saved;
  QVERIFY2(store.save("interp", "rev1", payload, 0, saved), "save failed");
  QCOMPARE(saved.version, 1);
  QVERIFY(saved.valid());
  const auto loaded = store.load("interp", "rev1");
  QVERIFY(loaded.valid());
  QCOMPARE(loaded.payload, payload);
  QCOMPARE(loaded.sha256, saved.sha256);
  QVERIFY(!store.save("interp", "rev1", payload, 0, saved));
  metadata::StratigraphyWebRecord second;
  QVERIFY2(store.save("interp", "rev1", payload, 1, second), "second save failed");
  QCOMPARE(second.version, 2);
}

void TestStratigraphyWebStore::readOnlyRejectsWrite() {
  QTemporaryDir directory(QStringLiteral("stratigraphy-web-store-XXXXXX"));
  QVERIFY2(directory.isValid(), qPrintable(directory.errorString()));
  const QString path = directory.filePath("project.sqlite");
  metadata::StratigraphyWebStore writer(path);
  QVERIFY(writer.open());
  QJsonObject payload{{"kind", "links"}};
  metadata::StratigraphyWebRecord saved;
  QVERIFY(writer.save("interp", "rev1", payload, 0, saved));
  metadata::StratigraphyWebStore reader(path);
  reader.setReadOnly(true);
  QVERIFY(reader.open());
  QVERIFY(reader.load("interp", "rev1").valid());
  QVERIFY(!reader.save("interp", "rev1", payload, 1, saved));
}

PALEO_QTEST_GUILESS_MAIN( TestStratigraphyWebStore )
#include "tst_stratigraphy_web_store.moc"
