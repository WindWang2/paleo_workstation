// tst_vdbengine — VdbEngine：通道内先来后到、交互与传输互不阻塞、取消、回调线程、析构收尾（PR-B）。
#include "../src/services/vdbengine.h"
#include "../src/services/vdbgateway.h"

#include <QTest>
#include <QThread>

#include <atomic>
#include <chrono>
#include <functional>
#include <thread>

using namespace paleo::vdb;

namespace {
using Clock = std::chrono::steady_clock;

// 在所属线程里等条件成立；条件在回调里置位。
bool waitUntil(const std::function<bool()> &condition, int timeoutMs = 10000) {
  const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
  while (!condition()) {
    if (Clock::now() > deadline) return false;
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    QThread::msleep(1);
  }
  return true;
}

VdbConnectionSettings validSettings() {
  VdbConnectionSettings settings;
  settings.software = QStringLiteral("paleo-vdb-fixture");
  settings.softwareVersion = QStringLiteral("1.0.0");
  settings.baseUrl = QStringLiteral("http://127.0.0.1:1/vdb");
  settings.developmentHttp = true;
  return settings;
}

struct Tally {
  std::atomic_int finished{0};
  std::atomic_int failures{0};
  VdbError last;
  void count(const VdbError &error) {
    last = error;
    if (error.has()) ++failures;
    ++finished;
  }
};

// 代表“在步骤之间查取消”的作业：查到取消就自己报 Cancelled。
VdbError waitForCancel(std::atomic_bool &started, const VdbJobContext &context) {
  started = true;
  while (!context.cancelled()) QThread::msleep(2);
  return {VdbErrorKind::Cancelled, QStringLiteral("cancelled between steps"), 0};
}
} // namespace

class TestVdbEngine : public QObject {
  Q_OBJECT
private slots:
  void runsJobsInOrderPerLane();
  void lanesRunConcurrently();
  void cancelMarksQueuedAndRunning();
  void lateCancelKeepsTheJobsResult();
  void progressIsDeliveredOnOwnerThread();
  void settingsReachTheGateway();
  void destructorStopsLanes();
  void interruptibleWait();
};

void TestVdbEngine::runsJobsInOrderPerLane() {
  VdbEngine engine;
  QStringList order;
  Tally tally;
  qint64 previous = 0;
  const int total = 4;
  for (int index = 0; index < total; ++index) {
    const auto id = engine.post(VdbLane::Interactive,
        [index, &order](VdbGateway &, const VdbJobContext &) {
          order.append(QString::number(index));
          return VdbError{};
        },
        [&tally](const VdbError &error) { tally.count(error); });
    QVERIFY(id > previous); // 作业号递增，界面拿它对应任务面板里的行
    previous = id;
  }
  QVERIFY2(waitUntil([&] { return tally.finished.load() == total; }), "jobs did not finish");
  QCOMPARE(tally.failures.load(), 0);
  QCOMPARE(order, (QStringList{"0", "1", "2", "3"})); // 括号：花括号里的逗号会被当成宏参数分隔符
  QVERIFY(!engine.busy(VdbLane::Interactive));
}

void TestVdbEngine::lanesRunConcurrently() {
  VdbEngine engine;
  std::atomic_bool transferStarted{false};
  Tally tally;
  engine.post(VdbLane::Transfer,
              [&transferStarted](VdbGateway &, const VdbJobContext &) {
                transferStarted = true;
                return VdbError{};
              },
              [&tally](const VdbError &error) { tally.count(error); });
  engine.post(VdbLane::Interactive,
              [&transferStarted](VdbGateway &, const VdbJobContext &context) {
                // 交互通道有自己的线程：等传输通道开工不会把自己堵死。
                const auto deadline = Clock::now() + std::chrono::seconds(5);
                while (!transferStarted.load()) {
                  if (context.cancelled() || Clock::now() > deadline)
                    return VdbError{VdbErrorKind::RemoteFailure, QStringLiteral("lanes are serialized"), 0};
                  QThread::msleep(2);
                }
                return VdbError{};
              },
              [&tally](const VdbError &error) { tally.count(error); });
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 2; }), "lanes did not both finish");
  QCOMPARE(tally.failures.load(), 0);
}

void TestVdbEngine::cancelMarksQueuedAndRunning() {
  VdbEngine engine;
  std::atomic_bool firstStarted{false};
  std::atomic_bool thirdStarted{false};
  std::atomic_bool secondRan{false};
  Tally first, second;
  const auto firstId = engine.post(VdbLane::Transfer,
      [&firstStarted](VdbGateway &, const VdbJobContext &context) { return waitForCancel(firstStarted, context); },
      [&first](const VdbError &error) { first.count(error); });
  engine.post(VdbLane::Transfer,
      [&secondRan](VdbGateway &, const VdbJobContext &) {
        secondRan = true;
        return VdbError{};
      },
      [&second](const VdbError &error) { second.count(error); });
  QVERIFY2(waitUntil([&] { return firstStarted.load(); }), "the first job did not start");
  engine.cancel(firstId); // 只取消这一个：排队中的下一个照常执行
  QVERIFY2(waitUntil([&] { return first.finished.load() == 1; }), "the cancelled job did not report");
  QVERIFY(first.last.kind == VdbErrorKind::Cancelled);
  QVERIFY2(waitUntil([&] { return second.finished.load() == 1; }), "the queued job did not run");
  QVERIFY(second.last.kind == VdbErrorKind::None);
  QVERIFY(secondRan.load());

  engine.post(VdbLane::Transfer,
      [&thirdStarted](VdbGateway &, const VdbJobContext &context) { return waitForCancel(thirdStarted, context); },
      [&first](const VdbError &error) { first.count(error); });
  engine.post(VdbLane::Transfer, [](VdbGateway &, const VdbJobContext &) { return VdbError{}; },
              [&second](const VdbError &error) { second.count(error); });
  QVERIFY2(waitUntil([&] { return thirdStarted.load(); }), "the third job did not start");
  engine.cancelAll(); // 正在执行的和排队的都取消
  QVERIFY2(waitUntil([&] { return first.finished.load() == 2 && second.finished.load() == 2; }),
           "cancelAll left a job behind");
  QVERIFY(first.last.kind == VdbErrorKind::Cancelled);
  QVERIFY(second.last.kind == VdbErrorKind::Cancelled);
  QVERIFY(!engine.busy(VdbLane::Transfer));
}

void TestVdbEngine::lateCancelKeepsTheJobsResult() {
  VdbEngine engine;
  std::atomic_bool started{false};
  Tally tally;
  engine.post(VdbLane::Transfer,
      [&started](VdbGateway &, const VdbJobContext &context) {
        // 平台已经受理了提交，取消是最后才到的：结果必须如实回报，否则调用方会把一次
        // 已经生效的上传记成取消。
        started = true;
        while (!context.cancelled()) QThread::msleep(1);
        return VdbError{};
      },
      [&tally](const VdbError &error) { tally.count(error); });
  QVERIFY2(waitUntil([&] { return started.load(); }), "the job did not start");
  engine.cancelAll();
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the job did not report");
  QCOMPARE(tally.failures.load(), 0);
  QVERIFY(!tally.last.has());
}

void TestVdbEngine::progressIsDeliveredOnOwnerThread() {
  VdbEngine engine;
  QThread *ownerThread = QThread::currentThread();
  std::atomic_int received{0};
  std::atomic_int wrong{0};
  qint64 expected = -1; // 进度经排队调用回来，一定晚于这里赋值
  const auto connection = QObject::connect(&engine, &VdbEngine::progress, &engine,
      [&](qint64 jobId, const QString &text, qint64 done, qint64 total) {
        if (QThread::currentThread() != ownerThread || jobId != expected || text != QStringLiteral("half") ||
            done != 1 || total != 2)
          ++wrong;
        ++received;
      });
  QVERIFY(connection);
  Tally tally;
  expected = engine.post(VdbLane::Transfer,
      [](VdbGateway &, const VdbJobContext &context) {
        context.progress(QStringLiteral("half"), 1, 2);
        return VdbError{};
      },
      [&tally](const VdbError &error) { tally.count(error); });
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the job did not finish");
  QVERIFY2(waitUntil([&] { return received.load() == 1; }), "progress was not delivered");
  QCOMPARE(wrong.load(), 0);
}

void TestVdbEngine::settingsReachTheGateway() {
  VdbEngine engine;
  auto settings = validSettings();
  settings.helperPort = 20000;
  engine.applySettings(settings);
  VdbConnectionSettings seen;
  Tally tally;
  const auto read = [&seen](VdbGateway &gateway, const VdbJobContext &) {
    seen = gateway.settings();
    return VdbError{};
  };
  const auto counted = [&tally](const VdbError &error) { tally.count(error); };
  engine.post(VdbLane::Interactive, read, counted);
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the settings job did not finish");
  QCOMPARE(seen.helperPort, 20000);
  QCOMPARE(seen.software, settings.software);

  // 连着改两次：后一次生效。
  settings.helperPort = 20001;
  engine.applySettings(settings);
  settings.helperPort = 20002;
  engine.applySettings(settings);
  tally.finished = 0;
  engine.post(VdbLane::Transfer, read, counted);
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the second settings job did not finish");
  QCOMPARE(seen.helperPort, 20002);

  // 没填软件身份：作业里拿到的是配置错误，不是崩溃也不是挂起。
  engine.applySettings(VdbConnectionSettings{});
  tally.finished = 0;
  engine.post(VdbLane::Interactive,
              [](VdbGateway &gateway, const VdbJobContext &) { return gateway.authenticate(); }, counted);
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the authenticate job did not finish");
  QVERIFY(tally.last.kind == VdbErrorKind::Configuration);
}

void TestVdbEngine::destructorStopsLanes() {
  const auto started = Clock::now();
  {
    VdbEngine engine;
    engine.post(VdbLane::Transfer, [](VdbGateway &, const VdbJobContext &context) {
      while (!context.cancelled()) QThread::msleep(2);
      return VdbError{};
    });
    QTest::qWait(50); // 让作业先跑起来
  }
  QVERIFY(Clock::now() - started < std::chrono::seconds(5));
}

void TestVdbEngine::interruptibleWait() {
  const auto started = Clock::now();
  QVERIFY(vdbWaitFor([] { return false; }, 120));
  QVERIFY(Clock::now() - started >= std::chrono::milliseconds(100));
  std::atomic_bool cancel{false};
  auto canceller = std::thread([&cancel] {
    QThread::msleep(30);
    cancel = true;
  });
  const auto waiting = Clock::now();
  QVERIFY(!vdbWaitFor([&cancel] { return cancel.load(); }, 60000)); // 30 毫秒后被打断
  canceller.join();
  QVERIFY(Clock::now() - waiting < std::chrono::seconds(2));
}

QTEST_GUILESS_MAIN(TestVdbEngine)
#include "tst_vdbengine.moc"
