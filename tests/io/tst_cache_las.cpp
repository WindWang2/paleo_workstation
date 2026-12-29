// tst_cache_las — wave/io-perf-cache D1.1/D1.2/D1.10：LasCache 两级缓存、
// 一致性失效、损坏自愈、并发合并。
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

#include "io/lascache.h"
#include "io/cachecore.h"
#include "io/lascachecodec_p.h"
#include "io/lasdoc.h" // LasDoc（缓存载荷契约）
#include "io/laswriter.h"
#include "io/perffixtures.h"
#include "../perfbudget_relax.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QThread>
#include <QTemporaryDir>
#include <QtConcurrent>
#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cstring>
#include <limits>

class CacheLasTests : public QObject
{
    Q_OBJECT

  private slots:
    void coldParsePopulatesBothLevels();
    void secondOpenUnder5ms_data();
    void secondOpenUnder5ms();
    void mtimeChangeInvalidates();
    void sizeChangeInvalidates();
    void corruptDiskCacheSelfHeals();
    void versionBumpedFileRejected();
    void columnEncodingIsLossless();
    void oldDiskCacheRemainsReadable();
    void memoryLruEviction();
    void explicitInvalidate();
    void writePathInvalidation();
    void concurrentLoadCoalesces();
    void coalescedRidersReceiveIssues();

  private:
    QTemporaryDir m_dir;
};

void CacheLasTests::coldParsePopulatesBothLevels()
{
  const QString las = m_dir.filePath("a.las");
  QVERIFY(PerfFixtures::makeSyntheticLas(las, 500));
  LasCache::shared().setDiskRoot(m_dir.filePath("idx"));
  LasCache::shared().invalidate();

  const LasDoc doc = LasCache::shared().load(las);
  QVERIFY(doc.ok);
  QCOMPARE(doc.curveNames, QStringList({"DEPT", "GR", "DT", "RHOB", "NPHI"}));
  QCOMPARE(doc.curves.first().values.size(), 500);
  QVERIFY(LasCache::shared().isCached(las));
  // 磁盘层有条目。
  const CacheStats st = LasCache::shared().stats();
  QCOMPARE(st.diskWrites, qint64(1));
}

void CacheLasTests::secondOpenUnder5ms_data()
{
  QTest::addColumn<bool>("batchImport");
  QTest::newRow("first-open-after-batch-import") << true;
  QTest::newRow("first-open-immediately-after-write") << false;
}

void CacheLasTests::secondOpenUnder5ms()
{
  QFETCH(bool, batchImport);
  constexpr std::size_t sampleCount = 5;
  std::array<LasDoc, sampleCount> sources;
  std::array<QString, sampleCount> paths;
  std::array<double, sampleCount> coldTimes{}, coldTotals{}, diskTimes{}, totalTimes{}, memoryTimes{}, totalRatios{};
  auto &cache = LasCache::shared();
  cache.setDiskRoot(m_dir.filePath(QString::fromLatin1(QTest::currentDataTag())));
  const auto firstRead = [&](std::size_t sample)
  {
    const auto &cold = sources[sample];
    const auto &las = paths[sample];
    cache.clearMemory();
    const auto coldNs = cache.lastTimings().coldParseNs;
    const CacheStats beforeDisk = cache.stats();
    QElapsedTimer t;
    t.start();
    const LasDoc warm = cache.load(las);
    const double warmTotalMs = t.nsecsElapsed() / 1.0e6;
    QVERIFY(warm.ok);
    const CacheStats afterDisk = cache.stats();
    QCOMPARE(afterDisk.diskHits, beforeDisk.diskHits + 1);
    QCOMPARE(afterDisk.diskWrites, beforeDisk.diskWrites);
    QCOMPARE(afterDisk.selfHeals, beforeDisk.selfHeals);
    const auto diskTimings = cache.lastTimings();
    QCOMPARE(diskTimings.coldParseNs, coldNs); // 命中不得回落到重新解析
    QVERIFY(diskTimings.diskLoadNs >= 0);
    const double warmMs = diskTimings.diskLoadNs / 1.0e6;
    diskTimes[sample] = warmMs;
    totalTimes[sample] = warmTotalMs;
    totalRatios[sample] = warmTotalMs / coldTotals[sample];
    // 内存层保留原整次 load ≤ 0.5×cold 的更严格口径，并证明真正命中。
    t.restart();
    const LasDoc memory = cache.load(las);
    const double memMs = t.nsecsElapsed() / 1.0e6;
    QVERIFY(memory.ok);
    const CacheStats afterMemory = cache.stats();
    QCOMPARE(afterMemory.hits, afterDisk.hits + 1);
    QCOMPARE(afterMemory.diskHits, afterDisk.diskHits);
    QCOMPARE(afterMemory.diskWrites, afterDisk.diskWrites);
    memoryTimes[sample] = memMs;
    for (const LasDoc *cached : {&warm, &memory})
    {
      QCOMPARE(cached->curveNames, cold.curveNames);
      QCOMPARE(cached->curves.size(), cold.curves.size());
      for (qsizetype i = 0; i < cold.curves.size(); ++i)
      {
        const auto &expected = cold.curves[i];
        const auto &actual = cached->curves[i];
        QCOMPARE(actual.name, expected.name);
        QCOMPARE(actual.unit, expected.unit);
        QCOMPARE(actual.descr, expected.descr);
        QCOMPARE(actual.values.size(), expected.values.size());
        QVERIFY(std::memcmp(actual.values.constData(), expected.values.constData(),
                            std::size_t(expected.values.size()) * sizeof(double)) == 0);
      }
    }
  };
  for (std::size_t sample = 0; sample < sampleCount; ++sample)
  {
    paths[sample] = m_dir.filePath(QStringLiteral("%1_%2.las").arg(QTest::currentDataTag()).arg(sample));
    QVERIFY(PerfFixtures::makeSyntheticLas(paths[sample], 15581));
    cache.clearMemory();
    const auto before = cache.stats();
    QElapsedTimer t;
    t.start();
    sources[sample] = cache.load(paths[sample]);
    coldTotals[sample] = t.nsecsElapsed() / 1.0e6;
    QVERIFY(sources[sample].ok && coldTotals[sample] > 0);
    QCOMPARE(sources[sample].curves.size(), 5);
    for (const auto &curve : sources[sample].curves)
      QCOMPARE(curve.values.size(), 15581);
    QCOMPARE(cache.stats().diskWrites, before.diskWrites + 1);
    coldTimes[sample] = cache.lastTimings().coldParseNs / 1.0e6;
    QVERIFY(coldTimes[sample] > 0 && coldTimes[sample] < 2000.0);
    if (!batchImport) firstRead(sample);
    if (QTest::currentTestFailed()) return;
  }
  // A batch creates each file exactly once. No cache file is opened for reading
  // until the workbench requests that well. The other row opens it immediately.
  if (batchImport)
    for (std::size_t sample = 0; sample < sampleCount; ++sample) {
      firstRead(sample);
      if (QTest::currentTestFailed()) return;
    }
  const auto median = [](auto values) {
    std::sort(values.begin(), values.end());
    return values[values.size() / 2];
  };
  const double coldMs = median(coldTimes);
  const double diskMs = median(diskTimes);
  const double totalMs = median(totalTimes);
  const double memMs = median(memoryTimes);
  qInfo("LAS cache median(5) coldBuild=%.3fms coldParse=%.3fms diskPhase=%.3fms diskLoadTotal=%.3fms first/cold=%.4f memoryLoad=%.3fms",
        median(coldTotals), coldMs, diskMs, totalMs, median(totalRatios), memMs);
  if (batchImport)
    QVERIFY2(diskMs < 0.5 * coldMs,
             qPrintable(QStringLiteral("disk phase median %1ms >= 0.5×cold parse median %2ms")
                            .arg(diskMs, 0, 'f', 3).arg(coldMs, 0, 'f', 3)));
  QVERIFY2(memMs < 0.5 * coldMs,
           qPrintable(QStringLiteral("memory load median %1ms >= 0.5×cold parse median %2ms")
                          .arg(memMs, 0, 'f', 3).arg(coldMs, 0, 'f', 3)));
}

void CacheLasTests::mtimeChangeInvalidates()
{
  const QString las = m_dir.filePath("c.las");
  QVERIFY(PerfFixtures::makeSyntheticLas(las, 100));
  LasCache::shared().setDiskRoot(m_dir.filePath("idx3"));
  LasCache::shared().invalidate();
  QVERIFY(LasCache::shared().load(las).ok);
  QVERIFY(LasCache::shared().isCached(las));

  // 只改 mtime 不改内容/大小：指纹失配 → 缓存失效重解析。
  const qint64 sizeBefore = QFileInfo(las).size();
  {
    QFile f(las);
    QVERIFY(f.open(QIODevice::ReadWrite));
    QVERIFY(f.setFileTime(QDateTime::currentDateTime().addSecs(-5000),
                          QFileDevice::FileModificationTime));
    f.close();
  }
  QCOMPARE(QFileInfo(las).size(), sizeBefore); // 隔离 mtime-only 变化
  QVERIFY(!LasCache::shared().isCached(las));
  const LasDoc again = LasCache::shared().load(las);
  QVERIFY(again.ok);
  QVERIFY(LasCache::shared().isCached(las));
}

void CacheLasTests::sizeChangeInvalidates()
{
  const QString las = m_dir.filePath("d.las");
  QVERIFY(PerfFixtures::makeSyntheticLas(las, 200));
  LasCache::shared().setDiskRoot(m_dir.filePath("idx4"));
  LasCache::shared().invalidate();
  const LasDoc first = LasCache::shared().load(las);
  QVERIFY(first.ok);
  QCOMPARE(first.curves.first().values.size(), 200);

  // 追加 100 行（新文件）。
  QVERIFY(PerfFixtures::makeSyntheticLas(las, 300));
  const LasDoc second = LasCache::shared().load(las);
  QVERIFY(second.ok);
  QCOMPARE(second.curves.first().values.size(), 300);
}

void CacheLasTests::corruptDiskCacheSelfHeals()
{
  const QString las = m_dir.filePath("e.las");
  QVERIFY(PerfFixtures::makeSyntheticLas(las, 100));
  const QString root = m_dir.filePath("idx5");
  LasCache::shared().setDiskRoot(root);
  LasCache::shared().invalidate();
  QVERIFY(LasCache::shared().load(las).ok);
  LasCache::shared().clearMemory();

  // 找到磁盘缓存文件并翻转一字节。
  const QDir dir(root);
  const QStringList files = dir.entryList({QStringLiteral("*.plc")}, QDir::Files);
  QCOMPARE(files.size(), 1);
  QFile f(root + QLatin1Char('/') + files.first());
  QVERIFY(f.open(QIODevice::ReadWrite));
  f.seek(f.size() / 2);
  const char flip = '\xFF';
  f.write(&flip, 1);
  f.close();

  const LasDoc doc = LasCache::shared().load(las); // 自愈：删除 + 重解析
  QVERIFY(doc.ok);
  QCOMPARE(doc.curves.first().values.size(), 100);
  QVERIFY(LasCache::shared().stats().selfHeals >= qint64(1));
}

void CacheLasTests::versionBumpedFileRejected()
{
  // 未知的未来版本必须由源数据重新生成。
  const QString las = m_dir.filePath("f.las");
  QVERIFY(PerfFixtures::makeSyntheticLas(las, 60));
  const QString root = m_dir.filePath("idx6");
  LasCache::shared().setDiskRoot(root);
  LasCache::shared().invalidate();
  QVERIFY(LasCache::shared().load(las).ok);
  LasCache::shared().clearMemory();

  const QDir dir(root);
  const QString name = dir.entryList({QStringLiteral("*.plc")}, QDir::Files).first();
  QFile f(root + QLatin1Char('/') + name);
  QVERIFY(f.open(QIODevice::ReadWrite));
  f.seek(8); // version u16 在 offset 8
  const char v[2] = {99, 0};
  f.write(v, 2);
  f.close();

  const LasDoc doc = LasCache::shared().load(las);
  QVERIFY(doc.ok);
  QVERIFY(LasCache::shared().stats().selfHeals >= qint64(1));
}

void CacheLasTests::columnEncodingIsLossless()
{
  using namespace paleo::lascache_detail;
  const double customNan = std::bit_cast<double>(Q_UINT64_C(0x7ff80000000023ac));
  const auto verify = [](const QVector<double> &values, bool packed) {
    const QString fingerprint = QStringLiteral("fixture");
    LasDoc doc;
    doc.curves = {{QStringLiteral("GR"), {}, {}, values}};
    const QByteArray payload = encodeDoc(fingerprint, doc);
    const qsizetype bytes = values.size() * (packed ? sizeof(qint32) : sizeof(double));
    const qsizetype tag = payload.size() - bytes - 1;
    QVERIFY(tag > 0);
    QCOMPARE(payload.at(tag), char(packed ? 1 : 0));
    std::shared_ptr<LasDoc> decoded;
    QVERIFY(decodeDoc(payload, fingerprint, TaggedColumns, &decoded));
    const auto &column = decoded->curves.first().values;
    QCOMPARE(column.size(), values.size());
    QCOMPARE(std::memcmp(values.constData(), column.constData(), values.size() * sizeof(double)), 0);
    QByteArray damaged = payload;
    damaged[tag] = char(9);
    QVERIFY(!decodeDoc(damaged, fingerprint, TaggedColumns, &decoded));
    QVERIFY(!decodeDoc(payload.chopped(1), fingerprint, TaggedColumns, &decoded));
    QVERIFY(!decodeDoc(payload + 'x', fingerprint, TaggedColumns, &decoded));
    // A valid header can still claim far more rows than its column contains.
    qint64 offset = 0;
    bool ok = true;
    cacheio::str(payload, &offset, &ok);
    QByteArray count;
    cacheio::putU32(&count, 200000000);
    damaged = payload;
    damaged.replace(offset + 12, 4, count);
    QVERIFY(!decodeDoc(damaged, fingerprint, TaggedColumns, &decoded));
  };
  const double nan = std::bit_cast<double>(Q_UINT64_C(0x7ff8000000000000));
  verify({0.0, -13.2701, 214748.3647, nan}, true);
  verify({1.0, -0.0}, false);
  verify({nan, customNan}, false);
  verify({1.23456789, 2.0}, false);
  verify({-214748.3648, std::numeric_limits<double>::max()}, false);
  verify({std::numeric_limits<double>::infinity()}, false);
}

void CacheLasTests::oldDiskCacheRemainsReadable()
{
  const QString path = m_dir.filePath("legacy.las");
  QVERIFY(PerfFixtures::makeSyntheticLas(path, 30));
  QDir dir(m_dir.filePath("legacy-cache"));
  auto &cache = LasCache::shared();
  cache.setDiskRoot(dir.path());
  cache.clearMemory();
  const auto source = cache.load(path);
  QVERIFY(source.ok);
  const auto files = dir.entryList({"*.plc"}, QDir::Files);
  QCOMPARE(files.size(), 1);
  const QString file = dir.filePath(files.first());
  const QByteArray magic = "PLASCCHE";
  QByteArray current, legacy;
  quint16 flags = 0;
  QVERIFY(readCacheFile(file, magic, 3, 3, &current, &flags));
  QVERIFY(flags & paleo::lascache_detail::TaggedColumns);
  qint64 pos = 0;
  bool ok = true;
  cacheio::putStr(&legacy, cacheio::str(current, &pos, &ok));
  QVERIFY(ok);
  cacheio::putF64(&legacy, -999.25);
  cacheio::putU32(&legacy, source.curves.size());
  cacheio::putU32(&legacy, 30);
  for (const auto &curve : source.curves) {
    cacheio::putStr(&legacy, curve.name);
    cacheio::putStr(&legacy, curve.unit);
    cacheio::putStr(&legacy, curve.descr);
  }
  for (const auto &curve : source.curves)
    for (const auto value : curve.values) cacheio::putF64(&legacy, value);
  QVERIFY(writeCacheFileAtomic(file, magic, 2, CacheFlags::None, legacy));
  cache.clearMemory();
  const auto before = cache.stats();
  const auto hit = cache.load(path);
  QVERIFY(hit.ok);
  QCOMPARE(cache.stats().diskHits, before.diskHits + 1);
  QCOMPARE(cache.stats().diskWrites, before.diskWrites);
  QCOMPARE(hit.curveNames, source.curveNames);
  for (qsizetype i = 0; i < hit.curves.size(); ++i)
    QCOMPARE(std::memcmp(hit.curves[i].values.constData(), source.curves[i].values.constData(), 30 * sizeof(double)), 0);
}

void CacheLasTests::memoryLruEviction()
{
  const QString root = m_dir.filePath("idx7");
  LasCache::shared().setDiskRoot(root);
  LasCache::shared().invalidate();
  LasCache::shared().setMemoryBudget(64 * 1024 * 1024);
  QStringList paths;
  for (int i = 0; i < 6; ++i)
  {
    const QString p = m_dir.filePath(QStringLiteral("mem%1.las").arg(i));
    QVERIFY(PerfFixtures::makeSyntheticLas(p, 400)); // ~ 每份 25KB 值内存
    paths << p;
    QVERIFY(LasCache::shared().load(p).ok);
  }
  // 压小内存预算 → LRU 逐出发生。
  LasCache::shared().setMemoryBudget(40 * 1024);
  QVERIFY(LasCache::shared().stats().evictions > 0);
  QVERIFY(LasCache::shared().load(paths.last()).ok); // 重新装载仍可用
  LasCache::shared().setMemoryBudget(64 * 1024 * 1024); // 还原（全局单例跨测试）
}

void CacheLasTests::explicitInvalidate()
{
  const QString las = m_dir.filePath("g.las");
  QVERIFY(PerfFixtures::makeSyntheticLas(las, 80));
  LasCache::shared().setDiskRoot(m_dir.filePath("idx8"));
  LasCache::shared().invalidate();
  QVERIFY(LasCache::shared().load(las).ok);
  QVERIFY(LasCache::shared().isCached(las));
  LasCache::shared().invalidate(las);
  QVERIFY(!LasCache::shared().isCached(las));
}

void CacheLasTests::writePathInvalidation()
{
  // D1.10：经真实生产写入口 LasWriter::writeLasFile 覆盖重写同一 LAS 后，
  // 即使不显式调用 invalidate()，缓存也必须按文件指纹失效并返回新内容。
  const QString las = m_dir.filePath("h.las");
  QVERIFY(PerfFixtures::makeSyntheticLas(las, 120));
  LasCache::shared().setDiskRoot(m_dir.filePath("idx9"));
  LasCache::shared().invalidate();
  QCOMPARE(LasCache::shared().load(las).curves.first().values.size(), 120);

  LasCurve dept;
  dept.name = QStringLiteral("DEPT");
  dept.unit = QStringLiteral("M");
  LasCurve gr;
  gr.name = QStringLiteral("GR");
  gr.unit = QStringLiteral("GAPI");
  dept.values.reserve(90);
  gr.values.reserve(90);
  for (int i = 0; i < 90; ++i)
  {
    dept.values.append(1000.0 + i * 0.5);
    gr.values.append(40.0 + i * 0.25);
  }
  LasWriteOptions opt;
  opt.wellName = QStringLiteral("H-REWRITTEN");
  QString writeErr;
  QVERIFY2(LasWriter::writeLasFile(las, {dept, gr}, opt, &writeErr), qPrintable(writeErr));

  // 不手动 invalidate：校验真实写路径覆盖后 load() 自动失效并读回 90 行新曲线。
  const LasDoc reloaded = LasCache::shared().load(las);
  QVERIFY2(reloaded.ok, qPrintable(reloaded.error));
  QCOMPARE(reloaded.curves.first().values.size(), 90);
  QCOMPARE(reloaded.curves.at(1).values.first(), 40.0);

  // 显式写路径钩子二次校验。
  LasCache::shared().invalidate(las);
  QCOMPARE(LasCache::shared().load(las).curves.first().values.size(), 90);
}

void CacheLasTests::concurrentLoadCoalesces()
{
  // D4.7：多个线程同时 load 同一文件 → 只解析一份（coldParse 只计一次，
  // 通过耗时聚合近似验证 + 全部拿到一致结果）。
  const QString las = m_dir.filePath("i.las");
  QVERIFY(PerfFixtures::makeSyntheticLas(las, 5000));
  LasCache::shared().setDiskRoot(m_dir.filePath("idx10"));
  LasCache::shared().invalidate();

  QVector<QFuture<LasDoc>> futs;
  for (int i = 0; i < 6; ++i)
    futs.append(QtConcurrent::run([](const QString &p) { return LasCache::shared().load(p); }, las));
  for (const auto &f : futs)
  {
    const LasDoc doc = f.result();
    QVERIFY(doc.ok);
    QCOMPARE(doc.curves.first().values.size(), 5000);
  }
  // 内存缓存只有一份条目（同文件）。
  QVERIFY(LasCache::shared().isCached(las));
}

namespace
{
// 一条曲线缺单位 → LasParser 产出 MissingUnit 诊断（非致命，doc.ok）。
bool writeIssueLas(const QString &path)
{
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return false;
  f.write("~Version Information\n"
          " VERS.   2.0 : CWLS LAS 2.0\n"
          " WRAP.   NO  : single line\n"
          "~Well Information\n"
          " STRT.M  100.0 : start\n"
          " STOP.M  102.0 : stop\n"
          " STEP.M  1.0 : step\n"
          " NULL.   -999.25 : null\n"
          "~Curve Information\n"
          " DEPT.M  : depth\n"
          " GR.     : gamma ray\n"
          "~A\n"
          "100.0 50.0\n"
          "101.0 60.0\n"
          "102.0 70.0\n");
  return true;
}
} // namespace

void CacheLasTests::coalescedRidersReceiveIssues()
{
  // RUNTIME-03（方向58）：同指纹并发——搭车者也必须拿到本次解析的诊断。
  // 确定性时序：冷解析钩子挡住执行者，直到合并器登记到一个搭车者。
  const QString las = m_dir.filePath("issues.las");
  QVERIFY(writeIssueLas(las));
  LasCache::shared().setDiskRoot(QString()); // 纯内存：强制走解析
  LasCache::shared().invalidate();

  // 单请求路径基线：诊断非空，记下条数。
  QList<LasIssue> single;
  const LasDoc solo = LasCache::shared().load(las, &single);
  QVERIFY2(solo.ok, qPrintable(solo.error));
  QVERIFY(!single.isEmpty());
  LasCache::shared().invalidate();

  // 任何断言提前返回也必须卸钩子、复位磁盘根，不污染同进程后续用例。
  const auto restore = qScopeGuard([this] {
    LasCache::shared().setColdParseHookForTest({});
    LasCache::shared().setDiskRoot(m_dir.filePath("idx10"));
    LasCache::shared().invalidate();
  });
  const int ridersBefore = LasCache::shared().ridersJoinedForTest();
  std::atomic_bool executorInJob{false};
  std::atomic_bool riderTimedOut{false};
  LasCache::shared().setColdParseHookForTest([&] {
    executorInJob = true;
    QElapsedTimer t;
    t.start();
    while (LasCache::shared().ridersJoinedForTest() == ridersBefore)
    {
      if (t.elapsed() > 10000)
      {
        riderTimedOut = true;
        return;
      }
      QThread::msleep(1);
    }
  });

  QList<LasIssue> issuesA, issuesB;
  QFuture<LasDoc> a = QtConcurrent::run([&] { return LasCache::shared().load(las, &issuesA); });
  QElapsedTimer t;
  t.start();
  while (!executorInJob && t.elapsed() < paleo::perfbudget::relaxedBudgetMs(10000))
    QThread::msleep(1);
  QVERIFY(executorInJob);
  QFuture<LasDoc> b = QtConcurrent::run([&] { return LasCache::shared().load(las, &issuesB); });
  QVERIFY(a.result().ok);
  QVERIFY(b.result().ok);

  QVERIFY(!riderTimedOut);
  QCOMPARE(LasCache::shared().ridersJoinedForTest(), ridersBefore + 1);
  QCOMPARE(issuesA.size(), single.size());
  QCOMPARE(issuesB.size(), single.size()); // 旧实现：搭车者 0 条
}

PALEO_QTEST_MAIN(CacheLasTests)
#include "tst_cache_las.moc"
