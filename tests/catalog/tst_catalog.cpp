// 层：测试壳
#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QElapsedTimer>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJsonObject>
#include <QFile>
#include <QDir>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <ogr_api.h>

#include "../../src/catalog/datacatalog.h"
#include "../../src/catalog/purgelease.h"
#include "../perfbudget_relax.h"

#include <algorithm>
#include <functional>
#include <limits>
#include <memory>
#include <thread>

#ifdef Q_OS_WIN
#include <windows.h>
#endif

namespace
{
int g_catalogSqlConn = 0;

bool withCatalogSqlite(const QString &path, const std::function<bool(QSqlDatabase &)> &fn)
{
  const QString name = QStringLiteral("tst_catalog_sql_%1").arg(++g_catalogSqlConn);
  bool ok = false;
  {
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    db.setDatabaseName(path);
    if (db.open())
    {
      QSqlQuery pragma(db);
      pragma.exec(QStringLiteral("PRAGMA busy_timeout = 5000"));
      ok = fn(db);
    }
    db.close();
  }
  QSqlDatabase::removeDatabase(name);
  return ok;
}

int sqliteEntityCount(const QString &path)
{
  int n = -1;
  withCatalogSqlite(path, [&](QSqlDatabase &db) {
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("SELECT count(*) FROM entities")) || !q.next())
      return false;
    n = q.value(0).toInt();
    return true;
  });
  return n;
}

QString sqliteText(const QString &path, const QString &sql)
{
  QString out;
  withCatalogSqlite(path, [&](QSqlDatabase &db) {
    QSqlQuery q(db);
    if (!q.exec(sql) || !q.next())
      return false;
    out = q.value(0).toString();
    return true;
  });
  return out;
}

void dropSqliteSidecars(const QString &sqlite)
{
  QFile::remove(sqlite + QStringLiteral("-wal"));
  QFile::remove(sqlite + QStringLiteral("-shm"));
}

CatalogVersion relocatedRawVersion(const CatalogVersion &raw, int number, const QString &path)
{
  auto next=raw;
  next.id=QStringLiteral("ver-relocated");next.versionNumber=number;
  next.path=path;next.sourceUri=path;next.fileName=QStringLiteral("moved.las");
  const QVariantMap source{{"documentId","catalog-relocation-test"},{"modelStoreId","catalog:"+raw.assetId},
    {"sourceId","0"},{"fileRevisionId",raw.sha256}};
  next.extra.insert("relocatedFrom",raw.id);
  next.extra.insert("documentSourceOperation","move-raw");
  next.extra.insert("documentSourceRequest",QVariantMap{{"source",source},{"newPath",path}});
  return next;
}

CatalogAsset deleteChainAsset(const QString &id)
{
  CatalogAsset asset;
  asset.id = id;
  asset.type = QStringLiteral("well_log");
  asset.displayName = id;
  return asset;
}

CatalogVersion deleteChainVersion(const QString &id, const QString &assetId,
                                  const QString &stage, int number = 1)
{
  CatalogVersion version;
  version.id = id;
  version.assetId = assetId;
  version.stage = stage;
  version.versionNumber = number;
  version.managed = false;
  version.fileName = id + QStringLiteral(".dat");
  return version;
}
} // namespace

// plan §3 数据模型：实体—关联—资产—版本。查询走内存，盘上主库是 catalog.sqlite。
// 覆盖：JSON round-trip、井名规范化身份解析、双候选不合并（unresolved 语义）、
// 版本不可变递增、revision 单调。
class TestCatalog : public QObject
{
  Q_OBJECT

private slots:
  void roundTripsThroughJson();
  void normalizesWellName();
  void resolvesWellByName();
  void ambiguousNameYieldsBothCandidates();
  void unresolvedLinkRoundTripsWithEmptyEntityId();
  void resolvedLinkStillNeedsEntityId();
  void currentVersionPicksHighestNumber();
  void derivedVersionWithSameAssetParentIsNotBornStale();
  void rawRelocationPreservesDerivedChain_data();
  void rawRelocationPreservesDerivedChain();
  void historicalRawRelocationInvalidatesNewerInputs_data();
  void historicalRawRelocationInvalidatesNewerInputs();
  void managedPathLayout();
  void unsafePathSegmentsRejected();
  void versionBySha256FindsStored();
  void managedPathRejectsSymlinksAndTraversal();
  void managedCatalogLoadRejectsEscape();
  void addLinkDemotesPreviousPrimaryForSameRole();
  void attachLinkResolvesUnresolvedAndDemotes();
  void linkMutationsUpdateIndexBeforeChangedSignal();
  // ---- pass 2：T17/T20/T33 ----
  void versionSeqRestoredAfterReload();           // T17
  void duplicateVersionIdRejected();              // T17
  void refusesUnsupportedSchemaVersion();         // T20b
  void rotatesBakAndVerifiesWrite();              // T20c
  void refusesWritesAfterFailedOpen();            // T20a
  void unresolvedLinksIsTheExplicitAccessor();    // T33/row35
  void batchSaveCoalescesWrites();                // T33/row37
  void unsafeManagedPathSkippedOnLoad();          // T33
  // ---- D12（pass-2）：uwi/aliases 遗留字段剥离 ----
  void legacyCatalogFieldsIgnoredAndNotRewritten();
  void newEntitySerializationOmitsLegacyKeys();
  // ---- wave/data-integrity：role 词表强制（诚实降级而非硬拦） ----
  void unknownRoleLinkStillWrittenButDiagnosed();
  void unknownRoleDiagnosticJoinsExistingNote();
  void roleEntityTypeMismatchDiagnosedNotBlocked();
  void attachLinkReappliesRoleDiagnostics();
  void knownRoleLinksStayOutOfInvalidSet();
  void staleRoleMismatchSuffixClearedWhenVocabularyAccepts();
  // ---- wave/data-foundation：T5 .bak 腐败恢复 / T6 原子写 / T4 锁降级 /
  //      T3 千实体量化预算 ----
  void backupRecoveryChainDrill();               // T5+T7：连续两轮损坏→恢复→续存
  void recoveryDoesNotRotateCorruptPrimaryIntoBak(); // #79：恢复后首次 save 不污染 .bak
  void recoveryFallsBackToOlderGeneration();         // #79：.bak 坏时回退 .bak.2…
  void backupRecoveryRefusedOnSchemaMismatch();  // T5：未来版本不走 .bak 回退
  void bothCorruptRefusesWrites();               // T5：主/bak 都坏 → 拒写态
  void wellsGeoJsonKeepsOldFileOnFailedWrite();  // T6：写失败不截断旧文件
  void surveyGeoJsonContainsClosedPolygonRing();
  void surveyGeoJsonKeepsOldFileWhenAllAreasFiltered();
  void lockedReadOnlyRefusesMutationsButReadsFine(); // T4
  void thousandEntityQueryBudget();              // T3：catalog.sqlite 触发条件量化
  void sqliteOpenCostAttribution();              // 方向21：sqlite 稳态 open 的成本归因
  // 审计 02 M-8：staging 副本 / journal / 事务重放 / 线程亲和。
  void stagingCopyJournalsWithoutTouchingLive();
  void applyJournalIsAtomicOnFailure();
  void liveWritesRefusedOffOwnerThread();
  // #476：跨线程读不再只告警——默认拒绝（空数据/失败值）+ 计数；
  // 属主线程读不受影响。
  void liveReadsRefusedOffOwnerThread();
  // 方向 79：版本 extra 就地更新通道（锚深后补编辑）契约。
  void updateVersionExtraContract();
  void mapExtraNoopDoesNotBumpMutationSeq(); // C-5（full-audit-20261021）
  // 方向 01 B2：批次挂起中重开工程，删除面不得跨工程泄漏。
  void openResetsPendingRemovalFaces();
  // #476：versions(asset_id, version_number) 唯一口径——同资产同版本号
  // 重复必须拒绝（对照 mapversionstore 的 UNIQUE INDEX）。
  void duplicateAssetVersionNumberRejected();
  // 数据对象重命名（方向：数据资产自定义名称）：renameAsset 就地更新
  // displayName 并持久化；同名无操作不涨 revision。
  void renameAssetPersists();
  // #982 批2：catalog 注册/就地更新主写链 Result 边界的成功面、
  // 稳定码/context、旧 bool+QString* shim 保真与写门结构化拒绝。
  void resultWriteChainSuccessPath();
  void resultWriteChainFailureCodesAndContext();
  void resultWriteRejectionHasStructuredContext();
  // #982 批4：删除族 Result 边界（资产物理删除 + stale DERIVED 治理删除）。
  void resultDeleteChainSuccessPath();
  void resultDeleteChainFailureCodesAndContext();
  void resultDeleteChainSaveFailureRollsBack();
  void writeSurveyGeoJsonPreservesMultiPolygon();
};

void TestCatalog::roundTripsThroughJson()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());

  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    CatalogEntity well;
    well.id = QStringLiteral("well-A1");
    well.entityType = QStringLiteral("well");
    well.name = QStringLiteral("A1");
    well.surfaceX = 5288.67;
    well.surfaceY = 8219.94;
    well.hasSurface = true;
    well.kb = 0.0;
    well.td = 2160.0;
    well.coordinateStatus = QStringLiteral("untransformed");
    QVERIFY(cat.addEntity(well));
    QVERIFY(cat.hasEntity(QStringLiteral("well-A1")));

    CatalogAsset asset;
    asset.id = QStringLiteral("ast-1");
    asset.type = QStringLiteral("well_log");
    asset.format = QStringLiteral("las");
    asset.displayName = QStringLiteral("A1.Las");
    QVERIFY(cat.addAsset(asset));

    CatalogVersion v;
    v.id = QStringLiteral("ver-1");
    v.assetId = asset.id;
    v.stage = QStringLiteral("RAW");
    v.versionNumber = 1;
    v.managed = true;
    v.path = QStringLiteral("raw/ast-1/ver-1/A1.Las");
    v.sourceUri = QStringLiteral("/somewhere/A1.Las");
    v.sha256 = QStringLiteral("abc123");
    v.fileName = QStringLiteral("A1.Las");
    QVERIFY(cat.addVersion(v));

    EntityAssetLink link;
    link.entityType = QStringLiteral("well");
    link.entityId = well.id;
    link.assetId = asset.id;
    link.role = QStringLiteral("well_log");
    link.isPrimary = true;
    link.unresolved = false;
    QVERIFY(cat.addLink(link));
  }

  DataCatalog reloaded;
  QVERIFY(reloaded.open(dir.path()));
  QCOMPARE(reloaded.entities().size(), 1);
  const CatalogEntity well = reloaded.entityById(QStringLiteral("well-A1"));
  QCOMPARE(well.name, QStringLiteral("A1"));
  QCOMPARE(well.coordinateStatus, QStringLiteral("untransformed"));
  QVERIFY(well.hasSurface);
  QCOMPARE(well.surfaceX, 5288.67);
  QCOMPARE(well.surfaceY, 8219.94);
  QCOMPARE(reloaded.assets().size(), 1);
  QCOMPARE(reloaded.assetById(QStringLiteral("ast-1")).type, QStringLiteral("well_log"));
  const CatalogVersion v = reloaded.currentVersion(QStringLiteral("ast-1"));
  QCOMPARE(v.stage, QStringLiteral("RAW"));
  QCOMPARE(v.sha256, QStringLiteral("abc123"));
  QCOMPARE(v.path, QStringLiteral("raw/ast-1/ver-1/A1.Las"));
  const auto links = reloaded.linksForEntity(QStringLiteral("well-A1"));
  QCOMPARE(links.size(), 1);
  QCOMPARE(links.front().role, QStringLiteral("well_log"));
  QVERIFY(!links.front().unresolved);
  QVERIFY(links.front().note.isEmpty());
  QVERIFY(reloaded.catalogRevision() >= 4);
}

// §3 修订：未决链接实体 id 留空 + note 字段，catalog.json 能往返；
// 老 catalog 没有 note 键时读为为空。
void TestCatalog::unresolvedLinkRoundTripsWithEmptyEntityId()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    CatalogAsset asset;
    asset.id = QStringLiteral("ast-1");
    asset.type = QStringLiteral("well_log");
    asset.format = QStringLiteral("las");
    asset.displayName = QStringLiteral("dup.Las");
    QVERIFY(cat.addAsset(asset));

    EntityAssetLink link;
    link.entityType = QStringLiteral("well");
    // entityId 留空：addLink 只在 unresolved=true 时放行
    link.assetId = asset.id;
    link.role = QStringLiteral("well_log");
    link.unresolved = true;
    link.note = QStringLiteral("候选: x1(well-X1), x2(well-X2)");
    QVERIFY(cat.addLink(link));
  }

  DataCatalog reloaded;
  QVERIFY(reloaded.open(dir.path()));
  const auto links = reloaded.linksForAsset(QStringLiteral("ast-1"));
  QCOMPARE(links.size(), 1);
  QVERIFY(links.front().unresolved);
  QVERIFY(links.front().entityId.isEmpty());
  QCOMPARE(links.front().role, QStringLiteral("well_log"));
  QCOMPARE(links.front().note, QStringLiteral("候选: x1(well-X1), x2(well-X2)"));

  // 旧版 catalog.json 不含 note 键 → 读为为空（前向兼容）。
  QTemporaryDir dir2;
  QVERIFY(dir2.isValid());
  QVERIFY(QDir().mkpath(dir2.filePath(QStringLiteral("artifacts/metadata"))));
  QFile f(dir2.filePath(QStringLiteral("artifacts/metadata/catalog.json")));
  QVERIFY(f.open(QIODevice::WriteOnly));
  f.write(QByteArrayLiteral(
      "{\"schema_version\":1,\"catalog_revision\":1,"
      "\"entity_asset_links\":[{\"entity_type\":\"well\",\"asset_id\":\"ast-1\","
      "\"role\":\"well_log\",\"is_primary\":true,\"unresolved\":true}]}"));
  f.close();
  DataCatalog legacy;
  QVERIFY(legacy.open(dir2.path()));
  const auto legacyLinks = legacy.linksForAsset(QStringLiteral("ast-1"));
  QCOMPARE(legacyLinks.size(), 1);
  QVERIFY(legacyLinks.front().unresolved);
  QVERIFY(legacyLinks.front().entityId.isEmpty());
  QVERIFY(legacyLinks.front().note.isEmpty());
}

// 已决链接仍拒绝空实体 id；未决链接也必须有资产 id。
void TestCatalog::resolvedLinkStillNeedsEntityId()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogAsset asset;
  asset.id = QStringLiteral("ast-1");
  asset.type = QStringLiteral("well_log");
  QVERIFY(cat.addAsset(asset));

  QString err;
  EntityAssetLink link;
  link.entityType = QStringLiteral("well");
  link.assetId = asset.id;
  link.role = QStringLiteral("well_log");
  QVERIFY(!cat.addLink(link, &err));
  QVERIFY(!err.isEmpty());
  QVERIFY(cat.links().isEmpty());

  link.unresolved = true;
  link.assetId.clear();
  QVERIFY(!cat.addLink(link, &err));
  QVERIFY(!err.isEmpty());
  QVERIFY(cat.links().isEmpty());
}

void TestCatalog::normalizesWellName()
{
  // 绑定规则：比较前去首尾空白、连字符、空格，忽略大小写。
  QCOMPARE(DataCatalog::normalizeWellName(QStringLiteral("  A1 ")),
           DataCatalog::normalizeWellName(QStringLiteral("a1")));
  QCOMPARE(DataCatalog::normalizeWellName(QStringLiteral("A-1")),
           DataCatalog::normalizeWellName(QStringLiteral("a1")));
  QCOMPARE(DataCatalog::normalizeWellName(QStringLiteral("A 1")),
           DataCatalog::normalizeWellName(QStringLiteral("A1")));
  QCOMPARE(DataCatalog::normalizeWellName(QStringLiteral("HZ28-6-1")),
           QStringLiteral("hz2861"));
}

void TestCatalog::resolvesWellByName()
{
  // D12 后身份只走 name（规范化比较）；uwi/aliases 不再参与解析。
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));

  CatalogEntity a1;
  a1.id = QStringLiteral("well-A1");
  a1.entityType = QStringLiteral("well");
  a1.name = QStringLiteral("A1");
  QVERIFY(cat.addEntity(a1));

  CatalogEntity a2;
  a2.id = QStringLiteral("well-A2");
  a2.entityType = QStringLiteral("well");
  a2.name = QStringLiteral("A2");
  QVERIFY(cat.addEntity(a2));

  QCOMPARE(cat.wellsMatchingName(QStringLiteral("a1")), QStringList{QStringLiteral("well-A1")});
  QCOMPARE(cat.wellsMatchingName(QStringLiteral(" a-2 ")),
           QStringList{QStringLiteral("well-A2")});
  QVERIFY(cat.wellsMatchingName(QStringLiteral("A3")).isEmpty());
}

void TestCatalog::ambiguousNameYieldsBothCandidates()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));

  // 同名两井（D12 前靠共享别名构造的歧义，现在直接同名）。
  CatalogEntity w1;
  w1.id = QStringLiteral("well-W1");
  w1.entityType = QStringLiteral("well");
  w1.name = QStringLiteral("dup");
  QVERIFY(cat.addEntity(w1));
  CatalogEntity w2;
  w2.id = QStringLiteral("well-W2");
  w2.entityType = QStringLiteral("well");
  w2.name = QStringLiteral("dup");
  QVERIFY(cat.addEntity(w2));

  // 双候选必须原样返回两个 id——调用方据此写 unresolved 链接，不并井。
  const QStringList cands = cat.wellsMatchingName(QStringLiteral("DUP"));
  QCOMPARE(cands.size(), 2);
  QVERIFY(cands.contains(QStringLiteral("well-W1")));
  QVERIFY(cands.contains(QStringLiteral("well-W2")));
}

void TestCatalog::currentVersionPicksHighestNumber()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogAsset a;
  a.id = QStringLiteral("ast-9");
  a.type = QStringLiteral("horizon");
  QVERIFY(cat.addAsset(a));
  for (int n = 1; n <= 3; ++n)
  {
    CatalogVersion v;
    v.id = QStringLiteral("ver-%1").arg(n);
    v.assetId = a.id;
    v.stage = (n == 3 ? QStringLiteral("DERIVED") : QStringLiteral("RAW"));
    v.versionNumber = n;
    v.fileName = QStringLiteral("f.dat");
    QVERIFY(cat.addVersion(v));
  }
  const CatalogVersion cur = cat.currentVersion(a.id);
  QCOMPARE(cur.id, QStringLiteral("ver-3"));
  QCOMPARE(cur.stage, QStringLiteral("DERIVED"));
}

// supersede 级联不得把「新加入的、以同资产旧版本为父」的 DERIVED 版本自身标
// stale：registration 的临时配准（parent={src}, 同资产, number=src+1）与
// assetops 的 DERIVED 回滚（显式 remove stale 后 addVersion）都走这条路径。
// 出生即 stale 会让治理面误报、removeStaleVersions 把当前版本列为可删。
// 回归背景：addVersion 先 versionAdded 注册父边再跑 supersede 级联，闭包把
// 新版本自己卷进去，打上「被自身取代」的自指标记。
void TestCatalog::derivedVersionWithSameAssetParentIsNotBornStale()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogAsset a;
  a.id = QStringLiteral("ast-der");
  a.type = QStringLiteral("geojson");
  QVERIFY(cat.addAsset(a));
  CatalogVersion raw;
  raw.id = QStringLiteral("ver-raw");
  raw.assetId = a.id;
  raw.stage = QStringLiteral("RAW");
  raw.versionNumber = 1;
  raw.fileName = QStringLiteral("f.geojson");
  QVERIFY(cat.addVersion(raw));

  CatalogVersion derived;
  derived.id = QStringLiteral("ver-der");
  derived.assetId = a.id;
  derived.stage = QStringLiteral("DERIVED");
  derived.versionNumber = 2; // 高于父 → 父进入 supersede 集合
  derived.parentVersionIds = QStringList{raw.id};
  derived.fileName = QStringLiteral("d.geojson");
  QVERIFY(cat.addVersion(derived));

  const CatalogVersion stored = cat.versionById(QStringLiteral("ver-der"));
  QVERIFY(!stored.id.isEmpty());
  QVERIFY2(!stored.extra.value(QStringLiteral("stale")).toBool(),
           "new DERIVED version with same-asset parent must not be born stale");
  QVERIFY(!stored.extra.contains(QStringLiteral("staleReason")));
  // 父版本本身也不带 stale（supersede 只标下游 DERIVED 输入，父不是下游）。
  const CatalogVersion rawBack = cat.versionById(QStringLiteral("ver-raw"));
  QVERIFY(!rawBack.extra.value(QStringLiteral("stale")).toBool());
}

void TestCatalog::rawRelocationPreservesDerivedChain_data()
{
  QTest::addColumn<bool>("equivalentNewerRaw");
  QTest::newRow("original-raw")<<false;
  QTest::newRow("equivalent-newer-raw")<<true;
}

void TestCatalog::rawRelocationPreservesDerivedChain()
{
  QFETCH(bool,equivalentNewerRaw);
  QTemporaryDir dir;QVERIFY(dir.isValid());DataCatalog cat;QString error;
  QVERIFY2(cat.open(dir.path(),&error),qPrintable(error));
  CatalogAsset asset;asset.id="ast-source";asset.type="well_log";QVERIFY(cat.addAsset(asset));
  CatalogVersion raw;raw.id="ver-original";raw.assetId=asset.id;raw.stage="RAW";raw.managed=false;
  raw.path=dir.filePath("original.las");raw.fileName="original.las";raw.sha256=QString(64,'a');
  raw.extra.insert("depthDomain","MD");QVERIFY(cat.addVersion(raw));
  CatalogVersion input=raw;
  if(equivalentNewerRaw)
  {
    input.id="ver-equivalent";input.versionNumber=2;input.path=dir.filePath("equivalent.las");
    QVERIFY(cat.addVersion(input));
  }
  auto first=input;first.id="ver-first-derived";first.versionNumber=input.versionNumber+1;
  first.stage="DERIVED";first.sha256=QString(64,'b');first.parentVersionIds={input.id};
  QVERIFY(cat.addVersion(first));
  CatalogAsset output;output.id="ast-output";output.type="well_log";QVERIFY(cat.addAsset(output));
  auto second=first;second.id="ver-second-derived";second.assetId=output.id;second.versionNumber=1;
  second.sha256=QString(64,'c');second.parentVersionIds={first.id};QVERIFY(cat.addVersion(second));
  for(const auto &id:QStringList{first.id,second.id})QVERIFY(!cat.versionById(id).extra.value("stale").toBool());
  const auto relocated=relocatedRawVersion(raw,first.versionNumber+1,dir.filePath("moved.las"));
  QVERIFY2(cat.addVersion(relocated,&error),qPrintable(error));
  QCOMPARE(cat.currentVersion(asset.id).id,relocated.id);
  for(const auto &id:QStringList{first.id,second.id})
  {
    QVERIFY(!cat.versionById(id).extra.value("stale").toBool());
    QVERIFY(!cat.versionById(id).extra.contains("staleReason"));
  }
  QVERIFY(cat.open(dir.path(),&error));
  QCOMPARE(cat.versionById(first.id).parentVersionIds,QStringList{input.id});
  QCOMPARE(cat.versionById(second.id).parentVersionIds,QStringList{first.id});
  for(const auto &id:QStringList{first.id,second.id})QVERIFY(!cat.versionById(id).extra.value("stale").toBool());
}

void TestCatalog::historicalRawRelocationInvalidatesNewerInputs_data()
{
  QTest::addColumn<bool>("differentContent");
  QTest::newRow("content-changed")<<true;
  QTest::newRow("interpretation-changed")<<false;
}

void TestCatalog::historicalRawRelocationInvalidatesNewerInputs()
{
  QFETCH(bool,differentContent);
  QTemporaryDir dir;QVERIFY(dir.isValid());DataCatalog cat;QString error;
  QVERIFY2(cat.open(dir.path(),&error),qPrintable(error));
  CatalogAsset asset;asset.id="ast-source";asset.type="well_log";QVERIFY(cat.addAsset(asset));
  CatalogVersion original;original.id="ver-original";original.assetId=asset.id;original.stage="RAW";
  original.managed=false;original.path=dir.filePath("original.las");original.fileName="original.las";
  original.sha256=QString(64,'a');original.extra.insert("depthDomain","MD");QVERIFY(cat.addVersion(original));
  auto replacement=original;replacement.id="ver-replacement";replacement.versionNumber=2;
  replacement.path=dir.filePath("replacement.las");
  if(differentContent)replacement.sha256=QString(64,'b');else replacement.extra.insert("depthDomain","TVD");
  QVERIFY(cat.addVersion(replacement));
  auto derived=replacement;derived.id="ver-derived";derived.versionNumber=3;derived.stage="DERIVED";
  derived.sha256=QString(64,'c');derived.parentVersionIds={replacement.id};QVERIFY(cat.addVersion(derived));
  QVERIFY(!cat.versionById(derived.id).extra.value("stale").toBool());
  const auto relocated=relocatedRawVersion(original,4,dir.filePath("moved.las"));
  QVERIFY2(cat.addVersion(relocated,&error),qPrintable(error));
  QCOMPARE(cat.currentVersion(asset.id).id,relocated.id);
  QVERIFY(cat.versionById(derived.id).extra.value("stale").toBool());
  QVERIFY(!cat.versionById(derived.id).extra.value("staleReason").toString().isEmpty());
  QVERIFY(cat.open(dir.path(),&error));
  QCOMPARE(cat.versionById(derived.id).parentVersionIds,QStringList{replacement.id});
  QVERIFY(cat.versionById(derived.id).extra.value("stale").toBool());
}

void TestCatalog::managedPathLayout()
{
  // 受管路径 {stage}/{asset_id}/{version_id}/{filename}（plan §3）。
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  const QString p = cat.managedPath(QStringLiteral("raw"), QStringLiteral("ast-7"),
                                    QStringLiteral("ver-2"), QStringLiteral("D61.dat"));
  QCOMPARE(p, QStringLiteral("raw/ast-7/ver-2/D61.dat"));
  // catalog.json lives under artifacts/metadata/ next to the project dir.
  QVERIFY(cat.catalogPath().endsWith(QStringLiteral("artifacts/metadata/catalog.json")));
}

// §3 路径卫生：受管路径段拒绝空段、"."、含 ".."、斜杠/反斜杠、换行、NUL 及
// 其他控制字符；managedPath 拒绝产出坏路径，addVersion 拒绝落坏段。
void TestCatalog::unsafePathSegmentsRejected()
{
  QVERIFY(DataCatalog::isSafePathSegment(QStringLiteral("D61.dat")));
  QVERIFY(DataCatalog::isSafePathSegment(QStringLiteral("A1.Las")));
  QVERIFY(DataCatalog::isSafePathSegment(QString::fromUtf8("层位.dat")));
  QVERIFY(DataCatalog::isSafePathSegment(QStringLiteral("a b.dat"))); // 空格允许

  QVERIFY(!DataCatalog::isSafePathSegment(QString()));
  QVERIFY(!DataCatalog::isSafePathSegment(QStringLiteral(".")));
  QVERIFY(!DataCatalog::isSafePathSegment(QStringLiteral("..")));
  QVERIFY(!DataCatalog::isSafePathSegment(QStringLiteral("..x")));
  QVERIFY(!DataCatalog::isSafePathSegment(QStringLiteral("a..b")));
  QVERIFY(!DataCatalog::isSafePathSegment(QStringLiteral("a/b")));
  QVERIFY(!DataCatalog::isSafePathSegment(QStringLiteral("a\\b")));
  QVERIFY(!DataCatalog::isSafePathSegment(QStringLiteral("a\nb")));
  QVERIFY(!DataCatalog::isSafePathSegment(QStringLiteral("a\tb")));
  QVERIFY(!DataCatalog::isSafePathSegment(QStringLiteral("a") + QChar(0) + QStringLiteral("b")));
  QVERIFY(!DataCatalog::isSafePathSegment(QString(QChar(0x1F))));

  // managedPath 任一段非法 → 空串（不产出坏路径）
  QVERIFY(DataCatalog::managedPath(QStringLiteral("raw"), QStringLiteral("ast-1"),
                                   QStringLiteral("ver-1"), QStringLiteral("a\nb.dat")).isEmpty());
  QVERIFY(DataCatalog::managedPath(QStringLiteral("raw"), QStringLiteral(".."),
                                   QStringLiteral("ver-1"), QStringLiteral("f.dat")).isEmpty());
  QCOMPARE(DataCatalog::managedPath(QStringLiteral("raw"), QStringLiteral("ast-1"),
                                    QStringLiteral("ver-1"), QStringLiteral("f.dat")),
           QStringLiteral("raw/ast-1/ver-1/f.dat"));

  // addVersion 拒绝坏 fileName / 受管 path 坏段；外链绝对 path 不查段。
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  QString err;
  CatalogAsset a;
  a.id = QStringLiteral("ast-1");
  a.type = QStringLiteral("document");
  QVERIFY(cat.addAsset(a));
  CatalogVersion v;
  v.id = QStringLiteral("ver-1");
  v.assetId = QStringLiteral("ast-1");
  v.stage = QStringLiteral("RAW");
  v.fileName = QStringLiteral("a\nb.dat");
  QVERIFY(!cat.addVersion(v, &err));
  QVERIFY(!err.isEmpty());
  v.fileName = QStringLiteral("ok.dat");
  v.managed = true;
  v.path = QStringLiteral("raw/ast-1/../evil.dat");
  QVERIFY(!cat.addVersion(v, &err));
  QVERIFY(!err.isEmpty());
  QVERIFY(cat.versionsForAsset(QStringLiteral("ast-1")).isEmpty());
  v.managed = false;
  v.path = QStringLiteral("/abs/path/f.dat");
  QVERIFY(cat.addVersion(v, &err));
}

// §3 dedup 查询：同一 SHA-256 命中的版本能被找回（大小写不敏感）。
void TestCatalog::versionBySha256FindsStored()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogAsset a;
  a.id = QStringLiteral("ast-1");
  a.type = QStringLiteral("document");
  QVERIFY(cat.addAsset(a));
  QFile stored(dir.filePath(QStringLiteral("stored.dat")));
  QVERIFY(stored.open(QIODevice::WriteOnly));
  QCOMPARE(stored.write("valid bytes"), qint64(11));
  stored.close();
  const QString digest = DataCatalog::sha256FileHex(stored.fileName());
  CatalogVersion v;
  v.id = QStringLiteral("ver-1");
  v.assetId = QStringLiteral("ast-1");
  v.stage = QStringLiteral("RAW");
  v.managed = true;
  v.path = QStringLiteral("stored.dat");
  v.sha256 = digest;
  QVERIFY(cat.addVersion(v));

  QCOMPARE(cat.versionBySha256(digest).id, QStringLiteral("ver-1"));
  QCOMPARE(cat.versionBySha256(digest.toUpper()).id, QStringLiteral("ver-1"));
  QVERIFY(cat.versionBySha256(QStringLiteral("zzz")).id.isEmpty());
  QVERIFY(cat.versionBySha256(QString()).id.isEmpty()); // 空 sha 永不命中
  QVERIFY(stored.remove());
  QVERIFY(cat.versionBySha256(digest).id.isEmpty());
}

void TestCatalog::managedPathRejectsSymlinksAndTraversal()
{
  QTemporaryDir project;
  QTemporaryDir outside;
  QVERIFY(project.isValid() && outside.isValid());
  CatalogVersion version;
  version.managed = true;
  version.path = QStringLiteral("artifacts/raw/file.dat");
  QVERIFY(!DataCatalog::resolvedVersionPath(project.path(), version).isEmpty());
  version.path = QStringLiteral("artifacts/../outside.dat");
  QVERIFY(DataCatalog::resolvedVersionPath(project.path(), version).isEmpty());
#ifdef Q_OS_WIN
  // POSIX 绝对路径（/tmp/...）在 Windows 无盘符、不算绝对——用 Windows 形态。
  version.path = QStringLiteral("C:/outside.dat");
#else
  version.path = QStringLiteral("/tmp/outside.dat");
#endif
  QVERIFY(DataCatalog::resolvedVersionPath(project.path(), version).isEmpty());
  QVERIFY(QDir(project.path()).mkpath(QStringLiteral("artifacts")));
#ifndef Q_OS_WIN
  // Windows 的 QFile::link 生成 .lnk 快捷方式（非符号链接）——「raw」处
  // 不会有链接，拒绝语义无从谈起；符号链接子例在 POSIX 轮覆盖。
  const QString link = project.filePath(QStringLiteral("artifacts/raw"));
  QVERIFY(QFile::link(outside.path(), link));
  version.path = QStringLiteral("artifacts/raw/file.dat");
  QVERIFY(DataCatalog::resolvedVersionPath(project.path(), version).isEmpty());
#else
  Q_UNUSED(outside);
#endif
}

void TestCatalog::managedCatalogLoadRejectsEscape()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog catalog;
  QVERIFY(catalog.open(dir.path()));
  CatalogAsset asset;
  asset.id = QStringLiteral("ast-1");
  QVERIFY(catalog.addAsset(asset));
  CatalogVersion version;
  version.id = QStringLiteral("ver-1");
  version.assetId = asset.id;
  version.managed = true;
  version.path = QStringLiteral("artifacts/raw/ast-1/ver-1/file.dat");
  QVERIFY(catalog.addVersion(version));
  // 第一份 catalog 仍开着。第二连接改 sqlite，不用 MetaStore::closeConnectionsFor。
  const QString sqlite = catalog.sqliteCatalogPath();
  QVERIFY2(withCatalogSqlite(sqlite, [](QSqlDatabase &db) {
             QSqlQuery q(db);
             return q.exec(QStringLiteral(
                 "UPDATE versions SET path='../../outside.dat' WHERE id='ver-1'"));
           }),
           "sql update of managed path");
  DataCatalog reloaded;
  QString error;
  // 坏段版本如实跳过且不写回：装载照常成功，越界版本不进内存（audit row 36/T33）。
  QVERIFY2(reloaded.open(dir.path(), &error), qPrintable(error));
  QVERIFY(error.isEmpty());
  QVERIFY(reloaded.versionsForAsset(asset.id).isEmpty());
  QCOMPARE(sqliteText(sqlite, QStringLiteral("SELECT path FROM versions WHERE id='ver-1'")),
           QStringLiteral("../../outside.dat"));
}

// §3：新的已决主关联入库后，同一 (entityType, entityId, role) 的旧主关联降级——
// 同一角色只留一条主关联；不同角色/实体不受影响，未决链接不参与。
void TestCatalog::addLinkDemotesPreviousPrimaryForSameRole()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogEntity w;
  w.id = QStringLiteral("well-A1");
  w.entityType = QStringLiteral("well");
  w.name = QStringLiteral("A1");
  QVERIFY(cat.addEntity(w));
  for (const QString &id : {QStringLiteral("ast-1"), QStringLiteral("ast-2")})
  {
    CatalogAsset a;
    a.id = id;
    a.type = QStringLiteral("well_log");
    QVERIFY(cat.addAsset(a));
  }

  const auto addWellLink = [&cat](const QString &assetId, const QString &role) {
    EntityAssetLink l;
    l.entityType = QStringLiteral("well");
    l.entityId = QStringLiteral("well-A1");
    l.assetId = assetId;
    l.role = role;
    l.isPrimary = true;
    return cat.addLink(l);
  };
  QVERIFY(addWellLink(QStringLiteral("ast-1"), QStringLiteral("well_log")));
  QVERIFY(addWellLink(QStringLiteral("ast-2"), QStringLiteral("well_log"))); // 顶替
  QVERIFY(addWellLink(QStringLiteral("ast-1"), QStringLiteral("tops")));      // 不同角色不动

  const auto links = cat.linksForEntity(QStringLiteral("well-A1"));
  QCOMPARE(links.size(), 3);
  int primaryLogs = 0;
  for (const EntityAssetLink &l : links)
  {
    if (l.role == QLatin1String("well_log"))
    {
      // 旧资产的那条被降级，新资产的仍是主关联
      QCOMPARE(l.isPrimary, l.assetId == QLatin1String("ast-2"));
      if (l.isPrimary)
        ++primaryLogs;
    }
    else
      QVERIFY(l.isPrimary); // tops 关联不受影响
  }
  QCOMPARE(primaryLogs, 1);
}

// §3 dedup 补挂：attachLink 把未决链接挂到实体——置已决、清备注、升主，
// 并降级同实体同角色的其他主关联。已决链接/坏下标/空实体拒绝。
void TestCatalog::attachLinkResolvesUnresolvedAndDemotes()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogEntity w;
  w.id = QStringLiteral("well-G9");
  w.entityType = QStringLiteral("well");
  w.name = QStringLiteral("G9");
  QVERIFY(cat.addEntity(w));
  for (const QString &id : {QStringLiteral("ast-1"), QStringLiteral("ast-2")})
  {
    CatalogAsset a;
    a.id = id;
    a.type = QStringLiteral("well_log");
    QVERIFY(cat.addAsset(a));
  }

  EntityAssetLink pending;
  pending.entityType = QStringLiteral("well");
  pending.assetId = QStringLiteral("ast-1");
  pending.role = QStringLiteral("well_log");
  pending.unresolved = true;
  pending.note = QStringLiteral("未匹配井名: g9");
  QVERIFY(cat.addLink(pending));

  EntityAssetLink other;
  other.entityType = QStringLiteral("well");
  other.entityId = QStringLiteral("well-G9");
  other.assetId = QStringLiteral("ast-2");
  other.role = QStringLiteral("well_log");
  other.isPrimary = true;
  QVERIFY(cat.addLink(other));

  QString err;
  QVERIFY(!cat.attachLink(99, QStringLiteral("well-G9"), &err)); // 越界
  QVERIFY(!cat.attachLink(1, QString(), &err));                  // 空实体 id
  QVERIFY(cat.attachLink(0, QStringLiteral("well-G9"), &err));

  const auto links = cat.links();
  QCOMPARE(links.size(), 2);
  QVERIFY(!links.at(0).unresolved);
  QCOMPARE(links.at(0).entityId, QStringLiteral("well-G9"));
  QVERIFY(links.at(0).note.isEmpty());
  // 方向 44 挂接契约（收口）：主文件只由显式操作变更——目标已有主关联时
  // 挂接为成员，不夺主；现任主保持。
  QVERIFY(!links.at(0).isPrimary);
  QVERIFY(links.at(1).isPrimary);

  QVERIFY(!cat.attachLink(0, QStringLiteral("well-G9"), &err)); // 已决不能再挂

  // 显式夺主唯一入口：setLinkPrimary（「设为主文件」）
  QVERIFY(cat.setLinkPrimary(0, &err));
  const auto promoted = cat.links();
  QVERIFY(promoted.at(0).isPrimary);
  QVERIFY(!promoted.at(1).isPrimary);
  // #660：原先没有主文件时，撤销必须能把这条主标记清掉，不能留成永久主。
  QVERIFY(cat.clearLinkPrimary(0, &err));
  QVERIFY(!cat.links().at(0).isPrimary);
  QVERIFY(!cat.links().at(1).isPrimary);
  QVERIFY(cat.setLinkPrimary(0, &err));

  // 无主才补主：主关联解挂 → 无主 → 挂接补主；主仍在 → 挂接为成员
  QVERIFY(cat.setLinkUnresolved(0, &err));
  QVERIFY(cat.attachLink(0, QStringLiteral("well-G9"), &err));
  QVERIFY(cat.links().at(0).isPrimary); // 无主 → 挂接补主
  QVERIFY(cat.setLinkUnresolved(1, &err));
  QVERIFY(cat.attachLink(1, QStringLiteral("well-G9"), &err));
  QVERIFY(!cat.links().at(1).isPrimary); // ast-1 仍是主——有主不夺
  QVERIFY(cat.links().at(0).isPrimary);

  // 往返后仍是已决
  DataCatalog reloaded;
  QVERIFY(reloaded.open(dir.path()));
  QVERIFY(!reloaded.links().at(0).unresolved);
  QCOMPARE(reloaded.links().at(0).entityId, QStringLiteral("well-G9"));
}

// F1-2：链接 mutator 的索引更新必须先于 save()（commitStore 末尾同步 emit
// changed()）——changed() 监听者在回调里查 linksForEntity 必须看到新邻接。
void TestCatalog::linkMutationsUpdateIndexBeforeChangedSignal()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  for (const QString &id : {QStringLiteral("well-A1"), QStringLiteral("well-B1")})
  {
    CatalogEntity w;
    w.id = id;
    w.entityType = QStringLiteral("well");
    w.name = id.mid(5);
    QVERIFY(cat.addEntity(w));
  }
  for (const QString &id : {QStringLiteral("ast-1"), QStringLiteral("ast-2")})
  {
    CatalogAsset a;
    a.id = id;
    a.type = QStringLiteral("well_log");
    QVERIFY(cat.addAsset(a));
  }

  std::function<void()> probe;
  QObject::connect(&cat, &DataCatalog::changed, &cat, [&] { if (probe) probe(); });
  int observed = -1;
  const auto watch = [&](const QString &entityId) {
    observed = -1;
    probe = [&, entityId] { observed = int(cat.linksForEntity(entityId).size()); };
  };

  EntityAssetLink link;
  link.entityType = QStringLiteral("well");
  link.entityId = QStringLiteral("well-A1");
  link.assetId = QStringLiteral("ast-1");
  link.role = QStringLiteral("well_log");
  link.isPrimary = true;
  watch(QStringLiteral("well-A1"));
  QVERIFY(cat.addLink(link));
  QCOMPARE(observed, 1); // addLink：changed 回调内邻接已含新行

  link.entityId = QStringLiteral("well-B1");
  QString err;
  watch(QStringLiteral("well-B1"));
  QVERIFY(cat.updateLink(0, link, &err));
  QCOMPARE(observed, 1); // updateLink：changed 回调内已改挂到新实体
  QVERIFY(cat.linksForEntity(QStringLiteral("well-A1")).isEmpty());

  EntityAssetLink pending;
  pending.entityType = QStringLiteral("well");
  pending.assetId = QStringLiteral("ast-2");
  pending.role = QStringLiteral("tops");
  pending.unresolved = true;
  QVERIFY(cat.addLink(pending));
  watch(QStringLiteral("well-A1"));
  QVERIFY(cat.attachLink(1, QStringLiteral("well-A1"), &err));
  QCOMPARE(observed, 1); // attachLink：changed 回调内已挂上新实体

  watch(QStringLiteral("well-B1"));
  QVERIFY(cat.setLinkUnresolved(0, &err));
  QCOMPARE(observed, 0); // setLinkUnresolved：changed 回调内已从实体摘除
}

// ---------------------------------------------------------------------------
// pass 2 回归：T17 ver-N 序号恢复 + 版本 id 唯一性；T20 耐久性（拒绝写入态、
// schema_version 闸门、.bak 轮换）；T33 unresolvedLinks()/批量写/装载段校验。
// ---------------------------------------------------------------------------

// T17：重开 catalog 后 m_versionSeq 必须恢复——再 addVersion 拿到的是下一个
// 未用 ver-N，绝不回发已用 id（否则两个版本同 id，versionById 语义全毁）。
void TestCatalog::versionSeqRestoredAfterReload()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    CatalogAsset a;
    a.id = QStringLiteral("ast-1");
    a.type = QStringLiteral("well_log");
    QVERIFY(cat.addAsset(a));
    for (int n = 1; n <= 3; ++n)
    {
      CatalogVersion v;
      v.id = QStringLiteral("ver-%1").arg(n);
      v.assetId = a.id;
      v.stage = QStringLiteral("RAW");
      v.fileName = QStringLiteral("f.dat");
      QVERIFY(cat.addVersion(v));
    }
  }

  DataCatalog reloaded;
  QVERIFY(reloaded.open(dir.path()));
  const QString nextId = reloaded.nextVersionId();
  // 唯一性断言：新 id 不在已装载版本里；ver-4 说明序号恢复生效（bug 时是 ver-1）。
  for (const CatalogVersion &v : reloaded.versionsForAsset(QStringLiteral("ast-1")))
    QVERIFY(v.id != nextId);
  QCOMPARE(nextId, QStringLiteral("ver-4"));

  CatalogVersion v;
  v.id = nextId;
  v.assetId = QStringLiteral("ast-1");
  v.stage = QStringLiteral("RAW");
  v.fileName = QStringLiteral("f.dat");
  QVERIFY(reloaded.addVersion(v));
  QCOMPARE(reloaded.versionsForAsset(QStringLiteral("ast-1")).size(), 4);
}

// T17：显式重复 id 也要拒——不依赖 nextVersionId 的分配路径同样受约束。
void TestCatalog::duplicateVersionIdRejected()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogAsset a;
  a.id = QStringLiteral("ast-1");
  a.type = QStringLiteral("document");
  QVERIFY(cat.addAsset(a));
  CatalogVersion v;
  v.id = QStringLiteral("ver-1");
  v.assetId = QStringLiteral("ast-1");
  v.stage = QStringLiteral("RAW");
  v.fileName = QStringLiteral("f.dat");
  QVERIFY(cat.addVersion(v));

  QString err;
  CatalogVersion dup = v;
  QVERIFY(!cat.addVersion(dup, &err));
  QVERIFY(err.contains(QStringLiteral("duplicate")));
  QCOMPARE(cat.versionsForAsset(QStringLiteral("ast-1")).size(), 1);

  // 手工指定 "ver-9" 后序号随动——下一次分配不再回发已用 id。
  v.id = QStringLiteral("ver-9");
  QVERIFY(cat.addVersion(v));
  QCOMPARE(cat.nextVersionId(), QStringLiteral("ver-10"));
}

// #476：versions(asset_id, version_number) 唯一——id 不同但同资产同版本号
// 的重复必须拒绝；currentVersion 不再有行序 tie-break 可言。
void TestCatalog::duplicateAssetVersionNumberRejected()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogAsset a;
  a.id = QStringLiteral("ast-1");
  a.type = QStringLiteral("document");
  QVERIFY(cat.addAsset(a));
  CatalogVersion v1;
  v1.id = QStringLiteral("ver-1");
  v1.assetId = QStringLiteral("ast-1");
  v1.stage = QStringLiteral("RAW");
  v1.versionNumber = 2; // >1 的显式编号族才受唯一口径约束
  v1.fileName = QStringLiteral("f.dat");
  QVERIFY(cat.addVersion(v1));

  CatalogVersion v2 = v1;
  v2.id = QStringLiteral("ver-2"); // id 不同、(asset_id, version_number) 重复
  QString err;
  QVERIFY(!cat.addVersion(v2, &err));
  QVERIFY2(err.contains(QStringLiteral("duplicate")), qPrintable(err));
  QCOMPARE(cat.versionsForAsset(QStringLiteral("ast-1")).size(), 1);
  QCOMPARE(cat.currentVersion(QStringLiteral("ast-1")).id, QStringLiteral("ver-1"));

  // 不同资产可用同一版本号；同资产不同版本号合法；0/1 档（未编号/首版）
  // 的重复是存量语义，不在此口径内。
  CatalogAsset b;
  b.id = QStringLiteral("ast-2");
  b.type = QStringLiteral("document");
  QVERIFY(cat.addAsset(b));
  CatalogVersion v3 = v1;
  v3.id = QStringLiteral("ver-3");
  v3.assetId = QStringLiteral("ast-2");
  QVERIFY(cat.addVersion(v3));
  CatalogVersion v4 = v1;
  v4.id = QStringLiteral("ver-4");
  v4.versionNumber = 3;
  QVERIFY(cat.addVersion(v4));
  QCOMPARE(cat.currentVersion(QStringLiteral("ast-1")).id, QStringLiteral("ver-4"));

  CatalogVersion unnumbered;
  unnumbered.id = QStringLiteral("ver-5");
  unnumbered.assetId = QStringLiteral("ast-1");
  unnumbered.stage = QStringLiteral("RAW");
  unnumbered.fileName = QStringLiteral("g.dat");
  QVERIFY(cat.addVersion(unnumbered)); // 默认 1：首版档，不拒
  CatalogVersion unnumbered2 = unnumbered;
  unnumbered2.id = QStringLiteral("ver-6");
  QVERIFY(cat.addVersion(unnumbered2)); // 同上——0/1 档存量语义
}

// T20b：schema_version 比 kSchemaVersion 新 → 如实拒绝（不读不写）；
// 缺键按 1 处理，旧 catalog 照常打开。
void TestCatalog::refusesUnsupportedSchemaVersion()
{
  const auto writeCatalog = [](const QString &dirPath, const QByteArray &json) {
    QVERIFY(QDir().mkpath(dirPath + QStringLiteral("/artifacts/metadata")));
    QFile f(dirPath + QStringLiteral("/artifacts/metadata/catalog.json"));
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(json);
    f.close();
  };

  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  writeCatalog(dir.path(), QByteArrayLiteral(
      "{\"schema_version\":999,\"catalog_revision\":7,\"entities\":[],"
      "\"assets\":[],\"versions\":[],\"entity_asset_links\":[]}"));
  DataCatalog cat;
  QString err;
  QVERIFY(!cat.open(dir.path(), &err));
  QVERIFY(err.contains(QStringLiteral("unsupported catalog schema")));
  QVERIFY(cat.refusesWrites());
  QVERIFY(!cat.openError().isEmpty());
  // 拒绝写入态：mutator 全拒，坏 catalog 不会被空内容覆盖。
  CatalogEntity e;
  e.id = QStringLiteral("well-X");
  e.entityType = QStringLiteral("well");
  QVERIFY(!cat.addEntity(e, &err));
  QVERIFY(!err.isEmpty());
  QVERIFY(cat.entities().isEmpty());

  // 缺 schema_version 键 = 版本 1（旧格式）——正常打开。
  QTemporaryDir legacy;
  QVERIFY(legacy.isValid());
  writeCatalog(legacy.path(), QByteArrayLiteral(
      "{\"catalog_revision\":3,\"entities\":[],\"assets\":[],"
      "\"versions\":[],\"entity_asset_links\":[]}"));
  DataCatalog legacyCat;
  QVERIFY2(legacyCat.open(legacy.path(), &err), qPrintable(err));
  QVERIFY(!legacyCat.refusesWrites());
  QVERIFY(legacyCat.addEntity(e, &err));
}

// T20c：.bak 在下一次打开健康 sqlite 时拷出，不在第一次 addEntity。
// 恢复点是上次打开的快照，不是上一次 save。
void TestCatalog::rotatesBakAndVerifiesWrite()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString sqlite =
      dir.filePath(QStringLiteral("artifacts/metadata/catalog.sqlite"));
  const QString bakFile = sqlite + QStringLiteral(".bak");
  const QString json = dir.filePath(QStringLiteral("artifacts/metadata/catalog.json"));

  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    QCOMPARE(cat.sqliteCatalogPath(), sqlite);
    QVERIFY(QFile::exists(sqlite));
    QVERIFY(!QFile::exists(bakFile));
    QVERIFY(!QFile::exists(json));
    CatalogEntity w;
    w.id = QStringLiteral("well-A1");
    w.entityType = QStringLiteral("well");
    QVERIFY(cat.addEntity(w));
    QVERIFY(!QFile::exists(bakFile));
  }
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    QVERIFY(QFile::exists(bakFile));
    QCOMPARE(sqliteEntityCount(bakFile), 1);
    CatalogEntity b;
    b.id = QStringLiteral("well-B2");
    b.entityType = QStringLiteral("well");
    QVERIFY(cat.addEntity(b));
    QCOMPARE(sqliteEntityCount(bakFile), 1); // 仍是打开时的 A1，不含 B2
    QCOMPARE(sqliteEntityCount(sqlite), 2);
  }
}

// T20a：catalog.json 损坏 → open 失败进拒绝写入态；所有 mutator 如实失败，
// 磁盘上的坏文件原样保留（不被空 catalog 覆盖）；重开正常目录可恢复。
void TestCatalog::refusesWritesAfterFailedOpen()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("artifacts/metadata"))));
  const QString catalogFile =
      dir.filePath(QStringLiteral("artifacts/metadata/catalog.json"));
  QFile f(catalogFile);
  QVERIFY(f.open(QIODevice::WriteOnly));
  f.write(QByteArrayLiteral("{ not json at all !!!"));
  f.close();
  const QByteArray corruptBytes = [&]() {
    QFile r(catalogFile);
    if (!r.open(QIODevice::ReadOnly))
      return QByteArray();
    return r.readAll();
  }();
  QVERIFY(!corruptBytes.isEmpty());

  DataCatalog cat;
  QVERIFY(cat.refusesWrites()); // 从未成功 open 过的 catalog 同样拒绝写入
  QString err;
  QVERIFY(!cat.open(dir.path(), &err));
  QVERIFY(err.contains(QStringLiteral("corrupt catalog")));
  QVERIFY(cat.refusesWrites());
  QCOMPARE(cat.openError(), err);

  CatalogEntity e;
  e.id = QStringLiteral("well-A1");
  e.entityType = QStringLiteral("well");
  CatalogAsset a;
  a.id = QStringLiteral("ast-1");
  CatalogVersion v;
  v.id = QStringLiteral("ver-1");
  v.assetId = a.id;
  v.fileName = QStringLiteral("f.dat");
  EntityAssetLink l;
  l.entityType = QStringLiteral("well");
  l.assetId = a.id;
  l.unresolved = true;
  QVERIFY(!cat.addEntity(e, &err));
  QVERIFY(!err.isEmpty());
  QVERIFY(!cat.addAsset(a, &err));
  QVERIFY(!cat.addVersion(v, &err));
  QVERIFY(!cat.addLink(l, &err));
  QVERIFY(!cat.attachLink(0, QStringLiteral("well-A1"), &err));
  QVERIFY(!cat.setLinkUnresolved(0, &err));
  QVERIFY(!cat.setLinkPrimary(0, &err));
  QVERIFY(cat.entities().isEmpty()); // 内存态也没被假变更污染

  // 关键不变量：坏文件字节原样在盘上——§9 回滚/人工修复还有救。
  QFile check(catalogFile);
  QVERIFY(check.open(QIODevice::ReadOnly));
  QCOMPARE(check.readAll(), corruptBytes);

  // 同一个对象重开一个好目录 → 拒绝态解除，正常读写。
  QTemporaryDir good;
  QVERIFY(good.isValid());
  QVERIFY2(cat.open(good.path(), &err), qPrintable(err));
  QVERIFY(!cat.refusesWrites());
  QVERIFY(cat.openError().isEmpty());
  QVERIFY(cat.addEntity(e, &err));
}

// T33 / audit row 35：未决集合用显式 unresolvedLinks()；linksForEntity("")
// 不再静默命中全部未决链接——如实回空。
void TestCatalog::unresolvedLinksIsTheExplicitAccessor()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));

  CatalogEntity w;
  w.id = QStringLiteral("well-A1");
  w.entityType = QStringLiteral("well");
  QVERIFY(cat.addEntity(w));
  for (const QString &id : {QStringLiteral("ast-1"), QStringLiteral("ast-2")})
  {
    CatalogAsset a;
    a.id = id;
    a.type = QStringLiteral("well_log");
    QVERIFY(cat.addAsset(a));
  }

  EntityAssetLink resolved;
  resolved.entityType = QStringLiteral("well");
  resolved.entityId = w.id;
  resolved.assetId = QStringLiteral("ast-1");
  resolved.role = QStringLiteral("well_log");
  QVERIFY(cat.addLink(resolved));

  EntityAssetLink pending = resolved;
  pending.entityId.clear();
  pending.assetId = QStringLiteral("ast-2");
  pending.unresolved = true;
  pending.isPrimary = false;
  pending.note = QStringLiteral("未匹配井名: zz");
  QVERIFY(cat.addLink(pending));

  const auto unresolved = cat.unresolvedLinks();
  QCOMPARE(unresolved.size(), 1);
  QCOMPARE(unresolved.front().assetId, QStringLiteral("ast-2"));
  QVERIFY(unresolved.front().unresolved);

  // 守卫空 id：空 entityId 返回空集，不等于未决集合。
  QVERIFY(cat.linksForEntity(QString()).isEmpty());
  QCOMPARE(cat.linksForEntity(w.id).size(), 1);
}

// T33 / audit row 37：BatchSave 作用域内 mutator 不落盘；作用域末一次
// save() + 一次 changed()；数据照常入库可重载。
void TestCatalog::batchSaveCoalescesWrites()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  QSignalSpy spy(&cat, &DataCatalog::changed);

  const QString catalogFile = cat.sqliteCatalogPath();
  const qint64 sizeBefore = QFileInfo(catalogFile).size();

  {
    DataCatalog::BatchSave batch(&cat);
    CatalogEntity w;
    w.id = QStringLiteral("well-A1");
    w.entityType = QStringLiteral("well");
    QVERIFY(cat.addEntity(w));
    CatalogAsset a;
    a.id = QStringLiteral("ast-1");
    a.type = QStringLiteral("well_log");
    QVERIFY(cat.addAsset(a));
    EntityAssetLink l;
    l.entityType = QStringLiteral("well");
    l.entityId = w.id;
    l.assetId = a.id;
    l.role = QStringLiteral("well_log");
    QVERIFY(cat.addLink(l));
    // 挂起期间：changed() 未发、磁盘未动；内存读侧可见变更。
    QCOMPARE(spy.count(), 0);
    QCOMPARE(QFileInfo(catalogFile).size(), sizeBefore);
    QCOMPARE(cat.entities().size(), 1);
    QString ferr;
    QVERIFY(batch.flush(&ferr)); // 显式结算一次
    QCOMPARE(spy.count(), 1);
  } // 析构幂等——不再多发 changed()

  QCOMPARE(spy.count(), 1);
  DataCatalog reloaded;
  QVERIFY(reloaded.open(dir.path()));
  QCOMPARE(reloaded.entities().size(), 1);
  QCOMPARE(reloaded.links().size(), 1);
}

// T33：手改的 sqlite 携带 '..' 受管路径——装载时如实跳过该版本（log+skip），
// 不装进内存；增量保存不 DELETE 盘上的坏行。干净版本不受影响。
void TestCatalog::unsafeManagedPathSkippedOnLoad()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogAsset a;
  a.id = QStringLiteral("ast-1");
  a.type = QStringLiteral("well_log");
  a.format = QStringLiteral("las");
  a.displayName = QStringLiteral("A1.Las");
  QVERIFY(cat.addAsset(a));
  CatalogVersion good;
  good.id = QStringLiteral("ver-1");
  good.assetId = a.id;
  good.stage = QStringLiteral("RAW");
  good.versionNumber = 1;
  good.managed = true;
  good.path = QStringLiteral("raw/ast-1/ver-1/A1.Las");
  good.fileName = QStringLiteral("A1.Las");
  QVERIFY(cat.addVersion(good));

  // cat 仍开着。第二连接插入坏段，不用 MetaStore::closeConnectionsFor。
  const QString sqlite = cat.sqliteCatalogPath();
  QVERIFY2(withCatalogSqlite(sqlite, [](QSqlDatabase &db) {
             QSqlQuery q(db);
             if (!q.exec(QStringLiteral(
                     "INSERT INTO versions (id, asset_id, stage, version_number, managed, path,"
                     " source_uri, sha256, file_name, parent_version_ids_json, extra_json) VALUES "
                     "('ver-2','ast-1','RAW',2,1,'raw/ast-1/../../outside/evil.dat','','',"
                     "'evil.dat','[]','{}')")))
               return false;
             return q.exec(QStringLiteral(
                 "INSERT INTO versions (id, asset_id, stage, version_number, managed, path,"
                 " source_uri, sha256, file_name, parent_version_ids_json, extra_json) VALUES "
                 "('ver-3','ast-1','RAW',3,1,'raw/ast-1/ver-3/ok.dat','','','..','[]','{}')"));
           }),
           "sql insert of unsafe versions");

  DataCatalog reloaded;
  QString err;
  QVERIFY2(reloaded.open(dir.path(), &err), qPrintable(err));
  const auto versions = reloaded.versionsForAsset(QStringLiteral("ast-1"));
  QCOMPARE(versions.size(), 1); // ver-2 的 '..' 段、ver-3 的坏 fileName 都被跳过
  QCOMPARE(versions.front().id, QStringLiteral("ver-1"));
  // 序号吸收契约（goal/core-deepening A-R1 收口）：被跳过的坏段行仍占住
  // ver-N 序号——否则 nextVersionId 重发已占 id，内存 dup 检查看不见盘上
  // 坏行，upsert 会静默覆盖它；其它版本 parentVersionIds 里指向旧 ver-N
  // 的引用随之改接新版本（静默血缘损坏）。坏行原样留在库里（下方断言）。
  QCOMPARE(reloaded.nextVersionId(), QStringLiteral("ver-4"));
  CatalogEntity extra;
  extra.id = QStringLiteral("well-A1");
  extra.entityType = QStringLiteral("well");
  QVERIFY(reloaded.addEntity(extra));
  QCOMPARE(sqliteText(sqlite, QStringLiteral("SELECT path FROM versions WHERE id='ver-2'")),
           QStringLiteral("raw/ast-1/../../outside/evil.dat"));
  QCOMPARE(sqliteText(sqlite, QStringLiteral("SELECT file_name FROM versions WHERE id='ver-3'")),
           QStringLiteral(".."));
}

// D12：旧版 catalog 携带 uwi/aliases 键——打开不报错（键被忽略），井身份
// 只认 name；任何一次落盘后文件里不再出现这两个键（不回写）。
void TestCatalog::legacyCatalogFieldsIgnoredAndNotRewritten()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  QVERIFY(QDir().mkpath(dir.filePath(QStringLiteral("artifacts/metadata"))));
  QFile f(dir.filePath(QStringLiteral("artifacts/metadata/catalog.json")));
  QVERIFY(f.open(QIODevice::WriteOnly));
  f.write(QByteArrayLiteral(
      "{\"schema_version\":1,\"catalog_revision\":1,"
      "\"entities\":[{\"id\":\"well-A1\",\"entity_type\":\"well\",\"name\":\"A1\","
      "\"uwi\":\"1005288123400\",\"aliases\":[\"Well-One\",\"A-1\"],"
      "\"coordinate_status\":\"missing\"}],"
      "\"assets\":[],\"versions\":[],\"entity_asset_links\":[]}"));
  f.close();

  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));

  // uwi/aliases 不再是解析键：按 uwi、按旧别名都找不到井；按 name 找得到。
  QVERIFY(cat.wellsMatchingName(QStringLiteral("1005288123400")).isEmpty());
  QVERIFY(cat.wellsMatchingName(QStringLiteral("Well-One")).isEmpty());
  QCOMPARE(cat.wellsMatchingName(QStringLiteral("a-1")),
           QStringList{QStringLiteral("well-A1")});
  QCOMPARE(cat.entities(QStringLiteral("well")).size(), 1);

  // 触发一次落盘（addAsset）。uwi/aliases 不在内存模型里，导出 JSON 不含这两键。
  CatalogAsset a;
  a.id = QStringLiteral("ast-1");
  a.type = QStringLiteral("well_log");
  QVERIFY(cat.addAsset(a));
  const QString exported = dir.filePath(QStringLiteral("exported.json"));
  QVERIFY2(cat.exportCatalogJson(exported, &err), qPrintable(err));
  QFile rf(exported);
  QVERIFY(rf.open(QIODevice::ReadOnly));
  const QByteArray raw = rf.readAll();
  rf.close();
  QVERIFY(!raw.contains(QByteArrayLiteral("\"uwi\"")));
  QVERIFY(!raw.contains(QByteArrayLiteral("\"aliases\"")));
  QVERIFY(raw.contains(QByteArrayLiteral("\"name\""))); // 实体本身仍在

  // 重开 sqlite 仍然健康（迁移后的库，不靠 catalog.json）。
  DataCatalog cat2;
  QVERIFY2(cat2.open(dir.path(), &err), qPrintable(err));
  QCOMPARE(cat2.entities(QStringLiteral("well")).size(), 1);
}

// D12：新建实体序列化不含 uwi/aliases 两键。
void TestCatalog::newEntitySerializationOmitsLegacyKeys()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));

  CatalogEntity well;
  well.id = QStringLiteral("well-A1");
  well.entityType = QStringLiteral("well");
  well.name = QStringLiteral("A1");
  well.coordinateStatus = QStringLiteral("missing");
  QVERIFY(cat.addEntity(well));

  const QString exported = dir.filePath(QStringLiteral("exported.json"));
  QString err;
  QVERIFY2(cat.exportCatalogJson(exported, &err), qPrintable(err));
  QFile rf(exported);
  QVERIFY(rf.open(QIODevice::ReadOnly));
  const QByteArray raw = rf.readAll();
  rf.close();
  QVERIFY(!raw.contains(QByteArrayLiteral("\"uwi\"")));
  QVERIFY(!raw.contains(QByteArrayLiteral("\"aliases\"")));
}

namespace
{
  // qWarning 计数（词表诊断「每次违例告警一次」的断言用）：测试进程单线程，
  // 文件内静态计数器够用。
  int g_warningCount = 0;
  void countWarnings(QtMsgType type, const QMessageLogContext &, const QString &)
  {
    if (type == QtMsgType::QtWarningMsg)
      ++g_warningCount;
  }
}

// wave/data-integrity：未知角色不硬拦——链接照常写入（不丢数据）、role 原样
// 保留（不静默改词），note 追加「未知角色: <role>」诊断并 qWarning 一次；
// invalidRoleLinks() 可查；诊断随 catalog.json round-trip。
void TestCatalog::unknownRoleLinkStillWrittenButDiagnosed()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    CatalogAsset a;
    a.id = QStringLiteral("ast-1");
    a.type = QStringLiteral("well_log");
    QVERIFY(cat.addAsset(a));

    const int warningsBefore = g_warningCount;
    const auto oldHandler = qInstallMessageHandler(countWarnings);
    EntityAssetLink l;
    l.entityType = QStringLiteral("well");
    l.entityId = QStringLiteral("well-A1");
    l.assetId = a.id;
    l.role = QStringLiteral("mystery_role");
    QString err;
    QVERIFY2(cat.addLink(l, &err), qPrintable(err)); // 词表外自定义：不拒收
    qInstallMessageHandler(oldHandler);
    QCOMPARE(g_warningCount - warningsBefore, 1); // 告警恰好一次

    const auto links = cat.links();
    QCOMPARE(links.size(), 1);
    QCOMPARE(links.front().role, QStringLiteral("mystery_role")); // 不改词
    QCOMPARE(links.front().note, QStringLiteral("未知角色: mystery_role"));
    QCOMPARE(cat.invalidRoleLinks().size(), 1);
    QCOMPARE(cat.invalidRoleLinks().front().assetId, QStringLiteral("ast-1"));
  }
  // 诊断活在 note 里 → 重开后仍然可查（诊断面跨会话存活）。
  DataCatalog reloaded;
  QVERIFY(reloaded.open(dir.path()));
  QCOMPARE(reloaded.invalidRoleLinks().size(), 1);
  QCOMPARE(reloaded.links().front().note, QStringLiteral("未知角色: mystery_role"));
}

// 已有 note 的未决链接拿到词表诊断：用「；」连接，不覆盖既有备注。
void TestCatalog::unknownRoleDiagnosticJoinsExistingNote()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogAsset a;
  a.id = QStringLiteral("ast-1");
  a.type = QStringLiteral("well_log");
  QVERIFY(cat.addAsset(a));

  EntityAssetLink l;
  l.entityType = QStringLiteral("well");
  l.assetId = a.id;
  l.role = QStringLiteral("mystery");
  l.unresolved = true;
  l.note = QStringLiteral("未匹配井名: g9");
  QVERIFY(cat.addLink(l));
  QCOMPARE(cat.links().front().note,
           QStringLiteral("未匹配井名: g9；未知角色: mystery"));
}

// 已知角色 + 实体类型不在词表 entityTypes 里：同样只诊断不拦（写入保留，
// note 记「角色与实体类型不符」）。
void TestCatalog::roleEntityTypeMismatchDiagnosedNotBlocked()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogAsset a;
  a.id = QStringLiteral("ast-1");
  a.type = QStringLiteral("horizon");
  QVERIFY(cat.addAsset(a));

  EntityAssetLink l;
  l.entityType = QStringLiteral("seismic_survey"); // well_log 词表只许 well
  l.entityId = QStringLiteral("svy-1");
  l.assetId = a.id;
  l.role = QStringLiteral("well_log");
  QString err;
  QVERIFY2(cat.addLink(l, &err), qPrintable(err));
  QCOMPARE(cat.links().size(), 1);
  QCOMPARE(cat.links().front().role, QStringLiteral("well_log"));
  QVERIFY(cat.links().front().note.contains(
      QStringLiteral("角色与实体类型不符: well_log 于 seismic_survey")));
  QCOMPARE(cat.invalidRoleLinks().size(), 1);
}

// attachLink 决议时 note 被清——词表诊断须重下：未知角色的链接决议后诊断
// 仍在（不因决议而消失），已知角色的链接决议后 note 干净、不进诊断集。
void TestCatalog::attachLinkReappliesRoleDiagnostics()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogAsset a1;
  a1.id = QStringLiteral("ast-1");
  a1.type = QStringLiteral("well_log");
  QVERIFY(cat.addAsset(a1));
  CatalogAsset a2;
  a2.id = QStringLiteral("ast-2");
  a2.type = QStringLiteral("well_log");
  QVERIFY(cat.addAsset(a2));

  EntityAssetLink mystery;
  mystery.entityType = QStringLiteral("well");
  mystery.assetId = a1.id;
  mystery.role = QStringLiteral("mystery");
  mystery.unresolved = true;
  mystery.note = QStringLiteral("未匹配井名: g9");
  QVERIFY(cat.addLink(mystery));

  EntityAssetLink normal = mystery;
  normal.assetId = a2.id;
  normal.role = QStringLiteral("well_log");
  QVERIFY(cat.addLink(normal));

  QString err;
  QVERIFY(cat.attachLink(0, QStringLiteral("well-A1"), &err));
  QCOMPARE(cat.links().at(0).note, QStringLiteral("未知角色: mystery")); // 候选备注清、诊断重下
  QVERIFY(cat.attachLink(1, QStringLiteral("well-A1"), &err));
  QVERIFY(cat.links().at(1).note.isEmpty());

  const auto invalid = cat.invalidRoleLinks();
  QCOMPARE(invalid.size(), 1);
  QCOMPARE(invalid.front().assetId, QStringLiteral("ast-1"));
}

// 词表内的干净链接不进诊断集：未决备注（候选/未匹配名）不是词表违例，
// invalidRoleLinks() 只收带词表诊断标记的链接。
void TestCatalog::knownRoleLinksStayOutOfInvalidSet()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogAsset a;
  a.id = QStringLiteral("ast-1");
  a.type = QStringLiteral("well_log");
  QVERIFY(cat.addAsset(a));

  EntityAssetLink resolved;
  resolved.entityType = QStringLiteral("well");
  resolved.entityId = QStringLiteral("well-A1");
  resolved.assetId = a.id;
  resolved.role = QStringLiteral("well_log");
  QVERIFY(cat.addLink(resolved));

  EntityAssetLink pending = resolved;
  pending.entityId.clear();
  pending.unresolved = true;
  pending.isPrimary = false;
  pending.note = QStringLiteral("候选: x1(well-X1), x2(well-X2)");
  QVERIFY(cat.addLink(pending));

  EntityAssetLink auxiliaryReference = resolved;
  auxiliaryReference.entityType = QStringLiteral("auxiliary");
  auxiliaryReference.entityId = QStringLiteral("aux-1");
  auxiliaryReference.role = QStringLiteral("reference");
  auxiliaryReference.isPrimary = true;
  QVERIFY(cat.addLink(auxiliaryReference));

  QCOMPARE(cat.links().size(), 3);
  QVERIFY(cat.invalidRoleLinks().isEmpty());
  QVERIFY(cat.links().at(0).note.isEmpty());
  QCOMPARE(cat.links().at(1).note, QStringLiteral("候选: x1(well-X1), x2(well-X2)"));
  QVERIFY2(!cat.links().at(2).note.contains(QStringLiteral("类型不符")),
           qPrintable(cat.links().at(2).note));
}

// 旧工程把「角色与实体类型不符」写在 note 尾部。词表现在认这条链接时，
// 打开工程应去掉该后缀，诊断集为空。用户写在备注中间的同样字样保留。
void TestCatalog::staleRoleMismatchSuffixClearedWhenVocabularyAccepts()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    CatalogAsset a;
    a.id = QStringLiteral("ast-1");
    a.type = QStringLiteral("document");
    QVERIFY(cat.addAsset(a));
    EntityAssetLink stale;
    stale.entityType = QStringLiteral("auxiliary");
    stale.entityId = QStringLiteral("aux-1");
    stale.assetId = a.id;
    stale.role = QStringLiteral("reference");
    stale.note = QStringLiteral("角色与实体类型不符: reference 于 auxiliary");
    QVERIFY(cat.addLink(stale));
    EntityAssetLink kept = stale;
    kept.entityId = QStringLiteral("aux-2");
    kept.note = QStringLiteral("用户写了角色与实体类型不符: reference 于 auxiliary，后面还有话");
    QVERIFY(cat.addLink(kept));
  }
  DataCatalog reloaded;
  QVERIFY(reloaded.open(dir.path()));
  QVERIFY(reloaded.invalidRoleLinks().isEmpty());
  QCOMPARE(reloaded.links().at(0).note, QString());
  QCOMPARE(reloaded.links().at(1).note,
           QStringLiteral("用户写了角色与实体类型不符: reference 于 auxiliary，后面还有话"));
}


// ---------------------------------------------------------------------------
// wave/data-foundation T5+T7：.bak 链恢复演练——连续两轮「损坏主文件 → 恢复
// → 变更续存 → 再损坏 → 再恢复」，每轮恢复后数据完整且可继续演化。
// ---------------------------------------------------------------------------
void TestCatalog::backupRecoveryChainDrill()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = QDir(dir.path()).filePath(
      QStringLiteral("artifacts/metadata/catalog.sqlite"));
  const QString bak = path + QStringLiteral(".bak");

  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    CatalogEntity a1;
    a1.id = QStringLiteral("well-A1");
    a1.entityType = QStringLiteral("well");
    a1.name = QStringLiteral("A1");
    QVERIFY(cat.addEntity(a1));
    QVERIFY(!QFile::exists(bak)); // 备份在下一次 open，不在 save
  }
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path())); // bak = A1
    QVERIFY(QFile::exists(bak));
    CatalogEntity b2;
    b2.id = QStringLiteral("well-B2");
    b2.entityType = QStringLiteral("well");
    b2.name = QStringLiteral("B2");
    QVERIFY(cat.addEntity(b2));
  }
  // 恢复点 = 上次打开的快照（A1），不是上一次 save（A1+B2）。
  dropSqliteSidecars(path);
  {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write("{ this is not a database");
  }
  QString err;
  {
    DataCatalog reopened;
    QSignalSpy recovered(&reopened, &DataCatalog::backupRecovered);
    QVERIFY2(reopened.open(dir.path(), &err), qPrintable(err));
    QVERIFY(reopened.recoveredFromBackup());
    QVERIFY(reopened.lastBackupRecoveryReason().contains(QStringLiteral("catalog.sqlite")));
    QCOMPARE(recovered.count(), 1);
    QVERIFY(reopened.hasEntity(QStringLiteral("well-A1")));
    QVERIFY(!reopened.hasEntity(QStringLiteral("well-B2")));

    CatalogEntity c3;
    c3.id = QStringLiteral("well-C3");
    c3.entityType = QStringLiteral("well");
    c3.name = QStringLiteral("C3");
    QVERIFY(reopened.addEntity(c3)); // 整表重写；bak 仍是 A1，直到下次 open
  }
  {
    DataCatalog snap;
    QVERIFY2(snap.open(dir.path(), &err), qPrintable(err)); // bak = A1+C3
    CatalogEntity d4;
    d4.id = QStringLiteral("well-D4");
    d4.entityType = QStringLiteral("well");
    d4.name = QStringLiteral("D4");
    QVERIFY(snap.addEntity(d4));
  }
  dropSqliteSidecars(path);
  {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write("]]] corrupt again");
  }
  DataCatalog second;
  QVERIFY2(second.open(dir.path(), &err), qPrintable(err));
  QVERIFY(second.recoveredFromBackup());
  QVERIFY(second.hasEntity(QStringLiteral("well-A1")));
  QVERIFY(second.hasEntity(QStringLiteral("well-C3")));
  QVERIFY(!second.hasEntity(QStringLiteral("well-D4")));
  QCOMPARE(second.entities(QStringLiteral("well")).size(), 2);
}

namespace
{
  CatalogEntity wellEntity(const QString &name)
  {
    CatalogEntity e;
    e.id = QStringLiteral("well-") + name;
    e.entityType = QStringLiteral("well");
    e.name = name;
    return e;
  }


  void corrupt(const QString &path, const QByteArray &junk)
  {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    f.write(junk);
  }
} // namespace

// #79：恢复后的首次 save 不能把盘上仍损坏的主文件轮转成 .bak——否则
// 好的 .bak 被挤成 .bak.2，紧接着的第二次损坏就无法自动恢复。
void TestCatalog::recoveryDoesNotRotateCorruptPrimaryIntoBak()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = QDir(dir.path()).filePath(
      QStringLiteral("artifacts/metadata/catalog.sqlite"));
  const QString bak = path + QStringLiteral(".bak");
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    QVERIFY(cat.addEntity(wellEntity(QStringLiteral("A1"))));
  }
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path())); // bak = A1
    QVERIFY(cat.addEntity(wellEntity(QStringLiteral("B2"))));
  }
  dropSqliteSidecars(path);
  corrupt(path, "{ broken");

  {
    DataCatalog reopened;
    QString err;
    QVERIFY2(reopened.open(dir.path(), &err), qPrintable(err));
    QVERIFY(reopened.recoveredFromBackup());
    QVERIFY(reopened.hasEntity(QStringLiteral("well-A1")));
    QVERIFY(!reopened.hasEntity(QStringLiteral("well-B2")));
    const qint64 bakBytes = QFileInfo(bak).size();
    QVERIFY(reopened.addEntity(wellEntity(QStringLiteral("C3"))));
    QCOMPARE(QFileInfo(bak).size(), bakBytes); // 坏主文件不进 .bak
    QCOMPARE(sqliteEntityCount(path), 2);      // 重写后的主库是 A1+C3
    const QStringList quarantined = QFileInfo(path).dir().entryList(
        QStringList{QStringLiteral("catalog.sqlite.corrupt-*")}, QDir::Files);
    QCOMPARE(quarantined.size(), 1);
  }

  dropSqliteSidecars(path);
  corrupt(path, "]]] again");
  DataCatalog second;
  QString err;
  QVERIFY2(second.open(dir.path(), &err), qPrintable(err));
  QVERIFY(second.recoveredFromBackup());
  QVERIFY(second.hasEntity(QStringLiteral("well-A1")));
  QVERIFY(!second.hasEntity(QStringLiteral("well-C3"))); // bak 仍是恢复前的打开快照
}

// #79：.bak 也坏了时依次回退 .bak.2…，取第一份可解析的一代。
void TestCatalog::recoveryFallsBackToOlderGeneration()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = QDir(dir.path()).filePath(
      QStringLiteral("artifacts/metadata/catalog.sqlite"));
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    QVERIFY(cat.addEntity(wellEntity(QStringLiteral("A1"))));
  }
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path())); // bak = A1
    QVERIFY(cat.addEntity(wellEntity(QStringLiteral("B2"))));
  }
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path())); // bak = A1+B2，.bak.2 = A1
    QVERIFY(cat.addEntity(wellEntity(QStringLiteral("C3"))));
  }
  QVERIFY(QFile::exists(path + QStringLiteral(".bak.2")));
  QVERIFY(sqliteEntityCount(path + QStringLiteral(".bak.2")) == 1);
  dropSqliteSidecars(path);
  corrupt(path, "nope");
  corrupt(path + QStringLiteral(".bak"), "also nope");

  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
  QVERIFY(cat.recoveredFromBackup());
  QVERIFY(cat.hasEntity(QStringLiteral("well-A1")));
  QVERIFY(!cat.hasEntity(QStringLiteral("well-B2")));
  QCOMPARE(cat.entities(QStringLiteral("well")).size(), 1);
}

// T5：schema 不匹配（未来版本）不走 .bak 回退——那是数据降级不是恢复。
void TestCatalog::backupRecoveryRefusedOnSchemaMismatch()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = QDir(dir.path()).filePath(
      QStringLiteral("artifacts/metadata/catalog.sqlite"));

  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    CatalogEntity w;
    w.id = QStringLiteral("well-A1");
    w.entityType = QStringLiteral("well");
    w.name = QStringLiteral("A1");
    QVERIFY(cat.addEntity(w));
  }
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path())); // 好 .bak 在，schema 拒绝仍不得回退
  }
  QVERIFY(withCatalogSqlite(path, [](QSqlDatabase &db) {
    QSqlQuery q(db);
    return q.exec(QStringLiteral("PRAGMA user_version = 99"));
  }));
  DataCatalog cat;
  QString err;
  QVERIFY(!cat.open(dir.path(), &err));
  QVERIFY(err.contains(QStringLiteral("newer than this build")) ||
          err.contains(QStringLiteral("unsupported catalog schema")));
  QVERIFY(!cat.recoveredFromBackup());
  QVERIFY(cat.refusesWrites());
}

// T5：主/bak 都坏 → 拒写态（错误文案点名两份文件），不让空 catalog 覆盖。
void TestCatalog::bothCorruptRefusesWrites()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = QDir(dir.path()).filePath(
      QStringLiteral("artifacts/metadata/catalog.sqlite"));
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    CatalogEntity w;
    w.id = QStringLiteral("well-A1");
    w.entityType = QStringLiteral("well");
    w.name = QStringLiteral("A1");
    QVERIFY(cat.addEntity(w));
  }
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path())); // 造出 .bak，再把它和主库一起写坏
  }
  dropSqliteSidecars(path);
  corrupt(path, "nope");
  corrupt(path + QStringLiteral(".bak"), "also nope");
  DataCatalog cat;
  QString err;
  QVERIFY(!cat.open(dir.path(), &err));
  QVERIFY(err.contains(QStringLiteral("corrupt catalog")));
  QVERIFY(err.contains(QStringLiteral("corrupt backup")));
  QVERIFY(cat.refusesWrites());
}

// T6：写盘失败（目标目录只读）不截断既有 wells.geojson——QSaveFile 语义。
void TestCatalog::surveyGeoJsonContainsClosedPolygonRing()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QString error;
  QVERIFY2(cat.open(dir.path(), &error), qPrintable(error));
  CatalogEntity survey;
  survey.id = QStringLiteral("survey-test");
  survey.entityType = QStringLiteral("seismic_survey");
  survey.name = QStringLiteral("test-survey");
  survey.corners = {{0, 0}, {12793, 0}, {12793, 16406}, {0, 16406}};
  QVERIFY2(cat.addEntity(survey, &error), qPrintable(error));
  const QString path = dir.filePath(QStringLiteral("layers/survey.geojson"));
  QVERIFY2(cat.writeSurveyGeoJson(path, &error), qPrintable(error));
  QFile file(path);
  QVERIFY(file.open(QIODevice::ReadOnly));
  const auto features = QJsonDocument::fromJson(file.readAll()).object()
                            .value(QStringLiteral("features")).toArray();
  QCOMPARE(features.size(), 1);
  const auto geometry = features.first().toObject().value(QStringLiteral("geometry")).toObject();
  const auto rings = geometry.value(QStringLiteral("coordinates")).toArray();
  QCOMPARE(rings.size(), 1);
  const auto exterior = rings.first().toArray();
  QCOMPARE(exterior.size(), 5);
  QCOMPARE(exterior.first(), exterior.last());
  QCOMPARE(exterior.at(2).toArray(), (QJsonArray{12793, 16406}));
  const auto json = QJsonDocument(geometry).toJson(QJsonDocument::Compact);
  OGRGeometryH polygon = OGR_G_CreateGeometryFromJson(json.constData());
  QVERIFY(polygon);
  const bool valid = OGR_G_IsValid(polygon);
  const double area = OGR_G_Area(polygon);
  OGR_G_DestroyGeometry(polygon);
  QVERIFY(valid);
  QCOMPARE(area, 12793.0 * 16406.0);
}

// #889：测区实体存在但全被过滤（角点 NaN / bbox 退化）时不得把旧图层换成空集。
void TestCatalog::surveyGeoJsonKeepsOldFileWhenAllAreasFiltered()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QString error;
  QVERIFY2(cat.open(dir.path(), &error), qPrintable(error));
  const double nan = std::numeric_limits<double>::quiet_NaN();
  CatalogEntity bad;
  bad.id = QStringLiteral("survey-nan");
  bad.entityType = QStringLiteral("seismic_survey");
  bad.name = QStringLiteral("nan-survey");
  bad.corners = {{nan, 0}, {1, nan}, {nan, nan}, {0, 0}};
  QVERIFY2(cat.addEntity(bad, &error), qPrintable(error));
  CatalogEntity flat;
  flat.id = QStringLiteral("area-flat");
  flat.entityType = QStringLiteral("study_area");
  flat.name = QStringLiteral("flat-area");
  flat.corners = {{0, 5}, {10, 5}, {20, 5}};
  QVERIFY2(cat.addEntity(flat, &error), qPrintable(error));
  const QString path = dir.filePath(QStringLiteral("layers/survey.geojson"));
  QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
  const QByteArray previous = R"({"type":"FeatureCollection","features":[{"type":"Feature"}]})";
  {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    QCOMPARE(f.write(previous), qint64(previous.size()));
  }
  QVERIFY2(cat.writeSurveyGeoJson(path, &error), qPrintable(error));
  QFile f(path);
  QVERIFY(f.open(QIODevice::ReadOnly));
  QCOMPARE(f.readAll(), previous);
}

void TestCatalog::wellsGeoJsonKeepsOldFileOnFailedWrite()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString sub = QDir(dir.path()).filePath(QStringLiteral("out"));
  QVERIFY(QDir().mkpath(sub));
  const QString geo = QDir(sub).filePath(QStringLiteral("wells.geojson"));

  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogEntity w;
  w.id = QStringLiteral("well-A1");
  w.entityType = QStringLiteral("well");
  w.name = QStringLiteral("A1");
  w.surfaceX = 1.0;
  w.surfaceY = 2.0;
  w.hasSurface = true;
  QVERIFY(cat.addEntity(w));

  QVERIFY(cat.writeWellsGeoJson(geo));
  const QByteArray good = [&] {
    QFile f(geo);
    f.open(QIODevice::ReadOnly);
    return f.readAll();
  }();
  QVERIFY(!good.isEmpty());

  // 目录只读 → QSaveFile 开不出临时文件 → 失败且旧文件字节原样。
  // Windows：目录只读属性不挡在目录内创建文件，改为对目标文件持零共享
  // 句柄——QSaveFile 提交阶段的替换必败，同样保住旧文件字节。
#ifdef Q_OS_WIN
  // FILE_SHARE_READ：允许后续只读校验打开，但 QSaveFile 的替换提交
  // （需要 DELETE 共享）仍必败。
  HANDLE geoLock = CreateFileW(
      reinterpret_cast<const wchar_t *>(geo.utf16()), GENERIC_READ,
      FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  QVERIFY(geoLock != INVALID_HANDLE_VALUE);
#else
  QVERIFY(QFile::setPermissions(sub, QFileDevice::ReadOwner | QFileDevice::ExeOwner |
                                         QFileDevice::ReadGroup | QFileDevice::ExeGroup |
                                         QFileDevice::ReadOther | QFileDevice::ExeOther));
#endif
  QString werr;
  QVERIFY(!cat.writeWellsGeoJson(geo, &werr));
  QVERIFY(!werr.isEmpty());
  {
    QFile f(geo);
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), good); // 关键断言：没有半截文件
  }
#ifdef Q_OS_WIN
  CloseHandle(geoLock);
#else
  QVERIFY(QFile::setPermissions(sub, QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                         QFileDevice::ExeOwner |
                                         QFileDevice::ReadGroup | QFileDevice::WriteGroup |
                                         QFileDevice::ExeGroup |
                                         QFileDevice::ReadOther | QFileDevice::ExeOther));
#endif
}

// T4：锁降级只读——save/mutator 拒绝且内存回滚，读面照常。
void TestCatalog::lockedReadOnlyRefusesMutationsButReadsFine()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());

  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  CatalogEntity w;
  w.id = QStringLiteral("well-A1");
  w.entityType = QStringLiteral("well");
  w.name = QStringLiteral("A1");
  QVERIFY(cat.addEntity(w));
  const int revisionBefore = cat.catalogRevision();

  cat.setLockedReadOnly(true);
  QVERIFY(cat.refusesWrites());
  CatalogEntity b2;
  b2.id = QStringLiteral("well-B2");
  b2.entityType = QStringLiteral("well");
  b2.name = QStringLiteral("B2");
  QString err;
  QVERIFY(!cat.addEntity(b2, &err));
  QVERIFY(err.contains(QStringLiteral("另一个实例锁定")));
  QVERIFY(!cat.hasEntity(QStringLiteral("well-B2"))); // 内存回滚
  QCOMPARE(cat.catalogRevision(), revisionBefore);   // 落盘零次
  QVERIFY(cat.hasEntity(QStringLiteral("well-A1"))); // 读面照常
  QVERIFY(!cat.wellsMatchingName(QStringLiteral("A1")).isEmpty());

  // 解锁恢复可写。
  cat.setLockedReadOnly(false);
  QVERIFY(cat.addEntity(b2));
  QVERIFY(cat.hasEntity(QStringLiteral("well-B2")));
}

namespace
{
// 方向 21：合成 catalog.json（1000 井/2000 资产/3000 版本/4000 链接）抽成函数，
// 让 thousandEntityQueryBudget（基线）与 sqliteOpenCostAttribution（归因）量
// 的是同一份数据——不同规模的两组毫秒数放在一起比较没有意义。
QByteArray syntheticCatalogJson()
{
  QJsonArray ents, asts, vers, lnks;
  for (int i = 0; i < 1000; ++i)
  {
    QJsonObject e;
    e.insert(QStringLiteral("id"), QStringLiteral("well-%1").arg(i));
    e.insert(QStringLiteral("entity_type"), QStringLiteral("well"));
    e.insert(QStringLiteral("name"), QStringLiteral("W%1").arg(i));
    e.insert(QStringLiteral("surface_x"), 1000.0 + i);
    e.insert(QStringLiteral("surface_y"), 2000.0 + i);
    e.insert(QStringLiteral("has_surface"), true);
    ents.append(e);
  }
  for (int i = 0; i < 2000; ++i)
  {
    QJsonObject a;
    a.insert(QStringLiteral("id"), QStringLiteral("ast-%1").arg(i + 1));
    a.insert(QStringLiteral("type"), QStringLiteral("well_log"));
    a.insert(QStringLiteral("format"), QStringLiteral("las"));
    a.insert(QStringLiteral("display_name"), QStringLiteral("log%1.las").arg(i));
    asts.append(a);
  }
  for (int i = 0; i < 3000; ++i)
  {
    QJsonObject v;
    v.insert(QStringLiteral("id"), QStringLiteral("ver-%1").arg(i + 1));
    v.insert(QStringLiteral("asset_id"), QStringLiteral("ast-%1").arg(i / 3 + 1));
    v.insert(QStringLiteral("stage"), QStringLiteral("RAW"));
    v.insert(QStringLiteral("version_number"), i % 3 + 1);
    v.insert(QStringLiteral("managed"), false);
    v.insert(QStringLiteral("path"), QStringLiteral("/nonexistent/external/log%1.las").arg(i));
    v.insert(QStringLiteral("sha256"),
             QStringLiteral("%1").arg(i, 64, 16, QChar(QLatin1Char('0'))));
    vers.append(v);
  }
  for (int i = 0; i < 4000; ++i)
  {
    QJsonObject l;
    l.insert(QStringLiteral("entity_type"), QStringLiteral("well"));
    l.insert(QStringLiteral("entity_id"), QStringLiteral("well-%1").arg(i % 1000));
    l.insert(QStringLiteral("asset_id"), QStringLiteral("ast-%1").arg(i % 2000 + 1));
    l.insert(QStringLiteral("role"), QStringLiteral("well_log"));
    l.insert(QStringLiteral("is_primary"), i % 4 == 0);
    l.insert(QStringLiteral("ordinal"), i % 4);
    lnks.append(l);
  }
  QJsonObject root;
  root.insert(QStringLiteral("schema_version"), 1);
  root.insert(QStringLiteral("catalog_revision"), 1);
  root.insert(QStringLiteral("entities"), ents);
  root.insert(QStringLiteral("assets"), asts);
  root.insert(QStringLiteral("versions"), vers);
  root.insert(QStringLiteral("entity_asset_links"), lnks);
  return QJsonDocument(root).toJson(QJsonDocument::Indented);
}
} // namespace

// T3：catalog.sqlite 递延项的触发条件量化——合成 1000 井/2000 资产/3000 版本
// /4000 链接的 catalog.json，量 open()/save()/各查询延迟。预算阈值 = 实测
// 均值量级 × 大余量（防 CI 抖动假红），实测数记 qInfo 供 docs/progress/
// data.md 论证引用。结论判据写在 docs：阈值远未触发 → sqlite 递延维持。
void TestCatalog::thousandEntityQueryBudget()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString projectDir = dir.path();
  const QString metaDir = QDir(projectDir).filePath(QStringLiteral("artifacts/metadata"));
  QVERIFY(QDir().mkpath(metaDir));
  const QString path = QDir(metaDir).filePath(QStringLiteral("catalog.json"));

  // 直接写合成 JSON（不经 mutator——逐条 add 是 O(n²) 全量重写，量的正是
  // 打开态查询，不是装载路径本身的写入放大）。
  // 文本留一份在内存里：迁移会把盘上那份接管/轮转掉，后面的「JSON 时代」
  // 对照测量还要用它另起一个干净工程目录。
  const QByteArray jsonText = syntheticCatalogJson();
  {
    QFile f(path);
    QVERIFY(f.open(QIODevice::WriteOnly));
    QCOMPARE(f.write(jsonText), static_cast<qint64>(jsonText.size()));
  }
  const qint64 jsonBytes = QFileInfo(path).size();
  QVERIFY(jsonBytes > 500 * 1024); // 合成库确实够大（>500KB）

  // 方向 21：把「JSON 时代」的读数代价在同一进程、同一份文件上量出来，作为
  // sqlite 口径的对照——不同机器/不同文件系统上的绝对毫秒没有可比性，
  // 同进程内的相对关系才有。
  double jsonParseMs = 0.0;
  {
    QFile jf(path);
    QVERIFY(jf.open(QIODevice::ReadOnly));
    const QByteArray bytes = jf.readAll();
    QElapsedTimer jclock;
    jclock.start();
    for (int i = 0; i < 5; ++i)
      QJsonDocument::fromJson(bytes);
    jsonParseMs = double(jclock.elapsed()) / 5.0;
  }

  DataCatalog cat;
  QElapsedTimer clock;
  clock.start();
  QString oerr;
  QVERIFY2(cat.open(projectDir, &oerr), qPrintable(oerr));
  const qint64 openMs = clock.elapsed();
  QCOMPARE(cat.entities(QStringLiteral("well")).size(), 1000);

  // 各查询取 5 次中位数（单次微秒级，冷热差吸收在中位数里）。
  const auto medianOf = [](const std::function<void()> &fn) -> qint64 {
    QVector<qint64> xs;
    for (int i = 0; i < 5; ++i)
    {
      QElapsedTimer c;
      c.start();
      fn();
      xs.append(c.elapsed());
    }
    std::sort(xs.begin(), xs.end());
    return xs.at(xs.size() / 2);
  };
  const qint64 wellsMs = medianOf([&] {
    int n = 0;
    for (const CatalogEntity &e : cat.entities(QStringLiteral("well")))
      if (DataCatalog::normalizeWellName(e.name).startsWith(QLatin1Char('w')))
        ++n;
    QCOMPARE(n, 1000);
  });
  const qint64 matchMs = medianOf([&] { cat.wellsMatchingName(QStringLiteral("W999")); });
  const qint64 shaMissMs = medianOf([&] {
    cat.versionBySha256(QStringLiteral("deadbeef")); // miss：无文件 IO
  });
  const qint64 linksMs = medianOf([&] { cat.linksForEntity(QStringLiteral("well-500")); });
  const qint64 currentMs = medianOf([&] { cat.currentVersion(QStringLiteral("ast-1")); });

  clock.start();
  CatalogEntity extra;
  extra.id = QStringLiteral("well-NEW");
  extra.entityType = QStringLiteral("well");
  extra.name = QStringLiteral("NEW");
  QString serr;
  QVERIFY(cat.addEntity(extra, &serr)); // 10001 行全量重写（1k 井 + 2000 资产 + 3001 版本 + 4000 链接）
  const qint64 saveMs = clock.elapsed();

  // 稳态口径：sqlite 已落盘后的重开（真工区每次启动走的是这条，不是迁移那条）。
  qint64 reopenMs = -1;
  {
    DataCatalog reopened;
    QString rerr;
    clock.start();
    QVERIFY2(reopened.open(projectDir, &rerr), qPrintable(rerr));
    reopenMs = clock.elapsed();
    QCOMPARE(reopened.entities(QStringLiteral("well")).size(), 1001);
  }

  // 「JSON 时代」口径（同一台机器、同一份数据的公平对照）：删掉 sqlite 后以
  // 只读锁降级打开——走的就是 #107 之前那条路：读 catalog.json → 建内存表 →
  // 建索引，不建 sqlite。用它回答「sqlite 是不是比 JSON 慢」。
  qint64 jsonLegacyOpenMs = -1;
  {
    const QString sqlitePath = QDir(metaDir).filePath(QStringLiteral("catalog.sqlite"));
    QVERIFY2(QFileInfo::exists(sqlitePath), "migration should have written catalog.sqlite");
    // 拿一个只有 catalog.json 的干净工程副本（不删原库：CatalogStore 的连接
    // 还握着文件句柄，Windows 上删不掉，也不该为测量去动它）。
    const QString legacyDir = QDir(dir.path()).filePath(QStringLiteral("json-legacy"));
    const QString legacyMeta = QDir(legacyDir).filePath(QStringLiteral("artifacts/metadata"));
    QVERIFY(QDir().mkpath(legacyMeta));
    QFile staged(QDir(legacyMeta).filePath(QStringLiteral("catalog.json")));
    QVERIFY2(staged.open(QIODevice::WriteOnly), "cannot stage the json-only project copy");
    QCOMPARE(staged.write(jsonText), static_cast<qint64>(jsonText.size()));
    staged.close();
    DataCatalog jsonOnly;
    jsonOnly.setLockedReadOnly(true); // #80：只读 + 只有 JSON → 进内存，不建库
    QString rerr;
    clock.start();
    QVERIFY2(jsonOnly.open(legacyDir, &rerr), qPrintable(rerr));
    jsonLegacyOpenMs = clock.elapsed();
    QVERIFY2(jsonOnly.entities(QStringLiteral("well")).size() >= 1000, "json-only open lost rows");
    QVERIFY(jsonOnly.refusesWrites());
    // 只读 + 只有 JSON 的打开不得悄悄落一个库出来（#80 的契约）。
    QVERIFY2(!QFileInfo::exists(QDir(legacyMeta).filePath(QStringLiteral("catalog.sqlite"))),
             "a read-only json-only open must not create catalog.sqlite");
  }

  qInfo("catalog thousand-entity budget: json=%lldKB jsonParse=%.1fms open=%lldms "
        "reopen=%lldms jsonLegacyOpen=%lldms wells=%lldms match=%lldms shaMiss=%lldms "
        "links=%lldms current=%lldms save=%lldms",
        static_cast<long long>(jsonBytes / 1024), jsonParseMs,
        static_cast<long long>(openMs), static_cast<long long>(reopenMs),
        static_cast<long long>(jsonLegacyOpenMs),
        static_cast<long long>(wellsMs), static_cast<long long>(matchMs),
        static_cast<long long>(shaMissMs), static_cast<long long>(linksMs),
        static_cast<long long>(currentMs), static_cast<long long>(saveMs));

  // 预算 = 实测量级的大余量（阈值依据见 docs/progress/data.md；中位数×N
  // 之外的绝对上限防宿主级抖动假红）。
  // 方向 21 复核（#107 落地 sqlite 后重测，Windows/MSVC RelWithDebInfo 本机，
  // 合成 1000 井/2000 资产/3000 版本/4000 链接 = json 2297KB / sqlite 1136KB）：
  //   jsonParse≈13.4ms  open（含 JSON→sqlite 迁移）≈490ms
  //   reopen（sqlite 稳态可写重开）≈45ms  jsonLegacyOpen（JSON 时代）≈29ms
  //   各查询仍在亚毫秒级，save≈1-2ms。
  // 稳态可写重开确实比 JSON 时代贵约 1.6×，根因不在 sqlite 本身而在每次可写
  // open 必跑的写侧安全动作——归因见 sqliteOpenCostAttribution：
  //   sqlite 只读口径 26ms < JSON 时代 29ms（读侧已经不比 JSON 慢）；
  //   reopen 49ms − roCatalogOpen 26ms = 23ms 全在写侧（建表脚本 2ms +
  //   integrity_check 8ms + checkpoint 1ms + 整库文件备份拷贝 1ms +
  //   关连接/重 attach + 二次 loadTables）。
  QVERIFY2(openMs < paleo::perfbudget::relaxedBudgetMs(2000), qPrintable(QString::number(openMs)));
  // 稳态重开不得比迁移重开更贵（多一遍迁移就不是稳态了）。
  QVERIFY2(reopenMs <= openMs,
           qPrintable(QStringLiteral("sqlite reopen %1ms > migration open %2ms")
                          .arg(reopenMs)
                          .arg(openMs)));
  // sqlite 稳态重开 vs JSON 时代：比率门（不写死毫秒）。实测 ≈1.6×，门放在 3×
  // ——超过说明写侧那套动作被放大了（备份轮转变贵 / 又加了全库扫描），要查
  // 而不是放过。+20ms 的绝对项只是防「JSON 侧快到 0ms 时比率门失真」。
  QVERIFY2(reopenMs <= jsonLegacyOpenMs * 3 + 20,
           qPrintable(QStringLiteral("sqlite steady-state reopen %1ms is far more expensive than "
                                     "the json-era open %2ms")
                          .arg(reopenMs)
                          .arg(jsonLegacyOpenMs)));
  QVERIFY2(wellsMs < 100, qPrintable(QString::number(wellsMs)));
  QVERIFY2(matchMs < 100, qPrintable(QString::number(matchMs)));
  QVERIFY2(shaMissMs < 100, qPrintable(QString::number(shaMissMs)));
  QVERIFY2(linksMs < 100, qPrintable(QString::number(linksMs)));
  QVERIFY2(currentMs < 100, qPrintable(QString::number(currentMs)));
  QVERIFY2(saveMs < paleo::perfbudget::relaxedBudgetMs(2000), qPrintable(QString::number(saveMs)));
}

// ---- 审计 02 M-8 ----

namespace
{
  CatalogEntity wellEntity(const QString &id, const QString &name)
  {
    CatalogEntity e;
    e.id = id;
    e.entityType = QStringLiteral("well");
    e.name = name;
    return e;
  }
} // namespace

// staging 副本上的写入只进副本 + journal（不落盘、不动活 catalog）；
// applyJournal 在活 catalog 上按原序重放、一次落盘（revision +1）。
void TestCatalog::stagingCopyJournalsWithoutTouchingLive()
{
  QTemporaryDir tmp;
  DataCatalog live;
  QString err;
  QVERIFY2(live.open(tmp.path(), &err), qPrintable(err));
  QVERIFY(live.addEntity(wellEntity(QStringLiteral("well-1"), QStringLiteral("A1")), &err));
  const int rev0 = live.catalogRevision();
  const quint64 seq0 = live.mutationSeq();
  const QByteArray disk0 = [&] {
    QFile f(live.sqliteCatalogPath());
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
  }();

  std::unique_ptr<DataCatalog> st = live.createStagingCopy(tmp.filePath(QStringLiteral("stage")));
  QVERIFY(st->isStaging());
  QVERIFY(st->hasEntity(QStringLiteral("well-1")));
  QVERIFY(st->addEntity(wellEntity(QStringLiteral("well-2"), QStringLiteral("B2")), &err));
  CatalogAsset a;
  a.id = st->nextAssetId();
  a.type = QStringLiteral("well_log");
  a.format = QStringLiteral("las");
  QVERIFY2(st->addAsset(a, &err), qPrintable(err));
  EntityAssetLink l;
  l.entityType = QStringLiteral("well");
  l.entityId = QStringLiteral("well-2");
  l.assetId = a.id;
  l.role = QStringLiteral("well_log");
  l.isPrimary = true;
  QVERIFY2(st->addLink(l, &err), qPrintable(err));
  QCOMPARE(st->journal().size(), 3);

  // 活 catalog 原样：内存、磁盘、revision、mutationSeq。
  QVERIFY(!live.hasEntity(QStringLiteral("well-2")));
  QVERIFY(live.assets().isEmpty());
  QCOMPARE(live.catalogRevision(), rev0);
  QCOMPARE(live.mutationSeq(), seq0);
  {
    QFile f(live.sqliteCatalogPath());
    QVERIFY(f.open(QIODevice::ReadOnly));
    QCOMPARE(f.readAll(), disk0);
  }

  QSignalSpy changed(&live, &DataCatalog::changed);
  QVERIFY2(live.applyJournal(st->journal(), &err), qPrintable(err));
  QVERIFY(live.hasEntity(QStringLiteral("well-2")));
  QCOMPARE(live.assets().size(), 1);
  QCOMPARE(live.linksForAsset(a.id).size(), 1);
  QCOMPARE(live.catalogRevision(), rev0 + 1); // 整批一次落盘
  QCOMPARE(changed.count(), 1);
  QVERIFY(live.mutationSeq() != seq0);
  QString mismatch;
  QVERIFY2(live.indexHealthy(&mismatch), qPrintable(mismatch));
  // 空 journal：不落盘、revision 不动。
  QVERIFY(live.applyJournal({}, &err));
  QCOMPARE(live.catalogRevision(), rev0 + 1);
}

// 重放中途失败 / 落盘失败 → 活 catalog 内存逐字段还原、错误带序号/原因。
void TestCatalog::applyJournalIsAtomicOnFailure()
{
  QTemporaryDir tmp;
  DataCatalog live;
  QString err;
  QVERIFY2(live.open(tmp.path(), &err), qPrintable(err));
  QVERIFY(live.addEntity(wellEntity(QStringLiteral("well-1"), QStringLiteral("A1")), &err));
  const int rev0 = live.catalogRevision();

  std::unique_ptr<DataCatalog> st = live.createStagingCopy(QString());
  QVERIFY(st->addEntity(wellEntity(QStringLiteral("well-2"), QStringLiteral("B2")), &err));
  QVector<CatalogOp> ops = st->journal();
  CatalogOp dup; // 第二条：重复 id → addEntity 失败
  dup.kind = CatalogOp::Kind::AddEntity;
  dup.entity = wellEntity(QStringLiteral("well-1"), QStringLiteral("dup"));
  ops.append(dup);
  QVERIFY(!live.applyJournal(ops, &err));
  QVERIFY2(err.contains(QStringLiteral("2/2")), qPrintable(err));
  QVERIFY(!live.hasEntity(QStringLiteral("well-2"))); // 第一条已回滚
  QCOMPARE(live.entities().size(), 1);
  QCOMPARE(live.catalogRevision(), rev0);
  QString mismatch;
  QVERIFY2(live.indexHealthy(&mismatch), qPrintable(mismatch));

  // 落盘失败注入：第二连接 BEGIN IMMEDIATE 占住写锁——catalog 提交撞
  // SQLITE_BUSY。SQLite/WAL 只写已持有 fd 的文件，目录只读挡不住（JSON 时代
  // chmod 目录的探针对 sqlite 无效，busy 锁才是介质无关的写失败面）。
  err.clear();
  bool ok = true;
  QVERIFY(withCatalogSqlite(live.sqliteCatalogPath(), [&](QSqlDatabase &db) {
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("BEGIN IMMEDIATE")))
      return false;
    ok = live.applyJournal(st->journal(), &err);
    q.exec(QStringLiteral("ROLLBACK"));
    return true;
  }));
  QVERIFY(!ok);
  QVERIFY(!err.isEmpty());
  QVERIFY(!live.hasEntity(QStringLiteral("well-2")));
  QCOMPARE(live.catalogRevision(), rev0);
  QVERIFY2(live.indexHealthy(&mismatch), qPrintable(mismatch));
  // 权限恢复后同一 journal 可重放成功。
  QVERIFY2(live.applyJournal(st->journal(), &err), qPrintable(err));
  QVERIFY(live.hasEntity(QStringLiteral("well-2")));
}

// 活 catalog 只认所属线程写：别的线程写入被拒 + 计数；staging 副本无亲和。
void TestCatalog::liveWritesRefusedOffOwnerThread()
{
  QTemporaryDir tmp;
  DataCatalog live;
  QString err;
  QVERIFY2(live.open(tmp.path(), &err), qPrintable(err));
  std::unique_ptr<DataCatalog> st = live.createStagingCopy(QString());
  DataCatalog::resetThreadViolationCount();
  bool liveOk = true, stagingOk = false, applyOk = true;
  QString liveErr, stagingErr, applyErr;
  std::thread worker([&] {
    liveOk = live.addEntity(wellEntity(QStringLiteral("well-9"), QStringLiteral("W9")), &liveErr);
    stagingOk =
        st->addEntity(wellEntity(QStringLiteral("well-8"), QStringLiteral("W8")), &stagingErr);
    applyOk = live.applyJournal(st->journal(), &applyErr);
  });
  worker.join();
  QVERIFY(!liveOk);
  QVERIFY(!liveErr.isEmpty());
  QVERIFY2(stagingOk, qPrintable(stagingErr));
  QVERIFY(!applyOk);
  QVERIFY(!applyErr.isEmpty());
  QCOMPARE(DataCatalog::threadViolationCount(), 2);
  QVERIFY(!live.hasEntity(QStringLiteral("well-9")));
  QVERIFY(!live.hasEntity(QStringLiteral("well-8")));
  DataCatalog::resetThreadViolationCount();
}

// #476：跨线程读默认拒绝——QVector/QHash COW 下属主写+他线程读是真实 UB，
// 此前 noteRead 非严格模式只 qWarning。现在读方法在属主线程外一律拿空数据/
// 失败值并计数；属主线程读不受影响（join 后照常读到 worker 看不到的行）。
void TestCatalog::liveReadsRefusedOffOwnerThread()
{
  QTemporaryDir tmp;
  DataCatalog live;
  QString err;
  QVERIFY2(live.open(tmp.path(), &err), qPrintable(err));
  QVERIFY2(live.addEntity(wellEntity(QStringLiteral("A1")), &err), qPrintable(err));
  QVERIFY(live.hasEntity(QStringLiteral("well-A1"))); // 属主线程读通道先确认健康
  DataCatalog::resetThreadViolationCount();

  bool has = true, stagingCopyOk = true;
  QString entityId, nextEntityId, nextAssetId;
  int entityCount = -1, linkCount = -1;
  std::thread worker([&] {
    has = live.hasEntity(QStringLiteral("well-A1"));
    entityId = live.entityById(QStringLiteral("well-A1")).id;
    entityCount = live.entities().size();
    linkCount = live.links().size();
    nextEntityId = live.nextEntityId(QStringLiteral("ent"));
    nextAssetId = live.nextAssetId();
    stagingCopyOk = live.createStagingCopy(QString()) != nullptr;
  });
  worker.join();

  QVERIFY(!has);                    // 拒绝面：不透出属主线程的内存
  QVERIFY(entityId.isEmpty());
  QCOMPARE(entityCount, 0);
  QCOMPARE(linkCount, 0);
  QVERIFY(nextEntityId.isEmpty());  // 序号分配同样拒绝，不推进属主状态
  QVERIFY(nextAssetId.isEmpty());
  QVERIFY(!stagingCopyOk);
  QVERIFY(DataCatalog::threadViolationCount() >= 7); // 每次跨线程读都计数

  // 属主线程读不受影响：拒绝是「他线程拿不到数据」，不是「数据被破坏」。
  QVERIFY(live.hasEntity(QStringLiteral("well-A1")));
  QCOMPARE(live.entityById(QStringLiteral("well-A1")).name, QStringLiteral("A1"));
  QCOMPARE(live.entities().size(), 1);
  DataCatalog::resetThreadViolationCount();
}

void TestCatalog::sqliteOpenCostAttribution()
{
  // 方向 21：把「sqlite 稳态 open 比 JSON 时代 open 慢约 1.6×」这个差归到具体
  // 动作上，而不是停在猜测。可写 open 每次都要多走几件 JSON 时代没有的事：
  // 建表脚本、PRAGMA integrity_check、wal_checkpoint(TRUNCATE)、备份轮转。
  // 这里对同一份库分别计时：只读连接裸开（file open + WAL 恢复的下限）、
  // integrity_check、整表读完；剩下的差额即「每次开都要跑的那套安全动作」。
  // 数据与 thousandEntityQueryBudget 同一份（合成 1000 井/2000 资产/3000 版本
  // /4000 链接），两组毫秒数才可比。
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString projectDir = dir.path();
  const QString metaDir = QDir(projectDir).filePath(QStringLiteral("artifacts/metadata"));
  QVERIFY(QDir().mkpath(metaDir));
  {
    const QByteArray jsonText = syntheticCatalogJson();
    QFile f(QDir(metaDir).filePath(QStringLiteral("catalog.json")));
    QVERIFY(f.open(QIODevice::WriteOnly));
    QCOMPARE(f.write(jsonText), static_cast<qint64>(jsonText.size()));
  }

  DataCatalog cat;
  QElapsedTimer clock;
  clock.start();
  QString oerr;
  QVERIFY2(cat.open(projectDir, &oerr), qPrintable(oerr));
  const qint64 openMs = clock.elapsed(); // 首次 = JSON→sqlite 迁移口径
  QCOMPARE(cat.entities(QStringLiteral("well")).size(), 1000);

  // 稳态口径：真工区每次启动走的是这条（库已在盘上）。Oracle 要解释的
  // 「sqlite 比 JSON 慢」就发生在这里，不是迁移那一次。
  qint64 reopenMs = -1;
  {
    DataCatalog again;
    QString rerr;
    clock.start();
    QVERIFY2(again.open(projectDir, &rerr), qPrintable(rerr));
    reopenMs = clock.elapsed();
    QCOMPARE(again.entities(QStringLiteral("well")).size(), 1000);
  }

  // 关键二分：同一份库用 #80 只读降级打开。这条走的是 readEpoch →
  // integrity_check → loadTables，跳过 applyWritablePragmas / 建表脚本 /
  // wal_checkpoint / 备份轮转 / 二次 attach。reopen - roCatalogOpen 就是
  // 「每次可写 open 多付的那套动作」总价，不用再靠减法猜。
  qint64 roCatalogMs = -1;
  {
    DataCatalog ro;
    ro.setLockedReadOnly(true);
    QString rerr;
    clock.start();
    QVERIFY2(ro.open(projectDir, &rerr), qPrintable(rerr));
    roCatalogMs = clock.elapsed();
    QCOMPARE(ro.entities(QStringLiteral("well")).size(), 1000);
    QVERIFY(ro.refusesWrites());
  }

  // 「JSON 时代」口径（#107 之前那条路）：同一份数据、同一个进程，只读 + 只有
  // catalog.json → 解析 JSON → 建内存表 → 建索引，不碰 sqlite。把两条口径放
  // 在同一行输出里，sqlite 到底慢在哪一项才看得出。
  qint64 jsonLegacyMs = -1;
  {
    const QString legacyDir = QDir(dir.path()).filePath(QStringLiteral("json-legacy"));
    const QString legacyMeta = QDir(legacyDir).filePath(QStringLiteral("artifacts/metadata"));
    QVERIFY(QDir().mkpath(legacyMeta));
    const QByteArray jsonText = syntheticCatalogJson();
    QFile staged(QDir(legacyMeta).filePath(QStringLiteral("catalog.json")));
    QVERIFY2(staged.open(QIODevice::WriteOnly), "cannot stage the json-only project copy");
    QCOMPARE(staged.write(jsonText), static_cast<qint64>(jsonText.size()));
    staged.close();
    DataCatalog jsonOnly;
    jsonOnly.setLockedReadOnly(true);
    QString rerr;
    clock.start();
    QVERIFY2(jsonOnly.open(legacyDir, &rerr), qPrintable(rerr));
    jsonLegacyMs = clock.elapsed();
    QCOMPARE(jsonOnly.entities(QStringLiteral("well")).size(), 1000);
  }

  const QString sqlitePath = QDir(metaDir).filePath(QStringLiteral("catalog.sqlite"));
  QVERIFY2(QFileInfo::exists(sqlitePath), "catalog.sqlite should exist after a writable open");
  const qint64 dbBytes = QFileInfo(sqlitePath).size();

  // (1) 只读连接裸开：不含建表/备份/checkpoint，是「碰一下这个库」的下限。
  qint64 roOpenMs = -1;
  qint64 integrityMs = -1;
  qint64 readAllMs = -1;
  int rows = 0;
  qint64 readTablesMs = -1;
  int tableRows = 0;
  qint64 schemaExecMs = -1;
  int schemaStmts = 0;
  const QString probeName = QStringLiteral("dataperf_probe_%1").arg(++g_catalogSqlConn);
  {
  QSqlDatabase probe =
      QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), probeName);
  probe.setDatabaseName(sqlitePath);
  probe.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
  {
    clock.start();
    const bool opened = probe.open();
    roOpenMs = clock.elapsed();
    QVERIFY2(opened, qPrintable(probe.lastError().text()));
  }

  {
    QSqlQuery q(probe);
    clock.start();
    QVERIFY(q.exec(QStringLiteral("PRAGMA integrity_check")));
    while (q.next())
    {
    }
    integrityMs = clock.elapsed();
  }
  {
    QSqlQuery q(probe);
    clock.start();
    QVERIFY(q.exec(QStringLiteral("SELECT * FROM entities")));
    while (q.next())
      ++rows;
    readAllMs = clock.elapsed();
  }
  // 全表装载（loadTables 的等价物）：稳态 open 要把五张表全读进内存再建索引，
  // 上面只量了 entities 一张，这里补齐。
  {
    QSqlQuery q(probe);
    clock.start();
    for (const char *table : {"entities", "assets", "versions", "entity_asset_links",
                              "catalog_meta"})
    {
      QVERIFY(q.exec(QString::fromLatin1("SELECT * FROM %1").arg(QLatin1String(table))));
      while (q.next())
        ++tableRows;
    }
    readTablesMs = clock.elapsed();
  }

  // 建表脚本（execScript(kSchemaSql)，每次可写 open 都整批跑一遍 CREATE TABLE
  // IF NOT EXISTS / CREATE INDEX IF NOT EXISTS）：在只读连接上跑不了（要写锁），
  // 所以把 sqlite_master 里的建表语句原样拿到一个临时库上重放一次计价。
  {
    QStringList ddl;
    {
      QSqlQuery q(probe);
      QVERIFY(q.exec(QStringLiteral("SELECT sql FROM sqlite_master")));
      while (q.next())
      {
        // sqlite_master 里存的是规范化后的 DDL（不含 IF NOT EXISTS），直接重放
        // 会撞 "table already exists"。这里补回 IF NOT EXISTS——真实 open 跑的
        // 正是带这个前缀的脚本，稳态下每条都是 no-op。
        QString s = q.value(0).toString().trimmed();
        if (s.isEmpty())
          continue;
        if (s.startsWith(QLatin1String("CREATE TABLE ")))
          s.insert(13, QStringLiteral("IF NOT EXISTS "));
        else if (s.startsWith(QLatin1String("CREATE INDEX ")) ||
                 s.startsWith(QLatin1String("CREATE UNIQUE INDEX ")))
          s.insert(s.indexOf(QLatin1String("INDEX ")) + 6, QStringLiteral("IF NOT EXISTS "));
        ddl.append(s);
      }
    }
    // 必须用「真库的副本」而不是空库：稳态下这些 CREATE TABLE IF NOT EXISTS
    // 全是 no-op，在空库上重放量的却是建表本身，会把这项放大几十倍。
    const QString scratch = QDir(metaDir).filePath(QStringLiteral("perf-scratch.sqlite"));
    QFile::remove(scratch);
    QVERIFY2(QFile::copy(sqlitePath, scratch), "cannot stage the schema-replay probe database");
    const QString scratchName = QStringLiteral("dataperf_scratch_%1").arg(++g_catalogSqlConn);
    {
      QSqlDatabase sc = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), scratchName);
      sc.setDatabaseName(scratch);
      QVERIFY2(sc.open(), qPrintable(sc.lastError().text()));
      QString schemaErr;
      clock.start();
      for (const QString &s : ddl)
      {
        QSqlQuery q(sc);
        if (q.exec(s))
          ++schemaStmts;
        else if (schemaErr.isEmpty())
          schemaErr = q.lastError().text();
      }
      schemaExecMs = clock.elapsed();
      if (!schemaErr.isEmpty())
        qInfo("catalog schema replay: %d/%d statements ok, first error: %s", schemaStmts, int(ddl.size()),
              qPrintable(schemaErr));
      sc.close();
    }
    QSqlDatabase::removeDatabase(scratchName);
    QFile::remove(scratch);
    QFile::remove(scratch + QStringLiteral("-wal"));
    QFile::remove(scratch + QStringLiteral("-shm"));
  }
  probe.close();
  }
  QSqlDatabase::removeDatabase(probeName);

  // (2) 可写连接裸开 + wal_checkpoint(TRUNCATE)：稳态 open 每次必跑的那半套。
  qint64 rwOpenMs = -1, checkpointMs = -1;
  const QString rwName = QStringLiteral("dataperf_probe_rw_%1").arg(++g_catalogSqlConn);
  {
    QSqlDatabase rw =
        QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), rwName);
    rw.setDatabaseName(sqlitePath);
    clock.start();
    const bool opened = rw.open();
    rwOpenMs = clock.elapsed();
    QVERIFY2(opened, qPrintable(rw.lastError().text()));
    QSqlQuery q(rw);
    clock.start();
    q.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)"));
    checkpointMs = clock.elapsed();
    rw.close();
  }
  QSqlDatabase::removeDatabase(rwName);

  // (3) 备份轮转：CatalogStore::rotateFiles 每次可写 open 都要 QFile::copy
  //     一整份 primary（外加 .bak/.bak.2 两次改名）。这里量同尺寸文件拷贝的
  //     本机代价，作为这项的下限（真轮转还多两次改名 + 一次重新 attach）。
  qint64 copyMs = -1;
  {
    const QString tmp = sqlitePath + QStringLiteral(".perfcopy");
    QFile::remove(tmp);
    clock.start();
    const bool copied = QFile::copy(sqlitePath, tmp);
    copyMs = clock.elapsed();
    QVERIFY2(copied, "cannot copy the catalog database for the rotation probe");
    QFile::remove(tmp);
  }

  const qint64 accountedMs = roOpenMs + schemaExecMs + integrityMs + readTablesMs + checkpointMs +
                             copyMs;
  qInfo("catalog sqlite open attribution: db=%lldKB open(migration)=%lldms reopen=%lldms "
        "roCatalogOpen=%lldms jsonLegacyOpen=%lldms writeOnlyExtras=%lldms "
        "[roOpen=%lldms rwOpen=%lldms schemaExec=%lldms/%d stmts integrity_check=%lldms "
        "readEntities=%lldms/%d rows readAllTables=%lldms/%d rows wal_checkpoint=%lldms "
        "fullFileCopy=%lldms] accounted=%lldms residual=%lldms",
        static_cast<long long>(dbBytes / 1024), static_cast<long long>(openMs),
        static_cast<long long>(reopenMs), static_cast<long long>(roCatalogMs),
        static_cast<long long>(jsonLegacyMs), static_cast<long long>(reopenMs - roCatalogMs),
        static_cast<long long>(roOpenMs),
        static_cast<long long>(rwOpenMs), static_cast<long long>(schemaExecMs), schemaStmts,
        static_cast<long long>(integrityMs), static_cast<long long>(readAllMs), rows,
        static_cast<long long>(readTablesMs), tableRows, static_cast<long long>(checkpointMs),
        static_cast<long long>(copyMs), static_cast<long long>(accountedMs),
        static_cast<long long>(reopenMs - accountedMs));

  QCOMPARE(rows, 1000);
  // 归因断言（结构关系，不写死毫秒）：
  //  a) 整表读完必须快于稳态 open——open 的大头不在读表本身。读表若退化
  //     （逐行往返 / 掉索引）这个关系会翻转。
  QVERIFY2(readAllMs < reopenMs,
           qPrintable(QStringLiteral("reading every entity row (%1ms) should cost less than a "
                                     "steady-state open (%2ms)")
                          .arg(readAllMs)
                          .arg(reopenMs)));
  //  b) 只读裸开（不带 integrity/checkpoint/备份）必须明显快于稳态 open：
  //     差额就是每次开都跑的那套安全动作。若哪天两者接近，说明这套动作被
  //     悄悄去掉了（或稳态 open 退化成只读口径），那时结论要重写。
  QVERIFY2(roOpenMs * 4 < reopenMs || roOpenMs == 0,
           qPrintable(QStringLiteral("a bare read-only sqlite open (%1ms) should be much cheaper "
                                     "than a steady-state writable open (%2ms)")
                          .arg(roOpenMs)
                          .arg(reopenMs)));
  //  c) 只读口径必须比可写口径便宜（readEpoch→integrity→load，跳过写侧那套）。
  //     两者若走平，说明写侧动作被移除、上面这套归因要重写——用断言把这个
  //     关系钉住，免得结论悄悄过期。
  QVERIFY2(roCatalogMs < reopenMs,
           qPrintable(QStringLiteral("a read-only sqlite open (%1ms) should be cheaper than a "
                                     "writable one (%2ms)")
                          .arg(roCatalogMs)
                          .arg(reopenMs)));
  //  d) 读侧口径不得反过来比 JSON 时代慢出一倍：JSON 时代那份要付 13ms 级解析，
  //     sqlite 只读口径是 integrity_check + 读表，两者量级应当相当。
  QVERIFY2(roCatalogMs <= jsonLegacyMs * 2 + 20,
           qPrintable(QStringLiteral("read-only sqlite open %1ms is pathologically slower than "
                                     "the json-era open %2ms")
                          .arg(roCatalogMs)
                          .arg(jsonLegacyMs)));
  //  e) 迁移那次必然比稳态重开贵（多一遍 JSON 解析 + 全量 INSERT）。
  QVERIFY2(reopenMs < openMs,
           qPrintable(QStringLiteral("steady-state reopen %1ms should be cheaper than the "
                                     "migrating open %2ms")
                          .arg(reopenMs)
                          .arg(openMs)));
  // sanity 上限：只拦挂死，不做性能门。
  QVERIFY2(openMs < paleo::perfbudget::relaxedBudgetMs(5000), qPrintable(QString::number(openMs)));
}


// 方向 79：版本 extra 就地更新通道（锚深后补编辑）契约——就地不 fork
// 版本、#history/#source 审计、清锚、拒收面、journal 重放。
void TestCatalog::updateVersionExtraContract()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));

  CatalogAsset a;
  a.id = QStringLiteral("ast-1");
  a.type = QStringLiteral("image_reference");
  a.displayName = QStringLiteral("A1,1849.35m.JPG");
  QVERIFY(cat.addAsset(a, &err));
  CatalogVersion v;
  v.id = QStringLiteral("ver-1");
  v.assetId = a.id;
  v.stage = QStringLiteral("RAW");
  v.versionNumber = 1; // 就地更新断言「不升版本号」需要显式编号（0=未编号）
  v.managed = false;
  v.path = QStringLiteral("C:/nowhere/a1.jpg");
  v.fileName = a.displayName;
  // 导入侧形态：文件名正则提取的锚 + 来源标注。
  v.extra.insert(QStringLiteral("depthMd"), 1849.35);
  v.extra.insert(QStringLiteral("depthMd#source"), QStringLiteral("filename"));
  QVERIFY(cat.addVersion(v, &err));
  const int revision0 = cat.catalogRevision();

  // 拒收面：未知版本 / 空 key / '#' 保留字。
  QVERIFY(!cat.updateVersionExtra(QStringLiteral("ver-nope"),
                                  QStringLiteral("depthMd"), 1.0, &err));
  QVERIFY(!err.isEmpty());
  err.clear();
  QVERIFY(!cat.updateVersionExtra(QStringLiteral("ver-1"), QString(), 1.0, &err));
  QVERIFY(!cat.updateVersionExtra(QStringLiteral("ver-1"),
                                  QStringLiteral("depthMd#history"), 1.0, &err));
  QCOMPARE(cat.catalogRevision(), revision0); // 拒收不落盘不涨 revision

  // 就地修正：versionNumber/path 不动（不 fork 版本）；来源翻 manual；
  // 改前值进 #history（had=true——此前有文件名锚）。
  QVERIFY(cat.updateVersionExtra(QStringLiteral("ver-1"),
                                 QStringLiteral("depthMd"), 1851.0, &err));
  {
    const CatalogVersion got = cat.versionById(QStringLiteral("ver-1"));
    QCOMPARE(got.extra.value(QStringLiteral("depthMd")).toDouble(), 1851.0);
    QCOMPARE(got.extra.value(QStringLiteral("depthMd#source")).toString(),
             QStringLiteral("manual"));
    QCOMPARE(got.versionNumber, 1); // 就地更新不升版本号
    QCOMPARE(got.path, QStringLiteral("C:/nowhere/a1.jpg"));
    const QVariantList hist =
        got.extra.value(QStringLiteral("depthMd#history")).toList();
    QCOMPARE(hist.size(), 1);
    QCOMPARE(hist.at(0).toMap().value(QStringLiteral("v")).toDouble(), 1849.35);
    QCOMPARE(hist.at(0).toMap().value(QStringLiteral("had")).toBool(), true);
  }
  QVERIFY(cat.catalogRevision() > revision0);

  // 无变化不空涨 revision（与 markDownstreamStale 同口径）。
  const int revision1 = cat.catalogRevision();
  QVERIFY(cat.updateVersionExtra(QStringLiteral("ver-1"),
                                 QStringLiteral("depthMd"), 1851.0, &err));
  QCOMPARE(cat.catalogRevision(), revision1);

  // 清锚：无效 QVariant = 删键；#source 一并清；#history 保留（审计面）。
  QVERIFY(cat.updateVersionExtra(QStringLiteral("ver-1"),
                                 QStringLiteral("depthMd"), {}, &err));
  {
    const CatalogVersion got = cat.versionById(QStringLiteral("ver-1"));
    QVERIFY(!got.extra.contains(QStringLiteral("depthMd")));
    QVERIFY(!got.extra.contains(QStringLiteral("depthMd#source")));
    QCOMPARE(got.extra.value(QStringLiteral("depthMd#history")).toList().size(),
             2);
  }

  // 补锚（此前无键）：history 记 had=false 且不带 v。
  CatalogAsset a2;
  a2.id = QStringLiteral("ast-2");
  a2.type = QStringLiteral("image_reference");
  a2.displayName = QStringLiteral("A31868.62粒间孔.JPG");
  QVERIFY(cat.addAsset(a2, &err));
  CatalogVersion v2;
  v2.id = QStringLiteral("ver-2");
  v2.assetId = a2.id;
  v2.stage = QStringLiteral("RAW");
  v2.managed = false;
  v2.path = QStringLiteral("C:/nowhere/a2.jpg");
  v2.fileName = a2.displayName;
  QVERIFY(cat.addVersion(v2, &err));
  QVERIFY(cat.updateVersionExtra(QStringLiteral("ver-2"),
                                 QStringLiteral("depthMd"), 31868.62, &err));
  {
    const QVariantList hist = cat.versionById(QStringLiteral("ver-2"))
                                  .extra.value(QStringLiteral("depthMd#history"))
                                  .toList();
    QCOMPARE(hist.size(), 1);
    QCOMPARE(hist.at(0).toMap().value(QStringLiteral("had")).toBool(), false);
    QVERIFY(!hist.at(0).toMap().contains(QStringLiteral("v")));
  }

  // FIFO 封顶：10 次改值 → history ≤8 条，尾条是最新改前值。
  for (int i = 0; i < 10; ++i)
    QVERIFY(cat.updateVersionExtra(QStringLiteral("ver-2"),
                                   QStringLiteral("depthMd"), 40000.0 + i, &err));
  {
    const QVariantList hist = cat.versionById(QStringLiteral("ver-2"))
                                  .extra.value(QStringLiteral("depthMd#history"))
                                  .toList();
    QCOMPARE(hist.size(), 8);
    QCOMPARE(hist.last().toMap().value(QStringLiteral("v")).toDouble(), 40008.0);
  }

  // round-trip：重开 catalog（sqlite 主库），extra 全量还原。
  const int revBefore = cat.catalogRevision();
  QVERIFY(cat.open(dir.path(), &err));
  {
    const CatalogVersion got = cat.versionById(QStringLiteral("ver-1"));
    QVERIFY(!got.extra.contains(QStringLiteral("depthMd"))); // 清锚后保持清锚
    QCOMPARE(got.extra.value(QStringLiteral("depthMd#history")).toList().size(), 2);
    const CatalogVersion got2 = cat.versionById(QStringLiteral("ver-2"));
    QCOMPARE(got2.extra.value(QStringLiteral("depthMd")).toDouble(), 40009.0);
    QCOMPARE(got2.extra.value(QStringLiteral("depthMd#source")).toString(),
             QStringLiteral("manual"));
  }
  QCOMPARE(cat.catalogRevision(), revBefore); // 重开不涨

  // journal 重放：staging 副本上的锚深编辑经 applyJournal 落到 owner，
  // 值序确定（时间戳取重放时刻——审计语义不变）。
  {
    auto staging = cat.createStagingCopy(dir.filePath(QStringLiteral("overlay")));
    QVERIFY(staging->updateVersionExtra(QStringLiteral("ver-2"),
                                        QStringLiteral("depthMd"), 41000.0, &err));
    const auto ops = staging->journal();
    QCOMPARE(ops.size(), 1);
    QCOMPARE(ops.at(0).kind, CatalogOp::Kind::UpdateVersionExtra);
    QVERIFY(cat.applyJournal(ops, &err));
    const CatalogVersion got = cat.versionById(QStringLiteral("ver-2"));
    QCOMPARE(got.extra.value(QStringLiteral("depthMd")).toDouble(), 41000.0);
    QCOMPARE(got.extra.value(QStringLiteral("depthMd#source")).toString(),
             QStringLiteral("manual"));
    const QVariantList hist =
        got.extra.value(QStringLiteral("depthMd#history")).toList();
    QCOMPARE(hist.size(), 8); // FIFO 封顶保持
    QCOMPARE(hist.last().toMap().value(QStringLiteral("v")).toDouble(), 40009.0);
  }
}

// B2（方向 01）：活动批次内的删除面不得跨工程泄漏——批次挂起期间重开
// 工程，残留 removed 集会在下一次 save 把陈旧 DELETE 打到新工程的库
//（ast-N/ver-N 跨工程高概率撞号，静默删行 + 链接整表重写）。
void TestCatalog::openResetsPendingRemovalFaces()
{
  const auto populate = [](const QString &dir) {
    DataCatalog cat;
    QString err;
    QVERIFY2(cat.open(dir, &err), qPrintable(err));
    CatalogAsset a;
    a.id = QStringLiteral("ast-1"); // 两个工程同号异资产——撞号即被误删
    a.type = QStringLiteral("well_log");
    a.format = QStringLiteral("las");
    a.displayName = QStringLiteral("same-id.las");
    QVERIFY2(cat.addAsset(a, &err), qPrintable(err));
    CatalogVersion v;
    v.id = QStringLiteral("ver-1");
    v.assetId = a.id;
    v.stage = QStringLiteral("RAW");
    v.versionNumber = 1;
    v.managed = true;
    v.path = QStringLiteral("artifacts/raw/ast-1/ver-1/same-id.las");
    v.fileName = QStringLiteral("same-id.las");
    QVERIFY2(cat.addVersion(v, &err), qPrintable(err));
  };

  QTemporaryDir dirA, dirB;
  QVERIFY(dirA.isValid());
  QVERIFY(dirB.isValid());
  populate(dirA.path());
  populate(dirB.path());

  DataCatalog cat;
  QVERIFY2(cat.open(dirA.path()), "open A");
  {
    // 批次挂起中删除 A 的 ast-1，随后不等结算直接切工程（open 归零批次、
    // 丢弃快照——删除集必须一并解除武装）。
    DataCatalog::BatchSave batch(&cat);
    QString err;
    QVERIFY2(cat.removeAsset(QStringLiteral("ast-1"), &err), qPrintable(err));
    QVERIFY2(cat.open(dirB.path()), "open B mid-batch");
  }
  // B 上的任意变更触发一次落盘。
  CatalogEntity w;
  w.id = QStringLiteral("well-B1");
  w.entityType = QStringLiteral("well");
  w.name = QStringLiteral("B1");
  QString werr;
  QVERIFY2(cat.addEntity(w, &werr), qPrintable(werr));

  // 重开 B：ast-1 必须完好（旧行为：被陈旧 DELETE 干掉）。
  DataCatalog reread;
  QString oerr;
  QVERIFY2(reread.open(dirB.path(), &oerr), qPrintable(oerr));
  QVERIFY2(!reread.assetById(QStringLiteral("ast-1")).id.isEmpty(),
           "B 的同号资产被 A 工程的陈旧删除面误删");
  QVERIFY(reread.hasEntity(QStringLiteral("well-B1")));
  QCOMPARE(reread.assets().size(), 1);
  QCOMPARE(reread.versionsForAsset(QStringLiteral("ast-1")).size(), 1);
}

void TestCatalog::mapExtraNoopDoesNotBumpMutationSeq()
{
  // C-5（full-audit-20261021）：map 重载与单键重载同口径的「真 no-op」短路
  // ——同值重写不动 catalog（不 ++mutationSeq、不 save）。此前查询路径反复
  // 回写同一 patch 每次都落盘（连井剖面岩性装配是直接放大器：刷新即抬
  // 发布闸门、刷 catalog.changed）。
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
  CatalogAsset a;
  a.id = QStringLiteral("ast-1");
  a.type = QStringLiteral("well_log");
  QVERIFY(cat.addAsset(a, &err));
  CatalogVersion v;
  v.id = QStringLiteral("ver-1");
  v.assetId = a.id;
  v.stage = QStringLiteral("RAW");
  v.versionNumber = 1;
  v.managed = false;
  v.path = QStringLiteral("C:/nowhere/a.las");
  v.extra.insert(QStringLiteral("cuttingsNote"), QStringLiteral("落选"));
  QVERIFY(cat.addVersion(v, &err));
  const quint64 seq0 = cat.mutationSeq();
  const int rev0 = cat.catalogRevision();

  QVariantMap same;
  same.insert(QStringLiteral("cuttingsNote"), QStringLiteral("落选"));
  QVERIFY(cat.updateVersionExtra(QStringLiteral("ver-1"), same, &err));
  QCOMPARE(cat.mutationSeq(), seq0); // 同值：零写副作用
  QCOMPARE(cat.catalogRevision(), rev0);

  QVariantMap changed;
  changed.insert(QStringLiteral("cuttingsNote"), QStringLiteral("主打"));
  QVERIFY(cat.updateVersionExtra(QStringLiteral("ver-1"), changed, &err));
  QVERIFY(cat.mutationSeq() != seq0); // 真变更：如实入账
  QCOMPARE(cat.versionById(QStringLiteral("ver-1"))
               .extra.value(QStringLiteral("cuttingsNote")).toString(),
           QStringLiteral("主打"));
}

// 数据对象重命名（方向：数据资产自定义名称）：renameAsset 就地更新
// assets.displayName——立即可读、重开持久化；物理文件名（CatalogVersion::fileName）
// 不动。同名调用是无操作成功（不落盘不涨 revision，removeStaleVersions 同口径）；
// 纯空白名与未知 id 拒绝。
void TestCatalog::renameAssetPersists()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  QString assetId;
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    CatalogAsset a;
    a.id = cat.nextAssetId();
    assetId = a.id;
    a.type = QStringLiteral("well_log");
    a.format = QStringLiteral("las");
    a.displayName = QStringLiteral("A1_log.las");
    QVERIFY(cat.addAsset(a));
    CatalogVersion v;
    v.id = cat.nextVersionId();
    v.assetId = a.id;
    v.stage = QStringLiteral("RAW");
    v.fileName = QStringLiteral("A1_log.las");
    QVERIFY(cat.addVersion(v));
    // 重命名成功并立即可读
    QVERIFY(cat.renameAsset(a.id, QStringLiteral("A1 主测井")));
    QCOMPARE(cat.assetById(a.id).displayName, QStringLiteral("A1 主测井"));
    // 版本物理文件名不随显示名改动
    QCOMPARE(cat.currentVersion(a.id).fileName, QStringLiteral("A1_log.las"));
    // 同名调用 = 无操作成功（不涨 revision）
    const int rev = cat.catalogRevision();
    QVERIFY(cat.renameAsset(a.id, QStringLiteral("A1 主测井")));
    QCOMPARE(cat.catalogRevision(), rev);
    // 空名/纯空白拒绝
    QVERIFY(!cat.renameAsset(a.id, QStringLiteral("   ")));
    // 未知 id 拒绝
    QVERIFY(!cat.renameAsset(QStringLiteral("ast-9999"), QStringLiteral("x")));
    // staging 副本拒绝（journal 无 rename op，removeAsset 同一先例）
    auto staging = cat.createStagingCopy(dir.filePath(QStringLiteral("overlay")));
    QVERIFY(staging);
    QVERIFY(!staging->renameAsset(a.id, QStringLiteral("z")));
  }
  // 重开工程持久化（既有销毁-重开模式）
  DataCatalog cat2;
  QVERIFY(cat2.open(dir.path()));
  QCOMPARE(cat2.assetById(assetId).displayName, QStringLiteral("A1 主测井"));
}

void TestCatalog::resultWriteChainSuccessPath()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));

  CatalogEntity well;
  well.id = QStringLiteral("well-1");
  well.entityType = QStringLiteral("well");
  well.name = QStringLiteral("W1");
  const auto addedEntity = cat.addEntityResult(well);
  QVERIFY2(addedEntity, qPrintable(addedEntity.message()));

  well.name = QStringLiteral("W1-renamed");
  const auto updatedEntity = cat.updateEntityResult(well);
  QVERIFY2(updatedEntity, qPrintable(updatedEntity.message()));
  QCOMPARE(cat.entityById(well.id).name, QStringLiteral("W1-renamed"));

  CatalogAsset asset;
  asset.id = QStringLiteral("ast-1");
  asset.type = QStringLiteral("well_log");
  asset.format = QStringLiteral("las");
  asset.displayName = QStringLiteral("W1.las");
  const auto addedAsset = cat.addAssetResult(asset);
  QVERIFY2(addedAsset, qPrintable(addedAsset.message()));

  const auto renamed = cat.renameAssetResult(asset.id, QStringLiteral("W1 主测井"));
  QVERIFY2(renamed, qPrintable(renamed.message()));
  QCOMPARE(cat.assetById(asset.id).displayName, QStringLiteral("W1 主测井"));

  CatalogVersion version;
  version.id = QStringLiteral("ver-1");
  version.assetId = asset.id;
  version.stage = QStringLiteral("RAW");
  version.versionNumber = 1;
  version.managed = false;
  version.path = QStringLiteral("C:/nowhere/W1.las");
  version.fileName = QStringLiteral("W1.las");
  const auto addedVersion = cat.addVersionResult(version);
  QVERIFY2(addedVersion, qPrintable(addedVersion.message()));

  EntityAssetLink link;
  link.entityType = QStringLiteral("well");
  link.entityId = well.id;
  link.assetId = asset.id;
  link.role = QStringLiteral("well_log");
  link.isPrimary = true;
  link.unresolved = false;
  const auto addedLink = cat.addLinkResult(link);
  QVERIFY2(addedLink, qPrintable(addedLink.message()));
  QCOMPARE(cat.links().size(), 1);

  link.ordinal = 7;
  const auto updatedLink = cat.updateLinkResult(0, link);
  QVERIFY2(updatedLink, qPrintable(updatedLink.message()));
  QCOMPARE(cat.links().at(0).ordinal, 7);

  const auto depthWritten = cat.updateVersionExtraResult(
      version.id, QStringLiteral("depthMd"), 1500.0);
  QVERIFY2(depthWritten, qPrintable(depthWritten.message()));
  QCOMPARE(cat.versionById(version.id).extra.value(QStringLiteral("depthMd")).toDouble(),
           1500.0);

  const auto mapWritten = cat.updateVersionExtraResult(
      version.id, QVariantMap{{QStringLiteral("cuttingsNote"), QStringLiteral("主打")}});
  QVERIFY2(mapWritten, qPrintable(mapWritten.message()));
  QCOMPARE(cat.versionById(version.id).extra.value(QStringLiteral("cuttingsNote")).toString(),
           QStringLiteral("主打"));

  const auto assetExtraWritten = cat.updateAssetExtraResult(
      asset.id, QVariantMap{{QStringLiteral("assetNote"), QStringLiteral("已核")}});
  QVERIFY2(assetExtraWritten, qPrintable(assetExtraWritten.message()));
  QCOMPARE(cat.currentVersion(asset.id).extra.value(QStringLiteral("assetNote")).toString(),
           QStringLiteral("已核"));
}

void TestCatalog::resultWriteChainFailureCodesAndContext()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));

  CatalogEntity well;
  well.id = QStringLiteral("well-1");
  well.entityType = QStringLiteral("well");
  well.name = QStringLiteral("W1");
  QVERIFY(cat.addEntityResult(well));
  CatalogAsset asset;
  asset.id = QStringLiteral("ast-1");
  asset.type = QStringLiteral("well_log");
  asset.displayName = QStringLiteral("W1.las");
  QVERIFY(cat.addAssetResult(asset));
  CatalogVersion version;
  version.id = QStringLiteral("ver-1");
  version.assetId = asset.id;
  version.stage = QStringLiteral("RAW");
  version.versionNumber = 1;
  version.managed = false;
  version.path = QStringLiteral("C:/nowhere/W1.las");
  QVERIFY(cat.addVersionResult(version));
  EntityAssetLink link;
  link.entityType = QStringLiteral("well");
  link.entityId = well.id;
  link.assetId = asset.id;
  link.role = QStringLiteral("well_log");
  link.isPrimary = true;
  QVERIFY(cat.addLinkResult(link));

  const auto duplicateEntity = cat.addEntityResult(well);
  QVERIFY(!duplicateEntity);
  QCOMPARE(duplicateEntity.code(), QStringLiteral("catalog_conflict"));
  QCOMPARE(duplicateEntity.context().value("operation").toString(), QStringLiteral("addEntity"));
  QCOMPARE(duplicateEntity.context().value("entityId").toString(), well.id);
  QString legacyError;
  QVERIFY(!cat.addEntity(well, &legacyError));
  QCOMPARE(legacyError, duplicateEntity.message()); // 旧 shim：message/bool 保真

  CatalogEntity missing = well;
  missing.id = QStringLiteral("well-missing");
  const auto unknownEntity = cat.updateEntityResult(missing);
  QVERIFY(!unknownEntity);
  QCOMPARE(unknownEntity.code(), QStringLiteral("catalog_not_found"));
  QCOMPARE(unknownEntity.context().value("entityId").toString(), missing.id);

  CatalogEntity wrongEntityType = well;
  wrongEntityType.entityType = QStringLiteral("seismic_survey");
  const auto entityTypeConflict = cat.updateEntityResult(wrongEntityType);
  QVERIFY(!entityTypeConflict);
  QCOMPARE(entityTypeConflict.code(), QStringLiteral("catalog_conflict"));
  QCOMPARE(entityTypeConflict.context().value("entityType").toString(), QStringLiteral("seismic_survey"));
  QCOMPARE(entityTypeConflict.context().value("entityId").toString(), well.id);

  const auto duplicateAsset = cat.addAssetResult(asset);
  QVERIFY(!duplicateAsset);
  QCOMPARE(duplicateAsset.code(), QStringLiteral("catalog_conflict"));
  legacyError.clear();
  QVERIFY(!cat.addAsset(asset, &legacyError));
  QCOMPARE(legacyError, duplicateAsset.message());

  const auto duplicateVersionId = cat.addVersionResult(version);
  QVERIFY(!duplicateVersionId);
  QCOMPARE(duplicateVersionId.code(), QStringLiteral("catalog_conflict"));
  QCOMPARE(duplicateVersionId.context().value("versionId").toString(), version.id);
  QCOMPARE(duplicateVersionId.context().value("assetId").toString(), version.assetId);

  CatalogVersion orphan = version;
  orphan.id = QStringLiteral("ver-orphan");
  orphan.assetId = QStringLiteral("ast-missing");
  const auto unknownAsset = cat.addVersionResult(orphan);
  QVERIFY(!unknownAsset);
  QCOMPARE(unknownAsset.code(), QStringLiteral("catalog_not_found"));
  QCOMPARE(unknownAsset.context().value("assetId").toString(), orphan.assetId);

  CatalogVersion badPath = version;
  badPath.id = QStringLiteral("ver-bad-path");
  badPath.versionNumber = 2;
  badPath.fileName = QStringLiteral("../bad.las");
  const auto unsafePath = cat.addVersionResult(badPath);
  QVERIFY(!unsafePath);
  QCOMPARE(unsafePath.code(), QStringLiteral("catalog_invalid_argument"));
  QCOMPARE(unsafePath.context().value("fileName").toString(), badPath.fileName);

  const auto unknownVersion = cat.updateVersionExtraResult(
      QStringLiteral("ver-missing"), QStringLiteral("depthMd"), 1500.0);
  QVERIFY(!unknownVersion);
  QCOMPARE(unknownVersion.code(), QStringLiteral("catalog_not_found"));
  QCOMPARE(unknownVersion.context().value("versionId").toString(), QStringLiteral("ver-missing"));
  QCOMPARE(unknownVersion.context().value("key").toString(), QStringLiteral("depthMd"));
  legacyError.clear();
  QVERIFY(!cat.updateVersionExtra(QStringLiteral("ver-missing"), QStringLiteral("depthMd"),
                                  1500.0, &legacyError));
  QCOMPARE(legacyError, unknownVersion.message());

  const auto emptyVersionId = cat.updateVersionExtraResult(
      QString(), QStringLiteral("depthMd"), 1500.0);
  QVERIFY(!emptyVersionId);
  QCOMPARE(emptyVersionId.code(), QStringLiteral("catalog_invalid_argument"));
  QCOMPARE(emptyVersionId.context().value("versionId").toString(), QString());

  const auto invalidKey = cat.updateVersionExtraResult(
      version.id, QStringLiteral("depthMd#source"), QStringLiteral("manual"));
  QVERIFY(!invalidKey);
  QCOMPARE(invalidKey.code(), QStringLiteral("catalog_invalid_argument"));
  QCOMPARE(invalidKey.context().value("key").toString(), QStringLiteral("depthMd#source"));

  const auto frozen = cat.updateVersionExtraResult(
      version.id, QStringLiteral("evidence"), QVariantMap{{QStringLiteral("x"), 1}});
  QVERIFY(!frozen);
  QCOMPARE(frozen.code(), QStringLiteral("catalog_conflict"));
  QCOMPARE(frozen.context().value("key").toString(), QStringLiteral("evidence"));

  const auto invalidMapKey = cat.updateVersionExtraResult(
      version.id, QVariantMap{{QStringLiteral("bad#key"), 1}});
  QVERIFY(!invalidMapKey);
  QCOMPARE(invalidMapKey.code(), QStringLiteral("catalog_invalid_argument"));
  QCOMPARE(invalidMapKey.context().value("operation").toString(), QStringLiteral("updateVersionExtra"));
  QCOMPARE(invalidMapKey.context().value("key").toString(), QStringLiteral("bad#key"));

  const auto noCurrentVersion = cat.updateAssetExtraResult(
      QStringLiteral("ast-missing"), QVariantMap{{QStringLiteral("x"), 1}});
  QVERIFY(!noCurrentVersion);
  QCOMPARE(noCurrentVersion.code(), QStringLiteral("catalog_not_found"));
  QCOMPARE(noCurrentVersion.context().value("assetId").toString(), QStringLiteral("ast-missing"));

  const auto nestedInvalidKey = cat.updateAssetExtraResult(
      asset.id, QVariantMap{{QStringLiteral("bad#key"), 1}});
  QVERIFY(!nestedInvalidKey);
  QCOMPARE(nestedInvalidKey.code(), QStringLiteral("catalog_invalid_argument"));
  QCOMPARE(nestedInvalidKey.context().value("operation").toString(), QStringLiteral("updateAssetExtra"));
  QCOMPARE(nestedInvalidKey.context().value("assetId").toString(), asset.id);
  QCOMPARE(nestedInvalidKey.context().value("versionId").toString(), version.id);
  QCOMPARE(nestedInvalidKey.context().value("key").toString(), QStringLiteral("bad#key"));

  const auto emptyName = cat.renameAssetResult(asset.id, QStringLiteral("  "));
  QVERIFY(!emptyName);
  QCOMPARE(emptyName.code(), QStringLiteral("catalog_invalid_argument"));
  const auto missingAssetRename = cat.renameAssetResult(
      QStringLiteral("ast-missing"), QStringLiteral("x"));
  QVERIFY(!missingAssetRename);
  QCOMPARE(missingAssetRename.code(), QStringLiteral("catalog_not_found"));
  const auto emptyAssetRename = cat.renameAssetResult(QString(), QStringLiteral("x"));
  QVERIFY(!emptyAssetRename);
  QCOMPARE(emptyAssetRename.code(), QStringLiteral("catalog_invalid_argument"));

  auto staging = cat.createStagingCopy(dir.filePath(QStringLiteral("overlay")));
  QVERIFY(staging);
  const auto stagingRename = staging->renameAssetResult(asset.id, QStringLiteral("x"));
  QVERIFY(!stagingRename);
  QCOMPARE(stagingRename.code(), QStringLiteral("catalog_unsupported"));

  EntityAssetLink badLink = link;
  badLink.assetId.clear();
  const auto invalidLink = cat.addLinkResult(badLink);
  QVERIFY(!invalidLink);
  QCOMPARE(invalidLink.code(), QStringLiteral("catalog_invalid_argument"));
  QCOMPARE(invalidLink.context().value("operation").toString(), QStringLiteral("addLink"));

  const auto badIndex = cat.updateLinkResult(99, link);
  QVERIFY(!badIndex);
  QCOMPARE(badIndex.code(), QStringLiteral("catalog_invalid_argument"));
  QCOMPARE(badIndex.context().value("index").toInt(), 99);

  EntityAssetLink rowChanged = link;
  rowChanged.assetId = QStringLiteral("ast-other");
  const auto rowConflict = cat.updateLinkResult(0, rowChanged);
  QVERIFY(!rowConflict);
  QCOMPARE(rowConflict.code(), QStringLiteral("catalog_conflict"));

  EntityAssetLink emptyEntity = link;
  emptyEntity.entityId.clear();
  const auto emptyEntityUpdate = cat.updateLinkResult(0, emptyEntity);
  QVERIFY(!emptyEntityUpdate);
  QCOMPARE(emptyEntityUpdate.code(), QStringLiteral("catalog_invalid_argument"));

  EntityAssetLink wrongType = link;
  wrongType.entityType = QStringLiteral("seismic_survey");
  const auto typeConflict = cat.updateLinkResult(0, wrongType);
  QVERIFY(!typeConflict);
  QCOMPARE(typeConflict.code(), QStringLiteral("catalog_conflict"));

  DataCatalog closed;
  const auto notOpen = closed.addEntityResult(well);
  QVERIFY(!notOpen);
  QCOMPARE(notOpen.code(), QStringLiteral("catalog_not_open"));

  // 锁降级只读是写前拒写态，不伪装成 commit 失败：宽码仍是
  // catalog_write_rejected，恢复策略事实在 context.rejection。
  cat.setLockedReadOnly(true);
  // 旧 API 的校验优先级不变：输入/状态冲突先于 save 点只读拒绝返回。
  const auto conflictWhileLocked = cat.addEntityResult(well);
  QVERIFY(!conflictWhileLocked);
  QCOMPARE(conflictWhileLocked.code(), QStringLiteral("catalog_conflict"));
  const auto lockedReadOnly = cat.updateVersionExtraResult(
      version.id, QStringLiteral("depthMd"), 1500.0);
  QVERIFY(!lockedReadOnly);
  QCOMPARE(lockedReadOnly.code(), QStringLiteral("catalog_write_rejected"));
  QCOMPARE(lockedReadOnly.context().value("rejection").toString(),
           QStringLiteral("locked_read_only"));
  QVERIFY(!cat.versionById(version.id).extra.contains(QStringLiteral("depthMd")));

  const auto nestedLocked = cat.updateAssetExtraResult(
      asset.id, QVariantMap{{QStringLiteral("depthMd"), 1600.0}});
  QVERIFY(!nestedLocked);
  QCOMPARE(nestedLocked.code(), QStringLiteral("catalog_write_rejected"));
  QCOMPARE(nestedLocked.context().value("rejection").toString(), QStringLiteral("locked_read_only"));
  QCOMPARE(nestedLocked.context().value("operation").toString(), QStringLiteral("updateAssetExtra"));
  QCOMPARE(nestedLocked.context().value("assetId").toString(), asset.id);
  QCOMPARE(nestedLocked.context().value("versionId").toString(), version.id);
  cat.setLockedReadOnly(false);

  // 真 save/commit 失败注入：第二连接 BEGIN IMMEDIATE 占住 SQLite 写锁，
  // catalog 提交撞 SQLITE_BUSY。校验已经通过，失败必须归入
  // catalog_save_failed，且内存回滚（不得把 depthMd 留在版本上）。
  QString saveCode, saveOperation, saveMessage;
  bool saveSucceeded = false;
  QVERIFY(withCatalogSqlite(cat.sqliteCatalogPath(), [&](QSqlDatabase &db) {
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("BEGIN IMMEDIATE")))
      return false;
    const auto saveFailed = cat.updateVersionExtraResult(
        version.id, QStringLiteral("depthMd"), 1500.0);
    saveSucceeded = saveFailed.hasValue();
    saveCode = saveFailed.code();
    saveOperation = saveFailed.context().value("operation").toString();
    saveMessage = saveFailed.message();
    q.exec(QStringLiteral("ROLLBACK"));
    return true;
  }));
  QVERIFY(!saveSucceeded);
  QCOMPARE(saveCode, QStringLiteral("catalog_save_failed"));
  QCOMPARE(saveOperation, QStringLiteral("updateVersionExtra"));
  QVERIFY(!saveMessage.isEmpty());
  QVERIFY(!cat.versionById(version.id).extra.contains(QStringLiteral("depthMd")));
}

void TestCatalog::resultWriteRejectionHasStructuredContext()
{
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  DataCatalog live;
  QString err;
  QVERIFY2(live.open(tmp.path(), &err), qPrintable(err));
  CatalogEntity well;
  well.id = QStringLiteral("well-x");
  well.entityType = QStringLiteral("well");
  well.name = QStringLiteral("WX");

  DataCatalog::resetThreadViolationCount();
  QString code, operation, rejection, message;
  std::thread worker([&] {
    const auto result = live.addEntityResult(well);
    code = result.code();
    operation = result.context().value("operation").toString();
    rejection = result.context().value("rejection").toString();
    message = result.message();
  });
  worker.join();

  QCOMPARE(code, QStringLiteral("catalog_write_rejected"));
  QCOMPARE(operation, QStringLiteral("addEntity"));
  QCOMPARE(rejection, QStringLiteral("off_owner_thread"));
  QVERIFY(!message.isEmpty());
  QCOMPARE(DataCatalog::threadViolationCount(), 1);
  QVERIFY(!live.hasEntity(well.id));

  {
    auto lease = CatalogPurgeLease::acquire(live.catalogPath());
    QVERIFY(lease);
    const auto purgeRejected = live.addEntityResult(well);
    QVERIFY(!purgeRejected);
    QCOMPARE(purgeRejected.code(), QStringLiteral("catalog_write_rejected"));
    QCOMPARE(purgeRejected.context().value("operation").toString(), QStringLiteral("addEntity"));
    QCOMPARE(purgeRejected.context().value("rejection").toString(),
             QStringLiteral("purge_in_progress"));
    QVERIFY(!purgeRejected.message().isEmpty());
  }
  QVERIFY(!live.hasEntity(well.id));
  DataCatalog::resetThreadViolationCount();
}

void TestCatalog::resultDeleteChainSuccessPath()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));

  CatalogEntity well;
  well.id = QStringLiteral("well-del");
  well.entityType = QStringLiteral("well");
  well.name = QStringLiteral("WD");
  QVERIFY(cat.addEntityResult(well));

  const QStringList assetIds{
      QStringLiteral("ast-del-1"), QStringLiteral("ast-del-2"), QStringLiteral("ast-del-3")};
  for (const QString &assetId : assetIds)
  {
    const auto asset = deleteChainAsset(assetId);
    QVERIFY(cat.addAssetResult(asset));
    const auto version = deleteChainVersion(
        QStringLiteral("ver-%1").arg(assetId), assetId, QStringLiteral("RAW"));
    QVERIFY(cat.addVersionResult(version));
    EntityAssetLink link;
    link.entityType = QStringLiteral("well");
    link.entityId = well.id;
    link.assetId = assetId;
    link.role = QStringLiteral("well_log");
    link.unresolved = false;
    QVERIFY(cat.addLinkResult(link));
  }

  const int revisionBeforeNoop = cat.catalogRevision();
  const auto emptyRemoval = cat.removeAssetsResult({});
  QVERIFY2(emptyRemoval, qPrintable(emptyRemoval.message()));
  QCOMPARE(cat.catalogRevision(), revisionBeforeNoop);

  const auto removedOne = cat.removeAssetResult(assetIds.at(0));
  QVERIFY2(removedOne, qPrintable(removedOne.message()));
  QVERIFY(cat.assetById(assetIds.at(0)).id.isEmpty());
  QVERIFY(cat.versionsForAsset(assetIds.at(0)).isEmpty());
  QVERIFY(cat.linksForAsset(assetIds.at(0)).isEmpty());

  const auto removedBulk = cat.removeAssetsResult(assetIds.mid(1));
  QVERIFY2(removedBulk, qPrintable(removedBulk.message()));
  for (const QString &assetId : assetIds.mid(1))
  {
    QVERIFY(cat.assetById(assetId).id.isEmpty());
    QVERIFY(cat.versionsForAsset(assetId).isEmpty());
    QVERIFY(cat.linksForAsset(assetId).isEmpty());
  }
  QVERIFY(cat.hasEntity(well.id)); // 删除资产不删除实体行

  const auto staleAsset = deleteChainAsset(QStringLiteral("ast-stale-parent"));
  QVERIFY(cat.addAssetResult(staleAsset));
  auto staleParent = deleteChainVersion(QStringLiteral("ver-stale-parent"),
                                        staleAsset.id, QStringLiteral("DERIVED"));
  staleParent.extra.insert(QStringLiteral("stale"), true);
  QVERIFY(cat.addVersionResult(staleParent));
  const auto childAsset = deleteChainAsset(QStringLiteral("ast-stale-child"));
  QVERIFY(cat.addAssetResult(childAsset));
  auto staleChild = deleteChainVersion(QStringLiteral("ver-stale-child"),
                                       childAsset.id, QStringLiteral("DERIVED"));
  staleChild.parentVersionIds = {staleParent.id};
  staleChild.extra.insert(QStringLiteral("stale"), true);
  QVERIFY(cat.addVersionResult(staleChild));

  const auto removedStale = cat.removeStaleVersionsResult({staleParent.id, staleChild.id});
  QVERIFY2(removedStale, qPrintable(removedStale.message()));
  QVERIFY(cat.versionById(staleParent.id).id.isEmpty());
  QVERIFY(cat.versionById(staleChild.id).id.isEmpty());
  QCOMPARE(cat.assetById(staleAsset.id).id, staleAsset.id);
  QCOMPARE(cat.assetById(childAsset.id).id, childAsset.id);
}

void TestCatalog::resultDeleteChainFailureCodesAndContext()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));

  const auto baseAsset = deleteChainAsset(QStringLiteral("ast-base"));
  QVERIFY(cat.addAssetResult(baseAsset));
  const auto baseVersion = deleteChainVersion(QStringLiteral("ver-base"),
                                              baseAsset.id, QStringLiteral("RAW"));
  QVERIFY(cat.addVersionResult(baseVersion));

  const auto missingAsset = cat.removeAssetResult(QStringLiteral("ast-missing"));
  QVERIFY(!missingAsset);
  QCOMPARE(missingAsset.code(), QStringLiteral("catalog_not_found"));
  QCOMPARE(missingAsset.context().value("operation").toString(), QStringLiteral("removeAsset"));
  QCOMPARE(missingAsset.context().value("assetId").toString(), QStringLiteral("ast-missing"));
  QVERIFY(!missingAsset.context().contains(QStringLiteral("assetIds")));
  QString legacyError;
  QVERIFY(!cat.removeAsset(QStringLiteral("ast-missing"), &legacyError));
  QCOMPARE(legacyError, missingAsset.message());

  const auto emptyAssetId = cat.removeAssetsResult({QString()});
  QVERIFY(!emptyAssetId);
  QCOMPARE(emptyAssetId.code(), QStringLiteral("catalog_invalid_argument"));
  QCOMPARE(emptyAssetId.context().value("operation").toString(), QStringLiteral("removeAssets"));
  QCOMPARE(emptyAssetId.context().value("assetId").toString(), QString());

  auto staging = cat.createStagingCopy(dir.filePath(QStringLiteral("overlay-delete")));
  QVERIFY(staging);
  const auto stagingRemove = staging->removeAssetsResult({baseAsset.id});
  QVERIFY(!stagingRemove);
  QCOMPARE(stagingRemove.code(), QStringLiteral("catalog_unsupported"));
  QCOMPARE(stagingRemove.context().value("operation").toString(), QStringLiteral("removeAssets"));
  const auto stagingStale = staging->removeStaleVersionsResult({baseVersion.id});
  QVERIFY(!stagingStale);
  QCOMPARE(stagingStale.code(), QStringLiteral("catalog_unsupported"));
  QCOMPARE(stagingStale.context().value("operation").toString(), QStringLiteral("removeStaleVersions"));

  const auto parentAsset = deleteChainAsset(QStringLiteral("ast-parent"));
  QVERIFY(cat.addAssetResult(parentAsset));
  const auto parentVersion = deleteChainVersion(QStringLiteral("ver-parent"),
                                                parentAsset.id, QStringLiteral("RAW"));
  QVERIFY(cat.addVersionResult(parentVersion));
  const auto childAsset = deleteChainAsset(QStringLiteral("ast-child"));
  QVERIFY(cat.addAssetResult(childAsset));
  auto childVersion = deleteChainVersion(QStringLiteral("ver-child"),
                                         childAsset.id, QStringLiteral("DERIVED"));
  childVersion.parentVersionIds = {parentVersion.id};
  QVERIFY(cat.addVersionResult(childVersion));

  const auto lineageBlocked = cat.removeAssetsResult({parentAsset.id});
  QVERIFY(!lineageBlocked);
  QCOMPARE(lineageBlocked.code(), QStringLiteral("catalog_conflict"));
  QCOMPARE(lineageBlocked.context().value("operation").toString(), QStringLiteral("removeAssets"));
  QCOMPARE(lineageBlocked.context().value("assetId").toString(), parentAsset.id);
  QCOMPARE(lineageBlocked.context().value("versionId").toString(), parentVersion.id);
  QCOMPARE(lineageBlocked.context().value("childVersionId").toString(), childVersion.id);
  QCOMPARE(lineageBlocked.context().value("referencingAssetId").toString(), childAsset.id);
  legacyError.clear();
  QVERIFY(!cat.removeAssets({parentAsset.id}, &legacyError));
  QCOMPARE(legacyError, lineageBlocked.message());
  QVERIFY(!cat.assetById(parentAsset.id).id.isEmpty());

  const auto retainedAsset = deleteChainAsset(QStringLiteral("ast-retained"));
  QVERIFY(cat.addAssetResult(retainedAsset));
  auto retainedVersion = deleteChainVersion(QStringLiteral("ver-retained"),
                                            retainedAsset.id, QStringLiteral("RAW"));
  retainedVersion.extra.insert(QStringLiteral("retained_by_map_results"),
                               QStringList{QStringLiteral("map-result-1")});
  QVERIFY(cat.addVersionResult(retainedVersion));
  const auto retentionBlocked = cat.removeAssetsResult({retainedAsset.id});
  QVERIFY(!retentionBlocked);
  QCOMPARE(retentionBlocked.code(), QStringLiteral("catalog_conflict"));
  QCOMPARE(retentionBlocked.context().value("versionId").toString(), retainedVersion.id);
  QCOMPARE(retentionBlocked.context().value("mapResultToken").toString(),
           QStringLiteral("map-result-1"));

  const auto emptyStaleSelection = cat.removeStaleVersionsResult({});
  QVERIFY(!emptyStaleSelection);
  QCOMPARE(emptyStaleSelection.code(), QStringLiteral("catalog_invalid_argument"));
  QCOMPARE(emptyStaleSelection.context().value("operation").toString(),
           QStringLiteral("removeStaleVersions"));
  legacyError.clear();
  QVERIFY(!cat.removeStaleVersions({}, &legacyError));
  QCOMPARE(legacyError, emptyStaleSelection.message());

  const auto unknownStale = cat.removeStaleVersionsResult({QStringLiteral("ver-missing")});
  QVERIFY(!unknownStale);
  QCOMPARE(unknownStale.code(), QStringLiteral("catalog_not_found"));
  QCOMPARE(unknownStale.context().value("versionId").toString(), QStringLiteral("ver-missing"));
  QCOMPARE(unknownStale.context().value("versionIds").toStringList(),
           QStringList{QStringLiteral("ver-missing")});

  const auto notStale = cat.removeStaleVersionsResult({baseVersion.id});
  QVERIFY(!notStale);
  QCOMPARE(notStale.code(), QStringLiteral("catalog_conflict"));
  QCOMPARE(notStale.context().value("versionId").toString(), baseVersion.id);

  const auto staleRetainedAsset = deleteChainAsset(QStringLiteral("ast-stale-retained"));
  QVERIFY(cat.addAssetResult(staleRetainedAsset));
  auto staleRetained = deleteChainVersion(QStringLiteral("ver-stale-retained"),
                                          staleRetainedAsset.id, QStringLiteral("DERIVED"));
  staleRetained.extra.insert(QStringLiteral("stale"), true);
  staleRetained.extra.insert(QStringLiteral("retained_by_map_results"),
                             QStringList{QStringLiteral("map-result-2")});
  QVERIFY(cat.addVersionResult(staleRetained));
  const auto staleRetentionBlocked = cat.removeStaleVersionsResult({staleRetained.id});
  QVERIFY(!staleRetentionBlocked);
  QCOMPARE(staleRetentionBlocked.code(), QStringLiteral("catalog_conflict"));
  QCOMPARE(staleRetentionBlocked.context().value("versionId").toString(), staleRetained.id);
  QCOMPARE(staleRetentionBlocked.context().value("mapResultToken").toString(),
           QStringLiteral("map-result-2"));

  const auto staleParentAsset = deleteChainAsset(QStringLiteral("ast-governed-parent"));
  QVERIFY(cat.addAssetResult(staleParentAsset));
  auto governedParent = deleteChainVersion(QStringLiteral("ver-governed-parent"),
                                           staleParentAsset.id, QStringLiteral("DERIVED"));
  governedParent.extra.insert(QStringLiteral("stale"), true);
  QVERIFY(cat.addVersionResult(governedParent));
  const auto retainedChildAsset = deleteChainAsset(QStringLiteral("ast-governed-child"));
  QVERIFY(cat.addAssetResult(retainedChildAsset));
  auto retainedChild = deleteChainVersion(QStringLiteral("ver-governed-child"),
                                          retainedChildAsset.id, QStringLiteral("DERIVED"));
  retainedChild.parentVersionIds = {governedParent.id};
  QVERIFY(cat.addVersionResult(retainedChild));
  const auto descendantBlocked = cat.removeStaleVersionsResult({governedParent.id});
  QVERIFY(!descendantBlocked);
  QCOMPARE(descendantBlocked.code(), QStringLiteral("catalog_conflict"));
  QCOMPARE(descendantBlocked.context().value("versionId").toString(), governedParent.id);
  QCOMPARE(descendantBlocked.context().value("childVersionId").toString(), retainedChild.id);
}

void TestCatalog::resultDeleteChainSaveFailureRollsBack()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));

  const auto asset = deleteChainAsset(QStringLiteral("ast-save-delete"));
  QVERIFY(cat.addAssetResult(asset));
  const auto version = deleteChainVersion(QStringLiteral("ver-save-delete"),
                                          asset.id, QStringLiteral("RAW"));
  QVERIFY(cat.addVersionResult(version));
  auto stale = deleteChainVersion(QStringLiteral("ver-save-stale"),
                                  asset.id, QStringLiteral("DERIVED"), 2);
  stale.extra.insert(QStringLiteral("stale"), true);
  QVERIFY(cat.addVersionResult(stale));

  cat.setLockedReadOnly(true);
  const auto lockedAsset = cat.removeAssetResult(asset.id);
  QVERIFY(!lockedAsset);
  QCOMPARE(lockedAsset.code(), QStringLiteral("catalog_write_rejected"));
  QCOMPARE(lockedAsset.context().value("rejection").toString(),
           QStringLiteral("locked_read_only"));
  QCOMPARE(lockedAsset.context().value("operation").toString(), QStringLiteral("removeAsset"));
  QCOMPARE(cat.assetById(asset.id).id, asset.id);
  QVERIFY(!cat.versionById(version.id).id.isEmpty());

  const auto lockedStale = cat.removeStaleVersionsResult({stale.id});
  QVERIFY(!lockedStale);
  QCOMPARE(lockedStale.code(), QStringLiteral("catalog_write_rejected"));
  QCOMPARE(lockedStale.context().value("rejection").toString(),
           QStringLiteral("locked_read_only"));
  QCOMPARE(lockedStale.context().value("operation").toString(),
           QStringLiteral("removeStaleVersions"));
  QVERIFY(!cat.versionById(stale.id).id.isEmpty());
  cat.setLockedReadOnly(false);

  QString saveCode, saveOperation, saveMessage;
  bool saveSucceeded = false;
  QVERIFY(withCatalogSqlite(cat.sqliteCatalogPath(), [&](QSqlDatabase &db) {
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("BEGIN IMMEDIATE")))
      return false;
    const auto saveFailed = cat.removeAssetResult(asset.id);
    saveSucceeded = saveFailed.hasValue();
    saveCode = saveFailed.code();
    saveOperation = saveFailed.context().value("operation").toString();
    saveMessage = saveFailed.message();
    q.exec(QStringLiteral("ROLLBACK"));
    return true;
  }));
  QVERIFY(!saveSucceeded);
  QCOMPARE(saveCode, QStringLiteral("catalog_save_failed"));
  QCOMPARE(saveOperation, QStringLiteral("removeAsset"));
  QVERIFY(!saveMessage.isEmpty());
  QCOMPARE(cat.assetById(asset.id).id, asset.id);
  QVERIFY(!cat.versionById(version.id).id.isEmpty());
  QVERIFY(!cat.versionById(stale.id).id.isEmpty());

  const auto finalDelete = cat.removeAssetResult(asset.id);
  QVERIFY2(finalDelete, qPrintable(finalDelete.message()));
  QVERIFY(cat.assetById(asset.id).id.isEmpty());
  QVERIFY(cat.versionById(version.id).id.isEmpty());
  QVERIFY(cat.versionById(stale.id).id.isEmpty());
}

void TestCatalog::writeSurveyGeoJsonPreservesMultiPolygon()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QString error;
  QVERIFY2(cat.open(dir.path(), &error), qPrintable(error));

  CatalogEntity survey;
  survey.id = QStringLiteral("survey-multi");
  survey.entityType = QStringLiteral("seismic_survey");
  survey.name = QStringLiteral("multi-survey");
  const QVariantList ring1{QVariantList{0, 0}, QVariantList{10, 0}, QVariantList{10, 10}, QVariantList{0, 10}, QVariantList{0, 0}};
  const QVariantList ring2{QVariantList{20, 20}, QVariantList{30, 20}, QVariantList{30, 30}, QVariantList{20, 30}, QVariantList{20, 20}};
  survey.extra.insert(QStringLiteral("boundaryGeometry"), QVariantMap{
      {QStringLiteral("type"), QStringLiteral("MultiPolygon")},
      {QStringLiteral("coordinates"), QVariantList{QVariantList{ring1}, QVariantList{ring2}}}});
  QVERIFY2(cat.addEntity(survey, &error), qPrintable(error));

  const QString path = dir.filePath(QStringLiteral("layers/survey_multi.geojson"));
  QVERIFY2(cat.writeSurveyGeoJson(path, &error), qPrintable(error));
  QFile f(path);
  QVERIFY(f.open(QIODevice::ReadOnly));
  const auto features = QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("features")).toArray();
  QCOMPARE(features.size(), 1);
  const auto geom = features.first().toObject().value(QStringLiteral("geometry")).toObject();
  QCOMPARE(geom.value(QStringLiteral("type")).toString(), QStringLiteral("MultiPolygon"));
  QCOMPARE(geom.value(QStringLiteral("coordinates")).toArray().size(), 2);
}

PALEO_QTEST_MAIN(TestCatalog)
#include "tst_catalog.moc"
