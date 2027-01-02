// 层：测试壳（被测对象为 services 层体传播任务编排）
// goal/horizon-3d 服务面：
//  · 单种子 → 整层位面（线号/TWT 域映射、IL 覆盖、QC 报告）
//  · 取消语义（无半成品发布）/ 顶替语义（前者静默丢弃、后者生效）
//  · 空态如实报因（无体/无种子/线号不在体/内存超限）
//  · 派生资产登记 roundtrip（DERIVED 锚源体版本 + GeoTIFF 上图声明）
//  · 直接成格保留空洞（不 IDW 填洞）
//  · 内存比率门（VmHWM 增量 ≤ 工作集上界倍数，不测绝对值）+
//    计算比率门（传播 ≤ N×(剖面数×切片提取基线)，禁绝对墙钟）
#include "../support/paleo_qtest_batch.h"
#include <QtTest>
#include <QCoreApplication>
#include <QTemporaryDir>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSignalSpy>
#include <QtEndian>

#include <cmath>
#include <cstring>
#include <numbers>
#include <vector>

#include "catalog/datacatalog.h"
#include "domain/seismic/sgyvolume.h"
#include "services/paleotaskservice.h"
#include "services/seismictaskservice.h"

using seismic::SeismicTaskService;
using seismic::SeismicPick;

namespace
{

// 合成倾斜事件体（标准字位 188/192；IL/XL 号从 1000/2000 起——验证线号域
// 映射，非 0 基索引）。峰位 peak(il,xl) = 40 + ilIdx + xlIdx（Ricker 35Hz，
// 波形半宽 ~14 样 ≥ 相关窗；斜率 1+1 保证最大测网角峰 40+191+199=430 <
// 512 采样，波形完整不裁边——全覆盖可期）。
bool writeDippingSegy(const QString &path, int nIl, int nXl, int ns, int dt)
{
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly))
    return false;
  f.write(QByteArray(3200, ' '));
  QByteArray binHdr(400, 0);
  qToBigEndian<qint16>(dt, reinterpret_cast<uchar *>(binHdr.data()) + 16);
  qToBigEndian<qint16>(ns, reinterpret_cast<uchar *>(binHdr.data()) + 20);
  qToBigEndian<qint16>(5, reinterpret_cast<uchar *>(binHdr.data()) + 24);
  f.write(binHdr);
  const double dtSec = dt / 1e6;
  const double a2 = std::pow(std::numbers::pi * 35.0 * dtSec, 2);
  for (int i = 0; i < nIl; ++i)
    for (int j = 0; j < nXl; ++j)
    {
      QByteArray trHdr(240, 0);
      qToBigEndian<qint32>(i * nXl + j + 1, reinterpret_cast<uchar *>(trHdr.data()) + 0);
      qToBigEndian<qint32>(1000 + i, reinterpret_cast<uchar *>(trHdr.data()) + 188);
      qToBigEndian<qint32>(2000 + j, reinterpret_cast<uchar *>(trHdr.data()) + 192);
      qToBigEndian<qint16>(ns, reinterpret_cast<uchar *>(trHdr.data()) + 114);
      qToBigEndian<qint16>(dt, reinterpret_cast<uchar *>(trHdr.data()) + 116);
      f.write(trHdr);
      QByteArray samples(ns * 4, 0);
      const double peak = 40.0 + i + j;
      for (int k = 0; k < ns; ++k)
      {
        const double t = k - peak;
        const float v = float((1.0 - 2.0 * a2 * t * t) * std::exp(-a2 * t * t));
        quint32 raw;
        std::memcpy(&raw, &v, 4);
        qToBigEndian<quint32>(raw, reinterpret_cast<uchar *>(samples.data()) + k * 4);
      }
      f.write(samples);
    }
  f.close();
  return true;
}

// VmHWM（KB）——峰值常驻集高水位，单调不减；Linux 专用。
qint64 peakRssKb()
{
  QFile status(QStringLiteral("/proc/self/status"));
  if (!status.open(QIODevice::ReadOnly))
    return -1;
  const QByteArray blob = status.readAll();
  const int at = blob.indexOf("VmHWM:");
  if (at < 0)
    return -1;
  return blob.mid(at + 6).trimmed().split(' ').first().toLongLong();
}

} // namespace

class TestHorizonTrackSvc : public QObject
{
  Q_OBJECT

  QTemporaryDir tempDir_;
  QString smallSgy_;
  QString bigSgy_;   // RSS/比率门夹具（体量 ≫ 滑窗工作集）
  QString slowSgy_;  // 顶替夹具（在途窗口足够宽）
  std::shared_ptr<seismic::SgyVolume> smallVol_;
  std::shared_ptr<seismic::SgyVolume> bigVol_;
  std::shared_ptr<seismic::SgyVolume> slowVol_;

  std::shared_ptr<seismic::SgyVolume> loadVolume(const QString &path)
  {
    auto vol = std::make_shared<seismic::SgyVolume>();
    std::string err;
    if (!vol->Load(path.toStdString(), err))
      return nullptr;
    return vol;
  }

  struct RunOutcome
  {
    bool finished = false;
    bool ok = false;
    QList<SeismicPick> picks;
    seismic::SeismicTrackReport report;
    QString error;
    QVector<int> percents;
    PaleoTask *task = nullptr;
  };

  RunOutcome runProp(seismic::SeismicTaskService &svc,
                     std::shared_ptr<const seismic::SgyVolume> volume,
                     const seismic::SeismicTaskService::VolumePropagationRequest &req,
                     int timeoutMs = 120000)
  {
    auto out = std::make_shared<RunOutcome>();
    PaleoTask *task = svc.startVolumePropagation(
        volume, req,
        [out](bool ok, const QList<SeismicPick> &picks,
               const seismic::SeismicTrackReport &report, const QString &error) {
          out->finished = true;
          out->ok = ok;
          out->picks = picks;
          out->report = report;
          out->error = error;
        });
    if (!task)
    {
      // 同步拒绝路径：回调已同步发出（finished 由调用方断言）
      out->task = nullptr;
      return *out;
    }
    out->task = task;
    QSignalSpy changedSpy(task, &PaleoTask::changed);
    QObject::connect(task, &PaleoTask::changed,
                     [out, task]() { out->percents.append(task->percent()); });
    QSignalSpy finishedSpy(task, &PaleoTask::finished);
    if (!finishedSpy.wait(timeoutMs))
    {
      task->requestCancel();
      return *out; // 超时：finished=false
    }
    QCoreApplication::processEvents(); // 排队回调投递
    return *out;
  }

  static seismic::SeismicTaskService::VolumePropagationRequest seedRequest(
      int seedInline, int seedXline, int seedSample)
  {
    seismic::SeismicTaskService::VolumePropagationRequest req;
    req.seedInline = seedInline;
    req.seeds.append({seedXline, seedSample});
    req.windowSamples = 24;
    req.maxSearchSamples = 12;
    req.correlationThreshold = 0.6;
    req.interpreter = QStringLiteral("svc-test");
    req.horizonName = QStringLiteral("H3D");
    return req;
  }

  // 解析峰：40 + (il-1000) + (xl-2000)
  static int analyticPeak(int il, int xl)
  {
    return 40 + (il - 1000) + (xl - 2000);
  }

private slots:
  void initTestCase()
  {
    QVERIFY(tempDir_.isValid());
    smallSgy_ = tempDir_.filePath(QStringLiteral("dip_small.sgy"));
    bigSgy_ = tempDir_.filePath(QStringLiteral("dip_big.sgy"));
    slowSgy_ = tempDir_.filePath(QStringLiteral("dip_slow.sgy"));
    QVERIFY(writeDippingSegy(smallSgy_, 8, 24, 256, 2000));
    QVERIFY(writeDippingSegy(bigSgy_, 192, 200, 512, 2000));
    QVERIFY(writeDippingSegy(slowSgy_, 48, 400, 512, 2000));
    smallVol_ = loadVolume(smallSgy_);
    bigVol_ = loadVolume(bigSgy_);
    slowVol_ = loadVolume(slowSgy_);
    QVERIFY(smallVol_ && smallVol_->IsLoaded());
    QVERIFY(bigVol_ && bigVol_->IsLoaded());
    QVERIFY(slowVol_ && slowVol_->IsLoaded());
  }

  // Oracle#1：合成体单种子 → 整层位面（线号/TWT 域映射 + IL 覆盖 + QC）
  void singleSeedFullCoverage()
  {
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    auto req = seedRequest(1004, 2012, analyticPeak(1004, 2012));
    req.startTimeMs = 40.0; // 记录延迟入 TWT（#146 域映射）
    const RunOutcome out = runProp(svc, smallVol_, req);
    QVERIFY2(out.finished, "任务未完成");
    QVERIFY2(out.ok, qPrintable(out.error));
    QCOMPARE(int(out.picks.size()), 8 * 24); // 全覆盖
    QCOMPARE(out.report.coveredTraces, 8 * 24);
    QCOMPARE(out.report.totalTraces, 8 * 24);
    QCOMPARE(out.report.ilMin, 1000);
    QCOMPARE(out.report.ilMax, 1007);
    QVERIFY(out.report.meanConfidence >= 0.6f);
    for (const SeismicPick &p : out.picks)
    {
      QVERIFY(p.inlineNo >= 1000 && p.inlineNo <= 1007); // 线号域（非索引）
      QVERIFY(p.xlineNo >= 2000 && p.xlineNo <= 2023);
      const int want = analyticPeak(p.inlineNo, p.xlineNo);
      QVERIFY2(std::abs(p.sampleIndex - want) <= 1,
               qPrintable(QString("il %1 xl %2 picked %3 want %4")
                              .arg(p.inlineNo).arg(p.xlineNo)
                              .arg(p.sampleIndex).arg(want)));
      QCOMPARE(p.twtMs, 40.0 + double(p.sampleIndex) * 2.0);
      QCOMPARE(p.horizonName, QStringLiteral("H3D"));
    }
    QVERIFY(out.percents.size() >= 2); // 进度可见（逐剖面报进度）
  }

  // 空态（Oracle#6）：无体/无种子/线号不在体/内存超限 → 立即如实报因
  void invalidInputsRefusedWithReason()
  {
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    const auto req = seedRequest(1004, 2012, analyticPeak(1004, 2012));

    // 无体
    RunOutcome out = runProp(svc, nullptr, req);
    QVERIFY(out.finished && !out.ok);
    QVERIFY(out.error.contains(QStringLiteral("地震体未加载")));

    // 无种子
    auto noSeed = req;
    noSeed.seeds.clear();
    out = runProp(svc, smallVol_, noSeed);
    QVERIFY(out.finished && !out.ok);
    QVERIFY(out.error.contains(QStringLiteral("无种子")));

    // 种子剖面线号不在体（无最近线替代——诚实语义）
    out = runProp(svc, smallVol_, seedRequest(999, 2012, 120));
    QVERIFY(out.finished && !out.ok);
    QVERIFY(out.error.contains(QStringLiteral("不在本体")));

    // 种子 crossline 不在体
    out = runProp(svc, smallVol_, seedRequest(1004, 2099, 120));
    QVERIFY(out.finished && !out.ok);
    QVERIFY(out.error.contains(QStringLiteral("不在本体")));

    // 种子采样越界
    out = runProp(svc, smallVol_, seedRequest(1004, 2012, 99999));
    QVERIFY(out.finished && !out.ok);
    QVERIFY(out.error.contains(QStringLiteral("越界")));

    // 内存超限：预算小于滑窗工作集（6×剖面字节）→ 拒绝并报数
    auto tiny = req;
    tiny.workingSetBudgetBytes = 1024;
    out = runProp(svc, smallVol_, tiny);
    QVERIFY(out.finished && !out.ok);
    QVERIFY(out.error.contains(QStringLiteral("内存超限")));
    QVERIFY(out.picks.isEmpty());

    // 服务未接任务池
    seismic::SeismicTaskService bare;
    out = runProp(bare, smallVol_, req);
    QVERIFY(out.finished && !out.ok);
    QVERIFY(out.error.contains(QStringLiteral("PaleoTaskService")));
  }

  // Oracle#3：传播中取消 → 无半成品拾取、无悬挂（任务终态 Cancelled）
  void cancelMidFlightPublishesNothing()
  {
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    auto req = seedRequest(1010, 2100, analyticPeak(1010, 2100));

    RunOutcome out;
    PaleoTask *task = svc.startVolumePropagation(
        slowVol_, req,
        [&out](bool ok, const QList<SeismicPick> &picks,
               const seismic::SeismicTrackReport &, const QString &error) {
          out.finished = true;
          out.ok = ok;
          out.picks = picks;
          out.error = error;
        });
    QVERIFY(task);
    QSignalSpy changedSpy(task, &PaleoTask::changed);
    QSignalSpy finishedSpy(task, &PaleoTask::finished);
    // 首个进度事件即请求取消（worker 逐剖面协作取消）
    QObject::connect(task, &PaleoTask::changed, [task]() { task->requestCancel(); });
    QVERIFY(finishedSpy.wait(120000));
    QCoreApplication::processEvents();
    QVERIFY(out.finished);
    QVERIFY(!out.ok);
    QVERIFY(out.picks.isEmpty()); // 无半成品
    QVERIFY(out.error.contains(QStringLiteral("取消")));
    QCOMPARE(task->state(), PaleoTask::State::Cancelled);
    QCOMPARE(svc.activeTaskCount(), 0); // 无悬挂
  }

  // Oracle#4：同体顶替——前者静默丢弃（回调不发），后者生效
  void replacementDropsFirstSilently()
  {
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    bool firstCalled = false;
    PaleoTask *first = svc.startVolumePropagation(
        slowVol_, seedRequest(1010, 2100, analyticPeak(1010, 2100)),
        [&firstCalled](bool, const QList<SeismicPick> &,
                       const seismic::SeismicTrackReport &, const QString &) {
          firstCalled = true;
        });
    QVERIFY(first);
    // 第二枚种子即刻顶替（前者在途被取消 + 静默）
    RunOutcome second;
    PaleoTask *secondTask = svc.startVolumePropagation(
        slowVol_, seedRequest(1030, 2150, analyticPeak(1030, 2150)),
        [&second](bool ok, const QList<SeismicPick> &picks,
                  const seismic::SeismicTrackReport &report,
                  const QString &error) {
          second.finished = true;
          second.ok = ok;
          second.picks = picks;
          second.report = report;
          second.error = error;
        });
    QVERIFY(secondTask);
    QSignalSpy finishedSpy(secondTask, &PaleoTask::finished);
    QVERIFY(finishedSpy.wait(120000));
    QCoreApplication::processEvents();
    QCoreApplication::processEvents(); // 前者的排队回调（若有）也投递
    QVERIFY2(!firstCalled, "被顶替任务不得发回调（静默丢弃）");
    QCOMPARE(first->state(), PaleoTask::State::Cancelled); // cancelled≠failed
    QVERIFY(second.finished);
    QVERIFY2(second.ok, qPrintable(second.error));
    QCOMPARE(int(second.picks.size()), 48 * 400);
    QCOMPARE(svc.activeTaskCount(), 0);
  }

  // Oracle#1（登记面）：传播结果 → DERIVED 版本（parentVersionIds 锚源体）
  // + GeoTIFF 上图声明（horizon-autotrack 管线复用）
  void derivedVersionAnchorsSourceVolume()
  {
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    const RunOutcome out = runProp(
        svc, smallVol_, seedRequest(1004, 2012, analyticPeak(1004, 2012)));
    QVERIFY2(out.ok, qPrintable(out.error));

    DataCatalog catalog;
    QString err;
    QVERIFY(catalog.open(tempDir_.path(), &err));
    CatalogAsset seismicAsset;
    seismicAsset.id = QStringLiteral("seis_hz3d_1");
    seismicAsset.type = QStringLiteral("seismic");
    seismicAsset.format = QStringLiteral("sgy");
    seismicAsset.displayName = QStringLiteral("dip_small.sgy");
    QVERIFY(catalog.addAsset(seismicAsset, &err));
    CatalogVersion rawVersion;
    rawVersion.id = QStringLiteral("rawver_hz3d_1");
    rawVersion.assetId = seismicAsset.id;
    rawVersion.stage = QStringLiteral("RAW");
    rawVersion.versionNumber = 1;
    rawVersion.managed = false;
    rawVersion.path = smallSgy_;
    rawVersion.fileName = QStringLiteral("dip_small.sgy");
    QVERIFY(catalog.addVersion(rawVersion, &err));

    const QString outDir = tempDir_.filePath(QStringLiteral("interpretation"));
    LayerDeclaration decl;
    const QString path = SeismicTaskService::registerPropagatedHorizonAsset(
        &catalog, seismicAsset.id, rawVersion.id, QStringLiteral("H3D"),
        out.picks, outDir, &err, &decl);
    QVERIFY2(!path.isEmpty(), qPrintable(err));
    QVERIFY(QFileInfo::exists(path));
    QVERIFY(path.endsWith(QStringLiteral("_H3D_horizon.csv")));

    // CSV 行数 = 全覆盖拾取数（规则测网直接落格，无插值行列）
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const int dataLines = int(f.readAll().count('\n')) - 1;
    QCOMPARE(dataLines, int(out.picks.size()));

    // catalog：DERIVED + 父版本锚源体 + origin 标记
    const CatalogVersion derived = catalog.currentVersion(
        QStringLiteral("seis_horizon_seis_hz3d_1_H3D"));
    QCOMPARE(derived.stage, QStringLiteral("DERIVED"));
    QCOMPARE(derived.parentVersionIds, QStringList{rawVersion.id});
    QCOMPARE(derived.extra.value(QStringLiteral("origin")).toString(),
             QStringLiteral("seismic-propagation"));

    // GeoTIFF 上图声明（既有管线）
    QCOMPARE(decl.layerId, QStringLiteral("horizon.H3D"));
    QVERIFY(QFileInfo::exists(decl.source));
    QVERIFY(decl.source.endsWith(QStringLiteral(".tif")));
  }

  // #1385：重登记同名层位时 GeoTIFF 失败不得换掉旧 CSV（catalog sha 不失配）
  void failedGeoTiffKeepsPreviousCsvIntact()
  {
    QTemporaryDir dir;
    DataCatalog catalog;
    QString err;
    QVERIFY(catalog.open(dir.path(), &err));
    QList<SeismicPick> picks1, picks2;
    for (int i = 0; i < 3; ++i)
    {
      SeismicPick p;
      p.id = i + 1; p.inlineNo = 100 + i; p.xlineNo = 200 + i; p.twtMs = 100.0 + i;
      picks1 << p;
      SeismicPick q;
      q.id = i + 1; q.inlineNo = 100 + i; q.xlineNo = 200 + i; q.twtMs = 900.0 + i;
      picks2 << q;
    }
    const QString outDir = dir.filePath(QStringLiteral("interp"));
    LayerDeclaration decl;
    const QString first = SeismicTaskService::registerHorizonAsset(
        &catalog, QStringLiteral("s"), QStringLiteral("v"), QStringLiteral("H1"),
        picks1, outDir, &err, &decl);
    QVERIFY2(!first.isEmpty(), qPrintable(err));
    QFile cf(first);
    QVERIFY(cf.open(QIODevice::ReadOnly));
    const QByteArray original = cf.readAll();
    cf.close();
    // 制造 TIFF 失败：新版本（_v2）的 .partial 路径预建为目录——GDALCreate 无法覆盖目录
    QString secondTif = first;
    secondTif.replace(QStringLiteral(".csv"), QStringLiteral("_v2.tif"));
    QString secondCsv = first;
    secondCsv.replace(QStringLiteral(".csv"), QStringLiteral("_v2.csv"));
    QVERIFY(QDir().mkpath(secondTif + QStringLiteral(".partial")));
    err.clear();
    QVERIFY(SeismicTaskService::registerHorizonAsset(
                &catalog, QStringLiteral("s"), QStringLiteral("v"), QStringLiteral("H1"),
                picks2, outDir, &err, &decl).isEmpty());
    QVERIFY(!err.isEmpty());
    // 失败不得产生新版本行/新 CSV；旧版本（v1）仍为当前版本且字节原样
    const CatalogVersion still = catalog.currentVersion(QStringLiteral("seis_horizon_s_H1"));
    QCOMPARE(still.path, first);
    QCOMPARE(still.versionNumber, 1);
    QVERIFY(!QFileInfo::exists(secondCsv));
    QFile cf2(first);
    QVERIFY(cf2.open(QIODevice::ReadOnly));
    const QByteArray after = cf2.readAll();
    QCOMPARE(after, original); // 旧 CSV 原样保留——修复前已被新网格（900 系）替换
    QVERIFY(!after.contains("900"));
  }

  // F5-1：重登记内容变化写新版本文件（不覆盖旧版本）+ versionNumber 单调递增；
  // 同内容同父版本复用；源版本变化不复用旧版本行；断层资产同口径。
  void horizonAndFaultReregistrationKeepsHistory()
  {
    QTemporaryDir dir;
    DataCatalog catalog;
    QString err;
    QVERIFY(catalog.open(dir.path(), &err));
    CatalogAsset seismicAsset;
    seismicAsset.id = QStringLiteral("seis_v");
    seismicAsset.type = QStringLiteral("seismic");
    seismicAsset.format = QStringLiteral("sgy");
    seismicAsset.displayName = QStringLiteral("v.sgy");
    QVERIFY(catalog.addAsset(seismicAsset, &err));
    auto addRaw = [&](const QString &id, int number) {
      CatalogVersion raw;
      raw.id = id; raw.assetId = seismicAsset.id; raw.stage = QStringLiteral("RAW");
      raw.versionNumber = number; raw.managed = false;
      raw.path = dir.filePath(QStringLiteral("v.sgy")); raw.fileName = QStringLiteral("v.sgy");
      QVERIFY(catalog.addVersion(raw, &err));
    };
    addRaw(QStringLiteral("raw_1"), 1);
    addRaw(QStringLiteral("raw_2"), 2);

    QList<SeismicPick> picks1, picks2;
    for (int i = 0; i < 3; ++i)
    {
      picks1 << SeismicPick{0, 100 + i, 200 + i, 100.0 + i, 50, 0.9f,
                            QStringLiteral("A"), QStringLiteral("H1")};
      picks2 << SeismicPick{0, 100 + i, 200 + i, 900.0 + i, 50, 0.9f,
                            QStringLiteral("A"), QStringLiteral("H1")};
    }
    const QString outDir = dir.filePath(QStringLiteral("interp"));
    const QString v1 = SeismicTaskService::registerHorizonAsset(
        &catalog, seismicAsset.id, QStringLiteral("raw_1"), QStringLiteral("H1"),
        picks1, outDir, &err);
    QVERIFY2(!v1.isEmpty(), qPrintable(err));
    QFile f1(v1);
    QVERIFY(f1.open(QIODevice::ReadOnly));
    const QByteArray bytes1 = f1.readAll();
    f1.close();
    const CatalogVersion cv1 = catalog.currentVersion(QStringLiteral("seis_horizon_seis_v_H1"));
    QCOMPARE(cv1.versionNumber, 1);
    QCOMPARE(cv1.sha256, DataCatalog::sha256FileHex(v1));

    // 同内容同父版本：复用同一版本（不新增版本行）
    const QString again = SeismicTaskService::registerHorizonAsset(
        &catalog, seismicAsset.id, QStringLiteral("raw_1"), QStringLiteral("H1"),
        picks1, outDir, &err);
    QCOMPARE(again, v1);
    QCOMPARE(catalog.versionsForAsset(QStringLiteral("seis_horizon_seis_v_H1")).size(), 1);

    // 内容变化：新文件（_v2）+ versionNumber=2，旧版本文件字节与 sha 不变
    const QString v2 = SeismicTaskService::registerHorizonAsset(
        &catalog, seismicAsset.id, QStringLiteral("raw_1"), QStringLiteral("H1"),
        picks2, outDir, &err);
    QVERIFY2(!v2.isEmpty(), qPrintable(err));
    QVERIFY(v2 != v1);
    QVERIFY(v2.contains(QStringLiteral("_v2")));
    QCOMPARE(catalog.versionsForAsset(QStringLiteral("seis_horizon_seis_v_H1")).size(), 2);
    const CatalogVersion h2 = catalog.currentVersion(QStringLiteral("seis_horizon_seis_v_H1"));
    QCOMPARE(h2.versionNumber, 2);
    QCOMPARE(h2.path, v2);
    QCOMPARE(h2.parentVersionIds, QStringList{QStringLiteral("raw_1")});
    QCOMPARE(h2.sha256, DataCatalog::sha256FileHex(v2));
    QFile f1b(v1);
    QVERIFY(f1b.open(QIODevice::ReadOnly));
    QCOMPARE(f1b.readAll(), bytes1);
    QCOMPARE(catalog.versionById(cv1.id).sha256, DataCatalog::sha256FileHex(v1));

    // 源版本变化（内容相同）：不复用旧版本，新建 v3 锚到 raw_2
    const QString v3 = SeismicTaskService::registerHorizonAsset(
        &catalog, seismicAsset.id, QStringLiteral("raw_2"), QStringLiteral("H1"),
        picks2, outDir, &err);
    QVERIFY2(!v3.isEmpty(), qPrintable(err));
    QVERIFY(v3 != v2);
    const CatalogVersion h3 = catalog.currentVersion(QStringLiteral("seis_horizon_seis_v_H1"));
    QCOMPARE(h3.versionNumber, 3);
    QCOMPARE(h3.parentVersionIds, QStringList{QStringLiteral("raw_2")});

    // 断层资产：同口径（内容变化新版本 + 旧文件不变 + 单调版本号）
    QList<seismic::SeismicFaultSegment> faults1, faults2;
    seismic::SeismicFaultSegment seg;
    seg.id = 1; seg.sectionType = seismic::SgySliceType::Inline; seg.sectionIndex = 100;
    seg.points = {{0.0, 40.0}, {0.5, 70.0}};
    faults1 << seg;
    seg.points = {{0.0, 140.0}, {0.5, 170.0}};
    faults2 << seg;
    const QString fv1 = SeismicTaskService::registerFaultAsset(
        &catalog, seismicAsset.id, QStringLiteral("raw_1"), QStringLiteral("F1"),
        faults1, outDir, &err);
    QVERIFY2(!fv1.isEmpty(), qPrintable(err));
    QFile ff1(fv1);
    QVERIFY(ff1.open(QIODevice::ReadOnly));
    const QByteArray fbytes1 = ff1.readAll();
    ff1.close();
    const QString fv1Again = SeismicTaskService::registerFaultAsset(
        &catalog, seismicAsset.id, QStringLiteral("raw_1"), QStringLiteral("F1"),
        faults1, outDir, &err);
    QCOMPARE(fv1Again, fv1);
    QCOMPARE(catalog.versionsForAsset(QStringLiteral("seis_fault_seis_v_F1")).size(), 1);
    const QString fv2 = SeismicTaskService::registerFaultAsset(
        &catalog, seismicAsset.id, QStringLiteral("raw_1"), QStringLiteral("F1"),
        faults2, outDir, &err);
    QVERIFY2(!fv2.isEmpty(), qPrintable(err));
    QVERIFY(fv2 != fv1);
    const CatalogVersion fcv2 = catalog.currentVersion(QStringLiteral("seis_fault_seis_v_F1"));
    QCOMPARE(fcv2.versionNumber, 2);
    QCOMPARE(fcv2.parentVersionIds, QStringList{QStringLiteral("raw_1")});
    QCOMPARE(fcv2.sha256, DataCatalog::sha256FileHex(fv2));
    QFile ff1b(fv1);
    QVERIFY(ff1b.open(QIODevice::ReadOnly));
    QCOMPARE(ff1b.readAll(), fbytes1);
    QCOMPARE(catalog.versionsForAsset(QStringLiteral("seis_fault_seis_v_F1")).first().sha256,
             DataCatalog::sha256FileHex(fv1));
  }

  // 直接成格保留空洞：缺拾取格点 NaN（不 IDW 填洞——传播覆盖即边界）
  void unsafeHorizonNameRefused()
  {
    // #226 收编项 2：层位名是自由输入，拼进文件名/资产 id——路径穿越与
    // Windows 非法字符必须如实拒绝，不得写穿 outputDir。
    QTemporaryDir dir;
    DataCatalog catalog;
    QString err;
    QVERIFY(catalog.open(dir.path(), &err));
    QList<SeismicPick> picks;
    for (int i = 0; i < 3; ++i)
    {
      SeismicPick p;
      p.id = i + 1;
      p.inlineNo = 1000 + i;
      p.xlineNo = 2000 + i;
      p.twtMs = 100.0 + i;
      picks << p;
    }
    const QString out = dir.filePath(QStringLiteral("interp/sub"));
    for (const QString &bad : {QStringLiteral("../evil"), QStringLiteral("a/b"),
                               QStringLiteral("H:1"), QStringLiteral("H?"),
                               QStringLiteral("")})
    {
      err.clear();
      QVERIFY(SeismicTaskService::registerHorizonAsset(&catalog, QStringLiteral("s"),
                                                       QStringLiteral("v"), bad, picks,
                                                       out, &err)
                  .isEmpty());
      QVERIFY2(!err.isEmpty(), qPrintable(bad));
      err.clear();
      QVERIFY(SeismicTaskService::registerPropagatedHorizonAsset(
                  &catalog, QStringLiteral("s"), QStringLiteral("v"), bad, picks, out, &err)
                  .isEmpty());
      QVERIFY(!err.isEmpty());
    }
    QVERIFY(QDir(dir.filePath(QStringLiteral("interp"))).entryList(
                QStringList() << QStringLiteral("*.csv"), QDir::Files).isEmpty());
    QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("interp/evil_horizon.csv"))));
  }

  void gridPropagatedKeepsHoles()
  {
    QList<SeismicPick> picks;
    for (int il = 10; il <= 12; ++il)
      for (int xl = 30; xl <= 32; ++xl)
      {
        if (il == 11 && xl == 31)
          continue; // 中心空洞
        SeismicPick p;
        p.inlineNo = il;
        p.xlineNo = xl;
        p.twtMs = 100.0 + il + xl;
        p.confidence = 0.9f;
        picks.append(p);
      }
    const seismic::SeismicHorizonGrid grid =
        SeismicTaskService::gridPropagated(picks);
    QVERIFY(grid.isValid());
    QCOMPARE(grid.inlineCount, 3);
    QCOMPARE(grid.xlineCount, 3);
    QCOMPARE(grid.inlineStep, 1);
    QCOMPARE(grid.xlineStep, 1);
    const auto at = [&](int gi, int gx) {
      return grid.twtMs[std::size_t(gi) * grid.xlineCount + gx];
    };
    QVERIFY(std::isnan(at(1, 1))); // 空洞如实留空
    QCOMPARE(at(0, 0), 140.0);
    QCOMPARE(at(2, 2), 144.0);
  }

  // Oracle#5：内存比率门——体量 ≫ 滑窗工作集的传播，VmHWM 增量有界
  // （192 IL × 200 XL × 512 样 ≈ 75MB 体 vs 6×0.4MB 工作集；比率门不测
  // 绝对值——门 = 工作集的 8 倍，全体驻留 ≈ 192 剖面当量必超门）
  void peakRssBoundedByWorkingSetRatio()
  {
#ifdef Q_OS_LINUX
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    // 预热：索引/单剖面提取的分配先入 HWM（基线含 page cache 之外的常驻）
    seismic::SgySliceImage warm;
    std::string warmErr;
    QVERIFY(bigVol_->ExtractSlice(seismic::SgySliceType::Inline, 1096, warm,
                                  warmErr));
    const qint64 beforeKb = peakRssKb();
    QVERIFY(beforeKb > 0);
    const RunOutcome out = runProp(
        svc, bigVol_, seedRequest(1096, 2100, analyticPeak(1096, 2100)));
    QVERIFY2(out.ok, qPrintable(out.error));
    QCOMPARE(int(out.picks.size()), 192 * 200);
    const qint64 afterKb = peakRssKb();
    QVERIFY(afterKb >= beforeKb);
    const qint64 sectionKb = qint64(200) * 512 * 4 / 1024;
    const qint64 gateKb = 8 * 6 * sectionKb; // 8 ×（6 剖面工作集）
    const qint64 deltaKb = afterKb - beforeKb;
    qInfo("BASELINE hz3d_rss_delta_kb = %lld (gate %lld, volume %lld KB)",
          deltaKb, gateKb, qint64(192) * sectionKb);
    QVERIFY2(deltaKb <= gateKb,
             qPrintable(QString("峰值 RSS 增量 %1 KB 超门 %2 KB（疑似全体驻留）")
                            .arg(deltaKb)
                            .arg(gateKb)));
#else
    QSKIP("VmHWM 比率门为 Linux /proc 专属");
#endif
  }

#ifdef PALEO_HZ3D_PERF_LANE
  // 墙钟比率门只编进 perf 车道可执行 tst_horizontracksvc_perf（#136：墙钟
  // 不进必过功能门；阈值未动，ctest -L perf / linux-perf job 照跑）。
  // 性能比率门（禁绝对墙钟）：体传播总时 ≤ 8×（剖面数 × 热态切片提取基线）
  void propagationCostRatioGate()
  {
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    // 基线：热态单剖面提取最小值
    seismic::SgySliceImage img;
    std::string err;
    QVERIFY(smallVol_->ExtractSlice(seismic::SgySliceType::Inline, 1004, img, err));
    double extractMs = 1e9;
    QElapsedTimer t;
    for (int i = 0; i < 3; ++i)
    {
      t.start();
      QVERIFY(smallVol_->ExtractSlice(seismic::SgySliceType::Inline, 1004, img, err));
      extractMs = std::min(extractMs, t.nsecsElapsed() / 1e6);
    }
    QVERIFY(extractMs > 0.0);
    t.start();
    const RunOutcome out = runProp(
        svc, smallVol_, seedRequest(1004, 2012, analyticPeak(1004, 2012)));
    const double propMs = t.nsecsElapsed() / 1e6;
    QVERIFY2(out.ok, qPrintable(out.error));
    const double gate = 8.0 * extractMs * smallVol_->InlineCount();
    qInfo("BASELINE hz3d_prop_ratio = %.2fms vs %d x %.2fms extract -> %.2fx",
          propMs, smallVol_->InlineCount(), extractMs,
          propMs / (extractMs * smallVol_->InlineCount()));
    QVERIFY2(propMs <= gate,
             qPrintable(QString("体传播 %1ms 超门（基线 %2ms×%3 剖面×8）")
                            .arg(propMs)
                            .arg(extractMs)
                            .arg(smallVol_->InlineCount())));
  }
#endif // PALEO_HZ3D_PERF_LANE
};

PALEO_QTEST_MAIN( TestHorizonTrackSvc )
#include "tst_horizontracksvc.moc"
