// 层：测试壳
#include <QtTest>
#include "../support/paleo_qtest_batch.h"
#include <QLabel>
#include <QProgressBar>
#include <QSemaphore>
#include <QThread>
#include <QElapsedTimer>
#include <array>
#include <atomic>
#include <memory>
#include <stdexcept>
#include <QScopeGuard>
#include <QTreeWidget>

#include "../../src/metadata/paleoprojectstore.h"
#include "../../src/services/paleotaskservice.h"
#include "../../src/services/parallelfor.h"
#include "../../src/ui/taskpanel.h"
#include "../perfbudget_relax.h"

// PaleoTaskService (pass-2 D1/D2): worker runs on QThreadPool, byte progress is
// queued back to the GUI thread, cancel is cooperative, a layerId binding marks
// the store busy registry for the task's lifetime; TaskPanel renders rows.
class TestTaskService : public QObject
{
  Q_OBJECT
private slots:
  void interruptionCallbackCanRemoveAnotherTask_data()
  {
    QTest::addColumn<bool>("shutdown");
    QTest::newRow("project switch") << false;
    QTest::newRow("shutdown") << true;
  }

  void interruptionCallbackCanRemoveAnotherTask()
  {
    QFETCH(bool, shutdown);
    PaleoTaskService service;
    auto *first = service.beginExternal("first");
    QPointer<PaleoTask> removed = service.beginExternal("removed");
    auto *survivor = service.beginExternal("survivor");
    QPointer<PaleoTask> fresh;
    connect(first, &PaleoTask::cancelAsked, this, [&] {
      delete removed.data();
      if (!shutdown) fresh = service.beginExternal("new project");
    });
    if (shutdown) QVERIFY(service.shutdown(1000));
    else service.beginNewSession();
    QVERIFY(removed.isNull());
    QVERIFY(survivor->cancelRequested());
    if (!shutdown) {
      QVERIFY(fresh);
      QCOMPARE(fresh->session(), service.session());
      QVERIFY(!fresh->cancelRequested());
    }
  }

  void terminalObserverCanCloseTheTaskOwner_data()
  {
    QTest::addColumn<bool>("onChanged");
    QTest::newRow("status update") << true;
    QTest::newRow("completion receipt") << false;
  }

  void terminalObserverCanCloseTheTaskOwner()
  {
    QFETCH(bool, onChanged);
    PaleoProjectStore store;
    auto service = std::make_unique<PaleoTaskService>(&store);
    QPointer<PaleoTask> task = service->beginExternal("import", "import-layer");
    connect(task, onChanged ? &PaleoTask::changed : &PaleoTask::finished, this, [&] {
      service.reset();
    });
    task->finishExternal();
    QTRY_VERIFY(task.isNull());
    QVERIFY(!store.layerBusy("import-layer"));
  }

  void cancellingQueuedWorkReleasesItsLayerBeforeAWorkerIsFree()
  {
    PaleoProjectStore store;
    PaleoTaskService service(&store);
    service.setMaxWorkerThreads(1);
    QSemaphore entered, release;
    std::atomic_bool ran{false};
    const auto cleanup = qScopeGuard([&] { release.release(); service.shutdown(5000); });
    auto *active = service.start("active", [&](PaleoTask *) {
      entered.release();
      release.acquire();
      return QString();
    }, "active-layer");
    QVERIFY(entered.tryAcquire(1, 3000));

    auto payload = std::make_shared<int>(1);
    std::weak_ptr<int> pendingPayload = payload;
    QPointer<PaleoTask> queued = service.start("queued", [payload, &ran](PaleoTask *) {
      ran.store(true);
      return QString();
    }, "queued-layer");
    payload.reset();
    QVERIFY(store.layerBusy("queued-layer"));
    QSignalSpy finished(queued, &PaleoTask::finished);
    queued->requestCancel();
    queued->requestCancel();
    QCOMPARE(finished.size(), 0); // Callers connect completion observers after start() returns.
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 3000);
    QCOMPARE(queued->state(), PaleoTask::State::Cancelled);
    QVERIFY(!store.layerBusy("queued-layer"));
    QVERIFY(pendingPayload.expired());
    service.clearFinished();
    QTRY_VERIFY(queued.isNull());

    active->requestCancel();
    QVERIFY(active->running());
    QVERIFY(store.layerBusy("active-layer"));
    release.release();
    QTRY_VERIFY_WITH_TIMEOUT(!active->running(), 3000);
    QCOMPARE(active->state(), PaleoTask::State::Cancelled);
    QVERIFY(!store.layerBusy("active-layer"));
    QVERIFY(!ran.load());
  }

  void shutdownDoesNotReportDiscardedNonCancellableWorkAsSuccessful()
  {
    PaleoTaskService service;
    service.setMaxWorkerThreads(1);
    QSemaphore entered, release;
    std::atomic_bool published{false};
    const auto cleanup = qScopeGuard([&] { release.release(); service.shutdown(5000); });
    service.start("occupied", [&](PaleoTask *) {
      entered.release();
      release.acquire();
      return QString();
    });
    QVERIFY(entered.tryAcquire(1, 3000));
    auto *queued = service.startApplication("pending write", [&](PaleoTask *) {
      published = true;
      return QString();
    });
    queued->setCancellable(false);
    QVERIFY(!service.shutdown(0, false));
    QTRY_COMPARE(queued->state(), PaleoTask::State::Failed);
    QVERIFY(!queued->errorText().isEmpty());
    QVERIFY(!published.load());
  }

  void applicationScopeSurvivesSessionButSharesShutdownAndCancellation() {
    PaleoTaskService service; service.setMaxWorkerThreads(1);
    QSemaphore entered, release;
    auto *blocking = service.start("document blocker", [&](PaleoTask *) { entered.release(); release.acquire(); return QString(); });
    const auto cleanup = qScopeGuard([&] { release.release(); service.shutdown(5000, true); });
    QVERIFY(entered.tryAcquire(1, 3000)); std::atomic_bool documentRan{false}, applicationRan{false};
    auto *document = service.start("old document", [&](PaleoTask *) { documentRan = true; return QString(); });
    auto *application = service.startApplication("host deny", [&](PaleoTask *) { applicationRan = true; return QString(); });
    QCOMPARE(application->scope(), PaleoTask::Scope::Application); QVERIFY(application->layerId().isEmpty());
    service.beginNewSession(); QVERIFY(document->cancelRequested()); QVERIFY(blocking->cancelRequested());
    QVERIFY(!application->cancelRequested()); release.release();
    QTRY_VERIFY_WITH_TIMEOUT(!application->running() && !document->running(), 5000);
    QVERIFY(!documentRan.load()); QVERIFY(applicationRan.load());
    QCOMPARE(application->state(), PaleoTask::State::Succeeded); QCOMPARE(document->state(), PaleoTask::State::Cancelled);
    std::atomic_bool shutdownStarted{false};
    auto *shutdown = service.startApplication("shutdown still interrupts", [&](PaleoTask *task) {
      shutdownStarted = true; while (!task->cancelRequested()) QThread::msleep(1); return QString();
    });
    QTRY_VERIFY_WITH_TIMEOUT(shutdownStarted.load(), 3000); QVERIFY(service.shutdown(5000, true));
    QVERIFY(shutdown->cancelRequested()); QVERIFY(!shutdown->explicitCancelRequested());
  }

  void synchronousTaskAddedDeletionDoesNotStartAWorker_data() {
    QTest::addColumn<int>("mode");QTest::addColumn<bool>("deleteService");
    for(int mode=0;mode<4;++mode)for(bool service:{false,true})
      QTest::newRow(qPrintable(QString::number(mode)+(service?"-service":"-task")))<<mode<<service;
  }
  void synchronousTaskAddedDeletionDoesNotStartAWorker() {
    QFETCH(int,mode);QFETCH(bool,deleteService);PaleoProjectStore store;
    auto *service=new PaleoTaskService(&store);QPointer<PaleoTaskService> alive(service);
    std::atomic_bool ran=false;
    connect(service,&PaleoTaskService::taskAdded,this,[&](PaleoTask *task) {
      if(deleteService){delete service;service=nullptr;}else delete task;
    });
    auto worker=[&](PaleoTask*){ran=true;return QString();};PaleoTask *task=nullptr;
    if(mode==0)task=service->start("Deleted before dispatch",worker,"layer");
    else if(mode==1)task=service->start("Deleted before dispatch",worker,"layer",PaleoTask::Priority::Normal);
    else if(mode==2)task=service->beginExternal("Deleted before dispatch","layer");
    else task=service->startApplication("Deleted before dispatch",worker);
    QVERIFY(!task);QVERIFY(!ran);QVERIFY(!store.layerBusy("layer"));
    if(alive){QVERIFY(alive->tasks().isEmpty());QCOMPARE(alive->runningCount(),0);}
    delete service;
  }

  void runsOnWorkerAndReportsProgress()
  {
    PaleoProjectStore store;
    PaleoTaskService svc(&store);

    QSignalSpy added(&svc, &PaleoTaskService::taskAdded);
    std::atomic_bool workerRan{false};
    QThread *guiThread = QThread::currentThread();
    auto *t = svc.start(QStringLiteral("hash file"), [&](PaleoTask *task) {
      if (QThread::currentThread() == guiThread)
        return QStringLiteral("did not run on the pool");
      workerRan.store(true);
      for (int i = 1; i <= 4; ++i)
      {
        task->reportBytes(i * 250, 1000);
        QThread::msleep(5);
      }
      return QString();
    });

    QCOMPARE(added.count(), 1);
    QSignalSpy fin(t, &PaleoTask::finished);
    QVERIFY(fin.wait(5000));
    QVERIFY(workerRan.load());
    QCOMPARE(t->state(), PaleoTask::State::Succeeded);
    QCOMPARE(t->percent(), 100);
    QCOMPARE(t->bytesDone(), 1000);
    QCOMPARE(t->bytesTotal(), 1000);
    QCOMPARE(t->etaText(), QStringLiteral("--")); // finished → no ETA
  }

  void layerIdMarksBusyForTaskLifetime()
  {
    PaleoProjectStore store;
    PaleoTaskService svc(&store);
    QSemaphore gate;

    auto *t = svc.start(
        QStringLiteral("index"),
        [&gate](PaleoTask *) {
          gate.acquire(); // hold the worker until the test asserts busy
          return QString();
        },
        QStringLiteral("seismic.sgy"));

    QVERIFY(store.layerBusy(QStringLiteral("seismic.sgy")));
    QSignalSpy fin(t, &PaleoTask::finished);
    gate.release();
    QVERIFY(fin.wait(5000));
    QVERIFY(!store.layerBusy(QStringLiteral("seismic.sgy")));
  }

  // 反例（07 方向 Round A，G1）：同层位两个并发任务，先终态者不得提前解锁
  // busy 注册表——§35 工具门/编辑门/校验门(BUSY) 在第二个任务仍在写产物时
  // 必须继续挡该层。修复前：onTaskFinished 无条件 markLayerFree，此测试红。
  void overlappingLayerTasksHoldBusyUntilLastFinishes()
  {
    PaleoProjectStore store;
    PaleoTaskService svc(&store);
    QSemaphore gate1, gate2;

    auto *t1 = svc.start(
        QStringLiteral("index-a"),
        [&gate1](PaleoTask *) {
          gate1.acquire();
          return QString();
        },
        QStringLiteral("seismic.sgy"));
    auto *t2 = svc.start(
        QStringLiteral("index-b"),
        [&gate2](PaleoTask *) {
          gate2.acquire();
          return QString();
        },
        QStringLiteral("seismic.sgy"));
    QVERIFY(store.layerBusy(QStringLiteral("seismic.sgy")));

    QSignalSpy fin1(t1, &PaleoTask::finished);
    gate1.release();
    QVERIFY(fin1.wait(5000));
    // 第一个终态后层仍忙——第二个任务还在跑。
    QVERIFY(store.layerBusy(QStringLiteral("seismic.sgy")));

    QSignalSpy fin2(t2, &PaleoTask::finished);
    gate2.release();
    QVERIFY(fin2.wait(5000));
    // 最后一个终态才解锁。
    QVERIFY(!store.layerBusy(QStringLiteral("seismic.sgy")));
  }

  // 取消路径上的计数对账：被取消的任务同样要走一次 finished → 计数归零解锁
  // （不能只在成功路径平衡）。
  void cancelledOverlappingLayerTaskStillCounts()
  {
    PaleoProjectStore store;
    PaleoTaskService svc(&store);
    QSemaphore gate1, gate2;

    auto *t1 = svc.start(
        QStringLiteral("decode-a"),
        [&gate1](PaleoTask *) {
          gate1.acquire();
          return QString();
        },
        QStringLiteral("horizon.grd"));
    auto *t2 = svc.start(
        QStringLiteral("decode-b"),
        [&gate2](PaleoTask *) {
          gate2.acquire();
          return QString();
        },
        QStringLiteral("horizon.grd"));
    QVERIFY(store.layerBusy(QStringLiteral("horizon.grd")));

    // 取消第一个并放行：它以 Cancelled 终态走 finished。
    t1->requestCancel();
    QSignalSpy fin1(t1, &PaleoTask::finished);
    gate1.release();
    QVERIFY(fin1.wait(5000));
    QCOMPARE(t1->state(), PaleoTask::State::Cancelled);
    QVERIFY(store.layerBusy(QStringLiteral("horizon.grd")));

    QSignalSpy fin2(t2, &PaleoTask::finished);
    gate2.release();
    QVERIFY(fin2.wait(5000));
    QVERIFY(!store.layerBusy(QStringLiteral("horizon.grd")));
  }

  // 07 方向 Round A（G3）：发布失败翻转 Succeeded→Failed。此前 failPublication/
  // discardPublication 全仓零测试。锁定语义：changed 发一次、finished 不重发、
  // errorText 落位、翻转一次性（幂等）。
  void failPublicationFlipsSucceededToFailed()
  {
    PaleoProjectStore store;
    PaleoTaskService svc(&store);
    QSemaphore gate;
    auto *t = svc.start(QStringLiteral("export"), [&gate](PaleoTask *) {
      gate.acquire();
      return QString();
    });
    QSignalSpy fin(t, &PaleoTask::finished);
    gate.release();
    QVERIFY(fin.wait(5000));
    QCOMPARE(t->state(), PaleoTask::State::Succeeded);

    QSignalSpy changed(t, &PaleoTask::changed);
    t->failPublication(QStringLiteral("登记失败"));
    QCOMPARE(t->state(), PaleoTask::State::Failed);
    QCOMPARE(t->errorText(), QStringLiteral("登记失败"));
    QCOMPARE(changed.count(), 1);
    QCOMPARE(fin.count(), 1); // finished 只发一次，不因发布翻转重发

    // 一次性：非 Succeeded 态再翻是 no-op（不重复发 changed）。
    t->failPublication(QStringLiteral("再来一次"));
    QCOMPARE(t->state(), PaleoTask::State::Failed);
    QCOMPARE(t->errorText(), QStringLiteral("登记失败"));
    QCOMPARE(changed.count(), 1);
    QVERIFY(t->isFinished());
  }

  void discardPublicationFlipsSucceededToCancelled()
  {
    PaleoProjectStore store;
    PaleoTaskService svc(&store);
    QSemaphore gate;
    auto *t = svc.start(QStringLiteral("export"), [&gate](PaleoTask *) {
      gate.acquire();
      return QString();
    });
    QSignalSpy fin(t, &PaleoTask::finished);
    gate.release();
    QVERIFY(fin.wait(5000));

    QSignalSpy changed(t, &PaleoTask::changed);
    t->discardPublication();
    QCOMPARE(t->state(), PaleoTask::State::Cancelled);
    QVERIFY(t->cancelRequested()); // stale 语义：置取消位
    QCOMPARE(changed.count(), 1);
    QCOMPARE(fin.count(), 1);

    // 一次性 + 与 failPublication 互斥：Cancelled 态不再翻 Failed。
    t->failPublication(QStringLiteral("x"));
    QCOMPARE(t->state(), PaleoTask::State::Cancelled);
    QCOMPARE(changed.count(), 1);
  }

  // 默认文案分支：failPublication 空串 → 统一「成果发布失败」。
  void failPublicationDefaultMessage()
  {
    PaleoProjectStore store;
    PaleoTaskService svc(&store);
    QSemaphore gate;
    auto *t = svc.start(QStringLiteral("export"), [&gate](PaleoTask *) {
      gate.acquire();
      return QString();
    });
    QSignalSpy fin(t, &PaleoTask::finished);
    gate.release();
    QVERIFY(fin.wait(5000));
    t->failPublication(QString());
    QCOMPARE(t->state(), PaleoTask::State::Failed);
    QVERIFY(!t->errorText().isEmpty());
  }

  void cancelIsCooperative()
  {
    PaleoTaskService svc;
    auto *t = svc.start(QStringLiteral("decode"), [](PaleoTask *task) {
      while (!task->cancelRequested())
        QThread::msleep(2);
      return QString(); // returns ok but cancelRequested wins → Cancelled
    });
    QSignalSpy fin(t, &PaleoTask::finished);
    QVERIFY(!t->explicitCancelRequested());
    t->requestCancel();
    QVERIFY(t->explicitCancelRequested());
    QVERIFY(fin.wait(5000));
    QCOMPARE(t->state(), PaleoTask::State::Cancelled);
  }

  void sessionInterruptionIsNotExplicitCancellation()
  {
    PaleoTaskService svc;
    auto *task = svc.beginExternal(QStringLiteral("session interruption"));
    QSignalSpy asked(task, &PaleoTask::cancelAsked);
    svc.beginNewSession();
    QCOMPARE(asked.count(), 1);
    QVERIFY(task->cancelRequested());
    QVERIFY(!task->explicitCancelRequested());
    task->finishExternal();
    QTRY_COMPARE(task->state(), PaleoTask::State::Cancelled);
  }

  void shutdownInterruptionCanBeUpgradedToExplicitCancellation()
  {
    PaleoTaskService svc;
    auto *task = svc.beginExternal(QStringLiteral("shutdown interruption"));
    QSignalSpy asked(task, &PaleoTask::cancelAsked);
    QVERIFY(svc.shutdown(1000));
    QVERIFY(task->cancelRequested());
    QVERIFY(!task->explicitCancelRequested());
    QCOMPARE(asked.count(), 1);
    task->requestCancel();
    QVERIFY(task->explicitCancelRequested());
    task->requestCancel();
    QCOMPARE(asked.count(), 1); // An upgrade does not repeat the existing stop signal.
    task->finishExternal();
    QTRY_COMPARE(task->state(), PaleoTask::State::Cancelled);
  }

  void workerErrorBecomesFailed()
  {
    PaleoTaskService svc;
    auto *t = svc.start(QStringLiteral("import"), [](PaleoTask *) {
      return QStringLiteral("boom");
    });
    QSignalSpy fin(t, &PaleoTask::finished);
    QVERIFY(fin.wait(5000));
    QCOMPARE(t->state(), PaleoTask::State::Failed);
    QCOMPARE(t->errorText(), QStringLiteral("boom"));
  }

  // H-2：服务析构必须先让 worker 全部退出——闭包捕获的对象（这里是堆上的
  // 计数器，生产中是 DataImportService* 等）在服务析构后立即被调用方释放。
  // 旧实现孤儿化池直接返回：worker 取消后继续访问已释放对象（ASan UAF）。
  void destroyDrainsInFlightWorkers()
  {
    auto *svc = new PaleoTaskService;
    auto *shared = new std::atomic<int>(0);
    std::atomic<int> started{0};
    constexpr int kTasks = 3;
    for (int i = 0; i < kTasks; ++i)
      svc->start(QStringLiteral("long"), [shared, &started](PaleoTask *task) {
        started.fetch_add(1);
        while (!task->cancelRequested())
          QThread::msleep(2);
        QThread::msleep(30); // 取消后仍有收尾工作，期间访问捕获对象
        shared->fetch_add(1);
        return QString();
      });
    QTRY_COMPARE_WITH_TIMEOUT(started.load(), kTasks, 5000);
    delete svc; // 析构 = 取消 + 等 worker 退出
    QCOMPARE(shared->load(), kTasks);
    delete shared; // 此后不得再有 worker 触碰它
  }

  // 主线程排空时泵事件：worker 正 BlockingQueuedConnection 回主线程时，
  // shutdown() 不得互锁到超时。
  void shutdownPumpsEventsForBlockingWorker()
  {
    PaleoTaskService svc;
    QObject mainThreadObj;
    std::atomic<bool> started{false};
    std::atomic<bool> marshalled{false};
    svc.start(QStringLiteral("marshal"), [&](PaleoTask *task) {
      started = true;
      while (!task->cancelRequested())
        QThread::msleep(2);
      QMetaObject::invokeMethod(&mainThreadObj, [&] { marshalled = true; },
                                Qt::BlockingQueuedConnection);
      return QString();
    });
    QTRY_VERIFY_WITH_TIMEOUT(started.load(), 5000);
    QElapsedTimer clock;
    clock.start();
    QVERIFY(svc.shutdown(5000));
    QVERIFY(marshalled.load());
    QVERIFY2(clock.elapsed() < paleo::perfbudget::relaxedBudgetMs(4000),
             "shutdown() deadlocked against a BlockingQueued worker");
  }

  void panelRendersTaskRowWithProgress()
  {
    PaleoProjectStore store;
    PaleoTaskService svc(&store);
    TaskPanel panel(&store, &svc);
    panel.show(); // isVisibleTo() semantics need a shown parent

    QSemaphore gate;
    auto *t = svc.start(
        QStringLiteral("bin D61"),
        [&gate](PaleoTask *task) {
          task->reportBytes(512, 1024);
          gate.acquire();
          return QString();
        },
        QStringLiteral("d61.tif"));

    QTRY_VERIFY_WITH_TIMEOUT(
        panel.findChild<QProgressBar *>(QStringLiteral("taskProgress")) !=
            nullptr,
        3000);
    auto *bar =
        panel.findChild<QProgressBar *>(QStringLiteral("taskProgress"));
    QTRY_COMPARE_WITH_TIMEOUT(bar->value(), 50, 3000);

    QSignalSpy fin(t, &PaleoTask::finished);
    gate.release();
    QVERIFY(fin.wait(5000));

    // Finished row keeps the row with 「完成」 in the status column.
    panel.refresh();
    auto *list = panel.findChild<QTreeWidget *>(QStringLiteral("busyList"));
    QVERIFY(list);
    QCOMPARE(list->topLevelItemCount(), 1);
    QCOMPARE(list->topLevelItem(0)->text(4), QStringLiteral("完成"));

    svc.clearFinished();
    panel.refresh();
    QCOMPARE(list->topLevelItemCount(), 0);
  }

  // #976：任务内并行只借同一池当前空位。两个外层 worker 占满池时，
  // parallelFor 必须本地退化完成，不能排队等待自己（旧裸线程则会逃离池预算）。
  void parallelForInSaturatedPoolCompletesWithinBudget()
  {
    PaleoTaskService svc;
    svc.setMaxWorkerThreads(2);
    std::atomic<int> entered{0};
    QSemaphore go;
    constexpr int kCells = 9; // 非整除：覆盖余数分区的恰好一次契约
    std::array<std::atomic<int>, kCells> seen{};
    std::atomic_bool allInPool{true};
    std::atomic_bool poolContextMatches{true};
    std::atomic_bool duplicateSeen{false};
    std::atomic<int> completedTasks{0};

    for (int taskIndex = 0; taskIndex < 2; ++taskIndex)
    {
      auto *task = svc.start(QStringLiteral("nested-%1").arg(taskIndex),
                             [&, taskIndex](PaleoTask *) {
        if (entered.fetch_add(1) == 1)
          go.release(2);
        go.acquire();
        if (paleo::tasks::currentWorkerPool() != svc.workerPool())
          poolContextMatches.store(false);
        paleo::tasks::parallelFor(
            paleo::tasks::currentWorkerPool(), kCells, 4,
            [&, taskIndex](int, int first, int last) {
              if (!svc.workerPool()->contains(QThread::currentThread()))
                allInPool.store(false);
              for (int i = first; i < last; ++i)
              {
                const int bit = 1 << taskIndex;
                const int before =
                    seen[static_cast<std::size_t>(i)].fetch_or(bit);
                if ((before & bit) != 0)
                  duplicateSeen.store(true);
              }
            });
        completedTasks.fetch_add(1);
        return QString();
      });
      QVERIFY(task);
    }

    QTRY_COMPARE_WITH_TIMEOUT(completedTasks.load(), 2, 5000);
    QVERIFY(allInPool.load());
    QVERIFY(poolContextMatches.load());
    QVERIFY(!duplicateSeen.load());
    for (const auto &cell : seen)
      QCOMPARE(cell.load(), 0b11); // 两个外层任务各覆盖每个元素恰好一次
  }

  // #976：借来的 parallelFor lane 与外层任务同样携带所属池 TLS 上下文；嵌套并行
  // 仍借用同一池且分区内每个元素恰好覆盖一次（跨二进制模块调用导出接口）。
  void parallelForNestedLanesCarryPoolContext()
  {
    PaleoTaskService svc;
    svc.setMaxWorkerThreads(4);
    constexpr int kOuterCells = 6;
    constexpr int kInnerCells = 3;
    std::array<std::atomic<int>, kOuterCells> outerSeen{};
    std::atomic<int> innerCovered{0};
    std::atomic_bool allPoolThreads{true};
    std::atomic_bool allPoolContext{true};

    auto *task = svc.start(QStringLiteral("nested-pool-context"), [&](PaleoTask *) {
      paleo::tasks::parallelFor(svc.workerPool(), kOuterCells, 2,
                                [&](int, int first, int last) {
        if (paleo::tasks::currentWorkerPool() != svc.workerPool())
          allPoolContext.store(false);
        for (int i = first; i < last; ++i)
          outerSeen[static_cast<std::size_t>(i)].fetch_add(1);
        paleo::tasks::parallelFor(paleo::tasks::currentWorkerPool(), kInnerCells, 2,
                                  [&](int, int innerFirst, int innerLast) {
          innerCovered.fetch_add(innerLast - innerFirst);
          for (int j = innerFirst; j < innerLast; ++j)
            (void)j;
          if (!svc.workerPool()->contains(QThread::currentThread()))
            allPoolThreads.store(false);
        });
      });
      return QString();
    });
    QVERIFY(task);
    // outer parts = min(6, 2) = 2 次外层 fn 调用，每次 inner 覆盖 3 个元素 → 共覆盖 6 个内层单元。
    QTRY_COMPARE_WITH_TIMEOUT(innerCovered.load(), 2 * kInnerCells, 10000);
    QVERIFY(allPoolContext.load());
    QVERIFY(allPoolThreads.load());
    for (const auto &n : outerSeen)
      QCOMPARE(n.load(), 1);
  }

  void parallelForLaneExceptionBecomesTaskFailure()
  {
    PaleoTaskService svc;
    svc.setMaxWorkerThreads(2);
    std::atomic_bool borrowedSeen{false};
    auto *task = svc.start(QStringLiteral("parallel-error"), [&](PaleoTask *) {
      QThread *outerThread = QThread::currentThread();
      try
      {
        paleo::tasks::parallelFor(svc.workerPool(), 2, 2,
                                  [&](int, int, int) {
          if (QThread::currentThread() == outerThread)
          {
            // 留出调度窗给借调 lane 吃另一片；正确实现下几乎立即进入，
            // 只有 tryStart 失去借调能力时才走满兜底等待并随后判红。
            QElapsedTimer wait;
            wait.start();
            while (!borrowedSeen.load() && wait.elapsed() < 5000)
              QThread::msleep(1);
            return;
          }
          borrowedSeen.store(true);
          throw std::runtime_error("lane boom");
        });
      }
      catch (const std::runtime_error &e)
      {
        return QString::fromUtf8(e.what());
      }
      return QStringLiteral("parallelFor swallowed lane exception");
    });
    QSignalSpy fin(task, &PaleoTask::finished);
    QVERIFY(fin.wait(8000));
    QCOMPARE(task->state(), PaleoTask::State::Failed);
    QCOMPARE(task->errorText(), QStringLiteral("lane boom"));
    QVERIFY(borrowedSeen.load()); // 异常确实产自借调 lane，而非调用线程本地分片
  }

  // #153：beginNewSession() 会话号自增、运行中任务被取消、排队未出队的
  // 任务不跑 work（旧工程任务不在新工程里开工），终态均为 Cancelled。
  void beginNewSessionCancelsRunningAndQueued()
  {
    PaleoTaskService svc(nullptr);
    svc.setMaxWorkerThreads(1);
    std::atomic_bool firstStarted{false};
    std::atomic_bool secondRan{false};
    auto *first = svc.start(QStringLiteral("old-1"), [&](PaleoTask *task) {
      firstStarted.store(true);
      QElapsedTimer c;
      c.start();
      while (!task->cancelRequested() && c.elapsed() < paleo::perfbudget::relaxedBudgetMs(3000))
        QThread::msleep(2);
      return QString();
    });
    auto *second = svc.start(QStringLiteral("old-2"), [&](PaleoTask *) {
      secondRan.store(true);
      return QString();
    });
    QTRY_VERIFY_WITH_TIMEOUT(firstStarted.load(), 3000);
    const quint64 s0 = first->session();
    QCOMPARE(second->session(), s0);
    QCOMPARE(svc.beginNewSession(), s0 + 1);
    QCOMPARE(svc.session(), s0 + 1);
    QTRY_VERIFY_WITH_TIMEOUT(!first->running() && !second->running(), 3000);
    QCOMPARE(first->state(), PaleoTask::State::Cancelled);
    QCOMPARE(second->state(), PaleoTask::State::Cancelled);
    QVERIFY2(!secondRan.load(), "queued task ran its work after the session was reset");
    auto *fresh = svc.start(QStringLiteral("new"), [](PaleoTask *) { return QString(); });
    QCOMPARE(fresh->session(), s0 + 1);
    QSignalSpy fin(fresh, &PaleoTask::finished);
    QVERIFY(fin.wait(3000));
    QCOMPARE(fresh->state(), PaleoTask::State::Succeeded);
  }

  // 外部驱动任务：不占池线程，进度/终态由调用方上报；任务页照常出行、
  // 进度条跟随、完成显示「完成」；取消只发 cancelAsked，由调用方自己中止 IO。
  void externalTaskIsDrivenByCaller()
  {
    PaleoProjectStore store;
    PaleoTaskService svc(&store);
    TaskPanel panel(&store, &svc);
    panel.show();

    QSignalSpy added(&svc, &PaleoTaskService::taskAdded);
    PaleoTask *t = svc.beginExternal(QStringLiteral("测井相预测 · A1 · 恩平组"));
    QCOMPARE(added.size(), 1);
    QVERIFY(t->running());
    QVERIFY(!t->quiet());
    QCOMPARE(t->percent(), 0); // 起始 0%，不是跑马灯
    QCOMPARE(svc.runningCount(), 1);

    t->reportBytes(45, 100);
    t->reportDetail(QStringLiteral("predicting"));
    QTRY_COMPARE_WITH_TIMEOUT(t->percent(), 45, 3000);
    QCOMPARE(t->detailText(), QStringLiteral("predicting"));
    QProgressBar *bar = nullptr;
    QTRY_VERIFY_WITH_TIMEOUT(
        (bar = panel.findChild<QProgressBar *>(QStringLiteral("taskProgress"))) != nullptr, 3000);
    QTRY_COMPARE_WITH_TIMEOUT(bar->value(), 45, 3000);

    QSignalSpy fin(t, &PaleoTask::finished);
    t->finishExternal();
    QVERIFY(fin.wait(3000));
    QCOMPARE(t->state(), PaleoTask::State::Succeeded);
    QCOMPARE(t->percent(), 100);
    QCOMPARE(svc.runningCount(), 0);
    t->finishExternal(QStringLiteral("late")); // 终态后再报：忽略
    QTest::qWait(30);
    QCOMPARE(fin.size(), 1);
    QCOMPARE(t->state(), PaleoTask::State::Succeeded);

    panel.refresh();
    auto *list = panel.findChild<QTreeWidget *>(QStringLiteral("busyList"));
    QVERIFY(list);
    QCOMPARE(list->topLevelItemCount(), 1);
    QCOMPARE(list->topLevelItem(0)->text(4), QStringLiteral("完成"));
  }

  void externalTaskCancelAndFailureStates()
  {
    PaleoTaskService svc(nullptr);
    PaleoTask *failed = svc.beginExternal(QStringLiteral("failed"));
    PaleoTask *cancelled = svc.beginExternal(QStringLiteral("cancelled"));
    QSignalSpy asked(cancelled, &PaleoTask::cancelAsked);
    cancelled->requestCancel();
    cancelled->requestCancel(); // 幂等：只通知一次
    QCOMPARE(asked.size(), 1);
    QVERIFY(cancelled->cancelRequested());
    cancelled->finishExternal();
    failed->finishExternal(QStringLiteral("boom"));
    QTRY_VERIFY_WITH_TIMEOUT(!failed->running() && !cancelled->running(), 3000);
    QCOMPARE(cancelled->state(), PaleoTask::State::Cancelled);
    QCOMPARE(failed->state(), PaleoTask::State::Failed);
    QCOMPARE(failed->errorText(), QStringLiteral("boom"));
  }

  void externalTaskCanDispatchWorker()
  {
    PaleoTaskService svc(nullptr);
    PaleoTaskService other(nullptr);
    QSignalSpy added(&svc, &PaleoTaskService::taskAdded);
    auto *task = svc.beginExternal(QStringLiteral("external worker"));
    auto *foreign = other.beginExternal(QStringLiteral("foreign"));
    std::atomic_bool ran{false};
    QSignalSpy finished(task, &PaleoTask::finished);
    QVERIFY(!svc.dispatchOnTask(foreign, [](PaleoTask *) { return QString(); }));
    QVERIFY(svc.dispatchOnTask(task, [&](PaleoTask *) {
      ran.store(true);
      return QString();
    }));
    QVERIFY(!svc.dispatchOnTask(task, [](PaleoTask *) { return QString(); }));
    QVERIFY(finished.wait(3000));
    QVERIFY(ran.load());
    QCOMPARE(task->state(), PaleoTask::State::Succeeded);
    QCOMPARE(added.size(), 1);
    QCOMPARE(svc.tasks().size(), 1);
    QVERIFY(!svc.dispatchOnTask(task, [](PaleoTask *) { return QString(); }));

    auto *cancelled = svc.beginExternal(QStringLiteral("cancelled before dispatch"));
    cancelled->requestCancel();
    QVERIFY(!svc.dispatchOnTask(cancelled, [](PaleoTask *) { return QString(); }));
    auto *stale = svc.beginExternal(QStringLiteral("stale session"));
    svc.beginNewSession();
    QVERIFY(!svc.dispatchOnTask(stale, [](PaleoTask *) { return QString(); }));
  }

  // 会话切换/关停对外部任务同样发取消；外部任务不阻塞 shutdown（没有 worker）。
  void externalTaskReceivesSessionCancel()
  {
    PaleoTaskService svc(nullptr);
    PaleoTask *t = svc.beginExternal(QStringLiteral("ext"));
    QSignalSpy asked(t, &PaleoTask::cancelAsked);
    svc.beginNewSession();
    QCOMPARE(asked.size(), 1);
    QVERIFY(svc.shutdown(1000));
    t->finishExternal();
    QTRY_VERIFY_WITH_TIMEOUT(!t->running(), 3000);
    QCOMPARE(t->state(), PaleoTask::State::Cancelled);
  }

  // #164：终态非 quiet 任务按上限保留（删最旧），quiet 任务终态后自动移除；
  // 运行中任务永不删。
  void registryRetentionIsBounded()
  {
    PaleoTaskService svc(nullptr);
    svc.setRetention(/*maxFinished=*/3, /*quietLingerMs=*/0);
    QSemaphore hold;
    auto *running = svc.start(QStringLiteral("long"), [&hold](PaleoTask *) {
      hold.acquire();
      return QString();
    });
    QVector<qint64> ids;
    for (int i = 0; i < 8; ++i)
    {
      auto *t = svc.start(QStringLiteral("t%1").arg(i), [](PaleoTask *) { return QString(); });
      ids << t->id();
      QSignalSpy fin(t, &PaleoTask::finished);
      QVERIFY(fin.wait(3000));
    }
    for (int i = 0; i < 6; ++i)
    {
      auto *q = svc.start(QStringLiteral("slice"), [](PaleoTask *) { return QString(); },
                          QString(), /*quiet=*/true);
      QSignalSpy fin(q, &PaleoTask::finished);
      QVERIFY(fin.wait(3000));
    }
    QTRY_COMPARE_WITH_TIMEOUT(svc.tasks().size(), 4, 3000); // long + 最近 3 条
    QVERIFY(svc.tasks().contains(running));
    QVector<qint64> kept;
    for (PaleoTask *t : svc.tasks())
      if (t != running)
        kept << t->id();
    QCOMPARE(kept, (QVector<qint64>{ids[5], ids[6], ids[7]}));
    hold.release();
    QSignalSpy fin(running, &PaleoTask::finished);
    QVERIFY(fin.wait(3000));
    QTRY_COMPARE_WITH_TIMEOUT(svc.tasks().size(), 3, 3000);
  }
};

PALEO_QTEST_MAIN(TestTaskService)
#include "tst_taskservice.moc"
