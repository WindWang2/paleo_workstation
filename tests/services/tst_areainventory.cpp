// 层：测试壳
#include <QtTest>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QTextStream>
#include <paleo_data/service.h>

#include "../../src/catalog/datacatalog.h"
#include "../../src/io/areamodel.h"
#include "../../src/services/areainventory.h"

using namespace paleo::inventory;
using paleo::horizon::HorizonLevel;

namespace {
bool writeHorizonTxt(const QString &path, int ilMin, int ilMax, int ilStep,
                     int xlMin, int xlMax, int xlStep, double twtMs) {
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
    return false;
  QTextStream out(&f);
  for (int il = ilMin; il <= ilMax; il += ilStep) {
    for (int xl = xlMin; xl <= xlMax; xl += xlStep) {
      out << "INLINE : " << il << " XLINE : " << xl
          << " " << (350000.0 + il * 25.0)
          << " " << (2360000.0 + xl * 25.0)
          << " " << twtMs << "\n";
    }
  }
  return true;
}
bool registerSyntheticVolume(paleo::data::DataService &ds,
                             const QString &filePath,
                             const QString &volumeName,
                             int ilMin, int ilMax,
                             int xlMin, int xlMax,
                             long long &volumeId,
                             std::string &err) {
  const QByteArray payload = "SYNTHETIC_VOLUME_META";
  QFile dummy(filePath);
  if (!dummy.open(QIODevice::WriteOnly)) {
    err = "cannot write synthetic volume file";
    return false;
  }
  dummy.write(payload);
  dummy.close();
  const std::string sha = QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex().toStdString();

  paleo::data::ParsedFile parsed;
  parsed.path = filePath.toStdString();
  parsed.kind = "volume";
  parsed.status = "registered";
  paleo::data::SeismicVolume vol;
  vol.volumeName = volumeName.toStdString();
  vol.dataFile = parsed.path;
  vol.fileFormat = "segy";
  vol.geometry.traceCount = 1000;
  vol.geometry.inlineMin = ilMin;
  vol.geometry.inlineMax = ilMax;
  vol.geometry.crosslineMin = xlMin;
  vol.geometry.crosslineMax = xlMax;
  vol.sampling.sampleCount = 1500;
  vol.sampling.firstTime = 1500.0;
  vol.sampling.sampleInterval = 2.0;
  vol.sampling.timeUnit = "ms";
  vol.sampling.timeType = "TWT";
  parsed.volumes.push_back(vol);
  long long sourceId = 0;
  if (!ds.importPreparedFile(parsed.path, parsed.path,
                             QFileInfo(filePath).fileName().toStdString(),
                             sha, parsed, sourceId, err))
    return false;
  std::vector<paleo::data::DataEntry> vols;
  if (!ds.listData("volumes", 0, vols, err) || vols.empty())
    return false;
  volumeId = vols.back().id;
  return true;
}
} // namespace

class AreaInventoryTest : public QObject
{
  Q_OBJECT

private slots:
  void groupsPrimaryAndSecondaryByParentAndTwtOrder()
  {
    Horizon t70{1, {}, QStringLiteral("T70"), 100, HorizonLevel::Primary, {}, {}, 0, -1};
    Horizon t72{2, {}, QStringLiteral("T72"), 100, HorizonLevel::Primary, {}, {}, 0, -1};
    Horizon s1{3, {}, QStringLiteral("(70-72)1_charisma"), 100, HorizonLevel::Secondary, QStringLiteral("T70–T72"), {}, 1, 0};
    Horizon s4{4, {}, QStringLiteral("(70-72)4_charisma"), 100, HorizonLevel::Secondary, QStringLiteral("T70–T72"), {}, 4, 2};
    Horizon s7{5, {}, QStringLiteral("(70-72)7_charisma"), 100, HorizonLevel::Secondary, QStringLiteral("T70–T72"), {}, 7, 1};
    Horizon orphan{6, {}, QStringLiteral("(90-95)1_charisma"), 10, HorizonLevel::Secondary, {}, {}, 1, -1};

    const auto grouped = groupHorizonsByLevel({t70, s4, orphan, t72, s7, s1});
    QCOMPARE(grouped.primary.size(), 2);
    QCOMPARE(grouped.secondaryGroups.size(), 1);
    QCOMPARE(grouped.secondaryGroups.first().parentInterval, QStringLiteral("T70–T72"));
    QCOMPARE(grouped.secondaryGroups.first().horizons.size(), 3);
    // 按 twtOrder 排序（1 -> 7 -> 4），而非文件名尾号（1 -> 4 -> 7）
    QCOMPARE(grouped.secondaryGroups.first().horizons.at(0).name, QStringLiteral("(70-72)1_charisma"));
    QCOMPARE(grouped.secondaryGroups.first().horizons.at(1).name, QStringLiteral("(70-72)7_charisma"));
    QCOMPARE(grouped.secondaryGroups.first().horizons.at(2).name, QStringLiteral("(70-72)4_charisma"));
    QCOMPARE(grouped.secondaryGroups.first().horizons.at(1).displayName(), QStringLiteral("(70-72)7"));
    QCOMPARE(grouped.unresolvedSecondary.size(), 1);
    QCOMPARE(grouped.unresolvedSecondary.first().name, QStringLiteral("(90-95)1_charisma"));
  }

  void secondaryHorizonsOrderedByColocatedTwt()
  {
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString projectDir = tmp.path();
    const QString modelDir = paleo::area_model::directory(projectDir);
    QDir().mkpath(modelDir);

    const QString srcDir = projectDir + QStringLiteral("/src_horizons");
    QDir().mkpath(srcDir);
    QDir().mkpath(srcDir + QStringLiteral("/horizon_charisma"));
    QVERIFY(writeHorizonTxt(srcDir + QStringLiteral("/T70"), 100, 120, 2, 200, 220, 4, 2000.0));
    QVERIFY(writeHorizonTxt(srcDir + QStringLiteral("/T72"), 100, 120, 2, 200, 220, 4, 2600.0));
    // 故意让尾号 1 比尾号 4 更深，验证排序依据是共同格点 TWT 而非尾号。
    QVERIFY(writeHorizonTxt(srcDir + QStringLiteral("/horizon_charisma/(70-72)1_charisma"), 100, 120, 2, 200, 220, 4, 2400.0));
    QVERIFY(writeHorizonTxt(srcDir + QStringLiteral("/horizon_charisma/(70-72)4_charisma"), 100, 120, 2, 200, 220, 4, 2200.0));

    paleo::data::DataService ds;
    std::string err;
    const bool exists = QFileInfo::exists(modelDir + QStringLiteral("/data.sqlite"));
    QVERIFY2(exists ? ds.openProject(modelDir.toStdString(), err)
                    : ds.createProject(modelDir.toStdString(), "horizon-test", err),
             err.c_str());

    paleo::data::ImportOptions opts;
    opts.copySources = false;
    for (const QString &rel : {QStringLiteral("/T70"), QStringLiteral("/T72"),
                               QStringLiteral("/horizon_charisma/(70-72)1_charisma"),
                               QStringLiteral("/horizon_charisma/(70-72)4_charisma")}) {
      paleo::data::ImportReport report;
      QVERIFY2(ds.importFile((srcDir + rel).toStdString(), opts, report, err), err.c_str());
    }

    // 无地震体时如实兜底按 sourceIndex（1, 4）排序。
    const auto noVol = secondaryHorizonsByParent(projectDir, {QStringLiteral("T70"), QStringLiteral("T72")});
    QCOMPARE(noVol.value(QStringLiteral("T70–T72")),
             (QStringList{QStringLiteral("(70-72)1_charisma"), QStringLiteral("(70-72)4_charisma")}));

    // 注册同范围地震体后，按共同格点 TWT 自动排为浅→深（4, 1）。
    long long volumeId = 0;
    QVERIFY2(registerSyntheticVolume(ds, srcDir + QStringLiteral("/synthetic.sgy"),
                                     QStringLiteral("SYN"), 100, 120, 200, 220, volumeId, err),
             err.c_str());
    QVERIFY(volumeId > 0);

    const auto byTwt = secondaryHorizonsByParent(projectDir, {QStringLiteral("T70"), QStringLiteral("T72")});
    QCOMPARE(byTwt.value(QStringLiteral("T70–T72")),
             (QStringList{QStringLiteral("(70-72)4_charisma"), QStringLiteral("(70-72)1_charisma")}));

    DataCatalog catalog;
    QString catErr;
    QVERIFY2(catalog.open(projectDir, &catErr), qPrintable(catErr));
    const auto inv = readAreaInventory(catalog);
    QVERIFY(inv.has_value());
    const auto grouped = groupHorizonsByLevel(inv->horizons);
    QCOMPARE(grouped.primary.size(), 2);
    QCOMPARE(grouped.secondaryGroups.size(), 1);
    QCOMPARE(grouped.secondaryGroups.first().horizons.at(0).name, QStringLiteral("(70-72)4_charisma"));
    QCOMPARE(grouped.secondaryGroups.first().horizons.at(0).twtOrder, 0);
    QCOMPARE(grouped.secondaryGroups.first().horizons.at(1).name, QStringLiteral("(70-72)1_charisma"));
    QCOMPARE(grouped.secondaryGroups.first().horizons.at(1).twtOrder, 1);
  }

  void realHorizonHierarchyValidationWhenRequested()
  {
    const QString dataRoot = qEnvironmentVariable("PALEO_REAL_HORIZON_VALIDATION_DIR");
    if (dataRoot.isEmpty())
      QSKIP("[data] Set PALEO_REAL_HORIZON_VALIDATION_DIR to run read-only D: validation");

    const QString l1Dir = dataRoot + QStringLiteral("/New_horizom");
    const QString l2Dir = dataRoot + QStringLiteral("/horizon_charisma");
    QVERIFY2(QDir(l1Dir).exists(), qPrintable(l1Dir));
    QVERIFY2(QDir(l2Dir).exists(), qPrintable(l2Dir));

    const QString tempRoot = qEnvironmentVariable("PALEO_REAL_HORIZON_TEMP_PROJECT");
    QTemporaryDir fallbackTmp;
    const QString projectDir = tempRoot.isEmpty() ? fallbackTmp.path() : tempRoot;
    const QString modelDir = paleo::area_model::directory(projectDir);
    QDir().mkpath(modelDir);

    paleo::data::DataService ds;
    std::string err;
    const bool exists = QFileInfo::exists(modelDir + QStringLiteral("/data.sqlite"));
    QVERIFY2(exists ? ds.openProject(modelDir.toStdString(), err)
                    : ds.createProject(modelDir.toStdString(), "horizon-test", err),
             err.c_str());

    QElapsedTimer timer;
    timer.start();
    paleo::data::ImportOptions opts;
    opts.copySources = false;
    opts.parserThreads = 1;

    const auto l1Files = QDir(l1Dir).entryInfoList(QDir::Files, QDir::Name);
    const auto l2Files = QDir(l2Dir).entryInfoList(QDir::Files, QDir::Name);
    const bool skipImport = qEnvironmentVariableIntValue("PALEO_REAL_HORIZON_SKIP_IMPORT") != 0;
    const QString l1FilterRaw = qEnvironmentVariable("PALEO_REAL_HORIZON_L1_LIST");
    const QString l2FilterRaw = qEnvironmentVariable("PALEO_REAL_HORIZON_L2_LIST");
    const QStringList l1Filter = l1FilterRaw.isEmpty() ? QStringList{} : l1FilterRaw.split(QLatin1Char(','), Qt::SkipEmptyParts);
    const QStringList l2Filter = l2FilterRaw.isEmpty() ? QStringList{} : l2FilterRaw.split(QLatin1Char(','), Qt::SkipEmptyParts);
    const int maxL2 = qEnvironmentVariableIntValue("PALEO_REAL_HORIZON_MAX_L2");
    int importedL1 = 0, importedL2 = 0;
    if (!skipImport) {
      for (const auto &fi : l1Files) {
        if (!l1Filter.isEmpty() && !l1Filter.contains(fi.fileName()))
          continue;
        paleo::data::ImportReport r;
        QElapsedTimer ftimer;
        ftimer.start();
        QVERIFY2(ds.importFile(fi.absoluteFilePath().toStdString(), opts, r, err), err.c_str());
        ++importedL1;
        qInfo() << "IMPORT L1" << fi.fileName() << "ms=" << ftimer.elapsed() << "parse=" << r.parseMs << "store=" << r.storeMs;
      }
      for (const auto &fi : l2Files) {
        if (!l2Filter.isEmpty() && !l2Filter.contains(fi.fileName()))
          continue;
        if (l2Filter.isEmpty() && maxL2 > 0 && importedL2 >= maxL2)
          break;
        paleo::data::ImportReport r;
        QElapsedTimer ftimer;
        ftimer.start();
        QVERIFY2(ds.importFile(fi.absoluteFilePath().toStdString(), opts, r, err), err.c_str());
        ++importedL2;
        qInfo() << "IMPORT L2" << fi.fileName() << "ms=" << ftimer.elapsed() << "parse=" << r.parseMs << "store=" << r.storeMs;
      }
    }
    const qint64 totalImportMs = timer.elapsed();

    // 若提供真实 SEG-Y 路径则仅只读登记元数据，否则写入同范围合成体元数据以运行框架与剖面读取校验。
    const QString sgyPath = qEnvironmentVariable("PALEO_REAL_HORIZON_SGY");
    long long volumeId = 0;
    {
      std::vector<paleo::data::DataEntry> existingVols;
      if (ds.listData("volumes", 0, existingVols, err) && !existingVols.empty())
        volumeId = existingVols.front().id;
    }
    if (!volumeId && !sgyPath.isEmpty() && QFileInfo::exists(sgyPath)) {
      paleo::data::ImportReport r;
      QVERIFY2(ds.importFile(sgyPath.toStdString(), opts, r, err), err.c_str());
      std::vector<paleo::data::DataEntry> vols;
      QVERIFY2(ds.listData("volumes", 0, vols, err), err.c_str());
      if (!vols.empty())
        volumeId = vols.front().id;
    }
    if (!volumeId) {
      QVERIFY2(registerSyntheticVolume(ds, projectDir + QStringLiteral("/survey_meta.sgy"),
                                       QStringLiteral("XJ30_META"), 1200, 4500, 3000, 5500,
                                       volumeId, err), err.c_str());
    }

    int expectedL1 = 0, expectedL2 = 0;
    {
      std::vector<paleo::data::DataEntry> hlist;
      QVERIFY2(ds.listData("horizons", 0, hlist, err), err.c_str());
      for (const auto &e : hlist) {
        if (paleo::horizon::classifyHorizonLevel(QString::fromUtf8(e.name)) == HorizonLevel::Secondary)
          ++expectedL2;
        else
          ++expectedL1;
      }
    }
    qInfo() << "DB_COUNTS primary=" << expectedL1 << "secondary=" << expectedL2;

    if (qEnvironmentVariableIntValue("PALEO_REAL_HORIZON_IMPORT_ONLY") != 0)
      return;

    timer.restart();
    paleo::data::SeismicStratigraphyBuildOptions fwOpts;
    fwOpts.materializeWellTracks = false;
    paleo::data::SeismicStratigraphyBuildReport fwReport;
    const bool fwOk = ds.buildSeismicStratigraphicFramework(fwOpts, fwReport, err);
    const qint64 fwMs = timer.elapsed();
    qInfo() << "FRAMEWORK ok=" << fwOk << "ms=" << fwMs << "err=" << QString::fromStdString(err)
            << "boundaries=" << fwReport.horizonCount << "intervals=" << fwReport.intervalCount;
    QVERIFY2(fwOk, err.c_str());
    QCOMPARE(fwReport.horizonCount, expectedL1);

    timer.restart();
    DataCatalog catalog;
    QString catErr;
    QVERIFY2(catalog.open(projectDir, &catErr), qPrintable(catErr));
    const auto inv = readAreaInventory(catalog);
    const qint64 invMs = timer.elapsed();
    QVERIFY(inv.has_value());
    const auto grouped = groupHorizonsByLevel(inv->horizons);
    qInfo() << "INVENTORY ms=" << invMs << "primary=" << grouped.primary.size()
            << "groups=" << grouped.secondaryGroups.size()
            << "unresolved=" << grouped.unresolvedSecondary.size();
    QCOMPARE(grouped.primary.size(), expectedL1);
    for (const auto &g : grouped.secondaryGroups) {
      QStringList names;
      for (const auto &h : g.horizons)
        names.append(QStringLiteral("%1(#%2)").arg(h.displayName()).arg(h.twtOrder));
      qInfo() << "GROUP" << g.parentInterval << "=>" << names.join(QStringLiteral(" < "));
    }

    paleo::data::SectionHorizonQuery q1;
    q1.volumeId = volumeId;
    q1.includeSecondary = false;
    q1.interpolationRadius = 4;
    q1.undeclaredTimeUnit = "ms";
    q1.undeclaredTimeType = "TWT";
    for (int xl = 3600; xl <= 4400; xl += 4)
      q1.columns.push_back({2800, xl, true});
    paleo::data::SectionHorizonResult r1, r2;
    timer.restart();
    QVERIFY2(ds.readSectionHorizons(q1, r1, err), err.c_str());
    const qint64 readL1Ms = timer.elapsed();
    q1.includeSecondary = true;
    timer.restart();
    QVERIFY2(ds.readSectionHorizons(q1, r2, err), err.c_str());
    const qint64 readL2Ms = timer.elapsed();

    int r1Sec = 0, r2Sec = 0;
    for (const auto &c : r1.curves) if (c.level == 2) ++r1Sec;
    for (const auto &c : r2.curves) if (c.level == 2) ++r2Sec;
    QCOMPARE(r1Sec, 0);
    if (expectedL2 > 0)
      QVERIFY(r2Sec > 0);
    QCOMPARE(r1.bands.size(), r2.bands.size());

    const QFileInfo dbInfo(modelDir + QStringLiteral("/data.sqlite"));
    qInfo() << "SUMMARY importedL1=" << importedL1 << "importedL2=" << importedL2
            << "totalPrimary=" << expectedL1 << "totalSecondary=" << expectedL2
            << "totalImportMs=" << totalImportMs
            << "dbMB=" << (dbInfo.size() / (1024.0 * 1024.0))
            << "readL1Curves=" << r1.curves.size() << "readL1Bands=" << r1.bands.size() << "readL1Ms=" << readL1Ms
            << "readL2Curves=" << r2.curves.size() << "readL2Sec=" << r2Sec << "readL2Bands=" << r2.bands.size() << "readL2Ms=" << readL2Ms;
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(AreaInventoryTest)
#include "tst_areainventory.moc"
