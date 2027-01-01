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
#include <QDialog>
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
#include "../src/app/appcontexthostadapter.h"
#include "../src/app/plugins/vdbhostwiring.h"
#include "../src/catalog/areasourceprojection.h"
#include "../src/catalog/areawellprojection.h"
#include "../src/io/areamodel.h"
#include "../src/io/dataimportservice.h"
#include "../src/io/vdbwellrecords.h"
#include "../src/io/welltable.h"
#include "../src/qgis/qgisprojectservice.h"
#include <paleo_data/service.h>
#include "../src/qgis/qgisruntime.h"
#include "../src/services/jsonsidecar.h"
#include "../src/services/paleotaskservice.h"
#include "../src/services/projectdata.h"
#include "../src/services/vdbengine.h"
#include "../src/services/vdbsettings.h"
#include "../src/services/vdbtransferstore.h"
#include "../src/ui/paleomainwindow.h"
#include "../src/ui/host/idatapagehost.h"
#include "../src/ui/host/paleoshellhostadapter.h"
#include "../src/ui/pages/datapage.h"
#include "../src/ui/workspacedockdocuments.h"
#include "../src/ui/vdb/vdbbatchprogressdialog.h"
#include "../src/ui/vdb/vdbconnectiondialog.h"
#include "../src/ui/vdb/vdbdownloadpage.h"
#include "../src/ui/vdb/vdbexchangedialog.h"
#include "../src/ui/vdb/vdbpreviewdialog.h"
#include "../src/ui/vdb/vdbprojectpicker.h"
#include "../src/ui/vdb/vdbtransferspage.h"
#include "../src/ui/vdb/vdbuploadeditdialog.h"
#include "../src/ui/vdb/vdbuploadpage.h"
#include "../src/ui/vdb/vdbwidgets.h"
#include "../src/workflow/commanddispatcher.h"
#include "../src/workflow/vdbexchangeworkflow.h"
#include "support/vdbsimulatorfixture.h"

#include <QJsonArray>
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

class TestDataPageHost final : public paleo::host::IDataPageHost {
public:
  explicit TestDataPageHost(PaleoMainWindow *win) : m_win(win) {}
  void selectAsset(const QString &assetId) override {
    if (!m_win) return;
    if (auto *page = m_win->findChild<DataPage *>()) page->selectAsset(assetId);
  }
private:
  QPointer<PaleoMainWindow> m_win;
};

class TestVdbShellWiring : public QObject {
  Q_OBJECT
public:
  explicit TestVdbShellWiring(AppContext *ctx) : m_ctx(ctx) {}

private:
  AppContext *m_ctx = nullptr;
  PaleoMainWindow *m_win = nullptr;
  std::unique_ptr<TestDataPageHost> m_dataPageHost;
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
  VdbExchangeDialog *downloadDialog() const {
    return m_win ? m_win->findChild<VdbExchangeDialog *>("vdbDownloadDialog") : nullptr;
  }
  VdbExchangeDialog *uploadDialog() const {
    return m_win ? m_win->findChild<VdbExchangeDialog *>("vdbUploadDialog") : nullptr;
  }
  VdbExchangeDialog *recordsDialog() const {
    return m_win ? m_win->findChild<VdbExchangeDialog *>("vdbRecordsDialog") : nullptr;
  }
  VdbDownloadPage *downloadPage() const {
    return m_win ? m_win->findChild<VdbDownloadPage *>() : nullptr;
  }
  VdbUploadPage *uploadPage() const {
    return m_win ? m_win->findChild<VdbUploadPage *>() : nullptr;
  }
  VdbTransferRecordsPage *recordsPage() const {
    return m_win ? m_win->findChild<VdbTransferRecordsPage *>() : nullptr;
  }
  QScrollArea *downloadScrollArea() const {
    return downloadDialog() ? downloadDialog()->findChild<QScrollArea *>("vdbDownloadScroll") : nullptr;
  }
  QAction *downloadEntry() const {
    return m_win ? m_win->findChild<QAction *>("ribbonOpenTask.data.vdbDownload") : nullptr;
  }
  QAction *uploadEntry() const {
    return m_win ? m_win->findChild<QAction *>("ribbonOpenTask.data.vdbUpload") : nullptr;
  }
  QTableWidget *resourceTable() const {
    auto *page = downloadPage();
    return page ? page->findChild<QTableWidget *>("vdbResourceTable") : nullptr;
  }
  QLabel *connectionStatus() const {
    return downloadDialog() ? downloadDialog()->findChild<QLabel *>("vdbConnectionStatus") : nullptr;
  }
  QLabel *uploadConnectionStatus() const {
    return uploadDialog() ? uploadDialog()->findChild<QLabel *>("vdbConnectionStatus") : nullptr;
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

  // 用命令打开独立下载对话框，等这次连接的目录到了、没锁定对象的第一页资源到了（这一页默认不勾）。连接
  // （applySettings）应答的那一刻目录读取才发出去：连接条和资源表那时还是早先的样子，不能当“到了”。
  void openPanelWithResources() {
    auto *dispatcher = m_win->commandDispatcher();
    QVERIFY(dispatcher && downloadDialog() && downloadPage());
    QString reason;
    QVERIFY2(dispatcher->trigger(QStringLiteral("view.open.vdbDownload"), dispatcher->currentContext(), {},
                                 &reason),
             qPrintable(reason));
    // 下载由独立非模态对话框承载。
    QTRY_VERIFY(downloadDialog()->isVisible() && downloadPage()->isVisible());
    QTRY_VERIFY2_WITH_TIMEOUT(unpinnedPageArrived(), qPrintable(panelState()), 60000);
    QVERIFY2(!connectionStatus()->text().startsWith(QStringLiteral("未连接")),
             qPrintable(connectionStatus()->text()));
  }

  // 资源表里第一行井头（VDB_1）所在的井；选不到返回空。面板的页面状态跨工程、跨用例保留，表里可能还摆着
  // 早先用例放进去的别处的行：对不上此刻目录的行不算——井名要能在对象筛选里选得到。
  QString firstWellHeadWell() const {
    auto *table = resourceTable();
    auto *objects = downloadPage() ? downloadPage()->findChild<VdbCheckableComboBox *>("vdbObjectFilter") : nullptr;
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
    auto *objects = downloadPage() ? downloadPage()->findChild<VdbCheckableComboBox *>("vdbObjectFilter") : nullptr;
    if (objects && !objects->allSelected()) objects->setSelectedValues({});
    return !firstWellHeadWell().isEmpty();
  }

  // 对象筛选锁定资源表里第一行井头所在的井。锁定了单口井，五类数据默认勾选齐备：
  // 勾选数到 5 = 这一口井五类数据齐了、这一轮查询的新页也到了。
  void pinFirstWell() {
    const QString well = firstWellHeadWell();
    QVERIFY2(!well.isEmpty(), "资源表里应有井头（VDB_1）的行，井名在对象筛选里选得到");
    auto *objects = downloadPage()->findChild<VdbCheckableComboBox *>("vdbObjectFilter");
    objects->setSelectedValues({well});
    QTRY_COMPARE_WITH_TIMEOUT(downloadPage()->selectedResources().size(), 5, 60000);
    QVERIFY2(!QTest::currentTestFailed(), qPrintable(panelState()));
  }

  // 下载对话框此刻的样子：断言失败时带在消息里。
  QString panelState() const {
    auto *page = downloadPage();
    auto *objects = page ? page->findChild<VdbCheckableComboBox *>("vdbObjectFilter") : nullptr;
    auto *empty = page ? page->findChild<QLabel *>("vdbEmptyState") : nullptr;
    auto *status = connectionStatus();
    return QStringLiteral("download dialog visible=%1 upload dialog visible=%2 rows=%3 empty='%4' status='%5' object='%6' "
                          "connected=%7 busy=%8")
        .arg(downloadDialog() && downloadDialog()->isVisible())
        .arg(uploadDialog() && uploadDialog()->isVisible())
        .arg(resourceTable() ? resourceTable()->rowCount() : 0)
        .arg(empty ? empty->text() : QString(), status ? status->text() : QString(),
             objects ? objects->displaySummary() : QString())
        .arg(page ? page->property("vdbConnected").toBool() : false)
        .arg(page ? page->property("vdbBusy").toBool() : false);
  }

  // 关掉所有独立 VDB 对话框。
  void closePanel() {
    if (downloadDialog()) downloadDialog()->close();
    if (uploadDialog()) uploadDialog()->close();
    if (recordsDialog()) recordsDialog()->close();
  }

  QStringList selectedTypeCodes() {
    QStringList codes;
    for (const auto &resource : downloadPage()->selectedResources()) codes << resource.typeCode;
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
    auto *button = downloadPage()->findChild<QPushButton *>("vdbDownloadButton");
    QVERIFY(button && button->isEnabled());
    button->click();
    if (afterClick) afterClick();
    QTRY_COMPARE_WITH_TIMEOUT(round->count, 1, 300000);
  }

  // 对着模拟器的用例排在最后：出去时把模拟器的连接和上次的筛选从应用设置里清掉，面板收起。上一个用例
  // 半路断言失败时开着的工程选择会留到这一个来（它挂在上传对话框下），先收掉。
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

  // 用命令打开独立上传对话框，等到能点“从项目添加”（连上了、开着工程、没有传输在途）。
  void showUploadPage() {
    auto *dispatcher = m_win->commandDispatcher();
    QVERIFY(dispatcher && uploadDialog() && uploadPage());
    QString reason;
    QVERIFY2(dispatcher->trigger(QStringLiteral("view.open.vdbUpload"), dispatcher->currentContext(), {}, &reason),
             qPrintable(reason));
    QTRY_VERIFY(uploadDialog()->isVisible() && uploadPage()->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(uploadPage()->findChild<QPushButton *>("vdbAddButton")->isEnabled(), 10000);
  }

  // 点“从项目添加”，等工程选择开出来；开不出来返回空。
  VdbProjectPicker *openPicker() {
    auto *add = uploadPage()->findChild<QPushButton *>("vdbAddButton");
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
    const int before = int(uploadPage()->items().size());
    tree->topLevelItem(0)->child(index)->setCheckState(0, Qt::Checked);
    picker->findChild<QPushButton *>("vdbPickerAccept")->click();
    for (int waited = 0; int(uploadPage()->items().size()) == before && waited < 10000; waited += 50)
      QTest::qWait(50);
    collectDialogs();
    return int(uploadPage()->items().size()) - before;
  }

  // 清单里的分层行：数据集是 VDB_3 的那一行；没有返回 -1。
  int stratificationRow() const {
    const auto items = uploadPage()->items();
    for (int row = 0; row < items.size(); ++row)
      if (items.at(row).dataset == QLatin1String("VDB_3")) return row;
    return -1;
  }

  // 清单里的分层缺层底时补填一个层底 MD（比哪一层都深），主按钮随之可用。
  void fillBottomMd() {
    auto *page = uploadPage();
    const int row = stratificationRow();
    QVERIFY(row >= 0);
    auto *table = page->findChild<QTableWidget *>("vdbUploadTable");
    auto *editBtn = qobject_cast<QPushButton *>(table->cellWidget(row, 10));
    QVERIFY(editBtn);
    editBtn->click();
    VdbUploadEditDialog *dlg = nullptr;
    QTRY_VERIFY((dlg = uploadDialog()->findChild<VdbUploadEditDialog *>()) != nullptr);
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
    uploadPage()->setConfirm([](const QString &, const QString &) { return true; });
    const auto connection =
        connect(workflow(), &VdbExchangeWorkflow::uploadFinished, this,
                [round](qint64, const QVector<VdbUploadResult> &rows) {
                  round->results = rows;
                  ++round->count;
                });
    const auto disconnect = qScopeGuard([connection] { QObject::disconnect(connection); });
    auto *button = uploadPage()->findChild<QPushButton *>("vdbSubmitButton");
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

  // 通过传输记录对话框打开记录页的表，只列上传记录。列：时间、方向、数据名称、数据集、对象、阶段、错误、操作。
  QTableWidget *uploadRecordsTable() {
    auto *dispatcher = m_win ? m_win->commandDispatcher() : nullptr;
    if (!dispatcher || !recordsPage()) return nullptr;
    QString reason;
    dispatcher->trigger(QStringLiteral("view.open.vdbTransfers"), dispatcher->currentContext(), {}, &reason);
    auto *direction = recordsPage()->findChild<QComboBox *>("vdbRecordsDirection");
    if (!direction) return nullptr;
    direction->setCurrentIndex(2); // 全部、下载、上传
    return recordsPage()->findChild<QTableWidget *>("vdbTransferTable");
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
                                m_ctx->layerSvc(), m_ctx->toolSvc(), m_ctx->selection(), m_ctx->stratigraphyWf());
    m_win->setLayerProfileService(m_ctx->layerProfileSvc());
    m_win->setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(),
                             m_ctx->petroPhysSvc(), m_ctx->wellSectionStore(),
                             m_ctx->wellSectionFaultStore());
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
    m_win->show();
    QApplication::processEvents();
    m_dataPageHost = std::make_unique<TestDataPageHost>(m_win);
    if (auto *shellHost = paleo::host::PaleoShellHostAdapter::ensureForWindow(m_win)) {
      shellHost->registerUiBridge(QString::fromLatin1(paleo::host::UiBridgeIds::kDataPageHost),
                                  m_dataPageHost.get());
    }
  }

  void cleanupTestCase() {
    if (m_win) {
      if (auto *shellHost = paleo::host::PaleoShellHostAdapter::ensureForWindow(m_win)) {
        shellHost->unregisterUiBridge(QString::fromLatin1(paleo::host::UiBridgeIds::kDataPageHost));
      }
      m_win->setProjectSaveAskForTesting(nullptr);
      delete m_win;
      m_win = nullptr;
    }
    m_dataPageHost.reset();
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

  void installVdb() {
    auto *appHost = paleo::app::AppContextHostAdapter::ensureForContext(m_ctx);
    auto *shellHost = paleo::host::PaleoShellHostAdapter::ensureForWindow(m_win);
    QVERIFY(appHost && shellHost);
    paleo::vdb::installVdbExchangeOnHost(*appHost, *shellHost);
  }

  // 与 main.cpp 同一句：每个用例开头都装一遍，顺带钉住「重复安装不新增对象」。
  void init() { installVdb(); }
  void cleanup() { m_ctx->closeProject(); }

  // 引擎、传输记录存储、编排都是 AppContext 的子对象（与它同寿命）；下载、上传、记录独立对话框及
  // 下载/上传功能区入口各一个。
  void installsOnceUnderTheContext() {
    installVdb();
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
    QCOMPARE(m_win->findChildren<VdbExchangeDialog *>("vdbDownloadDialog").size(), 1);
    QCOMPARE(m_win->findChildren<VdbExchangeDialog *>("vdbUploadDialog").size(), 1);
    QCOMPARE(m_win->findChildren<VdbExchangeDialog *>("vdbRecordsDialog").size(), 1);
    QCOMPARE(m_win->findChildren<QDockWidget *>("vdbPanelDock").size(), 0);
    QCOMPARE(m_win->findChildren<QAction *>("ribbonOpenTask.data.vdbDownload").size(), 1);
    QCOMPARE(m_win->findChildren<QAction *>("ribbonOpenTask.data.vdbUpload").size(), 1);
    QVERIFY(m_win->isVisible());
    QVERIFY2(downloadDialog() && downloadDialog()->isWindow() && !downloadDialog()->isVisible(),
             "独立下载对话框默认不显示：从命令或功能区入口唤出");
    QVERIFY2(uploadDialog() && uploadDialog()->isWindow() && !uploadDialog()->isVisible(),
             "独立上传对话框默认不显示：从命令或功能区入口唤出");
    QVERIFY2(recordsDialog() && recordsDialog()->isWindow() && !recordsDialog()->isVisible(),
             "独立传输记录对话框默认不显示");
    QVERIFY(!wf->hasProject());
    QVERIFY(!wf->store()->isOpen());
  }

  // 入口开关默认关着；打开后功能区上的「VDB 下载」和「VDB 上传」按钮才露出来（设计 §14：入口默认隐藏）。
  void entryStaysHiddenUntilEnabled() {
    auto *dlAction = downloadEntry();
    auto *ulAction = uploadEntry();
    QVERIFY(dlAction && ulAction);
    QVERIFY2(!dlAction->isVisible() && !ulAction->isVisible(), "入口开关默认关着：功能区上不露按钮");
    // PR #1610 退役了 SARibbon（不再存在 ribbonPanel.data.import 容器）；若旧容器仍在则一并验证挂载。
    if (auto *importPanel = m_win->findChild<QWidget *>("ribbonPanel.data.import")) {
      for (QAction *action : {dlAction, ulAction}) {
        bool inPanel = false;
        for (QObject *object : action->associatedObjects())
          if (auto *widget = qobject_cast<QWidget *>(object))
            for (QWidget *parent = widget; parent; parent = parent->parentWidget())
              if (parent == importPanel) inPanel = true;
        QVERIFY2(inPanel, "入口动作要挂在 ribbonPanel.data.import 上");
      }
    }
    setEntryEnabled(true);
    QVERIFY(dlAction->isVisible() && ulAction->isVisible());
    setEntryEnabled(false);
    QVERIFY(!dlAction->isVisible() && !ulAction->isVisible());
    // 拨开关会让接线层重新连一次平台。没配平台，连不上的原因最后写在连接条上（不再是面板自带的
    // 提示语）。等它落定：别把在途的作业留给后面的用例。
    auto *status = connectionStatus();
    auto *ulStatus = uploadConnectionStatus();
    QVERIFY(status && ulStatus);
    QTRY_VERIFY_WITH_TIMEOUT(!status->text().contains(QStringLiteral("请启动数智 CEC")), 30000);
    QCOMPARE(ulStatus->text(), status->text());
  }

  // 命令 view.open.vdbDownload 打开独立下载对话框。没配平台：第一次显示才去连，连不上把原因写在连接条上，
  // 不弹窗。读目录是引擎里的一件作业，数引擎的 finished 就知道是哪一次显示引起的。
  void commandOpensThePanelAndExplainsWhyItIsNotConnected() {
    QVERIFY(m_win->isVisible());
    QVERIFY(downloadPage() && uploadPage() && recordsPage());
    QVERIFY(downloadDialog() && !downloadDialog()->isVisible());
    auto *status = connectionStatus();
    QVERIFY(status);
    auto *engine = m_ctx->findChild<VdbEngine *>("vdbExchangeEngine");
    QVERIFY(engine);
    QSignalSpy engineFinished(engine, &VdbEngine::finished);
    QTest::qWait(300);
    QCOMPARE(engineFinished.count(), 0); // 对话框没显示：不去连平台
    auto *dispatcher = m_win->commandDispatcher();
    QVERIFY(dispatcher);
    QVERIFY2(dispatcher->isBound(QStringLiteral("view.open.vdbDownload")), "主窗给下载命令绑了处理器");
    QVERIFY2(dispatcher->isBound(QStringLiteral("view.open.vdbUpload")), "主窗给上传命令绑了处理器");
    QVERIFY2(dispatcher->isBound(QStringLiteral("view.open.vdbTransfers")), "主窗给传输记录命令绑了处理器");
    QSignalSpy shown(downloadDialog(), &VdbExchangeDialog::shown);
    QString reason;
    QVERIFY2(dispatcher->trigger(QStringLiteral("view.open.vdbDownload"), dispatcher->currentContext(), {},
                                 &reason),
             qPrintable(reason));
    QTRY_VERIFY(downloadDialog()->isVisible());
    QCOMPARE(shown.count(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(engineFinished.count() > 0, 30000); // 显示之后才去读目录
    QTRY_VERIFY_WITH_TIMEOUT(!status->text().contains(QStringLiteral("请启动数智 CEC")), 30000);
    QVERIFY2(status->text().startsWith(QStringLiteral("未连接")), qPrintable(status->text()));
    QCOMPARE(uploadConnectionStatus()->text(), status->text());
    QCOMPARE(messageBoxes(), 0);
  }

  // VDB 下载、上传与传输记录作为三个独立非模态对话框打开：无论有没有开工程都不塞进 WorkspaceDockDocuments，
  // 下载与上传可同时并存打开、互不覆盖，宽窗并排三栏显示完整、窄到 360px 时自适应重排且无横向滚动条；
  // 从下载/上传顶栏均可打开传输记录对话框、且各自点「连接设置…」只弹出一个设置对话框。
  void independentDialogOpensWideAndAdaptsWhenResized() {
    m_win->resize(1600, 900);
    QApplication::processEvents();
    closePanel();
    const QSize windowMin = m_win->minimumSizeHint();
    auto *dispatcher = m_win->commandDispatcher();
    QVERIFY(dispatcher);
    QString reason;
    QVERIFY2(dispatcher->trigger(QStringLiteral("view.open.vdbDownload"), dispatcher->currentContext(), {},
                                 &reason),
             qPrintable(reason));
    QTRY_VERIFY(downloadDialog()->isVisible());
    QVERIFY(downloadDialog()->isWindow());
    QVERIFY(!downloadDialog()->isModal());
    QVERIFY(!uploadDialog()->isVisible());
    if (auto *documents = m_win->findChild<WorkspaceDockDocuments *>())
      QVERIFY(!documents->documentNames().contains(QStringLiteral("vdbPanelDock")));

    auto *scroll = downloadScrollArea();
    auto *page = downloadPage();
    auto *settings = downloadDialog()->findChild<QPushButton *>("vdbConnectionSettings");
    auto *recordsBtn = downloadDialog()->findChild<QPushButton *>("vdbRecordsButton");
    auto *packages = page->findChild<QWidget *>("vdbPackagePane");
    auto *datasets = page->findChild<QWidget *>("vdbDatasetColumn");
    QVERIFY(scroll && page && settings && recordsBtn && packages && datasets);

    // 初始打开已按所在屏可用区收紧且不出横向滚动条，「连接设置」在可视区里，主窗最小尺寸不被撑大。
    QVERIFY(downloadDialog()->width() <= 1360 && downloadDialog()->height() <= 820);
    QTRY_COMPARE(scroll->horizontalScrollBar()->maximum(), 0);
    QVERIFY(settings->mapTo(downloadDialog(), QPoint()).x() + settings->width() <= downloadDialog()->width());
    QVERIFY(m_win->minimumSizeHint().width() <= windowMin.width() &&
            m_win->minimumSizeHint().height() <= windowMin.height());

    // 点击「连接设置…」只弹出一个设置对话框，不能重复接线弹两个。
    settings->click();
    QTRY_COMPARE(downloadDialog()->findChildren<VdbConnectionDialog *>().size(), 1);
    QCoreApplication::processEvents();
    QCOMPARE(m_win->findChildren<VdbConnectionDialog *>().size(), 1);
    auto *connCancel = downloadDialog()->findChild<VdbConnectionDialog *>()->findChild<QPushButton *>("vdbCancelButton");
    QVERIFY(connCancel);
    connCancel->click();
    collectDialogs();
    QCOMPARE(m_win->findChildren<VdbConnectionDialog *>().size(), 0);

    // 桌面 1360×820 宽对话框下：下载页三栏并排。
    downloadDialog()->resize(1360, 820);
    QTest::qWait(200);
    QTRY_VERIFY2(datasets->mapTo(page, QPoint()).x() >= packages->mapTo(page, QPoint()).x() + packages->width(),
                 "1360×820 独立下载对话框按宽模式三栏并排");

    // 同时唤出独立上传对话框：与下载对话框独立并存，各有各的标题栏与「连接设置…」「传输记录」按钮。
    QVERIFY2(dispatcher->trigger(QStringLiteral("view.open.vdbUpload"), dispatcher->currentContext(), {}, &reason),
             qPrintable(reason));
    QTRY_VERIFY(uploadDialog()->isVisible());
    QVERIFY(uploadDialog()->isWindow() && !uploadDialog()->isModal());
    QVERIFY(downloadDialog()->isVisible());
    QVERIFY(downloadDialog() != uploadDialog());

    auto *ulSettings = uploadDialog()->findChild<QPushButton *>("vdbConnectionSettings");
    auto *ulRecordsBtn = uploadDialog()->findChild<QPushButton *>("vdbRecordsButton");
    auto *ulScroll = uploadDialog()->scrollArea();
    QVERIFY(ulSettings && ulRecordsBtn && ulScroll);
    ulSettings->click();
    QTRY_COMPARE(uploadDialog()->findChildren<VdbConnectionDialog *>().size(), 1);
    QCoreApplication::processEvents();
    QCOMPARE(m_win->findChildren<VdbConnectionDialog *>().size(), 1);
    uploadDialog()->findChild<VdbConnectionDialog *>()->findChild<QPushButton *>("vdbCancelButton")->click();
    collectDialogs();
    QCOMPARE(m_win->findChildren<VdbConnectionDialog *>().size(), 0);

    // 点顶栏「传输记录」打开独立传输记录对话框。
    ulRecordsBtn->click();
    QTRY_VERIFY(recordsDialog()->isVisible());
    QVERIFY(recordsDialog()->isWindow() && !recordsDialog()->isModal());

    // 开着工程再点命令同样落在独立对话框（不挂成中央 float/tab），且三个独立对话框在窄尺寸下均自适应无横向滚动条。
    QVERIFY2(createProject(), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    downloadPage()->setResources(
        {resource("r1", QStringLiteral("井头一")), resource("r3", QStringLiteral("分层一"))}, 2);
    QVERIFY2(dispatcher->trigger(QStringLiteral("view.open.vdbDownload"), dispatcher->currentContext(), {}, &reason),
             qPrintable(reason));
    QTRY_VERIFY(downloadDialog()->isVisible());
    if (auto *documents = m_win->findChild<WorkspaceDockDocuments *>())
      QVERIFY(!documents->documentNames().contains(QStringLiteral("vdbPanelDock")));

    downloadDialog()->resize(360, 640);
    uploadDialog()->resize(360, 640);
    recordsDialog()->resize(360, 640);
    QTest::qWait(200);
    QVERIFY2(scroll->horizontalScrollBar()->maximum() == 0, "窄下载对话框不出横向滚动条");
    QTRY_VERIFY2(datasets->mapTo(page, QPoint()).y() >= packages->mapTo(page, QPoint()).y() + packages->height(),
                 "窄下载对话框里三栏上下排");
    QVERIFY2(ulScroll->horizontalScrollBar()->maximum() == 0, "窄上传对话框不出横向滚动条");
    QVERIFY2(recordsDialog()->scrollArea()->horizontalScrollBar()->maximum() == 0, "窄传输记录对话框不出横向滚动条");
    QVERIFY2(recordsDialog()->scrollArea()->verticalScrollBar()->maximum() == 0, "窄传输记录对话框不出多余纵向滚动条");

    downloadDialog()->resize(1360, 820);
    QTest::qWait(200);
    QTRY_VERIFY2(datasets->mapTo(page, QPoint()).x() >= packages->mapTo(page, QPoint()).x() + packages->width(),
                 "拉宽后下载对话框恢复并排");
    closePanel();
    QTRY_VERIFY(!downloadDialog()->isVisible() && !uploadDialog()->isVisible() && !recordsDialog()->isVisible());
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
    auto *page = downloadPage();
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
    QVERIFY2(simulator.start({QStringLiteral("--crs-parameters"), QStringLiteral("body")}),
             qPrintable(simulator.failure()));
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
    QVERIFY(downloadPage()->targetCrs().isEmpty());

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
    QCOMPARE(downloadPage()->targetCrs(), wf->projectCrs());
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
    QVERIFY2(simulator.start({QStringLiteral("--crs-parameters"), QStringLiteral("body")}),
             qPrintable(simulator.failure()));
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
      QTRY_VERIFY(!downloadDialog()->isVisible());
    });
    if (QTest::currentTestFailed()) return;
    QVERIFY2(!downloadDialog()->isVisible(), "下载对话框关着，传输不该把它重新打开");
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
    QVERIFY2(simulator.start({QStringLiteral("--crs-parameters"), QStringLiteral("body")}),
             qPrintable(simulator.failure()));
    forgetSimulator(); // 上一个用例记下的筛选不带到这一个来
    auto *wf = workflow();
    auto *page = uploadPage();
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

    // 记录页：五条上传记录“上传成功”，成功的记录没有操作；下载与上传对话框顶栏的传输记录计数都是合计。
    auto *history = uploadRecordsTable();
    QVERIFY(history);
    QTRY_COMPARE_WITH_TIMEOUT(history->rowCount(), 5, 10000);
    for (int row = 0; row < history->rowCount(); ++row) {
      QCOMPARE(history->item(row, 1)->text(), QStringLiteral("上传"));
      QCOMPARE(history->item(row, 5)->text(), QStringLiteral("上传成功"));
      QVERIFY(rowButtons(history, row).isEmpty());
    }
    QCOMPARE(downloadDialog()->findChild<QPushButton *>("vdbRecordsButton")->text(),
             QStringLiteral("传输记录 (10)"));
    QCOMPARE(uploadDialog()->findChild<QPushButton *>("vdbRecordsButton")->text(),
             QStringLiteral("传输记录 (10)"));
    forgetSimulator();
  }

  // 行为验收第 5 行（PR-D Task 6）的无头版：提交在平台上落了库、应答丢了（模拟器 --lose-first-submit-reply）。
  // 记录停在“待复核”，不自动重发——平台上这一份只有一次提交；作业结束，没有在途的任务；记录页这一行给两个
  // 核对按钮，点了都先确认。确认“平台已收到”之后记为上传成功：不再提交，也没有新任务。
  void lostSubmitReplyLeavesTheRecordForReview() {
    paleo::vdb::test::Simulator::requireAvailable();
    if (QTest::currentTestFailed()) return;
    paleo::vdb::test::Simulator simulator;
    QVERIFY2(simulator.start({QStringLiteral("--lose-first-submit-reply"),
                              QStringLiteral("--crs-parameters"), QStringLiteral("body")}),
             qPrintable(simulator.failure()));
    forgetSimulator();
    auto *wf = workflow();
    auto *page = uploadPage();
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
    recordsPage()->setConfirm([asked](const QString &, const QString &) {
      ++*asked;
      return false;
    });
    QVERIFY(clickRowButton(history, 0, QStringLiteral("确认平台已收到，标记完成")));
    QCOMPARE(*asked, 1);
    QVERIFY(uploadRecords().first().stage == VdbTransferStage::NeedsReview);
    QVERIFY(!wf->uploadBusy());

    // 确认“平台已收到”：记为上传成功；没有再提交，也没有新任务。
    recordsPage()->setConfirm([](const QString &, const QString &) { return true; });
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
    QVERIFY2(simulator.start({QStringLiteral("--crs-parameters"), QStringLiteral("body")}),
             qPrintable(simulator.failure()));
    forgetSimulator();
    auto *page = uploadPage();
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
      for (int waited = 0; uploadDialog()->isVisible() && waited < 10000; waited += 50) QTest::qWait(50);
    });
    if (QTest::currentTestFailed()) return;
    QCOMPARE(added.size(), 1);
    QVERIFY2(!uploadDialog()->isVisible(), "上传对话框关着，上传不该把它重新打开");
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

  // 真实 D:\HY测试数据 + Data_service 解析入库 + PaleoLithofacies/1.0.0 并发上传至模拟器 +
  // WKT1 CRS 校验 + 新建 EPSG:4326 工程验证自动坐标转换（设 PALEO_HY_SOURCE_ROOT 启用）。
  void realHyDataRoundTripsViaDataServiceAndSimulator() {
    const QString hyRoot = qEnvironmentVariable("PALEO_HY_SOURCE_ROOT");
    if (hyRoot.isEmpty())
      QSKIP("[data] Set PALEO_HY_SOURCE_ROOT for real D: drive Data_service + VDB round-trip validation.");
    paleo::vdb::test::Simulator::requireAvailable();
    if (QTest::currentTestFailed()) return;

    const QString headPath = QDir(hyRoot).filePath(QStringLiteral("单井-井坐标/井坐标"));
    const QString tdPath = QDir(hyRoot).filePath(QStringLiteral("时深转换/03_整理/HZ19-6_(XJ30_2nd_PSDM-t)_DT_ALL"));
    const QString xmlPath = QDir(hyRoot).filePath(QStringLiteral("单井数据/HZ20-4-1D.xml"));
    QVERIFY2(QFileInfo::exists(headPath), qPrintable(headPath));
    QVERIFY2(QFileInfo::exists(tdPath), qPrintable(tdPath));

    paleo::vdb::test::Simulator simulator;
    QVERIFY2(simulator.start({QStringLiteral("--software"), QString::fromLatin1(kDefaultSoftware),
                              QStringLiteral("--software-version"), QString::fromLatin1(kDefaultSoftwareVersion),
                              QStringLiteral("--crs-parameters"), QStringLiteral("body")}),
             qPrintable(simulator.failure()));
    VdbConnectionSettings cfg = simulator.settings();
    cfg.software = QString::fromLatin1(kDefaultSoftware);
    cfg.softwareVersion = QString::fromLatin1(kDefaultSoftwareVersion);
    auto *wf = workflow();
    QVERIFY(wf);
    auto authed = std::make_shared<int>(0);
    auto authErr = std::make_shared<VdbError>();
    wf->applySettings(cfg, true, [authed, authErr](const VdbError &e, const VdbCatalogSnapshot &) {
      *authErr = e; *authed = e.has() ? 2 : 1;
    });
    QTRY_VERIFY_WITH_TIMEOUT(*authed != 0, 60000);
    QVERIFY2(*authed == 1, qPrintable(authErr->message));

    QDir dir(m_dir.filePath(QStringLiteral("hy-real")));
    QVERIFY(dir.mkpath("."));
    const QString upProj = dir.filePath(QStringLiteral("hy-upload.qgz"));
    QVERIFY2(createProjectAt(upProj), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    PaleoGeoreference geo32650;
    geo32650.kind = QStringLiteral("crs");
    geo32650.sourceCrs = QStringLiteral("EPSG:32650");
    geo32650.targetCrs = QStringLiteral("EPSG:4326");
    m_ctx->projectSvc()->setGeoreference(geo32650);
    m_ctx->importSvc()->setGeoreference(geo32650);
    QVERIFY(m_ctx->projectSvc()->writeProject());

    // 通过产品真实 Data_service 工区导入链解析 D:\HY测试数据（只读，copySources=false）
    for (const QString &srcPath : {headPath, tdPath, xmlPath}) {
      if (!QFileInfo::exists(srcPath)) continue;
      paleo::data::ImportReport report;
      QString impErr;
      const bool ok = paleo::area_model::importFileWithCrs(
          m_ctx->importSvc()->catalog()->projectDir(), srcPath, report, &impErr, {}, {},
          QStringLiteral("EPSG:32650"), QStringLiteral("m"));
      qInfo() << "HY Data_service import:" << srcPath << "ok=" << ok << "seen=" << report.seen
              << "imported=" << report.imported << "cached=" << report.cached
              << "failed=" << report.failed << "ms=" << report.elapsedMs << "err=" << impErr;
    }
    QString regErr;
    QVERIFY2(registerAreaWells(*m_ctx->importSvc()->catalog(), &regErr), qPrintable(regErr));
    QVERIFY2(registerAreaSources(*m_ctx->importSvc()->catalog(), &regErr), qPrintable(regErr));

    // 重新绑定 workflow 到带 EPSG:32650 大地参考的工程
    wf->setProject(m_ctx->projectData(), m_ctx->importSvc()->catalog(), true, QStringLiteral("EPSG:32650"),
                   0, &geo32650);
    const auto uploadableRes = wf->listUploadable();
    QVERIFY2(uploadableRes.hasValue(), qPrintable(uploadableRes.message()));
    const auto uploadable = uploadableRes.value();
    QVector<VdbExchangeWorkflow::Uploadable> chosen;
    int headCount = 0, tdCount = 0;
    for (const auto &u : uploadable) {
      if (!u.available) continue;
      if (u.dataset == QLatin1String("VDB_1") && headCount < 6) { chosen.append(u); ++headCount; }
      else if (u.dataset == QLatin1String("VDB_16") && tdCount < 2) { chosen.append(u); ++tdCount; }
    }
    qInfo() << "HY uploadable total:" << uploadable.size() << "chosen heads:" << headCount << "td:" << tdCount;
    QVERIFY2(headCount >= 4, "Expected >= 4 real HZ well heads from D:\\HY测试数据");

    const auto prep = wf->prepareUpload(chosen);
    QVERIFY2(prep.items.size() == chosen.size(), qPrintable(prep.refused.join(QStringLiteral("; "))));
    auto uploadItems = prep.items;
    for (auto &it : uploadItems) it.crs.clear(); // 强制走自动工程 CRS → §4.19 WKT1

    // 校验多文件预览
    const auto upPreviews = wf->previewUploads({uploadItems.first()});
    QVERIFY(upPreviews.size() == 1 && upPreviews.first().ok);

    // 4 并发上传到 vdb-simulator（PaleoLithofacies/1.0.0）
    QVector<VdbBatchProgressSnapshot> ulSnaps;
    const auto ulConn = connect(wf, &VdbExchangeWorkflow::uploadBatchProgress, this,
                                [&ulSnaps](const VdbBatchProgressSnapshot &s) { ulSnaps.append(s); });
    QVector<VdbUploadResult> ulResults;
    int ulDone = 0;
    const auto ulFin = connect(wf, &VdbExchangeWorkflow::uploadFinished, this,
                               [&](qint64, const QVector<VdbUploadResult> &r) { ulResults = r; ++ulDone; });
    const auto ulGuard = qScopeGuard([&] { QObject::disconnect(ulConn); QObject::disconnect(ulFin); });
    QVERIFY(wf->upload(uploadItems, {}, {}, true) > 0);
    QTRY_COMPARE_WITH_TIMEOUT(ulDone, 1, 120000);
    QCOMPARE(ulResults.size(), uploadItems.size());
    for (const auto &r : ulResults)
      QVERIFY2(r.outcome == VdbUploadOutcome::Succeeded, qPrintable(r.wellName + ": " + r.message));
    QVERIFY(!ulSnaps.isEmpty());
    QVERIFY(ulSnaps.last().finished && ulSnaps.last().succeeded == uploadItems.size());
    QCOMPARE(ulSnaps.last().concurrency, kDefaultTransferConcurrency);

    // 核对模拟器 SQLite：方向=up、conversion_results=SUCCESS、VDB_1 body 含 WKT1
    int sqlSuccess = 0, sqlWkt = 0;
    {
      const QString connName = QStringLiteral("hy-sim-audit");
      {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connName);
        db.setDatabaseName(simulator.stateDatabase());
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral(
            "SELECT l.type, l.body, c.state FROM logs l JOIN conversion_results c ON c.log_id=l.id "
            "WHERE l.direction='up'")));
        while (q.next()) {
          if (q.value(2).toString() == QLatin1String("SUCCESS")) ++sqlSuccess;
          const QString body = q.value(1).toString();
          if (body.contains(QStringLiteral("PROJCS[")) || body.contains(QStringLiteral("UTM zone 50N"))) ++sqlWkt;
        }
        db.close();
      }
      QSqlDatabase::removeDatabase(connName);
    }
    qInfo() << "HY simulator upload audit: success=" << sqlSuccess << "wkt1=" << sqlWkt;
    QCOMPARE(sqlSuccess, prep.items.size());
    QVERIFY2(sqlWkt >= headCount, qPrintable(QStringLiteral("expected >=%1 WKT1 uploads, got %2").arg(headCount).arg(sqlWkt)));

    // 核对真实导出的井头记录从 EPSG:32650 自动重投影到 EPSG:4326 的精度（对标 Petrel 头文件）
    const auto headItem = prep.items.first();
    const auto src = wf->previewUpload(headItem);
    QVERIFY2(src.hasValue(), qPrintable(src.message()));
    const QJsonArray arr = QJsonDocument::fromJson(src.value().toUtf8()).array();
    QVERIFY(!arr.isEmpty());
    const QJsonObject firstObj = arr.first().toObject();
    paleo::io::vdbrecords::WellHeadRow hr;
    hr.name = firstObj.value(QStringLiteral("Well_Name")).toString();
    hr.x = firstObj.value(QStringLiteral("X")).toDouble();
    hr.y = firstObj.value(QStringLiteral("Y")).toDouble();
    hr.coordinateSystem = firstObj.value(QStringLiteral("Horizontal_coordinate_system")).toString();
    QByteArray tableBytes;
    const auto tableRes = paleo::io::vdbrecords::wellHeadTable({hr}, QStringLiteral("32650"),
                                                               QStringLiteral("4326"), &tableBytes);
    QVERIFY2(tableRes.hasValue(), qPrintable(tableRes.message()));
    const QStringList cells =
        QString::fromUtf8(tableBytes).split(QLatin1Char('\n')).first().split(QLatin1Char('\t'));
    QVERIFY(cells.size() >= 3);
    const double lon = cells[1].toDouble();
    const double lat = cells[2].toDouble();
    qInfo() << "HY reproject check:" << hr.name << "UTM=(" << hr.x << "," << hr.y
            << ") -> WGS84=(" << lon << "," << lat << ")";
    QVERIFY(lon > 110.0 && lon < 120.0 && lat > 18.0 && lat < 25.0);
    if (hr.name == QLatin1String("HZ19-1-1A")) {
      QVERIFY2(std::abs(lon - 115.10529) < 0.002, qPrintable(QString::number(lon)));
      QVERIFY2(std::abs(lat - 21.34330) < 0.002, qPrintable(QString::number(lat)));
    }
    forgetSimulator();
  }

  // 全量真实外部工区数据上传验证（覆盖全部 29 个可上传 VDB 数据集编码 + 3 个规范限传拦截 +
  // 可选 4.08 GB 真实三维地震体 195 分片流式上传 + 可选实机截图输出）。
  // 通过环境变量注入路径，未设置 PALEO_HY_SOURCE_ROOT / PALEO_HY_FIXTURES_DIR 时跳过。
  void realHyAllDatasetsUploadViaDataServiceAndSimulator() {
    const QString hyRoot = qEnvironmentVariable("PALEO_HY_SOURCE_ROOT");
    const QString fxDir = qEnvironmentVariable("PALEO_HY_FIXTURES_DIR");
    if (hyRoot.isEmpty() || fxDir.isEmpty())
      QSKIP("[data] Set PALEO_HY_SOURCE_ROOT and PALEO_HY_FIXTURES_DIR for full-catalog real upload validation.");
    paleo::vdb::test::Simulator::requireAvailable();
    if (QTest::currentTestFailed()) return;

    const QString captureDir = qEnvironmentVariable("PALEO_VDB_CAPTURE_DIR");
    const bool capture = !captureDir.isEmpty();
    if (capture) QVERIFY(QDir().mkpath(captureDir));
    const bool runFullSegy = qEnvironmentVariable("PALEO_HY_FULL_SEGY") == QLatin1String("1");
    auto saveShot = [&](QWidget *w, const QString &name) {
      if (!capture || !w) return;
      QCoreApplication::processEvents();
      const QPixmap pm = w->grab();
      QVERIFY2(!pm.isNull() && pm.save(QDir(captureDir).filePath(name)), qPrintable(name));
    };

    paleo::vdb::test::Simulator simulator;
    QVERIFY2(simulator.start({QStringLiteral("--profile"), QStringLiteral("paleo-v2-catalog"),
                              QStringLiteral("--software"), QString::fromLatin1(kDefaultSoftware),
                              QStringLiteral("--software-version"), QString::fromLatin1(kDefaultSoftwareVersion),
                              QStringLiteral("--crs-parameters"), QStringLiteral("body")}),
             qPrintable(simulator.failure()));
    VdbConnectionSettings cfg = simulator.settings();
    cfg.software = QString::fromLatin1(kDefaultSoftware);
    cfg.softwareVersion = QString::fromLatin1(kDefaultSoftwareVersion);

    auto *wf = workflow();
    QVERIFY(wf);
    QHash<QString, QString> typeIdToCode;
    auto authed = std::make_shared<int>(0);
    auto authErr = std::make_shared<VdbError>();
    wf->applySettings(cfg, true, [authed, authErr, &typeIdToCode](const VdbError &e, const VdbCatalogSnapshot &snap) {
      *authErr = e; *authed = e.has() ? 2 : 1;
      for (const auto &ds : snap.uploadDatasets)
        if (!ds.typeId.isEmpty() && !ds.typeCode.isEmpty()) typeIdToCode.insert(ds.typeId, ds.typeCode);
    });
    QTRY_VERIFY_WITH_TIMEOUT(*authed != 0, 60000);
    QVERIFY2(*authed == 1, qPrintable(authErr->message));

    QDir dir(m_dir.filePath(QStringLiteral("hy-all-real")));
    QVERIFY(dir.mkpath("."));
    const QString projPath = dir.filePath(QStringLiteral("hy-all-upload.qgz"));
    QVERIFY2(createProjectAt(projPath), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    PaleoGeoreference geo32650;
    geo32650.kind = QStringLiteral("crs");
    geo32650.sourceCrs = QStringLiteral("EPSG:32650");
    geo32650.targetCrs = QStringLiteral("EPSG:4326");
    m_ctx->projectSvc()->setGeoreference(geo32650);
    m_ctx->importSvc()->setGeoreference(geo32650);
    QVERIFY(m_ctx->projectSvc()->writeProject());

    if (capture) {
      openVdbConnectionDialog(wf, m_win);
      VdbConnectionDialog *connDlg = nullptr;
      QTRY_VERIFY((connDlg = m_win->findChild<VdbConnectionDialog *>()) != nullptr);
      connDlg->resize(660, 480);
      auto *verifyBtn = connDlg->findChild<QPushButton *>("vdbVerifyButton");
      QVERIFY(verifyBtn);
      verifyBtn->click();
      auto *errLabel = connDlg->findChild<QLabel *>("vdbDialogError");
      QTRY_VERIFY_WITH_TIMEOUT(errLabel && errLabel->property("vdbMessageKind").toInt() == 2, 30000);
      saveShot(connDlg, QStringLiteral("vdb_v2_01_connection.png"));
      if (auto *cancelBtn = connDlg->findChild<QPushButton *>("vdbCancelButton")) cancelBtn->click();
      collectDialogs();
    }

    // 1. 原生井头、单井 XML 与时深表：导入真实外部工区井坐标、HZ19-1-1A.xml 与 Merge_TDR（只读）
    const QString headPath = QDir(hyRoot).filePath(QStringLiteral("单井-井坐标/井坐标"));
    const QString xml1911Path = QDir(hyRoot).filePath(QStringLiteral("单井数据/HZ19-1-1A.xml"));
    const QString tdrPath = QDir(hyRoot).filePath(QStringLiteral("时深转换/03_整理/Merge_TDR"));
    QVERIFY2(QFileInfo::exists(headPath), qPrintable(headPath));
    paleo::data::ImportReport headReport;
    QString impErr;
    QVERIFY2(paleo::area_model::importFileWithCrs(
                 m_ctx->importSvc()->catalog()->projectDir(), headPath, headReport, &impErr, {}, {},
                 QStringLiteral("EPSG:32650"), QStringLiteral("m")),
             qPrintable(impErr));
    if (QFileInfo::exists(xml1911Path)) {
      paleo::data::ImportReport xmlReport;
      QString xmlErr;
      const bool xmlOk = paleo::area_model::importFileWithCrs(
          m_ctx->importSvc()->catalog()->projectDir(), xml1911Path, xmlReport, &xmlErr, {}, {},
          QStringLiteral("EPSG:32650"), QStringLiteral("m"));
      qInfo() << "HY area_model HZ19-1-1A.xml ok=" << xmlOk << "imported=" << xmlReport.imported
              << "err=" << xmlErr;
    }
    if (QFileInfo::exists(tdrPath)) {
      paleo::data::ImportReport tdrReport;
      QString tdrErr;
      const bool tdrOk = paleo::area_model::importFileWithCrs(
          m_ctx->importSvc()->catalog()->projectDir(), tdrPath, tdrReport, &tdrErr, {}, {},
          QStringLiteral("EPSG:32650"), QStringLiteral("m"));
      qInfo() << "HY area_model Merge_TDR ok=" << tdrOk << "imported=" << tdrReport.imported
              << "err=" << tdrErr;
    }
    QVERIFY2(registerAreaWells(*m_ctx->importSvc()->catalog(), &impErr), qPrintable(impErr));
    QVERIFY2(registerAreaSources(*m_ctx->importSvc()->catalog(), &impErr), qPrintable(impErr));

    auto *cat = m_ctx->importSvc()->catalog();
    auto findWellId = [cat](const QString &name) -> QString {
      for (const auto &e : cat->entities(QStringLiteral("well")))
        if (e.name == name) return e.id;
      return {};
    };
    const QString hz1911Id = findWellId(QStringLiteral("HZ19-1-1A"));
    const QString hz2581Id = findWellId(QStringLiteral("HZ25-8-1"));
    QVERIFY2(!hz1911Id.isEmpty(), "HZ19-1-1A must exist from real 井坐标");
    QVERIFY2(!hz2581Id.isEmpty(), "HZ25-8-1 must exist from real 井坐标");

    auto importNativeTable = [&](const QString &fileName, const QByteArray &bytes,
                                 const QString &forceType, const QString &targetWellId) {
      const QString tmpPath = dir.filePath(fileName);
      QFile tf(tmpPath);
      QVERIFY(tf.open(QIODevice::WriteOnly | QIODevice::Truncate));
      QVERIFY(tf.write(bytes) == bytes.size());
      tf.close();
      DataImportService::ImportOptions opts;
      opts.forceType = forceType;
      opts.targetWellId = targetWellId;
      QString err;
      const QString aid = m_ctx->importSvc()->importProjectFile(tmpPath, opts, &err);
      QVERIFY2(!aid.isEmpty(), qPrintable(fileName + QStringLiteral(": ") + err));
    };

    auto loadJsonArray = [&](const QString &fileName) -> QJsonArray {
      QFile f(QDir(fxDir).filePath(fileName));
      if (!f.open(QIODevice::ReadOnly)) return {};
      return QJsonDocument::fromJson(f.readAll()).array();
    };

    // 2. 原生 VDB_3 由上方真实 HZ19-1-1A.xml 经 Data_service 写入工区模型；
    //    此处补充 XJ24-3-B1 113 测站真实陀螺测斜（VDB_4）并挂载到 HZ19-1-1A。
    {
      const QJsonArray arr = loadJsonArray(QStringLiteral("vdb4_xj24_3_b1.json"));
      QVERIFY(arr.size() >= 100);
      QVector<paleo::io::vdbrecords::SurveyStation> stations;
      for (const auto &v : arr) {
        const QJsonObject o = v.toObject();
        paleo::io::vdbrecords::SurveyStation st;
        st.wellName = QStringLiteral("HZ19-1-1A"); // 挂到已定位真实井以走原生井斜上传链
        st.md = o.value(QStringLiteral("MD")).toDouble();
        st.incl = o.value(QStringLiteral("INCL")).toDouble();
        st.azim = o.value(QStringLiteral("AZIM")).toDouble();
        stations.append(st);
      }
      importNativeTable(QStringLiteral("xj24_3_b1_deviation.dat"),
                        paleo::io::vdbrecords::surveyTable(QStringLiteral("HZ19-1-1A"), stations),
                        QStringLiteral("well_deviation"), hz1911Id);
    }

    // 3. 原生 VDB_16 由上方真实 Merge_TDR 经 Data_service 写入工区模型；确认时间口径后可读取。
    {
      QString tdSemErr;
      const bool confirmed = m_ctx->projectData()->confirmTimeDepthSemantics(
          hz1911Id, QStringLiteral("ms"), QStringLiteral("TWT"), QStringLiteral("MSL"), false, &tdSemErr);
      qInfo() << "HZ19-1-1A confirmTimeDepthSemantics:" << confirmed << tdSemErr;
      const auto tops = m_ctx->projectData()->topsFor(hz1911Id);
      const auto td = m_ctx->projectData()->tdTableFor(hz1911Id);
      qInfo() << "HZ19-1-1A native probe: tops=" << tops.size() << "td=" << td.size()
              << "tdErr=" << m_ctx->projectData()->lastError();
    }

    // 5. 原生 VDB_5（真实 5.06 MB LAS 2.0：HZ2581MAIN.las，只读外链）
    {
      const QString lasPath = QDir(hyRoot).filePath(QStringLiteral("岩心/HZ25-8-2井沉积相与储层特征描述/深圳/HZ2581MAIN.las"));
      QVERIFY2(QFileInfo::exists(lasPath), qPrintable(lasPath));
      DataImportService::ImportOptions opts;
      opts.forceType = QStringLiteral("well_log");
      opts.targetWellId = hz2581Id;
      opts.linkExternal = true;
      QString err;
      const QString aid = m_ctx->importSvc()->importProjectFile(lasPath, opts, &err);
      QVERIFY2(!aid.isEmpty(), qPrintable(err));
    }

    // 6. 全部 24 项扩展真实资产 + 3 项规范禁传资产（只读外链；禁传样本落独立临时副本避免内容哈希去重碰撞）
    auto makeUniqueBlockedCopy = [&](const QString &srcName, const QString &dstName,
                                     const QByteArray &tag) -> QString {
      QFile in(QDir(fxDir).filePath(srcName));
      if (!in.open(QIODevice::ReadOnly)) return {};
      QByteArray bytes = in.readAll();
      bytes.append(tag);
      const QString dst = dir.filePath(dstName);
      QFile out(dst);
      if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate) || out.write(bytes) != bytes.size()) return {};
      return dst;
    };
    const QString b308 = makeUniqueBlockedCopy(QStringLiteral("vdb2208_t72_polygon.geojson"),
                                               QStringLiteral("blocked_308.geojson"), QByteArrayLiteral("\n "));
    const QString b314 = makeUniqueBlockedCopy(QStringLiteral("vdb316_t72_2d_depth.json"),
                                               QStringLiteral("blocked_314.json"), QByteArrayLiteral("\n "));
    const QString b504 = makeUniqueBlockedCopy(QStringLiteral("vdb17_hz25_8_2.json"),
                                               QStringLiteral("blocked_504.json"), QByteArrayLiteral("\n "));

    auto registerExtAsset = [&](const QString &absPath, const QString &forceType,
                                const QString &typeCode, const QString &displayName) -> QString {
      if (!QFileInfo::exists(absPath)) return {};
      DataImportService::ImportOptions opts;
      opts.forceType = forceType;
      opts.linkExternal = true;
      opts.displayName = displayName;
      QString err;
      const QString aid = m_ctx->importSvc()->importProjectFile(absPath, opts, &err);
      if (aid.isEmpty()) { qWarning("registerExtAsset failed for %s: %s", qPrintable(typeCode), qPrintable(err)); return {}; }
      const auto ver = cat->currentVersion(aid);
      const QVariantMap extra{{QStringLiteral("vdb"), QVariantMap{{QStringLiteral("typeCode"), typeCode}}}};
      if (!cat->updateVersionExtra(ver.id, extra, &err)) {
        qWarning("updateVersionExtra failed for %s: %s", qPrintable(typeCode), qPrintable(err));
        return {};
      }
      return aid;
    };

    struct ExtSpec { const char *file; const char *type; const char *code; const char *name; };
    const QVector<ExtSpec> extSpecs = {
        {"vdb6_hz26_6_7.json", "vdb_table", "VDB_6", "HZ26-6-7 旋转井壁取心"},
        {"vdb7_xj24_3_b1.json", "vdb_table", "VDB_7", "XJ24-3-B1 取心统计"},
        {"vdb8_xj24_3_b1.json", "vdb_table", "VDB_8", "XJ24-3-B1 测井综合解释"},
        {"vdb10_hz19_6_21d.json", "vdb_table", "VDB_10", "HZ19-6-21d 岩心描述"},
        {"vdb11_xj24_3_b1.json", "vdb_table", "VDB_11", "XJ24-3-B1 常规岩心物性"},
        {"vdb15_hz19_1_1a.json", "vdb_table", "VDB_15", "HZ19-1-1A 录井综合岩性"},
        {"vdb17_hz25_8_2.json", "vdb_table", "VDB_17", "HZ25-8-2 单井沉积相"},
        {"vdb18_cuttings.json", "vdb_table", "VDB_18", "HZ19-6-7d 岩屑描述"},
        {"vdb2034_xj24_3_b1.json", "vdb_table", "VDB_2034", "XJ24-3-B1 压汞毛管压力"},
        {"vdb2205_lithology.json", "vdb_table", "VDB_2205", "HZ19-1-1A 岩性"},
        {"vdb2206_oilwater.json", "vdb_table", "VDB_2206", "XJ24-3-B1 油水解释"},
        {"vdb2216_oilprop.json", "vdb_table", "VDB_2216", "XJ24-3-B1 原油性质"},
        {"vdb301_t72_fault_3d_time.json", "fault", "VDB_301", "T72_Fault_Time_3D"},
        {"vdb302_t72_fault_3d_depth.json", "fault", "VDB_302", "T72_Fault_Depth_3D"},
        {"vdb303_t72_fault_2d_time.json", "fault", "VDB_303", "T72_Fault_Time_2D"},
        {"vdb304_t72_fault_2d_depth.json", "fault", "VDB_304", "T72_Fault_Depth_2D"},
        {"vdb305_t72_time.grid", "horizon", "VDB_305", "T72_Time_Grid"},
        {"vdb306_t72_depth.grid", "horizon", "VDB_306", "T72_Depth_Grid"},
        {"vdb313_raw_charisma", "horizon", "VDB_313", "T72_Charisma_3D"},
        {"vdb315_t72_2d_time.json", "horizon", "VDB_315", "T72_2D_IL1260_Time"},
        {"vdb316_t72_2d_depth.json", "horizon", "VDB_316", "T72_2D_IL1260_Depth"},
        {"vdb2208_t72_polygon.geojson", "geojson", "VDB_2208", "T72_FaultPolygon"},
        {"vdb2067_xj30_subvolume.sgy", "seismic", "VDB_2067", "023_XJ30_Subvolume"},
        {"vdb2268_xj30_wavelet.json", "wavelet", "VDB_2268", "023_XJ30_StatWavelet_4ms"},
    };
    for (const auto &sp : extSpecs) {
      const QString aid = registerExtAsset(QDir(fxDir).filePath(QString::fromLatin1(sp.file)),
                                           QString::fromLatin1(sp.type),
                                           QString::fromLatin1(sp.code), QString::fromUtf8(sp.name));
      QVERIFY2(!aid.isEmpty(), sp.code);
    }
    QVERIFY2(!registerExtAsset(b308, QStringLiteral("geojson"), QStringLiteral("VDB_308"),
                               QStringLiteral("T72_FaultPolygon_308")).isEmpty(), "VDB_308");
    QVERIFY2(!registerExtAsset(b314, QStringLiteral("horizon"), QStringLiteral("VDB_314"),
                               QStringLiteral("T72_Depth_3D_Blocked")).isEmpty(), "VDB_314");
    QVERIFY2(!registerExtAsset(b504, QStringLiteral("vdb_table"), QStringLiteral("VDB_504"),
                               QStringLiteral("HZ25-8-2_SedimentaryFacies")).isEmpty(), "VDB_504");

    // 7. 重新绑定 workflow，核对禁传拦截与 29 个可上传数据集编码齐备
    wf->setProject(m_ctx->projectData(), cat, true, QStringLiteral("EPSG:32650"), 0, &geo32650);
    const auto listRes = wf->listUploadable();
    QVERIFY2(listRes.hasValue(), qPrintable(listRes.message()));
    const auto uploadable = listRes.value();

    QSet<QString> blockedCodes;
    QSet<QString> selectedCodes;
    QVector<VdbExchangeWorkflow::Uploadable> chosen;
    int headCount = 0;
    const QStringList preferredHeads = {QStringLiteral("HZ19-1-1A"), QStringLiteral("HZ19-2-1"),
                                        QStringLiteral("HZ19-3-2"), QStringLiteral("HZ19-6-1D"),
                                        QStringLiteral("HZ19-6-9D"), QStringLiteral("HZ25-8-1")};
    for (const auto &u : uploadable) {
      if ((u.dataset == QLatin1String("VDB_308") || u.dataset == QLatin1String("VDB_314") ||
           u.dataset == QLatin1String("VDB_504")) && u.wellId.startsWith(QLatin1String("asset:"))) {
        QVERIFY2(!u.available && !u.reason.isEmpty(), qPrintable(u.dataset + QStringLiteral(" must be blocked")));
        blockedCodes.insert(u.dataset);
        continue;
      }
      if (!u.available) continue;
      if (u.dataset == QLatin1String("VDB_1")) {
        if (preferredHeads.contains(u.wellName) && headCount < 6) {
          chosen.append(u); ++headCount; selectedCodes.insert(u.dataset);
        }
        continue;
      }
      if (u.dataset == QLatin1String("VDB_3") || u.dataset == QLatin1String("VDB_4") ||
          u.dataset == QLatin1String("VDB_16")) {
        if (u.wellId == hz1911Id && !selectedCodes.contains(u.dataset)) {
          chosen.append(u); selectedCodes.insert(u.dataset);
        }
        continue;
      }
      if (u.dataset == QLatin1String("VDB_5")) {
        if (u.wellId == hz2581Id && !selectedCodes.contains(u.dataset)) {
          chosen.append(u); selectedCodes.insert(u.dataset);
        }
        continue;
      }
      if (!selectedCodes.contains(u.dataset)) {
        chosen.append(u); selectedCodes.insert(u.dataset);
      }
    }
    QCOMPARE(blockedCodes.size(), 3);
    const QStringList expectedCodes = {
        "VDB_1", "VDB_3", "VDB_4", "VDB_5", "VDB_6", "VDB_7", "VDB_8", "VDB_10", "VDB_11",
        "VDB_15", "VDB_16", "VDB_17", "VDB_18", "VDB_2034", "VDB_2205", "VDB_2206", "VDB_2216",
        "VDB_301", "VDB_302", "VDB_303", "VDB_304", "VDB_305", "VDB_306", "VDB_313", "VDB_315",
        "VDB_316", "VDB_2208", "VDB_2067", "VDB_2268"};
    for (const QString &code : expectedCodes) {
      if (!selectedCodes.contains(code)) {
        for (const auto &u : uploadable)
          if (u.dataset == code && (u.wellId == hz1911Id || u.wellId == hz2581Id || u.wellId.startsWith(QLatin1String("asset:"))))
            qWarning() << "MISSING CODE DETAIL:" << u.dataset << u.wellName << "available=" << u.available << "reason=" << u.reason;
      }
      QVERIFY2(selectedCodes.contains(code), qPrintable(QStringLiteral("missing uploadable code: ") + code));
    }
    QCOMPARE(selectedCodes.size(), 29);

    const auto prep = wf->prepareUpload(chosen);
    QVERIFY2(prep.items.size() == chosen.size(), qPrintable(prep.refused.join(QStringLiteral("; "))));

    // 8. 打开真实上传对话框、工程选择、编辑弹窗、多文件预览、4 线程批量上传进度与传输记录
    showUploadPage();
    uploadDialog()->resize(1380, 840);
    QCoreApplication::processEvents();
    auto *page = uploadPage();
    page->setLocalUploadable(prep);
    if (capture) {
      if (auto *picker = openPicker()) {
        picker->resize(860, 640);
        if (auto *search = picker->findChild<QLineEdit *>("vdbPickerSearch"))
          search->setText(QStringLiteral("HZ19-1-1A"));
        QCoreApplication::processEvents();
        saveShot(picker, QStringLiteral("vdb_v2_20_upload_picker.png"));
        dismissPicker(picker);
      }
    }
    page->setItems(prep.items);
    QCoreApplication::processEvents();

    // 在 UI 编辑弹窗为 HZ19-1-1A 分层补填层底 MD = 4452.1
    const int stratRow = stratificationRow();
    QVERIFY(stratRow >= 0);
    {
      auto *table = page->findChild<QTableWidget *>("vdbUploadTable");
      auto *editBtn = qobject_cast<QPushButton *>(table->cellWidget(stratRow, 10));
      QVERIFY(editBtn);
      editBtn->click();
      VdbUploadEditDialog *dlg = nullptr;
      QTRY_VERIFY((dlg = uploadDialog()->findChild<VdbUploadEditDialog *>()) != nullptr);
      auto *md = dlg->findChild<QLineEdit *>("vdbEditBottomMd");
      QVERIFY(md);
      md->setText(QStringLiteral("4452.1"));
      saveShot(dlg, QStringLiteral("vdb_v2_21_upload_edit.png"));
      dlg->accept();
      QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }
    QTRY_VERIFY(page->findChild<QPushButton *>("vdbSubmitButton")->isEnabled());
    saveShot(uploadDialog(), QStringLiteral("vdb_v2_07_upload_ready.png"));

    // 全量多文件预览（验证 34 条全部 ok）
    const auto previews = wf->previewUploads(page->checkedItems());
    QCOMPARE(previews.size(), prep.items.size());
    for (const auto &pv : previews)
      QVERIFY2(pv.ok, qPrintable(pv.name + QStringLiteral(": ") + pv.error));
    if (capture) {
      VdbPreviewDialog pvDlg(uploadDialog());
      pvDlg.resize(1040, 660);
      pvDlg.setFiles(previews);
      pvDlg.show();
      QCoreApplication::processEvents();
      saveShot(&pvDlg, QStringLiteral("vdb_v2_08_upload_preview.png"));
      pvDlg.close();
    }

    // 4 并发批量上传并抓取运行态与完成态进度框（禁止在槽内嵌套 qWait）
    bool capturedRunning = false;
    QVector<VdbBatchProgressSnapshot> ulSnaps;
    const auto batchConn = connect(wf, &VdbExchangeWorkflow::uploadBatchProgress, this,
                                   [&](const VdbBatchProgressSnapshot &snap) {
                                     ulSnaps.append(snap);
                                     if (capture && !capturedRunning && !snap.finished && snap.succeeded < snap.total) {
                                       int active = 0, waiting = 0;
                                       for (const auto &it : snap.items) {
                                         if (it.phase == VdbBatchPhase::Transferring ||
                                             it.phase == VdbBatchPhase::Submitting ||
                                             it.phase == VdbBatchPhase::Converting)
                                           ++active;
                                         else if (it.phase == VdbBatchPhase::Waiting)
                                           ++waiting;
                                       }
                                       if (active >= 2 && waiting >= 1) {
                                         if (auto *bd = m_win->findChild<VdbBatchProgressDialog *>("vdbBatchUploadDialog")) {
                                           if (bd->isVisible()) {
                                             const QPixmap pm = bd->grab();
                                             if (!pm.isNull() && pm.save(QDir(captureDir).filePath(
                                                                     QStringLiteral("vdb_v2_09_upload_batch_running.png"))))
                                               capturedRunning = true;
                                           }
                                         }
                                       }
                                     }
                                   });
    const auto batchGuard = qScopeGuard([batchConn] { QObject::disconnect(batchConn); });

    QElapsedTimer batchTimer;
    batchTimer.start();
    auto round = std::make_shared<UploadRound>();
    submitUpload(round);
    const qint64 batchMs = batchTimer.elapsed();
    QCOMPARE(round->results.size(), prep.items.size());
    for (const auto &r : round->results)
      QVERIFY2(r.outcome == VdbUploadOutcome::Succeeded, qPrintable(r.wellName + QStringLiteral(": ") + r.message));
    QVERIFY(!ulSnaps.isEmpty() && ulSnaps.last().finished);
    QCOMPARE(ulSnaps.last().concurrency, kDefaultTransferConcurrency);
    if (capture) {
      if (auto *bd = m_win->findChild<VdbBatchProgressDialog *>("vdbBatchUploadDialog")) {
        saveShot(bd, QStringLiteral("vdb_v2_10_upload_batch_done.png"));
        bd->close();
      }
      saveShot(uploadDialog(), QStringLiteral("vdb_v2_11_upload_done.png"));
    }

    // 9. 可选：4.08 GB 真实 023_XJ30_2000_4500_Interpolated.sgy 195 分片流式上传
    qint64 fullSegyParts = 0;
    qint64 fullSegyMs = 0;
    if (runFullSegy) {
      const QString fullSegyPath = QDir(hyRoot).filePath(QStringLiteral("bj_hxn/023_XJ30_2000_4500_Interpolated.sgy"));
      QVERIFY2(QFileInfo::exists(fullSegyPath), qPrintable(fullSegyPath));
      const qint64 fullSize = QFileInfo(fullSegyPath).size();
      QCOMPARE(fullSize, 4083937216LL);
      DataImportService::ImportOptions opts;
      opts.forceType = QStringLiteral("seismic");
      opts.linkExternal = true;
      opts.displayName = QStringLiteral("023_XJ30_2000_4500_Interpolated_Full");
      QString err;
      const QString aid = m_ctx->importSvc()->importProjectFile(fullSegyPath, opts, &err);
      QVERIFY2(!aid.isEmpty(), qPrintable(err));
      const auto ver = cat->currentVersion(aid);
      const QVariantMap extra{{QStringLiteral("vdb"), QVariantMap{{QStringLiteral("typeCode"), QStringLiteral("VDB_2067")}}}};
      QVERIFY2(cat->updateVersionExtra(ver.id, extra, &err), qPrintable(err));
      VdbExchangeWorkflow::Uploadable fullEntry;
      fullEntry.wellId = QStringLiteral("asset:") + aid;
      fullEntry.wellName = QStringLiteral("023_XJ30_2000_4500_Interpolated_Full");
      fullEntry.dataset = QStringLiteral("VDB_2067");
      fullEntry.displayName = fullEntry.wellName + QStringLiteral(" (VDB_2067)");
      fullEntry.available = true;
      const auto fullPrep = wf->prepareUpload({fullEntry});
      QCOMPARE(fullPrep.items.size(), 1);
      QElapsedTimer pvTimer;
      pvTimer.start();
      const auto pv = wf->previewUpload(fullPrep.items.first());
      QVERIFY2(pv.hasValue(), qPrintable(pv.message()));
      QVERIFY(pv.value().contains(QStringLiteral("dt: 4000 us")));
      QVERIFY(pv.value().contains(QStringLiteral("samples/trace: 626")));
      QVERIFY2(pvTimer.elapsed() < 5000, "4.08 GB SEG-Y preview must read header only");

      QVector<VdbUploadResult> segyRes;
      int segyDone = 0;
      const auto segyConn = connect(wf, &VdbExchangeWorkflow::uploadFinished, this,
                                    [&](qint64, const QVector<VdbUploadResult> &r) { segyRes = r; ++segyDone; });
      const auto segyGuard = qScopeGuard([segyConn] { QObject::disconnect(segyConn); });
      QElapsedTimer segyTimer;
      segyTimer.start();
      QVERIFY(wf->upload(fullPrep.items, {}, {}, true) > 0);
      QTRY_COMPARE_WITH_TIMEOUT(segyDone, 1, 900000);
      fullSegyMs = segyTimer.elapsed();
      QCOMPARE(segyRes.size(), 1);
      QVERIFY2(segyRes.first().outcome == VdbUploadOutcome::Succeeded, qPrintable(segyRes.first().message));

      // 验证模拟器 SQLite 分片任务与 195 个分片
      const QString dbName = QStringLiteral("hy-all-segy-audit");
      {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), dbName);
        db.setDatabaseName(simulator.stateDatabase());
        db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral(
            "SELECT size, merged, (SELECT COUNT(*) FROM parts p WHERE p.id=t.id) "
            "FROM tasks t ORDER BY size DESC LIMIT 1")));
        QVERIFY(q.next());
        QCOMPARE(q.value(0).toLongLong(), 4083937216LL);
        QCOMPARE(q.value(1).toInt(), 1);
        fullSegyParts = q.value(2).toLongLong();
        QCOMPARE(fullSegyParts, 195LL);
        db.close();
      }
      QSqlDatabase::removeDatabase(dbName);
    }

    if (capture && runFullSegy) {
      if (auto *tbl = uploadRecordsTable()) {
        if (auto *dirBox = recordsPage()->findChild<QComboBox *>("vdbRecordsDirection"))
          dirBox->setCurrentIndex(0); // 全部
        recordsDialog()->resize(1240, 720);
        QCoreApplication::processEvents();
        saveShot(recordsDialog(), QStringLiteral("vdb_v2_12_transfers.png"));
      }
    }

    // 10. 模拟器全量审计：零失败，全部 29 个 VDB 编码 SUCCESS
    int failedCount = 0;
    QSet<QString> okCodes;
    {
      const QString dbName = QStringLiteral("hy-all-final-audit");
      {
        auto db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), dbName);
        db.setDatabaseName(simulator.stateDatabase());
        db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
        QVERIFY(db.open());
        QSqlQuery q(db);
        QVERIFY(q.exec(QStringLiteral(
            "SELECT l.type, c.state FROM logs l JOIN conversion_results c ON c.log_id=l.id "
            "WHERE l.direction='up'")));
        while (q.next()) {
          const QString rawType = q.value(0).toString();
          const QString code = typeIdToCode.value(rawType, rawType);
          const QString st = q.value(1).toString();
          if (st == QLatin1String("SUCCESS")) okCodes.insert(code);
          else ++failedCount;
        }
        db.close();
      }
      QSqlDatabase::removeDatabase(dbName);
    }
    QCOMPARE(failedCount, 0);
    for (const QString &code : expectedCodes)
      QVERIFY2(okCodes.contains(code), qPrintable(QStringLiteral("missing SUCCESS in simulator: ") + code));
    qInfo() << "HY_ALL_UPLOAD_SUMMARY"
            << "items=" << prep.items.size()
            << "codes=" << okCodes.size()
            << "blocked=" << blockedCodes.size()
            << "batchMs=" << batchMs
            << "capturedRunning=" << capturedRunning
            << "fullSegyParts=" << fullSegyParts
            << "fullSegyMs=" << fullSegyMs;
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
