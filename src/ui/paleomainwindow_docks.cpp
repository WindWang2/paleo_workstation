// 层：视图
// paleomainwindow_docks — 壳构建域（方向 83 拆 TU）：中央面（启动页/画布面/
// 数据面/地层对比页）、左 dock 图层平台、右栏占位与底栏/地震/连井/3D/Web
// dock 族。原 buildShell 六段中的三段，按原文行序自本体移入（初始化序/
// 连接序逐行保持；编排见 paleomainwindow.cpp 的 buildShell）。
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/chrome/workbenchsidebar.h"
#include "ui/docking/shellwidgetregistry.h"
#include "workspacefocus.h"
#include "workspace/builtinviewfactories.h"
#include "workspace/openviewspanel.h"
#include "workspace/viewinteractionbanner.h"
#include "workspace/viewoutlinehost.h"
#include "workspacelayoutscope.h"
#include "workspacedocumentcaptions.h"
#include "workspacedockdocuments.h"
#include "workspacedockdocuments_session.h"
#include <QSettings>
#include <QSplitter>
#include "paleomainwindow_internal.h"
#include "../workflow/projectsetup.h"
#include "../workflow/registration.h"

#include "paleodockmanager.h"
#include "workbench/workspacecomparison.h"
#include "paleoviewport.h" // PaleoViewportStack + PaleoPanelHost
#include "paleoemptystate.h" // T31 空态卡片共享组件
#include "paleotheme.h"
#include "windowsizing_internal.h" // charColumns（R7 #885 启动页块宽）
#include "paleoicons.h"
#include "notifications/paleonotify.h" // 启动页「新建工程失败」弹窗
#include "decorations/paleodecorations.h" // PaleoDecorationManager（D11 水印宿主）

#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/qgislayerservice.h"
#include "../metadata/layermanifest.h" // LayerDeclaration（剖面/时切片声明 declare 装配）
#include "../qgis/qgislabelzorder.h"
#include "../qgis/qgislayerprofile.h"
#include "datapreview/datapreviewtabs.h"
#include "horizonchipbar.h"
#include "subintervalselectorbar.h"
#include "../domain/mappinghorizons.h"
#include "layers/layertreepanel.h"
#include "../workflow/mappingworkbench.h"
#include "layers/layerpropertiesdialog.h"
#include "pages/constraintpage.h"
#include "pages/pageshared.h"
#include "../linkage/selectioncontext.h"
#include "../linkage/viewlinkagehub.h"
#include <QFrame>
#include <QTabBar>
#include <QToolButton>
#include <QSignalBlocker>
#include "webviewpanel.h"
#include "wellsection/wellsectionpanel.h"
#include "wellsection/wellsectionview.h"
#include "ui/seismicsection/seismicsectiondockwidget.h"
#include "ui/edittools/undogrouprouter.h" // #748
#include "ui/seismic3d/seismic3dview.h"
#include "ui/seismic3d/seismic3dviewpanel.h"
#include "services/seismictaskservice.h" // AttributeVolumePreview（attrVolumeReady 接线）

#include <qgis.h> // Qgis::MessageLevel
#include <qgsmapcanvas.h>
#include <qgsmaptool.h> // syncContext 的活动工具面（mapTool()/action()）
#include <qgsmaptoolpan.h>
#include <qgsmaptoolzoom.h>
#include <qgsproject.h>
#include <qgsmessagelog.h>
#include <qgsmessagelogviewer.h>
#include <qgsmaplayer.h>

#include <QDockWidget>
#include <QScrollArea>
#include <QScrollBar>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include "actionguard.h"
#include "paleonotify.h"
#include <QListWidget>
#include <QPushButton>
#include <QStackedLayout>
#include <QStatusBar>
#include <QStackedWidget>
#include <QTabWidget>
#include <QTextEdit>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace
{
using paleo::mainwindow_internal::pageLabels;
using paleo::mainwindow_internal::pageDockTitles;
using paleo::mainwindow_internal::readRecentProjects;

// §42.1 startup page: recent-projects list + 新建/打开. Named children so the
// shell (and tests) can find them: recentProjectsList, newProjectButton,
// openProjectButton.
QWidget *makeStartupPage()
{
  auto *outer = new QWidget;
  outer->setObjectName(QStringLiteral("startupPage"));
  auto *outerLay = new QVBoxLayout(outer);
  outerLay->setContentsMargins(PaleoTheme::tokens().spacing2xl, PaleoTheme::tokens().spacing2xl, PaleoTheme::tokens().spacing2xl, PaleoTheme::tokens().spacing2xl);
  // R7 #885：内容块整体居中（上下各一份 stretch），宽屏不再左上漂 + 大片空白；块宽上限取
  // 「舒适阅读行宽」≈ 100 个平均字符（随字体/DPI 缩放，非裸 px），窄窗下照常收窄。
  auto *page = new QWidget(outer);
  page->setObjectName(QStringLiteral("startupContent"));
  page->setMaximumWidth(paleo::ui_detail::charColumns(page, 100));
  page->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred); // 对齐布局下仍可横向伸展到上限
  outerLay->addStretch(1);
  outerLay->addWidget(page, 0, Qt::AlignHCenter);
  outerLay->addStretch(1);
  auto *lay = new QVBoxLayout(page);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(PaleoTheme::tokens().spacingSm);

  auto *title = new QLabel(QCoreApplication::translate("PaleoMainWindow", "Paleo Workbench"), page);
  title->setObjectName(QStringLiteral("startupHomeTitle"));
  QFont f = title->font();
  f.setPointSize(PaleoTheme::tokens().displayPt); // DESIGN.md 图件标题/页级标题 token
  f.setWeight(QFont::Medium);
  title->setFont(f);
  auto *sub = new QLabel(QCoreApplication::translate("PaleoMainWindow", "古地理编图工作台 — 新建工程或打开最近工程开始"), page);

  sub->setWordWrap(true);
  PaleoTheme::styleMutedCaption(sub);

  auto *recentLabel = new QLabel(QCoreApplication::translate("PaleoMainWindow", "最近工程"), page);
  recentLabel->setObjectName(QStringLiteral("recentProjectsLabel"));
  PaleoTheme::styleSectionTitle(recentLabel);
  auto *list = new QListWidget(page);
  list->setObjectName(QStringLiteral("recentProjectsList"));
  list->setAccessibleName(QCoreApplication::translate("PaleoMainWindow", "最近工程列表"));
  list->setIconSize(PaleoIcons::toolbarSize());
  // R7 #885：列表高度贴合条目（空态仅一行提示，不再是占满 2/3 列的大白框）；条目多时
  // 受可用高度约束并出滚动条。AdjustToContents 随 clear()/新增条目自动重算 sizeHint。
  list->setSizeAdjustPolicy(QAbstractScrollArea::AdjustToContents);
  list->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  list->setTextElideMode(Qt::ElideMiddle);
  const QStringList recent = readRecentProjects();
  for (const QString &p : recent)
  {
    const QFileInfo info(p);
    auto *item = new QListWidgetItem(PaleoIcons::qgisTheme(QStringLiteral("mActionFileOpen.svg")),
                                     info.completeBaseName() + QStringLiteral("\n") + info.absolutePath(), list);
    item->setToolTip(p);
    item->setData(Qt::UserRole, p); // activation handler reads the path from here
  }
  if (recent.isEmpty()) // §42.4 empty state — guidance, not a blank panel
  {
    auto *item = new QListWidgetItem(PaleoIcons::qgisTheme(QStringLiteral("mActionHistory.svg")),
                                     QCoreApplication::translate("PaleoMainWindow", "（暂无最近工程）"), list);
    item->setFlags(Qt::NoItemFlags);
  }

  auto *newBtn = new QPushButton(QCoreApplication::translate("PaleoMainWindow", "新建工程"), page);
  newBtn->setObjectName(QStringLiteral("newProjectButton"));
  auto *openBtn = new QPushButton(QCoreApplication::translate("PaleoMainWindow", "打开工程"), page);
  openBtn->setObjectName(QStringLiteral("openProjectButton"));
  auto *fromAreaBtn =
      new QPushButton(QCoreApplication::translate("PaleoMainWindow", "从工区文件夹新建"), page);
  fromAreaBtn->setObjectName(QStringLiteral("importFromFolderButton"));
  outer->setProperty("paleo.startup.newProject", QVariant::fromValue(newBtn));
  outer->setProperty("paleo.startup.openProject", QVariant::fromValue(openBtn));
  outer->setProperty("paleo.startup.importFromFolder", QVariant::fromValue(fromAreaBtn));
  outer->setProperty("paleo.startup.recentProjects", QVariant::fromValue(list));
  paleo::pagesinternal::markPrimaryButton(newBtn);
  newBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionFileNew.svg")));
  openBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionFileOpen.svg")));
  fromAreaBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mIconFolderOpen.svg")));
  for (auto *button : {newBtn, openBtn, fromAreaBtn})
    button->setIconSize(PaleoIcons::toolbarSize());

  auto *actionColumn = new QVBoxLayout;
  actionColumn->setSpacing(PaleoTheme::tokens().spacingSm);
  actionColumn->addWidget(newBtn);
  actionColumn->addWidget(openBtn);
  actionColumn->addWidget(fromAreaBtn);
  actionColumn->addStretch(1); // 纵向：按钮顶对齐
  auto *recentColumn = new QVBoxLayout;
  recentColumn->setSpacing(PaleoTheme::tokens().spacingSm);
  recentColumn->addWidget(recentLabel);
  recentColumn->addWidget(list);
  recentColumn->addStretch(1);
  auto *contentRow = new QHBoxLayout;
  contentRow->setSpacing(PaleoTheme::tokens().spacingXl);
  // R7 #885：操作列取按钮内容宽（stretch 0），不再被 1:2 横向拉成半屏扁条。
  contentRow->addLayout(actionColumn, 0);
  contentRow->addLayout(recentColumn, 1);

  lay->addWidget(title);
  lay->addWidget(sub);
  lay->addSpacing(PaleoTheme::tokens().spacingMd);
  lay->addLayout(contentRow);
  return outer;
}
// T31 空态标签已收敛为共享组件 ui/paleoemptystate（本文件旧匿名类删除）；
// layertreepanel 的复制版迁移登记在 docs/progress/ux.md seam 表。
} // namespace

// 中央面：startup 页（index 0）叠在工作区（画布面/数据面/地层对比）之下。
// 启动页按钮接线与 setCentralWidget 亦在此段（原行序 425-632）。
namespace
{
// 中央区被停靠面板压窄时 chip 不压到 sizeHint 以下省略成「…」（DESIGN.md），
// 改为 chip 条单独横向滚动；宽度充足时与原先一致。
QScrollArea *wrapHorizonChipsInScroll(QWidget *chips, QWidget *parent)
{
  auto *scroll = new QScrollArea(parent);
  scroll->setObjectName(QStringLiteral("horizonChipScroll"));
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->setWidgetResizable(false);
  scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  scroll->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
  scroll->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  // 横向滚动条压成 spacingXs 细条：宽度充足时只预留一条细缝，不再常驻一整条
  // 滚动条高度的空白（层位行默认更紧凑）；窄屏仍可拖动滚动。
  scroll->setStyleSheet(PaleoTheme::metricStyleSheet(QStringLiteral(
      "QScrollArea, QScrollArea > QWidget > QWidget { background: transparent; }"
      "QScrollBar:horizontal { height: {spacing.xs}px; }")));
  scroll->setWidget(chips);
  scroll->setFixedHeight(chips->sizeHint().height() + PaleoTheme::tokens().spacingXs);
  return scroll;
}

// 地震层位是地层「界限」，不是地层单元（用户裁决 2026-10-30）：画布上方不再
// 默认铺开整行层位 chip。chip 条收进「界限」下拉弹层——仍是界限查看/编辑时
// 切换当前界限的入口（与定位器 Ctrl+K 同口径），层段分析一律走下方
// SubIntervalSelectorBar（相邻界限之间的层段）。弹层是按钮的子对象，
// findChild<HorizonChipBar*>() 的重建/放空接线不受影响。
QToolButton *makeBoundaryPicker(HorizonChipBar *chips, SelectionContext *selection, QWidget *parent)
{
  auto *btn = new QToolButton(parent);
  btn->setObjectName(QStringLiteral("horizonBoundaryButton"));
  btn->setAutoRaise(true);
  btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  btn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mIconLineLayer.svg")));
  btn->setIconSize(PaleoIcons::toolbarSize());
  btn->setSizePolicy(QSizePolicy::Minimum, QSizePolicy::Fixed); // 窄画布也完整显示当前界限名
  btn->setAccessibleName(PaleoMainWindow::tr("界限切换"));
  btn->setToolTip(PaleoMainWindow::tr("切换当前地层界限（地震层位是地层界限，不是地层单元）。"
                                      "用于查看和编辑界限。请在层段选择器中选择分析范围。"));
  auto *popup = new QFrame(btn, Qt::Popup);
  popup->setObjectName(QStringLiteral("horizonBoundaryPopup"));
  popup->setFrameShape(QFrame::StyledPanel);
  auto *lay = new QHBoxLayout(popup);
  const int pad = PaleoTheme::tokens().spacingXs;
  lay->setContentsMargins(pad, pad, pad, pad);
  lay->addWidget(wrapHorizonChipsInScroll(chips, popup));
  const auto refresh = [btn, selection] {
    const QString h = selection ? selection->activeHorizon() : QString();
    btn->setText(h.isEmpty() ? PaleoMainWindow::tr("界限") : PaleoMainWindow::tr("界限：%1").arg(h));
  };
  refresh();
  if (selection)
    QObject::connect(selection, &SelectionContext::activeHorizonChanged, btn, [refresh, popup](const QString &) {
      refresh();
      popup->hide();
    });
  // 编辑中拒切界限：收起弹层，原因由壳侧另行落状态栏（见 buildCenterArea）。
  QObject::connect(chips, &HorizonChipBar::horizonSwitchRefused, popup, [popup](const QString &) {
    popup->hide();
  });
  QObject::connect(btn, &QToolButton::clicked, btn, [btn, popup] {
    popup->adjustSize();
    popup->move(btn->mapToGlobal(QPoint(0, btn->height())));
    popup->show();
  });
  return btn;
}

SubIntervalSelectorBar *installSubIntervalSelectorBar(PaleoMainWindow *mw, SelectionContext *selection,
                                   const QStringList &boundaries, QWidget *canvasPane,
                                   QVBoxLayout *canvasLay, QWidget *boundaryPicker)
{
  auto *unitBar = new SubIntervalSelectorBar(selection, canvasPane);
  unitBar->setObjectName(QStringLiteral("subIntervalSelectorBar"));
  // 初始无工区路径时先草稿；工程打开后再 reloadFromProject。
  unitBar->reloadFromBoundaries(boundaries);
  QObject::connect(unitBar, &SubIntervalSelectorBar::readinessMessage, mw,
                   [mw](const QString &msg) {
                     if (mw->statusBar())
                       paleo::ui::PaleoNotify::statusHint(mw, msg, 8000);
                   });
  QObject::connect(unitBar, &SubIntervalSelectorBar::unitSelectionCommitted, mw,
                   [mw](const paleo::strat::UnitSelection &u) {
                     if (mw->statusBar() && u.isValid())
                       paleo::ui::PaleoNotify::statusHint(mw,
                           PaleoMainWindow::tr("分析层段：%1").arg(u.displayName), 4000);
                   });
  PaleoIcons::applyCommandIcons(unitBar);
  unitBar->insertLeadingWidget(boundaryPicker); // 「界限」入口并入本条，顶部只剩一行
  canvasLay->addWidget(unitBar);
  return unitBar;
}
} // namespace

void PaleoMainWindow::buildCenterArea()
{
  // ---- center: startup page stacked under the workspace ----
  m_impl->m_centerStack = new PaleoViewportStack(this);
  m_impl->m_centerStack->setObjectName(QStringLiteral("centerStack"));

  QWidget *startup = makeStartupPage();
  m_impl->m_newProjectButton = startup->property("paleo.startup.newProject").value<QPushButton *>();
  m_impl->m_openProjectButton = startup->property("paleo.startup.openProject").value<QPushButton *>();
  m_impl->m_importFromFolderButton = startup->property("paleo.startup.importFromFolder").value<QPushButton *>();
  m_impl->m_recentProjectsList = startup->property("paleo.startup.recentProjects").value<QListWidget *>();
  m_impl->m_centerStack->addWidget(startup); // index 0

  // 工作区两面（用户裁决：数据管理是列表面，另外四页以 QGIS 画布为主）：
  //   0 画布面 = 层位 chip 条 + QgsMapCanvas（智能预测/单因素图/智能编图/验证）
  //   1 数据面 = 可视化预览；数据列表独立停靠在主窗口左侧（数据管理）
  m_impl->m_workspaceStack = new PaleoViewportStack(m_impl->m_centerStack);
  m_impl->m_workspaceStack->setObjectName(QStringLiteral("workspaceStack"));

  auto *canvasPane = new QWidget(m_impl->m_workspaceStack);
  canvasPane->setObjectName(QStringLiteral("canvasPane"));
  auto *canvasLay = new QVBoxLayout(canvasPane);
  canvasLay->setContentsMargins(0, 0, 0, 0);
  canvasLay->setSpacing(0);
  // 界限入口：ribbon 之下、画布之上，并入层段分析条最左端（不再单独一行）。
  // 界限 chip 收进「界限」下拉（见 makeBoundaryPicker）；切换 = activeHorizon + 懒加载。
  auto *chips = new HorizonChipBar(m_impl->m_selection, m_impl->m_layerSvc, canvasPane);
  chips->setObjectName(QStringLiteral("horizonChips"));
  chips->setAccessibleName(tr("界限切换"));
  // C2：编辑中拒切界限的原因此前无人接（信号发出去就丢了）——落状态栏。
  connect(chips, &HorizonChipBar::horizonSwitchRefused, this,
          [this](const QString &reason) {
            if (statusBar())
              paleo::ui::PaleoNotify::statusHint(this, reason, 8000);
          });
  auto *boundaryPicker = makeBoundaryPicker(chips, m_impl->m_selection, canvasPane);
  m_impl->m_subIntervalSelectorBar =
      installSubIntervalSelectorBar(this, m_impl->m_selection, mappingHorizons(), canvasPane, canvasLay,
                                    boundaryPicker);
  canvasLay->removeWidget(m_impl->m_subIntervalSelectorBar);
  if (m_impl->m_canvasCtl)
  {
    QgsMapCanvas *canvas = m_impl->m_canvasCtl->canvas();
    canvas->setProperty("workspaceMapToolKeys", true);
    canvas->viewport()->setProperty("workspaceMapToolKeys", true);
    auto *banner = new ViewInteractionBanner(
        canvas, QStringLiteral("mapInteractionContext"),
        QStringLiteral("mapInteractionHint"), QStringLiteral("stopMapToolButton"));
    connect(banner, &ViewInteractionBanner::stopRequested, this, [this] { m_impl->m_canvasCtl->deactivateTool(); });
    const auto syncContext = [banner, canvas] {
      QgsMapTool *tool = canvas->mapTool();
      const bool operation = tool && !qobject_cast<QgsMapToolPan *>(tool)
                                  && !qobject_cast<QgsMapToolZoom *>(tool);
      QAction *action = tool ? tool->action() : nullptr;
      const QString mode = action ? action->text().remove(QLatin1Char('&'))
                                  : tool ? tool->toolName() : tr("浏览");
      const QString target = canvas->currentLayer() ? canvas->currentLayer()->name() : tr("未选择图层");
      const QString captureHint = tool ? tool->property("paleo.captureHint").toString() : QString();
      const QString hint = !captureHint.isEmpty() ? captureHint : action ? action->toolTip()
                                 : tool ? tr("在地图中操作；结束工具后保留图层编辑")
                                        : tr("选择上方地图工具开始操作");
      banner->setOperationState(operation, mode, target, hint,
                                tr("结束当前地图操作，保留尚未保存的图层编辑"));
    };
    connect(canvas, &QgsMapCanvas::mapToolSet, banner, [banner, syncContext](QgsMapTool *tool, QgsMapTool *old) {
      if (old) QObject::disconnect(old, &QgsMapTool::messageEmitted, banner, nullptr);
      if (tool) QObject::connect(tool, &QgsMapTool::messageEmitted, banner, syncContext);
      syncContext();
    });
    connect(canvas, &QgsMapCanvas::currentLayerChanged, banner, syncContext);
    canvas->addOverlayWidget(banner, Qt::BottomEdge);
    syncContext();
    canvasLay->addWidget(new WorkspaceComparison(canvas, canvasPane), 1);
  }
  else
    canvasLay->addStretch(1);
  m_impl->m_workspaceStack->addWidget(canvasPane); // 0

  // Data navigation participates in the same native dock layout as map panels.
  setTabPosition(Qt::LeftDockWidgetArea, QTabWidget::North);
  setTabPosition(Qt::RightDockWidgetArea, QTabWidget::North);
  m_impl->m_dataListDock = new PaleoDockWidget(tr("工区数据"), this);
  m_impl->m_dataListDock->setObjectName(QStringLiteral("dataListDock"));
  m_impl->m_dataListHost = new QWidget(m_impl->m_dataListDock);
  m_impl->m_dataListHost->setObjectName(QStringLiteral("dataListPanel"));
  auto *listHostLay = new QVBoxLayout(m_impl->m_dataListHost);
  listHostLay->setContentsMargins(0, 0, 0, 0);
  m_impl->m_dataListDock->setWidget(m_impl->m_dataListHost);
  addDockWidget(Qt::LeftDockWidgetArea, m_impl->m_dataListDock);
  m_impl->m_previewTabs = new DataPreviewTabs(m_impl->m_workspaceStack);
  m_impl->m_previewTabs->setObjectName(QStringLiteral("dataPreview"));
  setWellCompositePanelConfigurator({}); // 先装壳内派生 sink 接线；组装根后续叠加业务 configurator
  m_impl->m_previewTabs->setAccessibleName(tr("数据预览"));
  m_impl->m_previewTabs->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Ignored);
  m_impl->m_workspaceStack->addWidget(m_impl->m_previewTabs); // 1: all remaining space is visualization
  buildVisualizationWorkspace();
  connect(m_impl->m_previewTabs, &DataPreviewTabs::activePreviewCaptionChanged, this,
          [this](const QString &title, const QString &detail) {
    setWorkspaceDocumentCaption(m_impl->m_visualizationTabs, QStringLiteral("data"), title, detail);
  });

  // 画布装饰管理器（D11 临时配准水印等）：parent 到 canvas，renderComplete
  // 自连；各项默认关，按需 setEnabled。
  if (m_impl->m_canvasCtl && m_impl->m_canvasCtl->canvas())
    m_impl->m_decorMgr = new PaleoDecorationManager(m_impl->m_canvasCtl->canvas(), this);

  connect(m_impl->m_previewTabs, &DataPreviewTabs::previewMaximizeToggled, this,
          [this, widths = QList<int>(), sbVis = true, insVis = false](bool on) mutable {
    WorkspaceLayoutScope ordinaryLayout(this);
    m_impl->m_previewMaximized = on;
    if (!m_impl->m_workbenchShell) return;
    auto *hSplit = m_impl->m_workbenchShell->sidebar() ? qobject_cast<QSplitter *>(m_impl->m_workbenchShell->sidebar()->parentWidget()) : nullptr;
    if (on) {
      sbVis = m_impl->m_workbenchShell->isSidebarVisible(); insVis = m_impl->m_workbenchShell->isInspectorVisible();
      if (hSplit) widths = hSplit->sizes();
      m_impl->m_workbenchShell->setSidebarVisible(false); m_impl->m_workbenchShell->setInspectorVisible(false);
    } else {
      m_impl->m_workbenchShell->setSidebarVisible(sbVis); m_impl->m_workbenchShell->setInspectorVisible(insVis);
      if (hSplit && widths.size() == hSplit->count()) hSplit->setSizes(widths);
      widths.clear();
    }
  });
  const auto resetMaxIfEmpty = [this] {
    if (m_impl->m_previewTabs && m_impl->m_previewTabs->tabCount() == 0 && m_impl->m_previewMaximized)
      if (auto *button = m_impl->m_previewTabs->findChild<QToolButton *>(QStringLiteral("previewMaxButton")))
        button->setChecked(false);
  };
  if (m_impl->m_workspaceDocuments) {
    connect(m_impl->m_workspaceDocuments, &WorkspaceDockDocuments::currentChanged, this, resetMaxIfEmpty);
    connect(m_impl->m_workspaceDocuments, &WorkspaceDockDocuments::documentClosed, this, resetMaxIfEmpty,
            Qt::QueuedConnection); // removeTab 后再判断是否已无预览
  }
  if (auto *inner = m_impl->m_previewTabs->findChild<QTabWidget *>(QStringLiteral("dataPreviewTabs")))
    connect(inner, &QTabWidget::currentChanged, this, resetMaxIfEmpty);

  // ---- T31 空态：地图没有图层时画布上的居中指引（共享组件）----
  if (m_impl->m_canvasCtl)
  {
    auto *mapEmpty = new PaleoEmptyStateLabel(
        QCoreApplication::translate("PaleoMainWindow",
                                    "地图上还没有图层 — 先在「数据管理」导入工区文件夹，或在「智能预测」运行预测"),
        m_impl->m_canvasCtl->canvas());
    mapEmpty->setObjectName(QStringLiteral("mapEmptyState")); // tst_ui 依赖的稳定名
    m_impl->m_mapEmptyState = mapEmpty;
    mapEmpty->raise();
  }

  // Startup-page actions: dialogs only exist when a real platform is present;
  // offscreen the buttons exist but stay inert (no modal QFileDialog).
  // U1：起始页三钮与文件菜单是同一批命令的两个入口（处理器见 paleomainwindow_commands.cpp）。
  for (const auto &[button, command] : {std::pair{m_impl->m_newProjectButton.data(), "project.new"},
                                        std::pair{m_impl->m_openProjectButton.data(), "project.open"},
                                        std::pair{m_impl->m_importFromFolderButton.data(), "project.newFromFolder"}})
    if (button)
      connect(button, &QPushButton::clicked, this,
              [this, id = QLatin1String(command)] { triggerCommand(id); });
  if (m_impl->m_recentProjectsList)
    connect(m_impl->m_recentProjectsList, &QListWidget::itemActivated, this, [this](QListWidgetItem *item) {
      const QString p = item ? item->data(Qt::UserRole).toString() : QString();
      if (p.isEmpty() || !m_impl->m_projectSvc)
        return;
      openPath(p); // 脏状态检查在 openPath 内（#282）
    });

  setCentralWidget(m_impl->m_centerStack);
}

// 左 dock 图层平台（档案服务/属性对话框/图层树/标注 z 序）+ 地图空态随工程
// 图层集显隐（原行序 634-716；mapEmpty 经 objectName 取回——本文件建件规约）。
void PaleoMainWindow::buildLayerTreeDock()
{
  // ---- left dock: 统一左侧「视图」页签（管理已打开视图）；非二维大纲入检查器 ----
  m_impl->m_leftDock = new PaleoDockWidget(tr("视图"), this);
  m_impl->m_leftDock->setObjectName(QStringLiteral("layerTreeDock"));
  m_impl->m_openViewsPanel = new OpenViewsPanel(m_impl->m_workspaceDocuments, nullptr, m_impl->m_leftDock);
  m_impl->m_leftDock->setWidget(m_impl->m_openViewsPanel);
  m_impl->m_viewOutlineHost = new ViewOutlineHost(nullptr, this);
  if (m_impl->m_projectSvc && m_impl->m_projectSvc->project() && m_impl->m_projectSvc->project()->layerTreeRoot())
  {
    m_impl->m_layerProps = new LayerPropertiesDialog(
        m_impl->m_layerSvc,
        {m_impl->m_canvasCtl ? m_impl->m_canvasCtl->canvas() : nullptr, nullptr}, this);
    m_impl->m_layerPanel = new LayerTreePanel(
        m_impl->m_projectSvc->project(), m_impl->m_canvasCtl ? m_impl->m_canvasCtl->canvas() : nullptr,
        m_impl->m_layerSvc, this);
    // 标注随图层 z 序：井位等标注默认会被 PAL 引擎画在所有层之上；
    // 该维护器给每层打 rendering/labelsWithLayer（vendored QGIS 补丁），
    // 让标注跟本层一起出图、被上层盖住。未打补丁的 QGIS 上属性为空值，无碍。
    m_impl->m_labelZOrder = new QgisLabelZOrder(m_impl->m_projectSvc->project(), this);
    // #138 降级方案：未打补丁的 QGIS（apt / OSGeo4W 二进制路）标注不随图层
    // z 序——启动后在状态栏如实提示一次，而不是只留 qInfo 日志。
    if (!QgisLabelZOrder::labelsWithLayerSupported()) {
      QTimer::singleShot(0, this, [this]() {
        if (statusBar())
          paleo::ui::PaleoNotify::statusHint(this,
              tr("提示：当前 QGIS 未含「标注随图层」补丁，地图标注将始终置顶显示"),
              15000);
      });
    }
    connect(m_impl->m_layerPanel, &LayerTreePanel::propertiesRequested, m_impl->m_layerProps,
            &LayerPropertiesDialog::openLayerProperties);
    connect(m_impl->m_layerPanel, &LayerTreePanel::attributeTableRequested, this,
            &PaleoMainWindow::showAttributeTable);
    connect(m_impl->m_layerPanel, &LayerTreePanel::mappingPageRequested, this,
            &PaleoMainWindow::showPage);
    connect(m_impl->m_layerPanel, &LayerTreePanel::graphRequested, this,
            [this](const QString &layer) {
      if (!m_impl->m_workbench) return;
      const auto version = m_impl->m_workbench->versionForLayer(layer);
      if (!paleo::ui::ActionGuard::requireAll(
              this, {{[&version] { return !version.id.isEmpty(); },
                      tr("该图层尚未登记资料版本，请先导入或保存图件")}}))
      {
        paleo::ui::PaleoNotify::statusHint(this, tr("该图层尚未登记资料版本，请先导入或保存图件"), 8000);
        return;
      }
      openDataGraph(version.assetId, version.id);
    });
    connect(m_impl->m_layerProps, &LayerPropertiesDialog::assetInspectionRequested, this,
            [this](const QString &) { showPage(QStringLiteral("data")); });
    // 层位切换 → 重放页面档案：horizonReleased 早于 activeHorizon 落位
    //（qgislayerservice 实测），排队到事件循环尾，钉死「先换层位（实例化/
    // 释放）再应用主题」的时序；多信号去抖合并为一次重放。
    if (m_impl->m_layerSvc)
    {
      const auto queueProfileReplay = [this]() {
        if (m_impl->m_profileReplayQueued)
          return;
        m_impl->m_profileReplayQueued = true;
        QMetaObject::invokeMethod(
            this,
            [this]() {
              m_impl->m_profileReplayQueued = false;
              if (m_impl->m_profileSvc)
                m_impl->m_profileSvc->applyCurrentPageProfile();
            },
            Qt::QueuedConnection);
      };
      connect(m_impl->m_layerSvc, &QgisLayerService::horizonReleased, this, queueProfileReplay);
      connect(m_impl->m_layerSvc, &QgisLayerService::layerInstantiated, this, queueProfileReplay);
    }
  }
  addDockWidget(Qt::LeftDockWidgetArea, m_impl->m_leftDock);
  if (m_impl->m_dataListDock)
    tabifyDockWidget(m_impl->m_dataListDock, m_impl->m_leftDock);

  // 地图空态随工程图层集显隐（T31）；图层树空态由 LayerTreePanel 自持。
  // mapEmpty 在 buildCenterArea 建件（objectName "mapEmptyState" 唯一）。
  if (QgsProject *proj = m_impl->m_projectSvc ? m_impl->m_projectSvc->project() : nullptr)
  {
    // PaleoEmptyStateLabel 无 Q_OBJECT（Qt 6.11 findChild static_assert 拒绝）——
    // 经 QLabel 基类查（该块只用 setVisible，无派生面）。
    auto *mapEmpty = m_impl->m_mapEmptyState.data();
    QWidget *canvasWidget = m_impl->m_canvasCtl ? m_impl->m_canvasCtl->canvasWidget() : nullptr;
    const auto updateEmptyStates = [proj, mapEmpty, canvasWidget]() {
      const int n = static_cast<int>(proj->mapLayers().size());
      if (mapEmpty) mapEmpty->setVisible(n == 0);
      if (auto *btn = canvasWidget ? canvasWidget->findChild<QToolButton *>(QStringLiteral("mainMapLayersToggleBtn")) : nullptr) {
        btn->setText(n > 0 ? tr("图层 (%1)").arg(n) : tr("图层"));
        QWidget *anchor = canvasWidget->findChild<QWidget *>(QStringLiteral("mainMapCornerActions"));
        if (!anchor) anchor = btn;
        anchor->adjustSize(); anchor->move(qMax(8, canvasWidget->width() - anchor->width() - 8), 8);
      }
    };
    updateEmptyStates();
    connect(proj, &QgsProject::layersAdded, this,
            [updateEmptyStates](const QList<QgsMapLayer *> &) { updateEmptyStates(); });
    connect(proj, &QgsProject::layersRemoved, this,
            [updateEmptyStates](const QStringList &) { updateEmptyStates(); });
  }
}

// 右栏占位 stack + 底栏日志/任务 + 地震剖面/连井/错误历史/3D/Web dock 族
// （原行序 718-877；错误历史 dock 本体在 paleomainwindow_errorhub.cpp）。
void PaleoMainWindow::buildPageDocks()
{
  // ---- right dock: per-page panel stack (placeholders until attachWorkflows) ----
  // 标题随页（pageDockTitles()）；ribbon 里的「参数」钮就是它的 toggleViewAction。
  m_impl->m_rightDock = new PaleoDockWidget(pageDockTitles().first(), this);
  m_impl->m_rightDock->setObjectName(QStringLiteral("pagePanelDock"));
  auto *panelHost = new PaleoPanelHost(m_impl->m_rightDock);
  panelHost->setObjectName(QStringLiteral("rightPanelHost"));
  auto *panelStack = qobject_cast<QStackedLayout *>(panelHost->layout());
  for (const QString &label : pageLabels())
  {
    auto *placeholder = new QLabel(label + tr(" — 面板待实现"), panelHost);
    placeholder->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    placeholder->setMargin(12);
    panelStack->addWidget(placeholder);
  }
  m_impl->m_rightDock->setWidget(panelHost);
  addDockWidget(Qt::RightDockWidgetArea, m_impl->m_rightDock);
  m_impl->m_rightDock->setUserWantsVisible(false);
  m_impl->m_rightDock->setProgrammaticVisible(false);

  // Register before restoreState, even though the conversation service attaches later.
  auto *agent = new PaleoDockWidget(tr("AI Agent"), this);
  agent->setObjectName(QStringLiteral("aiAgentDock"));
  auto *agentHost = new QWidget(agent);
  agentHost->setObjectName(QStringLiteral("aiAgentPanelHost"));
  auto *agentLayout = new QVBoxLayout(agentHost);
  agentLayout->setContentsMargins(0, 0, 0, 0);
  agent->setWidget(agentHost);
  addDockWidget(Qt::RightDockWidgetArea, agent);
  tabifyDockWidget(m_impl->m_rightDock, agent);
  agent->hide();
  agent->toggleViewAction()->setEnabled(false);
  buildWorkspaceInspectorDock();

  // ---- bottom tabs: log + tasks (mounted into WorkbenchShell bottom bar) ----
  auto *bottomTabs = new QTabWidget(this);
  bottomTabs->setObjectName(QStringLiteral("bottomTabs"));
  bottomTabs->setAccessibleName(tr("底部面板页签"));
  // Qt::Widget flags keep the QDialog-based viewer embeddable as a tab page.
  bottomTabs->addTab(new QgsMessageLogViewer(bottomTabs, Qt::Widget), tr("日志"));
  auto *tasks = new QTextEdit(bottomTabs);
  tasks->setObjectName(QStringLiteral("tasksPlaceholder"));
  tasks->setReadOnly(true);
  tasks->setPlaceholderText(tr("任务队列 — 待实现"));
  bottomTabs->addTab(tasks, tr("任务"));
  bottomTabs->hide();

  // ---- seismic section dock (Phase 4: 2D arbitrary line & well section dock) ----
  m_impl->m_seismicSectionDock = new seismic::SeismicSectionDockWidget(tr("地震剖面 / 井震综合"), this);
  m_impl->m_seismicSectionDock->setObjectName(QStringLiteral("seismicSectionDock"));
  auto *router = undoRouter();
  QWidget *sectionContent = m_impl->m_seismicSectionDock->contentWidget();
  const auto bindSectionUndo = [dock = m_impl->m_seismicSectionDock, sectionContent, router] {
    router->registerScope(sectionContent, dock->interpretationNativeUndoStack(), dock->interpretationUndoTarget());
  };
  bindSectionUndo();
  connect(m_impl->m_seismicSectionDock, &seismic::SeismicSectionDockWidget::interpretationUndoScopeChanged,
          router, bindSectionUndo);
  connect(m_impl->m_seismicSectionDock, &seismic::SeismicSectionDockWidget::interpretationUndoStateChanged,
          router, &PaleoUndoGroupRouter::targetChanged);
  m_impl->m_seismicSectionDock->hide(); // 隐藏控制器；内容部件以 IPaleoView 进原生 DockHost
  if (m_impl->m_widgetRegistry)
    m_impl->m_widgetRegistry->registerWidget(QStringLiteral("seismicSectionDock"), m_impl->m_seismicSectionDock);
  // goal/horizon-autotrack — 追踪层位资产登记产出 → 层清单/画布上图
  // （同 dataimport layerDeclared → declare 装配先例）
  connect(m_impl->m_seismicSectionDock, &seismic::SeismicSectionDockWidget::horizonLayerDeclared,
          this, [this](const LayerDeclaration &decl) {
            QString err;
            if (!m_impl->m_layerSvc->declare(decl, &err)) {
              const QString text = tr("层位未能上图：%1").arg(err.isEmpty() ? decl.layerId : err);
              if (statusBar()) paleo::ui::PaleoNotify::statusHint(this, text, 8000);
              PaleoNotify::warning(this, tr("层位上图失败"), text);
            }
          });
  // goal/attr-volume — 时间切片属性层树条目（诚实栅格 URI）→ 上图；
  // 属性体扫描完成 → 3D 体视喂入（三槽切片 + 堆叠层体渲染）。
  connect(m_impl->m_seismicSectionDock,
          &seismic::SeismicSectionDockWidget::timeSliceAttrLayerReady, this,
          [this](const LayerDeclaration &decl) {
            QString err;
            if (!m_impl->m_layerSvc->declare(decl, &err)) {
              const QString text = tr("时间切片未能上图：%1").arg(err.isEmpty() ? decl.layerId : err);
              if (statusBar()) paleo::ui::PaleoNotify::statusHint(this, text, 8000);
              PaleoNotify::warning(this, tr("时间切片上图失败"), text);
            } else if (statusBar())
              paleo::ui::PaleoNotify::statusHint(this, tr("时间切片属性已上图：%1").arg(decl.title), 8000);
          });
  connect(m_impl->m_seismicSectionDock,
          &seismic::SeismicSectionDockWidget::attrVolumeReady, this,
          [this](const seismic::SeismicTaskService::AttributeVolumePreview &preview,
                 bool ok, const QString &message) {
            showAttributeVolumeIn3D(preview, ok, message);
          });

  // ---- 连井剖面主视图与三维地震视口（IPaleoView；退役旧 QDockWidget）----
  WellSectionViewHooks wsHooks; wsHooks.selection = m_impl->m_selection; wsHooks.linkageHub = linkageHub();
  m_impl->m_wellSectionView = new WellSectionView(QStringLiteral("wellSectionDock"), std::move(wsHooks), this);
  m_impl->m_wellSectionView->hide();
  m_impl->m_wellSectionPanel = m_impl->m_wellSectionView->panel();
  m_impl->m_wellSectionPanel->setObjectName(QStringLiteral("wellSectionPanel"));
  seismic::Seismic3DViewHooks s3dHooks; s3dHooks.linkageHub = linkageHub();
  m_impl->m_seismic3dView = new seismic::Seismic3DView(QStringLiteral("seismic3dDock"), std::move(s3dHooks), this);
  m_impl->m_seismic3dView->setProperty("workspaceAllowFloatingPromotion", false); m_impl->m_seismic3dView->hide();
  m_impl->m_seismic3dPanel = m_impl->m_seismic3dView->panel();
  m_impl->m_seismic3dPanel->setObjectName(QStringLiteral("seismic3dPanel"));
  m_impl->m_seismic3dPanel->setProperty("workspaceAllowFloatingPromotion", false);

  // ---- web shell dock (goal/webui-host): embed already-built web services.
  // Hidden by default; the WebViewPanel inside is lazily constructed on first
  // show / first URL submit, so app startup never pays QtWebEngineProcess
  // cost (the panel itself lazily instantiates QWebEngineView on setUrl).
  auto *webDock = new QDockWidget(tr("Web 服务"), this);
  webDock->setObjectName(QStringLiteral("webServiceDock"));
  auto *webHost = new QWidget(webDock);
  webHost->setObjectName(QStringLiteral("webServiceHost"));
  auto *webLay = new QVBoxLayout(webHost);
  webLay->setContentsMargins(PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm, PaleoTheme::tokens().spacingSm); // spacing.sm panel padding
  webLay->setSpacing(PaleoTheme::tokens().spacingXs);                  // spacing.xs between bar and view
  auto *addrRow = new QHBoxLayout;
  addrRow->setSpacing(PaleoTheme::tokens().spacingXs);
  auto *addrEdit = new QLineEdit(webHost);
  addrEdit->setObjectName(QStringLiteral("webAddressEdit"));
  addrEdit->setAccessibleName(tr("Web 服务地址"));
  addrEdit->setPlaceholderText(tr("http:// 或 https:// 服务地址"));
  addrEdit->setClearButtonEnabled(true);
  auto *addrOpen = new QPushButton(tr("打开"), webHost);
  addrOpen->setObjectName(QStringLiteral("webOpenButton"));
  addrRow->addWidget(addrEdit, 1);
  addrRow->addWidget(addrOpen);
  webLay->addLayout(addrRow);
  webDock->setWidget(webHost);
  addDockWidget(Qt::RightDockWidgetArea, webDock);
  webDock->hide(); // toggle via the top-bar button below

  // The panel below the address row is created on first dock show or first
  // URL submit — whichever comes first.
  const auto ensureWebPanel = [webHost, webLay]() -> WebViewPanel * {
    auto *panel = webHost->findChild<WebViewPanel *>(QStringLiteral("webViewPanel"));
    if (!panel)
    {
      panel = new WebViewPanel(webHost);
      panel->setObjectName(QStringLiteral("webViewPanel"));
      webLay->addWidget(panel, 1);
    }
    return panel;
  };
  connect(webDock, &QDockWidget::visibilityChanged, this,
          [ensureWebPanel](bool visible) {
            if (visible)
              ensureWebPanel();
          });
  const auto openWebUrl = [this, addrEdit, ensureWebPanel] {
    QString text = addrEdit->text().trimmed();
    if (text.isEmpty())
      return;
    // Shell for already-running services: bare host[:port]/host/path → http.
    if (!text.contains(QStringLiteral("://")))
      text.prepend(QStringLiteral("http://"));
    WebViewPanel *panel = ensureWebPanel();
    if (!panel->setUrl(QUrl(text)) && !panel->lastError().isEmpty())
      QgsMessageLog::logMessage(panel->lastError(), QStringLiteral("Paleo"),
                              Qgis::MessageLevel::Warning);
  };
  connect(addrOpen, &QPushButton::clicked, this, openWebUrl);
  connect(addrEdit, &QLineEdit::returnPressed, this, openWebUrl);
}

void PaleoMainWindow::buildVisualizationWorkspace() {
  auto *visualizations = new QWidget(m_impl->m_centerStack);
  auto *visualLayout = new QVBoxLayout(visualizations);
  visualLayout->setContentsMargins(0, 0, 0, 0); visualLayout->setSpacing(0);
  m_impl->m_visualizationTabs = new QTabBar(visualizations);
  m_impl->m_visualizationTabs->setObjectName(QStringLiteral("visualizationTabs"));
  m_impl->m_visualizationTabs->setAccessibleName(tr("可视化视图"));
  m_impl->m_visualizationTabs->setDocumentMode(true);
  m_impl->m_visualizationTabs->setExpanding(false);
  m_impl->m_visualizationTabs->setUsesScrollButtons(true);
  m_impl->m_visualizationTabs->setTabsClosable(true);
  WorkspaceDockDocuments::Host host;
  host.currentPage = [this] { return m_impl->m_currentPage; };
  host.showPage = [this](const QString &pageId) { showPage(pageId); };
  host.showStartup = [this] { showStartup(); };
  // W4：预览页是中央文档——没有工厂的 preview:<页键> 交给预览组件开，关标签前问未保存 TOP。
  host.canOpenDocument = [this](const QString &id) {
    return m_impl->m_previewTabs && m_impl->m_previewTabs->canRestoreDocumentById(id);
  };
  host.openDocument = [this](const QString &id) { return m_impl->m_previewTabs && m_impl->m_previewTabs->openDocumentById(id); };
  host.mayClose = [this](const QString &id) { return !m_impl->m_previewTabs || m_impl->m_previewTabs->mayCloseDocument(id); };
  wireWellSectionDocumentHost(host); // #1650/#1660：well_section:<id> 会话恢复 + 脏标签关闭否决
  wireExtraDocumentHosts(host);
  m_impl->m_workspaceDocuments = new WorkspaceDockDocuments(m_impl->m_visualizationTabs, m_impl->m_workspaceStack, host);
  if (m_impl->m_previewTabs) m_impl->m_previewTabs->setWorkspaceDocuments(m_impl->m_workspaceDocuments);
  connect(m_impl->m_workspaceDocuments, &WorkspaceDockDocuments::currentChanged, this,
          [this](const QString &id) {
    if (id != QStringLiteral("seismicSectionDock") && id != QStringLiteral("seismic3dDock"))
      return;
    QTimer::singleShot(0, this, [this, id] {
      if (!m_impl->m_projectSvc || m_impl->m_projectSvc->isOpening() || m_impl->m_projectSvc->projectPath().isEmpty() ||
          !m_impl->m_workspaceDocuments || m_impl->m_workspaceDocuments->currentDocumentId() != id)
        return;
      if (id == QStringLiteral("seismic3dDock")) {
        if (m_impl->m_seismic3dPanel && !m_impl->m_seismic3dPanel->volume())
          syncSeismicVolumeToDocks(false);
      } else if (m_impl->m_seismicSectionDock && !m_impl->m_seismicSectionDock->volume()) {
        syncSeismicVolumeToDocks(false);
      }
    });
  });
  connect(m_impl->m_workspaceDocuments, &WorkspaceDockDocuments::documentClosed, this, [this](const QString &docId) {
    if (docId == QLatin1String("seismicSectionDock") && m_impl->m_seismicSectionDock)
      undoRouter()->clearScopeFocus(m_impl->m_seismicSectionDock->contentWidget());
  });
  connect(m_impl->m_workspaceDocuments, &WorkspaceDockDocuments::documentUserActivated, this,
          [this](const QString &id) {
    if (id == QStringLiteral("seismicSectionDock") || id == QStringLiteral("seismic3dDock"))
      syncSeismicVolumeToDocks(true); // 用户明确点击：允许加载 >2GB 体
  });
  installWorkspaceFocus(this, m_impl->m_visualizationTabs, visualLayout);
  connect(m_impl->m_workspaceDocuments, &WorkspaceDockDocuments::currentChanged, this,
          [this](const QString &) { syncWorkspaceContextBar(); });
  connect(m_impl->m_visualizationTabs, &QTabBar::currentChanged, this,
          [this](int) { syncWorkspaceContextBar(); });
  syncWorkspaceContextBar();
  setupWorkspaceDockHost(visualizations, visualLayout);
  m_impl->m_centerStack->addWidget(visualizations);

  auto *corrHost = new QStackedWidget(m_impl->m_workspaceStack);
  corrHost->setObjectName(QStringLiteral("correlationPageHost"));
  auto *ph = new QWidget(corrHost);
  ph->setObjectName(QStringLiteral("stratigraphyUnavailablePlaceholder"));
  PaleoTheme::styleSurfaceContainer(ph, PaleoTheme::SurfaceRole::Surface);
  (new QVBoxLayout(ph))->addWidget(new QLabel(tr("地层对比工作流未初始化"), ph), 1, Qt::AlignCenter);
  corrHost->addWidget(ph);
  corrHost->setCurrentWidget(ph);
  m_impl->m_workspaceStack->addWidget(corrHost);
  if (m_impl->m_workspaceDocuments && m_impl->m_workspaceDocuments->isNativeDockMode())
    m_impl->m_workspaceDocuments->registerSurfaceWidget(QStringLiteral("correlation"), corrHost, tr("地层对比"), true, false);

  bindCommand(QStringLiteral("shell.onClassificationChanged"), [this](const QVariantMap &params) {
    const QStringList horizons = params.value(QStringLiteral("horizons")).toStringList();
    if (auto *chips = findChild<HorizonChipBar *>()) chips->reloadHorizons();
    if (m_impl->m_subIntervalSelectorBar) {
      const QString dir = m_impl->m_projectSvc ? QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath() : QString();
      m_impl->m_subIntervalSelectorBar->reloadFromProject(dir, horizons);
    }
    // horizonCombo：历史兼容刷新名单；分析身份走 SubIntervalSelectorBar → UnitSelection。
    auto *constraint = findChild<ConstraintPage *>();
    for (auto *combo : findChildren<QComboBox *>(QStringLiteral("horizonCombo"))) {
      if (constraint && constraint->isAncestorOf(combo)) continue;
      const auto selected = combo->currentText(); combo->clear(); combo->addItems(horizons);
      if (horizons.contains(selected)) combo->setCurrentText(selected);
    }
    if (constraint) constraint->setHorizons(horizons);
    if (m_impl->m_selection && !horizons.isEmpty() && !horizons.contains(m_impl->m_selection->activeHorizon())) {
      if (m_impl->m_layerSvc) {
        m_impl->m_layerSvc->setActiveHorizon(horizons.first());
        if (m_impl->m_layerSvc->activeHorizon() == horizons.first())
          m_impl->m_selection->setActiveHorizon(horizons.first());
      } else {
        m_impl->m_selection->setActiveHorizon(horizons.first());
      }
    }
  });

  if (m_impl->m_projectSvc) {
    connect(m_impl->m_projectSvc, &QgisProjectService::projectAboutToClose, this, [this] {
      if (m_impl->m_subIntervalSelectorBar)
        m_impl->m_subIntervalSelectorBar->reloadFromProject({}, {});
      if (m_impl->m_workspaceDocuments && !m_impl->m_projectSvc->projectPath().isEmpty()) {
        QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
        const QByteArray dl = m_impl->m_workspaceDocuments->saveDockLayout();
        saveViewSession(s, m_impl->m_projectSvc->projectPath(), m_impl->m_workspaceDocuments->saveSession(), readRecentProjects());
        saveViewDockLayout(s, m_impl->m_projectSvc->projectPath(), dl, readRecentProjects()); saveGlobalDockLayout(s, dl);
      }
      if (m_impl->m_workspaceDocuments)
        m_impl->m_workspaceDocuments->closeAll();
    });
  }
}

namespace { constexpr int kWorkspaceLayoutSchemaVersion = 3; } // P3: ADS docking resets legacy positions once

void PaleoMainWindow::saveWindowState()
{
  WorkspaceLayoutScope ordinaryLayout(this);
  QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
  s.setValue(QStringLiteral("ui/layout/schemaVersion"), kWorkspaceLayoutSchemaVersion);
  s.setValue(QStringLiteral("windowGeometry"), saveGeometry());
  auto intent = m_impl->m_dockManager->captureIntent();
  intent.insert(QStringLiteral("inspectorBeforeAgent"), paleo::mainwindow_internal::inspectorPrecedesAgent(this));
  s.setValue(QStringLiteral("windowState"), saveState());
  s.setValue(QStringLiteral("windowDockIntent"), intent);
  // lastPage 不再写入：#565 起恢复侧固定打开工区看板（读取已删，写即死写）。
  if (m_impl->m_workspaceDocuments) {
    const QByteArray dl = m_impl->m_workspaceDocuments->saveDockLayout();
    const bool projectOpen = m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty();
    // 仅在工程打开且宿主非空时更新全局布局；空载荷会删除全局键，同样不得执行。
    if (projectOpen && !dl.isEmpty()) saveGlobalDockLayout(s, dl);
    if (projectOpen) {
      saveViewSession(s, m_impl->m_projectSvc->projectPath(), m_impl->m_workspaceDocuments->saveSession(), readRecentProjects());
      saveViewDockLayout(s, m_impl->m_projectSvc->projectPath(), dl, readRecentProjects());
    }
  }
}

int PaleoMainWindow::restoreViewSession(quint64 openedSession)
{
  if (!m_impl->m_workspaceDocuments || !m_impl->m_projectSvc) return 0;
  const QString path = m_impl->m_projectSvc->projectPath();
  // 工程已经切走或关掉：什么都不做。
  if (m_impl->m_projectSvc->sessionId() != openedSession || path.isEmpty()) return 0;
  QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
  const auto session = loadViewSession(s, path);
  // 新工程会话：上一工程的自动装载记账不得让恢复路径跳过体同步。
  m_impl->m_seismicAutoLoadedPaths.clear();
  const int n = m_impl->m_workspaceDocuments->restoreSession(session, {}, [this, openedSession] {
    return !m_impl->m_projectSvc || m_impl->m_projectSvc->sessionId() != openedSession || m_impl->m_projectSvc->isOpening();
  });
  const QString projDl = m_impl->m_projectSvc->readProjectEntry(QStringLiteral("paleo"), QStringLiteral("workspaceDockLayoutV2"));
  m_impl->m_workspaceDocuments->restoreDockLayoutWithFallback(candidateDockLayouts(s, path, projDl));
  return n;
}

void PaleoMainWindow::restoreWindowState()
{
  QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
  const QByteArray geom = s.value(QStringLiteral("windowGeometry")).toByteArray();
  const QSize fallback = paleo::ui_detail::boundedToAvailable(QSize(1920, 1200), paleo::ui_detail::availableSizeFor(this));
  const bool restored = !geom.isEmpty() && restoreGeometry(geom);
  // Only at startup: an old normal window can fit little more than the title and
  // ribbon. Recover a usable canvas without imposing any live resize constraint.
  const QSize minimumRestore = QSize(360, 240).boundedTo(fallback);
  if (!restored || (!isMaximized() && !isFullScreen() &&
                    (width() < minimumRestore.width() || height() < minimumRestore.height())))
    resize(fallback);
  const QByteArray state = s.value(QStringLiteral("windowState")).toByteArray();
  const bool hasIntent = s.contains(QStringLiteral("windowDockIntent"));
  const int schemaVer = s.value(QStringLiteral("ui/layout/schemaVersion"), 0).toInt();
  if (!state.isEmpty() && hasIntent && schemaVer < kWorkspaceLayoutSchemaVersion)
  {
    // P3 upgrade: old dock positions are not converted — reset once while keeping open views.
    const int width = PaleoTheme::tokens().spacingLg * 9;
    resizeDocks({m_impl->m_leftDock, m_impl->m_dataListDock}, {width, width}, Qt::Horizontal);
    s.remove(QStringLiteral("ui/workspace/dockLayout"));
    s.setValue(QStringLiteral("ui/layout/schemaVersion"), kWorkspaceLayoutSchemaVersion);
  }
  else if (!state.isEmpty())
  {
    // 旧版设置没有 windowDockIntent：意愿还原用恢复前的快照兜底。
    QVariantMap intent;
    if (hasIntent)
      intent = s.value(QStringLiteral("windowDockIntent")).toMap();
    else
      m_impl->m_rightDock->setUserWantsVisible(true); // 原版有布局、无意愿键时的参数面板默认值
    setProperty("inspectorBeforeAgent", intent.value(QStringLiteral("inspectorBeforeAgent")).toBool());
    if (!m_impl->m_dockManager->restoreLayout(state, hasIntent ? &intent : nullptr)) {
      m_impl->m_dockManager->restoreDefaultLayout();
      paleo::ui::PaleoNotify::statusHint(this, tr("窗口布局无法读取，已恢复默认布局。"), 8000);
    }
  }
  else {
    const int width = PaleoTheme::tokens().spacingLg * 9;
    resizeDocks({m_impl->m_leftDock, m_impl->m_dataListDock}, {width, width}, Qt::Horizontal);
  }
  // Page restore happens in onProjectOpened (a page without a project is empty).
}

// ---------------------------------------------------------------------------
// D11 临时配准（手工仿射 → DERIVED + 水印图层）
// ---------------------------------------------------------------------------
void PaleoMainWindow::setRegistrationWorkflow(RegistrationWorkflow *workflow)
{
  // #973 批3：接线只在本 setter 打一次。重复注入先摘旧实例发往本窗的
  // 全部接线再重接（防御双连；生产/测试装配只调一次）。
  if (m_impl->m_registrationWf == workflow)
    return;
  if (m_impl->m_registrationWf)
    m_impl->m_registrationWf->disconnect(this);
  m_impl->m_registrationWf = workflow;
  if (!m_impl->m_registrationWf)
    return;
  // W3：编排在 workflow/registration（catalog 写 + 图层实例化 + 计数）；
  // 壳只接信号做状态栏文案/画布水印/zoomToLayer。
  connect(m_impl->m_registrationWf, &RegistrationWorkflow::registrationFailed, this,
          [this](const QString &text) {
            if (statusBar())
              paleo::ui::PaleoNotify::statusHint(this, text, 8000);
            QgsMessageLog::logMessage(text, QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
          });
  connect(m_impl->m_registrationWf, &RegistrationWorkflow::provisionalRegistered, this,
          [this](const QString &layerId, const QString &title, int featureCount) {
            if (m_impl->m_canvasCtl)
              m_impl->m_canvasCtl->zoomToLayer(layerId);
            if (statusBar())
              paleo::ui::PaleoNotify::statusHint(this,
                  tr("临时配准已上图：%1 · %2 个要素（手工仿射，非权威坐标）").arg(title).arg(featureCount), 8000);
          });
  connect(m_impl->m_registrationWf, &RegistrationWorkflow::provisionalLayerCountChanged, this,
          [this](int n) {
            m_impl->m_provisionalLayers = n; // 单向锁存语义原样（计数只增）
            if (m_impl->m_decorMgr)
              m_impl->m_decorMgr->setWatermarkEnabled(n > 0);
          });
}

void PaleoMainWindow::applyProvisionalRegistration(const QString &assetId,
                                                   const QVariantMap &params)
{
  // #973 批3：workflow 归组装根（setRegistrationWorkflow 注入）。未注入是
  // 装配缺口——状态栏明确失败，不再隐式自建。
  if (!m_impl->m_registrationWf)
  {
    if (statusBar())
      paleo::ui::PaleoNotify::statusHint(this, tr("临时配准服务未注入，无法应用临时配准"), 8000);
    return;
  }
  m_impl->m_registrationWf->applyProvisionalRegistration(assetId, params);
}
