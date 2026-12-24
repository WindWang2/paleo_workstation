// tst_vdbengine — VdbEngine：通道内先来后到、交互与传输互不阻塞、取消、回调线程、换设置、停机收尾（PR-B）。
#include "../support/paleo_qtest_batch.h"
#include "../src/services/vdbengine.h"
#include "../src/services/vdbgateway.h"

#include <QHostAddress>
#include <QTcpServer>
#include <QTest>
#include <QThread>

#include <atomic>
#include <chrono>
#include <functional>
#include <limits>
#include <memory>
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
  VdbError last; // 只在引擎所属线程上写（完成回调）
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

// 只接不应的服务端：请求发进来就一直没有应答，用来把一次网关调用钉在“进行中”。
class BlackHole {
public:
  BlackHole() {
    listening = server.listen(QHostAddress::LocalHost, 0);
    QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
      // 接下来就攥着（套接字的父亲是 server），不断开也不回。
      while (server.hasPendingConnections()) server.nextPendingConnection();
    });
  }
  bool listening = false;
  quint16 port() const { return server.serverPort(); }

private:
  QTcpServer server;
};

// 把网关当前的连接设置抄出来的作业，配合 Tally 用。
VdbError readSettings(VdbConnectionSettings &seen, VdbGateway &gateway) {
  seen = gateway.settings();
  return VdbError{};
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
  void progressCallbackOutlivingItsJob();
  void settingsReachTheGateway();
  void aTakenSettingsRequestIsNotOverwritten();
  void settingsCoalesceBehindARunningJob();
  void queuedJobsAreReportedWhenTheEngineStops();
  void postAfterShutdownAlsoEmitsFinished();
  void cancellationReachesAGatewayCallInFlight();
  void busyIgnoresInternalRequests();
  void callbackMayDestroyTheEngine();
  void destructorStopsLanes();
  void interruptibleWait();
  void jobsPostedRightBeforeShutdownAreReported();
  // 放最后：修复前这两条分别是用已释放的内存和解引用空指针。
  void settingsAreIgnoredAfterShutdown();
  void aRetiredLaneReportsWhenItsJobFinallyEnds();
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
  std::atomic_bool interactiveStarted{false};
  Tally transfer, interactive;
  // 先投的作业等后投的作业开工：两条通道要是串在一条线程上，它等的人永远排在自己后面。
  engine.post(VdbLane::Transfer,
      [&interactiveStarted](VdbGateway &, const VdbJobContext &context) {
        const auto deadline = Clock::now() + std::chrono::seconds(5);
        while (!interactiveStarted.load()) {
          if (context.cancelled() || Clock::now() > deadline)
            return VdbError{VdbErrorKind::RemoteFailure, QStringLiteral("lanes are serialized"), 0};
          QThread::msleep(2);
        }
        return VdbError{};
      },
      [&transfer](const VdbError &error) { transfer.count(error); });
  engine.post(VdbLane::Interactive,
      [&interactiveStarted](VdbGateway &, const VdbJobContext &) {
        interactiveStarted = true;
        return VdbError{};
      },
      [&interactive](const VdbError &error) { interactive.count(error); });
  QVERIFY2(waitUntil([&] { return transfer.finished.load() == 1 && interactive.finished.load() == 1; }),
           "lanes did not both finish");
  QCOMPARE(transfer.failures.load(), 0);
  QCOMPARE(interactive.failures.load(), 0);
}

void TestVdbEngine::cancelMarksQueuedAndRunning() {
  VdbEngine engine;
  std::atomic_bool firstStarted{false};
  std::atomic_bool secondRan{false};
  std::atomic_bool thirdStarted{false};
  std::atomic_bool release{false}; // 测试调完 cancelAll 才放第三个作业走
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
      [&thirdStarted, &release](VdbGateway &, const VdbJobContext &context) {
        thirdStarted = true;
        while (!release.load()) QThread::msleep(1); // 等测试发话才走，那时取消标志早已设好
        return context.cancelled() ? VdbError{VdbErrorKind::Cancelled, QStringLiteral("cancelled between steps"), 0}
                                   : VdbError{};
      },
      [&first](const VdbError &error) { first.count(error); });
  secondRan = false;
  engine.post(VdbLane::Transfer,
      [&secondRan](VdbGateway &, const VdbJobContext &) {
        secondRan = true;
        return VdbError{};
      },
      [&second](const VdbError &error) { second.count(error); });
  QVERIFY2(waitUntil([&] { return thirdStarted.load(); }), "the third job did not start");
  engine.cancelAll(); // 正在执行的和排队的都取消
  release = true;
  QVERIFY2(waitUntil([&] { return first.finished.load() == 2 && second.finished.load() == 2; }),
           "cancelAll left a job behind");
  QVERIFY(first.last.kind == VdbErrorKind::Cancelled);
  QVERIFY(second.last.kind == VdbErrorKind::Cancelled);
  QVERIFY(!secondRan.load()); // 排队中被取消的作业不执行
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
  std::atomic_int wrong{0};
  std::atomic_int progressSignals{0}, finishedSignals{0};
  qint64 expected = -1; // 进度经排队调用回来，一定晚于这里赋值
  // 直连：槽在发信号的线程里执行，线程断言才分辨得出“从哪个线程发的”。队列连接的话 Qt 会自己
  // 把调用转回所属线程，断言永远成立。
  QVERIFY(QObject::connect(&engine, &VdbEngine::progress, &engine,
      [&wrong, &progressSignals, ownerThread, &expected](qint64 jobId, const QString &text, qint64 done,
                                                         qint64 total) {
        if (QThread::currentThread() != ownerThread || jobId != expected || text != QStringLiteral("half") ||
            done != 1 || total != 2)
          ++wrong;
        ++progressSignals;
      },
      Qt::DirectConnection));
  QVERIFY(QObject::connect(&engine, &VdbEngine::finished, &engine,
      [&wrong, &finishedSignals, ownerThread](qint64, const VdbError &error) {
        if (QThread::currentThread() != ownerThread || error.has()) ++wrong;
        ++finishedSignals;
      },
      Qt::DirectConnection));
  const auto id = engine.post(VdbLane::Transfer,
      [](VdbGateway &, const VdbJobContext &context) {
        context.progress(QStringLiteral("half"), 1, 2);
        return VdbError{};
      },
      [&wrong, ownerThread](const VdbError &error) {
        if (QThread::currentThread() != ownerThread || error.has()) ++wrong;
      });
  expected = id;
  QVERIFY2(waitUntil([&] { return progressSignals.load() == 1 && finishedSignals.load() == 1; }),
           "progress or finished was not delivered");
  QTest::qWait(20); // 完成回调排在 finished 信号之后，同一次投递里就到
  QCOMPARE(wrong.load(), 0);
}

// 作业把进度回调留到返回之后再调（没守“只在作业返回之前有效”的约定）：不能崩，也不能给已经结束的
// 作业号再发进度。
void TestVdbEngine::progressCallbackOutlivingItsJob() {
  std::function<void(const QString &, qint64, qint64)> lateProgress;
  {
    VdbEngine engine;
    std::atomic_int progressSignals{0};
    QObject::connect(&engine, &VdbEngine::progress, &engine,
                     [&progressSignals](qint64, const QString &, qint64, qint64) { ++progressSignals; });
    Tally tally;
    engine.post(VdbLane::Interactive,
        [&lateProgress](VdbGateway &, const VdbJobContext &context) {
          context.progress(QStringLiteral("inside the job"), 1, 2); // 作业返回之前的进度照常送出
          lateProgress = context.progress;
          return VdbError{};
        },
        [&tally](const VdbError &error) { tally.count(error); });
    QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the job did not finish");
    QVERIFY2(waitUntil([&] { return progressSignals.load() == 1; }), "progress inside the job was not delivered");
    lateProgress(QStringLiteral("after the job"), 2, 2); // 作业已经返回：这个作业号不该再有进度
    QTest::qWait(100);
    QCOMPARE(progressSignals.load(), 1);
  } // 引擎销毁：通道线程随之退出，调度器也被删掉
  QTest::qWait(200);
  lateProgress(QStringLiteral("after the engine"), 3, 3); // 只能是空操作
  QTest::qWait(50);
}

void TestVdbEngine::settingsReachTheGateway() {
  VdbEngine engine;
  auto settings = validSettings();
  settings.helperPort = 20000;
  engine.applySettings(settings);
  VdbConnectionSettings seen;
  Tally tally;
  const auto counted = [&tally](const VdbError &error) { tally.count(error); };
  engine.post(VdbLane::Interactive, [&seen](VdbGateway &gateway, const VdbJobContext &) {
    return readSettings(seen, gateway);
  }, counted);
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the settings job did not finish");
  QCOMPARE(seen.helperPort, 20000);
  QCOMPARE(seen.software, settings.software);

  // 连着改两次、通道还没来得及跑：后来的盖掉先来的。
  settings.helperPort = 20001;
  engine.applySettings(settings);
  settings.helperPort = 20002;
  engine.applySettings(settings);
  tally.finished = 0;
  engine.post(VdbLane::Transfer, [&seen](VdbGateway &gateway, const VdbJobContext &) {
    return readSettings(seen, gateway);
  }, counted);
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

// 设置请求已经被通道取走、它的完成回调却还没回到所属线程：这时再改设置不能写进那个取走就作废的盒子。
void TestVdbEngine::aTakenSettingsRequestIsNotOverwritten() {
  VdbEngine engine;
  auto settings = validSettings();
  settings.helperPort = 20000;
  engine.applySettings(settings);
  std::atomic_bool taken{false}; // 排在设置请求后面的作业跑完，说明通道已经把设置取走
  engine.post(VdbLane::Interactive, [&taken](VdbGateway &, const VdbJobContext &) {
    taken = true;
    return VdbError{};
  });
  // 所属线程这段时间不处理事件：完成回调回不来，槽位还占着。
  const auto deadline = Clock::now() + std::chrono::seconds(5);
  while (!taken.load() && Clock::now() < deadline) QThread::msleep(1);
  QVERIFY(taken.load());
  settings.helperPort = 20001;
  engine.applySettings(settings);
  VdbConnectionSettings seen;
  Tally tally;
  engine.post(VdbLane::Interactive, [&seen](VdbGateway &gateway, const VdbJobContext &) {
    return readSettings(seen, gateway);
  }, [&tally](const VdbError &error) { tally.count(error); });
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the read job did not finish");
  QCOMPARE(seen.helperPort, 20001);
}

// 阻塞作业占着通道时连改两次设置：只留一份、后来的盖掉先来的，后面的作业看到的是最后那份。
void TestVdbEngine::settingsCoalesceBehindARunningJob() {
  VdbEngine engine;
  std::atomic_bool started{false};
  std::atomic_bool release{false};
  Tally blocker, reader;
  engine.post(VdbLane::Interactive, [&started, &release](VdbGateway &, const VdbJobContext &) {
    started = true;
    while (!release.load()) QThread::msleep(1);
    return VdbError{};
  }, [&blocker](const VdbError &error) { blocker.count(error); });
  QVERIFY2(waitUntil([&] { return started.load(); }), "the blocking job did not start");
  auto settings = validSettings();
  settings.helperPort = 20000;
  engine.applySettings(settings);
  settings.helperPort = 20001;
  engine.applySettings(settings);
  VdbConnectionSettings seen;
  engine.post(VdbLane::Interactive, [&seen](VdbGateway &gateway, const VdbJobContext &) {
    return readSettings(seen, gateway);
  }, [&reader](const VdbError &error) { reader.count(error); });
  release = true;
  QVERIFY2(waitUntil([&] { return blocker.finished.load() == 1 && reader.finished.load() == 1; }),
           "the jobs did not finish");
  QCOMPARE(seen.helperPort, 20001);
}

// 停机时还在排队的作业：引擎还活着，它们必须有个交代，busy() 也要回到假。
void TestVdbEngine::queuedJobsAreReportedWhenTheEngineStops() {
  VdbEngine engine;
  std::atomic_bool started{false};
  std::atomic_bool secondRan{false};
  Tally first, second, late;
  engine.post(VdbLane::Interactive,
      [&started](VdbGateway &, const VdbJobContext &) {
        started = true;
        QThread::msleep(300); // 停机的时候它正在跑
        return VdbError{VdbErrorKind::Cancelled, QStringLiteral("cancelled between steps"), 0};
      },
      [&first](const VdbError &error) { first.count(error); });
  engine.post(VdbLane::Interactive,
      [&secondRan](VdbGateway &, const VdbJobContext &) {
        secondRan = true;
        return VdbError{};
      },
      [&second](const VdbError &error) { second.count(error); });
  QVERIFY2(waitUntil([&] { return started.load(); }), "the first job did not start");
  engine.shutdown();
  QVERIFY2(waitUntil([&] { return first.finished.load() == 1 && second.finished.load() == 1; }),
           "a queued job was never reported");
  QVERIFY(first.last.kind == VdbErrorKind::Cancelled);
  QVERIFY(second.last.kind == VdbErrorKind::Cancelled);
  QVERIFY(!secondRan.load());
  QVERIFY(!engine.busy(VdbLane::Interactive));

  engine.post(VdbLane::Interactive, [](VdbGateway &, const VdbJobContext &) { return VdbError{}; },
              [&late](const VdbError &error) { late.count(error); });
  QVERIFY2(waitUntil([&] { return late.finished.load() == 1; }), "post after shutdown was not answered");
  QVERIFY(late.last.kind == VdbErrorKind::Configuration);
}

// 停机之后投递的作业：除了完成回调，finished 信号也要发——只听信号的调用方同样得知道这个作业号的结局。
void TestVdbEngine::postAfterShutdownAlsoEmitsFinished() {
  VdbEngine engine;
  std::atomic_int finishedSignals{0};
  qint64 reportedId = 0;
  VdbError reported;
  QObject::connect(&engine, &VdbEngine::finished, &engine,
                   [&finishedSignals, &reportedId, &reported](qint64 id, const VdbError &error) {
                     ++finishedSignals;
                     reportedId = id;
                     reported = error;
                   });
  engine.shutdown();
  const auto id = engine.post(VdbLane::Interactive, [](VdbGateway &, const VdbJobContext &) { return VdbError{}; });
  QVERIFY2(waitUntil([&] { return finishedSignals.load() == 1; }), "post after shutdown emitted no finished signal");
  QCOMPARE(reportedId, id);
  QVERIFY(reported.kind == VdbErrorKind::Configuration);
}

// 取消要能打断正在进行的那次网关调用，而不是等它自己超时。
void TestVdbEngine::cancellationReachesAGatewayCallInFlight() {
  BlackHole helper;
  QVERIFY2(helper.listening, "could not listen");
  VdbEngine engine;
  auto settings = validSettings();
  settings.helperPort = helper.port();
  settings.inactivityTimeoutMs = 5000; // 没有取消的话，这次取票要等这么久才超时
  engine.applySettings(settings);
  std::atomic_bool entered{false};
  Tally tally;
  engine.post(VdbLane::Interactive,
      [&entered](VdbGateway &gateway, const VdbJobContext &) {
        entered = true;
        return gateway.authenticate(); // 取票请求发出去就卡在服务端
      },
      [&tally](const VdbError &error) { tally.count(error); });
  QVERIFY2(waitUntil([&] { return entered.load(); }), "the job did not start");
  QTest::qWait(100); // 让请求真的发出去
  const auto cancelledAt = Clock::now();
  engine.cancelAll();
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }, 3000), "the gateway call ignored the cancel");
  QVERIFY(tally.last.kind == VdbErrorKind::Cancelled);
  QVERIFY(Clock::now() - cancelledAt < std::chrono::milliseconds(2500));
}

void TestVdbEngine::busyIgnoresInternalRequests() {
  VdbEngine engine;
  engine.applySettings(validSettings());
  QVERIFY(!engine.busy(VdbLane::Interactive));
  QVERIFY(!engine.busy(VdbLane::Transfer));
  Tally tally;
  engine.post(VdbLane::Interactive, [](VdbGateway &, const VdbJobContext &) { return VdbError{}; },
              [&tally](const VdbError &error) { tally.count(error); });
  QVERIFY(engine.busy(VdbLane::Interactive));
  QVERIFY(!engine.busy(VdbLane::Transfer));
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the job did not finish");
  QVERIFY(!engine.busy(VdbLane::Interactive));
}

void TestVdbEngine::callbackMayDestroyTheEngine() {
  std::atomic_int finishedSignals{0};
  auto *engine = new VdbEngine; // 在自己的完成回调里销毁
  QObject::connect(engine, &VdbEngine::finished, engine,
                   [&finishedSignals](qint64, const VdbError &) { ++finishedSignals; });
  engine->post(VdbLane::Interactive, [](VdbGateway &, const VdbJobContext &) { return VdbError{}; },
               [engine](const VdbError &) { delete engine; });
  QVERIFY2(waitUntil([&] { return finishedSignals.load() == 1; }), "the finished signal was not emitted");
  QTest::qWait(100); // 回调里销毁之后，引擎自己不能再回去碰已经释放的成员
}

void TestVdbEngine::destructorStopsLanes() {
  const auto started = Clock::now();
  std::atomic_bool running{false};
  {
    VdbEngine engine;
    engine.post(VdbLane::Transfer, [&running](VdbGateway &, const VdbJobContext &context) {
      running = true;
      while (!context.cancelled()) QThread::msleep(2);
      return VdbError{};
    });
    QVERIFY2(waitUntil([&] { return running.load(); }), "the job did not start"); // 析构时它正在跑
  }
  QVERIFY(Clock::now() - started < std::chrono::seconds(5));
}

void TestVdbEngine::interruptibleWait() {
  const auto started = Clock::now();
  QVERIFY(vdbWaitFor([] { return false; }, 120));
  QVERIFY(Clock::now() - started >= std::chrono::milliseconds(100));

  std::atomic_bool cancel{false};
  std::thread canceller([&cancel] {
    QThread::msleep(30);
    cancel = true;
  });
  const auto waiting = Clock::now();
  const bool interrupted = vdbWaitFor([&cancel] { return cancel.load(); }, 60000); // 30 毫秒后被打断
  const auto waited = Clock::now() - waiting;
  canceller.join(); // 先收线程再断言：断言失败直接返回的话，没 join 的线程会让进程被 terminate
  QVERIFY(!interrupted);
  QVERIFY(waited < std::chrono::seconds(2));

  // 负数和零没有意义：当成立刻等满，不空转也不干等取消。
  const auto atOnce = Clock::now();
  QVERIFY(vdbWaitFor([] { return false; }, -1));
  QVERIFY(vdbWaitFor([] { return false; }, 0));
  QVERIFY(Clock::now() - atOnce < std::chrono::milliseconds(100));

  // 超大的毫秒数：等待内部的算术不能溢出成一个负数、再变成一次睡不到头的 msleep——取消照样打得断它。
  // 状态经 shared_ptr 共享：失败分支 detach 后线程仍持有一份，不悬垂栈引用。
  auto hugeCancel = std::make_shared<std::atomic_bool>(false);
  auto hugeReturned = std::make_shared<std::atomic_bool>(false);
  auto hugeInterrupted = std::make_shared<std::atomic_bool>(false);
  std::thread hugeWait([hugeCancel, hugeReturned, hugeInterrupted] {
    hugeInterrupted->store(!vdbWaitFor([hugeCancel] { return hugeCancel->load(); }, (std::numeric_limits<int>::max)()));
    hugeReturned->store(true);
  });
  QTest::qWait(50); // 让它真的等进去
  hugeCancel->store(true);
  const auto cancellingAt = Clock::now();
  while (!hugeReturned->load() && Clock::now() - cancellingAt < std::chrono::seconds(3)) QThread::msleep(5);
  if (!hugeReturned->load()) {
    hugeWait.detach(); // 它还睡在里面：join 会挂住，而带活线程的 std::thread 析构会让进程被 terminate
    QFAIL("vdbWaitFor ignored the cancel for a huge timeout");
  }
  hugeWait.join();
  QVERIFY(hugeInterrupted->load());
}

// 投递之后不等通道线程接到就叫停机：请求也必须有交代。请求进的是带锁的队列，不靠通道线程的事件循环
// 转一手——事件循环退出之前还派不派发一轮，各平台不一样。
void TestVdbEngine::jobsPostedRightBeforeShutdownAreReported() {
  VdbEngine engine;
  std::atomic_bool ran{false};
  std::atomic_int cancelled{0};
  std::atomic_int completed{0};
  const auto job = [&ran](VdbGateway &, const VdbJobContext &) {
    ran = true;
    return VdbError{};
  };
  const auto done = [&cancelled, &completed](const VdbError &error) {
    // 赶上执行的如实报成功，没赶上的按取消回报：两种都可能，就是不能没有下文。
    if (error.kind == VdbErrorKind::Cancelled) ++cancelled;
    else if (!error.has()) ++completed;
  };
  for (int index = 0; index < 4; ++index)
    engine.post(index % 2 == 0 ? VdbLane::Interactive : VdbLane::Transfer, job, done);
  engine.shutdown(); // 所属线程没回过事件循环：通道线程多半还没开始处理这几个请求
  QVERIFY2(waitUntil([&] { return cancelled.load() + completed.load() == 4; }),
           "a request posted right before shutdown was lost");
  QVERIFY(ran.load() == (completed.load() > 0)); // 报成功的必然真跑过
  QVERIFY(!engine.busy(VdbLane::Interactive));
  QVERIFY(!engine.busy(VdbLane::Transfer));
}

void TestVdbEngine::settingsAreIgnoredAfterShutdown() {
  VdbEngine engine;
  engine.shutdown();
  engine.applySettings(validSettings()); // 通道的调度器已经随线程销毁：只记下，不排请求
}

// 停机等不到的那条通道退休之后线程还在跑；引擎还活着：排在后面的作业等不到执行了，通道一退休就按取消
// 回报（不必等前面那个跑完）；正在跑的那个最后跑完时结果照常回报。
void TestVdbEngine::aRetiredLaneReportsWhenItsJobFinallyEnds() {
  auto engine = std::make_unique<VdbEngine>();
  std::atomic_bool started{false};
  std::atomic_bool firstDone{false};
  std::atomic_bool secondRan{false};
  std::atomic_bool reportedBeforeTheFirstEnded{false};
  Tally first, second;
  engine->post(VdbLane::Transfer,
      [&started](VdbGateway &, const VdbJobContext &) {
        started = true;
        QThread::msleep(600); // 不理会取消的长作业
        return VdbError{};
      },
      [&first, &firstDone](const VdbError &error) {
        first.count(error);
        firstDone = true;
      });
  QVERIFY2(waitUntil([&] { return started.load(); }), "the first job did not start");
  engine->post(VdbLane::Transfer,
      [&secondRan](VdbGateway &, const VdbJobContext &) {
        secondRan = true;
        return VdbError{};
      },
      [&second, &firstDone, &reportedBeforeTheFirstEnded](const VdbError &error) {
        reportedBeforeTheFirstEnded = !firstDone.load();
        second.count(error);
      });
  engine->shutdown(1); // 等不到：这条通道退休，线程还在跑
  QVERIFY(engine->busy(VdbLane::Transfer)); // 正在跑的那个还没完
  engine->cancelAll(); // 退休之后这些调用都不能崩
  engine->applySettings(validSettings());
  QVERIFY(!engine->busy(VdbLane::Interactive));
  QVERIFY2(waitUntil([&] { return second.finished.load() == 1; }, 300), "the queued job waited for the running one");
  QVERIFY(second.last.kind == VdbErrorKind::Cancelled);
  QVERIFY(!secondRan.load());
  QVERIFY(reportedBeforeTheFirstEnded.load());
  QVERIFY2(waitUntil([&] { return first.finished.load() == 1; }), "the retired lane never reported");
  QVERIFY(!first.last.has()); // 作业没理会取消，结果如实回报
  QVERIFY(!engine->busy(VdbLane::Transfer));
}

PALEO_QTEST_GUILESS_MAIN( TestVdbEngine )
#include "tst_vdbengine.moc"