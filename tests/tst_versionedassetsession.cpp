// 层：测试壳
#include <QtTest>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>

#include "../src/catalog/datacatalog.h"
#include "../src/workflow/derivedassets.h"
#include "../src/workflow/versionedassetsession.h"

using paleo::workflow::GpkgWorkingCopyStore;
using paleo::workflow::VersionedAssetSession;
using paleo::workflow::WorkingCopyDescriptor;

namespace
{
bool writeBytes(const QString &path, const QByteArray &bytes)
{
  QDir().mkpath(QFileInfo(path).absolutePath());
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return false;
  const bool ok = f.write(bytes) == bytes.size();
  f.close();
  return ok;
}

QByteArray readBytes(const QString &path)
{
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return {};
  return f.readAll();
}

// 文本工作副本编解码（测试用文档类型）。
paleo::Result<QString> readText(const QString &path)
{
  if (!QFileInfo::exists(path))
    return paleo::Result<QString>::ok(QString());
  return paleo::Result<QString>::ok(QString::fromUtf8(readBytes(path)));
}

paleo::VoidResult writeText(const QString &path, const QString &value)
{
  if (!writeBytes(path, value.toUtf8()))
    return paleo::VoidResult::error(QStringLiteral("write_failed"), path);
  return paleo::VoidResult::ok({});
}
} // namespace

class TestVersionedAssetSession : public QObject
{
  Q_OBJECT

private slots:
  void openOrCreateUsesLegacyWorkingCopyLayouts();
  void openOrCreateRejectsUnsafeSegments();
  void dirtyTrackingFollowsWorkingCopyBytes();
  void commitVersionRegistersIncrementingVersions();
  void publishArtifactIssuesValidReceipt();
  void discardRemovesOnlyWorkingCopy();
  void rollbackRestoresBaselineVersion();
  void rollbackMissingBaselinePreservesCommittedWorkingCopy();
  void commitRejectsStaleBaseVersionAcrossReopen();
  void legacyProjectReopensCommittedVersion();
  void sessionLifecycleOpenEditCommitPublishRollbackDiscard();
  void discardDerivedStagingMatchesWf13Cleanup();
};

void TestVersionedAssetSession::openOrCreateUsesLegacyWorkingCopyLayouts()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString root = dir.path();

  const auto ss = GpkgWorkingCopyStore::openOrCreate(root, QStringLiteral("source_sink"), QStringLiteral("unit-1"));
  QVERIFY2(ss, qPrintable(ss ? QString() : ss.message()));
  QCOMPARE(ss.value().workingPath,
           QDir(root).absoluteFilePath(QStringLiteral("artifacts/working/source_sink/unit-1/source_sink.gpkg")));
  QCOMPARE(ss.value().frameworkUnitId, QStringLiteral("unit-1"));
  QVERIFY(ss.value().created);
  QVERIFY(QFileInfo(QFileInfo(ss.value().workingPath).absolutePath()).isDir());
  QCOMPARE(GpkgWorkingCopyStore::workingCopyRelativePath(QStringLiteral("source_sink_system"), QStringLiteral("u2")),
           QStringLiteral("artifacts/working/source_sink/u2/source_sink.gpkg"));

  const auto draft = GpkgWorkingCopyStore::openOrCreate(root, QStringLiteral("edited_facies"), QStringLiteral("draft.abc"));
  QVERIFY(draft);
  QCOMPARE(draft.value().workingPath,
           QDir(root).absoluteFilePath(QStringLiteral("artifacts/working/draft.abc/features.gpkg")));

  const auto other = GpkgWorkingCopyStore::openOrCreate(root, QStringLiteral("constraint"), QStringLiteral("h1"));
  QVERIFY(other);
  QCOMPARE(other.value().workingPath,
           QDir(root).absoluteFilePath(QStringLiteral("artifacts/working/constraint/h1/working.gpkg")));

  // 再次打开：目录已存在，文件仍缺失 → created 仍为 true，路径不变。
  const auto again = GpkgWorkingCopyStore::openOrCreate(root, QStringLiteral("source_sink"), QStringLiteral("unit-1"));
  QVERIFY(again);
  QCOMPARE(again.value().workingPath, ss.value().workingPath);
}

void TestVersionedAssetSession::openOrCreateRejectsUnsafeSegments()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  QVERIFY(!GpkgWorkingCopyStore::openOrCreate(dir.path(), QStringLiteral("source_sink"), QStringLiteral("../escape")));
  QVERIFY(!GpkgWorkingCopyStore::openOrCreate(dir.path(), QStringLiteral("a/b"), QStringLiteral("x")));
  QVERIFY(!GpkgWorkingCopyStore::openOrCreate(dir.path(), QStringLiteral("source_sink"), QString()));
  QVERIFY(!GpkgWorkingCopyStore::openOrCreate(dir.path() + QStringLiteral("/missing"), QStringLiteral("source_sink"),
                                              QStringLiteral("u")));
}

void TestVersionedAssetSession::dirtyTrackingFollowsWorkingCopyBytes()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  auto opened = GpkgWorkingCopyStore::openOrCreate(&cat, dir.path(), QStringLiteral("source_sink"), QStringLiteral("d1"));
  QVERIFY(opened);
  WorkingCopyDescriptor wc = opened.value();
  QVERIFY(!GpkgWorkingCopyStore::isDirty(wc)); // 新草稿、无文件、无基线

  QVERIFY(writeBytes(wc.workingPath, "v1"));
  QVERIFY(GpkgWorkingCopyStore::isDirty(wc)); // 有未提交内容

  const auto c1 = GpkgWorkingCopyStore::commitVersion(wc, QStringLiteral("first"));
  QVERIFY2(c1, qPrintable(c1 ? QString() : c1.message()));
  QCOMPARE(c1.value(), 1);
  auto reopened = GpkgWorkingCopyStore::openOrCreate(&cat, dir.path(), QStringLiteral("source_sink"), QStringLiteral("d1"));
  QVERIFY(reopened);
  wc = reopened.value();
  QCOMPARE(wc.baseVersion, 1);
  QVERIFY(!wc.dirty);

  QVERIFY(writeBytes(wc.workingPath, "v2-edited"));
  QVERIFY(GpkgWorkingCopyStore::isDirty(wc));
  QVERIFY(writeBytes(wc.workingPath, "v1"));
  QVERIFY(!GpkgWorkingCopyStore::isDirty(wc));
}

void TestVersionedAssetSession::commitVersionRegistersIncrementingVersions()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  auto opened = GpkgWorkingCopyStore::openOrCreate(&cat, dir.path(), QStringLiteral("source_sink"), QStringLiteral("draft-a"));
  QVERIFY(opened);
  const WorkingCopyDescriptor &wc = opened.value();

  const auto missing = GpkgWorkingCopyStore::commitVersion(wc, QString());
  QVERIFY(!missing); // 工作副本尚未落盘

  QVERIFY(writeBytes(wc.workingPath, "content-1"));
  const auto c1 = GpkgWorkingCopyStore::commitVersion(wc, QStringLiteral("n1"));
  QVERIFY2(c1, qPrintable(c1 ? QString() : c1.message()));
  QCOMPARE(c1.value(), 1);
  QVERIFY(writeBytes(wc.workingPath, "content-2"));
  const auto c2 = GpkgWorkingCopyStore::commitVersion(wc, QStringLiteral("n2"));
  QVERIFY2(c2, qPrintable(c2 ? QString() : c2.message()));
  QCOMPARE(c2.value(), 2);

  // 草稿键复用同一资产：只有一个 source_sink_system 资产、两个版本。
  int assets = 0;
  QString assetId;
  for (const CatalogAsset &a : cat.assets())
    if (a.type == QLatin1String("source_sink_system"))
    {
      ++assets;
      assetId = a.id;
    }
  QCOMPARE(assets, 1);
  QCOMPARE(cat.versionsForAsset(assetId).size(), 2);
  const CatalogVersion cur = cat.currentVersion(assetId);
  QCOMPARE(cur.versionNumber, 2);
  QCOMPARE(cur.stage, QStringLiteral("DERIVED"));
  QCOMPARE(readBytes(DataCatalog::resolvedVersionPath(dir.path(), cur)), QByteArray("content-2"));
  QCOMPARE(cur.extra.value(QStringLiteral("note")).toString(), QStringLiteral("n2"));
  QVERIFY(QFileInfo::exists(wc.workingPath)); // 提交不删除工作副本

  // 未绑定 catalog 时明确失败。
  auto unbound = GpkgWorkingCopyStore::openOrCreate(dir.path(), QStringLiteral("source_sink"), QStringLiteral("draft-a"));
  QVERIFY(unbound);
  QVERIFY(!GpkgWorkingCopyStore::commitVersion(unbound.value(), QString()));
}

void TestVersionedAssetSession::publishArtifactIssuesValidReceipt()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  auto opened = GpkgWorkingCopyStore::openOrCreate(&cat, dir.path(), QStringLiteral("edited_facies"), QStringLiteral("draft.pub"));
  QVERIFY(opened);
  const WorkingCopyDescriptor &wc = opened.value();
  QVERIFY(writeBytes(wc.workingPath, "published-bytes"));

  const auto pub = GpkgWorkingCopyStore::publishArtifact(wc, QStringLiteral("OUTPUT"), QStringLiteral("成果图"));
  QVERIFY2(pub, qPrintable(pub ? QString() : pub.message()));
  QString why;
  QVERIFY2(pub.value().valid(&why), qPrintable(why));
  QCOMPARE(pub.value().outputSetId().isEmpty(), false);

  const auto lookup = cat.publication(pub.value().documentId(), pub.value().operationId(), pub.value().requestHash());
  QCOMPARE(lookup.code, QStringLiteral("committed"));
  QCOMPARE(lookup.receipt, pub.value());

  const CatalogVersion v = cat.versionById(pub.value().outputSetId());
  QCOMPARE(v.stage, QStringLiteral("OUTPUT"));
  QVERIFY(v.path.startsWith(QStringLiteral("output/")));
  QCOMPARE(readBytes(DataCatalog::resolvedVersionPath(dir.path(), v)), QByteArray("published-bytes"));

  // 重开 catalog 后凭证仍在（持久化）。
  DataCatalog reopened;
  QVERIFY(reopened.open(dir.path()));
  const auto again = reopened.publication(pub.value().documentId(), pub.value().operationId(), pub.value().requestHash());
  QCOMPARE(again.code, QStringLiteral("committed"));
}

void TestVersionedAssetSession::discardRemovesOnlyWorkingCopy()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  auto opened = GpkgWorkingCopyStore::openOrCreate(&cat, dir.path(), QStringLiteral("source_sink"), QStringLiteral("dd"));
  QVERIFY(opened);
  const WorkingCopyDescriptor &wc = opened.value();
  QVERIFY(writeBytes(wc.workingPath, "keep-me"));
  QVERIFY(GpkgWorkingCopyStore::commitVersion(wc, QString()));
  const QString assetId = [&] {
    for (const CatalogAsset &a : cat.assets())
      if (a.type == QLatin1String("source_sink_system"))
        return a.id;
    return QString();
  }();
  const CatalogVersion cur = cat.currentVersion(assetId);
  const QString committedPath = DataCatalog::resolvedVersionPath(dir.path(), cur);

  GpkgWorkingCopyStore::discard(wc);
  QVERIFY(!QFileInfo::exists(wc.workingPath));
  QVERIFY(!QFileInfo(wc.workingPath).dir().exists());
  QVERIFY(QFileInfo::exists(committedPath));
  QCOMPARE(cat.versionsForAsset(assetId).size(), 1);
  GpkgWorkingCopyStore::discard(wc); // 幂等
}

void TestVersionedAssetSession::rollbackRestoresBaselineVersion()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  auto opened = GpkgWorkingCopyStore::openOrCreate(&cat, dir.path(), QStringLiteral("source_sink"), QStringLiteral("rb"));
  QVERIFY(opened);
  const WorkingCopyDescriptor &wc = opened.value();
  QVERIFY(writeBytes(wc.workingPath, "base"));
  QVERIFY(GpkgWorkingCopyStore::commitVersion(wc, QString()));
  QVERIFY(writeBytes(wc.workingPath, "edited"));
  QVERIFY(GpkgWorkingCopyStore::isDirty(wc));
  const auto rb = GpkgWorkingCopyStore::rollback(wc);
  QVERIFY2(rb, qPrintable(rb ? QString() : rb.message()));
  QCOMPARE(readBytes(wc.workingPath), QByteArray("base"));
  QVERIFY(!GpkgWorkingCopyStore::isDirty(wc));

  // 无基线版本的草稿：回滚即丢弃工作副本。
  auto fresh = GpkgWorkingCopyStore::openOrCreate(&cat, dir.path(), QStringLiteral("source_sink"), QStringLiteral("rb-new"));
  QVERIFY(fresh);
  QVERIFY(writeBytes(fresh.value().workingPath, "scratch"));
  QVERIFY(GpkgWorkingCopyStore::rollback(fresh.value()));
  QVERIFY(!QFileInfo::exists(fresh.value().workingPath));
}

void TestVersionedAssetSession::rollbackMissingBaselinePreservesCommittedWorkingCopy()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  auto opened = GpkgWorkingCopyStore::openOrCreate(&cat, dir.path(), QStringLiteral("source_sink"), QStringLiteral("rb-miss"));
  QVERIFY(opened);
  WorkingCopyDescriptor wc = opened.value();
  QVERIFY(writeBytes(wc.workingPath, "v1-data"));
  const auto c1 = GpkgWorkingCopyStore::commitVersion(wc, QStringLiteral("v1"));
  QVERIFY2(c1, qPrintable(c1 ? QString() : c1.message()));
  auto refreshed = GpkgWorkingCopyStore::openOrCreate(&cat, dir.path(), QStringLiteral("source_sink"), QStringLiteral("rb-miss"));
  QVERIFY(refreshed);
  wc = refreshed.value();

  // 删除已提交基线文件模拟存储丢失，再修改工作副本；回滚须报错并保留工作副本。
  const CatalogVersion cur = cat.currentVersion(wc.catalogAssetId);
  QVERIFY(!cur.id.isEmpty());
  QVERIFY(QFile::remove(QDir(dir.path()).filePath(cur.path)));
  QVERIFY(writeBytes(wc.workingPath, "unsaved-edit"));
  const auto rb = GpkgWorkingCopyStore::rollback(wc);
  QVERIFY(!rb);
  QCOMPARE(rb.code(), QStringLiteral("working_copy.baseline_unavailable"));
  QVERIFY(QFileInfo::exists(wc.workingPath));
  QCOMPARE(readBytes(wc.workingPath), QByteArray("unsaved-edit"));
}

void TestVersionedAssetSession::commitRejectsStaleBaseVersionAcrossReopen()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  auto openedA = GpkgWorkingCopyStore::openOrCreate(&cat, dir.path(), QStringLiteral("source_sink"), QStringLiteral("conflict-a"));
  QVERIFY(openedA);
  WorkingCopyDescriptor wcA = openedA.value();
  QVERIFY(writeBytes(wcA.workingPath, "v1"));
  const auto c1 = GpkgWorkingCopyStore::commitVersion(wcA, QStringLiteral("v1"));
  QVERIFY2(c1, qPrintable(c1 ? QString() : c1.message()));
  QCOMPARE(c1.value(), 1);
  auto refreshedA = GpkgWorkingCopyStore::openOrCreate(&cat, dir.path(), QStringLiteral("source_sink"), QStringLiteral("conflict-a"));
  QVERIFY(refreshedA);
  const QString sharedAssetId = refreshedA.value().catalogAssetId;
  QVERIFY(!sharedAssetId.isEmpty());
  QCOMPARE(refreshedA.value().baseVersion, 1);

  // 另一个工作副本指向同一 catalog 资产，基于 v1 编辑并率先提交为 v2。
  WorkingCopyDescriptor wcB = refreshedA.value();
  wcB.assetId = QStringLiteral("conflict-b");
  wcB.workingPath = QDir(dir.path()).absoluteFilePath(
      GpkgWorkingCopyStore::workingCopyRelativePath(QStringLiteral("source_sink"), wcB.assetId));
  QVERIFY(QDir().mkpath(QFileInfo(wcB.workingPath).absolutePath()));
  QCOMPARE(wcB.baseVersion, 1);
  QVERIFY(writeBytes(wcB.workingPath, "v2-from-b"));
  const auto c2 = GpkgWorkingCopyStore::commitVersion(wcB, QStringLiteral("v2"));
  QVERIFY2(c2, qPrintable(c2 ? QString() : c2.message()));
  QCOMPARE(c2.value(), 2);

  // 重开旧工作副本 A：sidecar 应保留 baseVersion=1，且提交须因版本冲突失败。
  auto reopenedA = GpkgWorkingCopyStore::openOrCreate(&cat, dir.path(), QStringLiteral("source_sink"), QStringLiteral("conflict-a"));
  QVERIFY(reopenedA);
  WorkingCopyDescriptor wcA2 = reopenedA.value();
  QCOMPARE(wcA2.baseVersion, 1);
  QVERIFY(writeBytes(wcA2.workingPath, "stale-edit-from-a"));
  const auto bad = GpkgWorkingCopyStore::commitVersion(wcA2, QStringLiteral("stale"));
  QVERIFY(!bad);
  QCOMPARE(bad.code(), QStringLiteral("working_copy.version_conflict"));
}

void TestVersionedAssetSession::legacyProjectReopensCommittedVersion()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  QString assetId;
  {
    DataCatalog cat;
    QVERIFY(cat.open(dir.path()));
    auto opened = GpkgWorkingCopyStore::openOrCreate(&cat, dir.path(), QStringLiteral("source_sink"), QStringLiteral("legacy"));
    QVERIFY(opened);
    QVERIFY(writeBytes(opened.value().workingPath, "legacy-committed"));
    QVERIFY(GpkgWorkingCopyStore::commitVersion(opened.value(), QString()));
    for (const CatalogAsset &a : cat.assets())
      if (a.type == QLatin1String("source_sink_system"))
        assetId = a.id;
  }
  // 模拟旧工程：工作副本目录被清掉，只剩已提交版本。
  QVERIFY(QDir(QDir(dir.path()).filePath(QStringLiteral("artifacts/working"))).removeRecursively());

  DataCatalog reopened;
  QVERIFY(reopened.open(dir.path()));
  const auto opened = GpkgWorkingCopyStore::openOrCreate(&reopened, dir.path(), QStringLiteral("source_sink"),
                                                         QStringLiteral("legacy"));
  QVERIFY2(opened, qPrintable(opened ? QString() : opened.message()));
  QCOMPARE(opened.value().workingPath,
           QDir(dir.path()).absoluteFilePath(QStringLiteral("artifacts/working/source_sink/legacy/source_sink.gpkg")));
  QCOMPARE(readBytes(opened.value().workingPath), QByteArray("legacy-committed"));
  QCOMPARE(opened.value().catalogAssetId, assetId);
  QCOMPARE(opened.value().baseVersion, 1);
  QVERIFY(!opened.value().dirty);

  // 旧布局的已提交版本路径不变。
  const CatalogVersion cur = reopened.currentVersion(assetId);
  QCOMPARE(cur.path, QStringLiteral("derived/%1/%2/source_sink.gpkg").arg(assetId, cur.id));
}

void TestVersionedAssetSession::sessionLifecycleOpenEditCommitPublishRollbackDiscard()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));

  VersionedAssetSession<QString> session(&readText, &writeText);
  QVERIFY(!session.isOpen());
  const auto opened = session.open(&cat, dir.path(), QStringLiteral("source_sink"), QStringLiteral("sess"));
  QVERIFY2(opened, qPrintable(opened ? QString() : opened.message()));
  QVERIFY(session.isOpen());
  QVERIFY(!session.isDirty());

  session.edit([](QString &doc) { doc = QStringLiteral("hello"); });
  QVERIFY(session.isDirty());
  const auto c1 = session.commit(QStringLiteral("session commit"));
  QVERIFY2(c1, qPrintable(c1 ? QString() : c1.message()));
  QCOMPARE(c1.value(), 1);
  QVERIFY(!session.isDirty());
  QCOMPARE(readBytes(session.descriptor().workingPath), QByteArray("hello"));

  session.edit([](QString &doc) { doc += QStringLiteral(" world"); });
  const auto pub = session.publish(QStringLiteral("OUTPUT"), QStringLiteral("会话成果"));
  QVERIFY2(pub, qPrintable(pub ? QString() : pub.message()));
  QVERIFY(pub.value().valid());
  QVERIFY(!session.isDirty());
  QCOMPARE(session.descriptor().baseVersion, 2);

  session.edit([](QString &doc) { doc = QStringLiteral("scratch"); });
  QVERIFY(session.isDirty());
  const auto rb = session.rollback();
  QVERIFY2(rb, qPrintable(rb ? QString() : rb.message()));
  QCOMPARE(session.document(), QStringLiteral("hello world"));
  QCOMPARE(readBytes(session.descriptor().workingPath), QByteArray("hello world"));
  QVERIFY(!session.isDirty());

  const QString working = session.descriptor().workingPath;
  session.discard();
  QVERIFY(!session.isOpen());
  QVERIFY(!QFileInfo::exists(working));
}

void TestVersionedAssetSession::discardDerivedStagingMatchesWf13Cleanup()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path()));
  DerivedAssetRegistrar registrar(&cat, dir.path());
  const DerivedStaging st = registrar.stage(QStringLiteral("property_volume"), QStringLiteral("属性体"),
                                            QStringLiteral("prop.bin"));
  QVERIFY(st.isValid());
  QVERIFY(writeBytes(st.absolutePath, "partial"));
  GpkgWorkingCopyStore::discardDerivedStaging(st);
  QVERIFY(!QFileInfo::exists(st.absolutePath));
  QVERIFY(!QFileInfo(st.absolutePath).dir().exists());
  GpkgWorkingCopyStore::discardDerivedStaging(DerivedStaging{}); // 空 staging 安全
}

QTEST_GUILESS_MAIN(TestVersionedAssetSession)
#include "tst_versionedassetsession.moc"
