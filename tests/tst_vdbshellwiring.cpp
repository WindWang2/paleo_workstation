// 层：测试壳
// tst_vdbshellwiring — VDB 数据交换的组装根与主窗接线（PR-C Task 6）。
// 在真实的 AppContext + PaleoMainWindow 壳上跑产品的装配函数 installVdbExchange
// （app/vdbwiring.cpp）和 attachVdbExchange（ui/paleomainwindow_vdb.cpp），不替换任何落点：
// 装一遍就够、入口默认不露、命令打得开面板、开工程时传输记录存储先于编排打开（存储开不出来的工程
// 不交给编排）、定位落到数据页。
// 壳的搭法照 tst_shell_projectlifecycle；「产品装配与测试同源」的口径照 tst_aiwiring。
#include <QAction>
#include <QApplication>
#include <QDateTime>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMap>
#include <QMessageBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

#include <memory>

#include "../src/app/appcontext.h"
#include "../src/app/vdbwiring.h"
#include "../src/io/dataimportservice.h"
#include "../src/qgis/qgisprojectservice.h"
#include "../src/qgis/qgisruntime.h"
#include "../src/services/jsonsidecar.h"
#include "../src/services/vdbengine.h"
#include "../src/services/vdbsettings.h"
#include "../src/services/vdbtransferstore.h"
#include "../src/ui/paleomainwindow.h"
#include "../src/ui/pages/datapage.h"
#include "../src/ui/vdb/vdbdownloadpage.h"
#include "../src/ui/vdb/vdbexchangepanel.h"
#include "../src/workflow/commanddispatcher.h"
#include "../src/workflow/vdbexchangeworkflow.h"

using namespace paleo::vdb;

namespace {

VdbResource resource(const QString &id, const QString &name) {
  VdbResource row;
  row.resourceId = id;
  row.resourceName = name;
  row.typeCode = "VDB_1";
  row.typeId = "T1";
  row.bot = "well";
  return row;
}

// 此刻活着的消息框数量：连不上平台只许把原因写在连接条上（设计 §8）。
int messageBoxes() {
  int count = 0;
  for (QWidget *widget : QApplication::topLevelWidgets())
    if (qobject_cast<QMessageBox *>(widget)) ++count;
  return count;
}

// 这一趟会写到的应用设置组：VDB 自己的 vdb/，外壳写的最近工程和文档会话。
const QStringList kTouchedGroups{"vdb", "recentProjects", "viewDocuments"};

} // namespace

class TestVdbShellWiring : public QObject {
  Q_OBJECT
public:
  explicit TestVdbShellWiring(AppContext *ctx) : m_ctx(ctx) {}

private:
  AppContext *m_ctx = nullptr;
  PaleoMainWindow *m_win = nullptr;
  QTemporaryDir m_dir;
  QString m_project;

  // 产品读写的是应用设置 QSettings("paleo","paleo")。Windows 上它是注册表：测试可执行文件一启动就把
  // 本进程的 HKCU 重映射到私有 hive（tests/support/paleo_test_registry_sandbox.cpp，每次运行从空白开始），
  // 所以平时这里读写的是沙箱，留底和还原是空转。只有 PALEO_TEST_REGISTRY_HIVE=native|off 时才是开发机的
  // 真实设置——那种模式下，这一趟会写到的几组键（VDB 自己的 vdb/、外壳写的最近工程和文档会话）进来时
  // 留一份副本，出去时原样写回；副本同时落一个临时文件，测试半路崩了也还有地方可查。
  QSettings m_appSettings{QStringLiteral("paleo"), QStringLiteral("paleo")};
  QMap<QString, QVariant> m_savedSettings;
  QString m_backupPath;

  VdbExchangeWorkflow *workflow() const { return m_ctx->findChild<VdbExchangeWorkflow *>(); }
  VdbExchangePanel *panel() const { return m_win ? m_win->findChild<VdbExchangePanel *>() : nullptr; }
  QDockWidget *dock() const { return m_win ? m_win->findChild<QDockWidget *>("vdbPanelDock") : nullptr; }
  QAction *entry() const {
    return m_win ? m_win->findChild<QAction *>("ribbonOpenTask.data.vdbExchange") : nullptr;
  }
  QTableWidget *resourceTable() const {
    auto *page = panel() ? panel()->downloadPage() : nullptr;
    return page ? page->findChild<QTableWidget *>("vdbResourceTable") : nullptr;
  }
  QLabel *connectionStatus() const {
    return panel() ? panel()->findChild<QLabel *>("vdbConnectionStatus") : nullptr;
  }

  void setEntryEnabled(bool enabled) {
    auto settings = workflow()->settings();
    settings.entryEnabled = enabled;
    saveVdbConnectionSettings(settings);
    emit workflow()->settingsChanged(); // 编排 applySettings 保存成功之后做的最后一件事
  }

  void clearVdbSettings() {
    m_appSettings.beginGroup("vdb");
    m_appSettings.remove(QString());
    m_appSettings.endGroup();
    m_appSettings.sync();
  }

  // 应用设置里属于 kTouchedGroups 那几组的键。
  QMap<QString, QVariant> touchedSettings() const {
    QMap<QString, QVariant> out;
    const QStringList keys = m_appSettings.allKeys();
    for (const QString &key : keys)
      if (kTouchedGroups.contains(key.section(QLatin1Char('/'), 0, 0))) out.insert(key, m_appSettings.value(key));
    return out;
  }

  // 新建一个工程并落盘；createProject 同步发 projectOpened。
  bool createProjectAt(const QString &path) {
    auto *service = m_ctx->projectSvc();
    return service->createProject(path) && service->writeProject();
  }

  // 在临时目录里新建一个工程并落盘。工程路径留给后面的用例重开。
  bool createProject() {
    m_project = m_dir.filePath(QStringLiteral("vdb-shell.qgz"));
    return createProjectAt(m_project);
  }

private slots:
  void initTestCase() {
    QVERIFY2(m_ctx->ready(), "AppContext failed to bring up the QGIS runtime");
    m_appSettings.sync();
    m_backupPath = QDir::temp().filePath(
        QStringLiteral("paleo-vdb-settings-%1.ini")
            .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddHHmmsszzz"))));
    m_savedSettings = touchedSettings();
    if (!m_savedSettings.isEmpty()) {
      QSettings backup(m_backupPath, QSettings::IniFormat);
      for (auto it = m_savedSettings.cbegin(); it != m_savedSettings.cend(); ++it)
        backup.setValue(it.key(), it.value());
      qWarning("tst_vdbshellwiring: the application's vdb/, recentProjects and viewDocuments settings were "
               "set aside; copy at %s",
               qPrintable(m_backupPath));
    }
    clearVdbSettings(); // 默认设置：没有平台、入口开关关着

    m_win = new PaleoMainWindow(m_ctx->canvasCtl(), m_ctx->projectSvc(),
                                m_ctx->layerSvc(), m_ctx->toolSvc(), m_ctx->selection());
    m_win->setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(),
                             m_ctx->petroPhysSvc(), m_ctx->wellSectionStore(),
                             m_ctx->wellSectionFaultStore());
    m_win->attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(),
                           m_ctx->compositionWf(), m_ctx->validationWf(),
                           m_ctx->importSvc(), m_ctx->seismicLink(),
                           m_ctx->processingSvc(), m_ctx->store(),
                           m_ctx->editingSvc(), m_ctx->layoutSvc(), m_ctx->taskSvc());
    m_win->show();
    QApplication::processEvents();
  }

  void cleanupTestCase() {
    if (m_win) {
      m_win->setProjectSaveAskForTesting(nullptr);
      delete m_win;
      m_win = nullptr;
    }
    // 那几组先清空再按副本写回：这一趟新增的键（最近工程里的临时工程、文档会话）一并去掉。
    m_appSettings.sync();
    const QStringList keys = m_appSettings.allKeys();
    for (const QString &key : keys)
      if (kTouchedGroups.contains(key.section(QLatin1Char('/'), 0, 0))) m_appSettings.remove(key);
    for (auto it = m_savedSettings.cbegin(); it != m_savedSettings.cend(); ++it)
      m_appSettings.setValue(it.key(), it.value());
    m_appSettings.sync();
    if (!m_savedSettings.isEmpty()) QFile::remove(m_backupPath);
  }

  // 与 main.cpp 同一句：每个用例开头都装一遍，顺带钉住「重复安装不新增对象」。
  void init() { paleo::app::installVdbExchange(m_ctx, m_win); }
  void cleanup() { m_ctx->closeProject(); }

  // 引擎、传输记录存储、编排都是 AppContext 的子对象（与它同寿命）；面板、dock、功能区动作各一个。
  void installsOnceUnderTheContext() {
    paleo::app::installVdbExchange(m_ctx, m_win);
    auto *engine = m_ctx->findChild<VdbEngine *>("vdbExchangeEngine");
    auto *store = m_ctx->findChild<VdbTransferStore *>("vdbTransferStore");
    auto *wf = workflow();
    QVERIFY(engine && store && wf);
    QCOMPARE(wf->objectName(), QStringLiteral("vdbExchangeWorkflow"));
    QCOMPARE(wf->parent(), static_cast<QObject *>(m_ctx));
    QCOMPARE(wf->store(), store);
    QCOMPARE(m_ctx->findChildren<VdbEngine *>().size(), 1);
    QCOMPARE(m_ctx->findChildren<VdbTransferStore *>().size(), 1);
    QCOMPARE(m_ctx->findChildren<VdbExchangeWorkflow *>().size(), 1);
    QCOMPARE(m_win->findChildren<VdbExchangePanel *>().size(), 1);
    QCOMPARE(m_win->findChildren<QDockWidget *>("vdbPanelDock").size(), 1);
    QCOMPARE(m_win->findChildren<QAction *>("ribbonOpenTask.data.vdbExchange").size(), 1);
    QVERIFY(m_win->isVisible());
    QVERIFY2(dock() && !dock()->isVisible(), "面板默认不显示：从命令或功能区入口唤出");
    QVERIFY(!wf->hasProject());
    QVERIFY(!wf->store()->isOpen());
  }

  // 入口开关默认关着；打开后功能区按钮才露出来（设计 §14：入口默认隐藏）。
  void entryStaysHiddenUntilEnabled() {
    auto *action = entry();
    QVERIFY(action);
    QVERIFY2(!action->isVisible(), "入口开关默认关着：功能区上不露按钮");
    // 按钮要真的挂在「数据管理 › 数据导入」面板上，否则开关打开了也点不到。
    auto *importPanel = m_win->findChild<QWidget *>("ribbonPanel.data.import");
    QVERIFY2(importPanel, "功能区上应有「数据导入」面板");
    bool inPanel = false;
    for (QObject *object : action->associatedObjects())
      if (auto *widget = qobject_cast<QWidget *>(object))
        for (QWidget *parent = widget; parent; parent = parent->parentWidget())
          if (parent == importPanel) inPanel = true;
    QVERIFY2(inPanel, "入口动作要挂在 ribbonPanel.data.import 上");
    setEntryEnabled(true);
    QVERIFY(action->isVisible());
    setEntryEnabled(false);
    QVERIFY(!action->isVisible());
    // 拨开关会让接线层重新连一次平台。没配平台，连不上的原因最后写在连接条上（不再是面板自带的
    // 提示语）。等它落定：别把在途的作业留给后面的用例。
    auto *status = connectionStatus();
    QVERIFY(status);
    QTRY_VERIFY_WITH_TIMEOUT(!status->text().contains(QStringLiteral("请启动数智 CEC")), 30000);
  }

  // 命令 view.open.vdbExchange 打开面板。没配平台：第一次显示才去连，连不上把原因写在连接条上，
  // 不弹窗。读目录是引擎里的一件作业，数引擎的 finished 就知道是哪一次显示引起的。
  void commandOpensThePanelAndExplainsWhyItIsNotConnected() {
    QVERIFY(m_win->isVisible());
    QVERIFY(panel());
    QVERIFY(dock() && !dock()->isVisible());
    auto *status = connectionStatus();
    QVERIFY(status);
    auto *engine = m_ctx->findChild<VdbEngine *>("vdbExchangeEngine");
    QVERIFY(engine);
    QSignalSpy engineFinished(engine, &VdbEngine::finished);
    QTest::qWait(300);
    QCOMPARE(engineFinished.count(), 0); // 面板没显示：不去连平台
    auto *dispatcher = m_win->commandDispatcher();
    QVERIFY(dispatcher);
    QVERIFY2(dispatcher->isBound(QStringLiteral("view.open.vdbExchange")), "主窗给这条命令绑了处理器");
    QSignalSpy shown(panel(), &VdbExchangePanel::shown);
    QString reason;
    QVERIFY2(dispatcher->trigger(QStringLiteral("view.open.vdbExchange"), dispatcher->currentContext(), {},
                                 &reason),
             qPrintable(reason));
    QTRY_VERIFY(dock()->isVisible());
    QCOMPARE(shown.count(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(engineFinished.count() > 0, 30000); // 显示之后才去读目录
    QTRY_VERIFY_WITH_TIMEOUT(!status->text().contains(QStringLiteral("请启动数智 CEC")), 30000);
    QVERIFY2(status->text().startsWith(QStringLiteral("未连接")), qPrintable(status->text()));
    QCOMPARE(messageBoxes(), 0);
  }

  // 开工程：编排拿到工程门面、目录、大地参考和工程坐标系，传输记录存储跟着打开；关工程都收回去。
  void openingAProjectBindsTheWorkflowAndItsStore() {
    auto *wf = workflow();
    QVERIFY(wf);
    QVERIFY(!wf->hasProject());
    QVERIFY(!wf->store()->isOpen());
    QVERIFY2(createProject(), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    QVERIFY2(wf->hasProject(), "工程打开后编排拿到工程门面和目录");
    QVERIFY(wf->store()->isOpen());
    QCOMPARE(wf->projectCrs(), m_ctx->projectSvc()->mapConfiguration().mapCrs);
    const auto &georeference = m_ctx->projectSvc()->georeference();
    QCOMPARE(wf->projectHasGeoreference(), bool(georeference && georeference->isComplete()));
    m_ctx->closeProject();
    QVERIFY(!wf->hasProject());
    QVERIFY(!wf->store()->isOpen());
  }

  // 上次会话的下载记录在重开工程后仍然显示在状态列、仍然能定位。这一条同时钉住开工程的次序：
  // projectOpened 时先开存储、再把工程交给编排——编排的 projectChanged 一发，接线层就去读存储，
  // 那一刻存储要是开着的。
  void reopenedProjectShowsEarlierTransfersAndLocatesThem() {
    QVERIFY2(createProject(), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    auto *wf = workflow();
    QVERIFY(wf && wf->store()->isOpen());
    VdbTransferRecord imported;
    imported.direction = VdbDirection::Download;
    imported.resourceId = "r1";
    imported.assetId = "asset-1";
    imported.stage = VdbTransferStage::Imported;
    wf->store()->add(imported);
    QVERIFY(wf->store()->flush());

    // 资源表里摆一行（平台连着时的样子）：状态列此刻取的是这条记录。
    auto *page = panel()->downloadPage();
    page->setConnected(true);
    page->setResources({resource("r1", QStringLiteral("井头一"))}, 1);
    auto *table = resourceTable();
    QCOMPARE(table->rowCount(), 1);
    QCOMPARE(table->item(0, 5)->text(), QStringLiteral("已导入"));

    m_ctx->closeProject();
    QVERIFY(!wf->store()->isOpen());
    QCOMPARE(table->item(0, 5)->text(), QStringLiteral("—")); // 没有工程 = 没有传输记录

    // 观察者接在接线层之后（init() 已装好）：它看到的是接线层刚用过的存储状态。这条连接在用例返回后
    // 还在（cleanup 关工程时会再发一次 projectChanged），所以状态放在共享的堆对象里，不引用栈上的变量。
    auto storeWasOpen = std::make_shared<bool>(false);
    connect(wf, &VdbExchangeWorkflow::projectChanged, this, [wf, storeWasOpen] {
      *storeWasOpen = wf->store()->isOpen();
    });
    QSignalSpy finished(m_ctx->projectSvc(), &QgisProjectService::openFinished);
    QVERIFY(m_win->openPath(m_project));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000);
    QVERIFY(finished.first().first().toBool());
    QVERIFY(wf->hasProject());
    QVERIFY(wf->store()->isOpen());
    QVERIFY2(*storeWasOpen, "projectOpened 时存储要先于编排打开，否则工程一打开状态列是空的");
    QCOMPARE(table->rowCount(), 1);
    QCOMPARE(table->item(0, 5)->text(), QStringLiteral("已导入"));

    // 定位：切到数据页并选中这条记录导入出来的资产。
    auto *locate = qobject_cast<QPushButton *>(table->cellWidget(0, 6));
    QVERIFY(locate && locate->isEnabled());
    auto *dataPage = m_win->findChild<DataPage *>();
    QVERIFY(dataPage);
    QVERIFY(dataPage->property("paleo.page.assetId").toString() != QStringLiteral("asset-1"));
    locate->click();
    QCOMPARE(dataPage->property("paleo.page.assetId").toString(), QStringLiteral("asset-1"));
  }

  // 上一个工程的传输记录写不进盘时，存储为了不丢唯一副本仍开在旧工程上，换工程时拒绝切换。这时新工程
  // 不能交给编排：否则新工程的下载会记进旧工程的记录文件，旧工程的状态也会显示在新工程下。改大地参考
  // 也绑不上；等那份记录写得动了，下一个工程照常。两个工程各用自己的新目录，记录数按相对值断言。
  void aProjectWhoseTransferStoreCannotBeOpenedIsNotHandedToTheWorkflow() {
    auto *wf = workflow();
    QDir firstDir(m_dir.filePath(QStringLiteral("unwritable")));
    QVERIFY(firstDir.mkpath("."));
    const QString first = firstDir.filePath(QStringLiteral("vdb-shell.qgz"));
    QVERIFY2(createProjectAt(first), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    QVERIFY(wf->hasProject() && wf->store()->isOpen());
    const int before = wf->store()->records().size();
    // 让记录文件写不了：在它的位置上放一个目录。
    const QString sidecar = paleo::dataopsSidecarPath(m_ctx->importSvc()->catalog(),
                                                      QStringLiteral("vdb_transfers.json"));
    QVERIFY2(!sidecar.isEmpty(), "工程的 .paleo/ 下应有 vdb_transfers.json 的位置");
    QVERIFY(!QFileInfo::exists(sidecar));
    QVERIFY(QDir().mkpath(sidecar));
    VdbTransferRecord imported;
    imported.direction = VdbDirection::Download;
    imported.resourceId = "r1";
    imported.assetId = "asset-1";
    imported.stage = VdbTransferStage::Imported;
    const QString recordId = wf->store()->add(imported);
    QVERIFY(!recordId.isEmpty());
    QVERIFY(!wf->store()->flush()); // 写不进去：这份记录只在内存里
    QCOMPARE(wf->store()->records().size(), before + 1);

    m_ctx->closeProject();
    QVERIFY(!wf->hasProject());
    QVERIFY2(wf->store()->isOpen(), "写不进盘时存储不关：这是这份记录唯一的一份");

    QDir otherDir(m_dir.filePath(QStringLiteral("other")));
    QVERIFY(otherDir.mkpath("."));
    const QString other = otherDir.filePath(QStringLiteral("vdb-shell.qgz"));
    QVERIFY2(createProjectAt(other), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    QVERIFY2(!wf->hasProject(), "存储没能为这个工程打开：不把它交给编排");
    QVERIFY(wf->store()->isOpen());
    QCOMPARE(wf->store()->records().size(), before + 1); // 还是上一个工程的那一份
    QVERIFY(wf->store()->find(recordId));
    // 改大地参考只是给“已经交给编排的工程”更新元数据，不能从这里把工程绑上。
    m_ctx->projectSvc()->clearGeoreference();
    QVERIFY(!wf->hasProject());
    QCOMPARE(wf->downloadAndImport(VdbDownloadRequest()), 0); // 下载入口关着：没有工程
    QCOMPARE(wf->store()->records().size(), before + 1);

    // 记录文件写得动了：关掉这个工程时那份记录落进它自己工程的文件、存储关上；再开工程照常。
    QVERIFY(QDir().rmdir(sidecar));
    m_ctx->closeProject();
    QVERIFY(!wf->store()->isOpen());
    QVERIFY(QFile::exists(sidecar));
    QSignalSpy finished(m_ctx->projectSvc(), &QgisProjectService::openFinished);
    QVERIFY(m_win->openPath(first));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000);
    QVERIFY(finished.first().first().toBool());
    QVERIFY(wf->hasProject() && wf->store()->isOpen());
    QCOMPARE(wf->store()->records().size(), before + 1);
    QVERIFY(wf->store()->find(recordId));
  }
};

int main(int argc, char *argv[]) {
  if (qgetenv("QT_QPA_PLATFORM").isEmpty()) qputenv("QT_QPA_PLATFORM", "offscreen");
  // 与 main.cpp 同一取法：环境给了就用环境的，否则跟构建链接面走。
  AppContext ctx(qEnvironmentVariable("QGIS_PREFIX_PATH", QgisRuntime::defaultPrefixPath()));
  if (!ctx.ready()) qFatal("AppContext failed to initialize the QGIS runtime");
  TestVdbShellWiring tc(&ctx);
  return QTest::qExec(&tc, argc, argv);
}
#include "tst_vdbshellwiring.moc"
