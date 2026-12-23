// DataList × VDB 结合处：version.extra["vdb"] 解读与 AssetRowInfo 回填。
#include <QtTest/QtTest>

#include <QTemporaryDir>

#include "../src/catalog/datacatalog.h"
#include "../src/services/dataopsstores.h"
#include "../src/ui/pages/dataops/dataopsmodel.h"
#include "../src/ui/pages/dataops/vdbprovenance.h"

using paleo::dataops::AssetRowInfo;
using paleo::dataops::AssetOverrideStore;
using paleo::dataops::EntityOverrideStore;
using paleo::dataops::RecycleBin;
using paleo::dataops::TagStore;
using paleo::dataops::VdbProvenance;
using paleo::dataops::buildAssetRow;
using paleo::dataops::vdbBadgeText;
using paleo::dataops::vdbProvenanceFromExtra;
using paleo::dataops::vdbTooltipLines;
using paleo::dataops::withVdbBadge;

class TestVdbProvenance : public QObject
{
  Q_OBJECT
private slots:
  void emptyExtraIsNotVdb();
  void parsesImportShape();
  void badgeAndTooltipHelpers();
  void buildAssetRowFillsVdbFields();
};

void TestVdbProvenance::emptyExtraIsNotVdb()
{
  const VdbProvenance p = vdbProvenanceFromExtra({});
  QVERIFY(!p.present);
  QCOMPARE(vdbTooltipLines(p), QString());
  QCOMPARE(withVdbBadge(QStringLiteral("测井"), false), QStringLiteral("测井"));
}

void TestVdbProvenance::parsesImportShape()
{
  QVariantMap source;
  source.insert(QStringLiteral("typeCode"), QStringLiteral("VDB_5"));
  source.insert(QStringLiteral("resourceId"), QStringLiteral("res-42"));
  source.insert(QStringLiteral("sha256"), QStringLiteral("abc"));
  source.insert(QStringLiteral("uploadLogId"), QStringLiteral("log-9"));
  source.insert(QStringLiteral("wellboreName"), QStringLiteral("A-1"));
  QVariantMap extra;
  extra.insert(QStringLiteral("vdb"), source);

  const VdbProvenance p = vdbProvenanceFromExtra(extra);
  QVERIFY(p.present);
  QCOMPARE(p.typeCode, QStringLiteral("VDB_5"));
  QCOMPARE(p.resourceId, QStringLiteral("res-42"));
  QCOMPARE(p.sha256, QStringLiteral("abc"));
  QCOMPARE(p.uploadLogId, QStringLiteral("log-9"));
  QCOMPARE(p.wellboreName, QStringLiteral("A-1"));

  const QString tip = vdbTooltipLines(p);
  QVERIFY(tip.contains(QStringLiteral("来源：VDB")));
  QVERIFY(tip.contains(QStringLiteral("VDB_5")));
  QVERIFY(tip.contains(QStringLiteral("res-42")));
}

void TestVdbProvenance::badgeAndTooltipHelpers()
{
  QCOMPARE(vdbBadgeText(), QStringLiteral("VDB"));
  QCOMPARE(withVdbBadge(QString(), true), QStringLiteral("VDB"));
  QCOMPARE(withVdbBadge(QStringLiteral("分层"), true), QStringLiteral("分层 · VDB"));
  QCOMPARE(withVdbBadge(QStringLiteral("分层 · VDB"), true), QStringLiteral("分层 · VDB"));
}

void TestVdbProvenance::buildAssetRowFillsVdbFields()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));

  CatalogEntity well;
  well.id = QStringLiteral("well-1");
  well.name = QStringLiteral("井 A");
  well.entityType = QStringLiteral("well");
  QVERIFY(cat.addEntity(well));

  CatalogAsset asset;
  asset.id = QStringLiteral("asset-1");
  asset.displayName = QStringLiteral("曲线 LAS");
  asset.type = QStringLiteral("well_log");
  QVERIFY(cat.addAsset(asset));

  CatalogVersion version;
  version.id = QStringLiteral("ver-1");
  version.assetId = asset.id;
  version.versionNumber = 1;
  version.stage = QStringLiteral("RAW");
  version.fileName = QStringLiteral("a.las");
  version.managed = false;
  version.path = QStringLiteral("/tmp/a.las");
  QVariantMap source;
  source.insert(QStringLiteral("typeCode"), QStringLiteral("VDB_5"));
  source.insert(QStringLiteral("resourceId"), QStringLiteral("rid-1"));
  version.extra.insert(QStringLiteral("vdb"), source);
  QVERIFY(cat.addVersion(version));

  TagStore tags;
  AssetOverrideStore overrides;
  RecycleBin bin;
  EntityOverrideStore entityOverrides;
  const AssetRowInfo row =
      buildAssetRow(&cat, cat.assetById(asset.id), tags, overrides, bin, entityOverrides, false);
  QVERIFY(row.fromVdb);
  QCOMPARE(row.vdbTypeCode, QStringLiteral("VDB_5"));
  QCOMPARE(row.vdbResourceId, QStringLiteral("rid-1"));
}

QTEST_MAIN(TestVdbProvenance)
#include "tst_vdbprovenance.moc"
