// 层：数据（测试壳位于 tests/，被测对象为 services 层属性任务编排）
#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QCoreApplication>
#include <QTemporaryDir>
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
#include "io/sattrio.h"
#include "services/paleotaskservice.h"
#include "services/seismictaskservice.h"
#include "services/seismictaskservice_internal.h"

using seismic::SeismicTaskService;

namespace
{

// 合成 SEG-Y（标准 INLINE@188/CROSSLINE@192 字位、IEEE fmt=5、inline-major）。
// 两种内容：Sine=全道单位正弦（25Hz，包络/频率解析已知）；Ricker=全道同一
// Ricker 子波（相干解析已知 =1）。仿 tests/tst_seismic_core.cpp 的 writer。
enum class Content { Sine, Ricker };

bool writeAttributeSegy(const QString &filePath, int nIl, int nXl, int ns, int dt,
                        Content content, int firstInline = 10,
                        int firstXline = 100)
{
  QFile file(filePath);
  if (!file.open(QIODevice::WriteOnly))
    return false;
  QByteArray textHdr(3200, ' ');
  const QString banner = QStringLiteral(
      "C01 SEG-Y ATTR TEST First inline : %1 Last inline : %2 First xline : %3 Last xline : %4")
      .arg(firstInline).arg(firstInline + nIl - 1)
      .arg(firstXline).arg(firstXline + nXl - 1);
  const QByteArray bb = banner.toUtf8();
  std::memcpy(textHdr.data(), bb.constData(), bb.size());
  file.write(textHdr);

  QByteArray binHdr(400, 0);
  qToBigEndian<qint16>(dt, reinterpret_cast<uchar *>(binHdr.data()) + 16);
  qToBigEndian<qint16>(ns, reinterpret_cast<uchar *>(binHdr.data()) + 20);
  qToBigEndian<qint16>(5, reinterpret_cast<uchar *>(binHdr.data()) + 24);
  qToBigEndian<qint16>(0x0100, reinterpret_cast<uchar *>(binHdr.data()) + 300);
  file.write(binHdr);

  const double dtSec = dt / 1e6;
  int traceIndex = 0;
  for (int i = 0; i < nIl; ++i)
  {
    for (int j = 0; j < nXl; ++j)
    {
      QByteArray trHdr(240, 0);
      qToBigEndian<qint32>(traceIndex + 1, reinterpret_cast<uchar *>(trHdr.data()) + 0);
      qToBigEndian<qint32>(firstInline + i, reinterpret_cast<uchar *>(trHdr.data()) + 8);
      qToBigEndian<qint32>(firstXline + j, reinterpret_cast<uchar *>(trHdr.data()) + 20);
      qToBigEndian<qint16>(1, reinterpret_cast<uchar *>(trHdr.data()) + 70);
      qToBigEndian<qint32>(1000 + j * 25, reinterpret_cast<uchar *>(trHdr.data()) + 72);
      qToBigEndian<qint32>(5000 + i * 25, reinterpret_cast<uchar *>(trHdr.data()) + 76);
      qToBigEndian<qint16>(ns, reinterpret_cast<uchar *>(trHdr.data()) + 114);
      qToBigEndian<qint16>(dt, reinterpret_cast<uchar *>(trHdr.data()) + 116);
      qToBigEndian<qint32>(firstInline + i, reinterpret_cast<uchar *>(trHdr.data()) + 188);
      qToBigEndian<qint32>(firstXline + j, reinterpret_cast<uchar *>(trHdr.data()) + 192);
      file.write(trHdr);

      QByteArray samples(ns * 4, 0);
      for (int k = 0; k < ns; ++k)
      {
        float val = 0.0f;
        if (content == Content::Sine)
        {
          // 单位正弦 25Hz（dt=2000us 时 0.05 cyc/样，Nyquist 安全）
          val = float(std::sin(2.0 * std::numbers::pi * 25.0 * dtSec * k));
        }
        else
        {
          // Ricker 40Hz，峰位 ns/2；所有道相同 → 相干=1
          const double a2 = std::pow(std::numbers::pi * 40.0 * dtSec, 2);
          const double t = k - ns / 2.0;
          val = float((1.0 - 2.0 * a2 * t * t) * std::exp(-a2 * t * t));
        }
        quint32 raw;
        std::memcpy(&raw, &val, 4);
        qToBigEndian<quint32>(raw, reinterpret_cast<uchar *>(samples.data()) + k * 4);
      }
      file.write(samples);
      ++traceIndex;
    }
  }
  file.close();
  return true;
}

} // namespace

class TestSeismicAttrSvc : public QObject
{
  Q_OBJECT

private:
  QTemporaryDir tempDir_;
  QString sineSgy_;
  QString rickerSgy_;
  QString cancelSgy_;
  std::shared_ptr<seismic::SgyVolume> sineVol_;
  std::shared_ptr<seismic::SgyVolume> rickerVol_;
  std::shared_ptr<seismic::SgyVolume> cancelVol_;

  std::shared_ptr<seismic::SgyVolume> loadVolume(const QString &path)
  {
    auto vol = std::make_shared<seismic::SgyVolume>();
    std::string err;
    if (!vol->Load(path.toStdString(), err))
      return nullptr;
    return vol;
  }

  // 跑一个属性任务到终态，回调结果入成员，changed() 采样 percent 序列。
  struct RunOutcome
  {
    bool finished = false;
    bool ok = false;
    seismic::SeismicTaskService::SeismicAttrResult result;
    QVector<int> percents; // 每次 changed() 的 percent() 采样
  };

  RunOutcome runAttr(seismic::SeismicTaskService &svc,
                     std::shared_ptr<seismic::SgyVolume> volume,
                     seismic::SeismicTaskService::SeismicAttrKind kind,
                     const seismic::SeismicTaskService::SeismicAttrParams &params,
                     seismic::SgySliceType type, int index)
  {
    auto out = std::make_shared<RunOutcome>();
    PaleoTask *task = svc.startAttributeSlice(
        volume, kind, params, type, index,
        [out](bool ok, const seismic::SeismicTaskService::SeismicAttrResult &r)
        {
          out->finished = true;
          out->ok = ok;
          out->result = r;
        });
    if (!task)
      return *out;
    QSignalSpy changedSpy(task, &PaleoTask::changed);
    QObject::connect(task, &PaleoTask::changed, [out, task]()
                     { out->percents.append(task->percent()); });
    QSignalSpy finishedSpy(task, &PaleoTask::finished);
    if (!finishedSpy.wait(60000))
    {
      task->requestCancel();
      return *out; // 超时：finished=false，调用方断言失败
    }
    QCoreApplication::processEvents(); // 排队的 onFinished 投递
    return *out;
  }

private slots:
  void initTestCase()
  {
    QVERIFY(tempDir_.isValid());
    sineSgy_ = tempDir_.filePath(QStringLiteral("sine.sgy"));
    rickerSgy_ = tempDir_.filePath(QStringLiteral("ricker.sgy"));
    cancelSgy_ = tempDir_.filePath(QStringLiteral("cancel.sgy"));
    QVERIFY(writeAttributeSegy(sineSgy_, 6, 8, 256, 2000, Content::Sine));
    QVERIFY(writeAttributeSegy(rickerSgy_, 5, 9, 128, 2000, Content::Ricker));
    // 取消用体：600 道 × 2048 样（包络 FFT 全程 ~百毫秒，取消窗足够宽）
    QVERIFY(writeAttributeSegy(cancelSgy_, 4, 600, 2048, 2000, Content::Ricker));
    sineVol_ = loadVolume(sineSgy_);
    rickerVol_ = loadVolume(rickerSgy_);
    cancelVol_ = loadVolume(cancelSgy_);
    QVERIFY(sineVol_ && sineVol_->IsLoaded());
    QVERIFY(rickerVol_ && rickerVol_->IsLoaded());
    QVERIFY(cancelVol_ && cancelVol_->IsLoaded());
  }

  void attrIdVocabulary()
  {
    using K = seismic::SeismicTaskService::SeismicAttrKind;
    QCOMPARE(SeismicTaskService::seismicAttrId(K::Envelope), QStringLiteral("envelope"));
    QCOMPARE(SeismicTaskService::seismicAttrId(K::InstFreq), QStringLiteral("instfreq"));
    QCOMPARE(SeismicTaskService::seismicAttrId(K::Coherence), QStringLiteral("coherence"));
    QCOMPARE(SeismicTaskService::seismicAttrId(K::Sweetness), QStringLiteral("sweetness"));
    QVERIFY(!SeismicTaskService::seismicAttrDisplayName(K::Rms).isEmpty());
    QVERIFY(SeismicTaskService::seismicAttrNeedsNeighbors(K::Coherence));
    QVERIFY(!SeismicTaskService::seismicAttrNeedsNeighbors(K::Envelope));
  }

  void envelopeSliceGeometryAndValues()
  {
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    const auto params = seismic::SeismicTaskService::SeismicAttrParams{};

    RunOutcome out = runAttr(svc, sineVol_,
                             seismic::SeismicTaskService::SeismicAttrKind::Envelope,
                             params, seismic::SgySliceType::Inline, 11);
    QVERIFY2(out.finished, "任务未在超时内完成");
    QVERIFY2(out.ok, qPrintable(out.result.error));
    QVERIFY(out.result.image);
    QCOMPARE(out.result.attrId, QStringLiteral("envelope"));
    QCOMPARE(out.result.sectionIndex, 11);
    QCOMPARE(out.result.image->width, 8);
    QCOMPARE(out.result.image->height, 256);
    QCOMPARE(out.result.traceCount, 8);
    QCOMPARE(out.result.validTraceCount, 8);
    QVERIFY(out.result.readMs >= 0.0 && out.result.computeMs >= 0.0);

    // 单位正弦包络：中部样点 ≈ 1（镜像折点尾 ~2e-2 量级，门 ±0.1 宽裕）
    const auto &img = *out.result.image;
    for (int x : {1, 4, 6})
    {
      const float env = img.Value(x, 128);
      QVERIFY2(env > 0.9f && env < 1.1f,
               qPrintable(QStringLiteral("env@(%1,128)=%2").arg(x).arg(env)));
    }
    // 折点过冲：迹缘包络实测 ~1.19（轮2），门 <1.3
    QVERIFY(img.valueMax > 0.9f && img.valueMax < 1.3f);

    // 进度单调且终值 100（Oracle#3）
    QVERIFY(out.percents.size() >= 2);
    for (int i = 1; i < out.percents.size(); ++i)
      QVERIFY2(out.percents[i] >= out.percents[i - 1],
               qPrintable(QStringLiteral("percent 回退 %1<%2")
                            .arg(out.percents[i]).arg(out.percents[i - 1])));
    QCOMPARE(out.percents.last(), 100);
  }

  void instFreqAndRmsAnalytic()
  {
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    auto params = seismic::SeismicTaskService::SeismicAttrParams{};

    // 瞬时频率：中部 ≈ 25Hz（折点尾经差分放大，护栏取中部样点，门 ±5Hz）
    RunOutcome freq = runAttr(svc, sineVol_,
                              seismic::SeismicTaskService::SeismicAttrKind::InstFreq,
                              params, seismic::SgySliceType::Inline, 10);
    QVERIFY2(freq.ok, qPrintable(freq.result.error));
    QVERIFY(freq.result.image);
    const float f = freq.result.image->Value(4, 128);
    QVERIFY2(f > 20.0f && f < 30.0f,
             qPrintable(QStringLiteral("instfreq@(4,128)=%1").arg(f)));

    // RMS（半窗 16）：单位正弦的 RMS ≈ 1/√2 ≈ 0.7071（窗跨整数半周期，
    // 边缘缩窗偏差可忽略，门 ±0.05）
    params.windowHalfSamples = 16;
    RunOutcome rms = runAttr(svc, sineVol_,
                             seismic::SeismicTaskService::SeismicAttrKind::Rms,
                             params, seismic::SgySliceType::Xline, 102);
    QVERIFY2(rms.ok, qPrintable(rms.result.error));
    QCOMPARE(rms.result.image->width, 6); // XL 剖 → 宽 = inline 数
    const float r = rms.result.image->Value(3, 128);
    QVERIFY2(std::fabs(r - 1.0 / std::sqrt(2.0)) < 0.05,
             qPrintable(QStringLiteral("rms@(3,128)=%1").arg(r)));
  }

  void coherenceIdenticalTracesServiceLevel()
  {
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    const auto params = seismic::SeismicTaskService::SeismicAttrParams{};

    RunOutcome out = runAttr(svc, rickerVol_,
                             seismic::SeismicTaskService::SeismicAttrKind::Coherence,
                             params, seismic::SgySliceType::Inline, 12);
    QVERIFY2(out.ok, qPrintable(out.result.error));
    QVERIFY(out.result.image);
    QCOMPARE(out.result.image->width, 9);
    QCOMPARE(out.result.image->height, 128);
    const auto &img = *out.result.image;
    // 同一波形：内部 XL 列高相干（子波主体行）；边界 XL NaN
    for (int x = 2; x <= 6; ++x)
      QVERIFY2(img.Value(x, 64) > 0.99f,
               qPrintable(QStringLiteral("coh@(%1,64)=%2").arg(x).arg(img.Value(x, 64))));
    QVERIFY(std::isnan(img.Value(0, 64)));
      QVERIFY(std::isnan(img.Value(8, 64)));
      QVERIFY(img.valueMax <= 1.0f + 1e-6f);
  }

  // 相干法向半窗兑现面板参数：rickerVol_ inline 轴 {10..14}，线 11 处
  // pos=1——coherenceIlHalf=2 时必须拒绝（无双侧 ±2 邻线）；旧实现恒 ±1
  // 线、静默忽略参数（SATR 登记值与实算不符）。同参数在线 12（pos=2）
  // 成功且同波形相干 ≈1；加权档在等距测网上成功收敛（冒烟）。
  void coherenceHonorsNormalHalfWindow()
  {
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    auto params = seismic::SeismicTaskService::SeismicAttrParams{};
    params.coherenceIlHalf = 2;

    // 线 11（pos=1）：±2 窗越轴端 → 如实拒绝（旧实现 ±1 成功 → 红）
    RunOutcome edge = runAttr(svc, rickerVol_,
                              seismic::SeismicTaskService::SeismicAttrKind::Coherence,
                              params, seismic::SgySliceType::Inline, 11);
    QVERIFY(edge.finished && !edge.ok);
    QVERIFY2(edge.result.error.contains(QStringLiteral("±2")),
             qPrintable(edge.result.error));

    // 线 12（pos=2）：±2 窗成立 → 成功；同波形相干 ≈1（窗宽不改变恒定结论）
    RunOutcome mid = runAttr(svc, rickerVol_,
                             seismic::SeismicTaskService::SeismicAttrKind::Coherence,
                             params, seismic::SgySliceType::Inline, 12);
    QVERIFY2(mid.ok, qPrintable(mid.result.error));
    QVERIFY(mid.result.image);
    QVERIFY2(mid.result.image->Value(4, 64) > 0.99f,
             qPrintable(QStringLiteral("coh=%1")
                        .arg(mid.result.image->Value(4, 64))));

    // 加权档（等距 25m 测网）：同波形仍相干 ≈1，路径冒烟
    params.coherenceWeighting = 1;
    RunOutcome weighted = runAttr(svc, rickerVol_,
                                  seismic::SeismicTaskService::SeismicAttrKind::Coherence,
                                  params, seismic::SgySliceType::Inline, 12);
    QVERIFY2(weighted.ok, qPrintable(weighted.result.error));
    QVERIFY2(weighted.result.image->Value(4, 64) > 0.99f,
             qPrintable(QStringLiteral("coh_w=%1")
                        .arg(weighted.result.image->Value(4, 64))));
  }

  // 沿向窗超出剖面宽：内核循环界为空 → 全 NaN「成功」。与时间切片/属性体
  // 路径同口径拒绝（旧实现返回 ok=true 全 NaN 图 → 红）。
  void coherenceRejectsOversizedAlongWindow()
  {
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    auto params = seismic::SeismicTaskService::SeismicAttrParams{};
    // rickerVol_ IL 剖面宽 = 9 道（XL 轴）；沿向（XL 向）半窗 5：2*5 > 9-1
    params.coherenceXlHalf = 5;
    RunOutcome out = runAttr(svc, rickerVol_,
                             seismic::SeismicTaskService::SeismicAttrKind::Coherence,
                             params, seismic::SgySliceType::Inline, 12);
    QVERIFY(out.finished && !out.ok);
    QVERIFY2(out.result.error.contains(QStringLiteral("拒绝")),
             qPrintable(out.result.error));
  }

  void rejectInvalidRequests()
  {
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    const auto params = seismic::SeismicTaskService::SeismicAttrParams{};

    // 缺线（无最近线替代）
    {
      RunOutcome out = runAttr(svc, sineVol_,
                               seismic::SeismicTaskService::SeismicAttrKind::Envelope,
                               params, seismic::SgySliceType::Inline, 9999);
      QVERIFY(out.finished && !out.ok);
      QVERIFY(out.result.error.contains(QStringLiteral("不在本体")));
    }
    // 测网边缘线相干（无双侧邻线）
    {
      RunOutcome out = runAttr(svc, rickerVol_,
                               seismic::SeismicTaskService::SeismicAttrKind::Coherence,
                               params, seismic::SgySliceType::Inline, 10);
      QVERIFY(out.finished && !out.ok);
      QVERIFY(out.result.error.contains(QStringLiteral("边缘")));
    }
    // 时间切片（暂不支持，如实失败）
    {
      RunOutcome out = runAttr(svc, sineVol_,
                               seismic::SeismicTaskService::SeismicAttrKind::Envelope,
                               params, seismic::SgySliceType::Time, 64);
      QVERIFY(out.finished && !out.ok);
      QVERIFY(out.result.error.contains(QStringLiteral("时间切片")));
    }
    // 未加载体
    {
      RunOutcome out = runAttr(svc, nullptr,
                               seismic::SeismicTaskService::SeismicAttrKind::Envelope,
                               params, seismic::SgySliceType::Inline, 10);
      QVERIFY(out.finished && !out.ok);
      QVERIFY(out.result.error.contains(QStringLiteral("未加载")));
    }
  }

  void immediateCancel()
  {
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    const auto params = seismic::SeismicTaskService::SeismicAttrParams{};

    RunOutcome out;
    PaleoTask *task = svc.startAttributeSlice(
        cancelVol_, seismic::SeismicTaskService::SeismicAttrKind::Envelope,
        params, seismic::SgySliceType::Inline, 10,
        [&out](bool ok, const seismic::SeismicTaskService::SeismicAttrResult &r)
        {
          out.finished = true;
          out.ok = ok;
          out.result = r;
        });
    QVERIFY(task);
    // 入池即取消：worker 入口/读进度回调/算循环三处协作检查点之一命中
    task->requestCancel();
    QSignalSpy finishedSpy(task, &PaleoTask::finished);
    QVERIFY(finishedSpy.wait(60000));
    QCoreApplication::processEvents();
    QCOMPARE(task->state(), PaleoTask::State::Cancelled);
    QVERIFY(out.finished && !out.ok);
    QVERIFY(out.result.error.contains(QStringLiteral("取消")));
  }

  // F5-8：work 抛出异常（runTaskBody 捕获 → applyFinish(error)）时 result->error
  // 仍为空，finished 回调必须回填 task->errorText()，不得把空失败文案交给 UI。
  void failedHandlerFallsBackToTaskError()
  {
    seismic::SeismicTaskService svc;
    auto *tasks = new PaleoTaskService(nullptr, &svc);
    svc.setTaskService(tasks);
    const auto params = seismic::SeismicTaskService::SeismicAttrParams{};

    RunOutcome out;
    PaleoTask *task = svc.startAttributeSlice(
        cancelVol_, seismic::SeismicTaskService::SeismicAttrKind::Envelope,
        params, seismic::SgySliceType::Inline, 10,
        [&out](bool ok, const seismic::SeismicTaskService::SeismicAttrResult &r)
        {
          out.finished = true;
          out.ok = ok;
          out.result = r;
        });
    QVERIFY(task);
    QCOMPARE(task->state(), PaleoTask::State::Running);
    // 与 runTaskBody 异常收尾同径：queueTaskFinish(task, error) → applyFinish(error)。
    QVERIFY(QMetaObject::invokeMethod(task, "applyFinish", Qt::DirectConnection,
                                      Q_ARG(QString, QStringLiteral("模拟内核异常"))));
    QVERIFY(out.finished && !out.ok);
    QCOMPARE(out.result.error, QStringLiteral("模拟内核异常"));
    QVERIFY(tasks->shutdown(60000, true));
    QCoreApplication::processEvents();
  }

  // F5-8：统一失败结果回填（withTaskError）——空 error 取任务 errorText，
  // 显式 error 不被覆盖。
  void withTaskErrorFillsEmptyError()
  {
    PaleoTask *task = PaleoTask::forTesting(QStringLiteral("attr-error"));
    QVERIFY(QMetaObject::invokeMethod(task, "applyFinish", Qt::DirectConnection,
                                      Q_ARG(QString, QStringLiteral("异常原因"))));
    QCOMPARE(task->state(), PaleoTask::State::Failed);
    QCOMPARE(task->errorText(), QStringLiteral("异常原因"));

    seismic::SeismicTaskService::SeismicAttrResult empty;
    QCOMPARE(seismic::withTaskError(empty, task).error, QStringLiteral("异常原因"));
    QCOMPARE(seismic::withTaskError(empty, nullptr).error, QString());

    seismic::SeismicTaskService::SeismicAttrResult explicitErr;
    explicitErr.error = QStringLiteral("显式失败");
    QCOMPARE(seismic::withTaskError(explicitErr, task).error, QStringLiteral("显式失败"));
  }

  void registerSattrAssetRoundtrip()
  {
    seismic::SeismicTaskService svc;
    svc.setTaskService(new PaleoTaskService(nullptr, &svc));
    const auto params = seismic::SeismicTaskService::SeismicAttrParams{};
    RunOutcome out = runAttr(svc, sineVol_,
                             seismic::SeismicTaskService::SeismicAttrKind::Envelope,
                             params, seismic::SgySliceType::Inline, 11);
    QVERIFY2(out.ok, qPrintable(out.result.error));

    DataCatalog catalog;
    QString err;
    QVERIFY(catalog.open(tempDir_.path(), &err));
    CatalogAsset seismicAsset;
    seismicAsset.id = QStringLiteral("seis_attrsvc_1");
    seismicAsset.type = QStringLiteral("seismic");
    seismicAsset.format = QStringLiteral("sgy");
    seismicAsset.displayName = QStringLiteral("sine.sgy");
    QVERIFY(catalog.addAsset(seismicAsset, &err));
    CatalogVersion rawVersion;
    rawVersion.id = QStringLiteral("rawver_attrsvc_1");
    rawVersion.assetId = seismicAsset.id;
    rawVersion.stage = QStringLiteral("RAW");
    rawVersion.versionNumber = 1;
    rawVersion.managed = false;
    rawVersion.path = sineSgy_;
    rawVersion.fileName = QStringLiteral("sine.sgy");
    QVERIFY(catalog.addVersion(rawVersion, &err));

    const QString outDir = tempDir_.filePath(QStringLiteral("attributes"));
    const QString path = SeismicTaskService::registerAttributeSliceAsset(
        &catalog, seismicAsset.id, rawVersion.id, out.result, params, sineSgy_,
        outDir, &err);
    QVERIFY2(!path.isEmpty(), qPrintable(err));
    QVERIFY(QFileInfo::exists(path));
    QVERIFY(path.endsWith(QStringLiteral("envelope_il_11.sattr")));

    // SATR 容器：魔数 + 尺寸自洽（头 20B = 魔数4+版本4+w4+h4+jsonLen4，
    // 随后 JSON 与 w*h*4 小端 f32 值块）
    QFile f(path);
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray blob = f.readAll();
    QVERIFY(blob.size() > 20);
    QVERIFY(blob.startsWith("SATR"));
    const quint32 jsonLen = qFromLittleEndian<quint32>(
        reinterpret_cast<const uchar *>(blob.constData()) + 16);
    const qint64 expectSize = 20 + qint64(jsonLen) +
                              qint64(out.result.image->width) *
                                  out.result.image->height * 4;
    QCOMPARE(qint64(blob.size()), expectSize);

    // catalog 断言：DERIVED、父版本回指 RAW、extra 带 attrId
    const CatalogVersion derived = catalog.currentVersion(
        QStringLiteral("seis_attr_seis_attrsvc_1_envelope_il_11"));
    QCOMPARE(derived.stage, QStringLiteral("DERIVED"));
    QCOMPARE(derived.parentVersionIds, QStringList{rawVersion.id});
    QCOMPARE(derived.managed, false);
    QVERIFY(!derived.sha256.isEmpty());
    QCOMPARE(derived.extra.value(QStringLiteral("attrId")).toString(),
             QStringLiteral("envelope"));

    // goal/attr-volume：服务写端产物 → io/sattrio 读回器逐字段一致
    // （参数/几何/值块——Oracle#1 的服务路径证据）。
    paleo::sattr::SattrSectionHeader back;
    QVector<float> backValues;
    QVERIFY2(paleo::sattr::readSattrSection(path, &back, &backValues, &err),
             qPrintable(err));
    QCOMPARE(back.attrId, QStringLiteral("envelope"));
    QCOMPARE(back.section, QStringLiteral("il"));
    QCOMPARE(back.sectionIndex, 11);
    QCOMPARE(back.width, out.result.image->width);
    QCOMPARE(back.height, out.result.image->height);
    QCOMPARE(back.windowHalfSamples, params.windowHalfSamples);
    QCOMPARE(back.coherenceIlHalf, params.coherenceIlHalf);
    QCOMPARE(back.coherenceXlHalf, params.coherenceXlHalf);
    QCOMPARE(back.coherenceTimeHalf, params.coherenceTimeHalf);
    QCOMPARE(back.coherenceWeighting, params.coherenceWeighting);
    QCOMPARE(backValues.size(),
             qsizetype(out.result.image->values.size()));
    for (qsizetype i = 0; i < backValues.size(); ++i)
    {
      const float a = out.result.image->values[std::size_t(i)];
      QVERIFY2(std::isnan(a) == std::isnan(backValues[i]),
               qPrintable(QStringLiteral("NaN 位不一致 @%1").arg(i)));
      if (!std::isnan(a))
        QCOMPARE(backValues[i], a);
    }

    // 同参数重复登记：直接复用旧路径，不重写文件字节，不新增版本行。
    const QString firstVersionId = derived.id;
    const QString pathAgain = SeismicTaskService::registerAttributeSliceAsset(
        &catalog, seismicAsset.id, rawVersion.id, out.result, params, sineSgy_, outDir, &err);
    QCOMPARE(pathAgain, path);
    QCOMPARE(catalog.currentVersion(derived.assetId).id, firstVersionId);
    {
      QFile againFile(pathAgain);
      QVERIFY(againFile.open(QIODevice::ReadOnly));
      QCOMPARE(againFile.readAll(), blob);
    }

    // 参数变化：改写新文件名，旧路径文件字节与 sha256 保持不变。
    auto params2 = params;
    params2.windowHalfSamples = params.windowHalfSamples + 1;
    const QString path2 = SeismicTaskService::registerAttributeSliceAsset(
        &catalog, seismicAsset.id, rawVersion.id, out.result, params2, sineSgy_, outDir, &err);
    QVERIFY2(!path2.isEmpty() && path2 != path, qPrintable(path2));
    {
      QFile oldFile(path);
      QVERIFY(oldFile.open(QIODevice::ReadOnly));
      QCOMPARE(oldFile.readAll(), blob);
      paleo::sattr::SattrSectionHeader back2;
      QVector<float> values2;
      QVERIFY(paleo::sattr::readSattrSection(path2, &back2, &values2, &err));
      QCOMPARE(back2.windowHalfSamples, params2.windowHalfSamples);
    }
    const CatalogVersion derived2 = catalog.currentVersion(derived.assetId);
    QCOMPARE(derived2.path, path2);
    QVERIFY(derived2.id != firstVersionId);
    QCOMPARE(catalog.versionById(firstVersionId).sha256, derived.sha256);

    // 第三次再换参数：不得回头覆盖最初的默认文件名；回到旧参数直接复用历史版本。
    auto params3 = params;
    params3.windowHalfSamples = params.windowHalfSamples + 2;
    const QString path3 = SeismicTaskService::registerAttributeSliceAsset(
        &catalog, seismicAsset.id, rawVersion.id, out.result, params3, sineSgy_, outDir, &err);
    QVERIFY(!path3.isEmpty() && path3 != path && path3 != path2);
    {
      QFile oldFile(path);
      QVERIFY(oldFile.open(QIODevice::ReadOnly));
      QCOMPARE(oldFile.readAll(), blob);
    }
    const QString backToFirst = SeismicTaskService::registerAttributeSliceAsset(
        &catalog, seismicAsset.id, rawVersion.id, out.result, params, sineSgy_, outDir, &err);
    QCOMPARE(backToFirst, path);
    QCOMPARE(catalog.versionsForAsset(derived.assetId).size(), 3);

    // F5-2：同路径同参数但源版本变化（新 RAW 版本）不得复用旧源版本的产物。
    CatalogVersion rawVersion2 = rawVersion;
    rawVersion2.id = QStringLiteral("rawver_attrsvc_2");
    rawVersion2.versionNumber = 2;
    QVERIFY(catalog.addVersion(rawVersion2, &err));
    const QString pathV2 = SeismicTaskService::registerAttributeSliceAsset(
        &catalog, seismicAsset.id, rawVersion2.id, out.result, params, sineSgy_, outDir, &err);
    QVERIFY2(!pathV2.isEmpty() && pathV2 != path, qPrintable(err));
    const CatalogVersion derivedV2 = catalog.currentVersion(derived.assetId);
    QCOMPARE(derivedV2.parentVersionIds, QStringList{rawVersion2.id});
    QCOMPARE(catalog.versionsForAsset(derived.assetId).size(), 4);
    // 同一新源版本同参数再登记：仍幂等复用，不新增版本。
    QCOMPARE(SeismicTaskService::registerAttributeSliceAsset(
                 &catalog, seismicAsset.id, rawVersion2.id, out.result, params, sineSgy_, outDir, &err),
             pathV2);
    QCOMPARE(catalog.versionsForAsset(derived.assetId).size(), 4);

    // F5-2：源文件内容/大小变化（同路径同版本同参数）同样不得复用旧产物。
    const QString fpSource = tempDir_.filePath(QStringLiteral("fp_source.sgy"));
    {
      QFile f(fpSource);
      QVERIFY(f.open(QIODevice::WriteOnly));
      QCOMPARE(f.write("aaaa", 4), qint64(4));
    }
    CatalogAsset fpAsset;
    fpAsset.id = QStringLiteral("seis_attrsvc_fp");
    fpAsset.type = QStringLiteral("seismic");
    fpAsset.format = QStringLiteral("sgy");
    fpAsset.displayName = QStringLiteral("fp.sgy");
    QVERIFY(catalog.addAsset(fpAsset, &err));
    CatalogVersion fpVer;
    fpVer.id = QStringLiteral("rawver_fp_1");
    fpVer.assetId = fpAsset.id;
    fpVer.stage = QStringLiteral("RAW");
    fpVer.versionNumber = 1;
    fpVer.managed = false;
    fpVer.path = fpSource;
    fpVer.fileName = QStringLiteral("fp_source.sgy");
    QVERIFY(catalog.addVersion(fpVer, &err));
    const QString fpOutDir = tempDir_.filePath(QStringLiteral("attributes_fp"));
    const QString fpPath1 = SeismicTaskService::registerAttributeSliceAsset(
        &catalog, fpAsset.id, fpVer.id, out.result, params, fpSource, fpOutDir, &err);
    QVERIFY2(!fpPath1.isEmpty(), qPrintable(err));
    {
      QFile f(fpSource);
      QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
      QCOMPARE(f.write("bbbbbbbb", 8), qint64(8));
    }
    const QString fpPath2 = SeismicTaskService::registerAttributeSliceAsset(
        &catalog, fpAsset.id, fpVer.id, out.result, params, fpSource, fpOutDir, &err);
    QVERIFY2(!fpPath2.isEmpty() && fpPath2 != fpPath1, qPrintable(err));
    QCOMPARE(catalog.versionsForAsset(
                 QStringLiteral("seis_attr_seis_attrsvc_fp_envelope_il_11")).size(), 2);
  }
};

PALEO_QTEST_MAIN(TestSeismicAttrSvc)
#include "tst_seismicattrsvc.moc"
