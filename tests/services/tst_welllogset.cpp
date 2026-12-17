// 层：测试壳
#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTextStream>

#include "catalog/datacatalog.h"
#include "io/lasdoc.h" // LasCurve（mdAxisInMetres 夹具）
#include "services/crossplotsources.h"
#include "services/welllogset.h"
#include "services/wellreadiness.h"
#include "../perfbudget_relax.h"

namespace
{
  QString writeLas(const QString &path, const QStringList &mnems, double startDepth, int rows)
  {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate))
      return QString();
    QTextStream out(&file);
    out << "~Version Information\n";
    out << " VERS.                  2.0:   CWLS log ASCII Standard -VERSION 2.0\n";
    out << " WRAP.                   NO:   One line per depth step\n";
    out << "~Well Information Block\n";
    out << " STRT.M        " << QString::number(startDepth, 'f', 4) << ":\n";
    out << " STOP.M        " << QString::number(startDepth + rows - 1, 'f', 4) << ":\n";
    out << " STEP.M          1.0000:\n";
    out << " NULL.        -999.2500:\n";
    out << " WELL.         TEST_WELL:\n";
    out << "~Curve Information Block\n";
    for (const QString &mnem : mnems)
      out << " " << mnem << ".M                  :   " << mnem << "\n";
    out << "~A\n";
    for (int r = 0; r < rows; ++r)
    {
      out << QString::number(startDepth + r, 'f', 2);
      for (int c = 1; c < mnems.size(); ++c)
        out << " " << QString::number(10.0 * c + r, 'f', 2);
      out << "\n";
    }
    file.close();
    return path;
  }

  bool addWell(DataCatalog &cat, const QString &id, const QString &name, QString *err)
  {
    CatalogEntity well;
    well.id = id;
    well.entityType = QStringLiteral("well");
    well.name = name;
    return cat.addEntity(well, err);
  }

  // managed=false，path 为 LAS 绝对路径，resolvedVersionPath 原样返回。
  // unresolved 仍写入 entityId，这样 linksForEntity 能看见它——读面必须自己丢掉。
  bool seedLog(DataCatalog &cat, const QString &wellId, const QString &assetId,
               const QString &versionId, const QString &path, int ordinal, bool primary,
               int versionNumber, bool unresolved, bool withVersion, const QString &role,
               QString *err)
  {
    CatalogAsset asset;
    asset.id = assetId;
    asset.type = QStringLiteral("well_log");
    asset.format = QStringLiteral("las");
    asset.displayName = QFileInfo(path).fileName();
    if (asset.displayName.isEmpty())
      asset.displayName = assetId;
    if (!cat.addAsset(asset, err))
      return false;
    if (withVersion)
    {
      CatalogVersion version;
      version.id = versionId;
      version.assetId = assetId;
      version.stage = QStringLiteral("RAW");
      version.versionNumber = versionNumber;
      version.managed = false;
      version.path = path;
      version.fileName = asset.displayName;
      if (!cat.addVersion(version, err))
        return false;
    }
    EntityAssetLink link;
    link.entityType = QStringLiteral("well");
    link.entityId = wellId;
    link.assetId = assetId;
    link.role = role;
    link.isPrimary = primary;
    link.unresolved = unresolved;
    link.ordinal = ordinal;
    return cat.addLink(link, err);
  }

  const WellCurveRef *findMnemonic(const QVector<WellCurveRef> &refs, const QString &mnemonic)
  {
    for (const WellCurveRef &ref : refs)
      if (ref.mnemonic == mnemonic)
        return &ref;
    return nullptr;
  }
} // namespace

class TestWellLogSet : public QObject
{
  Q_OBJECT

private slots:
  void oracle1_ordersFilesAndUnionsCurvesWithoutDepth();
  void oracle2_renamesCrossFileDuplicatesAndFollowsPrimary();
  void oracle6_skipsMissingUnparsedAndUnresolved();
  void headerOnlyIndexStaysUnder200ms();
  void closedCatalogWarnsOnceEmptyWellIdDoesNot();
  void ordersByOrdinalVersionNumberThenVersionId();
  void readsCurrentVersionOnly();
  void doesNotElectPrimaryWhenMarkedFileIsMissing();
  void mdAxisRejectsUnknownLegacyUnitAndScalesFeet();
  void cachedHeaderFormatFollowsChangedSource();
  void snapshotLinksAndCurveIndexMatchCatalogPipeline();
  void warmCancelStopsBetweenFilesWithoutPoisoning();
};

void TestWellLogSet::cachedHeaderFormatFollowsChangedSource()
{
  QTemporaryDir dir; QVERIFY(dir.isValid());
  // A misleading suffix must never override a source-declared format.
  const auto path = writeLas(dir.filePath("changing.las"), {"DEPT", "GR"}, 1000, 2);
  QVERIFY(!path.isEmpty());
  DataCatalog catalog; QString error;
  QVERIFY2(catalog.open(dir.path(), &error), qPrintable(error));
  QVERIFY(addWell(catalog, "well-1", "W1", &error));
  QVERIFY(seedLog(catalog, "well-1", "asset-1", "version-1", path, 0, true, 1,
                  false, true, "well_log", &error));
  const auto beforeSequence = catalog.mutationSeq();
  WellLogSet::warmHeaderCache({path});
  auto curves = WellLogSet::wellCurveIndex(&catalog, dir.path(), "well-1");
  QCOMPARE(curves.size(), 1); QCOMPARE(curves.front().format, QString("las"));
  QCOMPARE(curves.front().mnemonic, QString("GR"));
  const QFileInfo original(path);
  const auto originalSize = original.size();
  const auto originalMtime = original.lastModified();
  QTest::qWait(2); // Make the metadata-time change observable at Qt's millisecond precision.
  QFile source(path); QVERIFY(source.open(QIODevice::WriteOnly | QIODevice::Truncate));
  QByteArray text("# Well: W1\nMD[m],POR[%]\n1000,10\n1001,20\n");
  QVERIFY(originalSize >= text.size() + 2);
  text += '#' + QByteArray(originalSize - text.size() - 2, ' ') + '\n';
  QCOMPARE(source.write(text), originalSize); QVERIFY(source.flush());
  QVERIFY(source.setFileTime(originalMtime, QFileDevice::FileModificationTime)); source.close();
  const QFileInfo replaced(path);
  QCOMPARE(replaced.size(), originalSize); QCOMPARE(replaced.lastModified(), originalMtime);
  curves = WellLogSet::wellCurveIndex(&catalog, dir.path(), "well-1");
  QCOMPARE(curves.size(), 1); QCOMPARE(curves.front().format, QString("text"));
  QCOMPARE(curves.front().mnemonic, QString("POR"));
  QCOMPARE(curves.front().column, 1); QCOMPARE(curves.front().indexBasis, QString("MD"));
  // The refreshed format and header must also survive subsequent cache hits.
  curves = WellLogSet::wellCurveIndex(&catalog, dir.path(), "well-1");
  QCOMPARE(curves.size(), 1); QCOMPARE(curves.front().format, QString("text"));
  QCOMPARE(curves.front().mnemonic, QString("POR"));
  QCOMPARE(catalog.mutationSeq(), beforeSequence);
}

void TestWellLogSet::oracle1_ordersFilesAndUnionsCurvesWithoutDepth()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString pathA = writeLas(dir.filePath(QStringLiteral("fileA.las")),
                                 {QStringLiteral("DEPT"), QStringLiteral("GR"), QStringLiteral("SP")},
                                 1000.0, 3);
  const QString pathB = writeLas(dir.filePath(QStringLiteral("fileB.las")),
                                 {QStringLiteral("DEPT"), QStringLiteral("RT"), QStringLiteral("NPHI")},
                                 2000.0, 3);
  QVERIFY(!pathA.isEmpty());
  QVERIFY(!pathB.isEmpty());

  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
  QVERIFY2(addWell(cat, QStringLiteral("well-1"), QStringLiteral("W1"), &err), qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-1"), QStringLiteral("ast-a"), QStringLiteral("ver-a"),
                   pathA, 0, true, 1, false, true, QStringLiteral("well_log"), &err),
           qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-1"), QStringLiteral("ast-b"), QStringLiteral("ver-b"),
                   pathB, 1, false, 1, false, true, QStringLiteral("well_log"), &err),
           qPrintable(err));

  WellLogWarnings warnings;
  const QVector<WellLogFile> files =
      WellLogSet::wellLogFiles(&cat, dir.path(), QStringLiteral("well-1"), &warnings);
  QCOMPARE(warnings.count, 0);
  QCOMPARE(files.size(), 2);
  QCOMPARE(files.at(0).path, pathA);
  QCOMPARE(files.at(1).path, pathB);
  QCOMPARE(files.at(0).versionId, QStringLiteral("ver-a"));
  QCOMPARE(files.at(1).versionId, QStringLiteral("ver-b"));
  QVERIFY(files.at(0).isPrimary);
  QVERIFY(!files.at(1).isPrimary);
  QCOMPARE(files.at(0).ordinal, 0);
  QCOMPARE(files.at(1).ordinal, 1);
  QCOMPARE(files.at(0).curveNames,
           QStringList({QStringLiteral("DEPT"), QStringLiteral("GR"), QStringLiteral("SP")}));
  QCOMPARE(files.at(1).curveNames,
           QStringList({QStringLiteral("DEPT"), QStringLiteral("RT"), QStringLiteral("NPHI")}));

  WellLogWarnings indexWarnings;
  const QVector<WellCurveRef> index =
      WellLogSet::wellCurveIndex(&cat, dir.path(), QStringLiteral("well-1"), &indexWarnings);
  QCOMPARE(indexWarnings.count, 0);
  QCOMPARE(index.size(), 4);
  for (const WellCurveRef &ref : index)
  {
    QVERIFY(ref.mnemonic != QLatin1String("DEPT"));
    QVERIFY(ref.column > 0);
  }

  const WellCurveRef *gr = findMnemonic(index, QStringLiteral("GR"));
  const WellCurveRef *sp = findMnemonic(index, QStringLiteral("SP"));
  const WellCurveRef *rt = findMnemonic(index, QStringLiteral("RT"));
  const WellCurveRef *nphi = findMnemonic(index, QStringLiteral("NPHI"));
  QVERIFY(gr && sp && rt && nphi);
  QCOMPARE(gr->sourceVersionId, QStringLiteral("ver-a"));
  QCOMPARE(sp->sourceVersionId, QStringLiteral("ver-a"));
  QCOMPARE(rt->sourceVersionId, QStringLiteral("ver-b"));
  QCOMPARE(nphi->sourceVersionId, QStringLiteral("ver-b"));
  QCOMPARE(gr->path, pathA);
  QCOMPARE(rt->path, pathB);
  QVERIFY(gr->canonical);
  QVERIFY(sp->canonical);
  QVERIFY(!rt->canonical);
  QVERIFY(!nphi->canonical);
}

void TestWellLogSet::oracle2_renamesCrossFileDuplicatesAndFollowsPrimary()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString pathA = writeLas(dir.filePath(QStringLiteral("fileA.las")),
                                 {QStringLiteral("DEPT"), QStringLiteral("GR"), QStringLiteral("SP")},
                                 1000.0, 3);
  const QString pathB = writeLas(dir.filePath(QStringLiteral("fileB.las")),
                                 {QStringLiteral("DEPT"), QStringLiteral("GR"), QStringLiteral("RT"),
                                  QStringLiteral("NPHI")},
                                 2000.0, 3);
  const QString pathDup = writeLas(dir.filePath(QStringLiteral("fileDup.las")),
                                   {QStringLiteral("DEPT"), QStringLiteral("GR"), QStringLiteral("GR")},
                                   3000.0, 2);
  QVERIFY(!pathA.isEmpty() && !pathB.isEmpty() && !pathDup.isEmpty());

  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
  QVERIFY2(addWell(cat, QStringLiteral("well-1"), QStringLiteral("W1"), &err), qPrintable(err));
  QVERIFY2(addWell(cat, QStringLiteral("well-dup"), QStringLiteral("DUP"), &err), qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-1"), QStringLiteral("ast-a"), QStringLiteral("ver-a"),
                   pathA, 0, true, 1, false, true, QStringLiteral("well_log"), &err),
           qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-1"), QStringLiteral("ast-b"), QStringLiteral("ver-b"),
                   pathB, 1, false, 1, false, true, QStringLiteral("well_log"), &err),
           qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-dup"), QStringLiteral("ast-dup"), QStringLiteral("ver-dup"),
                   pathDup, 0, true, 1, false, true, QStringLiteral("well_log"), &err),
           qPrintable(err));

  const QString aliasB = QStringLiteral("GR@") + QFileInfo(pathB).completeBaseName();
  const QString aliasA = QStringLiteral("GR@") + QFileInfo(pathA).completeBaseName();

  WellLogWarnings warnings;
  const QVector<WellCurveRef> index =
      WellLogSet::wellCurveIndex(&cat, dir.path(), QStringLiteral("well-1"), &warnings);
  QCOMPARE(warnings.count, 0);
  const WellCurveRef *gr = findMnemonic(index, QStringLiteral("GR"));
  const WellCurveRef *grB = findMnemonic(index, aliasB);
  QVERIFY(gr && grB);
  QVERIFY(gr->canonical);
  QCOMPARE(gr->sourceVersionId, QStringLiteral("ver-a"));
  QVERIFY(!grB->canonical);
  QCOMPARE(grB->sourceVersionId, QStringLiteral("ver-b"));
  QCOMPARE(grB->path, pathB);

  int indexB = -1;
  const QVector<EntityAssetLink> links = cat.links();
  for (int i = 0; i < links.size(); ++i)
    if (links.at(i).assetId == QLatin1String("ast-b"))
      indexB = i;
  QVERIFY(indexB >= 0);
  QVERIFY2(cat.setLinkPrimary(indexB, &err), qPrintable(err));

  WellLogWarnings flippedWarnings;
  const QVector<WellLogFile> flippedFiles =
      WellLogSet::wellLogFiles(&cat, dir.path(), QStringLiteral("well-1"), &flippedWarnings);
  QCOMPARE(flippedWarnings.count, 0);
  QCOMPARE(flippedFiles.size(), 2);
  QCOMPARE(flippedFiles.at(0).path, pathA);
  QCOMPARE(flippedFiles.at(1).path, pathB);
  QVERIFY(!flippedFiles.at(0).isPrimary);
  QVERIFY(flippedFiles.at(1).isPrimary);

  const QVector<WellCurveRef> flipped =
      WellLogSet::wellCurveIndex(&cat, dir.path(), QStringLiteral("well-1"), &flippedWarnings);
  QCOMPARE(flippedWarnings.count, 0);
  const WellCurveRef *grNow = findMnemonic(flipped, QStringLiteral("GR"));
  const WellCurveRef *grA = findMnemonic(flipped, aliasA);
  QVERIFY(grNow && grA);
  QVERIFY(grNow->canonical);
  QCOMPARE(grNow->sourceVersionId, QStringLiteral("ver-b"));
  QCOMPARE(grNow->path, pathB);
  QVERIFY(!grA->canonical);
  QCOMPARE(grA->sourceVersionId, QStringLiteral("ver-a"));
  QCOMPARE(grA->path, pathA);
  const WellCurveRef *sp = findMnemonic(flipped, QStringLiteral("SP"));
  const WellCurveRef *rt = findMnemonic(flipped, QStringLiteral("RT"));
  QVERIFY(sp && rt);
  QVERIFY(!sp->canonical);
  QVERIFY(rt->canonical);
  QCOMPARE(rt->sourceVersionId, QStringLiteral("ver-b"));

  WellLogWarnings dupFilesWarnings;
  const QVector<WellLogFile> dupFiles =
      WellLogSet::wellLogFiles(&cat, dir.path(), QStringLiteral("well-dup"), &dupFilesWarnings);
  QCOMPARE(dupFiles.size(), 1);
  QCOMPARE(dupFiles.at(0).curveNames,
           QStringList({QStringLiteral("DEPT"), QStringLiteral("GR"), QStringLiteral("GR")}));
  QVERIFY(dupFilesWarnings.count >= 1);

  WellLogWarnings dupWarnings;
  const QVector<WellCurveRef> dupIndex =
      WellLogSet::wellCurveIndex(&cat, dir.path(), QStringLiteral("well-dup"), &dupWarnings);
  QVERIFY(dupWarnings.count >= 1);
  QCOMPARE(dupWarnings.messages, dupFilesWarnings.messages);
  QCOMPARE(dupIndex.size(), 2);
  const WellCurveRef *plain = nullptr;
  const WellCurveRef *hashed = nullptr;
  for (const WellCurveRef &ref : dupIndex)
  {
    QCOMPARE(ref.sourceVersionId, QStringLiteral("ver-dup"));
    if (ref.column == 1)
      plain = &ref;
    if (ref.column == 2)
      hashed = &ref;
  }
  QVERIFY(plain && hashed);
  QCOMPARE(plain->mnemonic, QStringLiteral("GR"));
  QVERIFY(hashed->mnemonic.contains(QLatin1Char('#')));
  QCOMPARE(hashed->mnemonic, QStringLiteral("GR#2"));
}

void TestWellLogSet::oracle6_skipsMissingUnparsedAndUnresolved()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString goodPath = writeLas(dir.filePath(QStringLiteral("good.las")),
                                    {QStringLiteral("DEPT"), QStringLiteral("GR")}, 1000.0, 2);
  const QString hiddenPath = writeLas(dir.filePath(QStringLiteral("hidden.las")),
                                      {QStringLiteral("DEPT"), QStringLiteral("SP")}, 1100.0, 2);
  const QString topsPath = writeLas(dir.filePath(QStringLiteral("tops.las")),
                                    {QStringLiteral("DEPT"), QStringLiteral("RT")}, 1200.0, 2);
  const QString missingPath = dir.filePath(QStringLiteral("missing.las"));
  const QString junkPath = dir.filePath(QStringLiteral("junk.txt"));
  QVERIFY(!goodPath.isEmpty() && !hiddenPath.isEmpty() && !topsPath.isEmpty());
  {
    QFile junk(junkPath);
    QVERIFY(junk.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QVERIFY(junk.write("this is not a las file\njust text\n") > 0);
  }
  QVERIFY(!QFileInfo(missingPath).exists());

  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
  QVERIFY2(addWell(cat, QStringLiteral("well-mix"), QStringLiteral("MIX"), &err), qPrintable(err));
  QVERIFY2(addWell(cat, QStringLiteral("well-none"), QStringLiteral("NONE"), &err), qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-mix"), QStringLiteral("ast-good"), QStringLiteral("ver-good"),
                   goodPath, 0, true, 1, false, true, QStringLiteral("well_log"), &err),
           qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-mix"), QStringLiteral("ast-miss"), QStringLiteral("ver-miss"),
                   missingPath, 1, false, 1, false, true, QStringLiteral("well_log"), &err),
           qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-mix"), QStringLiteral("ast-junk"), QStringLiteral("ver-junk"),
                   junkPath, 2, false, 1, false, true, QStringLiteral("well_log"), &err),
           qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-mix"), QStringLiteral("ast-hidden"), QStringLiteral("ver-hidden"),
                   hiddenPath, 0, true, 1, true, true, QStringLiteral("well_log"), &err),
           qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-mix"), QStringLiteral("ast-nover"), QString(),
                   QString(), 3, false, 1, false, false, QStringLiteral("well_log"), &err),
           qPrintable(err));

  QVERIFY2(seedLog(cat, QStringLiteral("well-none"), QStringLiteral("ast-unres"), QStringLiteral("ver-unres"),
                   hiddenPath, 0, true, 1, true, true, QStringLiteral("well_log"), &err),
           qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-none"), QStringLiteral("ast-tops"), QStringLiteral("ver-tops"),
                   topsPath, 0, true, 1, false, true, QStringLiteral("tops"), &err),
           qPrintable(err));

  WellLogWarnings fileWarnings;
  const QVector<WellLogFile> files =
      WellLogSet::wellLogFiles(&cat, dir.path(), QStringLiteral("well-mix"), &fileWarnings);
  WellLogWarnings indexWarnings;
  const QVector<WellCurveRef> index =
      WellLogSet::wellCurveIndex(&cat, dir.path(), QStringLiteral("well-mix"), &indexWarnings);
  QCOMPARE(files.size(), 1);
  QCOMPARE(files.at(0).path, goodPath);
  QCOMPARE(files.at(0).versionId, QStringLiteral("ver-good"));
  QCOMPARE(index.size(), 1);
  QCOMPARE(index.at(0).mnemonic, QStringLiteral("GR"));
  QCOMPARE(index.at(0).sourceVersionId, QStringLiteral("ver-good"));
  QVERIFY(fileWarnings.count >= 1);
  QCOMPARE(fileWarnings.count, indexWarnings.count);
  QCOMPARE(fileWarnings.messages, indexWarnings.messages);
  QCOMPARE(fileWarnings.count, 3);
  const QString blob = fileWarnings.messages.join(QLatin1Char('\n'));
  QVERIFY(blob.contains(missingPath));
  QVERIFY(blob.contains(QStringLiteral("文件不存在")));
  QVERIFY(blob.contains(junkPath));
  // junk.txt 由新文本曲线解析器拒收（.txt 不再回落 LAS 解析）——第二行
  // 列数与表头不一致即失败，断言该理由而非 LAS 时代的 "no curve definitions"。
  QVERIFY(blob.contains(QStringLiteral("数据列数与表头不一致")));
  QVERIFY(blob.contains(QStringLiteral("ast-nover")));
  QVERIFY(!blob.contains(hiddenPath));

  WellLogWarnings noneFiles;
  WellLogWarnings noneIndex;
  QCOMPARE(WellLogSet::wellLogFiles(&cat, dir.path(), QStringLiteral("well-none"), &noneFiles).size(), 0);
  QCOMPARE(WellLogSet::wellCurveIndex(&cat, dir.path(), QStringLiteral("well-none"), &noneIndex).size(), 0);
  QCOMPARE(noneFiles.count, 0);
  QCOMPARE(noneIndex.count, 0);
  QCOMPARE(noneFiles.messages.size(), 0);
  QCOMPARE(noneIndex.messages.size(), 0);
}

void TestWellLogSet::headerOnlyIndexStaysUnder200ms()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("fat.las"));
  {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    const QByteArray header =
        "~Version Information\n"
        " VERS. 2.0 : CWLS\n"
        " WRAP. NO : one line\n"
        "~Well Information Block\n"
        " STRT.M 1000.0 :\n"
        " STOP.M 1001.0 :\n"
        " STEP.M 1.0 :\n"
        " NULL. -999.25 :\n"
        " WELL. FAT :\n"
        "~Curve Information Block\n"
        " DEPT.M : DEPTH\n"
        " GR.GAPI : GR\n"
        "~A\n";
    QVERIFY(file.write(header) == header.size());
    const QByteArray garbage(2 * 1024 * 1024, 'x');
    QVERIFY(file.write(garbage) == garbage.size());
  }
  QVERIFY(QFileInfo(path).size() >= 2 * 1024 * 1024);

  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
  QVERIFY2(addWell(cat, QStringLiteral("well-fat"), QStringLiteral("FAT"), &err), qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-fat"), QStringLiteral("ast-fat"), QStringLiteral("ver-fat"),
                   path, 0, true, 1, false, true, QStringLiteral("well_log"), &err),
           qPrintable(err));

  QElapsedTimer timer;
  timer.start();
  const QVector<WellCurveRef> index =
      WellLogSet::wellCurveIndex(&cat, dir.path(), QStringLiteral("well-fat"), nullptr);
  const double ms = timer.nsecsElapsed() / 1.0e6;
  const QString msg = QStringLiteral("wellCurveIndex took %1 ms").arg(ms, 0, 'f', 3);
  QVERIFY2(ms < paleo::perfbudget::relaxedBudgetMs(200), qPrintable(msg));
  QCOMPARE(index.size(), 1);
  QCOMPARE(index.at(0).mnemonic, QStringLiteral("GR"));
  QCOMPARE(index.at(0).column, 1);
  QVERIFY(index.at(0).canonical);
}

void TestWellLogSet::closedCatalogWarnsOnceEmptyWellIdDoesNot()
{
  WellLogWarnings nullFiles;
  QCOMPARE(WellLogSet::wellLogFiles(nullptr, QString(), QStringLiteral("well-1"), &nullFiles).size(), 0);
  QCOMPARE(nullFiles.count, 1);
  QCOMPARE(nullFiles.messages, QStringList({QStringLiteral("catalog 未打开")}));
  WellLogWarnings nullIndex;
  QCOMPARE(WellLogSet::wellCurveIndex(nullptr, QString(), QStringLiteral("well-1"), &nullIndex).size(), 0);
  QCOMPARE(nullIndex.messages, nullFiles.messages);
  QCOMPARE(WellLogSet::wellLogFiles(nullptr, QString(), QStringLiteral("well-1"), nullptr).size(), 0);
  QCOMPARE(WellLogSet::wellCurveIndex(nullptr, QString(), QStringLiteral("well-1"), nullptr).size(), 0);

  DataCatalog closed;
  WellLogWarnings closedWarnings;
  QCOMPARE(WellLogSet::wellLogFiles(&closed, QString(), QStringLiteral("well-1"), &closedWarnings).size(), 0);
  QCOMPARE(closedWarnings.count, 1);
  QCOMPARE(closedWarnings.messages.at(0), QStringLiteral("catalog 未打开"));
  WellLogWarnings closedIndex;
  QCOMPARE(WellLogSet::wellCurveIndex(&closed, QString(), QStringLiteral("well-1"), &closedIndex).size(), 0);
  QCOMPARE(closedIndex.count, 1);

  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
  WellLogWarnings emptyFiles;
  QCOMPARE(WellLogSet::wellLogFiles(&cat, dir.path(), QString(), &emptyFiles).size(), 0);
  QCOMPARE(emptyFiles.count, 0);
  WellLogWarnings emptyIndex;
  QCOMPARE(WellLogSet::wellCurveIndex(&cat, dir.path(), QString(), &emptyIndex).size(), 0);
  QCOMPARE(emptyIndex.count, 0);

  QVERIFY2(addWell(cat, QStringLiteral("well-1"), QStringLiteral("W1"), &err), qPrintable(err));
  WellLogWarnings noLinkFiles;
  WellLogWarnings noLinkIndex;
  QCOMPARE(WellLogSet::wellLogFiles(&cat, dir.path(), QStringLiteral("well-1"), &noLinkFiles).size(), 0);
  QCOMPARE(WellLogSet::wellCurveIndex(&cat, dir.path(), QStringLiteral("well-1"), &noLinkIndex).size(), 0);
  QCOMPARE(noLinkFiles.count, 0);
  QCOMPARE(noLinkIndex.count, 0);
}

void TestWellLogSet::ordersByOrdinalVersionNumberThenVersionId()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
  QVERIFY2(addWell(cat, QStringLiteral("well-1"), QStringLiteral("W1"), &err), qPrintable(err));

  struct Spec
  {
    const char *id;
    int ordinal;
    int versionNumber;
    const char *versionId;
    bool primary;
  };
  const Spec specs[] = {
      {"c", 1, 1, "ver-c", false},
      {"a", 0, 2, "ver-a", false},
      {"d", 0, 1, "ver-d", false},
      {"b", 0, 1, "ver-b", true},
  };
  for (const Spec &spec : specs)
  {
    const QString path = writeLas(dir.filePath(QStringLiteral("ord-%1.las").arg(QLatin1String(spec.id))),
                                  {QStringLiteral("DEPT"), QStringLiteral("GR")}, 1000.0, 2);
    QVERIFY(!path.isEmpty());
    QVERIFY2(seedLog(cat, QStringLiteral("well-1"),
                     QStringLiteral("ast-%1").arg(QLatin1String(spec.id)),
                     QString::fromLatin1(spec.versionId), path, spec.ordinal, spec.primary,
                     spec.versionNumber, false, true, QStringLiteral("well_log"), &err),
             qPrintable(err));
  }

  const QVector<WellLogFile> files =
      WellLogSet::wellLogFiles(&cat, dir.path(), QStringLiteral("well-1"), nullptr);
  QCOMPARE(files.size(), 4);
  QCOMPARE(files.at(0).versionId, QStringLiteral("ver-b"));
  QCOMPARE(files.at(1).versionId, QStringLiteral("ver-d"));
  QCOMPARE(files.at(2).versionId, QStringLiteral("ver-a"));
  QCOMPARE(files.at(3).versionId, QStringLiteral("ver-c"));
  QCOMPARE(files.at(0).ordinal, 0);
  QCOMPARE(files.at(3).ordinal, 1);
}

void TestWellLogSet::readsCurrentVersionOnly()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString oldPath = writeLas(dir.filePath(QStringLiteral("old.las")),
                                   {QStringLiteral("DEPT"), QStringLiteral("GR")}, 1000.0, 2);
  const QString newPath = writeLas(dir.filePath(QStringLiteral("new.las")),
                                   {QStringLiteral("DEPT"), QStringLiteral("SP")}, 2000.0, 2);
  QVERIFY(!oldPath.isEmpty() && !newPath.isEmpty());

  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
  QVERIFY2(addWell(cat, QStringLiteral("well-1"), QStringLiteral("W1"), &err), qPrintable(err));
  CatalogAsset asset;
  asset.id = QStringLiteral("ast-1");
  asset.type = QStringLiteral("well_log");
  asset.format = QStringLiteral("las");
  asset.displayName = QStringLiteral("old.las");
  QVERIFY2(cat.addAsset(asset, &err), qPrintable(err));
  CatalogVersion older;
  older.id = QStringLiteral("ver-1");
  older.assetId = asset.id;
  older.stage = QStringLiteral("RAW");
  older.versionNumber = 1;
  older.managed = false;
  older.path = oldPath;
  older.fileName = QStringLiteral("old.las");
  QVERIFY2(cat.addVersion(older, &err), qPrintable(err));
  CatalogVersion newer;
  newer.id = QStringLiteral("ver-2");
  newer.assetId = asset.id;
  newer.stage = QStringLiteral("RAW");
  newer.versionNumber = 2;
  newer.managed = false;
  newer.path = newPath;
  newer.fileName = QStringLiteral("new.las");
  QVERIFY2(cat.addVersion(newer, &err), qPrintable(err));
  EntityAssetLink link;
  link.entityType = QStringLiteral("well");
  link.entityId = QStringLiteral("well-1");
  link.assetId = asset.id;
  link.role = QStringLiteral("well_log");
  link.isPrimary = true;
  link.ordinal = 0;
  QVERIFY2(cat.addLink(link, &err), qPrintable(err));

  WellLogWarnings warnings;
  const QVector<WellLogFile> files =
      WellLogSet::wellLogFiles(&cat, dir.path(), QStringLiteral("well-1"), &warnings);
  QCOMPARE(warnings.count, 0);
  QCOMPARE(files.size(), 1);
  QCOMPARE(files.at(0).versionId, QStringLiteral("ver-2"));
  QCOMPARE(files.at(0).path, newPath);
  QCOMPARE(files.at(0).curveNames, QStringList({QStringLiteral("DEPT"), QStringLiteral("SP")}));
  const QVector<WellCurveRef> index =
      WellLogSet::wellCurveIndex(&cat, dir.path(), QStringLiteral("well-1"), &warnings);
  QCOMPARE(warnings.count, 0);
  QCOMPARE(index.size(), 1);
  QCOMPARE(index.at(0).mnemonic, QStringLiteral("SP"));
  QCOMPARE(index.at(0).sourceVersionId, QStringLiteral("ver-2"));
  QVERIFY(findMnemonic(index, QStringLiteral("GR")) == nullptr);
}

void TestWellLogSet::doesNotElectPrimaryWhenMarkedFileIsMissing()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString pathB = writeLas(dir.filePath(QStringLiteral("fileB.las")),
                                 {QStringLiteral("DEPT"), QStringLiteral("GR")}, 1000.0, 2);
  const QString pathC = writeLas(dir.filePath(QStringLiteral("fileC.las")),
                                 {QStringLiteral("DEPT"), QStringLiteral("GR")}, 2000.0, 2);
  const QString missing = dir.filePath(QStringLiteral("gone.las"));
  QVERIFY(!pathB.isEmpty() && !pathC.isEmpty());

  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));
  QVERIFY2(addWell(cat, QStringLiteral("well-1"), QStringLiteral("W1"), &err), qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-1"), QStringLiteral("ast-a"), QStringLiteral("ver-a"),
                   missing, 0, true, 1, false, true, QStringLiteral("well_log"), &err),
           qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-1"), QStringLiteral("ast-b"), QStringLiteral("ver-b"),
                   pathB, 1, false, 1, false, true, QStringLiteral("well_log"), &err),
           qPrintable(err));
  QVERIFY2(seedLog(cat, QStringLiteral("well-1"), QStringLiteral("ast-c"), QStringLiteral("ver-c"),
                   pathC, 2, false, 1, false, true, QStringLiteral("well_log"), &err),
           qPrintable(err));

  WellLogWarnings warnings;
  const QVector<WellLogFile> files =
      WellLogSet::wellLogFiles(&cat, dir.path(), QStringLiteral("well-1"), &warnings);
  QCOMPARE(files.size(), 2);
  QCOMPARE(files.at(0).path, pathB);
  QCOMPARE(files.at(1).path, pathC);
  QVERIFY(!files.at(0).isPrimary);
  QVERIFY(!files.at(1).isPrimary);
  QVERIFY(warnings.count >= 1);
  QVERIFY(warnings.messages.join(QLatin1Char('\n')).contains(QStringLiteral("文件不存在")));

  const QVector<WellCurveRef> index =
      WellLogSet::wellCurveIndex(&cat, dir.path(), QStringLiteral("well-1"), &warnings);
  QCOMPARE(index.size(), 2);
  QVERIFY(findMnemonic(index, QStringLiteral("GR")) == nullptr);
  const QString aliasB = QStringLiteral("GR@") + QFileInfo(pathB).completeBaseName();
  const QString aliasC = QStringLiteral("GR@") + QFileInfo(pathC).completeBaseName();
  const WellCurveRef *b = findMnemonic(index, aliasB);
  const WellCurveRef *c = findMnemonic(index, aliasC);
  QVERIFY(b && c);
  QVERIFY(!b->canonical);
  QVERIFY(!c->canonical);
  QCOMPARE(b->sourceVersionId, QStringLiteral("ver-b"));
  QCOMPARE(c->sourceVersionId, QStringLiteral("ver-c"));
}

// B-02：legacy（LAS/DLIS/LIS）深度轴——未知非空单位（DM）必须与 readCurveTvd
// 同口径拒收（原样数值冒充米轴 = 10 倍错位），FT 换算，空单位沿用按米惯例。
void TestWellLogSet::mdAxisRejectsUnknownLegacyUnitAndScalesFeet()
{
  const auto makeCurves = [](const char *unit) {
    LasCurve depth;
    depth.name = QStringLiteral("DEPT");
    depth.unit = QString::fromLatin1(unit);
    depth.values = {1000.0, 1001.0, 1002.0};
    return QList<LasCurve>{depth};
  };
  WellCurveRef ref; // legacy 判据：format 空
  ref.path = QStringLiteral("/tmp/well.las");
  ref.indexBasis = QStringLiteral("MD");
  QString error;
  QVector<double> axis;

  QVERIFY(!WellLogSet::mdAxisInMetres(ref, makeCurves("DM"), &axis, &error));
  QVERIFY(!error.isEmpty());
  QVERIFY(error.contains(QStringLiteral("DM")));
  QVERIFY(axis.isEmpty());

  error.clear();
  QVERIFY(WellLogSet::mdAxisInMetres(ref, makeCurves("FT"), &axis, &error));
  QVERIFY(error.isEmpty());
  QCOMPARE(axis.size(), 3);
  QVERIFY(std::abs(axis.first() - 1000.0 * 0.3048) < 1e-9);

  error.clear();
  QVERIFY(WellLogSet::mdAxisInMetres(ref, makeCurves(""), &axis, &error));
  QVERIFY(error.isEmpty());
  QCOMPARE(axis.first(), 1000.0); // 空单位按米直通（legacy 惯例保持）

  error.clear();
  ref.format = QStringLiteral("text");
  QVERIFY(!WellLogSet::mdAxisInMetres(ref, makeCurves(""), &axis, &error)); // 非 legacy 空单位仍拒
  QVERIFY(!error.isEmpty());
}

// A-W3：快照/后台构建管线与 catalog 同步口径零漂移——snapshotWellLogLinks +
// curveIndexFromLinks 与 wellCurveIndex 逐字段一致；快照携带版本登记的
// sha/managed，后台结果组装不回查活 catalog；就绪判定与通道清单同口径。
void TestWellLogSet::snapshotLinksAndCurveIndexMatchCatalogPipeline()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QString err;
  QVERIFY2(cat.open(dir.path(), &err), qPrintable(err));

  CatalogEntity well;
  well.id = QStringLiteral("ent-1");
  well.entityType = QStringLiteral("well");
  well.name = QStringLiteral("W1");
  QVERIFY(cat.addEntity(well, &err));
  const QString las1 = writeLas(dir.filePath(QStringLiteral("a.las")),
                                {QStringLiteral("DEPT"), QStringLiteral("GR")}, 0., 4);
  const QString las2 = writeLas(dir.filePath(QStringLiteral("b.las")),
                                {QStringLiteral("DEPT"), QStringLiteral("GR"), QStringLiteral("DT")}, 0., 4);
  for (int i = 0; i < 2; ++i)
  {
    CatalogAsset asset;
    asset.id = QStringLiteral("ast-%1").arg(i);
    asset.type = QStringLiteral("well_log");
    asset.format = QStringLiteral("las");
    asset.displayName = QFileInfo(i ? las2 : las1).fileName();
    QVERIFY(cat.addAsset(asset, &err));
    CatalogVersion version;
    version.id = QStringLiteral("ver-%1").arg(i);
    version.assetId = asset.id;
    version.stage = QStringLiteral("RAW");
    version.versionNumber = 1;
    version.managed = false;
    version.path = i ? las2 : las1;
    version.fileName = asset.displayName;
    version.sha256 = QStringLiteral("cafe%1").arg(i);
    QVERIFY(cat.addVersion(version, &err));
    EntityAssetLink link;
    link.entityType = QStringLiteral("well");
    link.entityId = well.id;
    link.assetId = asset.id;
    link.role = QStringLiteral("well_log");
    link.isPrimary = i == 0;
    link.ordinal = i;
    QVERIFY(cat.addLink(link, &err));
  }

  const auto viaCatalog = WellLogSet::wellCurveIndex(&cat, dir.path(), well.id);
  const auto viaSnapshot = WellLogSet::curveIndexFromLinks(
      WellLogSet::snapshotWellLogLinks(&cat, dir.path(), well.id));
  QCOMPARE(viaCatalog.size(), viaSnapshot.size());
  QVERIFY(!viaSnapshot.isEmpty());
  for (int i = 0; i < viaCatalog.size(); ++i)
  {
    QCOMPARE(viaCatalog.at(i).mnemonic, viaSnapshot.at(i).mnemonic);
    QCOMPARE(viaCatalog.at(i).sourceVersionId, viaSnapshot.at(i).sourceVersionId);
    QCOMPARE(viaCatalog.at(i).path, viaSnapshot.at(i).path);
    QCOMPARE(viaCatalog.at(i).column, viaSnapshot.at(i).column);
    QCOMPARE(viaCatalog.at(i).canonical, viaSnapshot.at(i).canonical);
    QCOMPARE(viaCatalog.at(i).indexBasis, viaSnapshot.at(i).indexBasis);
    QCOMPARE(viaCatalog.at(i).format, viaSnapshot.at(i).format);
  }
  // 快照的 sha/managed 与版本登记一致（后台组装 SourceSpec 的输入）。
  const auto links = WellLogSet::snapshotWellLogLinks(&cat, dir.path(), well.id);
  QCOMPARE(links.size(), 2);
  for (const auto &link : links)
  {
    const CatalogVersion v = cat.versionById(link.versionId);
    QCOMPARE(link.sha256, v.sha256);
    QCOMPARE(link.managed, v.managed);
    QCOMPARE(link.hasStoredHeader, false); // 外链版本无登记表头（storedHeader 口径）
  }

  // 就绪判定：analysisReadiness 与 快照+computeReadiness 逐井一致。
  const auto readinessOld = paleo::analysisReadiness(&cat, dir.path());
  const auto readinessNew = paleo::computeReadiness(
      paleo::snapshotReadinessInputs(&cat), dir.path());
  QCOMPARE(readinessOld.size(), readinessNew.size());
  for (auto it = readinessOld.constBegin(); it != readinessOld.constEnd(); ++it)
  {
    const paleo::WellReadiness &other = readinessNew.value(it.key());
    QCOMPARE(it.value().hasCurves, other.hasCurves);
    QCOMPARE(it.value().tdUsable, other.tdUsable);
    QCOMPARE(it.value().hasTimeDepth, other.hasTimeDepth);
  }

  // 通道清单：同步 inventory 与 快照+buildInventory 同结果。
  const auto direct =
      paleo::crossplot::CrossplotSources::inventory(&cat, dir.path(), {});
  const auto staged = paleo::crossplot::CrossplotSources::buildInventory(
      paleo::crossplot::CrossplotSources::snapshotCatalog(&cat, dir.path(), {}));
  QCOMPARE(direct.size(), staged.sources.size());
  for (int i = 0; i < direct.size(); ++i)
  {
    QCOMPARE(direct.at(i).choice.id, staged.sources.at(i).choice.id);
    QCOMPARE(direct.at(i).choice.kind, staged.sources.at(i).choice.kind);
    QCOMPARE(direct.at(i).path, staged.sources.at(i).path);
    QCOMPARE(direct.at(i).sha256, staged.sources.at(i).sha256);
    QCOMPARE(direct.at(i).managed, staged.sources.at(i).managed);
  }
}

// A-W4：文件之间取消——取消谓词即屏障：第 1 个文件放行、此后取消，
// 第 2/3 个文件不启动（无进度回调），批次返回空；取消不毒化头缓存
//（同批完整重跑成功）。
void TestWellLogSet::warmCancelStopsBetweenFilesWithoutPoisoning()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  QVector<WellLogSet::WellLogLinkSnapshot> links;
  for (int i = 0; i < 3; ++i)
  {
    WellLogSet::WellLogLinkSnapshot link;
    link.assetId = QStringLiteral("ast-%1").arg(i);
    link.versionId = QStringLiteral("ver-%1").arg(i);
    link.path = writeLas(dir.filePath(QStringLiteral("f%1.las").arg(i)),
                         {QStringLiteral("DEPT"), QStringLiteral("GR")}, 0., 4);
    link.isPrimary = i == 0;
    link.ordinal = i;
    link.managed = false;
    links << link;
  }
  int checks = 0;
  QVector<QPair<int, int>> progress;
  const auto refs = WellLogSet::curveIndexFromLinks(
      links, nullptr,
      [&checks] { return ++checks > 1; },
      [&progress](int done, int total) { progress.append({done, total}); },
      nullptr);
  QVERIFY(refs.isEmpty());
  QVERIFY(progress.isEmpty());
  const auto full = WellLogSet::curveIndexFromLinks(links);
  QCOMPARE(full.size(), 3);
}

PALEO_QTEST_MAIN(TestWellLogSet)
#include "tst_welllogset.moc"
