// 层：测试壳
// tst_assetassociation — #977：资料关联门面（paleo::assetassociation）直接测试。
//
// 视图层不得直接调 DataCatalog 写面（tools/check_catalog_writes.py 看守全部写
// 方法）；资料页链接对话框及其撤销记录、实体面板在无命令服务时的兜底新建经
// 本门面写入。锁三件事：逐参转发后的目录终态（挂接不夺主、置未决、升主降旧主、
// 新建实体）；越界/已决/空实体的拒绝原因透传且目录不变；空目录指针拒绝而不崩溃。
// 不建 QApplication。
#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QTemporaryDir>

#include "workflow/assetassociation.h"
#include "catalog/datacatalog.h"

#include <QDebug>

class AssetAssociationTests : public QObject
{
    Q_OBJECT

  private slots:
    void attachResolvesPendingLinkWithoutStealingPrimary();
    void promoteDemotesOldPrimaryAndUnresolveClearsEntity();
    void rejectionsPropagateReasonAndLeaveCatalogUnchanged();
    void addEntityCreatesAndNullCatalogIsRefused();
};

namespace
{
// 一口井、两份测井：ast-1 的链接未决（待挂接），ast-2 已是 well-G9 的主文件。
struct Fixture
{
    QTemporaryDir dir;
    DataCatalog cat;
    QString wellId = QStringLiteral("well-G9");

    bool open()
    {
        QString error;
        if (!dir.isValid() || !cat.open(dir.path(), &error))
        {
            qWarning() << "catalog open failed:" << error;
            return false;
        }
        CatalogEntity well;
        well.id = wellId;
        well.entityType = QStringLiteral("well");
        well.name = QStringLiteral("G9");
        CatalogAsset pendingAsset;
        pendingAsset.id = QStringLiteral("ast-1");
        pendingAsset.type = QStringLiteral("well_log");
        CatalogAsset primaryAsset;
        primaryAsset.id = QStringLiteral("ast-2");
        primaryAsset.type = QStringLiteral("well_log");
        EntityAssetLink pending;
        pending.entityType = QStringLiteral("well");
        pending.assetId = pendingAsset.id;
        pending.role = QStringLiteral("well_log");
        pending.unresolved = true;
        pending.note = QStringLiteral("未匹配井名: g9");
        EntityAssetLink primary;
        primary.entityType = QStringLiteral("well");
        primary.entityId = wellId;
        primary.assetId = primaryAsset.id;
        primary.role = QStringLiteral("well_log");
        primary.isPrimary = true;
        return cat.addEntity(well, &error) && cat.addAsset(pendingAsset, &error) &&
               cat.addAsset(primaryAsset, &error) && cat.addLink(pending, &error) &&
               cat.addLink(primary, &error);
    }
};
} // namespace

void AssetAssociationTests::attachResolvesPendingLinkWithoutStealingPrimary()
{
    Fixture f;
    QVERIFY(f.open());
    QString error;
    QVERIFY2(paleo::assetassociation::attachLink(&f.cat, 0, f.wellId, &error), qPrintable(error));
    const auto links = f.cat.links();
    QCOMPARE(links.size(), 2);
    QVERIFY(!links.at(0).unresolved);
    QCOMPARE(links.at(0).entityId, f.wellId);
    QVERIFY(links.at(0).note.isEmpty());
    // 方向 44 挂接契约：目标已有主关联时挂接为成员，不夺主。
    QVERIFY(!links.at(0).isPrimary);
    QVERIFY(links.at(1).isPrimary);
    QVERIFY(error.isEmpty());
}

void AssetAssociationTests::promoteDemotesOldPrimaryAndUnresolveClearsEntity()
{
    Fixture f;
    QVERIFY(f.open());
    QString error;
    QVERIFY(paleo::assetassociation::attachLink(&f.cat, 0, f.wellId, &error));
    QVERIFY2(paleo::assetassociation::setLinkPrimary(&f.cat, 0, &error), qPrintable(error));
    auto links = f.cat.links();
    QVERIFY(links.at(0).isPrimary);
    QVERIFY(!links.at(1).isPrimary);
    QVERIFY2(paleo::assetassociation::setLinkUnresolved(&f.cat, 1, &error), qPrintable(error));
    links = f.cat.links();
    QVERIFY(links.at(1).unresolved);
    QVERIFY(links.at(1).entityId.isEmpty());
    QVERIFY(!links.at(1).isPrimary);
}

void AssetAssociationTests::rejectionsPropagateReasonAndLeaveCatalogUnchanged()
{
    Fixture f;
    QVERIFY(f.open());
    const auto before = f.cat.links();
    QString error;
    QVERIFY(!paleo::assetassociation::attachLink(&f.cat, 99, f.wellId, &error)); // 越界
    QVERIFY(!error.isEmpty());
    error.clear();
    QVERIFY(!paleo::assetassociation::attachLink(&f.cat, 1, f.wellId, &error)); // 链接已决
    QVERIFY(!paleo::assetassociation::attachLink(&f.cat, 0, QString(), &error)); // 空实体 id
    QVERIFY(!paleo::assetassociation::setLinkUnresolved(&f.cat, 0, &error));     // 本来就未决
    QVERIFY(!paleo::assetassociation::setLinkPrimary(&f.cat, 0, &error));        // 未决不能升主
    QVERIFY(!error.isEmpty());
    const auto after = f.cat.links();
    QCOMPARE(after.size(), before.size());
    QCOMPARE(after.at(0).unresolved, before.at(0).unresolved);
    QCOMPARE(after.at(0).entityId, before.at(0).entityId);
    QCOMPARE(after.at(1).isPrimary, before.at(1).isPrimary);
    QCOMPARE(after.at(1).entityId, before.at(1).entityId);
}

void AssetAssociationTests::addEntityCreatesAndNullCatalogIsRefused()
{
    Fixture f;
    QVERIFY(f.open());
    CatalogEntity aux;
    aux.id = f.cat.nextEntityId(QStringLiteral("aux"));
    aux.entityType = QStringLiteral("auxiliary");
    aux.name = QStringLiteral("断层集合");
    QString error;
    QVERIFY2(paleo::assetassociation::addEntity(&f.cat, aux, &error), qPrintable(error));
    QCOMPARE(f.cat.entityById(aux.id).name, aux.name);

    // 调用方持有的是 QPointer 守下来的裸指针：目录已销毁时拒绝并给出原因。
    CatalogEntity probe;
    QVERIFY(!paleo::assetassociation::addEntity(nullptr, probe, &error));
    QVERIFY(!error.isEmpty());
    QVERIFY(!paleo::assetassociation::attachLink(nullptr, 0, f.wellId, &error));
    QVERIFY(!paleo::assetassociation::setLinkUnresolved(nullptr, 0, &error));
    QVERIFY(!paleo::assetassociation::setLinkPrimary(nullptr, 0, &error));
}

PALEO_QTEST_GUILESS_MAIN(AssetAssociationTests)
#include "tst_assetassociation.moc"
