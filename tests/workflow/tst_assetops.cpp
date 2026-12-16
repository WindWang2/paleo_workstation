// 层：测试壳
// 方向 30：workflow/assetops 契约测试——版本回滚（新版本指向旧内容、SHA 一致、
// 历史保留、篡改拒绝）、物理清理（磁盘+catalog 双清、血缘保护、外链源不碰）、
// 未决链接批量归位（与导入同一判据：恰一候选才挂）。纯 catalog 栈。
#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QSaveFile>
#include <QUuid>

#include "../src/catalog/datacatalog.h"
#include "../src/workflow/assetops.h"
#include "../src/services/operationretention.h"

using namespace paleo::assetops;

class TestAssetOps : public QObject
{
  Q_OBJECT

  static bool writeFile(const QString &path, const QByteArray &bytes)
  {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly))
      return false;
    f.write(bytes);
    f.close();
    QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::ReadUser |
                                    QFileDevice::ReadGroup | QFileDevice::ReadOther);
    return true;
  }

  // 建资产 + 两个受管版本（真实文件在盘）。
  struct ManagedAsset
  {
    QString assetId;
    QString v1, v2;         // 版本 id
    QString v1Sha, v2Sha;
    QString v1Abs, v2Abs;
  };

  // 建资产 + 两个受管版本（真实文件在盘）。失败 → false（调用方 QVERIFY）。
  static bool makeManagedAsset(DataCatalog &cat, const QDir &dir,
                               const QString &assetId, ManagedAsset *out)
  {
    ManagedAsset m;
    m.assetId = assetId;
    CatalogAsset a;
    a.id = assetId;
    a.type = QStringLiteral("well_log");
    a.format = QStringLiteral("las");
    a.displayName = assetId + QStringLiteral(".Las");
    QString err;
    if (!cat.addAsset(a, &err))
      return false;

    m.v1 = cat.nextVersionId();
    m.v2 = cat.nextVersionId();
    const QString rel1 = DataCatalog::managedPath(QStringLiteral("RAW"), assetId, m.v1,
                                                  QStringLiteral("a.las"));
    const QString rel2 = DataCatalog::managedPath(QStringLiteral("RAW"), assetId, m.v2,
                                                  QStringLiteral("a.las"));
    m.v1Abs = dir.filePath(rel1);
    m.v2Abs = dir.filePath(rel2);
    if (!writeFile(m.v1Abs, QByteArray("VERSION ONE\nCURVE\n")))
      return false;
    if (!writeFile(m.v2Abs, QByteArray("VERSION TWO COMPLETELY DIFFERENT\n")))
      return false;
    m.v1Sha = DataCatalog::sha256FileHex(m.v1Abs, &err);
    m.v2Sha = DataCatalog::sha256FileHex(m.v2Abs, &err);
    if (m.v1Sha.isEmpty() || m.v2Sha.isEmpty())
      return false;

    CatalogVersion ver1;
    ver1.id = m.v1;
    ver1.assetId = assetId;
    ver1.stage = QStringLiteral("RAW");
    ver1.versionNumber = 1;
    ver1.managed = true;
    ver1.path = rel1;
    ver1.sha256 = m.v1Sha;
    ver1.fileName = QStringLiteral("a.las");
    if (!cat.addVersion(ver1, &err))
      return false;
    CatalogVersion ver2 = ver1;
    ver2.id = m.v2;
    ver2.versionNumber = 2;
    ver2.path = rel2;
    ver2.sha256 = m.v2Sha;
    if (!cat.addVersion(ver2, &err))
      return false;
    *out = m;
    return true;
  }

private slots:
  void missingOperationInputVersionRefusesMetadataAndPhysicalPurge() {
    QTemporaryDir root;DataCatalog cat;QVERIFY(cat.open(root.path()));QDir dir(root.path());ManagedAsset output,input;
    QVERIFY(makeManagedAsset(cat,dir,"surviving-output",&output));QVERIFY(makeManagedAsset(cat,dir,"lost-input",&input));
    QJsonObject row{{"schemaVersion",2},{"operationId",QStringLiteral("op-")+QUuid::createUuid().toString(QUuid::WithoutBraces)},{"documentId","doc"},{"callerScope","scope"},{"clientRequestId","request"},
      {"stateRevision","1"},{"events",QJsonArray{}},{"key",QString::fromUtf8(QJsonDocument(QJsonArray{"doc","scope","request"}).toJson(QJsonDocument::Compact))},
      {"stagePlan",QJsonObject{{"targets",QJsonArray{}},{"parents",QJsonArray{input.v1}},{"outputSetId","set"},{"outputSpec",QJsonObject{}}}},
      {"preparedManifest",QJsonObject{}},{"artifactManifest",QJsonObject{}},{"presentationIntent",QJsonObject{}},{"externalRequest",QJsonObject{}},
      {"frozenRequest",QJsonObject{{"plan",QJsonObject{}}}}};
    row["planHash"]=paleo::storage::operationPlanHash(row["frozenRequest"].toObject(),row["stagePlan"].toObject(),row["presentationIntent"].toObject(),row["externalRequest"].toObject());
    const auto path=root.filePath(".paleo/capability-ops/operations.json");QDir().mkpath(QFileInfo(path).absolutePath());QSaveFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));const auto bytes=QJsonDocument(QJsonArray{row}).toJson(QJsonDocument::Compact);QCOMPARE(file.write(bytes),qint64(bytes.size()));QVERIFY(file.commit());
    QVERIFY(cat.removeAssets({input.assetId})); // Model a restored Catalog that lost the consumed row; bytes survive.
    const auto metadata=purgeAssets(&cat,root.path(),{output.assetId});QVERIFY(metadata.purgedAssetIds.isEmpty());QVERIFY(!metadata.failedAssets.isEmpty());
    QVERIFY(!cat.assetById(output.assetId).id.isEmpty());
    const auto physical=purgeManagedFiles(root.path(),{input.v1Abs},cat.versions());QCOMPARE(physical.bytesFreed,qint64(0));
    QVERIFY(physical.failedAssets.contains("operation_retention_version_missing"));QVERIFY(QFileInfo::exists(input.v1Abs));QVERIFY(QFileInfo::exists(output.v1Abs));
  }
  void operationRootsBlockMetadataAndLastMomentPhysicalDeletion() {
    QTemporaryDir tmp;DataCatalog cat;QVERIFY(cat.open(tmp.path()));QDir dir(tmp.path());ManagedAsset asset;
    QVERIFY(makeManagedAsset(cat,dir,"protected-asset",&asset));
    const auto path=dir.filePath(".paleo/capability-ops/operations.json");QDir().mkpath(QFileInfo(path).absolutePath());
    auto persist=[&](const QJsonArray &rows){QSaveFile file(path);const auto bytes=QJsonDocument(rows).toJson(QJsonDocument::Compact);
      return file.open(QIODevice::WriteOnly)&&file.write(bytes)==bytes.size()&&file.commit();};
    // A frozen source without a projected Catalog version still retains bytes.
    QJsonObject row{{"schemaVersion",2},{"operationId",QStringLiteral("op-")+QUuid::createUuid().toString(QUuid::WithoutBraces)},
      {"stagePlan",QJsonObject{{"targets",QJsonArray{}},{"parents",QJsonArray{}},{"outputSetId","set"},{"outputSpec",QJsonObject{}}}},
      {"documentId","doc"},{"callerScope","scope"},{"clientRequestId","request"},{"stateRevision","1"},{"events",QJsonArray{}},
      {"key",QString::fromUtf8(QJsonDocument(QJsonArray{"doc","scope","request"}).toJson(QJsonDocument::Compact))},
      {"preparedManifest",QJsonObject{}},{"artifactManifest",QJsonObject{}},
      {"presentationIntent",QJsonObject{}},{"externalRequest",QJsonObject{}},
      {"frozenRequest",QJsonObject{{"plan",QJsonObject{{"sourceVerification",QJsonObject{{"path",asset.v1Abs},{"versionId",""}}}}}}}};
    row["planHash"]=paleo::storage::operationPlanHash(row["frozenRequest"].toObject(),row["stagePlan"].toObject(),
      row["presentationIntent"].toObject(),row["externalRequest"].toObject());
    QVERIFY(persist({row}));const auto first=purgeAssets(&cat,tmp.path(),{asset.assetId});
    QVERIFY(first.purgedAssetIds.isEmpty());QVERIFY(!first.failedAssets.isEmpty());QVERIFY(!cat.assetById(asset.assetId).id.isEmpty());
    QVERIFY(QFileInfo::exists(asset.v1Abs));
    const auto direct=purgeManagedFiles(tmp.path(),{asset.v1Abs},{});QCOMPARE(direct.bytesFreed,qint64(0));QVERIFY(!direct.leftoverFiles.isEmpty());
    QVERIFY(persist({}));const auto empty=purgeManagedFiles(tmp.path(),{asset.v1Abs},{});QVERIFY(empty.leftoverFiles.isEmpty());QVERIFY(!QFileInfo::exists(asset.v1Abs));
    row["schemaVersion"]=99;QVERIFY(persist({row}));
    const auto unknown=purgeManagedFiles(tmp.path(),{asset.v2Abs},{});QCOMPARE(unknown.bytesFreed,qint64(0));QVERIFY(QFileInfo::exists(asset.v2Abs));
    const auto noMetadata=purgeAssets(&cat,tmp.path(),{asset.assetId});QVERIFY(noMetadata.purgedAssetIds.isEmpty());QVERIFY(!cat.assetById(asset.assetId).id.isEmpty());
  }
  void rollbackManagedPointsNewVersionAtOldContent()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    DataCatalog cat;
    QString err;
    QVERIFY(cat.open(dir.absolutePath(), &err));
    ManagedAsset m;
    QVERIFY(makeManagedAsset(cat, dir, QStringLiteral("ast-1"), &m));

    QString rerr;
    const RollbackOutcome out = rollbackToVersion(&cat, dir.absolutePath(),
                                                  m.assetId, m.v1, &rerr);
    QVERIFY2(!out.versionId.isEmpty(), qPrintable(rerr));
    QCOMPARE(out.versionNumber, 3);
    QCOMPARE(out.sha256, m.v1Sha);

    // 历史全保留 + 新版本成为 currentVersion。
    const QVector<CatalogVersion> versions = cat.versionsForAsset(m.assetId);
    QCOMPARE(versions.size(), 3);
    const CatalogVersion cur = cat.currentVersion(m.assetId);
    QCOMPARE(cur.id, out.versionId);
    QCOMPARE(cur.versionNumber, 3);
    QCOMPARE(cur.sha256, m.v1Sha);
    QCOMPARE(cur.parentVersionIds, QStringList{m.v1});
    QCOMPARE(cur.extra.value(QStringLiteral("rollbackOf")).toString(), m.v1);

    // 文件字节 == 目标版本内容（不是 v2）。
    QFile f(cat.resolvedVersionPath(dir.absolutePath(), cur));
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), QByteArray("VERSION ONE\nCURVE\n"));
    QVERIFY(QFileInfo(f.fileName()).permission(QFile::ReadOwner));
    QVERIFY(!QFileInfo(f.fileName()).permission(QFile::WriteOwner)); // 只读纪律

    // 回滚到当前版本 → 拒绝。
    QString e2;
    QVERIFY(rollbackToVersion(&cat, dir.absolutePath(), m.assetId, cur.id, &e2).versionId.isEmpty());
    QVERIFY(!e2.isEmpty());
    // 别的资产的版本 id → 拒绝。
    QVERIFY(rollbackToVersion(&cat, dir.absolutePath(), QStringLiteral("ast-other"), m.v1, &e2)
                .versionId.isEmpty());
  }

  void rollbackRejectsTamperedTarget()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    DataCatalog cat;
    QString err;
    QVERIFY(cat.open(dir.absolutePath(), &err));
    ManagedAsset m;
    QVERIFY(makeManagedAsset(cat, dir, QStringLiteral("ast-1"), &m));

    // 篡改 v1 盘上字节（目录夹带写权限）。
    QFile::setPermissions(m.v1Abs, QFile::permissions(m.v1Abs) | QFileDevice::WriteOwner);
    {
      QFile f(m.v1Abs);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("EVIL CONTENT");
    }

    QString rerr;
    const RollbackOutcome out = rollbackToVersion(&cat, dir.absolutePath(),
                                                  m.assetId, m.v1, &rerr);
    QVERIFY(out.versionId.isEmpty());
    QVERIFY(rerr.contains(QStringLiteral("SHA-256")));
    QCOMPARE(cat.versionsForAsset(m.assetId).size(), 2); // 未新增版本行
  }

  void rollbackExternalIsZeroCopy()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    DataCatalog cat;
    QString err;
    QVERIFY(cat.open(dir.absolutePath(), &err));
    CatalogAsset a;
    a.id = QStringLiteral("ast-x");
    a.type = QStringLiteral("seismic");
    a.format = QStringLiteral("sgy");
    a.displayName = QStringLiteral("ext.sgy");
    QVERIFY(cat.addAsset(a, &err));
    const QString p1 = dir.filePath(QStringLiteral("one.sgy"));
    const QString p2 = dir.filePath(QStringLiteral("two.sgy"));
    QVERIFY(writeFile(p1, QByteArray("ONE")));
    QVERIFY(writeFile(p2, QByteArray("TWO")));
    const QString sha1 = DataCatalog::sha256FileHex(p1, &err);
    CatalogVersion v1;
    v1.id = QStringLiteral("vx1");
    v1.assetId = a.id;
    v1.stage = QStringLiteral("RAW");
    v1.versionNumber = 1;
    v1.managed = false;
    v1.path = p1;
    v1.sha256 = sha1;
    v1.fileName = QStringLiteral("one.sgy");
    QVERIFY(cat.addVersion(v1, &err));
    CatalogVersion v2 = v1;
    v2.id = QStringLiteral("vx2");
    v2.versionNumber = 2;
    v2.path = p2;
    v2.sha256 = DataCatalog::sha256FileHex(p2, &err);
    v2.fileName = QStringLiteral("two.sgy");
    QVERIFY(cat.addVersion(v2, &err));

    QString rerr;
    const RollbackOutcome out = rollbackToVersion(&cat, dir.absolutePath(), a.id,
                                                  QStringLiteral("vx1"), &rerr);
    QVERIFY2(!out.versionId.isEmpty(), qPrintable(rerr));
    const CatalogVersion cur = cat.currentVersion(a.id);
    QVERIFY(!cur.managed);
    QCOMPARE(cur.path, p1);       // 指向目标源路径
    QCOMPARE(cur.sha256, sha1);   // 留底一致
    QCOMPARE(cat.versionsForAsset(a.id).size(), 3);

    // PW-038：外链目标被改写（sha 不符）→ 拒绝回滚，索引不增版本。
    // #756：writeFile 落盘即置为只读（见上方 helper），先补回写权限再做篡改——
    // 否则 QVERIFY 先红在 open(WriteOnly)（Linux CI uid 1000 下只读文件不可写），
    // 下面的篡改拒绝路径从未被执行，PW-038 实际零覆盖。
    QFile::setPermissions(p2, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                QFileDevice::ReadUser | QFileDevice::WriteUser |
                                QFileDevice::ReadGroup | QFileDevice::WriteGroup |
                                QFileDevice::ReadOther | QFileDevice::WriteOther);
    QVERIFY(writeFile(p2, QByteArray("TAMPERED")));
    QString terr;
    const RollbackOutcome bad = rollbackToVersion(&cat, dir.absolutePath(), a.id,
                                                  QStringLiteral("vx2"), &terr);
    QVERIFY(bad.versionId.isEmpty());
    QVERIFY(!terr.isEmpty());
    QCOMPARE(cat.versionsForAsset(a.id).size(), 3);
  }

  void compareVersionsReportsMetaAndTextDiff()
  {
    QTemporaryDir tmp;
    QDir dir(tmp.path());
    DataCatalog cat;
    QString err;
    QVERIFY(cat.open(dir.absolutePath(), &err));
    ManagedAsset m;
    QVERIFY(makeManagedAsset(cat, dir, QStringLiteral("ast-1"), &m));
    const CatalogVersion v1 = cat.versionById(m.v1);
    const CatalogVersion v2 = cat.versionById(m.v2);

    const VersionCompare c = compareVersions(dir.absolutePath(), v1, v2);
    QVERIFY(c.shaKnown);
    QVERIFY(!c.sameSha);
    QCOMPARE(c.sizeA, QFileInfo(m.v1Abs).size());
    QCOMPARE(c.sizeB, QFileInfo(m.v2Abs).size());
    QVERIFY(c.textCompared); // las 属文本白名单
    QVERIFY(c.linesA > 0 || c.linesB > 0);
    QVERIFY(!c.differingLines.isEmpty());

    const VersionCompare same = compareVersions(dir.absolutePath(), v1, v1);
    QVERIFY(same.sameSha);
    QVERIFY(same.fieldDiffs.isEmpty());
    QVERIFY(same.differingLines.isEmpty());
  }

  // opt-01 U5：受管版本的 path 越出工程（绝对路径 / 经符号链接逃逸）时
  // 对比必须视为不可读——旧实现回落原始 v.path，直接读出工程外文件内容。
  void compareVersionsRefusesManagedPathOutsideProject()
  {
    QTemporaryDir tmp, outside;
    QVERIFY(tmp.isValid() && outside.isValid());
    QDir dir(tmp.path());
    DataCatalog cat;
    QString err;
    QVERIFY(cat.open(dir.absolutePath(), &err));
    ManagedAsset m;
    QVERIFY(makeManagedAsset(cat, dir, QStringLiteral("ast-1"), &m));
    const QString secret = QDir(outside.path()).filePath(QStringLiteral("secret.las"));
    QVERIFY(writeFile(secret, QByteArray("OUTSIDE SECRET\n")));

    const CatalogVersion v1 = cat.versionById(m.v1);
    CatalogVersion rogue = v1; // 受管记录被写坏成工程外绝对路径
    rogue.id = QStringLiteral("ver-rogue");
    rogue.path = secret;
    const VersionCompare c = compareVersions(dir.absolutePath(), v1, rogue);
    QCOMPARE(c.sizeA, QFileInfo(m.v1Abs).size());
    QCOMPARE(c.sizeB, qint64(-1));
    QVERIFY(!c.textCompared);
    for (const QString &line : c.differingLines)
      QVERIFY2(!line.contains(QStringLiteral("SECRET")), qPrintable(line));
#ifndef Q_OS_WIN
    // 工程内符号链接目录指向工程外：相对路径同样拒读（不回落 CWD/原路径）。
    QVERIFY(QFile::link(outside.path(), dir.filePath(QStringLiteral("escape"))));
    CatalogVersion linked = v1;
    linked.id = QStringLiteral("ver-linked");
    linked.path = QStringLiteral("escape/secret.las");
    QVERIFY(DataCatalog::resolvedVersionPath(dir.absolutePath(), linked).isEmpty());
    const QString cwd = QDir::currentPath();
    QVERIFY(QDir::setCurrent(dir.absolutePath())); // 旧回落会相对 CWD 读到逃逸目标
    const VersionCompare viaLink = compareVersions(dir.absolutePath(), v1, linked);
    QDir::setCurrent(cwd);
    QCOMPARE(viaLink.sizeB, qint64(-1));
    QVERIFY(!viaLink.textCompared);
#endif
    // 原始资产不受损：受管 v1 字节原样。
    QFile f(m.v1Abs);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), QByteArray("VERSION ONE\nCURVE\n"));
  }

  // opt-01 U6：差异样本两侧分摊——旧实现 A 侧差异块 ≥40 行时 B 侧零样本。
  void compareVersionsSamplesBothSides()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    QByteArray a, b;
    for (int i = 0; i < 60; ++i)
    {
      a += "OLD " + QByteArray::number(i) + "\n";
      b += "NEW " + QByteArray::number(i) + "\n";
    }
    QVERIFY(writeFile(dir.filePath(QStringLiteral("a.txt")), a));
    QVERIFY(writeFile(dir.filePath(QStringLiteral("b.txt")), b));
    CatalogVersion va;
    va.id = QStringLiteral("va");
    va.managed = false;
    va.path = dir.filePath(QStringLiteral("a.txt"));
    va.fileName = QStringLiteral("a.txt");
    CatalogVersion vb = va;
    vb.id = QStringLiteral("vb");
    vb.path = dir.filePath(QStringLiteral("b.txt"));
    vb.fileName = QStringLiteral("b.txt");
    const VersionCompare c = compareVersions(dir.absolutePath(), va, vb);
    QVERIFY(c.textCompared);
    QCOMPARE(c.linesA, 60);
    QCOMPARE(c.linesB, 60);
    QCOMPARE(c.differingLines.size(), 40);
    int minus = 0, plus = 0;
    for (const QString &l : c.differingLines)
      (l.startsWith(QLatin1Char('-')) ? minus : plus) += 1;
    QCOMPARE(minus, 20);
    QCOMPARE(plus, 20);
    QCOMPARE(c.differingLines.first(), QStringLiteral("- OLD 0"));
    QCOMPARE(c.differingLines.at(20), QStringLiteral("+ NEW 0"));
    // 一侧短：余量让给另一侧（3 + 37）。
    QByteArray shortB = "X\nY\nZ\n";
    QVERIFY(writeFile(dir.filePath(QStringLiteral("c.txt")), shortB));
    vb.path = dir.filePath(QStringLiteral("c.txt"));
    vb.fileName = QStringLiteral("c.txt");
    const VersionCompare d = compareVersions(dir.absolutePath(), va, vb);
    QCOMPARE(d.differingLines.size(), 40);
    QCOMPARE(d.differingLines.last(), QStringLiteral("+ Z"));
  }

  void purgeDoubleClearsAndGuardsLineage()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    DataCatalog cat;
    QString err;
    QVERIFY(cat.open(dir.absolutePath(), &err));
    ManagedAsset raw;
    QVERIFY(makeManagedAsset(cat, dir, QStringLiteral("ast-raw"), &raw));

    // 派生资产引用 raw v1 → raw 受血缘保护。
    CatalogAsset derived;
    derived.id = QStringLiteral("ast-der");
    derived.type = QStringLiteral("thickness");
    derived.format = QStringLiteral("tif");
    derived.displayName = QStringLiteral("thickness.tif");
    QVERIFY(cat.addAsset(derived, &err));
    const QString drel = DataCatalog::managedPath(QStringLiteral("DERIVED"), derived.id,
                                                  QStringLiteral("ver-d"),
                                                  QStringLiteral("thickness.tif"));
    const QString dabs = dir.filePath(drel);
    QVERIFY(writeFile(dabs, QByteArray("DERIVED BYTES")));
    CatalogVersion dv;
    dv.id = QStringLiteral("ver-d");
    dv.assetId = derived.id;
    dv.stage = QStringLiteral("DERIVED");
    dv.versionNumber = 1;
    dv.managed = true;
    dv.path = drel;
    dv.sha256 = DataCatalog::sha256FileHex(dabs, &err);
    dv.fileName = QStringLiteral("thickness.tif");
    dv.parentVersionIds = QStringList{raw.v1};
    QVERIFY(cat.addVersion(dv, &err));

    EntityAssetLink link;
    link.entityType = QStringLiteral("well");
    link.entityId = QStringLiteral("w-nope"); // 无实体也允许（链接表自便）
    link.assetId = raw.assetId;
    link.role = QStringLiteral("well_log");
    QVERIFY(cat.addLink(link, &err));

    // 血缘保护：raw 删不掉。
    PurgeOutcome p1 = purgeAssets(&cat, dir.absolutePath(), {raw.assetId});
    QCOMPARE(p1.purgedAssetIds.size(), 0);
    QVERIFY(p1.failedAssets.size() == 1);
    QVERIFY(QFileInfo::exists(raw.v1Abs));

    // 先删派生再删 raw → 双清。
    PurgeOutcome p2 = purgeAssets(&cat, dir.absolutePath(), {derived.id});
    QCOMPARE(p2.purgedAssetIds, QStringList{derived.id});
    QVERIFY(!QFileInfo::exists(dabs));
    QVERIFY(p2.bytesFreed > 0);
    QVERIFY(cat.assetById(derived.id).id.isEmpty());

    PurgeOutcome p3 = purgeAssets(&cat, dir.absolutePath(), {raw.assetId});
    QCOMPARE(p3.purgedAssetIds, QStringList{raw.assetId});
    QVERIFY(!QFileInfo::exists(raw.v1Abs));
    QVERIFY(!QFileInfo::exists(raw.v2Abs));
    QVERIFY(cat.assetById(raw.assetId).id.isEmpty());
    QVERIFY(cat.versionsForAsset(raw.assetId).isEmpty());
    QVERIFY(cat.linksForAsset(raw.assetId).isEmpty());
    QVERIFY(p3.bytesFreed > 0);

    // 重开 catalog：sqlite 侧同样双清。
    DataCatalog cat2;
    QVERIFY(cat2.open(dir.absolutePath(), &err));
    QVERIFY(cat2.assetById(raw.assetId).id.isEmpty());
    QVERIFY(cat2.versions().isEmpty());
    QVERIFY(cat2.links().isEmpty());
  }

  // 索引级删除（只删数据对象，文件一律不动）：受管副本与外链源文件都保留；
  // 血缘保护透传（被派生引用的资产拒绝且索引不动）。
  void removeKeepFilesDeletesIndexOnly()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    DataCatalog cat;
    QString err;
    QVERIFY(cat.open(dir.absolutePath(), &err));

    ManagedAsset raw;
    QVERIFY(makeManagedAsset(cat, dir, QStringLiteral("ast-keep"), &raw));

    // 外链资产：工程外源文件。
    const QString extSrc = dir.filePath(QStringLiteral("outside/external.las"));
    QVERIFY(writeFile(extSrc, QByteArray("EXTERNAL BYTES\n")));
    CatalogAsset ext;
    ext.id = QStringLiteral("ast-ext");
    ext.type = QStringLiteral("well_log");
    ext.format = QStringLiteral("las");
    ext.displayName = QStringLiteral("external.las");
    QVERIFY(cat.addAsset(ext, &err));
    CatalogVersion ev;
    ev.id = QStringLiteral("ver-ext");
    ev.assetId = ext.id;
    ev.stage = QStringLiteral("RAW");
    ev.versionNumber = 1;
    ev.managed = false;
    ev.path = extSrc;
    ev.sha256 = DataCatalog::sha256FileHex(extSrc, &err);
    ev.fileName = QStringLiteral("external.las");
    QVERIFY(cat.addVersion(ev, &err));

    // 派生资产引用 raw.v1 → raw 受血缘保护。
    CatalogAsset derived;
    derived.id = QStringLiteral("ast-der-keep");
    derived.type = QStringLiteral("thickness");
    derived.format = QStringLiteral("tif");
    derived.displayName = QStringLiteral("thickness.tif");
    QVERIFY(cat.addAsset(derived, &err));
    CatalogVersion dv;
    dv.id = QStringLiteral("ver-der-keep");
    dv.assetId = derived.id;
    dv.stage = QStringLiteral("DERIVED");
    dv.versionNumber = 1;
    dv.managed = false;
    dv.path = dir.filePath(QStringLiteral("outside/derived.tif"));
    dv.fileName = QStringLiteral("thickness.tif");
    dv.parentVersionIds = QStringList{raw.v1};
    QVERIFY(cat.addVersion(dv, &err));

    // 血缘保护：引用方在库 → 拒绝且索引不动。
    QString kerr;
    QVERIFY(!removeAssetsKeepFiles(&cat, {raw.assetId}, &kerr));
    QVERIFY(!cat.assetById(raw.assetId).id.isEmpty());
    QVERIFY(QFileInfo::exists(raw.v1Abs));

    // 先删引用方，再删受管 + 外链两组：索引删净、文件全在。
    QVERIFY(removeAssetsKeepFiles(&cat, {derived.id}, &kerr));
    QVERIFY(removeAssetsKeepFiles(&cat, {raw.assetId, ext.id}, &kerr));
    QVERIFY(cat.assetById(raw.assetId).id.isEmpty());
    QVERIFY(cat.assetById(ext.id).id.isEmpty());
    QVERIFY(cat.versionsForAsset(raw.assetId).isEmpty());
    QVERIFY(QFileInfo::exists(raw.v1Abs));   // 受管副本保留（孤儿，治理面收）
    QVERIFY(QFileInfo::exists(raw.v2Abs));
    QVERIFY(QFileInfo::exists(extSrc));      // 外链源文件永不碰

    // 重开 catalog：索引删除持久化，文件仍在。
    DataCatalog cat2;
    QVERIFY(cat2.open(dir.absolutePath(), &err));
    QVERIFY(cat2.assets().isEmpty());
    QVERIFY(QFileInfo::exists(raw.v1Abs));
    QVERIFY(QFileInfo::exists(extSrc));
  }

  void pendingResolveProposesExactlyOneMatchOnly()
  {
    QTemporaryDir tmp;
    QDir dir(tmp.path());
    DataCatalog cat;
    QString err;
    QVERIFY(cat.open(dir.absolutePath(), &err));

    auto addWell = [&cat, &err](const QString &id, const QString &name) {
      CatalogEntity e;
      e.id = id;
      e.entityType = QStringLiteral("well");
      e.name = name;
      QVERIFY2(cat.addEntity(e, &err), qPrintable(err));
    };
    addWell(QStringLiteral("w1"), QStringLiteral("A1"));
    addWell(QStringLiteral("w2"), QStringLiteral("B-1"));
    addWell(QStringLiteral("w3"), QStringLiteral("B 1")); // 归一化后与 B-1 同名 → 歧义

    auto addPendingLog = [&cat, &err, &dir](const QString &assetId, const QString &fileName,
                                      const QString &note) {
      CatalogAsset a;
      a.id = assetId;
      a.type = QStringLiteral("well_log");
      a.format = QStringLiteral("las");
      a.displayName = fileName;
      QVERIFY2(cat.addAsset(a, &err), qPrintable(err));
      const QString rel = DataCatalog::managedPath(QStringLiteral("RAW"), assetId,
                                                   QStringLiteral("v-") + assetId, fileName);
      writeFile(dir.filePath(rel), QByteArray("~LOG\n"));
      CatalogVersion v;
      v.id = QStringLiteral("v-") + assetId;
      v.assetId = assetId;
      v.stage = QStringLiteral("RAW");
      v.versionNumber = 1;
      v.managed = true;
      v.path = rel;
      v.sha256 = DataCatalog::sha256FileHex(dir.filePath(rel), &err);
      v.fileName = fileName;
      QVERIFY2(cat.addVersion(v, &err), qPrintable(err));
      EntityAssetLink l;
      l.entityType = QStringLiteral("well");
      l.assetId = assetId;
      l.role = QStringLiteral("well_log");
      l.unresolved = true;
      l.note = note;
      QVERIFY2(cat.addLink(l, &err), qPrintable(err));
    };

    // A1.Las → 恰一候选（w1）；B1.Las → 两候选（w2/w3 归一化同名）；C9.Las → 零。
    addPendingLog(QStringLiteral("pa"), QStringLiteral("A1.Las"),
                  QStringLiteral("未匹配井名: A1"));
    addPendingLog(QStringLiteral("pb"), QStringLiteral("B1.Las"),
                  QStringLiteral("候选: b-1, b 1"));
    addPendingLog(QStringLiteral("pc"), QStringLiteral("C9.Las"),
                  QStringLiteral("未匹配井名: C9"));

    const QVector<PendingProposal> props = proposablePendingLinks(&cat);
    QCOMPARE(props.size(), 1);
    QCOMPARE(props.first().assetId, QStringLiteral("pa"));
    QCOMPARE(props.first().wellId, QStringLiteral("w1"));
    QVERIFY(props.first().linkIndex >= 0);

    // 应用后：pa 挂到 w1；其余未决仍在。
    QString aerr;
    const int n = applyPendingResolutions(&cat, {props.first().linkIndex}, &aerr);
    QCOMPARE(n, 1);
    QCOMPARE(cat.unresolvedLinks().size(), 2);
    bool attached = false;
    for (const EntityAssetLink &l : cat.linksForAsset(QStringLiteral("pa")))
      if (!l.unresolved && l.entityId == QStringLiteral("w1"))
        attached = true;
    QVERIFY(attached);

    // 主关联已占：w1 的 well_log 已有已决主关联——同角色另一未决不再提议。
    addPendingLog(QStringLiteral("pd"), QStringLiteral("A1-2.Las"),
                  QStringLiteral("未匹配井名: A1"));
    // 文件名主名 A1-2 归一化 a12 ≠ a1，走 note 兜底 A1 → 但主位已占 → 不提议。
    const QVector<PendingProposal> props2 = proposablePendingLinks(&cat);
    for (const PendingProposal &p : props2)
      QVERIFY(p.assetId != QStringLiteral("pd"));
  }

  // 方向 44 挂接契约（收口）：applyPendingResolutions 的「有主不夺」分支。
  // 契约底层已由 attachLink 自身保证（挂接不夺主）——本用例钉工作流层语义：
  // 目标井已有主关联时不再归位该链接（提议面跳过），即使归位也不会换主。
  void pendingResolutionNeverStealsPrimary()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    DataCatalog cat;
    QString err;
    QVERIFY(cat.open(dir.absolutePath(), &err));

    CatalogEntity w;
    w.id = QStringLiteral("w1");
    w.entityType = QStringLiteral("well");
    w.name = QStringLiteral("A1");
    QVERIFY(cat.addEntity(w, &err));

    auto addLog = [&](const QString &id, const QString &file, bool primary,
                      const QString &note) {
      CatalogAsset a;
      a.id = id;
      a.type = QStringLiteral("well_log");
      a.displayName = file;
      QVERIFY(cat.addAsset(a, &err));
      CatalogVersion v;
      v.id = id + QStringLiteral("-v");
      v.assetId = id;
      v.stage = QStringLiteral("RAW");
      v.versionNumber = 1;
      v.managed = false;
      v.fileName = file;
      QVERIFY(cat.addVersion(v, &err));
      EntityAssetLink l;
      l.entityType = QStringLiteral("well");
      l.assetId = id;
      l.role = QStringLiteral("well_log");
      if (primary)
      {
        l.entityId = QStringLiteral("w1");
        l.isPrimary = true;
      }
      else
      {
        l.unresolved = true;
        l.note = note;
      }
      QVERIFY(cat.addLink(l, &err));
    };

    // 主文件已挂；另一未决链接的 note 记 A1（唯一匹配 w1）——但主位已占。
    addLog(QStringLiteral("prim"), QStringLiteral("A1.Las"), true, QString());
    addLog(QStringLiteral("pend"), QStringLiteral("B2.Las"), false,
           QStringLiteral("未匹配井名: A1"));

    // 提议面：proposablePendingLinks 对「目标已有主关联」的未决链接不提议
    const auto pending = cat.unresolvedLinks();
    QCOMPARE(pending.size(), 1);
    const QVector<paleo::assetops::PendingProposal> props =
        paleo::assetops::proposablePendingLinks(&cat);
    for (const paleo::assetops::PendingProposal &p : props)
      QVERIFY(p.assetId != QLatin1String("pend"));

    // 执行面：即使直接归位（越过提议面），attachLink 也不夺主（方向 44 契约）
    int pendIdx = -1;
    const auto links = cat.links();
    for (int i = 0; i < links.size(); ++i)
      if (links.at(i).unresolved)
        pendIdx = i;
    QVERIFY(pendIdx >= 0);
    QString aerr;
    QVERIFY(cat.attachLink(pendIdx, QStringLiteral("w1"), &aerr));
    const auto after = cat.links();
    bool sawPrimaryPrim = false;
    bool sawMemberPend = false;
    for (const EntityAssetLink &l : after)
    {
      if (l.assetId == QLatin1String("prim") && l.isPrimary)
        sawPrimaryPrim = true;
      if (l.assetId == QLatin1String("pend") && !l.isPrimary && !l.unresolved)
        sawMemberPend = true;
    }
    QVERIFY(sawPrimaryPrim); // 主文件不动
    QVERIFY(sawMemberPend);  // 新挂链接为成员
  }

  // B3（方向 01）：回滚复活目标字节的语义元数据（depthMd 深度锚等 extra）
  // ——旧缺陷丢 extra，井道按深度挂图/图例展示在回滚后失效；同时 stale
  // 标记不得随行（否则 removeStaleVersions 会视当前版本可清）。
  void rollbackCarriesTargetExtraWithoutStaleMarks()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QDir dir(tmp.path());
    DataCatalog cat;
    QString err;
    QVERIFY(cat.open(dir.absolutePath(), &err));
    ManagedAsset m;
    QVERIFY(makeManagedAsset(cat, dir, QStringLiteral("ast-1"), &m));

    // v1 带深度锚 + 被取代标记（supersede 后的旧版本常态）。
    QVERIFY(cat.updateVersionExtra(m.v1, QStringLiteral("depthMd"), 1849.35, &err));
    QVERIFY(cat.updateVersionExtra(m.v1, QStringLiteral("stale"), true, &err));
    QVERIFY(cat.updateVersionExtra(m.v1, QStringLiteral("staleReason"),
                                   QStringLiteral("superseded"), &err));

    QString rerr;
    const RollbackOutcome out = rollbackToVersion(&cat, dir.absolutePath(),
                                                  m.assetId, m.v1, &rerr);
    QVERIFY2(!out.versionId.isEmpty(), qPrintable(rerr));
    const CatalogVersion cur = cat.currentVersion(m.assetId);
    QCOMPARE(cur.id, out.versionId);
    QCOMPARE(cur.extra.value(QStringLiteral("depthMd")).toDouble(), 1849.35);
    QCOMPARE(cur.extra.value(QStringLiteral("rollbackOf")).toString(), m.v1);
    QVERIFY(!cur.extra.contains(QStringLiteral("stale")));
    QVERIFY(!cur.extra.contains(QStringLiteral("staleReason")));
    // 目标原件的 extra 不被改写（回滚零侵入）。
    const CatalogVersion v1 = cat.versionById(m.v1);
    QCOMPARE(v1.extra.value(QStringLiteral("depthMd")).toDouble(), 1849.35);
    QVERIFY(v1.extra.value(QStringLiteral("stale")).toBool());
  }
};

PALEO_QTEST_MAIN(TestAssetOps)
#include "tst_assetops.moc"
