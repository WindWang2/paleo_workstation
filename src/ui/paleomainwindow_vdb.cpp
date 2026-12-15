// 层：视图
// paleomainwindow_vdb — VDB 数据交换的壳接线（设计 §4.7）：独立非模态对话框、命令绑定、功能区入口、一轮
// 下载、上传的结果通知和结果行的“定位”。入口另起成员函数挂，不写进行数已冻结的 attachWorkflows
// （paleomainwindow_attach.cpp）、attachWellSection 和 buildRibbonPanels（ribbonpanels.cpp）。
#include "paleomainwindow.h"

#include <QDebug>
#include <QDialog>
#include <QFrame>
#include <QScrollArea>
#include <QVBoxLayout>

#include "common/screenfit.h"
#include "pages/datapage.h"
#include "paleoicons.h"
#include "vdb/vdbdownloadpage.h"
#include "vdb/vdbexchangepanel.h"
#include "vdb/vdbpanelwiring.h"
#include "vdb/vdbresulttext.h"
#include "../services/vdbsettings.h"

void PaleoMainWindow::attachVdbExchange(paleo::vdb::VdbExchangeWorkflow *workflow)
{
  if (!workflow || m_vdbDialog)
    return;
  m_vdbDialog = new QDialog(this, Qt::Window | Qt::WindowTitleHint | Qt::WindowSystemMenuHint |
                                      Qt::WindowMinMaxButtonsHint | Qt::WindowCloseButtonHint);
  m_vdbDialog->setObjectName(QStringLiteral("vdbExchangeDialog"));
  m_vdbDialog->setWindowTitle(tr("VDB 数据交换"));
  m_vdbDialog->setModal(false);
  m_vdbDialog->setSizeGripEnabled(true);
  paleo::ui::resizeWithinScreen(m_vdbDialog, 1360, 820);

  m_vdbPanel = new paleo::vdb::VdbExchangePanel(m_vdbDialog); // 纯视图，不持有编排
  auto *scroll = new QScrollArea(m_vdbDialog);
  scroll->setObjectName(QStringLiteral("vdbExchangeScroll"));
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidget(m_vdbPanel);

  auto *layout = new QVBoxLayout(m_vdbDialog);
  layout->setContentsMargins(0, 0, 0, 0);
  layout->addWidget(scroll);
  m_vdbDialog->hide(); // 按需唤出

  bindCommand(QStringLiteral("view.open.vdbExchange"),
              [this](const QVariantMap &) {
                if (!m_vdbDialog || !m_vdbPanel)
                  return;
                m_vdbPanel->showDownloadPage();
                if (m_vdbDialog->isMinimized())
                  m_vdbDialog->showNormal();
                else
                  m_vdbDialog->show();
                m_vdbDialog->raise();
                m_vdbDialog->activateWindow();
              },
              [this] { return m_vdbPanel ? QString() : tr("VDB 数据交换不可用"); });
  // 面板 ⇄ 编排的接线（Task 5b，含 settingsRequested → openVdbConnectionDialog）。宿主要做的事在这里接：下载、上传的结果通知，定位到数据列表。
  paleo::vdb::VdbPanelHost host;
  host.finished = [this](const QVector<paleo::vdb::VdbDownloadResult> &results) { showVdbResults(results); };
  host.locate = [this](const QString &assetId) { locateVdbAsset(assetId); };
  // 一趟上传结束（设计 §5.7）：有失败或待核对的走警告并逐项点名；其余走状态栏；只有已取消的不弹。
  // 不需要主窗的状态，所以不另开成员函数。
  host.uploaded = [this](const QVector<paleo::vdb::VdbUploadResult> &results) {
    const auto notice = paleo::vdb::vdbUploadNotice(results);
    if (notice.level == 2) PaleoNotify::warning(this, notice.title, notice.text);
    else if (notice.level == 1) PaleoNotify::information(this, notice.title, notice.text);
  };
  paleo::vdb::connectVdbPanel(m_vdbPanel, workflow, host);
}

// 功能区入口：「数据管理」页签里已有的「数据导入」面板（ribbonpanels.cpp 的 addDataImportRibbon 建的）
// 上多一个大按钮。入口开关默认关着（设计 §14），连接设置保存成功之后才露出来。
void PaleoMainWindow::attachVdbExchangeRibbonEntry(paleo::vdb::VdbExchangeWorkflow *workflow)
{
  if (!workflow || findChild<QAction *>(QStringLiteral("ribbonOpenTask.data.vdbExchange")))
    return; // installVdbExchange 幂等：重复接线不新增动作和连接
  // 按对象名找面板：findChild<SARibbonPanel *>() 取到哪个取决于面板的添加顺序。面板还没建就不建
  // 动作——悬空的动作没人看得见，对象名守卫还会挡住下一次补挂。
  auto *panel = findChild<SARibbonPanel *>(QStringLiteral("ribbonPanel.data.import"));
  if (!panel) {
    qWarning() << "VDB exchange entry: ribbon panel ribbonPanel.data.import not found";
    return;
  }
  const QString id = QStringLiteral("view.open.vdbExchange");
  auto *action = new QAction(PaleoIcons::qgisTheme(QLatin1String("mActionEditCopy.svg")),
                             tr("VDB 数据交换"), this);
  action->setObjectName(QStringLiteral("ribbonOpenTask.data.vdbExchange"));
  action->setToolTip(tr("从 VDB 下载井筒数据到当前工程，或把工程数据上传到 VDB。"));
  action->setWhatsThis(action->toolTip());
  panel->addLargeAction(action);
  const auto updateVisibility = [action] {
    action->setVisible(paleo::vdb::loadVdbConnectionSettings().entryEnabled);
  };
  updateVisibility();
  connect(workflow, &paleo::vdb::VdbExchangeWorkflow::settingsChanged, this, updateVisibility);
  routeCommand(action, id);
}

// 一轮下载结束（设计 §5.7）：有到工程里的走状态栏；有失败的走警告并逐项点名；只有已取消的不弹。
void PaleoMainWindow::showVdbResults(const QVector<paleo::vdb::VdbDownloadResult> &results)
{
  auto *page = m_vdbPanel ? m_vdbPanel->downloadPage() : nullptr;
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
