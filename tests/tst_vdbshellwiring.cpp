// 层：测试壳
// tst_vdbshellwiring — VDB 数据交换的组装根与主窗接线（PR-C Task 6）。
// 在真实的 AppContext + PaleoMainWindow 壳上跑产品的装配函数 installVdbExchange
// （app/vdbwiring.cpp）和 attachVdbExchange（ui/paleomainwindow_vdb.cpp），不替换任何落点：
// 装一遍就够、入口默认不露、命令打得开面板、开工程时传输记录存储先于编排打开（存储开不出来的工程
// 不交给编排）、定位落到数据页。最后五个用例对着仓库钉住的本机模拟器收发：两个下载（PR-C Task 7 行为
// 验收第 4、5、7 行的无头版），三个上传往返（PR-D Task 6 行为验收第 1-5、7 行的无头版）。
// 壳的搭法照 tst_shell_projectlifecycle；「产品装配与测试同源」的口径照 tst_aiwiring。
#include <QAction>
#include <QApplication>
#include <QComboBox>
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
#include <QScrollArea>
#include <QScrollBar>
#include <QSettings>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

#include <functional>
#include <memory>

#include "../src/app/appcontext.h"
#include "../src/app/vdbwiring.h"
#include "../src/io/dataimportservice.h"
#include "../src/qgis/qgisprojectservice.h"
#include "../src/qgis/qgisruntime.h"
#include "../src/services/jsonsidecar.h"
#include "../src/services/paleotaskservice.h"
#include "../src/services/vdbengine.h"
#include "../src/services/vdbsettings.h"
#include "../src/services/vdbtransferstore.h"
#include "../src/ui/paleomainwindow.h"
#include "../src/ui/pages/datapage.h"
#include "../src/ui/workspacedockdocuments.h"
#include "../src/ui/vdb/vdbdownloadpage.h"
#include "../src/ui/vdb/vdbexchangepanel.h"
#include "../src/ui/vdb/vdbprojectpicker.h"
#include "../src/ui/vdb/vdbtransferspage.h"
#include "../src/ui/vdb/vdbuploadeditdialog.h"
#include "../src/ui/vdb/vdbuploadpage.h"
#include "../src/ui/vdb/vdbwidgets.h"
#include "../src/workflow/commanddispatcher.h"
#include "../src/workflow/vdbexchangeworkflow.h"
#include "support/vdbsimulatorfixture.h"

#include <QLineEdit>
#include <QScopeGuard>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTabBar>
#include <QTreeWidget>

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

// 资源表某一行的资源编号：第 0 列的勾选框带着 resourceId。
QString rowResourceId(QTableWidget *table, int row) {
  return table->item(row, 0)->data(Qt::UserRole).toString();
}

// 任务服务里的 VDB 下载任务（每一轮下载登记一个，标题相同；做完的也留在服务里）。
QVector<PaleoTask *> vdbDownloadTasks(PaleoTaskService *tasks) {
  QVector<PaleoTask *> out;
  for (PaleoTask *task : tasks->tasks())
    if (task->title() == QStringLiteral("VDB 下载并导入")) out.append(task);
  return out;
}

QString outcomeText(const QVector<VdbDownloadResult> &results) {
  QStringList out;
  for (const auto &row : results)
    out << QStringLiteral("%1 %2 %3").arg(row.resourceId, row.errorType, row.message);
  return out.join(QLatin1Char('\n'));
}

// 任务服务里的 VDB 上传任务（每一趟上传登记一个，标题相同；做完的也留在服务里）。
QVector<PaleoTask *> vdbUploadTasks(PaleoTaskService *tasks) {
  QVector<PaleoTask *> out;
  for (PaleoTask *task : tasks->tasks())
    if (task->title() == QStringLiteral("VDB 上传")) out.append(task);
  return out;
}

QString uploadOutcomeText(const QVector<VdbUploadResult> &results) {
  QStringList out;
  for (const auto &row : results)
    out << QStringLiteral("%1 %2 %3 %4")
               .arg(row.resourceName, row.resourceId, row.errorType, row.message);
  return out.join(QLatin1Char('\n'));
}

// 工程选择里这一条能不能勾（置灰的条目连“可勾选”一并去掉了）。
bool pickable(const QTreeWidgetItem *item) { return item->flags() & Qt::ItemIsUserCheckable; }

// 模拟器状态库里数一个数（同网关契约测试）：只读打开，用完即撤连接。
int simulatorCount(const paleo::vdb::test::Simulator &simulator, const QString &sql, const QVariant &argument) {
  static int connection = 0;
  const QString name = QStringLiteral("vdb_shell_simulator_probe_%1").arg(++connection);
  int count = -1;
  {
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    db.setDatabaseName(simulator.stateDatabase());
    db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
    if (db.open()) {
      QSqlQuery pragma(db);
      pragma.exec(QStringLiteral("PRAGMA busy_timeout = 8000"));
      QSqlQuery query(db);
      query.prepare(sql);
      query.addBindValue(argument);
      if (query.exec() && query.next()) count = query.value(0).toInt();
    }
    db.close();
  }
  QSqlDatabase::removeDatabase(name);
  return count;
}

// 模拟器状态库里一个资源收到的上传提交次数（direction 是 up）。
const QString kUploadLogs = QStringLiteral("SELECT COUNT(*) FROM logs WHERE resource=? AND direction='up'");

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
  // 停靠管理器给停靠内容包的滚动区（PaleoMainWindow::addDockWidget）：横向滚动条能滚多远，面板就比可视区宽多少。
  QScrollArea *dockScrollArea() const {
    for (QWidget *ancestor = panel() ? panel()->parentWidget() : nullptr; ancestor; ancestor = ancestor->parentWidget())
      if (auto *scroll = qobject_cast<QScrollArea *>(ancestor)) return scroll;
    return nullptr;
  }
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

  // —— 对着本机模拟器的端到端（最后两个用例）——
  // 连接：与连接对话框的「保存」同一条编排入口（验证、读目录、存进应用设置、通知面板重连）。
  void connectToSimulator(const paleo::vdb::test::Simulator &simulator) {
    auto *wf = workflow();
    QVERIFY(wf);
    auto answered = std::make_shared<int>(0); // 0 = 还没应答，1 = 连上，2 = 失败
    auto failure = std::make_shared<VdbError>();
    wf->applySettings(simulator.settings(), true,
                      [answered, failure](const VdbError &error, const VdbCatalogSnapshot &) {
                        *failure = error;
                        *answered = error.has() ? 2 : 1;
                      });
    QTRY_VERIFY_WITH_TIMEOUT(*answered != 0, 60000);
    QVERIFY2(*answered == 1, qPrintable(failure->message));
  }

  // 用命令打开面板，等这次连接的目录到了、没锁定对象的第一页资源到了（这一页默认不勾）。连接
  // （applySettings）应答的那一刻目录读取才发出去：连接条和资源表那时还是早先的样子，不能当“到了”。
  void openPanelWithResources() {
    auto *dispatcher = m_win->commandDispatcher();
    QVERIFY(dispatcher && panel());
    QString reason;
    QVERIFY2(dispatcher->trigger(QStringLiteral("view.open.vdbExchange"), dispatcher->currentContext(), {},
                                 &reason),
             qPrintable(reason));
    // 开着工程时面板是中央工作区的一个标签页（dock 的内容被提进文档区，dock 自己藏着），没开工程时
    // 是普通 dock；两种都是面板自己可见。
    QTRY_VERIFY(panel()->isVisible());
    QTRY_VERIFY2_WITH_TIMEOUT(unpinnedPageArrived(), qPrintable(panelState()), 60000);
    QVERIFY2(!connectionStatus()->text().startsWith(QStringLiteral("未连接")),
             qPrintable(connectionStatus()->text()));
  }

  // 资源表里第一行井头（VDB_1）所在的井；选不到返回空。面板的页面状态跨工程、跨用例保留，表里可能还摆着
  // 早先用例放进去的别处的行：对不上此刻目录的行不算——井名要能在对象筛选里选得到。
  QString firstWellHeadWell() const {
    auto *table = resourceTable();
    auto *objects = panel()->findChild<VdbCheckableComboBox *>("vdbObjectFilter");
    if (!table || !objects) return {};
    for (int row = 0; row < table->rowCount(); ++row) {
      const QString code = table->item(row, 2)->data(Qt::UserRole).toString();
      const QString dataset = table->item(row, 2)->text();
      if (code != QStringLiteral("VDB_1") && dataset != QStringLiteral("VDB_1") &&
          dataset != QStringLiteral("井头信息"))
        continue;
      const QString well = table->item(row, 4)->text();
      if (objects->findData(well) > 0) return well; // 0 是「全部」
    }
    return {};
  }

  // 没锁定对象的那一页到了没有。早先的用例可能把对象筛选留在锁定状态——目录一到又按
  // 记住的筛选把它拨回去——所以每看一次都先把它拨回「全部」：拨动了就有一轮新查询。
  bool unpinnedPageArrived() {
    auto *objects = panel()->findChild<VdbCheckableComboBox *>("vdbObjectFilter");
    if (objects && !objects->allSelected()) objects->setSelectedValues({});
    return !firstWellHeadWell().isEmpty();
  }

  // 对象筛选锁定资源表里第一行井头所在的井。锁定了单口井，五类数据默认勾选齐备：
  // 勾选数到 5 = 这一口井五类数据齐了、这一轮查询的新页也到了。
  void pinFirstWell() {
    const QString well = firstWellHeadWell();
    QVERIFY2(!well.isEmpty(), "资源表里应有井头（VDB_1）的行，井名在对象筛选里选得到");
    auto *objects = panel()->findChild<VdbCheckableComboBox *>("vdbObjectFilter");
    objects->setSelectedValues({well});
    QTRY_COMPARE_WITH_TIMEOUT(panel()->downloadPage()->selectedResources().size(), 5, 60000);
    QVERIFY2(!QTest::currentTestFailed(), qPrintable(panelState()));
  }

  // 面板此刻的样子：断言失败时带在消息里。
  QString panelState() const {
    auto *page = panel() ? panel()->downloadPage() : nullptr;
    auto *objects = panel() ? panel()->findChild<VdbCheckableComboBox *>("vdbObjectFilter") : nullptr;
    auto *empty = page ? page->findChild<QLabel *>("vdbEmptyState") : nullptr;
    auto *status = connectionStatus();
    return QStringLiteral("panel visible=%1 dock visible=%2 rows=%3 empty='%4' status='%5' object='%6' "
                          "connected=%7 busy=%8")
        .arg(panel() && panel()->isVisible())
        .arg(dock() && dock()->isVisible())
        .arg(resourceTable()->rowCount())
        .arg(empty ? empty->text() : QString(), status ? status->text() : QString(),
             objects ? objects->displaySummary() : QString())
        .arg(page ? page->property("vdbConnected").toBool() : false)
        .arg(page ? page->property("vdbBusy").toBool() : false);
  }

  // 收起面板。开着工程时它是中央工作区的一个标签页，交给文档区关；否则就是普通 dock。
  void closePanel() {
    if (auto *documents = m_win->findChild<WorkspaceDockDocuments *>())
      documents->closeDocument(QStringLiteral("vdbPanelDock"), false);
    if (dock()) dock()->close();
  }

  QStringList selectedTypeCodes() {
    QStringList codes;
    for (const auto &resource : panel()->downloadPage()->selectedResources()) codes << resource.typeCode;
    codes.sort();
    return codes;
  }

  // 一轮下载的观察点。连接在用例返回后还在，所以结果和「到了几轮」放在共享的堆对象上。
  struct DownloadRound {
    QVector<VdbDownloadResult> results;
    int count = 0;
  };

  // 点「下载」。点完先做 afterClick（要赶在传输里头的观察放这里），再等这一轮的逐行结果。
  void downloadSelected(const std::shared_ptr<DownloadRound> &round,
                        const std::function<void()> &afterClick = {}) {
    connect(workflow(), &VdbExchangeWorkflow::downloadFinished, this,
            [round](qint64, const QVector<VdbDownloadResult> &rows) {
              round->results = rows;
              ++round->count;
            });
    auto *button = panel()->findChild<QPushButton *>("vdbDownloadButton");
    QVERIFY(button && button->isEnabled());
    button->click();
    if (afterClick) afterClick();
    QTRY_COMPARE_WITH_TIMEOUT(round->count, 1, 300000);
  }

  // 对着模拟器的用例排在最后：出去时把模拟器的连接和上次的筛选从应用设置里清掉，面板收起。上一个用例
  // 半路断言失败时开着的工程选择会留到这一个来（它挂在面板下），先收掉。
  void forgetSimulator() {
    clearVdbSettings();
    const auto open = pickers();
    for (VdbProjectPicker *picker : open) picker->close();
    collectDialogs();
    closePanel();
  }

  // ---- 上传的端到端（PR-D Task 6，接在两个下载用例后面）----
  static QVector<VdbProjectPicker *> pickers() {
    QVector<VdbProjectPicker *> out;
    for (QWidget *w : QApplication::topLevelWidgets())
      if (auto *picker = qobject_cast<VdbProjectPicker *>(w)) out.append(picker);
    return out;
  }

  // 关掉的对话框当场收走（带 WA_DeleteOnClose，关了之后排一次延迟删除）。
  static void collectDialogs() { QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete); }

  // 面板切到上传页，等到能点“从项目添加”（连上了、开着工程、没有传输在途）。
  void showUploadPage() {
    auto *tabs = panel()->findChild<QTabBar *>("vdbTabs");
    QVERIFY(tabs);
    tabs->setCurrentIndex(1);
    QTRY_VERIFY_WITH_TIMEOUT(panel()->uploadPage()->findChild<QPushButton *>("vdbAddButton")->isEnabled(), 10000);
  }

  // 点“从项目添加”，等工程选择开出来；开不出来返回空。
  VdbProjectPicker *openPicker() {
    auto *add = panel()->uploadPage()->findChild<QPushButton *>("vdbAddButton");
    if (!add || !add->isEnabled()) return nullptr;
    const int before = pickers().size();
    add->click();
    for (int waited = 0; pickers().size() == before && waited < 10000; waited += 50) QTest::qWait(50);
    return pickers().size() > before ? pickers().last() : nullptr;
  }

  // 关掉工程选择。
  void dismissPicker(VdbProjectPicker *picker) {
    picker->reject();
    collectDialogs();
  }

  // 在工程选择里勾上这口井的第 index 类数据（0 井头、1 分层、2 井斜、3 时深、4 测井），点“添加”。
  // 返回清单新添的条数；-1 = 没开出来，或工程选择里不是恰好一口井。
  int pickDataset(int index) {
    VdbProjectPicker *picker = openPicker();
    if (!picker) return -1;
    auto *tree = picker->findChild<QTreeWidget *>("vdbPickerTree");
    if (!tree || tree->topLevelItemCount() != 1) {
      dismissPicker(picker);
      return -1;
    }
    const int before = int(panel()->uploadPage()->items().size());
    tree->topLevelItem(0)->child(index)->setCheckState(0, Qt::Checked);
    picker->findChild<QPushButton *>("vdbPickerAccept")->click();
    for (int waited = 0; int(panel()->uploadPage()->items().size()) == before && waited < 10000; waited += 50)
      QTest::qWait(50);
    collectDialogs();
    return int(panel()->uploadPage()->items().size()) - before;
  }

  // 清单里的分层行：数据集是 VDB_3 的那一行；没有返回 -1。
  int stratificationRow() const {
    const auto items = panel()->uploadPage()->items();
    for (int row = 0; row < items.size(); ++row)
      if (items.at(row).dataset == QLatin1String("VDB_3")) return row;
    return -1;
  }

  // 清单里的分层缺层底时补填一个层底 MD（比哪一层都深），主按钮随之可用。
  void fillBottomMd() {
    auto *page = panel()->uploadPage();
    const int row = stratificationRow();
    QVERIFY(row >= 0);
    auto *table = page->findChild<QTableWidget *>("vdbUploadTable");
    auto *editBtn = qobject_cast<QPushButton *>(table->cellWidget(row, 10));
    QVERIFY(editBtn);
    editBtn->click();
    VdbUploadEditDialog *dlg = nullptr;
    QTRY_VERIFY((dlg = panel()->findChild<VdbUploadEditDialog *>()) != nullptr);
    auto *md = dlg->findChild<QLineEdit *>("vdbEditBottomMd");
    QVERIFY(md);
    md->setText(QStringLiteral("5000"));
    dlg->accept();
    QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    QVERIFY(page->findChild<QPushButton *>("vdbSubmitButton")->isEnabled());
  }

  // 把模拟器的第一口井（五类齐全）下载进一个新工程：自己的工程目录（传输记录存在工程里），连上模拟器，
  // 唤出面板，下载五类并全部导入。回来时面板停在下载页。
  void importOneWell(const paleo::vdb::test::Simulator &simulator, const char *folder) {
    QDir dir(m_dir.filePath(QString::fromLatin1(folder)));
    QVERIFY(dir.mkpath("."));
    m_project = dir.filePath(QStringLiteral("vdb-upload.qgz"));
    QVERIFY2(createProjectAt(m_project), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    auto *wf = workflow();
    QVERIFY(wf && wf->hasProject() && wf->store()->isOpen());
    connectToSimulator(simulator);
    openPanelWithResources();
    pinFirstWell();
    if (QTest::currentTestFailed()) return;
    auto round = std::make_shared<DownloadRound>();
    downloadSelected(round);
    if (QTest::currentTestFailed()) return;
    QCOMPARE(round->results.size(), 5);
    for (const auto &row : round->results)
      QVERIFY2(row.outcome == VdbDownloadOutcome::Imported, qPrintable(outcomeText(round->results)));
    QCOMPARE(int(wf->store()->records().size()), 5);
  }

  // 关掉再打开工程：工程从数据收养大地参考之后井位才算得出经纬度，井头、分层才能传。重开后重新唤出面板
  // 并切到上传页。
  void reopenProjectAndShowUploadPage() {
    auto *wf = workflow();
    m_ctx->closeProject();
    QSignalSpy opened(m_ctx->projectSvc(), &QgisProjectService::openFinished);
    QVERIFY(m_win->openPath(m_project));
    QTRY_COMPARE_WITH_TIMEOUT(opened.size(), 1, 60000);
    QVERIFY(opened.first().first().toBool());
    QVERIFY(wf->hasProject() && wf->store()->isOpen() && wf->projectHasGeoreference());
    // 等工程打开后排队的视图会话恢复（0ms singleShot）落定，免得后续用例关掉面板后才补跑把标签重开。
    if (auto *documents = m_win->findChild<WorkspaceDockDocuments *>())
      QTRY_VERIFY_WITH_TIMEOUT(!documents->documentNames().isEmpty(), 5000);
    openPanelWithResources();
    if (QTest::currentTestFailed()) return;
    showUploadPage();
  }

  // 这一趟上传的观察点。
  struct UploadRound {
    QVector<VdbUploadResult> results;
    int count = 0;
  };

  // 点“提交”，等这一趟的结果。页面里的确认换成立刻应答的（产品里是模态确认框）。点完先做 afterClick
  // （要赶在传输里头的观察放这里；里面别用 QTest 的断言宏）。
  void submitUpload(const std::shared_ptr<UploadRound> &round, const std::function<void()> &afterClick = {}) {
    panel()->uploadPage()->setConfirm([](const QString &, const QString &) { return true; });
    const auto connection =
        connect(workflow(), &VdbExchangeWorkflow::uploadFinished, this,
                [round](qint64, const QVector<VdbUploadResult> &rows) {
                  round->results = rows;
                  ++round->count;
                });
    const auto disconnect = qScopeGuard([connection] { QObject::disconnect(connection); });
    auto *button = panel()->uploadPage()->findChild<QPushButton *>("vdbSubmitButton");
    QVERIFY(button && button->isEnabled());
    button->click();
    if (afterClick) afterClick();
    QTRY_COMPARE_WITH_TIMEOUT(round->count, 1, 300000);
  }

  // 当前工程的上传记录，按登记次序。
  QVector<VdbTransferRecord> uploadRecords() const {
    QVector<VdbTransferRecord> out;
    for (const auto &record : workflow()->store()->records())
      if (record.direction == VdbDirection::Upload) out.append(record);
    return out;
  }

  // 记录页的表，只列上传记录。列：时间、方向、数据名称、数据集、对象、阶段、错误、操作。
  QTableWidget *uploadRecordsTable() {
    auto *tabs = panel()->findChild<QTabBar *>("vdbTabs");
    auto *direction = panel()->recordsPage()->findChild<QComboBox *>("vdbRecordsDirection");
    if (!tabs || !direction) return nullptr;
    tabs->setCurrentIndex(2);
    direction->setCurrentIndex(2); // 全部、下载、上传
    return panel()->recordsPage()->findChild<QTableWidget *>("vdbTransferTable");
  }

  // 某一行“操作”格里的按钮文字，排好序。
  static QStringList rowButtons(QTableWidget *table, int row) {
    QStringList out;
    if (QWidget *cell = table->cellWidget(row, table->columnCount() - 1))
      for (QPushButton *button : cell->findChildren<QPushButton *>()) out << button->text();
    out.sort();
    return out;
  }

  // 点某一行“操作”格里带这个文字的按钮。
  static bool clickRowButton(QTableWidget *table, int row, const QString &text) {
    QWidget *cell = table->cellWidget(row, table->columnCount() - 1);
    if (!cell) return false;
    for (QPushButton *button : cell->findChildren<QPushButton *>())
      if (button->text() == text) {
        button->click();
        return true;
      }
    return false;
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

  // 没有工程时面板是右侧的普通停靠栏，停靠管理器只给它三百多像素宽；配连接正是没有工程时打开面板
  // 要做的事，所以这个宽度下页面要放得下：不出横向滚动条，「连接设置」在可视区里，三栏上下排。
  void withoutAProjectThePanelFitsTheNarrowDock() {
    m_win->resize(1600, 900);
    QApplication::processEvents();
    if (dock()->isVisible()) closePanel();
    auto *dispatcher = m_win->commandDispatcher();
    QVERIFY(dispatcher);
    QString reason;
    QVERIFY2(dispatcher->trigger(QStringLiteral("view.open.vdbExchange"), dispatcher->currentContext(), {},
                                 &reason),
             qPrintable(reason));
    QVERIFY(dock()->isVisible());
    auto *page = panel()->downloadPage();
    auto *settings = panel()->findChild<QPushButton *>("vdbConnectionSettings");
    auto *packages = page->findChild<QWidget *>("vdbPackagePane");
    auto *datasets = page->findChild<QWidget *>("vdbDatasetColumn");
    QVERIFY(settings && packages && datasets);
    const QString state = QStringLiteral("dock %1 px, page %2 px, needs %3 px")
                               .arg(dock()->width())
                               .arg(page->width())
                               .arg(page->minimumSizeHint().width());
    // 重排在面板显示之后的事件循环里落定。
    QTRY_VERIFY2(page->width() <= dock()->width(), qPrintable(state));
    QVERIFY2(settings->mapTo(dock(), QPoint()).x() + settings->width() <= dock()->width(),
             "连接设置在可视区里");
    QVERIFY2(datasets->mapTo(page, QPoint()).y() >=
                 packages->mapTo(page, QPoint()).y() + packages->height(),
             "窄停靠栏里三栏上下排");
    closePanel();
  }

  // 三个页签在窄停靠栏（默认的 320 宽；没有工程时面板就停在这里）里挨个停一遍：面板不比可视区宽，停靠栏的
  // 滚动区不出横向滚动条；最矮的「传输记录」页不带着别页的高度，不出纵向滚动条。清单里有资源时、停靠栏拉宽
  // 在「下载」页上并排放过再收回窄的，也这样——藏着的页不占最小宽度，也不占高度。
  void narrowDockFitsEveryTab() {
    m_win->resize(1600, 900);
    QApplication::processEvents();
    if (dock()->isVisible()) closePanel();
    auto *dispatcher = m_win->commandDispatcher();
    QVERIFY(dispatcher);
    QString reason;
    QVERIFY2(dispatcher->trigger(QStringLiteral("view.open.vdbExchange"), dispatcher->currentContext(), {},
                                 &reason),
             qPrintable(reason));
    QVERIFY(dock()->isVisible());
    auto *scroll = dockScrollArea();
    auto *tabs = panel()->findChild<QTabBar *>("vdbTabs");
    QVERIFY(scroll && tabs);
    const auto visitEveryTab = [&](const QString &step) {
      for (int index = 0; index < tabs->count(); ++index) {
        tabs->setCurrentIndex(index);
        QTest::qWait(200); // 重排在后面的事件循环里落定
        const QString state = QStringLiteral("%1，页签「%2」：可视区 %3×%4 px，面板 %5×%6 px（最小 %7×%8 px），"
                                            "横向能滚 %9 px，纵向能滚 %10 px")
                                  .arg(step, tabs->tabText(index))
                                  .arg(scroll->viewport()->width())
                                  .arg(scroll->viewport()->height())
                                  .arg(panel()->width())
                                  .arg(panel()->height())
                                  .arg(panel()->minimumSizeHint().width())
                                  .arg(panel()->minimumSizeHint().height())
                                  .arg(scroll->horizontalScrollBar()->maximum())
                                  .arg(scroll->verticalScrollBar()->maximum());
        QVERIFY2(scroll->horizontalScrollBar()->maximum() == 0, qPrintable(state));
        QVERIFY2(panel()->minimumSizeHint().width() <= scroll->viewport()->width(), qPrintable(state));
        if (index == 2) QVERIFY2(scroll->verticalScrollBar()->maximum() == 0, qPrintable(state));
      }
    };
    visitEveryTab(QStringLiteral("默认宽度"));

    QVERIFY2(createProject(), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    panel()->downloadPage()->setResources({resource("r1", QStringLiteral("井头一")), resource("r3", QStringLiteral("分层一")),
                                           resource("r4", QStringLiteral("井斜一")), resource("r16", QStringLiteral("时深一")),
                                           resource("r5", QStringLiteral("测井一"))},
                                          5);
    visitEveryTab(QStringLiteral("清单里有资源"));

    m_win->resizeDocks({dock()}, {1100}, Qt::Horizontal);
    tabs->setCurrentIndex(0);
    QTest::qWait(200);
    QVERIFY2(panel()->width() > 900, "停靠栏拉宽之后下载页并排放；这一行不成立，下面的收回说明不了问题");
    m_win->resizeDocks({dock()}, {320}, Qt::Horizontal);
    QTest::qWait(200);
    visitEveryTab(QStringLiteral("拉宽之后收回"));

    // 上面有一处没过也要把面板收起来：留着会挡住后面的用例。
    const bool failed = QTest::currentTestFailed();
    closePanel();
    if (failed) return;
    QCOMPARE(dock()->isVisible(), false);
  }

  // 开着工程时面板是中央工作区的一个标签页。面板对滚动区报的高度只看当前页：矮的「传输记录」页不带着上下排
  // 的下载、上传页的高度，不出纵向滚动条。标签页窄了（侧栏拉宽）页面上下排，照样放得下；比面板的最小宽度还窄、
  // 窗口压矮了，页面在标签页里滚——主窗口的最小尺寸不跟着涨，窗口不会被它顶得收不小。
  void centralTabScrollsWithoutHoldingTheWindow() {
    m_win->resize(1600, 900);
    QApplication::processEvents();
    if (dock()->isVisible()) closePanel();
    QVERIFY2(createProject(), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    // 拿图层树停靠栏把中央区挤窄；它原先没开着的话，出去时照原样收起来。
    auto *side = m_win->findChild<QDockWidget *>("layerTreeDock");
    QVERIFY2(side, "壳里有图层树停靠栏：拿它把中央区挤窄");
    const bool sideWasVisible = side->isVisible();
    const int sideWidth = side->width();
    const auto restore = qScopeGuard([this, side, sideWasVisible, sideWidth] {
      closePanel(); // 上面有一处没过也把面板收起来：留着会挡住后面的用例
      if (sideWasVisible) m_win->resizeDocks({side}, {sideWidth}, Qt::Horizontal);
      else side->close();
      m_win->resize(1600, 900);
    });
    Q_UNUSED(restore)
    if (!sideWasVisible) {
      side->show();
      side->raise();
      QApplication::processEvents();
    }

    auto *dispatcher = m_win->commandDispatcher();
    QVERIFY(dispatcher);
    const auto open = [&] {
      QString why;
      QVERIFY2(dispatcher->trigger(QStringLiteral("view.open.vdbExchange"), dispatcher->currentContext(), {}, &why),
               qPrintable(why));
    };
    // 工程刚打开时工作区会自己跳到看板页，排在后面的事件循环里，会把刚开的标签页盖过去：等它跳完；没露出来
    // 就再点一次入口（用户也是这么做的）。
    QTest::qWait(500);
    open();
    QTest::qWait(300);
    if (!panel()->isVisible()) open();
    QTRY_VERIFY(panel()->isVisible());
    if (QTest::currentTestFailed()) return;
    QVERIFY2(!dock()->isVisible(), "开着工程：面板进中央工作区");

    auto *scroll = dockScrollArea();
    auto *tabs = panel()->findChild<QTabBar *>("vdbTabs");
    QVERIFY(scroll && tabs);
    const QSize windowMin = m_win->minimumSizeHint();
    const auto state = [&](const QString &step) {
      return QStringLiteral("%1：可视区 %2×%3 px，面板 %4×%5 px（最小 %6×%7 px），横向能滚 %8 px，纵向能滚 %9 px，"
                            "主窗口 %10×%11 px（最小 %12×%13 px）")
          .arg(step)
          .arg(scroll->viewport()->width())
          .arg(scroll->viewport()->height())
          .arg(panel()->width())
          .arg(panel()->height())
          .arg(panel()->minimumSizeHint().width())
          .arg(panel()->minimumSizeHint().height())
          .arg(scroll->horizontalScrollBar()->maximum())
          .arg(scroll->verticalScrollBar()->maximum())
          .arg(m_win->width())
          .arg(m_win->height())
          .arg(m_win->minimumSizeHint().width())
          .arg(m_win->minimumSizeHint().height());
    };
    // 窗口的最小尺寸不因为面板涨：上下排的页面再高、再宽，也是标签页里的事。
    const auto windowNotHeld = [&](const QString &step) {
      const QSize now = m_win->minimumSizeHint();
      QVERIFY2(now.width() <= windowMin.width() && now.height() <= windowMin.height(), qPrintable(state(step)));
    };
    const auto setSideDock = [&](int width) {
      m_win->resizeDocks({side}, {width}, Qt::Horizontal);
      QTest::qWait(300);
    };

    tabs->setCurrentIndex(2);
    QTest::qWait(300);
    QVERIFY2(scroll->verticalScrollBar()->maximum() == 0,
             qPrintable(state(QStringLiteral("宽标签页里的传输记录页：不带别页的高度"))));

    setSideDock(700);
    QVERIFY2(scroll->viewport()->width() < 980, qPrintable(state(QStringLiteral("中央标签页不到 980 宽"))));
    QVERIFY2(panel()->minimumSizeHint().width() < 500, qPrintable(state(QStringLiteral("页面上下排"))));
    QVERIFY2(scroll->horizontalScrollBar()->maximum() == 0, qPrintable(state(QStringLiteral("上下排之后放得下"))));
    windowNotHeld(QStringLiteral("上下排之后"));
    tabs->setCurrentIndex(2);
    QTest::qWait(300);
    QVERIFY2(scroll->verticalScrollBar()->maximum() == 0,
             qPrintable(state(QStringLiteral("窄标签页里的传输记录页：不带别页的高度"))));

    setSideDock(1400);
    tabs->setCurrentIndex(0); // 下载页上下排，最小宽度二百九十多，比这时的标签页宽
    QTest::qWait(300);
    QVERIFY2(scroll->viewport()->width() < panel()->minimumSizeHint().width(),
             qPrintable(state(QStringLiteral("标签页比面板的最小宽度还窄"))));
    QVERIFY2(scroll->horizontalScrollBar()->maximum() > 0,
             qPrintable(state(QStringLiteral("页面在标签页里横向滚"))));
    windowNotHeld(QStringLiteral("标签页比面板的最小宽度还窄"));

    m_win->resize(1600, 600);
    QTest::qWait(300);
    QCOMPARE(m_win->height(), 600); // 窗口照办：页面的高度没有顶到窗口的最小高度上
    windowNotHeld(QStringLiteral("窗口压到 600 高"));
    setSideDock(700);
    tabs->setCurrentIndex(0);
    QTest::qWait(300);
    QVERIFY2(scroll->viewport()->width() < 980, qPrintable(state(QStringLiteral("600 高的窗口里，标签页不到 980 宽"))));
    QVERIFY2(scroll->verticalScrollBar()->maximum() > 0,
             qPrintable(state(QStringLiteral("又窄又矮的标签页：页面在标签页里上下滚"))));
    QCOMPARE(m_win->height(), 600);
    windowNotHeld(QStringLiteral("又窄又矮的标签页"));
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
    const auto &georeference = m_ctx->projectSvc()->georeference();
    QCOMPARE(wf->projectHasGeoreference(), bool(georeference && georeference->isComplete()));
    // 工程坐标系是导入数据存放的坐标系（大地参考是 crs 时的 sourceCrs），不是画布的 mapCrs。
    QCOMPARE(wf->projectCrs(),
             georeference && georeference->kind == QLatin1String("crs") ? georeference->sourceCrs : QString());
    QVERIFY2(!georeference, "刚新建的工程还没有大地参考");
    QVERIFY(wf->projectCrs().isEmpty()); // 没有工程坐标系可用：目标坐标系只能沿用来源
    QVERIFY(!m_ctx->projectSvc()->mapConfiguration().mapCrs.isEmpty());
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
    QCOMPARE(table->item(0, 7)->text(), QStringLiteral("已导入"));

    m_ctx->closeProject();
    QVERIFY(!wf->store()->isOpen());
    QCOMPARE(table->item(0, 7)->text(), QStringLiteral("未下载")); // 没有工程 = 没有传输记录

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
    QCOMPARE(table->item(0, 7)->text(), QStringLiteral("已导入"));

    // 定位：切到数据页并选中这条记录导入出来的资产。
    auto *locate = qobject_cast<QPushButton *>(table->cellWidget(0, 8));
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

  // 行为验收第 4、5 行（Task 7）的无头版：真实壳、产品的装配与接线、仓库钉住的本机模拟器，不替换任何
  // 落点。对着一口井下载五类数据 → 全部已导入、数据页能定位；重开工程后传输记录还在；同一口井再下
  // 一次 → 全部「工程中已存在」，工程里没有新版本。重开后工程有了坐标系，目标坐标系默认落到
  // 「工程坐标系」——它得是导入数据存放的那一个，不然同一份数据会被换算成另一套字节。
  void downloadsAllFiveDatasetsOfOneWellFromTheSimulator() {
    paleo::vdb::test::Simulator::requireAvailable();
    if (QTest::currentTestFailed()) return; // 模拟器缺失：QFAIL 只从那个静态函数返回
    paleo::vdb::test::Simulator simulator;
    QVERIFY2(simulator.start(), qPrintable(simulator.failure()));
    // 自己的工程目录：传输记录存在工程里，而前面的用例已经往它们的工程里写过记录。
    QDir dir(m_dir.filePath(QStringLiteral("simulator")));
    QVERIFY(dir.mkpath("."));
    m_project = dir.filePath(QStringLiteral("vdb-simulator.qgz"));
    QVERIFY2(createProjectAt(m_project), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    auto *wf = workflow();
    QVERIFY(wf && wf->hasProject() && wf->store()->isOpen());
    const int assetsBefore = int(m_ctx->importSvc()->catalog()->assets().size());
    connectToSimulator(simulator);
    openPanelWithResources();
    pinFirstWell();
    // 辅助函数里的断言失败了只是从辅助函数返回：用例到这里就停，别拿着还没到位的资源表继续。
    if (QTest::currentTestFailed()) return;
    const QStringList five{"VDB_1", "VDB_16", "VDB_3", "VDB_4", "VDB_5"};
    QCOMPARE(selectedTypeCodes(), five);
    // 工程还没有大地参考：没有「工程坐标系」可选，目标坐标系只能是沿用来源。
    QVERIFY(wf->projectCrs().isEmpty());
    QVERIFY(panel()->downloadPage()->targetCrs().isEmpty());

    auto first = std::make_shared<DownloadRound>();
    downloadSelected(first);
    if (QTest::currentTestFailed()) return;
    QCOMPARE(first->results.size(), 5);
    for (const auto &row : first->results)
      QVERIFY2(row.outcome == VdbDownloadOutcome::Imported, qPrintable(outcomeText(first->results)));
    QCOMPARE(int(m_ctx->importSvc()->catalog()->assets().size()), assetsBefore + 5);

    // 状态列是「已导入」，每一行都能定位；定位把数据页切到这条记录导入出来的资产。
    auto *table = resourceTable();
    QCOMPARE(table->rowCount(), 5);
    for (int row = 0; row < table->rowCount(); ++row) {
      QCOMPARE(table->item(row, 7)->text(), QStringLiteral("已导入"));
      auto *locate = qobject_cast<QPushButton *>(table->cellWidget(row, 8));
      QVERIFY(locate && locate->isEnabled());
    }
    QString expectedAsset;
    for (const auto &row : first->results)
      if (row.resourceId == rowResourceId(table, 0)) expectedAsset = row.assetId;
    QVERIFY(!expectedAsset.isEmpty());
    auto *dataPage = m_win->findChild<DataPage *>();
    QVERIFY(dataPage);
    QVERIFY(dataPage->property("paleo.page.assetId").toString() != expectedAsset);
    auto *locate = qobject_cast<QPushButton *>(table->cellWidget(0, 8));
    QVERIFY(locate && locate->isEnabled());
    locate->click();
    QCOMPARE(dataPage->property("paleo.page.assetId").toString(), expectedAsset);

    QStringList versions; // 工程里此刻的全部版本
    for (const auto &asset : m_ctx->importSvc()->catalog()->assets())
      for (const auto &version : m_ctx->importSvc()->catalog()->versionsForAsset(asset.id))
        versions << version.id;
    versions.sort();

    // 重开工程：五条记录还在，状态列照旧。
    m_ctx->closeProject();
    QVERIFY(!wf->store()->isOpen());
    QSignalSpy finished(m_ctx->projectSvc(), &QgisProjectService::openFinished);
    QVERIFY(m_win->openPath(m_project));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 60000);
    QVERIFY(finished.first().first().toBool());
    QVERIFY(wf->hasProject() && wf->store()->isOpen());
    // 重开后工程从数据服务确认的坐标系收养了大地参考（crs）：工程坐标系就是它，页面默认落在「工程
    // 坐标系」。它和来源是同一个坐标系，换算是空操作，所以下面再下一次仍是「工程中已存在」。
    const auto &georeference = m_ctx->projectSvc()->georeference();
    QVERIFY2(georeference && georeference->kind == QLatin1String("crs"),
             qPrintable(georeference ? georeference->kind : QStringLiteral("(无大地参考)")));
    QCOMPARE(wf->projectCrs(), georeference->sourceCrs);
    QCOMPARE(panel()->downloadPage()->targetCrs(), wf->projectCrs());
    int imported = 0;
    for (const auto &record : wf->store()->records())
      if (record.direction == VdbDirection::Download && record.stage == VdbTransferStage::Imported) ++imported;
    QCOMPARE(imported, 5);
    for (int row = 0; row < table->rowCount(); ++row)
      QCOMPARE(table->item(row, 7)->text(), QStringLiteral("已导入"));

    // 同一口井再下一次：字节已在库，工程里没有新版本。
    auto again = std::make_shared<DownloadRound>();
    downloadSelected(again);
    QCOMPARE(again->results.size(), 5);
    for (const auto &row : again->results)
      QVERIFY2(row.outcome == VdbDownloadOutcome::AlreadyInProject, qPrintable(outcomeText(again->results)));
    QStringList after;
    for (const auto &asset : m_ctx->importSvc()->catalog()->assets())
      for (const auto &version : m_ctx->importSvc()->catalog()->versionsForAsset(asset.id))
        after << version.id;
    after.sort();
    QCOMPARE(after, versions);
    for (int row = 0; row < table->rowCount(); ++row)
      QCOMPARE(table->item(row, 7)->text(), QStringLiteral("工程中已存在"));
    forgetSimulator();
  }

  // 行为验收第 7 行（Task 7）的无头版：传输中关闭面板。面板只是视图，作业在编排里——关掉它传输照跑，
  // 任务走到成功。任务面板这个控件是这个壳没建的那部分（它在需要工程仓库的装配步骤里），这里看任务服务。
  void closingThePanelDuringATransferDoesNotStopIt() {
    paleo::vdb::test::Simulator::requireAvailable();
    if (QTest::currentTestFailed()) return;
    paleo::vdb::test::Simulator simulator;
    QVERIFY2(simulator.start(), qPrintable(simulator.failure()));
    forgetSimulator(); // 上一个用例记下的筛选不带到这一个来
    QDir dir(m_dir.filePath(QStringLiteral("inflight")));
    QVERIFY(dir.mkpath("."));
    QVERIFY2(createProjectAt(dir.filePath(QStringLiteral("vdb-inflight.qgz"))),
             qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    connectToSimulator(simulator);
    openPanelWithResources();
    pinFirstWell();
    if (QTest::currentTestFailed()) return;
    auto *tasks = m_ctx->taskSvc();
    QVERIFY(tasks);
    // 只看这一轮新登记的任务：做完的任务留在服务里，上一个用例的两条标题相同。
    const auto earlier = vdbDownloadTasks(tasks);
    QVector<PaleoTask *> added;
    auto results = std::make_shared<DownloadRound>();
    downloadSelected(results, [&] {
      QTRY_VERIFY_WITH_TIMEOUT(vdbDownloadTasks(tasks).size() > earlier.size(), 10000); // 作业登记成了任务
      for (PaleoTask *task : vdbDownloadTasks(tasks))
        if (!earlier.contains(task)) added.append(task);
      closePanel();
      QTRY_VERIFY(!panel()->isVisible());
    });
    if (QTest::currentTestFailed()) return;
    QVERIFY2(!panel()->isVisible(), "面板关着，传输不该把它重新打开");
    QCOMPARE(results->results.size(), 5);
    for (const auto &row : results->results)
      QVERIFY2(row.outcome == VdbDownloadOutcome::Imported, qPrintable(outcomeText(results->results)));
    QCOMPARE(added.size(), 1);
    QVERIFY(added.first());
    QCOMPARE(added.first()->state(), PaleoTask::State::Succeeded);
    forgetSimulator();
  }

  // 行为验收第 1-4 行（PR-D Task 6）的无头版：真实壳、产品的装配与接线、仓库钉住的本机模拟器。先把一口
  // 五类齐全的井下载进工程，再从上传页传回去。
  // - 第 2 行：工程还没有大地参考时井位算不出经纬度——井头、分层在工程选择里置灰并写明原因，其余三类可勾。
  // - 第 3 行：重开工程后五类都能传；最深的一层没有层底 MD——清单里标红点名，主按钮禁用并写原因；补填后能提交。
  // - 第 4 行：确认框里点取消不上传，清单还在。
  // - 第 1 行：确认之后五条全部“上传成功”，出站暂存清掉，平台侧五个资源各收到一次提交，记录页和页签计数跟上。
  void uploadsOneWellBackToTheSimulator() {
    paleo::vdb::test::Simulator::requireAvailable();
    if (QTest::currentTestFailed()) return;
    paleo::vdb::test::Simulator simulator;
    QVERIFY2(simulator.start(), qPrintable(simulator.failure()));
    forgetSimulator(); // 上一个用例记下的筛选不带到这一个来
    auto *wf = workflow();
    auto *page = panel()->uploadPage();
    auto *tasks = m_ctx->taskSvc();
    QVERIFY(tasks);
    const auto earlier = vdbUploadTasks(tasks);
    const auto addedTasks = [tasks, &earlier] {
      QVector<PaleoTask *> out;
      for (PaleoTask *task : vdbUploadTasks(tasks))
        if (!earlier.contains(task)) out.append(task);
      return out;
    };

    importOneWell(simulator, "simulator-upload");
    if (QTest::currentTestFailed()) return;
    QVERIFY(!wf->projectHasGeoreference());
    showUploadPage();
    if (QTest::currentTestFailed()) return;

    // 第 2 行：没有经纬度的井。工程选择里这一口井下面五类按井头、分层、井斜、时深、测井排。
    VdbProjectPicker *picker = openPicker();
    QVERIFY2(picker, qPrintable(panelState()));
    auto *tree = picker->findChild<QTreeWidget *>("vdbPickerTree");
    QVERIFY(tree);
    QCOMPARE(tree->topLevelItemCount(), 1);
    QTreeWidgetItem *well = tree->topLevelItem(0);
    QCOMPARE(well->childCount(), 5);
    QVERIFY(!pickable(well->child(0)) && !pickable(well->child(1)));
    QVERIFY2(well->child(0)->text(1).contains(QStringLiteral("缺经纬度")), qPrintable(well->child(0)->text(1)));
    QVERIFY2(well->child(1)->text(1).contains(QStringLiteral("缺经纬度")), qPrintable(well->child(1)->text(1)));
    for (int index = 2; index < 5; ++index)
      QVERIFY2(pickable(well->child(index)), qPrintable(well->child(index)->text(1)));
    dismissPicker(picker); // 点了“添加”对话框就销毁：上面几个指针从此失效
    QVERIFY(page->items().isEmpty());

    reopenProjectAndShowUploadPage();
    if (QTest::currentTestFailed()) return;

    // 第 3 行：重开之后五类都能传。勾整口井。
    picker = openPicker();
    QVERIFY2(picker, qPrintable(panelState()));
    tree = picker->findChild<QTreeWidget *>("vdbPickerTree");
    QVERIFY(tree);
    QCOMPARE(tree->topLevelItemCount(), 1);
    well = tree->topLevelItem(0);
    QCOMPARE(well->childCount(), 5);
    for (int index = 0; index < 5; ++index)
      QVERIFY2(pickable(well->child(index)), qPrintable(well->child(index)->text(1)));
    well->setCheckState(0, Qt::Checked);
    picker->findChild<QPushButton *>("vdbPickerAccept")->click();
    QTRY_COMPARE_WITH_TIMEOUT(int(page->items().size()), 5, 10000);
    collectDialogs();

    // 最深的一层没有层底：状态格（第 7 列）标红点名，主按钮禁用并写原因，清单下面也列出来。
    auto *list = page->findChild<QTableWidget *>("vdbUploadTable");
    auto *submit = page->findChild<QPushButton *>("vdbSubmitButton");
    auto *blocker = page->findChild<QLabel *>("vdbUploadBlocker");
    QVERIFY(list && submit && blocker);
    QCOMPARE(list->rowCount(), 5);
    const int strat = stratificationRow();
    QVERIFY(strat >= 0);
    const QStringList missing = page->items().at(strat).unfilledLayers;
    QVERIFY(!missing.isEmpty());
    QCOMPARE(list->item(strat, 9)->text(), QStringLiteral("缺层底 MD"));
    QVERIFY2(list->item(strat, 9)->toolTip().contains(missing.first()),
             qPrintable(list->item(strat, 9)->toolTip()));
    QVERIFY(!submit->isEnabled());
    QVERIFY2(submit->toolTip().contains(QStringLiteral("缺层底 MD")), qPrintable(submit->toolTip()));
    QVERIFY2(blocker->text().contains(missing.first()), qPrintable(blocker->text()));
    for (int row = 0; row < list->rowCount(); ++row)
      if (row != strat) QCOMPARE(list->item(row, 9)->text(), QStringLiteral("待上传"));

    // 补填层底之后能提交。
    fillBottomMd();
    if (QTest::currentTestFailed()) return;
    QCOMPARE(list->item(strat, 9)->text(), QStringLiteral("待上传"));
    QVERIFY(submit->isEnabled());

    // 第 4 行：确认框里点取消——不上传：没有任务、没有上传记录，清单还在，还能再点。
    auto asked = std::make_shared<int>(0);
    page->setConfirm([asked](const QString &, const QString &) {
      ++*asked;
      return false;
    });
    submit->click();
    QCOMPARE(*asked, 1);
    QVERIFY(!wf->uploadBusy());
    QTest::qWait(500);
    QVERIFY(uploadRecords().isEmpty());
    QCOMPARE(int(addedTasks().size()), 0);
    QCOMPARE(int(page->items().size()), 5);
    QVERIFY(submit->isEnabled());

    // 第 1 行：确认之后五条全部上传成功。
    auto round = std::make_shared<UploadRound>();
    submitUpload(round);
    if (QTest::currentTestFailed()) return;
    QCOMPARE(round->results.size(), 5);
    for (const auto &row : round->results)
      QVERIFY2(row.outcome == VdbUploadOutcome::Succeeded, qPrintable(uploadOutcomeText(round->results)));
    QCOMPARE(list->rowCount(), 5);
    for (int row = 0; row < list->rowCount(); ++row)
      QCOMPARE(list->item(row, 9)->text(), QStringLiteral("上传成功"));
    const QString summary = page->findChild<QLabel *>("vdbUploadSummary")->text();
    QVERIFY2(summary.contains(QStringLiteral("成功 5")), qPrintable(summary));
    auto *removeSucceeded = page->findChild<QPushButton *>("vdbUploadRemoveSucceeded");
    QVERIFY(removeSucceeded && removeSucceeded->isEnabled());
    removeSucceeded->click();
    QVERIFY(page->items().isEmpty());

    // 记录：五条上传成功，出站暂存清掉，平台给了资源号。
    const auto records = uploadRecords();
    QCOMPARE(records.size(), 5);
    QStringList datasets;
    for (const auto &record : records) {
      QVERIFY(record.direction == VdbDirection::Upload);
      QVERIFY2(record.stage == VdbTransferStage::UploadSucceeded, qPrintable(record.errorText));
      QVERIFY2(record.stagingPath.isEmpty(), qPrintable(record.stagingPath));
      QVERIFY2(!record.resourceId.isEmpty(), qPrintable(record.resourceName));
      datasets << record.typeCode;
    }
    datasets.sort();
    const QStringList five{"VDB_1", "VDB_16", "VDB_3", "VDB_4", "VDB_5"};
    QCOMPARE(datasets, five);
    // 任务：这一趟登记了一条，走到成功。
    const auto added = addedTasks();
    QCOMPARE(int(added.size()), 1);
    QVERIFY(added.first());
    // 任务的终态排在下一次事件循环才落下（finishExternal 是排队调用）：等它。
    QTRY_COMPARE_WITH_TIMEOUT(added.first()->state(), PaleoTask::State::Succeeded, 10000);
    // 平台侧：五个资源各收到一次提交（从模拟器的状态库里数）。
    for (const auto &record : records)
      QTRY_COMPARE_WITH_TIMEOUT(simulatorCount(simulator, kUploadLogs, record.resourceId), 1, 10000);

    // 记录页：五条上传记录“上传成功”，成功的记录没有操作；页签计数是下载、上传合计。
    auto *history = uploadRecordsTable();
    QVERIFY(history);
    QTRY_COMPARE_WITH_TIMEOUT(history->rowCount(), 5, 10000);
    for (int row = 0; row < history->rowCount(); ++row) {
      QCOMPARE(history->item(row, 1)->text(), QStringLiteral("上传"));
      QCOMPARE(history->item(row, 5)->text(), QStringLiteral("上传成功"));
      QVERIFY(rowButtons(history, row).isEmpty());
    }
    QCOMPARE(panel()->findChild<QTabBar *>("vdbTabs")->tabText(2), QStringLiteral("传输记录 (10)"));
    forgetSimulator();
  }

  // 行为验收第 5 行（PR-D Task 6）的无头版：提交在平台上落了库、应答丢了（模拟器 --lose-first-submit-reply）。
  // 记录停在“待复核”，不自动重发——平台上这一份只有一次提交；作业结束，没有在途的任务；记录页这一行给两个
  // 核对按钮，点了都先确认。确认“平台已收到”之后记为上传成功：不再提交，也没有新任务。
  void lostSubmitReplyLeavesTheRecordForReview() {
    paleo::vdb::test::Simulator::requireAvailable();
    if (QTest::currentTestFailed()) return;
    paleo::vdb::test::Simulator simulator;
    QVERIFY2(simulator.start({"--lose-first-submit-reply"}), qPrintable(simulator.failure()));
    forgetSimulator();
    auto *wf = workflow();
    auto *page = panel()->uploadPage();
    auto *tasks = m_ctx->taskSvc();
    QVERIFY(tasks);
    const auto earlier = vdbUploadTasks(tasks);
    importOneWell(simulator, "simulator-lost");
    if (QTest::currentTestFailed()) return;
    reopenProjectAndShowUploadPage();
    if (QTest::currentTestFailed()) return;
    // 只传井斜：工程选择里这口井的第 3 条。
    QCOMPARE(pickDataset(2), 1);
    QCOMPARE(int(page->items().size()), 1);

    auto round = std::make_shared<UploadRound>();
    submitUpload(round);
    if (QTest::currentTestFailed()) return;
    QCOMPARE(round->results.size(), 1);
    const auto result = round->results.first();
    QVERIFY2(result.outcome == VdbUploadOutcome::NeedsReview, qPrintable(uploadOutcomeText(round->results)));
    // 记录停在待复核，作业已经结束。
    const auto records = uploadRecords();
    QCOMPARE(records.size(), 1);
    const auto record = records.first();
    QCOMPARE(record.typeCode, QStringLiteral("VDB_4"));
    QVERIFY(record.stage == VdbTransferStage::NeedsReview);
    QCOMPARE(result.transferId, record.id);
    QVERIFY2(!record.resourceId.isEmpty(), qPrintable(record.resourceName));
    QVERIFY(!wf->uploadBusy());
    QCOMPARE(wf->jobOfTransfer(record.id), qint64(0));
    QVector<PaleoTask *> added;
    for (PaleoTask *task : vdbUploadTasks(tasks))
      if (!earlier.contains(task)) added.append(task);
    QCOMPARE(added.size(), 1);
    // 平台侧：这一份只提交过一次（审计行在应答掐断之后才写，等它出现），之后不自动重发。
    QTRY_COMPARE_WITH_TIMEOUT(simulatorCount(simulator, kUploadLogs, record.resourceId), 1, 10000);
    QTest::qWait(1500);
    QCOMPARE(simulatorCount(simulator, kUploadLogs, record.resourceId), 1);

    // 记录页：这一行“待复核”，两个核对按钮。
    auto *history = uploadRecordsTable();
    QVERIFY(history);
    QTRY_COMPARE_WITH_TIMEOUT(history->rowCount(), 1, 10000);
    QCOMPARE(history->item(0, 5)->text(), QStringLiteral("待复核"));
    // rowButtons 返回排好序的。
    QStringList expected{"确认平台已收到，标记完成", "确认平台未收到，重新提交"};
    QTRY_COMPARE_WITH_TIMEOUT(rowButtons(history, 0), expected, 10000);

    // 核对前先确认：点了取消不动记录。
    auto asked = std::make_shared<int>(0);
    panel()->recordsPage()->setConfirm([asked](const QString &, const QString &) {
      ++*asked;
      return false;
    });
    QVERIFY(clickRowButton(history, 0, QStringLiteral("确认平台已收到，标记完成")));
    QCOMPARE(*asked, 1);
    QVERIFY(uploadRecords().first().stage == VdbTransferStage::NeedsReview);
    QVERIFY(!wf->uploadBusy());

    // 确认“平台已收到”：记为上传成功；没有再提交，也没有新任务。
    panel()->recordsPage()->setConfirm([](const QString &, const QString &) { return true; });
    QVERIFY(clickRowButton(history, 0, QStringLiteral("确认平台已收到，标记完成")));
    QTRY_VERIFY_WITH_TIMEOUT(uploadRecords().first().stage == VdbTransferStage::UploadSucceeded, 10000);
    QVERIFY(!wf->uploadBusy());
    QCOMPARE(simulatorCount(simulator, kUploadLogs, record.resourceId), 1);
    added.clear();
    for (PaleoTask *task : vdbUploadTasks(tasks))
      if (!earlier.contains(task)) added.append(task);
    QCOMPARE(added.size(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(rowButtons(history, 0).isEmpty(), 10000);
    QCOMPARE(history->item(0, 5)->text(), QStringLiteral("上传成功"));
    forgetSimulator();
  }

  // 行为验收第 7 行（PR-D Task 6）的无头版：上传传输中关闭面板。面板只是视图，作业在编排里——关掉它上传
  // 照跑，五条全部成功，面板不会被重新打开，任务走到成功。
  void closingThePanelDuringAnUploadDoesNotStopIt() {
    paleo::vdb::test::Simulator::requireAvailable();
    if (QTest::currentTestFailed()) return;
    paleo::vdb::test::Simulator simulator;
    QVERIFY2(simulator.start(), qPrintable(simulator.failure()));
    forgetSimulator();
    auto *page = panel()->uploadPage();
    auto *tasks = m_ctx->taskSvc();
    QVERIFY(tasks);
    const auto earlier = vdbUploadTasks(tasks);
    importOneWell(simulator, "simulator-inflight-upload");
    if (QTest::currentTestFailed()) return;
    reopenProjectAndShowUploadPage();
    if (QTest::currentTestFailed()) return;
    // 勾整口井，补上层底。
    VdbProjectPicker *picker = openPicker();
    QVERIFY2(picker, qPrintable(panelState()));
    auto *tree = picker->findChild<QTreeWidget *>("vdbPickerTree");
    QVERIFY(tree);
    QCOMPARE(tree->topLevelItemCount(), 1);
    tree->topLevelItem(0)->setCheckState(0, Qt::Checked);
    picker->findChild<QPushButton *>("vdbPickerAccept")->click();
    QTRY_COMPARE_WITH_TIMEOUT(int(page->items().size()), 5, 10000);
    collectDialogs();
    fillBottomMd();
    if (QTest::currentTestFailed()) return;

    QVector<PaleoTask *> added;
    auto round = std::make_shared<UploadRound>();
    submitUpload(round, [&] {
      // 作业登记成了任务，面板还开着：关掉它。
      for (int waited = 0; vdbUploadTasks(tasks).size() == earlier.size() && waited < 10000; waited += 50)
        QTest::qWait(50);
      for (PaleoTask *task : vdbUploadTasks(tasks))
        if (!earlier.contains(task)) added.append(task);
      closePanel();
      for (int waited = 0; panel()->isVisible() && waited < 10000; waited += 50) QTest::qWait(50);
    });
    if (QTest::currentTestFailed()) return;
    QCOMPARE(added.size(), 1);
    QVERIFY2(!panel()->isVisible(), "面板关着，上传不该把它重新打开");
    QCOMPARE(round->results.size(), 5);
    for (const auto &row : round->results)
      QVERIFY2(row.outcome == VdbUploadOutcome::Succeeded, qPrintable(uploadOutcomeText(round->results)));
    const auto records = uploadRecords();
    QCOMPARE(records.size(), 5);
    for (const auto &record : records)
      QVERIFY2(record.stage == VdbTransferStage::UploadSucceeded, qPrintable(record.errorText));
    QVERIFY(added.first());
    // 任务的终态排在下一次事件循环才落下（finishExternal 是排队调用）：等它。
    QTRY_COMPARE_WITH_TIMEOUT(added.first()->state(), PaleoTask::State::Succeeded, 10000);
    for (const auto &record : records)
      QTRY_COMPARE_WITH_TIMEOUT(simulatorCount(simulator, kUploadLogs, record.resourceId), 1, 10000);
    forgetSimulator();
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
