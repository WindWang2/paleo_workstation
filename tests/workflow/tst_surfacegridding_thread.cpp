// 层：测试
// #122：网格化 worker 不得跨线程写活 catalog——stage/commit 回到 catalog 所属线程。
#include "../support/paleo_qtest_batch.h"
#include "catalog/datacatalog.h"
#include "metadata/constraintstore.h"
#include "workflow/surfacegridding.h"

#include <QDir>
#include <QFileInfo>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QtTest>

namespace
{
QByteArray planeScatter()
{
  QByteArray t;
  for (int j = 0; j <= 4; ++j)
    for (int i = 0; i <= 4; ++i)
      t += QByteArray::number(i * 100.0) + ' ' + QByteArray::number(j * 100.0) + ' ' +
           QByteArray::number(1000.0 + i * 2.0 + j) + '\n';
  return t;
}

int griddedVersions(const DataCatalog &cat, QString *path)
{
  int n = 0;
  for (const CatalogVersion &v : cat.versions())
    if (v.assetId.contains(QLatin1String("gridded_surface")) ||
        v.path.contains(QLatin1String("GRID_")))
    {
      ++n;
      if (path)
        *path = cat.versionFilePath(v);
    }
  return n;
}

int leftoverGridStaging(const QString &projectDir)
{
  return QDir(QDir(projectDir).filePath(QStringLiteral("artifacts/staging")))
      .entryList({QStringLiteral("grid-*")}, QDir::Dirs | QDir::NoDotAndDotDot)
      .size();
}
} // namespace

class TestSurfaceGriddingThread : public QObject
{
  Q_OBJECT
  private slots:
  void workerThreadRegistersOnOwnerThread();
  void sameThreadRegistersInline();
  void edgeAlignedBarrierIsConsumedByGriddingMask();
  void volumeReportCsvKeepsUnitAndValue(); // #1086
  void staleGenerationDropsQueuedPublish(); // #1106
  void unsafeHorizonNameIsSanitizedInManagedRaster(); // #1106
};

void TestSurfaceGriddingThread::workerThreadRegistersOnOwnerThread()
{
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  QString err;
  DataCatalog cat;
  QVERIFY2(cat.open(tmp.path(), &err), qPrintable(err));
  SurfaceGriddingWorkflow wf(nullptr);
  wf.setCatalog(&cat, tmp.path());
  QSignalSpy ready(&wf, &SurfaceGriddingWorkflow::rasterReady);
  QSignalSpy failed(&wf, &SurfaceGriddingWorkflow::griddingFailed);
  DataCatalog::resetThreadViolationCount();

  QString workerErr = QStringLiteral("not run");
  SurfaceGriddingWorkflow::Options opt;
  opt.cellSize = 50.0;
  opt.useBarriers = false;
  const QByteArray text = planeScatter();
  QThread *worker = QThread::create(
      [&]
      {
        SurfaceGriddingWorkflow::Outcome o;
        workerErr = wf.gridHorizonText(QStringLiteral("H1"), text, opt, nullptr, nullptr, &o);
      });
  worker->start();
  QVERIFY(worker->wait(60000));
  delete worker;
  QCOMPARE(workerErr, QString());
  // worker 期间 catalog 未被跨线程读写。
  QCOMPARE(DataCatalog::threadViolationCount(), 0);
  // 登记排队在 owner 线程执行。
  QTRY_COMPARE(ready.count(), 1);
  QCOMPARE(failed.count(), 0);
  QCOMPARE(DataCatalog::threadViolationCount(), 0);
  QString managed;
  QCOMPARE(griddedVersions(cat, &managed), 1);
  QVERIFY(QFileInfo::exists(managed));
  QCOMPARE(QFileInfo(ready.at(0).at(1).toString()).canonicalFilePath(),
           QFileInfo(managed).canonicalFilePath());
  QCOMPARE(leftoverGridStaging(tmp.path()), 0);

  // 落盘：重开后版本仍在。
  DataCatalog re;
  QVERIFY2(re.open(tmp.path(), &err), qPrintable(err));
  QCOMPARE(griddedVersions(re, nullptr), 1);
}

void TestSurfaceGriddingThread::sameThreadRegistersInline()
{
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  QString err;
  DataCatalog cat;
  QVERIFY2(cat.open(tmp.path(), &err), qPrintable(err));
  SurfaceGriddingWorkflow wf(nullptr);
  wf.setCatalog(&cat, tmp.path());
  QSignalSpy ready(&wf, &SurfaceGriddingWorkflow::rasterReady);
  SurfaceGriddingWorkflow::Options opt;
  opt.cellSize = 50.0;
  opt.useBarriers = false;
  SurfaceGriddingWorkflow::Outcome o;
  QCOMPARE(wf.gridHorizonText(QStringLiteral("H1"), planeScatter(), opt, nullptr, nullptr, &o),
           QString());
  QCOMPARE(ready.count(), 1); // 同线程同步登记
  QVERIFY(!o.assetId.isEmpty());
  QVERIFY(!o.versionId.isEmpty());
  QVERIFY(QFileInfo::exists(o.tifPath));
  QCOMPARE(griddedVersions(cat, nullptr), 1);
  QCOMPARE(leftoverGridStaging(tmp.path()), 0);
}

// full-audit F5：贴计算域右缘（x==xMax）的打断线必须被网格化 mask 消费。
// planeScatter 的域是 [0,400]²、cellSize=50（8×8 格）；计划侧闭矩形契约
// 接受该线（segmentTouchesRect），旧「半格采样 + 半开 floor 判格」在 x==xMax
// 恒落格外——0 格标记、回执翻 outside_compute_domain，与三引擎闭契约相反。
// supercover 契约把贴边点 clamp 进最后一列，barrierCells > 0。
void TestSurfaceGriddingThread::edgeAlignedBarrierIsConsumedByGriddingMask()
{
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  QString err;
  const QString gpkg = tmp.filePath(QStringLiteral("constraints.gpkg"));
  {
    ConstraintStore store(gpkg);
    QVERIFY2(store.append(QStringLiteral("H1"), QStringLiteral("edge"),
                          QStringLiteral("LINESTRING(400 0, 400 400)"),
                          QStringLiteral("break_line"), 0, &err),
             qPrintable(err));
  }
  DataCatalog cat;
  QVERIFY2(cat.open(tmp.path(), &err), qPrintable(err));
  SurfaceGriddingWorkflow wf(nullptr);
  wf.setCatalog(&cat, tmp.path());
  wf.setBarrierSource(gpkg);
  SurfaceGriddingWorkflow::Options opt;
  opt.cellSize = 50.0;
  opt.useBarriers = true;
  SurfaceGriddingWorkflow::Outcome o;
  QCOMPARE(wf.gridHorizonText(QStringLiteral("H1"), planeScatter(), opt, nullptr, nullptr, &o),
           QString());
  QVERIFY2(o.barrierCells > 0,
           "edge-aligned barrier must rasterize into the last column (closed-domain contract)");
}

void TestSurfaceGriddingThread::volumeReportCsvKeepsUnitAndValue()
{
  SurfaceGriddingWorkflow::VolumeReport r;
  r.cells = 4;
  r.nullCells = 1;
  r.positiveCells = 2;
  r.negativeCells = 1;
  r.cellArea = 25.0;
  r.area = 75.0;
  r.volume = 150.0;
  r.absVolume = 200.0;
  r.minThickness = 1.5;
  r.maxThickness = 8.0;
  r.meanThickness = 4.0;
  for (const auto &unit : {QStringLiteral("m"), QStringLiteral("ft")}) {
    r.linearUnit = unit;
    const QString csv = r.csv();
    QVERIFY2(csv.contains(QStringLiteral("cell_area_%1_2,25\n").arg(unit)), qPrintable(csv));
    QVERIFY2(csv.contains(QStringLiteral("area_%1_2,75\n").arg(unit)), qPrintable(csv));
    QVERIFY2(csv.contains(QStringLiteral("volume_z_units_times_area_%1_2,150\n").arg(unit)),
             qPrintable(csv));
    QVERIFY2(csv.contains(QStringLiteral("abs_volume_z_units_times_area_%1_2,200\n").arg(unit)),
             qPrintable(csv));
    QVERIFY(!csv.contains(QStringLiteral("cell_area_25_2,25")));
  }
}


void TestSurfaceGriddingThread::staleGenerationDropsQueuedPublish()
{
  QTemporaryDir first;
  QTemporaryDir second;
  QVERIFY(first.isValid());
  QVERIFY(second.isValid());
  QString err;
  DataCatalog catA;
  DataCatalog catB;
  QVERIFY2(catA.open(first.path(), &err), qPrintable(err));
  QVERIFY2(catB.open(second.path(), &err), qPrintable(err));
  SurfaceGriddingWorkflow wf(nullptr);
  wf.setCatalog(&catA, first.path());
  QSignalSpy ready(&wf, &SurfaceGriddingWorkflow::rasterReady);
  QSignalSpy failed(&wf, &SurfaceGriddingWorkflow::griddingFailed);
  SurfaceGriddingWorkflow::Options opt;
  opt.cellSize = 50.0;
  opt.useBarriers = false;
  const QByteArray text = planeScatter();
  QString workerErr = QStringLiteral("not run");
  QThread *worker = QThread::create(
      [&]
      {
        SurfaceGriddingWorkflow::Outcome o;
        workerErr = wf.gridHorizonText(QStringLiteral("H1"), text, opt, nullptr, nullptr, &o);
      });
  worker->start();
  QVERIFY(worker->wait(60000));
  delete worker;
  QCOMPARE(workerErr, QString());
  // 登记仍在 catalog 线程队列：先换工程，再泵事件，旧结果不得写入新目录。
  wf.setCatalog(&catB, second.path());
  QTRY_VERIFY(failed.count() >= 1 || ready.count() >= 1);
  QCOMPARE(ready.count(), 0);
  QVERIFY(failed.count() >= 1);
  QVERIFY(failed.at(0).at(1).toString().contains(QStringLiteral("工程已切换")));
  QCOMPARE(griddedVersions(catA, nullptr), 0);
  QCOMPARE(griddedVersions(catB, nullptr), 0);
  QCOMPARE(leftoverGridStaging(first.path()), 0);
  QCOMPARE(leftoverGridStaging(second.path()), 0);
}

void TestSurfaceGriddingThread::unsafeHorizonNameIsSanitizedInManagedRaster()
{
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  QString err;
  DataCatalog cat;
  QVERIFY2(cat.open(tmp.path(), &err), qPrintable(err));
  SurfaceGriddingWorkflow wf(nullptr);
  wf.setCatalog(&cat, tmp.path());
  QSignalSpy ready(&wf, &SurfaceGriddingWorkflow::rasterReady);
  SurfaceGriddingWorkflow::Options opt;
  opt.cellSize = 50.0;
  opt.useBarriers = false;
  SurfaceGriddingWorkflow::Outcome o;
  QCOMPARE(wf.gridHorizonText(QStringLiteral("T4/../x"), planeScatter(), opt, nullptr, nullptr, &o),
           QString());
  QCOMPARE(ready.count(), 1);
  QString managed;
  QCOMPARE(griddedVersions(cat, &managed), 1);
  QVERIFY(QFileInfo::exists(managed));
  QVERIFY2(!managed.contains(QStringLiteral("..")), qPrintable(managed));
  const QString name = QFileInfo(managed).fileName();
  QVERIFY2(name.startsWith(QStringLiteral("GRID_")) && name.endsWith(QStringLiteral("_MINCURV.tif")),
           qPrintable(name));
  QVERIFY(!name.contains(QLatin1Char('/')));
}

PALEO_QTEST_GUILESS_MAIN( TestSurfaceGriddingThread )
#include "tst_surfacegridding_thread.moc"
