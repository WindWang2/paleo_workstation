// 层：视图
#include "vdbpanelwiring.h"
#include "vdbdownloadpage.h"
#include "vdberrortext.h"
#include "vdbexchangepanel.h"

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
    m_panel->downloadPage()->resetResults();
    if (m_workflow)
      m_panel->setProjectOpen(m_workflow->hasProject(), m_workflow->projectHasGeoreference(),
                              m_workflow->projectCrs());
    syncTransfers();
  }

  // 资源表的状态列取自当前工程的下载传输记录（设计 §5.2、§5.3-7）。存储开着还不够：关工程时记录写不进
  // 盘，存储为了不丢唯一副本仍开着——那时没有工程，记录不属于任何工程，不展示。
  void syncTransfers() {
    if (!m_panel) return;
    QVector<VdbTransferRecord> records;
    if (m_workflow && m_workflow->hasProject() && m_workflow->store() && m_workflow->store()->isOpen())
      for (const VdbTransferRecord &record : m_workflow->store()->records())
        if (record.direction == VdbDirection::Download && !record.resourceId.isEmpty()) records.append(record);
    m_panel->downloadPage()->setTransfers(records);
  }

  // 首次显示才连平台（入口默认关闭，不能在应用启动时就去取票）；目录在途时不重复发。
  void connectIfIdle() {
    if (!m_workflow || !m_panel || m_connected || m_catalogInFlight) return;
    m_catalogInFlight = true;
    m_reloadWanted = false;
    m_panel->setBusy(true, QString());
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
    m_panel->setBusy(m_jobId > 0, QString());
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
    m_panel->setBusy(m_jobId > 0, QString());
  }

  void settle(qint64 jobId, const QVector<VdbDownloadResult> &results) {
    if (!m_panel) return;
    if (jobId > 0 && (jobId == m_jobId || m_jobId == -1)) m_jobId = 0;
    m_panel->setBusy(m_jobId > 0, QString());
    m_panel->downloadPage()->setResults(results);
    if (m_host.finished) m_host.finished(results);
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
};

} // namespace

void connectVdbPanel(VdbExchangePanel *panel, VdbExchangeWorkflow *workflow, const VdbPanelHost &host) {
  if (!panel || !workflow) return;
  new VdbPanelWiring(panel, workflow, host);
}

} // namespace paleo::vdb
