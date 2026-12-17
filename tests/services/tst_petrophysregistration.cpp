// 层：测试壳
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

#include <QFile>
#include <QTemporaryDir>

#include "catalog/datacatalog.h"
#include "services/petrophyscomputeservice.h"

using paleo::petrophys::PetroPhysTaskService;

namespace
{

PetroPhysTaskService::BatchRequest registrationRequest()
{
  PetroPhysTaskService::BatchRequest req;
  req.formula = PetroPhysTaskService::Formula::VshGrLinear;
  req.outputMnemonic = QStringLiteral("VSH");
  req.params.grAutoBaseline = false;
  req.params.grMin = 20.0;
  req.params.grMax = 100.0;
  return req;
}

PetroPhysTaskService::WellRef registrationWell(const QString &wellId)
{
  PetroPhysTaskService::WellRef well;
  well.wellId = wellId;
  well.lasPath = QStringLiteral("/input/%1.las").arg(wellId);
  return well;
}

PetroPhysTaskService::WellResult productResult(const QString &path)
{
  PetroPhysTaskService::WellResult result;
  result.ok = true;
  result.productPath = path;
  return result;
}

bool writeProduct(const QString &path)
{
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
    return false;
  file.write("petrophys product\n");
  return true;
}

bool addWell(DataCatalog *catalog, const QString &wellId)
{
  CatalogEntity entity;
  entity.id = wellId;
  entity.entityType = QStringLiteral("well");
  entity.name = wellId.mid(5);
  return catalog->addEntity(entity);
}

QString expectedAssetId(const QString &wellId)
{
  return QStringLiteral("petrophys_vsh_lin_vsh_%1").arg(wellId);
}

} // namespace

class TestPetroPhysRegistration : public QObject
{
  Q_OBJECT
private slots:
  void successRegistersComputedCurve();
  void lockedReadOnlyFailureKeepsCatalogClassification();
  void preexistingAssetShiftsFailureToAddVersion();
  void nullCatalogReturnsNotOpen();
};

void TestPetroPhysRegistration::successRegistersComputedCurve()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog catalog;
  QVERIFY(catalog.open(dir.path()));
  QVERIFY(addWell(&catalog, QStringLiteral("well-A")));
  const QString product = dir.filePath(QStringLiteral("vsh.las"));
  QVERIFY(writeProduct(product));

  const auto result = PetroPhysTaskService::registerComputedCurveAssetResult(
      &catalog, registrationWell(QStringLiteral("well-A")), registrationRequest(),
      productResult(product));
  QVERIFY2(result.hasValue(), qPrintable(result.message()));
  QCOMPARE(result.value(), expectedAssetId(QStringLiteral("well-A")));

  const QVector<CatalogVersion> versions = catalog.versionsForAsset(result.value());
  QCOMPARE(versions.size(), 1);
  QCOMPARE(versions.at(0).stage, QStringLiteral("DERIVED"));
  QVERIFY(!versions.at(0).sha256.isEmpty());
  QCOMPARE(versions.at(0).extra.value(QStringLiteral("origin")).toString(),
           QStringLiteral("petrophysics"));

  const QVector<EntityAssetLink> links = catalog.linksForAsset(result.value());
  QCOMPARE(links.size(), 1);
  QCOMPARE(links.at(0).entityId, QStringLiteral("well-A"));
  QCOMPARE(links.at(0).role, QStringLiteral("well_log"));
  QVERIFY(!links.at(0).unresolved);
}

void TestPetroPhysRegistration::lockedReadOnlyFailureKeepsCatalogClassification()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog catalog;
  QVERIFY(catalog.open(dir.path()));
  QVERIFY(addWell(&catalog, QStringLiteral("well-A")));
  const QString product = dir.filePath(QStringLiteral("vsh.las"));
  QVERIFY(writeProduct(product));
  catalog.setLockedReadOnly(true);

  const auto result = PetroPhysTaskService::registerComputedCurveAssetResult(
      &catalog, registrationWell(QStringLiteral("well-A")), registrationRequest(),
      productResult(product));
  QVERIFY(!result.hasValue());
  QCOMPARE(result.code(), QStringLiteral("catalog_write_rejected"));
  QCOMPARE(result.context().value(QStringLiteral("rejection")).toString(),
           QStringLiteral("locked_read_only"));
  QCOMPARE(result.context().value(QStringLiteral("operation")).toString(),
           QStringLiteral("addAsset"));
  QCOMPARE(result.context().value(QStringLiteral("assetId")).toString(),
           expectedAssetId(QStringLiteral("well-A")));
  QCOMPARE(result.context().value(QStringLiteral("wellId")).toString(),
           QStringLiteral("well-A"));
  QVERIFY(result.message().startsWith(QStringLiteral("addAsset: ")));

  QString legacyError;
  const QString legacy = PetroPhysTaskService::registerComputedCurveAsset(
      &catalog, registrationWell(QStringLiteral("well-A")), registrationRequest(),
      productResult(product), &legacyError);
  QVERIFY(legacy.isEmpty());
  QCOMPARE(legacyError, result.message());
}

void TestPetroPhysRegistration::preexistingAssetShiftsFailureToAddVersion()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog catalog;
  QVERIFY(catalog.open(dir.path()));
  QVERIFY(addWell(&catalog, QStringLiteral("well-A")));
  const QString assetId = expectedAssetId(QStringLiteral("well-A"));
  CatalogAsset asset;
  asset.id = assetId;
  asset.type = QStringLiteral("well_log");
  asset.format = QStringLiteral("las");
  asset.displayName = QStringLiteral("preexisting");
  QVERIFY(catalog.addAsset(asset));
  const QString product = dir.filePath(QStringLiteral("vsh.las"));
  QVERIFY(writeProduct(product));
  catalog.setLockedReadOnly(true);

  const auto result = PetroPhysTaskService::registerComputedCurveAssetResult(
      &catalog, registrationWell(QStringLiteral("well-A")), registrationRequest(),
      productResult(product));
  QVERIFY(!result.hasValue());
  QCOMPARE(result.code(), QStringLiteral("catalog_write_rejected"));
  QCOMPARE(result.context().value(QStringLiteral("rejection")).toString(),
           QStringLiteral("locked_read_only"));
  QCOMPARE(result.context().value(QStringLiteral("operation")).toString(),
           QStringLiteral("addVersion"));
  QCOMPARE(result.context().value(QStringLiteral("assetId")).toString(), assetId);
  QVERIFY(!result.context().value(QStringLiteral("versionId")).toString().isEmpty());
  QCOMPARE(result.context().value(QStringLiteral("wellId")).toString(),
           QStringLiteral("well-A"));
  QVERIFY(result.message().startsWith(QStringLiteral("addVersion: ")));
}

void TestPetroPhysRegistration::nullCatalogReturnsNotOpen()
{
  const auto result = PetroPhysTaskService::registerComputedCurveAssetResult(
      nullptr, registrationWell(QStringLiteral("well-A")), registrationRequest(),
      productResult(QStringLiteral("/tmp/vsh.las")));
  QVERIFY(!result.hasValue());
  QCOMPARE(result.code(), QStringLiteral("catalog_not_open"));
  QCOMPARE(result.context().value(QStringLiteral("operation")).toString(),
           QStringLiteral("registerComputedCurveAsset"));
  QCOMPARE(result.context().value(QStringLiteral("wellId")).toString(),
           QStringLiteral("well-A"));
}

PALEO_QTEST_MAIN(TestPetroPhysRegistration)
#include "tst_petrophysregistration.moc"
