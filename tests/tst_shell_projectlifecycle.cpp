// 层：测试壳（#275 UIS-07 / #282 UIS-09 / #236 工程切换残留批 / #226 解释
// 登记链接线——真实主窗壳级回归）
//
// 共用同一个 AppContext + PaleoMainWindow + attachWorkflows 真实壳，驱动
// 「工程生命周期 × 组装根接线」边界：入口调用时现取 projectDir/gpkg（#275）、
// 关窗/切工程检查 QgsProject 脏状态（#282）、切工程状态残留（#236）。
#include "metadata/releasestore.h"
#include "metadata/metastore.h"
#include "workflow/projectopen.h"
#include <QApplication>
#include <QComboBox>
#include <QAction>
#include <QAbstractButton>
#include <QDockWidget>
#include <QTabBar>
#include <QDateTime>
#include <QDialog>
#include <QDomDocument>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <qgsvectorlayer.h>
#include <qgsgeometry.h>
#include <QPushButton>
#include <QDirIterator>
#include <QSettings>
#include <QSignalSpy>
#include <QSemaphore>
#include <QScopeGuard>
#include <QStatusBar>
#include <QTemporaryDir>
#include <QTimer>
#include <QTreeWidget>
#include <QToolButton>
#include <QtTest>
#include <QListWidget>

#include <algorithm>
#include <functional>
#include <memory>
#include <atomic>

#include "../src/app/appcontext.h"
#include "../src/catalog/datacatalog.h"
#include "../src/domain/arearules.h"
#include "../src/workflow/aichatcontroller.h"
#include "../src/workflow/commanddispatcher.h"
#include "../src/io/dataimportservice.h"
#include "../src/metadata/projectlock.h"
#include "../src/qgis/qgiscanvascontroller.h"
#include "../src/qgis/qgislayerservice.h"
#include "../src/qgis/qgisprojectservice.h"
#include "../src/services/paleotaskservice.h"
#include "../src/services/errorhub.h"
#include "../src/services/previewdoc.h"
#include "../src/ui/layers/layertreepanel.h"
#include "../src/ui/notifications/paleonotify.h"
#include "../src/ui/notifications/notificationcenter.h"
#include "../src/ui/pages/datalist.h"
#include "../src/ui/paleomainwindow.h"
#include "../src/ui/realization/realizationpanel.h"
#include "../src/ui/workspacedockdocuments.h"
#include "../src/ui/datapreview/datapreviewtabs.h"
#include "../src/ui/seismicsection/seismicsectiondockwidget.h"
#include "../src/workflow/faultinterpretationcontroller.h"
#include "../src/workflow/realizationworkflow.h" // #973 批4：注入实证用例的类型断言
#include "../src/workflow/registration.h" // #973 批3：注入实证用例的类型断言
#include "../src/workflow/surfacegridding.h"
#include "../src/workflow/wellsitingworkflow.h"

#include <qgsproject.h>
#include <qgsmapcanvas.h>
#include <qgssnappingutils.h>

namespace
{

// 5×5 平面散点（同 tst_surfacegridding_thread 夹具口径，网格化最小输入）。
QByteArray planeScatter()
{
  QByteArray t;
  for (int j = 0; j <= 4; ++j)
    for (int i = 0; i <= 4; ++i)
      t += QByteArray::number(i * 100.0) + ' ' + QByteArray::number(j * 100.0) + ' ' +
           QByteArray::number(1000.0 + i * 2.0 + j) + '\n';
  return t;
}

bool writeFile(const QString &path, const QByteArray &data)
{
  if (!QDir().mkpath(QFileInfo(path).absolutePath()))
    return false;
  QFile f(path);
  if (!f.open(QIODevice::WriteOnly))
    return false;
  f.write(data);
  return true;
}

} // namespace

class TestShellProjectLifecycle : public QObject
{
  Q_OBJECT
public:
  explicit TestShellProjectLifecycle(AppContext *ctx, QObject *parent = nullptr)
    : QObject(parent), m_ctx(ctx)
  {
  }

private:
  AppContext *m_ctx = nullptr;
  PaleoMainWindow *m_win = nullptr;
  // #282：跨测试函数存活的工程目录（函数内 QTemporaryDir 会随测试返回销毁，
  // 后续 writeProject/关窗就写给已删目录）。
  QTemporaryDir m_dirA;
  QTemporaryDir m_dirB;
  QString m_qgzA;
  QString m_qgzB;

  DataListPanel *listPanel() const { return m_win->findChild<DataListPanel *>(); }
  LayerTreePanel *layerPanel() const { return m_win->findChild<LayerTreePanel *>(); }
  seismic::SeismicSectionDockWidget *sectionDock() const
  {
    return m_win->findChild<seismic::SeismicSectionDockWidget *>();
  }
  QListWidget *recentList() const
  {
    return m_win->findChild<QListWidget *>(QStringLiteral("recentProjectsList"));
  }

  // 注册层位资产 + 受管 RAW 版本（散点文本真实落盘 projectDir 下）。
  bool addHorizonAsset(DataCatalog *cat, const QDir &dir, const QString &assetId)
  {
    if (!cat)
      return false;
    CatalogAsset a;
    a.id = assetId;
    a.type = QStringLiteral("horizon");
    a.format = QStringLiteral("csv");
    a.displayName = assetId + QStringLiteral(".csv");
    QString err;
    if (!cat->addAsset(a, &err))
      return false;
    const QString verId = cat->nextVersionId();
    const QString rel = DataCatalog::managedPath(QStringLiteral("RAW"), assetId, verId,
                                                 QStringLiteral("h.csv"));
    const QString abs = dir.filePath(rel);
    if (!writeFile(abs, planeScatter()))
      return false;
    CatalogVersion v;
    v.id = verId;
    v.assetId = assetId;
    v.stage = QStringLiteral("RAW");
    v.versionNumber = 1;
    v.managed = true;
    v.path = rel;
    v.fileName = QStringLiteral("h.csv");
    v.sha256 = DataCatalog::sha256FileHex(abs, &err);
    if (v.sha256.isEmpty())
      return false;
    return cat->addVersion(v, &err);
  }

  // #226：注册地震资产（合成 SGY 不必真实存在——注入只看资产/版本身份，
  // 体加载在 syncSeismicVolumeToDocks 内部按文件存在性跳过）。
  bool addSeismicAsset(DataCatalog *cat, const QString &assetId)
  {
    if (!cat)
      return false;
    CatalogAsset a;
    a.id = assetId;
    a.type = QStringLiteral("seismic");
    a.format = QStringLiteral("sgy");
    a.displayName = assetId + QStringLiteral(".sgy");
    QString err;
    if (!cat->addAsset(a, &err))
      return false;
    CatalogVersion v;
    v.id = cat->nextVersionId();
    v.assetId = assetId;
    v.stage = QStringLiteral("RAW");
    v.versionNumber = 1;
    v.managed = false;
    v.path = QStringLiteral("sg.sgy"); // 相对工程目录；不存在 → 不装体
    v.fileName = QStringLiteral("sg.sgy");
    return cat->addVersion(v, &err);
  }

  // 轮询等待任务终态（网格化异步跑在任务池）。
  static bool waitFinished(PaleoTask *task, int timeoutMs = 30000) {
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < timeoutMs)
    {
      if (task->state() != PaleoTask::State::Running)
        return true;
      QApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    return task->state() != PaleoTask::State::Running;
  }

  static bool hasPublishedRaster(const QTemporaryDir &project)
  {
    QDirIterator files(project.filePath(QStringLiteral("artifacts/derived")),
                       {QStringLiteral("*.tif")}, QDir::Files, QDirIterator::Subdirectories);
    return files.hasNext();
  }

  // armed 在模态窗出现后点 griddingOkButton（无该按钮则 reject）。
  static void armGriddingDialogCloser()
  {
    auto closer = std::make_shared<int>(0);
    auto fn = std::make_shared<std::function<void()>>();
    *fn = [closer, fn]() mutable {
      if (++(*closer) > 200) // ~10 s 上限，防悬挂
        return;
      if (auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
      {
        if (auto *ok = dlg->findChild<QAbstractButton *>(QStringLiteral("griddingOkButton")))
          ok->click();
        else
          dlg->reject();
        return;
      }
      QTimer::singleShot(50, [fn]() { (*fn)(); });
    };
    QTimer::singleShot(50, [fn]() { (*fn)(); });
  }

  // armed 关闭随后出现的任意模态窗（WellTopsEditorDialog 等）；出现与否
  // 返回给调用方断言（门放行 → 对话框真实弹出）。
  static void armAnyDialogCloser(bool *seen)
  {
    auto closer = std::make_shared<std::pair<int, bool *>>(0, seen);
    auto fn = std::make_shared<std::function<void()>>();
    *fn = [closer, fn]() mutable {
      if (++closer->first > 200)
        return;
      if (auto *dlg = qobject_cast<QDialog *>(QApplication::activeModalWidget()))
      {
        *closer->second = true;
        dlg->reject();
        return;
      }
      QTimer::singleShot(50, [fn]() { (*fn)(); });
    };
    QTimer::singleShot(50, [fn]() { (*fn)(); });
  }

private slots:
  void initTestCase()
  {
    QVERIFY2(m_ctx->ready(), "AppContext failed to bring up QgisRuntime");
    QSettings(QStringLiteral("paleo"), QStringLiteral("paleo")).clear();
    m_win = new PaleoMainWindow(m_ctx->canvasCtl(), m_ctx->projectSvc(),
                                m_ctx->layerSvc(), m_ctx->toolSvc(), m_ctx->selection(), m_ctx->stratigraphyWf());
    m_win->setLayerProfileService(m_ctx->layerProfileSvc());
    m_win->setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(),
                             m_ctx->petroPhysSvc(), m_ctx->wellSectionStore(),
                             m_ctx->wellSectionFaultStore());
    m_win->setStorageGovernanceController(m_ctx->storageGovernance()); // #973：与 main.cpp 同一装配
    m_win->setGriddingWorkflow(m_ctx->griddingWf()); // #973 批2：网格化编排与 main.cpp 同一装配
    m_win->setRegistrationWorkflow(m_ctx->registrationWf()); // #973 批3：配准编排与 main.cpp 同一装配
    m_win->setRealizationWorkflow(m_ctx->realizationWf()); // #973 批4：realization 编排与 main.cpp 同一装配
    m_win->setFolderImportWorkflow(m_ctx->folderImportWf());
    m_win->setProjectOpenWorkflow(m_ctx->projectOpenWf());
    m_win->setGraphWorkflows(m_ctx->dataGraphWf(), m_ctx->derivationWf());
    m_win->setProjectSetupWorkflowFactory([this](QObject *parent) { return m_ctx->createProjectSetupWorkflow(parent); });
    m_win->setWellSectionWorkflowFactory([this](DataCatalog *catalog, QObject *parent) { return m_ctx->createWellSectionWorkflow(catalog, parent); });
    m_win->attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(),
                           m_ctx->compositionWf(), m_ctx->validationWf(),
                           m_ctx->importSvc(), m_ctx->seismicLink(),
                           m_ctx->processingSvc(), m_ctx->store(),
                           m_ctx->editingSvc(), m_ctx->layoutSvc(), m_ctx->taskSvc());
    QVERIFY(listPanel());
    m_win->show();
    QApplication::processEvents();
  }

  void cleanupTestCase()
  {
    m_win->setProjectSaveAskForTesting(nullptr); // 缝里的栈上 lambda 不得存活
    delete m_win;
    m_win = nullptr;
  }

  // #275：attach 期工程未开，三入口闸住并提示「先打开工程」（门本身保留）。
  void gatesBlockedBeforeProjectOpen()
  {
    QVERIFY(m_ctx->projectSvc()->projectPath().isEmpty());
    auto *bar = m_win->statusBar();
    bar->clearMessage();

    emit listPanel()->gridHorizonRequested(QStringLiteral("ast-nope"));
    QVERIFY2(bar->currentMessage().contains(QStringLiteral("先打开工程")),
             "网格化入口在无工程时必须闸住并提示先打开工程");

    bar->clearMessage();
    emit listPanel()->topsEditRequested(QStringLiteral("ast-nope"));
    QVERIFY2(bar->currentMessage().contains(QStringLiteral("先打开工程")),
             "编辑分层入口在无工程时必须闸住并提示先打开工程");

    bar->clearMessage();
    // 面运算信号在 LayerTreePanel 上——直发信号，走同一 lambda。
    if (auto *lp = layerPanel())
    {
      bar->clearMessage();
      emit lp->surfaceOpsRequested(QString());
      QVERIFY2(bar->currentMessage().contains(QStringLiteral("先打开工程")) ||
                   bar->currentMessage().contains(QStringLiteral("需要已打开的工程")),
               "面运算入口在无工程时必须闸住并提示");
    }
  }

  // #275：打开工程后网格化入口放行——参数表 → 任务真实启动。
  void griddingTaskStartsAfterProjectOpen()
  {
    QTemporaryDir dirA;
    QVERIFY(dirA.isValid());
    QVERIFY(m_ctx->projectSvc()->createProject(dirA.filePath(QStringLiteral("a.qgz"))));
    QApplication::processEvents(); // projectOpened → catalog 原地重绑

    QVERIFY(addHorizonAsset(m_ctx->importSvc()->catalog(), QDir(dirA.path()),
                            QStringLiteral("hz-a1")));

    QSignalSpy added(m_ctx->taskSvc(), &PaleoTaskService::taskAdded);
    armGriddingDialogCloser();
    emit listPanel()->gridHorizonRequested(QStringLiteral("hz-a1"));
    // 门放行 → 弹参数表（closer 代点 OK）→ taskSvc->start。
    QTRY_VERIFY2_WITH_TIMEOUT(!added.isEmpty(), "网格化任务必须真实启动", 15000);
    QVERIFY2(!m_win->statusBar()->currentMessage().contains(QStringLiteral("先打开工程")),
             "工程已打开时不得再提示先打开工程");
    auto *task = added.last().at(0).value<PaleoTask *>();
    QVERIFY(task);
    QVERIFY2(waitFinished(task), "网格化任务须在时限内完成");
    QCOMPARE(task->state(), PaleoTask::State::Succeeded);
    // The worker completes before owner-thread publication. Keep this project's
    // directory alive until the registered raster has been written.
    QTRY_VERIFY2_WITH_TIMEOUT(hasPublishedRaster(dirA),
                             qPrintable(m_win->statusBar()->currentMessage()), 10000);
  }

  // #275：切到第二个工程后入口跟随新工程（projectDir 不钉死首工程），
  // 产物落第二个工程受管区。
  void griddingFollowsProjectSwitch()
  {
    QTemporaryDir dirB;
    QVERIFY(dirB.isValid());
    QVERIFY(m_ctx->projectSvc()->createProject(dirB.filePath(QStringLiteral("b.qgz"))));
    QApplication::processEvents();

    QVERIFY(addHorizonAsset(m_ctx->importSvc()->catalog(), QDir(dirB.path()),
                            QStringLiteral("hz-b1")));

    QSignalSpy added(m_ctx->taskSvc(), &PaleoTaskService::taskAdded);
    armGriddingDialogCloser();
    emit listPanel()->gridHorizonRequested(QStringLiteral("hz-b1"));
    QTRY_VERIFY2_WITH_TIMEOUT(!added.isEmpty(), "切工程后网格化任务必须真实启动", 15000);
    auto *task = added.last().at(0).value<PaleoTask *>();
    QVERIFY(task);
    QVERIFY2(waitFinished(task), "网格化任务须在时限内完成");
    QCOMPARE(task->state(), PaleoTask::State::Succeeded);

    // Wait for publication, excluding the worker's staging file.
    QTRY_VERIFY2_WITH_TIMEOUT(hasPublishedRaster(dirB),
                             qPrintable(m_win->statusBar()->currentMessage()), 10000);

    // #973 批2：两次网格化（跨工程）共用组装根注入的同一只 SurfaceGriddingWorkflow
    //（#481 P3-9 的复用语义由显式注入保证；objectName+findChild 寻址已删）——
    // 视图不持有任何网格化 workflow 实例，实例不再随命令次数累积（结构上不可能）；
    // 上面的端到端成功（栅格已发布）即注入实例干活的实证——壳内已无第二条构造路径。
    QVERIFY2(m_win->findChildren<SurfaceGriddingWorkflow *>().isEmpty(),
             "网格化 workflow 不得挂窗下（视图不持有业务对象）");
    QVERIFY2(m_ctx->griddingWf(), "组装根必须持有共享网格化 workflow（生产注入源）");
  }

  // #973 批3：临时配准编排归组装根显式注入——未注入入口明确失败（不隐式
  // 自建）、注入后「预览信号 → 壳入口 → workflow → 状态栏」接线端到端、
  // 视图不持有业务对象。
  void provisionalRegistrationUsesInjectedWorkflow()
  {
    auto *preview = m_win->findChild<DataPreviewTabs *>();
    QVERIFY(preview);
    auto *bar = m_win->statusBar();

    QVERIFY2(m_win->findChildren<RegistrationWorkflow *>().isEmpty(),
             "配准 workflow 不得挂窗下（视图不持有业务对象）");
    QVERIFY2(m_ctx->registrationWf(), "组装根必须持有共享配准 workflow（生产注入源）");

    // 未注入：入口明确失败，且不得隐式自建（装配缺口如实上屏）。
    m_win->setRegistrationWorkflow(nullptr);
    bar->clearMessage();
    emit preview->provisionalRegistrationRequested(QStringLiteral("ast-nope"), {});
    QVERIFY2(bar->currentMessage().contains(QStringLiteral("临时配准服务未注入")),
             qPrintable(bar->currentMessage()));
    QVERIFY2(m_win->findChildren<RegistrationWorkflow *>().isEmpty(),
             "未注入触发后视图仍不得自建配准 workflow");

    // 重新注入（先摘旧接线再重接）：不存在资产经 workflow 诚实失败——
    // registrationFailed 接线端到端把「临时配准失败：…」带上状态栏。
    m_win->setRegistrationWorkflow(m_ctx->registrationWf());
    bar->clearMessage();
    emit preview->provisionalRegistrationRequested(QStringLiteral("ast-nope"), {});
    QVERIFY2(bar->currentMessage().contains(QStringLiteral("临时配准失败")),
             qPrintable(bar->currentMessage()));
  }

  // #973 批4：realization 集合编排归组装根显式注入——workflow 级 busy 接线
  // 到达面板；未注入入口明确失败（不隐式自建）；重新注入后不存在集合经
  // workflow 诚实失败，证明「面板 intent → 壳入口 → workflow → 状态栏」端到端。
  void realizationUsesInjectedWorkflow()
  {
    // 前序 griddingFollowsProjectSwitch 已在同一有状态壳夹具里打开工程；
    // 那次 projectOpened 应已重绑注入实例。这里直接断言前提，不再额外切工程
    // （本用例位于工程入口用例前，避免扰动后续共享状态）。
    QVERIFY2(!m_ctx->projectSvc()->projectPath().isEmpty(),
             "realization 注入用例须跟随前序工程切换用例运行（共享壳夹具）");

    auto *rsPanel = m_win->findChild<RealizationPanel *>(QStringLiteral("realizationPanel"));
    QVERIFY(rsPanel);
    auto *bar = m_win->statusBar();

    QVERIFY2(m_win->findChildren<RealizationWorkflow *>().isEmpty(),
             "realization workflow 不得挂窗下（视图不持有业务对象）");
    QVERIFY2(m_ctx->realizationWf(), "组装根必须持有共享 realization workflow（生产注入源）");
    QVERIFY2(m_ctx->realizationWf()->isBound(),
             "projectOpened 必须把注入实例重绑到当前 catalog/projectDir");

    QSignalSpy panelBusySpy(rsPanel, &RealizationPanel::busyChanged);
    emit m_ctx->realizationWf()->busyChanged(true);
    QVERIFY2(rsPanel->isBusy(), "workflow busy=true 必须经注入接线到达 realization 面板");
    emit m_ctx->realizationWf()->busyChanged(false);
    QVERIFY2(!rsPanel->isBusy(), "workflow busy=false 必须经注入接线到达 realization 面板");
    QCOMPARE(panelBusySpy.size(), 2);

    // 初始注入 + projectOpened 重绑：不存在集合经 workflow 诚实失败（错误带
    // 集合 id），证明 attach 后的工程边界绑定已生效。
    bar->clearMessage();
    emit rsPanel->deriveStatsRequested(QStringLiteral("rs-nope"));
    QVERIFY2(bar->currentMessage().contains(QStringLiteral("rs-nope")),
             qPrintable(bar->currentMessage()));

    // 未注入：入口明确失败，且不得隐式自建（装配缺口如实上屏）。
    const auto restoreRealization = qScopeGuard(
        [this] { m_win->setRealizationWorkflow(m_ctx->realizationWf()); });
    m_win->setRealizationWorkflow(nullptr);
    bar->clearMessage();
    emit rsPanel->deriveStatsRequested(QStringLiteral("rs-nope"));
    QVERIFY2(bar->currentMessage().contains(QStringLiteral("不确定性集合服务未注入")),
             qPrintable(bar->currentMessage()));
    bar->clearMessage();
    emit rsPanel->diffRequested(QStringLiteral("rs-nope"), QStringLiteral("rs-other"));
    QVERIFY2(bar->currentMessage().contains(QStringLiteral("不确定性集合服务未注入")),
             qPrintable(bar->currentMessage()));
    QVERIFY2(m_win->findChildren<RealizationWorkflow *>().isEmpty(),
             "未注入触发后视图仍不得自建 realization workflow");

    // 重新注入（先摘旧接线再重接）：不存在集合经 workflow 诚实失败——
    // 状态栏不再是装配缺口文案，而是带集合 id 的领域错误。
    m_win->setRealizationWorkflow(m_ctx->realizationWf());
    bar->clearMessage();
    emit rsPanel->deriveStatsRequested(QStringLiteral("rs-nope"));
    const QString message = bar->currentMessage();
    QVERIFY2(!message.isEmpty() && !message.contains(QStringLiteral("不确定性集合服务未注入")),
             qPrintable(message));
    QVERIFY2(message.contains(QStringLiteral("rs-nope")), qPrintable(message));
  }

  // #275：编辑分层入口调用时现取 projectDir——开工程后不再闸住，且对话框
  // 真实弹出（WellTopsEditorDialog 模态，测试代为关闭）。
  void topsEditGateFetchesProjectAtCallTime()
  {
    auto *bar = m_win->statusBar();
    bar->clearMessage();
    bool seen = false;
    armAnyDialogCloser(&seen);
    emit listPanel()->topsEditRequested(QStringLiteral("ast-nope"));
    QTRY_VERIFY_WITH_TIMEOUT(seen, 10000);
    QVERIFY2(!bar->currentMessage().contains(QStringLiteral("先打开工程")),
             "工程已打开时编辑分层不得再提示先打开工程");
  }

  // #275：面运算入口调用时现取 projectDir——开工程后门放行（真实进入
  // 参数表模态，测试代关），不得再报「先打开工程」。
  void surfaceOpsGateFetchesProjectAtCallTime()
  {
    auto *lp = layerPanel();
    if (!lp)
      QSKIP("LayerTreePanel 缺席（无图层平台环境）");
    auto *bar = m_win->statusBar();
    bar->clearMessage();
    // 门放行 → promptIsopach 参数表真实弹出（有 ≥2 栅格声明时是模态）。
    LayerDeclaration r1;
    r1.layerId = QStringLiteral("r1");
    r1.type = QStringLiteral("raster");
    r1.source = QStringLiteral("/fake/r1.tif");
    m_ctx->layerSvc()->declare(r1);
    LayerDeclaration r2;
    r2.layerId = QStringLiteral("r2");
    r2.type = QStringLiteral("raster");
    r2.source = QStringLiteral("/fake/r2.tif");
    m_ctx->layerSvc()->declare(r2);
    bool seen = false;
    armAnyDialogCloser(&seen);
    emit lp->surfaceOpsRequested(QString());
    QTRY_VERIFY_WITH_TIMEOUT(seen, 10000);
    QApplication::processEvents();
    QVERIFY2(!bar->currentMessage().contains(QStringLiteral("先打开工程")) &&
                 !bar->currentMessage().contains(QStringLiteral("需要已打开的工程")),
             "工程已打开时面运算不得再报先打开工程");
  }

  // #282：切换工程前查 QgsProject 脏状态——「取消」原地不动，「保存」
  // 先落盘再切。询问走注入 seam（替身模态框）。
  // 注：QgisProjectService 单实例复用同一 QgsProject（clear+read），当前
  // 工程就是切换前的那个；新建的第二个工程经 createProject 完整落成，
  // 切回第一个工程即可同时覆盖「取消原地不动 / 保存落盘再切」两分支。
  void switchProjectAsksWhenDirty()
  {
    QVERIFY(m_dirA.isValid());
    m_qgzA = m_dirA.filePath(QStringLiteral("a.qgz"));
    QVERIFY(m_ctx->projectSvc()->createProject(m_qgzA));
    QApplication::processEvents();
    QCOMPARE(m_ctx->projectSvc()->projectPath(), m_qgzA);

    // 第二个工程完整落成（createProject 自带 manifest/受管目录结构——
    // writeProject 需要它）。当前工程切到 B。
    QVERIFY(m_dirB.isValid());
    m_qgzB = m_dirB.filePath(QStringLiteral("b.qgz"));
    QVERIFY(m_ctx->projectSvc()->createProject(m_qgzB));
    QApplication::processEvents();
    QCOMPARE(m_ctx->projectSvc()->projectPath(), m_qgzB);

    // 真实用户动作改脏当前工程 B：翻转工程吸附开关（setSnappingConfig →
    // setDirty）。询问语义针对「切走前在场的工程」，造脏必须落在 B 上。
    QgsProject *proj = m_ctx->projectSvc()->project();
    auto snap = proj->snappingConfig();
    snap.setEnabled(!snap.enabled());
    proj->setSnappingConfig(snap);
    QVERIFY2(proj->isDirty(), "吸附开关切换后工程应为脏状态");

    auto *list = recentList();
    QVERIFY(list);
    auto *item = new QListWidgetItem(m_qgzA, list);
    item->setData(Qt::UserRole, m_qgzA);

    int askCount = 0;
    auto choice = PaleoNotify::SaveChoice::Cancel;
    m_win->setProjectSaveAskForTesting(
        [&askCount, &choice](const QString &, const QString &) {
          ++askCount;
          return choice;
        });
    const auto resetAsk = qScopeGuard([this] { m_win->setProjectSaveAskForTesting(nullptr); });

    // 「取消」：原地不动（仍停留在 B），目标工程不得被打开。
    emit list->itemActivated(item);
    QApplication::processEvents();
    QCOMPARE(askCount, 1);
    QCOMPARE(m_ctx->projectSvc()->projectPath(), m_qgzB);

    // 「保存」：先写当前工程（B 的 .qgz mtime 更新）再切到 A，只问一次。
    // 切换经 ProjectOpenWorkflow 异步打开（openProjectAsync）——等终态。
    QTest::qWait(60); // 保证 mtime 可辨
    const QDateTime before = QFileInfo(m_qgzB).lastModified();
    choice = PaleoNotify::SaveChoice::Save;
    QSignalSpy finished(m_ctx->projectSvc(), &QgisProjectService::openFinished);
    emit list->itemActivated(item);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000);
    QVERIFY(finished.first().first().toBool());
    QCOMPARE(askCount, 2);
    QCOMPARE(m_ctx->projectSvc()->projectPath(), m_qgzA);
    QVERIFY2(QFileInfo(m_qgzB).lastModified() > before,
             "选保存后当前工程 .qgz 必须落盘（mtime 更新）");

  }

  // #282：干净的工程切换不打扰——一次询问都不弹。
  void switchCleanProjectDoesNotAsk()
  {
    QTemporaryDir source, destination;
    QVERIFY(source.isValid() && destination.isValid());
    auto *service = m_ctx->projectSvc();
    const auto close = qScopeGuard([this] { m_ctx->closeProject(); });
    const auto target = destination.filePath("destination.qgz");
    QVERIFY(service->createProject(target));
    QVERIFY(service->createProject(source.filePath("source.qgz")));
    QVERIFY2(service->writeProject(), qPrintable(service->lastErrors().join('\n')));
    QVERIFY2(!m_ctx->projectSvc()->project()->isDirty(), "写盘后工程应为干净");

    int askCount = 0;
    m_win->setProjectSaveAskForTesting(
        [&askCount](const QString &, const QString &) {
          ++askCount;
          return PaleoNotify::SaveChoice::Cancel;
        });
    const auto resetAsk = qScopeGuard([this] { m_win->setProjectSaveAskForTesting(nullptr); });
    auto *list = recentList();
    QVERIFY(list);
    QListWidgetItem *item = nullptr;
    for (int i = 0; i < list->count(); ++i)
      if (list->item(i)->data(Qt::UserRole).toString() == target) { item = list->item(i); break; }
    QVERIFY2(item, "最近列表应含本用例创建的目标工程");
    QSignalSpy finished(service, &QgisProjectService::openFinished);
    emit list->itemActivated(item);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000);
    QVERIFY(finished.first().first().toBool());
    QCOMPARE(service->projectPath(), target);
    QCOMPARE(askCount, 0); // 不脏不问
  }

  void projectSaveAndPartialLayerCommitKeepUnfinishedEdits() {
    QTemporaryDir dir;
    QVERIFY(m_ctx->projectSvc()->createProject(dir.filePath("edits.qgz")));
    auto *project = m_ctx->projectSvc()->project();
    QList<QgsVectorLayer *> layers;
    for (const auto &name : {QStringLiteral("aaa"), QStringLiteral("bbb"), QStringLiteral("ccc")}) {
      auto *layer = new QgsVectorLayer("Point?crs=EPSG:4326", name, "memory");
      QVERIFY(project->addMapLayer(layer));
      QVERIFY(layer->startEditing());
      QgsFeature added(layer->fields());
      added.setGeometry(QgsGeometry::fromPointXY(QgsPointXY(1, 2)));
      QVERIFY(layer->addFeature(added));
      layers << layer;
    }
    std::sort(layers.begin(), layers.end(), [](const auto *a, const auto *b) { return a->id() < b->id(); });
    auto *save = m_win->findChild<QAction *>("saveProjectAction");
    QVERIFY(save);
    save->trigger();
    for (auto *layer : layers) {
      QVERIFY(layer->isEditable() && layer->isModified());
      QVERIFY(m_win->statusBar()->currentMessage().contains(layer->name()));
    }
    auto *pending = m_win->statusBar()->findChild<QToolButton *>("projectPendingEdits");
    QVERIFY(pending && pending->menu());
    QCOMPARE(pending->menu()->actions().size(), 3);
    auto reject = connect(layers[1], &QgsVectorLayer::beforeCommitChanges, layers[1],
                          [layer = layers[1]] { layer->setAllowCommit(false); });
    m_win->setProjectSaveAskForTesting([](const QString &, const QString &) { return PaleoNotify::SaveChoice::Save; });
    const auto cleanup = qScopeGuard([this] { m_win->setProjectSaveAskForTesting(nullptr); });
    const bool expectsDialog = QApplication::platformName() != QStringLiteral("offscreen");
    QString failureText;
    QTimer dismissFailure;
    connect(&dismissFailure, &QTimer::timeout, this, [&] {
      for (auto *box : m_win->findChildren<QMessageBox *>(QString(), Qt::FindDirectChildrenOnly)) {
        if (!box->isModal() || box->icon() != QMessageBox::Critical ||
            box->windowTitle() != PaleoMainWindow::tr("保存编辑失败")) continue;
        dismissFailure.stop();
        failureText = box->text();
        box->accept();
        return;
      }
    });
    if (expectsDialog) dismissFailure.start(10);
    QVERIFY(!m_win->resolveDirtyLayerEdits());
    if (expectsDialog) {
      QVERIFY2(failureText.contains(layers[1]->name()), qPrintable(failureText));
      QVERIFY2(failureText.contains(PaleoMainWindow::tr("已提交：%1").arg(layers[0]->name())), qPrintable(failureText));
      QVERIFY2(failureText.contains(PaleoMainWindow::tr("尚未提交：%1").arg(layers[2]->name())), qPrintable(failureText));
    }
    QVERIFY(!layers[0]->isEditable());
    QVERIFY(layers[1]->isEditable() && layers[1]->isModified());
    QVERIFY(layers[2]->isEditable() && layers[2]->isModified());
    disconnect(reject);
    layers[1]->setAllowCommit(true);
    // Retry from the same project-save menu. Each action still owns its original layer.
    QVERIFY(!pending->menu()->actions().first()->isEnabled());
    for (auto *action : pending->menu()->actions())
      if (action->isEnabled()) action->trigger();
    for (auto *layer : layers) {
      QVERIFY(!layer->isEditable());
      QCOMPARE(layer->featureCount(), 1);
    }
    QVERIFY(pending->isHidden());
  }

  void missingProjectSetupFactoryIsExplicit()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    QVERIFY(m_ctx->projectSvc()->createProject(dir.filePath(QStringLiteral("missing-factory.qgz"))));
    const auto closeProject = qScopeGuard([this] { m_ctx->closeProject(); }); // 工程必须先于临时目录销毁。
    QApplication::processEvents();
    m_ctx->errorHub()->clear();
    NotificationCenter notifications(m_win, m_ctx->errorHub()); // 复刻生产呈现层，PaleoNotify 才入账。
    m_win->setProjectSetupWorkflowFactory({});
    const auto restore = qScopeGuard([this] {
      m_win->setProjectSetupWorkflowFactory([this](QObject *parent) { return m_ctx->createProjectSetupWorkflow(parent); });
      m_ctx->errorHub()->clear();
    });
    QString reason;
    QVERIFY2(m_win->commandDispatcher()->trigger(QStringLiteral("project.sources"), m_win->commandDispatcher()->currentContext(), {}, &reason), qPrintable(reason));
    bool reported = false;
    for (const ErrorHub::Entry &entry : m_ctx->errorHub()->entries())
      reported = reported || entry.text.contains(QStringLiteral("工程设置编排未注入"));
    QVERIFY(reported);
  }

  void projectSourcesAsksOnceBeforeOpeningDialog()
  {
    QVERIFY(m_ctx->projectSvc()->createProject(m_dirB.filePath(QStringLiteral("sources.qgz"))));
    QApplication::processEvents();
    const auto projectPath = m_ctx->projectSvc()->projectPath();
    auto *project = m_ctx->projectSvc()->project();
    project->setDirty(true);
    int askCount = 0;
    m_win->setProjectSaveAskForTesting([&askCount](const QString &, const QString &) {
      ++askCount;
      return PaleoNotify::SaveChoice::Discard;
    });
    const auto cleanup = qScopeGuard([this, project] {
      m_win->setProjectSaveAskForTesting(nullptr);
      project->setDirty(false);
    });
    auto *action = m_win->findChild<QAction *>(QStringLiteral("projectSourcesAction"));
    QVERIFY(action);
    QVERIFY(action->isEnabled());
    bool sawSourcesDialog = false;
    QTimer closer;
    connect(&closer, &QTimer::timeout, this, [&] {
      if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
        sawSourcesDialog = dialog->objectName() == QStringLiteral("projectSetupDialog");
        dialog->reject();
      }
    });
    closer.start(10);
    action->trigger();
    closer.stop();
    QVERIFY(sawSourcesDialog);
    QCOMPARE(askCount, 1);
    QCOMPARE(m_ctx->projectSvc()->projectPath(), projectPath);
    QVERIFY(project->isDirty()); // Discard authorizes continuation; it does not save the project.
  }

  // #282：关窗同样查工程脏状态——取消不关、保存关且落盘。
  // PW-008：只读实例关窗时只能放弃/取消；即便测试缝回「保存」也绝不写 .qgz，
  // 服务层 writeProject 同样拒绝。
  void readOnlyCloseNeverWritesProject()
  {
    QApplication::processEvents();
    const QString qgz = m_ctx->projectSvc()->projectPath();
    QVERIFY(!qgz.isEmpty());
    QgsProject *proj = m_ctx->projectSvc()->project();
    auto snap = proj->snappingConfig();
    snap.setEnabled(!snap.enabled());
    proj->setSnappingConfig(snap);
    QVERIFY(proj->isDirty());
    m_win->setProjectReadOnly(true);
    m_ctx->projectSvc()->setReadOnly(true);
    QVERIFY(!m_ctx->projectSvc()->writeProject());
    int askCount = 0;
    m_win->setProjectSaveAskForTesting([&askCount](const QString &, const QString &) {
      ++askCount;
      return PaleoNotify::SaveChoice::Save;
    });
    QTest::qWait(60);
    const QDateTime before = QFileInfo(qgz).lastModified();
    m_win->close();
    QCOMPARE(askCount, 1);
    QVERIFY2(m_win->isVisible(), "只读实例不存在「保存」出口，不得关窗");
    QCOMPARE(QFileInfo(qgz).lastModified(), before);
    m_win->setProjectSaveAskForTesting(nullptr);
    m_ctx->projectSvc()->setReadOnly(false);
    m_win->setProjectReadOnly(false);
  }

  void closeWindowAsksWhenDirty()
  {
    // 上一用例异步切到 B 后它完整落成——等尾事件稳定再开始。
    QApplication::processEvents();
    const QString qgz = m_ctx->projectSvc()->projectPath();
    QVERIFY(!qgz.isEmpty());
    QgsProject *proj = m_ctx->projectSvc()->project();
    auto snap = proj->snappingConfig();
    snap.setEnabled(!snap.enabled());
    proj->setSnappingConfig(snap);
    QVERIFY(proj->isDirty());
    int askCount = 0;
    auto choice = PaleoNotify::SaveChoice::Cancel;
    m_win->setProjectSaveAskForTesting(
        [&askCount, &choice](const QString &, const QString &) {
          ++askCount;
          return choice;
        });

    m_win->close(); // 取消 → 不关
    QVERIFY(m_win->isVisible());
    QCOMPARE(askCount, 1);

    QTest::qWait(60);
    const QDateTime before = QFileInfo(qgz).lastModified();
    choice = PaleoNotify::SaveChoice::Save;
    m_win->close(); // 保存 → 关 + 落盘
    QVERIFY2(!m_win->isVisible(), "选保存后关窗必须真正关闭");
    QCOMPARE(askCount, 2);
    QVERIFY(QFileInfo(qgz).lastModified() > before);
    m_win->setProjectSaveAskForTesting(nullptr);
  }

  // #1388：连井剖面选放弃后工程保存对话再取消——放弃不得生效：脏标保留，
  // 再次关闭必须重新询问（修复前脏标即清，再关不问、编辑静默丢失）。
  void wellSectionDiscardDoesNotSurviveCancelledClose()
  {
    // 复用前序用例已开工程（套件顺序依赖，不自开自关）；窗刚被上例关上，重开。
    QApplication::processEvents();
    QgsProject *proj = m_ctx->projectSvc()->project();
    QVERIFY(proj);
    QVERIFY(!m_ctx->projectSvc()->projectPath().isEmpty());
    const auto snap0 = proj->snappingConfig();
    auto snap = snap0;
    snap.setEnabled(!snap.enabled());
    proj->setSnappingConfig(snap);
    QVERIFY(proj->isDirty());
    m_win->setWellSectionEditsDirtyForTesting(true);
    int wsAsks = 0;
    m_win->setWellSectionSaveAskForTesting(
        [&wsAsks](const QString &, const QString &) {
          ++wsAsks;
          return PaleoNotify::SaveChoice::Discard;
        });
    int projAsks = 0;
    m_win->setProjectSaveAskForTesting(
        [&projAsks](const QString &, const QString &) {
          ++projAsks;
          return PaleoNotify::SaveChoice::Cancel;
        });
    const auto cleanup = qScopeGuard([this, proj, snap0] {
      m_win->setWellSectionSaveAskForTesting(nullptr);
      m_win->setProjectSaveAskForTesting(nullptr);
      m_win->setWellSectionEditsDirtyForTesting(false);
      proj->setSnappingConfig(snap0);
    });
    m_win->show();
    m_win->close(); // 连井剖面放弃 → 工程保存取消 → 不关
    QVERIFY(m_win->isVisible());
    QCOMPARE(wsAsks, 1);
    QCOMPARE(projAsks, 1);
    m_win->close(); // 再关：放弃未生效，必须重新询问连井剖面
    QVERIFY(m_win->isVisible());
    QCOMPARE(wsAsks, 2);
  }

  // #1389：图层编辑选放弃后工程保存再取消——回滚不得生效：编辑缓冲仍在，
  // 再次关闭必须重新询问（修复前放弃即 rollback，几何已丢）。
  void layerEditDiscardDoesNotSurviveCancelledClose()
  {
    // 复用前序已开工程（套件顺序依赖，同 closeWindow 系）
    QApplication::processEvents();
    auto *project = m_ctx->projectSvc()->project();
    QVERIFY(project);
    QVERIFY(!m_ctx->projectSvc()->projectPath().isEmpty());
    auto *layer = new QgsVectorLayer("Point?crs=EPSG:4326", QStringLiteral("deferdel"), "memory");
    QVERIFY(project->addMapLayer(layer));
    QVERIFY(layer->startEditing());
    QgsFeature added(layer->fields());
    added.setGeometry(QgsGeometry::fromPointXY(QgsPointXY(3, 4)));
    QVERIFY(layer->addFeature(added));
    QVERIFY(layer->isEditable() && layer->isModified());
    project->setDirty(true); // 工程须脏——否则到不了工程保存取消这步
    int layerAsks = 0, projAsks = 0;
    m_win->setProjectSaveAskForTesting(
        [&layerAsks, &projAsks](const QString &title, const QString &) {
          if (title.contains(QStringLiteral("未保存的编辑")))
          { ++layerAsks; return PaleoNotify::SaveChoice::Discard; }
          ++projAsks; return PaleoNotify::SaveChoice::Cancel;
        });
    const auto cleanup = qScopeGuard([this, project, layer] {
      m_win->setProjectSaveAskForTesting(nullptr);
      project->removeMapLayer(layer);
    });
    m_win->show();
    m_win->close(); // 图层编辑放弃 → 工程保存取消 → 不关
    QVERIFY(m_win->isVisible());
    QCOMPARE(layerAsks, 1);
    QCOMPARE(projAsks, 1);
    QVERIFY2(layer->isEditable() && layer->isModified(),
             "取消后回滚不得生效——编辑缓冲必须还在");
    m_win->close(); // 再关：必须重新询问图层编辑
    QVERIFY(m_win->isVisible());
    QCOMPARE(layerAsks, 2);
    QVERIFY(layer->isEditable() && layer->isModified());
  }

  // 没有打开工程时，空 QgsProject 被标脏也不问。关窗、再开别的工程都直接放行。
  void noOpenProjectDoesNotAskToDiscard()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const QString other = dir.filePath(QStringLiteral("other.qgz"));
    { QgsProject project; QVERIFY(project.write(other)); }
    const auto close = qScopeGuard([this] { m_ctx->closeProject(); });
    m_ctx->closeProject();
    QVERIFY(m_ctx->projectSvc()->projectPath().isEmpty());
    QgsProject *proj = m_ctx->projectSvc()->project();
    QVERIFY(proj);
    proj->setDirty(true);

    int askCount = 0;
    m_win->setProjectSaveAskForTesting(
        [&askCount](const QString &, const QString &) {
          ++askCount;
          return PaleoNotify::SaveChoice::Cancel;
        });
    const auto resetAsk = qScopeGuard([this] { m_win->setProjectSaveAskForTesting(nullptr); });
    QVERIFY(m_win->maybeSaveProject());
    QCOMPARE(askCount, 0);

    m_win->show();
    m_win->close();
    QVERIFY2(!m_win->isVisible(), "没有打开工程时关窗不得被放弃对话框拦住");
    QCOMPARE(askCount, 0);

    QSignalSpy finished(m_ctx->projectSvc(), &QgisProjectService::openFinished);
    m_win->openPath(other);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000);
    QVERIFY(finished.first().first().toBool());
    QCOMPARE(m_ctx->projectSvc()->projectPath(), other);
    QCOMPARE(askCount, 0);
  }

  // #226：解释登记链生产接线——打开工程即注入 catalog + 源体资产/版本 +
  // 解释产物目录（工程受管 artifacts/derived/interpretation），且切工程
  // 后跟随新工程（不钉死首工程）。
  void interpretationCatalogFollowsProject()
  {
    auto *dock = sectionDock();
    QVERIFY(dock);

    QTemporaryDir dirA;
    QVERIFY(dirA.isValid());
    QVERIFY(m_ctx->projectSvc()->createProject(dirA.filePath(QStringLiteral("sa.qgz"))));
    QApplication::processEvents();
    QVERIFY(addSeismicAsset(m_ctx->importSvc()->catalog(),
                            QStringLiteral("seis_lifecycle_a")));
    QApplication::processEvents(); // catalog changed → syncSeismicVolumeToDocks

    QCOMPARE(dock->interpretationCatalog(), m_ctx->importSvc()->catalog());
    QCOMPARE(dock->interpretationAssetId(), QStringLiteral("seis_lifecycle_a"));
    const QString outA = dock->interpretationOutputDir();
    QVERIFY2(QDir::cleanPath(outA).startsWith(
                 QDir::cleanPath(dirA.path())),
             "解释产物目录必须落在当前工程受管区");
    QVERIFY2(outA.endsWith(QStringLiteral("artifacts/derived/interpretation")),
             qPrintable(QStringLiteral("实际：%1").arg(outA)));

    // 切到工程 B：注入跟随新工程。
    QTemporaryDir dirB;
    QVERIFY(dirB.isValid());
    QVERIFY(m_ctx->projectSvc()->createProject(dirB.filePath(QStringLiteral("sb.qgz"))));
    QApplication::processEvents();
    QVERIFY(addSeismicAsset(m_ctx->importSvc()->catalog(),
                            QStringLiteral("seis_lifecycle_b")));
    QApplication::processEvents();

    QCOMPARE(dock->interpretationCatalog(), m_ctx->importSvc()->catalog());
    QCOMPARE(dock->interpretationAssetId(), QStringLiteral("seis_lifecycle_b"));
    QVERIFY2(QDir::cleanPath(dock->interpretationOutputDir())
                 .startsWith(QDir::cleanPath(dirB.path())),
             "切工程后解释目录必须跟随新工程");
  }

  // 接管已开始（进度 85、尚未取消）时路径仍空，但 writeProject 必须先撞上
  // m_opening 守卫，而不是「没有工程路径」。
  void saveDuringHandoffHitsOpeningGuard()
  {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath(QStringLiteral("handoff-save.qgz"));
    QVERIFY2(m_ctx->projectSvc()->createProject(path),
             qPrintable(m_ctx->projectSvc()->lastErrors().join(QLatin1Char(';'))));
    m_ctx->closeProject();
    QVERIFY(m_ctx->projectSvc()->projectPath().isEmpty());
    QVERIFY(!m_ctx->projectSvc()->isOpening());

    bool sawHandoff = false;
    bool opening = false;
    bool pathEmpty = false;
    bool notCancelled = false;
    bool writeRejected = false;
    QStringList errors;
    const auto connection = connect(m_ctx->projectSvc(), &QgisProjectService::openProgress, this,
        [&](int percent, const QString &) {
          if (percent != 85 || sawHandoff)
            return;
          auto *svc = m_ctx->projectSvc();
          sawHandoff = true;
          opening = svc->isOpening();
          pathEmpty = svc->projectPath().isEmpty();
          notCancelled = !svc->lastOpenCancelled();
          writeRejected = !svc->writeProject();
          errors = svc->lastErrors();
        });
    const auto disconnectProgress = qScopeGuard([connection] { QObject::disconnect(connection); });
    QSignalSpy finished(m_ctx->projectSvc(), &QgisProjectService::openFinished);
    QVERIFY(m_ctx->projectSvc()->openProjectAsync(path));
    QTRY_VERIFY_WITH_TIMEOUT(sawHandoff, 60000);
    QVERIFY(opening);
    QVERIFY(pathEmpty);
    QVERIFY(notCancelled);
    QVERIFY(writeRejected);
    const QString joined = errors.join(QLatin1Char(';'));
    QVERIFY2(joined.contains(QStringLiteral("工程正在打开")), qPrintable(joined));
    QVERIFY2(!joined.contains(QStringLiteral("No project path")) &&
                 !joined.contains(QStringLiteral("未设置工程路径")),
             qPrintable(joined));
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 60000);
    m_ctx->closeProject();
  }

  void outsideDataRootOpensReadOnlyAndMigratesWithoutTouchingSource()
  {
    m_ctx->closeProject();
    QTemporaryDir old, data;
    QVERIFY(old.isValid() && data.isValid());
    auto *service = m_ctx->projectSvc();
    service->setWritableProjectRoot(data.path());
    const auto restore = qScopeGuard([&]{ m_ctx->closeProject(); service->setWritableProjectRoot({}); });
    const QString qgz = old.filePath("old.qgz");
    { QgsProject layerProject; QVERIFY(layerProject.write(qgz)); }
    const auto listed = [&]{ return QDir(old.path()).entryList(QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot); };
    const auto bare = listed();
    QVERIFY(service->openProject(qgz));
    QVERIFY(m_ctx->isProjectReadOnly());
    QVERIFY(!service->writeProject());
    m_ctx->closeProject();
    QCOMPARE(listed(), bare);
    QVERIFY(!service->createProject(old.filePath("refused.qgz")));
    QCOMPARE(listed(), bare);
    QVERIFY(writeProjectFile(old.path(), projectFileForQgz(qgz)));
    const QString db = qgz + ".project.sqlite";
    { ReleaseStore history(db); QVERIFY(!history.createRelease("existing-release", {}, {}).isEmpty()); }
    MetaStore::closeConnectionsFor(db);
    const auto readDb = [&] { QFile file(db); return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray(); };
    const QByteArray initialDb = readDb();
    QVERIFY(!initialDb.isEmpty());
    const auto bundled = listed();
    QSignalSpy opened(service, &QgisProjectService::openFinished);
    QVERIFY(service->openProjectAsync(paleoProjectFilePath(old.path())));
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 1, 60000);
    QVERIFY(service->isReadOnly());
    QCOMPARE(listed(), bundled);
    auto *releaseList = m_win->findChild<QTreeWidget *>("releaseList");
    QVERIFY(releaseList && releaseList->topLevelItemCount() == 1);
    QCOMPARE(releaseList->topLevelItem(0)->text(1), QStringLiteral("existing-release"));
    QCOMPARE(readDb(), initialDb);
    ProjectOpenWorkflow workflow(service);
    QVERIFY(workflow.needsDataVolumeCopy());
    workflow.copyCurrentTo(data.path(), m_ctx->taskSvc());
    QTRY_COMPARE_WITH_TIMEOUT(opened.count(), 2, 60000);
    QVERIFY(opened.last().first().toBool());
    QVERIFY(service->allowsProjectWritesAt(QFileInfo(service->projectPath()).absolutePath()));
    QVERIFY(!m_ctx->isProjectReadOnly());
    QVERIFY(service->writeProject());
    QCOMPARE(listed(), bundled);
    QCOMPARE(readDb(), initialDb); // Switching directly from read-only to writable cannot touch the old store.
    m_ctx->closeProject();
    QVERIFY(service->openProject(qgz));
    QVERIFY(m_ctx->isProjectReadOnly());
  }

  void nestedManifestUsesQgisDirectoryLockAndDoesNotAdoptReadOnly()
  {
    m_ctx->closeProject();
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto child = directory.filePath(QStringLiteral("child"));
    QVERIFY(QDir().mkpath(child));
    const auto qgz = QDir(child).filePath(QStringLiteral("nested.qgz"));
    QgsProject source;
    QVERIFY(source.write(qgz));
    auto manifest = projectFileForQgz(qgz);
    manifest.qgz = QStringLiteral("child/nested.qgz");
    QVERIFY(writeProjectFile(directory.path(), manifest));

    ProjectDirLock writer(child);
    QVERIFY(writer.tryLock());
    int readOnlyDecisions = 0;
    m_ctx->setLockConflictResolver([&](const QString &) { ++readOnlyDecisions; return true; });
    const auto resetResolver = qScopeGuard([this] { m_ctx->setLockConflictResolver({}); });
    auto *service = m_ctx->projectSvc();
    QSignalSpy finished(service, &QgisProjectService::openFinished);
    QVERIFY(service->openProjectAsync(paleoProjectFilePath(directory.path())));
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 60000);
    QVERIFY(finished.first().first().toBool());
    QCOMPARE(service->projectPath(), qgz);
    QVERIFY(service->isReadOnly());
    QVERIFY(!QFileInfo::exists(paleoProjectFilePath(child)));

    // The same directory is used by synchronous opening of the bare file.
    m_ctx->closeProject();
    QVERIFY(service->openProject(qgz));
    QVERIFY(service->isReadOnly());
    QVERIFY(!QFileInfo::exists(paleoProjectFilePath(child)));
    m_ctx->closeProject();
    QCOMPARE(readOnlyDecisions, 2);

    // A subsequent writable open can still adopt a legacy bare QGIS file.
    writer.unlock();
    QVERIFY(service->openProject(qgz));
    QVERIFY(!service->isReadOnly());
    QVERIFY(QFileInfo::exists(paleoProjectFilePath(child)));
    QCOMPARE(readOnlyDecisions, 2);
    m_ctx->closeProject();
  }

  void cancelledOpenKeepsDirectoryLockedUntilWorkerExits()
  {
    QTemporaryDir directory;
    const QString path = directory.filePath("cancelled.qgz");
    { QgisProjectService writer; QVERIFY(writer.createProject(path)); }
    auto entered = std::make_shared<std::atomic_bool>(false);
    auto release = std::make_shared<QSemaphore>();
    auto *service = m_ctx->projectSvc();
    const auto restore = qScopeGuard([service, previous = service->openPreparation(), release] {
      service->setOpenPreparation(previous);
      release->release();
    });
    service->setOpenPreparation([=](const QString &) {
      return [=](const std::function<bool()> &) { entered->store(true); release->acquire(); };
    });
    QSignalSpy drained(service, &QgisProjectService::openWorkerFinished);
    QVERIFY(service->openProjectAsync(path));
    QTRY_VERIFY_WITH_TIMEOUT(entered->load(), 10000);
    ProjectDirLock competitor(directory.path());
    QVERIFY(!competitor.tryLock());
    m_win->show();
    auto *cancel = m_win->findChild<QToolButton *>(QStringLiteral("cancelProjectOpenButton"));
    QVERIFY(cancel && cancel->isEnabled());
    QTest::mouseClick(cancel, Qt::LeftButton);
    QVERIFY(service->lastOpenCancelled());
    m_ctx->closeProject();
    QVERIFY(!competitor.tryLock());
    release->release();
    QTRY_COMPARE(drained.count(), 1);
    QVERIFY(competitor.tryLock());
    QVERIFY(service->projectPath().isEmpty());
  }
  void backgroundOpenBlocksEditingInputAndRestoresItOnCancel()
  {
    QTemporaryDir directory;
    const auto path = directory.filePath("handoff.qgz");
    QVERIFY(m_ctx->projectSvc()->createProject(path));
    m_ctx->closeProject();
    m_win->show();
    QPushButton probe("input probe", m_win);
    probe.show();
    QDialog floating(m_win);
    QPushButton floatingProbe("modeless input probe", &floating);
    floating.show();
    QSignalSpy clicks(&probe, &QPushButton::clicked);
    QSignalSpy floatingClicks(&floatingProbe, &QPushButton::clicked);
    QSignalSpy finished(m_ctx->projectSvc(), &QgisProjectService::openFinished);
    bool blockedDuringRead = false;
    bool blockedDuringHandoff = false;
    const auto connection = connect(m_ctx->projectSvc(), &QgisProjectService::openProgress, this,
        [&](int percent, const QString &) {
      if (percent == 0) {
        QTest::mouseClick(&probe, Qt::LeftButton);
        QTest::mouseClick(&floatingProbe, Qt::LeftButton);
        blockedDuringRead = clicks.isEmpty() && floatingClicks.isEmpty();
      }
      if (percent == 85) {
        QTest::mouseClick(&probe, Qt::LeftButton);
        blockedDuringHandoff = clicks.isEmpty();
        QTimer::singleShot(0, m_ctx->projectSvc(), &QgisProjectService::cancelOpen);
      }
    });
    const auto disconnect = qScopeGuard([connection] { QObject::disconnect(connection); });
    QVERIFY(m_ctx->projectSvc()->openProjectAsync(path));
    QTRY_COMPARE(finished.count(), 1);
    QVERIFY(blockedDuringRead);
    QVERIFY(blockedDuringHandoff);
    QVERIFY(m_ctx->projectSvc()->lastOpenCancelled());
    QTest::mouseClick(&probe, Qt::LeftButton);
    QTest::mouseClick(&floatingProbe, Qt::LeftButton);
    QCOMPARE(clicks.count(), 1);
    QCOMPARE(floatingClicks.count(), 1);
  }

  void backgroundOpenRestoresCatalogSurveyLayer()
  {
    QTemporaryDir directory;
    QVERIFY(directory.isValid());
    const auto path = directory.filePath("survey.qgz");
    auto *service = m_ctx->projectSvc();
    const auto close = qScopeGuard([this] { m_ctx->closeProject(); });
    QVERIFY(service->createProject(path));
    m_ctx->closeProject();
    {
      // Add a survey while the project is closed. The QGZ contains no saved
      // survey layer, so only the post-open catalog restoration can display it.
      DataCatalog catalog;
      QString error;
      QVERIFY2(catalog.open(directory.path(), &error), qPrintable(error));
      CatalogEntity survey;
      survey.id = "test-survey"; survey.entityType = "seismic_survey"; survey.name = "Test";
      survey.corners = {{0, 0}, {100, 0}, {100, 100}, {0, 100}};
      QVERIFY2(catalog.addEntity(survey, &error), qPrintable(error));
    }
    QSignalSpy finished(service, &QgisProjectService::openFinished);
    QVERIFY(service->openProjectAsync(path));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000);
    QVERIFY(finished.first().first().toBool());
    QTRY_VERIFY_WITH_TIMEOUT(m_ctx->layerSvc()->isInstantiated("survey.area"), 10000);
    auto *layer = qobject_cast<QgsVectorLayer *>(m_ctx->layerSvc()->layer("survey.area"));
    QVERIFY(layer && layer->isValid());
    QCOMPARE(layer->featureCount(), 1);
  }

  void backgroundOpenBuildsDataPageOnceWithAdoptedAssets()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath("catalog-open.qgz");
    auto *service = m_ctx->projectSvc();
    const auto close = qScopeGuard([this] { m_ctx->closeProject(); });
    QVERIFY(service->createProject(path));
    m_ctx->closeProject();
    {
      DataCatalog catalog;
      QString error;
      QVERIFY2(catalog.open(dir.path(), &error), qPrintable(error));
      QVERIFY(addHorizonAsset(&catalog, QDir(dir.path()), "ast-open-test"));
    }
    QSignalSpy rebuilds(listPanel(), &DataListPanel::graphDataChanged);
    QObject observation;
    connect(service, &QgisProjectService::openProgress, &observation, [&](int progress) {
      if (progress == 96) rebuilds.clear();
    });
    int countAtFinish = -1;
    int countAtOpen = -1;
    connect(service, &QgisProjectService::projectOpened, &observation, [&] { countAtOpen = rebuilds.size(); });
    connect(service, &QgisProjectService::openFinished, &observation, [&](bool success) {
      if (success) countAtFinish = rebuilds.size();
    });
    QVERIFY(service->openProjectAsync(path));
    QTRY_VERIFY_WITH_TIMEOUT(countAtFinish >= 0, 30000);
    QCOMPARE(countAtOpen, 1);
    QCOMPARE(countAtFinish, 1);
    auto *types = listPanel()->findChild<QComboBox *>("assetTypeFilter");
    QVERIFY(types && types->findData(QStringLiteral("horizon")) >= 0);
  }

  void interruptedOpenUpdatesSurvivingCatalog_data()
  {
    QTest::addColumn<bool>("cancel");
    QTest::newRow("cancel-before-handoff") << true;
    QTest::newRow("invalid-project") << false;
  }

  void interruptedOpenUpdatesSurvivingCatalog()
  {
    QFETCH(bool, cancel);
    QTemporaryDir dir;
    QTemporaryDir invalid;
    QVERIFY(dir.isValid() && invalid.isValid());
    auto *service = m_ctx->projectSvc();
    const auto close = qScopeGuard([this] { m_ctx->closeProject(); });
    const auto original = dir.filePath("kept.qgz");
    QVERIFY(service->createProject(original));
    const auto target = invalid.filePath("broken.qgs");
    QVERIFY(writeFile(target, "not XML"));
    QSignalSpy finished(service, &QgisProjectService::openFinished);
    QSignalSpy rebuilds(listPanel(), &DataListPanel::graphDataChanged);
    QVERIFY(service->openProjectAsync(target));
    QVERIFY(addHorizonAsset(m_ctx->importSvc()->catalog(), QDir(dir.path()), "ast-while-opening"));
    const auto seismicId = QStringLiteral("seismic-while-opening");
    QVERIFY(addSeismicAsset(m_ctx->importSvc()->catalog(), seismicId));
    QCOMPARE(rebuilds.size(), 0);
    if (cancel) service->cancelOpen();
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000);
    QVERIFY(!finished.first().first().toBool());
    QCOMPARE(service->projectPath(), original);
    QCOMPARE(rebuilds.size(), 1);
    QVERIFY(sectionDock());
    QCOMPARE(sectionDock()->interpretationAssetId(), seismicId);
    auto *types = listPanel()->findChild<QComboBox *>("assetTypeFilter");
    QVERIFY(types && types->findData(QStringLiteral("horizon")) >= 0);
    QTRY_VERIFY_WITH_TIMEOUT(!service->findChild<QFutureWatcherBase *>("projectOpenWatcher"), 30000);
  }

  void realProjectBackgroundResponsiveness()
  {
    const QString path = qEnvironmentVariable("PALEO_BACKGROUND_PROJECT");
    if (path.isEmpty()) QSKIP("Set PALEO_BACKGROUND_PROJECT to a disposable project copy");
    QElapsedTimer pulse; pulse.start();
    qint64 last = 0, maximum = 0;
    QString stage, slowStage, previousTickStage;
    QStringList arrivals;
    qint64 slowStart = 0;
    const auto progressConnection = connect(m_ctx->projectSvc(), &QgisProjectService::openProgress, this,
            [&](int percent, const QString &text) {
      stage = text;
      arrivals.append(QStringLiteral("%1 ms (%2%) %3").arg(pulse.elapsed()).arg(percent).arg(text));
    });
    const auto disconnectProgress = qScopeGuard([progressConnection] { QObject::disconnect(progressConnection); });
    QTimer heartbeat; heartbeat.setInterval(10);
    connect(&heartbeat, &QTimer::timeout, this, [&] {
      const auto now = pulse.elapsed(); const auto lag = now - last;
      if (lag > maximum) {
        maximum = lag; slowStart = last;
        slowStage = previousTickStage + QStringLiteral(" -> ") + stage;
      }
      last = now; previousTickStage = stage;
    }); heartbeat.start();
    QVERIFY(m_ctx->projectSvc()->openProjectAsync(path));
    QTRY_VERIFY_WITH_TIMEOUT(!m_ctx->projectSvc()->isOpening(), 60000);
    QCOMPARE(m_ctx->projectSvc()->projectPath(), QFileInfo(path).absoluteFilePath());
    QTRY_VERIFY(m_win->findChild<QLabel *>("projectSeismicLoadStatus"));
    auto *status = m_win->findChild<QLabel *>("projectSeismicLoadStatus");
    stage = "seismic volume and well previews";
    QTRY_VERIFY_WITH_TIMEOUT(status->isHidden(), 60000);
    QTRY_COMPARE_WITH_TIMEOUT(m_ctx->taskSvc()->runningCount(), 0, 60000);
    const auto idle = [this] {
      if (m_ctx->previewDoc()->hasPendingLasResults()) return false;
      for (auto *watcher : m_win->findChildren<QFutureWatcherBase *>()) if (watcher->isRunning()) return false;
      for (auto *preview : m_win->findChildren<PreviewDocService *>())
        if (preview->hasPendingLasResults()) return false;
      return true;
    };
    QTRY_VERIFY_WITH_TIMEOUT(idle(), 60000);
    QTest::qWait(250);
    qInfo().noquote() << "Project-open progress:" << arrivals.join(QStringLiteral(" | "));
    qInfo() << "Maximum UI heartbeat gap:" << maximum << "ms from" << slowStart << "ms at" << slowStage;
    QVERIFY2(maximum < 500, qPrintable(QString("UI blocked for %1 ms at %2").arg(maximum).arg(slowStage)));
    m_ctx->closeProject();
  }

  void closeProjectCleansSessionState()
  {
    QTemporaryDir dir;
    QVERIFY(dir.isValid());
    const auto path = dir.filePath(QStringLiteral("clean_session.qgz"));
    QVERIFY(m_ctx->projectSvc()->createProject(path));
    QApplication::processEvents();

    if (m_ctx->faultCtl()) {
      m_ctx->faultCtl()->addFault(QStringLiteral("F_Session"));
      QVERIFY(m_ctx->faultCtl()->faultSet().faultCount() > 0);
    }

    m_ctx->closeProject();
    if (m_ctx->faultCtl())
      QVERIFY(m_ctx->faultCtl()->faultSet().faultCount() == 0);
    if (m_ctx->wellsitingWf())
      QVERIFY(m_ctx->wellsitingWf()->scenarios().isEmpty());

    // #589 C.15：无工程窗口期的项目级全局态也要清——AreaRules 回内置默认
    // （不保留已关闭工区的层位/规则参数），聊天工具上下文解绑（query_project
    // 的 catalog->isOpen() 校验拦不住「关闭路径不关」的 catalog，必须靠解绑
    // 让工具如实报「未绑定工程目录」，brief 回落「未打开」）。
    QCOMPARE(AreaRules::activeProjectDir(), QString());
    if (m_ctx->aiChat())
      QVERIFY2(m_ctx->aiChat()->projectBrief().contains(QStringLiteral("未打开")),
               qPrintable(m_ctx->aiChat()->projectBrief()));
  }

  void switchingProjectDoesNotCarryPreviousTabs()
  {
    QTemporaryDir dirA, dirB;
    const QString pathA = dirA.filePath(QStringLiteral("tabs-a.qgz"));
    const QString pathB = dirB.filePath(QStringLiteral("tabs-b.qgz"));
    QVERIFY(m_ctx->projectSvc()->createProject(pathA));
    QApplication::processEvents();
    m_win->showPage(QStringLiteral("compose"));
    auto *tabs = m_win->findChild<QTabBar *>(QStringLiteral("visualizationTabs"));
    auto *well = m_win->findChild<QDockWidget *>(QStringLiteral("wellSectionDock"));
    QVERIFY(tabs && well);
    WorkspaceDockDocuments::open(m_win, well);
    const auto hasWellTab = [tabs] {
      for (int index = 0; index < tabs->count(); ++index)
        if (tabs->tabData(index).toMap().value(QStringLiteral("dockDocument")).toString() ==
            QStringLiteral("wellSectionDock"))
          return true;
      return false;
    };
    QVERIFY(hasWellTab());
    // W4-4：预览文档同样随工程关闭，不带入下一个工程。
    QString error;
    const QString asset = m_ctx->importSvc()->importProjectFile(
        QFINDTESTDATA("../testdata/project_area/A1.Las"), &error);
    QVERIFY2(!asset.isEmpty(), qPrintable(error));
    auto *preview = m_win->findChild<DataPreviewTabs *>(QStringLiteral("dataPreview"));
    QVERIFY(preview);
    preview->openAsset(asset);
    const QString previewId = DataPreviewTabs::documentIdForAsset(asset);
    const auto hasPreviewTab = [tabs, &previewId] {
      for (int index = 0; index < tabs->count(); ++index)
        if (tabs->tabData(index).toMap().value(QStringLiteral("document")).toString() == previewId)
          return true;
      return false;
    };
    QVERIFY(hasPreviewTab());

    QVERIFY(m_ctx->projectSvc()->createProject(pathB));
    QApplication::processEvents();
    QTRY_VERIFY_WITH_TIMEOUT(!hasWellTab(), 5000);
    QVERIFY(!hasPreviewTab());
    QTRY_COMPARE_WITH_TIMEOUT(preview->tabCount(), 1, 5000); // 新工程只剩自己的默认看板
    QCOMPARE(preview->currentAssetKey(), QStringLiteral("project_dashboard"));
    m_ctx->closeProject();
  }

  void readOnlyProjectRestoresViewsWithoutTouchingProjectFile()
  {
    QTemporaryDir project;
    const QString path = project.filePath(QStringLiteral("readonly-views.qgz"));
    QVERIFY(m_ctx->projectSvc()->createProject(path));
    QApplication::processEvents();
    m_win->showPage(QStringLiteral("compose"));
    auto *tabs = m_win->findChild<QTabBar *>(QStringLiteral("visualizationTabs"));
    auto *well = m_win->findChild<QDockWidget *>(QStringLiteral("wellSectionDock"));
    QVERIFY(tabs && well);
    WorkspaceDockDocuments::open(m_win, well);
    // W4-4：预览文档也在会话里；只读工程恢复它不得写工程文件。
    QString error;
    const QString asset = m_ctx->importSvc()->importProjectFile(
        QFINDTESTDATA("../testdata/project_area/A1.Las"), &error);
    QVERIFY2(!asset.isEmpty(), qPrintable(error));
    auto *preview = m_win->findChild<DataPreviewTabs *>(QStringLiteral("dataPreview"));
    QVERIFY(preview);
    preview->openAsset(asset);
    const QString previewId = DataPreviewTabs::documentIdForAsset(asset);
    m_ctx->projectSvc()->closeProject();
    QApplication::processEvents();

    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QByteArray before = file.readAll();
    file.close();
    QTemporaryDir writableRoot;
    auto *service = m_ctx->projectSvc();
    service->setWritableProjectRoot(writableRoot.path());
    const auto restoreRoot = qScopeGuard([service] { service->setWritableProjectRoot({}); });
    QVERIFY(service->openProject(path));
    QVERIFY(m_ctx->isProjectReadOnly());
    QApplication::processEvents();
    const auto hasWellTab = [tabs] {
      for (int index = 0; index < tabs->count(); ++index)
        if (tabs->tabData(index).toMap().value(QStringLiteral("dockDocument")).toString() ==
            QStringLiteral("wellSectionDock"))
          return true;
      return false;
    };
    const auto hasPreviewTab = [tabs, &previewId] {
      for (int index = 0; index < tabs->count(); ++index)
        if (tabs->tabData(index).toMap().value(QStringLiteral("document")).toString() == previewId)
          return true;
      return false;
    };
    QTRY_VERIFY_WITH_TIMEOUT(hasWellTab(), 5000);
    QTRY_VERIFY_WITH_TIMEOUT(hasPreviewTab(), 5000);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), before);
    m_ctx->closeProject();
  }

  void reopeningPreservesSavedSnapping_data()
  {
    QTest::addColumn<bool>("background");
    QTest::addColumn<bool>("enabled");
    QTest::newRow("sync-disabled") << false << false;
    QTest::newRow("async-disabled") << true << false;
    QTest::newRow("async-map-units") << true << true;
  }
  void reopeningPreservesSavedSnapping()
  {
    QFETCH(bool, background);
    QFETCH(bool, enabled);
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("snapping.qgz"));
    auto *service = m_ctx->projectSvc();
    const auto close = qScopeGuard([service] { service->closeProject(); });
    QVERIFY(service->createProject(path));
    auto *project = service->project();
    QVERIFY(project->snappingConfig().enabled());
    auto config = project->snappingConfig();
    config.setEnabled(enabled);
    config.setTolerance(17.5);
    config.setUnits(enabled ? Qgis::MapToolUnit::Project : Qgis::MapToolUnit::Pixels);
    project->setSnappingConfig(config);
    QVERIFY(service->writeProject());
    service->closeProject();
    if (background) {
      QSignalSpy opened(service, &QgisProjectService::projectOpened);
      QVERIFY(service->openProjectAsync(path));
      QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 1, 30000);
    } else QVERIFY(service->openProject(path));
    const auto restored = project->snappingConfig();
    QCOMPARE(restored.enabled(), enabled);
    QCOMPARE(restored.units(), config.units());
    QCOMPARE(restored.tolerance(), config.tolerance());
    const auto canvas = m_ctx->canvasCtl()->canvas()->snappingUtils()->config();
    QCOMPARE(canvas.enabled(), enabled);
    QCOMPARE(canvas.units(), config.units());
    QCOMPARE(canvas.tolerance(), config.tolerance());
    QVERIFY(!project->isDirty());
    QVERIFY(!m_win->isWindowModified());
    auto edited = restored;
    edited.setEnabled(!enabled);
    project->setSnappingConfig(edited);
    QVERIFY(project->isDirty());
    QVERIFY(m_win->isWindowModified());
  }
  void openingLegacyProjectWithoutSnappingUsesWorkspaceDefaults()
  {
    QTemporaryDir dir;
    const QString path = dir.filePath(QStringLiteral("legacy.qgs"));
    QgsProject saved;
    QVERIFY(saved.write(path));
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QDomDocument document;
    QVERIFY(document.setContent(file.readAll()));
    file.close();
    auto root = document.documentElement();
    auto snapping = root.firstChildElement(QStringLiteral("snapping-settings"));
    QVERIFY(!snapping.isNull());
    root.removeChild(snapping);
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QVERIFY(file.write(document.toByteArray()) > 0);
    file.close();
    auto *service = m_ctx->projectSvc();
    QVERIFY(service->openProject(path));
    const auto config = service->project()->snappingConfig();
    QVERIFY(config.enabled());
    QCOMPARE(config.units(), Qgis::MapToolUnit::Pixels);
    QCOMPARE(config.tolerance(), QgisCanvasController::nativeSnappingConfig().tolerance());
    service->closeProject();
  }
};

int main(int argc, char *argv[])
{
  if (qgetenv("QT_QPA_PLATFORM").isEmpty())
    qputenv("QT_QPA_PLATFORM", "offscreen");
  AppContext ctx(QStringLiteral("/usr"));
  if (!ctx.ready())
    qFatal("AppContext failed to initialize the QGIS runtime");
  TestShellProjectLifecycle tc(&ctx);
  return QTest::qExec(&tc, argc, argv);
}
#include "tst_shell_projectlifecycle.moc"
