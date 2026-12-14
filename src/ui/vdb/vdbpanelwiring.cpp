// 层：视图
#include "vdbpanelwiring.h"
#include "vdbdownloadpage.h"
#include "vdberrortext.h"
#include "vdbexchangepanel.h"
#include "vdbpreviewdialog.h"
#include "vdbprojectpicker.h"
#include "vdbreceiverdialog.h"
#include "vdbtransferspage.h"
#include "vdbuploadpage.h"

#include <QFileInfo>
#include <QPointer>
#include <QUrl>

#include <algorithm>
#include <limits>
#include <memory>

#include "../../services/vdbtransferstore.h"

namespace paleo::vdb {
namespace {

bool sameSelection(const VdbLastSelection &a, const VdbLastSelection &b) {
  return a.source == b.source && a.package == b.package && a.workArea == b.workArea && a.object == b.object;
}

// 接线状态：挂在面板下、与它同寿命。所有回调先查两端是否还活着，再动手。
class VdbPanelWiring final : public QObject {
public:
  VdbPanelWiring(VdbExchangePanel *panel, VdbExchangeWorkflow *workflow, const VdbPanelHost &host)
      : QObject(panel), m_panel(panel), m_workflow(workflow), m_host(host) {
    auto *page = panel->downloadPage();
    connect(panel, &VdbExchangePanel::shown, this, &VdbPanelWiring::connectIfIdle);
    connect(page, &VdbDownloadPage::filtersChanged, this, &VdbPanelWiring::query);
    connect(page, &VdbDownloadPage::downloadRequested, this, &VdbPanelWiring::download);
    connect(page, &VdbDownloadPage::locateRequested, this, [this](const QString &assetId) {
      if (m_host.locate) m_host.locate(assetId);
    });
    connect(workflow, &VdbExchangeWorkflow::settingsChanged, this, &VdbPanelWiring::reconnect);
    connect(workflow, &VdbExchangeWorkflow::downloadFinished, this, &VdbPanelWiring::settle);
    connect(workflow, &VdbExchangeWorkflow::projectChanged, this, &VdbPanelWiring::projectChanged);
    connect(workflow, &VdbExchangeWorkflow::transfersChanged, this, &VdbPanelWiring::syncTransfers);
    connect(workflow, &VdbExchangeWorkflow::uploadFinished, this, &VdbPanelWiring::uploadSettled);
    connect(panel, &VdbExchangePanel::pageChanged, this, &VdbPanelWiring::pageChanged);
    // 上传页只发意图：挑数据、选接收人、预览、提交都在这里转成编排调用。
    auto *upload = panel->uploadPage();
    connect(upload, &VdbUploadPage::pickRequested, this, &VdbPanelWiring::pick);
    connect(upload, &VdbUploadPage::receiversRequested, this, &VdbPanelWiring::pickReceivers);
    connect(upload, &VdbUploadPage::previewRequested, this, &VdbPanelWiring::preview);
    connect(upload, &VdbUploadPage::uploadRequested, this, &VdbPanelWiring::upload);
    // 传输记录页的三个动作（设计 §5.5）：在途的取消，停住的接着走，结果待核对的按用户的核对结果办。
    auto *records = panel->recordsPage();
    connect(records, &VdbTransferRecordsPage::cancelRequested, this, &VdbPanelWiring::cancelTransfer);
    connect(records, &VdbTransferRecordsPage::retryRequested, this, &VdbPanelWiring::retryTransfer);
    connect(records, &VdbTransferRecordsPage::reviewRequested, this, &VdbPanelWiring::reviewTransfer);
    // 面板还没显示时也要是对的：工程开合、已有的传输记录在第一次显示之前就可能变过。
    projectChanged();
  }

private:
  // 一轮查询：每个对象类型一条，全部到齐后按发出顺序合并。
  struct Batch {
    int round = 0;
    int pending = 0;
    int pageCount = 0;       // 各查询页数的最大值
    bool mayHaveMore = false; // 平台没给总数，但有查询的页是满的
    VdbError failed;
    QVector<int> sizes;
    QVector<QVector<VdbResource>> parts;
  };

  // 工程开合或元数据更新：面板按新工程走。换工程时上一个工程的结果不能留——否则“定位”会带着
  // 上一个工程的资产号去选；存储关着（没有工程）就等于没有传输记录。
  void projectChanged() {
    if (!m_panel) return;
    // 工程关了：开着的工程选择是上一个工程的名单，收掉——它挂在面板下，不随面板收起，会一个人留在屏幕上。
    if (m_picker && (!m_workflow || !m_workflow->hasProject())) m_picker->close();
    m_panel->downloadPage()->resetResults();
    if (m_workflow)
      m_panel->setProjectOpen(m_workflow->hasProject(), m_workflow->projectHasGeoreference(),
                              m_workflow->projectCrs());
    if (m_panel->uploadPageActive()) refreshUploadable();
    syncTransfers();
  }

  // 上传页打开时才去读工程里能传的数据（读井、测井文件要花时间；没打开过就不读）。
  void pageChanged() {
    if (m_panel && m_panel->uploadPageActive()) refreshUploadable();
  }

  void refreshUploadable() {
    if (!m_panel || !m_workflow) return;
    QVector<VdbUploadable> uploadable;
    const VdbError error = m_workflow->listUploadable(&uploadable);
    m_panel->uploadPage()->setUploadable(uploadable, error.message);
  }

  // 资源表的状态列取自当前工程的下载传输记录（设计 §5.2、§5.3-7）；传输记录页、上传清单的状态格、页签上的
  // 记录数取自当前工程的全部记录。存储开着还不够：关工程时记录写不进盘，存储为了不丢唯一副本仍开着——
  // 那时没有工程，记录不属于任何工程，不展示。
  void syncTransfers() {
    if (!m_panel) return;
    QVector<VdbTransferRecord> downloads, all, uploads;
    QStringList inFlight; // 此刻有作业带着的记录号：记录页上这些行给“取消”
    if (m_workflow && m_workflow->hasProject() && m_workflow->store() && m_workflow->store()->isOpen()) {
      for (const VdbTransferRecord &record : m_workflow->store()->records()) {
        all.append(record);
        if (record.direction == VdbDirection::Download && !record.resourceId.isEmpty()) downloads.append(record);
        if (record.direction == VdbDirection::Upload) uploads.append(record);
        if (m_workflow->jobOfTransfer(record.id) > 0) inFlight.append(record.id);
      }
    }
    m_panel->downloadPage()->setTransfers(downloads);
    m_panel->recordsPage()->setTransfers(all, inFlight);
    m_panel->uploadPage()->setTransfers(uploads);
    m_panel->setTransferCount(int(all.size()));
  }

  // 首次显示才连平台（入口默认关闭，不能在应用启动时就去取票）；目录在途时不重复发。
  void connectIfIdle() {
    if (!m_workflow || !m_panel || m_connected || m_catalogInFlight) return;
    m_catalogInFlight = true;
    m_reloadWanted = false;
    syncBusy();
    const auto done = [alive = QPointer<VdbPanelWiring>(this)](const VdbCatalogSnapshot &snapshot,
                                                               const VdbError &error) {
      if (alive) alive->catalogLoaded(snapshot, error);
    };
    const qint64 id = m_workflow->loadCatalog(done);
    if (id <= 0 && m_catalogInFlight)
      catalogLoaded({}, {VdbErrorKind::Configuration, QStringLiteral("VDB 引擎未接受作业")});
  }

  void reconnect() {
    m_connected = false;
    m_reloadWanted = true;
    connectIfIdle();
  }

  void catalogLoaded(const VdbCatalogSnapshot &snapshot, const VdbError &error) {
    m_catalogInFlight = false;
    if (!m_panel) return;
    syncBusy();
    if (m_reloadWanted) { // 读取期间设置变过：这份目录作废，重读一次
      connectIfIdle();
      return;
    }
    m_connected = !error.has();
    if (error.has()) {
      // 失败一律不弹窗（设计 §8）：原因写在连接条上，资源表清空。
      m_panel->downloadPage()->showError(QString());
      m_panel->setConnected(false, {}, {}, vdbErrorText(error));
      return;
    }
    const QString baseUrl = m_workflow ? m_workflow->settings().baseUrl : QString();
    m_receivers = snapshot.receivers; // 接收人对话框的名单
    m_panel->setCatalog(snapshot);
    m_panel->setConnected(true, baseUrl.isEmpty() ? QString() : vdbEnvironmentName(QUrl(baseUrl)),
                         snapshot.loginName);
  }

  static VdbLastSelection remembered(const QVector<VdbResourceQuery> &queries) {
    VdbLastSelection last;
    last.source = queries.first().source;
    last.package = queries.first().packageId;
    last.workArea = queries.first().projectId;
    if (!queries.first().bos.isEmpty()) last.object = queries.first().bos.first();
    return last;
  }

  void query(const QVector<VdbResourceQuery> &queries) {
    if (!m_panel) return;
    ++m_round;
    if (queries.isEmpty()) { // 没有可查询的数据集：只清空表格，不问编排
      m_panel->downloadPage()->showError(QString());
      return;
    }
    if (!m_workflow) return;
    // 记住这轮筛选（设计 §4.6）。四个下拉没变（只是翻页、改勾数据集）就不重复写。
    const VdbLastSelection last = remembered(queries);
    if (m_host.remember) {
      m_host.remember(last);
    } else if (!m_rememberedOnce || !sameSelection(last, m_remembered)) {
      m_rememberedOnce = true;
      m_remembered = last;
      m_workflow->rememberLastSelection(last);
    }
    auto batch = std::make_shared<Batch>();
    batch->round = m_round;
    batch->pending = int(queries.size());
    batch->parts.resize(int(queries.size()));
    for (const VdbResourceQuery &query : queries) batch->sizes.append(query.size);
    for (int index = 0; index < queries.size(); ++index) {
      const auto done = [alive = QPointer<VdbPanelWiring>(this), batch, index](
          const QVector<VdbResource> &rows, qint64 total, const VdbError &error) {
        if (alive) alive->pageLoaded(batch, index, rows, total, error);
      };
      m_workflow->loadResources(queries.at(index), done);
    }
  }

  void pageLoaded(const std::shared_ptr<Batch> &batch, int index, const QVector<VdbResource> &rows,
                  qint64 total, const VdbError &error) {
    if (!m_panel || batch->round != m_round) return; // 不是最新一轮：丢弃
    batch->parts[index] = rows;
    // 每个查询各自分页：页数取各查询的最大值；平台没给总数时看这一页满不满。
    const int size = batch->sizes.value(index, 0);
    if (size > 0) {
      if (total > 0) {
        const qint64 pages = (total + size - 1) / size;
        batch->pageCount = std::max(batch->pageCount,
                                    int(std::min<qint64>(pages, std::numeric_limits<int>::max())));
      } else if (rows.size() >= size) {
        batch->mayHaveMore = true;
      }
    }
    if (error.has() && !batch->failed.has()) batch->failed = error;
    if (--batch->pending > 0) return;
    auto *page = m_panel->downloadPage();
    if (batch->failed.has()) { // 任何一条失败都按失败处理
      page->showError(vdbErrorText(batch->failed));
      return;
    }
    VdbDownloadPage::Page merged;
    merged.pageCount = batch->pageCount;
    merged.mayHaveMore = batch->mayHaveMore;
    for (const auto &part : batch->parts) merged.rows += part;
    page->setResources(merged);
  }

  void download(const VdbDownloadRequest &request) {
    if (!m_panel || !m_workflow) return;
    // -1 = 正在发起：作业在调用里同步完成时，settle 靠它认出是自己这一单。
    m_jobId = -1;
    const qint64 id = m_workflow->downloadAndImport(request);
    if (m_jobId == -1) m_jobId = id;
    syncTransfers(); // 记录已经登记：记录页上这几行现在给“取消”
    syncBusy();
  }

  void settle(qint64 jobId, const QVector<VdbDownloadResult> &results) {
    if (!m_panel) return;
    if (jobId > 0 && (jobId == m_jobId || m_jobId == -1)) m_jobId = 0;
    syncBusy();
    m_panel->downloadPage()->setResults(results);
    if (m_host.finished) m_host.finished(results);
  }

  // ---- 上传（设计 §5.4、§5.5、§5.7）----

  // 面板忙不忙：目录在途、从下载页发起的下载在途，或者编排里还有上传作业（记录页上重试、核对的也算）。
  bool busy() const {
    return m_catalogInFlight || m_jobId > 0 || (m_workflow && m_workflow->uploadBusy());
  }
  void syncBusy() {
    if (m_panel) m_panel->setBusy(busy(), QString());
  }

  // “从项目添加”：名单每次现读（选好之后工程可能变过）；工程选择同时只开一个，非模态。勾完的经
  // prepareUpload 展开成清单，带着预填值；已经传不了的进不了清单，原因写在清单上面。
  void pick() {
    if (!m_panel || !m_workflow) return;
    if (m_picker) { // 已经开着一个：挪到前面来，不叠第二个
      m_picker->raise();
      m_picker->activateWindow();
      return;
    }
    QVector<VdbUploadable> uploadable;
    const VdbError error = m_workflow->listUploadable(&uploadable);
    m_panel->uploadPage()->setUploadable(uploadable, error.message);
    m_picker = new VdbProjectPicker(m_panel);
    m_picker->setAttribute(Qt::WA_DeleteOnClose);
    m_picker->setUploadable(uploadable, error.message);
    connect(m_picker, &VdbProjectPicker::picked, this, [this](const QVector<VdbUploadable> &chosen) {
      if (!m_panel || !m_workflow) return;
      const auto preparation = m_workflow->prepareUpload(chosen);
      m_panel->uploadPage()->addItems(preparation.items, preparation.refused);
    });
    m_picker->open();
  }

  // “接收人…”：名单来自最近一次读到的目录，上次勾上的回填；选完经 setReceivers 推回页面。
  void pickReceivers(const QStringList &current) {
    if (!m_panel) return;
    auto *dialog = new VdbReceiverDialog(m_panel);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setReceivers(m_receivers, current);
    connect(dialog, &QDialog::accepted, this, [this, dialog] {
      if (m_panel) m_panel->uploadPage()->setReceivers(dialog->selected());
    });
    dialog->open();
  }

  // 预览：让编排把这一条将上传的文件生成到临时目录、取回开头。只读，不上传、不登记记录。
  void preview(const VdbUploadEntry &item) {
    if (!m_panel || !m_workflow) return;
    QString text;
    const VdbError error = m_workflow->previewUpload(item, &text);
    auto *dialog = new VdbPreviewDialog(m_panel);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    // 测井上传的就是那份文件（或由它转成的 LAS）；其余数据集在平台上是一份 JSON。
    const QString name = item.dataset == QLatin1String("VDB_5")
                             ? item.displayName
                             : item.displayName + QLatin1String(".json");
    dialog->setFile(name, text, error.message);
    dialog->open();
  }

  // 提交。页面已经确认过（设计 §14 U6）。清单里的条目从这一刻起归传输记录管：各行的阶段照着记录走，
  // 清单留到这一趟结束再清。
  void upload(const QVector<VdbUploadEntry> &items, const QString &receiverSoftware,
              const QStringList &receivers) {
    if (!m_panel || !m_workflow) return;
    m_pageRun = true;
    m_pageJob = -1; // -1 = 正在发起：作业在调用里同步结束时，uploadSettled 靠它认出是自己这一趟
    const qint64 id = m_workflow->upload(items, receiverSoftware, receivers, true);
    if (m_pageJob == -1) m_pageJob = id; // 0 = 没发出去：结果已经到过，或者排着马上到
    syncTransfers();
    syncBusy();
  }

  void uploadSettled(qint64 jobId, const QVector<VdbUploadResult> &results) {
    if (!m_panel) return;
    // 从清单提交的那一趟结束：清单清空，留一句结果。记录页上重试、核对起的作业不动清单。
    const bool own = m_pageRun && (jobId == m_pageJob || m_pageJob == -1);
    if (own) {
      m_pageRun = false;
      m_pageJob = 0;
    }
    syncTransfers();
    syncBusy();
    if (own) m_panel->uploadPage()->finishRun(results);
    if (m_host.uploaded) m_host.uploaded(results);
  }

  // 记录页：取消落到带着这条记录的作业上（下载、上传都是）。
  void cancelTransfer(const QString &transferId) {
    if (!m_workflow) return;
    const qint64 job = m_workflow->jobOfTransfer(transferId);
    if (job > 0) m_workflow->cancel(job);
    syncTransfers();
  }

  // 重试：接着记录的阶段走（已上传的文件不重传；提交之后停住的只是重新查询）。
  void retryTransfer(const QString &transferId) {
    if (!m_workflow) return;
    m_workflow->retryUpload({transferId});
    syncTransfers();
    syncBusy();
  }

  // 结果待核对的记录（设计 §5.5）：页面已经确认过。标记完成当场生效，不起作业。
  void reviewTransfer(const QString &transferId, bool platformReceived) {
    if (!m_workflow) return;
    m_workflow->resolveNeedsReview(transferId, platformReceived);
    syncTransfers();
    syncBusy();
  }

  QPointer<VdbExchangePanel> m_panel;
  QPointer<VdbExchangeWorkflow> m_workflow;
  VdbPanelHost m_host;
  VdbLastSelection m_remembered; // 经编排写过的最近一组筛选（去重用）
  bool m_rememberedOnce = false;
  qint64 m_jobId = 0; // 0 = 没有在途的下载；-1 = 正在发起
  int m_round = 0;    // 最新一轮查询的轮次号
  bool m_connected = false;
  bool m_catalogInFlight = false;
  bool m_reloadWanted = false;
  QStringList m_receivers;          // 最近一次目录里的接收人用户名
  QPointer<VdbProjectPicker> m_picker;
  bool m_pageRun = false;           // 从清单提交的那一趟还没结束
  qint64 m_pageJob = 0;             // 它的作业号；-1 = 正在发起；0 = 没有在途的
};

} // namespace

void connectVdbPanel(VdbExchangePanel *panel, VdbExchangeWorkflow *workflow, const VdbPanelHost &host) {
  if (!panel || !workflow) return;
  new VdbPanelWiring(panel, workflow, host);
}

} // namespace paleo::vdb
