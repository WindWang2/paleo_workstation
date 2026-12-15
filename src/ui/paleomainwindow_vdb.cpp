// 层：视图
// paleomainwindow_vdb — VDB 数据交换的壳接线（设计 §4.7）：下载与上传分别承载在独立非模态对话框、
// 传输记录独立对话框、命令绑定、功能区入口、一轮下载/上传的结果通知和结果行的“定位”。
// 入口另起成员函数挂，不写进行数已冻结的 attachWorkflows（paleomainwindow_attach.cpp）、
// attachWellSection 和 buildRibbonPanels（ribbonpanels.cpp）。
#include "paleomainwindow.h"

#include <QAction>
#include <QDebug>
#include <QScrollArea>

#include "common/screenfit.h"
#include "pages/datapage.h"
#include "paleoicons.h"
#include "vdb/vdbdownloadpage.h"
#include "vdb/vdbexchangedialog.h"
#include "vdb/vdbpanelwiring.h"
#include "vdb/vdbresulttext.h"
#include "vdb/vdbtransferspage.h"
#include "vdb/vdbuploadpage.h"
#include "../services/vdbsettings.h"

namespace {

void presentVdbDialog(paleo::vdb::VdbExchangeDialog *dialog)
{
  if (!dialog)
    return;
  if (dialog->isMinimized())
    dialog->showNormal();
  else
    dialog->show();
  dialog->raise();
  dialog->activateWindow();
}

} // namespace

void PaleoMainWindow::attachVdbExchange(paleo::vdb::VdbExchangeWorkflow *workflow)
{
  if (!workflow || m_vdbDownloadDialog)
    return;

  m_vdbDownloadPage = new paleo::vdb::VdbDownloadPage();
  m_vdbDownloadDialog = new paleo::vdb::VdbExchangeDialog(m_vdbDownloadPage, tr("VDB 数据下载"), true, this);
  m_vdbDownloadDialog->setObjectName(QStringLiteral("vdbDownloadDialog"));
  if (auto *scroll = m_vdbDownloadDialog->scrollArea())
    scroll->setObjectName(QStringLiteral("vdbDownloadScroll"));
  paleo::ui::resizeWithinScreen(m_vdbDownloadDialog, 1360, 820);
  m_vdbDownloadDialog->hide();

  m_vdbUploadPage = new paleo::vdb::VdbUploadPage();
  m_vdbUploadDialog = new paleo::vdb::VdbExchangeDialog(m_vdbUploadPage, tr("VDB 数据上传"), true, this);
  m_vdbUploadDialog->setObjectName(QStringLiteral("vdbUploadDialog"));
  if (auto *scroll = m_vdbUploadDialog->scrollArea())
    scroll->setObjectName(QStringLiteral("vdbUploadScroll"));
  paleo::ui::resizeWithinScreen(m_vdbUploadDialog, 1360, 820);
  m_vdbUploadDialog->hide();

  m_vdbRecordsPage = new paleo::vdb::VdbTransferRecordsPage();
  m_vdbRecordsDialog = new paleo::vdb::VdbExchangeDialog(m_vdbRecordsPage, tr("VDB 传输记录"), false, this);
  m_vdbRecordsDialog->setObjectName(QStringLiteral("vdbRecordsDialog"));
  if (auto *scroll = m_vdbRecordsDialog->scrollArea())
    scroll->setObjectName(QStringLiteral("vdbRecordsScroll"));
  paleo::ui::resizeWithinScreen(m_vdbRecordsDialog, 1100, 680);
  m_vdbRecordsDialog->hide();

  bindCommand(QStringLiteral("view.open.vdbDownload"),
              [this](const QVariantMap &) { presentVdbDialog(m_vdbDownloadDialog); },
              [this] { return m_vdbDownloadDialog ? QString() : tr("VDB 下载对话框不可用"); });
  bindCommand(QStringLiteral("view.open.vdbUpload"),
              [this](const QVariantMap &) { presentVdbDialog(m_vdbUploadDialog); },
              [this] { return m_vdbUploadDialog ? QString() : tr("VDB 上传对话框不可用"); });
  bindCommand(QStringLiteral("view.open.vdbTransfers"),
              [this](const QVariantMap &) { presentVdbDialog(m_vdbRecordsDialog); },
              [this] { return m_vdbRecordsDialog ? QString() : tr("VDB 传输记录对话框不可用"); });

  // 对话框组 ⇄ 编排的接线（含 settingsRequested → openVdbConnectionDialog，避免重复接线）。
  paleo::vdb::VdbPanelHost host;
  host.finished = [this](const QVector<paleo::vdb::VdbDownloadResult> &results) { showVdbResults(results); };
  host.locate = [this](const QString &assetId) { locateVdbAsset(assetId); };
  host.uploaded = [this](const QVector<paleo::vdb::VdbUploadResult> &results) {
    const auto notice = paleo::vdb::vdbUploadNotice(results);
    if (notice.level == 2) PaleoNotify::warning(this, notice.title, notice.text);
    else if (notice.level == 1) PaleoNotify::information(this, notice.title, notice.text);
  };
  paleo::vdb::connectVdbDialogs(
      {m_vdbDownloadDialog, m_vdbUploadDialog, m_vdbRecordsDialog,
       m_vdbDownloadPage, m_vdbUploadPage, m_vdbRecordsPage},
      workflow, host, this);
}

// 功能区入口：「数据管理」页签里已有的「数据导入」面板（ribbonpanels.cpp 的 addDataImportRibbon 建的）
// 上挂两个大按钮：「VDB 下载」与「VDB 上传」。入口开关默认关着（设计 §14），连接设置保存成功之后才露出来。
void PaleoMainWindow::attachVdbExchangeRibbonEntry(paleo::vdb::VdbExchangeWorkflow *workflow)
{
  if (!workflow || findChild<QAction *>(QStringLiteral("ribbonOpenTask.data.vdbDownload")))
    return; // installVdbExchange 幂等：重复接线不新增动作和连接
  auto *panel = findChild<SARibbonPanel *>(QStringLiteral("ribbonPanel.data.import"));
  if (!panel) {
    qWarning() << "VDB exchange entry: ribbon panel ribbonPanel.data.import not found";
    return;
  }

  auto *downloadAction = new QAction(PaleoIcons::qgisTheme(QLatin1String("mActionArrowDown.svg")),
                                     tr("VDB 下载"), this);
  downloadAction->setObjectName(QStringLiteral("ribbonOpenTask.data.vdbDownload"));
  downloadAction->setToolTip(tr("打开 VDB 数据下载对话框，从 VDB 下载井筒数据到当前工程。"));
  downloadAction->setWhatsThis(downloadAction->toolTip());
  panel->addLargeAction(downloadAction);
  routeCommand(downloadAction, QStringLiteral("view.open.vdbDownload"));

  auto *uploadAction = new QAction(PaleoIcons::qgisTheme(QLatin1String("mActionArrowUp.svg")),
                                   tr("VDB 上传"), this);
  uploadAction->setObjectName(QStringLiteral("ribbonOpenTask.data.vdbUpload"));
  uploadAction->setToolTip(tr("打开 VDB 数据上传对话框，把当前工程的井筒数据上传到 VDB。"));
  uploadAction->setWhatsThis(uploadAction->toolTip());
  panel->addLargeAction(uploadAction);
  routeCommand(uploadAction, QStringLiteral("view.open.vdbUpload"));

  const auto updateVisibility = [downloadAction, uploadAction] {
    const bool visible = paleo::vdb::loadVdbConnectionSettings().entryEnabled;
    downloadAction->setVisible(visible);
    uploadAction->setVisible(visible);
  };
  updateVisibility();
  connect(workflow, &paleo::vdb::VdbExchangeWorkflow::settingsChanged, this, updateVisibility);
}

// 一轮下载结束（设计 §5.7）：有到工程里的走状态栏；有失败的走警告并逐项点名；只有已取消的不弹。
void PaleoMainWindow::showVdbResults(const QVector<paleo::vdb::VdbDownloadResult> &results)
{
  auto *page = m_vdbDownloadPage;
  const auto notice = paleo::vdb::vdbResultNotice(results, [page](const QString &resourceId) {
    return page ? page->resourceName(resourceId) : QString();
  });
  if (notice.level == 2) PaleoNotify::warning(this, notice.title, notice.text);
  else if (notice.level == 1) PaleoNotify::information(this, notice.title, notice.text);
}

// 结果行的“定位”：切到数据页，选中这条记录导入出来的资产，并把主窗拉到前面方便查看（独立对话框保留在旁）。
void PaleoMainWindow::locateVdbAsset(const QString &assetId)
{
  if (assetId.isEmpty())
    return;
  showPage(QStringLiteral("data"));
  if (auto *page = findChild<DataPage *>())
    page->selectAsset(assetId);
  raise();
  activateWindow();
}
