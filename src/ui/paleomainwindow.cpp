// 层：视图
// paleomainwindow 本体（方向 83 拆分后）：壳生命周期域——构造/析构/关窗、
// buildShell 六段编排（各段实现见 paleomainwindow_docks/_status/_errorhub/
// _ribbon/_shortcuts.cpp）、主题切换、窗口状态与画布范围持久化、工程边界
// 清理（resetProjectScopedState/onProjectOpened）、C1/#282 保存流、T29 闪烁
// 定位、D11 临时配准、地震体后台装载。页切换在 _pages.cpp、工程打开/导入
// 编排在 _project.cpp。
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "workspacefocus.h"
#include "host/ipaleoshellhost.h"
#include "host/iprojectsaveparticipant.h"
#include "paleomainwindow_internal.h"
#include <cmath>
#include "uienv_internal.h"

#include "paleodockmanager.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/docking/dockhost.h"
#include "ui/docking/shellwidgetregistry.h"

#include "paleotheme.h" // T32：焦点环/mono 数字面 token 出口；暗色翻案 token 全集
#include "interactionhighlight.h" // #1001：闪烁定位取主题 primary
#include "metadata/faultsetstore.h" // #1003：析构处 unique_ptr 需完整类型
#include "metadata/wellsectionstore.h"
#include "datapreview/datapreviewtabs.h"
#include "decorations/paleodecorations.h"
#include "edittools/editingtoolbar.h"
#include "horizonchipbar.h"
#include "subintervalselectorbar.h"
#include "workbench/mappingworkbenchcommandcontroller.h"
#include "../domain/mappinghorizons.h"
#include "layout/mapbookcontroller.h" // #148：工程关闭时 resetProject
#include "layout/mapbookpanel.h"
#include "notifications/paleonotify.h"
#include "pages/pageshared.h" // kPageIds（W4 跨 TU 页序表）
#include "pages/predictpage.h" // setHorizons（工程打开填充预测页层位下拉）
#include "pages/constraintpage.h" // setHorizons（同上，单因素页）
#include "pages/validatepage.h" // clearResults（工程边界清验证产物展示）
#include "pages/wellpredictionpanel.h" // #1094：只读工程禁用修订/保存/撤销
#include "pages/datapage.h"
#include "pages/datalist.h"
#include "pages/dataopsimportui.h"
#include "pages/wellsitingpanel.h"
#include "correlation/petrophyspanel.h"
#include "shortcuts/shortcutcatalog.h" // 方向63：注册表健康度进启动日志
#include "help/whatsthiscatalog.h"     // 方向63：壳控件 whatsThis 回填
#include <QComboBox> // findChildren<QComboBox*>（层位下拉 chip 联动）
#include <QSignalBlocker>
#include <QGuiApplication>
#include <QScreen>
#include "ui/seismic3d/seismic3dviewpanel.h"
#include "ui/seismic3d/seismic3dviewportwidget.h" // 3D 视口 presetView/fitToBounds
#include "ui/seismicsection/seismicsectiondockwidget.h"
#include "ui/layers/layertreepanel.h" // setLayerProfileService 接 treeModel 需完整类型
#include "../catalog/datacatalog.h"
#include "../domain/arearules.h"
#include "../linkage/seismicmaplink.h"
#include "../linkage/selectioncontext.h" // ctor 的 activeHorizonChanged 接线
#include "../workflow/sectionworkbench.h" // m_sectionWorkbench->cancelPreviewData（resetProjectScopedState）
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgislayerprofile.h"
#include "../qgis/qgiseditingservice.h" // resolveDirtyLayerEdits 走编辑服务提交/回滚

#include "../services/paleotask.h"
#include "../services/toolavailability.h" // 全局门控（无工程置灰导入命令）
#include "../domain/fspathutils.h" // #291 QString↔filesystem::path 走 UTF-16（MSVC 窄构造按 ANSI 解码）
#include "../workflow/registration.h"
#include "host/shellhookregistry.h"
#include "domain/seismic/sgyvolume.h"
#include "metadata/paleoprojectstore.h"
#include "qgis/projectmapreference_canvas.h" // restoreCanvasExtent 的跨 CRS 范围换算

#include <qgis.h> // Qgis::MapToolUnit / MessageLevel
#include <qgscoordinatereferencesystem.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsrectangle.h>
#include <qgssnappingutils.h>
#include <qgsproject.h>
#include "actionguard.h"
#include "paleonotify.h"
#include <qgsmessagelog.h>
#include <qgsrubberband.h>
#include <qgsgeometry.h>
#include <qgsvectorlayer.h>

#include <QCloseEvent>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QListWidget>
#include <QPointer>
#include <QProgressBar>
#include <QSettings>
#include <QStackedWidget>
#include <QStatusBar>
#include "attributetablepanel.h"
#include <QTableWidget>
#include <QTimer>
#include <QShowEvent>
#include <QWindow>
#include "windowsizing_internal.h"

#include <memory>

// §42 shell: six-page workflow chain as ribbon tabs on top, layer tree left,
// page panel right, log/tasks bottom, startup page stacked under the
// workspace. The header fixes the member set, so the page table and
// cross-widget lookups live at file scope / via objectName (same discipline
// as qgiscanvascontroller.cpp).
namespace
{
using paleo::ui_detail::isOffscreen;
using paleo::mainwindow_internal::readRecentProjects;
using paleo::mainwindow_internal::writeRecentProjects;
} // namespace

PaleoMainWindow::PaleoMainWindow(QgisCanvasController *canvasCtl,
                                 QgisProjectService *projectSvc,
                                 QgisLayerService *layerSvc,
                                 ToolAvailabilityService *tools,
                                 SelectionContext *selection,
                                 StratigraphyWorkflow *stratigraphy,
                                 QWidget *parent)
  : QMainWindow(parent)
  , m_impl(std::make_unique<Impl>())
{
  m_impl->m_canvasCtl = canvasCtl;
  m_impl->m_projectSvc = projectSvc;
  m_impl->m_layerSvc = layerSvc;
  m_impl->m_tools = tools;
  m_impl->m_selection = selection;
  Q_UNUSED(stratigraphy);
  m_impl->m_referencePanelRegistry = new paleo::workbench::MappingReferencePanelRegistry(this);
  // 暗色翻案（DESIGN.md 决策日志 2026-09-28）：main() 落的浅色只是无用户
  // 设置时的缺省；窗口构造按 QSettings 显式钉一次（读取无副作用——写只
  // 发生在用户切换主题时，测试路径不产生新写者）。
  PaleoTheme::applyTheme(PaleoTheme::themeFromSettings());
  // 密度同口径：构造按 QSettings 钉一次（缺省 comfort；表行高兜底扫在
  // reapplyThemeChrome，覆盖 buildShell 后建的全部表）。
  PaleoTheme::applyDensity(PaleoTheme::densityFromSettings());
  buildShell();

  // ---- m2(D): 页面图层档案（m1 接缝消费）----
  // 四个编图页各有一份档案（QgisLayerProfileService 的页面档案表）；页切换
  // 与层位 chip 切换都会重应用。档案应用后画布随图层树勾选态刷新
  // （QgsLayerTreeMapCanvasBridge 节律），这里再补一次显式 refresh 兜底。
  // 档案服务本体由组装根创建并经 setLayerProfileService 注入；视图端
  // profileApplied → refresh 的信号接线在 setter 内完成。
  if (m_impl->m_selection)
  {
    // chip 切换 = setActiveHorizon（chipbar 里 layerSvc 先、接受后再改
    // selection）+ 重应用当前页档案。queued：档案过滤读到已同步的新层位。
    connect(m_impl->m_selection, &SelectionContext::activeHorizonChanged, this,
            [this](const QString &h) {
              // 已选层段时，单因素兼容框继续指向该层段上界。
              auto *constraint = m_impl->m_selection->activeUnit().isValid() ? findChild<ConstraintPage *>() : nullptr;
              for (auto *combo : findChildren<QComboBox *>(QStringLiteral("horizonCombo")))
                if (!constraint || !constraint->isAncestorOf(combo))
                  combo->setCurrentText(h);
              QMetaObject::invokeMethod(
                  this, [this] { applyCurrentPageProfile(); }, Qt::QueuedConnection);
            });
  }

  if (m_impl->m_projectSvc)
  {
    connect(m_impl->m_projectSvc, &QgisProjectService::projectAboutToClose, this,
            [this] { resetProjectScopedState(); });
    connect(m_impl->m_projectSvc, &QgisProjectService::projectOpened, this,
            [this](const QString &) { onProjectOpened(); });
    // 全局门控跟随工程开合：无工程时 check() 一律返回失败原因，
    // availabilityChanged 由 attach 侧把原因刷到被门控的命令上。
    // 不走 showStartup/onProjectOpened——showStartup 也是「回首页」导航。
    const auto syncProjectGate = [this] {
      if (m_impl->m_tools && m_impl->m_projectSvc)
      {
        const bool open = !m_impl->m_projectSvc->projectPath().isEmpty();
        m_impl->m_tools->setGlobalGate(open, open ? QString() : tr("先新建或打开工程"));
      }
    };
    connect(m_impl->m_projectSvc, &QgisProjectService::projectOpened, this,
            [syncProjectGate](const QString &) { syncProjectGate(); });
    connect(m_impl->m_projectSvc, &QgisProjectService::projectClosed, this, syncProjectGate);
    syncProjectGate();
    // #282：writeProject 落盘后 setFileName 重靶权威路径，QGIS 把「文件名
    // 变更」计为未保存改动——内容刚整本写入，这里把状态拉回干净。否则标题
    // [*] 保存后常驻，且切工程/关窗会拿刚保存过的工程反复询问。
    connect(m_impl->m_projectSvc, &QgisProjectService::projectWritten, this, [this] {
      if (QgsProject *p = m_impl->m_projectSvc ? m_impl->m_projectSvc->project() : nullptr)
        p->setDirty(false);
    });
    // 窗口标题/修改标记：dirty → [*] 显示，保存/改名 → 刷新工程名。
    if (QgsProject *proj = m_impl->m_projectSvc->project())
    {
      connect(proj, &QgsProject::isDirtyChanged, this, [this](bool dirty) {
        setWindowModified(dirty);
        syncWorkbenchShellState();
      });
      connect(proj, &QgsProject::projectSaved, this, [this] {
        setWindowModified(false);
        updateWindowTitle();
      });
      connect(proj, &QgsProject::fileNameChanged, this,
              [this] { updateWindowTitle(); });
    }
  }

  m_impl->m_dockManager->captureDefaultLayout();
  restoreWindowState();
  showStartup(); // Restore dock intent first; the home page has no project panels.

  // 方向63：快捷键注册表健康度进启动日志（冲突 warning / 遮蔽 info），
  // 外壳控件按清单回填 whatsThis（页面板在 attachWorkflows 末尾再补一轮）。
  paleo::shortcuts::logConflictsOnce();
  paleo::help::applyWhatsThis(this);
}

PaleoMainWindow::~PaleoMainWindow()
{
  if (auto cb = std::move(m_impl->m_beforeDestroy)) cb();
  paleo::mainwindow_internal::finishReferenceDockLayout(this);
  // #777：先断开画布 destroyed 接线（见 m_sectionCaptureConn 头注释）——本类
  // 析构函数体内 vptr 仍为派生类，断开安全；否则画布作为子对象在 ~QObject
  // 阶段删除时才触发该 lambda，会写已降级对象触发 UBSan vptr。
  disconnect(m_impl->m_sectionCaptureConn);
  if (m_impl->m_horizonFlashTimer)
  {
    m_impl->m_horizonFlashTimer->stop();
    delete m_impl->m_horizonFlashTimer.data();
  }
  if (m_impl->m_horizonFlashBand)
  {
    delete m_impl->m_horizonFlashBand.data();
  }
  teardownSectionCaptureTool();
  // Disconnect all child & external-service signals targeting this window BEFORE
  // m_impl is destroyed, so ~QMainWindow() / ~QObject() child teardown cannot
  // invoke PaleoMainWindow slots/lambdas on a null/destroyed m_impl.
  for (QObject *child : findChildren<QObject *>())
  {
    child->disconnect(this);
  }
  if (m_impl->m_canvasCtl)
  {
    m_impl->m_canvasCtl->disconnect(this);
    if (auto *c = m_impl->m_canvasCtl->canvas())
      c->disconnect(this);
  }
  if (m_impl->m_projectSvc)
    m_impl->m_projectSvc->disconnect(this);
  if (m_impl->m_layerSvc)
    m_impl->m_layerSvc->disconnect(this);
  if (m_impl->m_selection)
    m_impl->m_selection->disconnect(this);
  // #1003/#973 第二批：剖面编辑/断层两库归组装根（AppContext 值成员），本窗
  // 只持非拥有指针，换工程由组装根值重绑；析构无需处理。
}

void PaleoMainWindow::setLayerProfileService(QgisLayerProfileService *service)
{
  if (m_impl->m_profileSvc == service) return;
  if (m_impl->m_profileAppliedConn) { disconnect(m_impl->m_profileAppliedConn); m_impl->m_profileAppliedConn = {}; }
  m_impl->m_profileSvc = service;
  if (!m_impl->m_profileSvc) return;
  if (m_impl->m_layerPanel) m_impl->m_profileSvc->setLayerTreeModel(m_impl->m_layerPanel->layerTreeModel());
  m_impl->m_profileAppliedConn = connect(m_impl->m_profileSvc, &QgisLayerProfileService::profileApplied, this, [this] {
    if (m_impl->m_canvasCtl && m_impl->m_canvasCtl->canvas()) m_impl->m_canvasCtl->canvas()->refresh();
  });
}

void PaleoMainWindow::applyCurrentPageProfile()
{
  if (!m_impl->m_profileSvc) {
    if (paleo::pagesinternal::kPageIds.contains(m_impl->m_currentPage) && !m_impl->m_profileMissingWarned) {
      m_impl->m_profileMissingWarned = true;
      if (statusBar()) paleo::ui::PaleoNotify::statusHint(this, tr("图层档案服务未注入，页面图层档案不可用"), 8000);
    }
    return;
  }
  if (!paleo::pagesinternal::kPageIds.contains(m_impl->m_currentPage)) return;
  m_impl->m_profileSvc->applyPageProfile(m_impl->m_currentPage);
}

void PaleoMainWindow::addDockWidget(Qt::DockWidgetArea area, QDockWidget *dock)
{
  QWidget *inner = dock ? dock->widget() : nullptr;
  m_impl->m_dockManager->addDock(area, dock);
  if (m_impl->m_widgetRegistry && dock) {
    if (!dock->objectName().isEmpty())
      m_impl->m_widgetRegistry->registerWidget(dock->objectName(), dock, QStringLiteral("dock"));
    else
      m_impl->m_widgetRegistry->registerWidgetRole(QStringLiteral("dock"), dock);
    if (inner && !inner->objectName().isEmpty()) {
      const QString key = inner->objectName() == QLatin1String("dataListPanel")
                              ? QStringLiteral("dataListHost")
                              : inner->objectName();
      m_impl->m_widgetRegistry->registerWidget(key, inner);
    }
  }
}

// §42 壳构建编排：六段按原文行序逐段调用（方向 83 拆 TU 前 buildShell 为
// 单函数巨石；拆分只加函数边界，语句序/连接序零变化）。
void PaleoMainWindow::buildShell()
{
  m_impl->m_widgetRegistry = new paleo::docking::ShellWidgetRegistry(this, this);
  m_impl->m_dockManager = new PaleoDockManager(this, QStringLiteral("ui/layout/workbench"));
  // 布局恢复会经 setVisible 把页策略隐藏误记成用户意愿——capture 取
  // 意愿快照，apply 还愿意愿后按当前页重落 dock 策略（不切页，避免
  // 图层档案重应用与工具停用的副作用）。
  m_impl->m_dockManager->setIntentHooks(
      {[this] {
         QVariantMap intent;
         for (auto *dock : findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly))
           if (auto *pd = qobject_cast<PaleoDockWidget *>(dock))
             intent.insert(dock->objectName(), pd->userWantsVisible());
         return intent;
       },
       [this](const QVariantMap &intent) {
         for (auto *dock : findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly))
           if (auto *pd = qobject_cast<PaleoDockWidget *>(dock))
             if (intent.contains(dock->objectName()))
               pd->setUserWantsVisible(intent.value(dock->objectName()).toBool());
         if (paleo::pagesinternal::kPageIds.contains(m_impl->m_currentPage))
         {
           paleo::mainwindow_internal::applyPageDockPolicy(
               m_impl->m_currentPage, {m_impl->m_leftDock, m_impl->m_dataListDock,
                               m_impl->m_wellSectionDock, m_impl->m_previewMaximized,
                               m_impl->m_rightDock, m_impl->m_inspectorDock}, this);
         }
       }});
  // R6 #835（用户 2026-10-31 决定「不要限制」，取代 PLAN §42.11 的 1280×800 最小窗口）：
  // 不再设置主窗口最小尺寸，只保留 Qt 布局自然下限。

  // ---- center: startup page stacked under the workspace ----
  buildCenterArea();

  // ---- left dock: 图层平台（档案工具条 + 图层树面板） + 空态同步 ----
  buildLayerTreeDock();

  // ---- right placeholder / bottom log+tasks / seismic / well section /
  //      error history / 3D / web dock 族 ----
  buildPageDocks();

  if (m_impl->m_widgetRegistry) {
    for (const char *id : {"layerTreeView", "workspaceInspectorPanel", "bottomTabs",
                           "wellSectionPanel", "seismic3dPanel"}) {
      if (auto *w = findChild<QWidget *>(QLatin1String(id)))
        m_impl->m_widgetRegistry->registerWidget(QLatin1String(id), w);
    }
  }

  // ---- ribbon 骨架（页签 / 文件菜单 / 右侧按钮组；右侧组要挂 Web dock
  //      的 toggleViewAction，所以放在 dock 建好之后）----
  setupWorkbenchMenus();

  // ---- status bar 族（层位/坐标/比例尺/CRS/来源 + 错误胶囊 + 打开进度）----
  buildStatusBar();

  // P6：工作台外壳成为唯一默认外壳。
  installWorkbenchShellChrome();
  QTimer::singleShot(0, this, [this] { reapplyThemeChrome(); });
}

void PaleoMainWindow::reapplyThemeChrome()
{
  setStyleSheet(QString());
  setContentsMargins(0, 0, 0, 0);
  if (m_impl->m_workbenchShell)
    m_impl->m_workbenchShell->applyTheme();
  if (m_impl->m_dockHost)
    m_impl->m_dockHost->applyTheme();
  // 表行高不随 QSS 走——补扫一遍（新建的表也在此统一落档）。
  PaleoTheme::applyDensityToViewTree(this);
}

void PaleoMainWindow::setCompactDensityEnabled(bool compact)
{
  // 唯一密度写者：只有用户显式切换（面板菜单「紧凑密度」勾选）才写盘。
  PaleoTheme::writeDensityToSettings(
      compact ? PaleoTheme::Density::Compact : PaleoTheme::Density::Comfort);
  PaleoTheme::applyDensity(
      compact ? PaleoTheme::Density::Compact : PaleoTheme::Density::Comfort);
  reapplyThemeChrome();
  if (statusBar())
    paleo::ui::PaleoNotify::statusHint(this, compact ? tr("已切换到紧凑密度") : tr("已切换到宽松密度"),
                             4000);
}

void PaleoMainWindow::setDarkThemeEnabled(bool dark)
{
  // 唯一主题写者：只有用户显式切换（面板菜单「深色模式」勾选）才写盘。
  PaleoTheme::writeThemeToSettings(
      dark ? PaleoTheme::Theme::Dark : PaleoTheme::Theme::Light);
  PaleoTheme::applyTheme(
      dark ? PaleoTheme::Theme::Dark : PaleoTheme::Theme::Light);
  reapplyThemeChrome(); // 显式重套 WorkbenchShell / DockHost 主题
  if (statusBar())
    paleo::ui::PaleoNotify::statusHint(this, dark ? tr("已切换到深色模式") : tr("已切换到浅色模式"),
                             4000);
}

void PaleoMainWindow::flashHorizonLayer(QgsMapLayer *layer)
{
  if (!m_impl->m_canvasCtl || !layer)
    return;
  QgsMapCanvas *cv = m_impl->m_canvasCtl->canvas();
  if (!cv)
    return;

  // Clean up previous in-flight flash timer and rubber band if active
  if (m_impl->m_horizonFlashTimer)
  {
    m_impl->m_horizonFlashTimer->stop();
    delete m_impl->m_horizonFlashTimer.data();
  }
  else if (auto *oldTimer = findChild<QTimer *>(QStringLiteral("horizonFlashTimer")))
  {
    oldTimer->stop();
    delete oldTimer;
  }
  if (m_impl->m_horizonFlashBand)
  {
    delete m_impl->m_horizonFlashBand.data();
  }
  else if (auto *oldBand = cv->findChild<QgsRubberBand *>(QStringLiteral("horizonFlashRubberBand")))
  {
    delete oldBand;
  }

  // 闪烁定位（T29 spec ~300–500ms）：主题 primary 半透明多边形橡皮带盖住
  // 图层范围，100ms 一闪 ×4 后自毁。交互色只做交互反馈，不做常驻装饰
  //（DESIGN.md：交互色不兼装饰）。
  auto *band = new QgsRubberBand(cv, Qgis::GeometryType::Polygon);
  band->setParent(cv);
  band->setObjectName(QStringLiteral("horizonFlashRubberBand"));
  m_impl->m_horizonFlashBand = band;
  band->setToGeometry(QgsGeometry::fromRect(layer->extent()),
                      layer->crs());
  band->setColor(paleo::ui::interactionFill());
  band->setStrokeColor(paleo::ui::interactionStroke());
  band->setWidth(2);
  setProperty("horizonFlashActive", true);
  auto *timer = new QTimer(this);
  timer->setObjectName(QStringLiteral("horizonFlashTimer"));
  m_impl->m_horizonFlashTimer = timer;
  int blinks = 4;
  QPointer<QgsRubberBand> safeBand(band);
  QPointer<QTimer> safeTimer(timer);
  connect(timer, &QTimer::timeout, this, [this, safeTimer, safeBand, blinks]() mutable {
    if (!safeBand)
    {
      if (safeTimer)
      {
        safeTimer->stop();
        safeTimer->deleteLater();
      }
      setProperty("horizonFlashActive", false);
      return;
    }
    safeBand->setVisible(!safeBand->isVisible());
    if (--blinks <= 0)
    {
      if (safeTimer)
      {
        safeTimer->stop();
        safeTimer->deleteLater();
      }
      delete safeBand.data(); // 画布条目直接删——不在信号发送者栈上
      setProperty("horizonFlashActive", false);
    }
  });
  timer->start(100);
}

void PaleoMainWindow::onProjectOpened()
{
  if (m_impl->m_centerStack)
    m_impl->m_centerStack->setCurrentIndex(1); // startup -> workspace canvas

  updateWindowTitle(); // 标题跟随工程名（「<工程名> — Paleo Workbench [*]」）
  refreshWorkbenchShellCommands();

  if (m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty())
  {
    QStringList recent = readRecentProjects();
    recent.removeAll(m_impl->m_projectSvc->projectPath());
    recent.prepend(m_impl->m_projectSvc->projectPath());
    while (recent.size() > 10)
      recent.removeLast();
    writeRecentProjects(recent);

    if (auto *list = findChild<QListWidget *>(QStringLiteral("recentProjectsList")))
    {
      const QIcon icon = (list->count() && list->item(0)->flags() != Qt::NoItemFlags) ? list->item(0)->icon() : QIcon(); list->clear();
      for (const QString &p : recent) {
        const QFileInfo fi(p); auto *item = new QListWidgetItem(icon, fi.completeBaseName() + QStringLiteral("\n") + fi.absolutePath(), list);
        item->setToolTip(p); item->setData(Qt::UserRole, p);
      }
    }
  }

  if (m_impl->m_projectSvc && m_impl->m_projectSvc->project())
  {
    const auto config = m_impl->m_projectSvc->project()->snappingConfig();
    if (m_impl->m_canvasCtl)
      m_impl->m_canvasCtl->canvas()->snappingUtils()->setConfig(config);
    if (config.units() == Qgis::MapToolUnit::Pixels)
      if (auto *toolbar = findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar")))
      {
        auto *spin = toolbar->snapToleranceSpin();
        const QSignalBlocker blocker(spin);
        spin->setValue(qRound(config.tolerance()));
      }
  }

  restoreCanvasExtent(); // per-project display state from the .qgz

  // #156：测井对比井集来自 catalog（不再只由本会话的导入事件填充）。
  refreshCorrelationWells();

  if (m_impl->m_wellSitingPanel)
    m_impl->m_wellSitingPanel->reloadFromWorkflow();

  refreshMappingHorizons();
  // 工区打开默认进入数据看板；具体预览页在目录绑定完成后由 attachDataPage 激活。
  showPage(QStringLiteral("data"));
}

void PaleoMainWindow::refreshMappingHorizons()
{
  // 工程级参数驱动的层位 UI（AreaRules 已在 AppContext::projectOpened 装载）：
  // chip 条按新词表重建；标定层位相关文案重写。
  const QStringList horizonWords = mappingHorizons();
  const QString project = m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty()
                            ? QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath() : QString();
  for (auto *bar : findChildren<HorizonChipBar *>())
    bar->reloadHorizons();
  if (m_impl->m_subIntervalSelectorBar)
    m_impl->m_subIntervalSelectorBar->reloadFromProject(project, horizonWords);
  if (m_impl->m_selection && !m_impl->m_selection->activeHorizon().isEmpty() &&
      !horizonWords.isEmpty() && !horizonWords.contains(m_impl->m_selection->activeHorizon()))
  {
    if (m_impl->m_layerSvc)
    {
      m_impl->m_layerSvc->setActiveHorizon(horizonWords.first());
      if (m_impl->m_layerSvc->activeHorizon() == horizonWords.first())
        m_impl->m_selection->setActiveHorizon(horizonWords.first());
    }
    else
      m_impl->m_selection->setActiveHorizon(horizonWords.first());
  }
  // 同一词表填充预测/单因素页的层位下拉（此前生产链从未填充，页面发出的
  // 意图恒携带空层位）；已选层位原样跟随，未选时下拉给词表首项。
  {
    if (m_impl->m_predictPage)
      m_impl->m_predictPage->setHorizons(horizonWords);
    auto *cp = m_impl->m_constraintPage.data();
    if (cp)
      cp->setHorizons(horizonWords);
    if (m_impl->m_selection && !m_impl->m_selection->activeHorizon().isEmpty())
      for (auto *combo : findChildren<QComboBox *>(QStringLiteral("horizonCombo")))
        if (!m_impl->m_selection->activeUnit().isValid() || !cp || !cp->isAncestorOf(combo))
          combo->setCurrentText(m_impl->m_selection->activeHorizon());
  }
  {
    const QString tgt = AreaRules::active().targetHorizon;
    const QString base = baseHorizonFor(tgt);
    if (m_impl->m_validatePage)
      m_impl->m_validatePage->setAnalysisCaptions(tgt, base);
    if (m_impl->m_predictPage)
      m_impl->m_predictPage->setOnnxGridCaption(tr("正式运行按当前选定层段的 RMS 切片组织输入；「高级 / 调试」中的手工张量仅作可选覆盖"));
    if (m_impl->m_constraintPage)
      m_impl->m_constraintPage->setThicknessHorizons(tgt, base);
  }
}

void PaleoMainWindow::closeEvent(QCloseEvent *event)
{
  // Stop the pending switch before asking how to handle edits in the old project.
  if (m_impl->m_projectSvc && m_impl->m_projectSvc->isOpening())
    m_impl->m_projectSvc->cancelOpen();
  // C1 关窗数据保护 + #282（UIS-09）工程级脏状态：maybeSaveProject 先查
  // 编辑缓冲（resolveDirtyLayerEdits）再查 QgsProject::isDirty（版面/样式/
  // 图层树/主题只存 .qgz）——保存/放弃/取消三选一，取消（含 Esc/窗口 ✕）
  // 不关窗。offscreen 且未注入 seam 时直接放行（无头环境不弹模态）。
  if (!maybeSaveProject())
  {
    event->ignore();
    return;
  }
  saveWindowState();
  QMainWindow::closeEvent(event);
}

void PaleoMainWindow::updateWindowTitle()
{
  QString name;
  if (m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty())
    name = QFileInfo(m_impl->m_projectSvc->projectPath()).completeBaseName();
  if (m_impl->m_isProjectReadOnly)
  {
    setWindowTitle(name.isEmpty() ? tr("Paleo Workbench [只读]")
                                  : tr("%1 — Paleo Workbench [只读]").arg(name));
  }
  else
  {
    setWindowTitle(name.isEmpty() ? tr("Paleo Workbench [*]")
                                  : tr("%1 — Paleo Workbench [*]").arg(name));
  }
  syncWorkbenchShellState();
}

void PaleoMainWindow::setProjectReadOnly(bool readOnly)
{
  if (m_impl->m_isProjectReadOnly != readOnly) {
    m_impl->m_isProjectReadOnly = readOnly;
    emit projectReadOnlyChanged(readOnly);
  }
  if (auto *inspector = findChild<QWidget *>(QStringLiteral("clusterPatchInspector")))
    inspector->setProperty("readOnly", readOnly);
  updateUndoProjectGate(readOnly);
  updateWindowTitle();

  if (auto *saveAct = findChild<QAction *>(QStringLiteral("saveProjectAction")))
  {
    const QString saveKey = paleo::shortcuts::displayKey(
        paleo::shortcuts::keyFor(QStringLiteral("main.project.save")));
    const QString enabledTip =
        saveKey.isEmpty() ? tr("保存工程") : tr("保存工程（%1）").arg(saveKey);
    saveAct->setToolTip(readOnly ? tr("工程处于只读模式") : enabledTip);
  }

  if (auto *editTb = findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar")))
  {
    // PR-2.3：只读锁存——只读时禁用并记住先前启用态，解除只读时恢复。
    paleo::ui::ActionGuard::bindReadOnlyLatch(static_cast<QWidget *>(editTb),
                                             [readOnly] { return readOnly; });
  }
  if (auto *wellPanel = findChild<WellPredictionPanel *>())
    wellPanel->setProjectReadOnly(readOnly);

  if (statusBar() && readOnly)
  {
    const bool external = m_impl->m_projectSvc && !m_impl->m_projectSvc->allowsProjectWritesAt(QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath());
    const QString message = external ? tr("工程位于数据盘以外，以只读模式打开。要继续编辑，请在工程菜单中选择“复制工程到数据盘并打开”。")
                                     : tr("工程以只读模式运行（写操作已禁用）");
    statusBar()->setProperty("projectReadOnlyNotice", message);
    paleo::ui::PaleoNotify::statusHint(this, message, 10000);
  } else if (statusBar() && statusBar()->currentMessage() == statusBar()->property("projectReadOnlyNotice").toString()) {
    statusBar()->clearMessage();
  }
}

void PaleoMainWindow::saveCanvasExtent()
{
  if (!m_impl->m_canvasCtl || !m_impl->m_projectSvc || !m_impl->m_projectSvc->project() || m_impl->m_projectSvc->projectPath().isEmpty())
    return;
  QgsMapCanvas *cv = m_impl->m_canvasCtl->canvas();
  const QgsRectangle e = cv->extent();
  if (e.isEmpty())
    return;
  const QString encoded = QStringLiteral("%1,%2,%3,%4")
                              .arg(e.xMinimum(), 0, 'g', 17).arg(e.yMinimum(), 0, 'g', 17)
                              .arg(e.xMaximum(), 0, 'g', 17).arg(e.yMaximum(), 0, 'g', 17);
  m_impl->m_projectSvc->project()->writeEntry(QStringLiteral("paleo"),
                                      QStringLiteral("canvasExtent"), encoded);
  m_impl->m_projectSvc->project()->writeEntry("paleo", "canvasExtentCrs", cv->mapSettings().destinationCrs().toWkt());
}

void PaleoMainWindow::restoreCanvasExtent()
{
  if (!m_impl->m_canvasCtl || !m_impl->m_projectSvc || !m_impl->m_projectSvc->project())
    return;
  bool ok = false;
  const QString raw = m_impl->m_projectSvc->project()->readEntry(
      QStringLiteral("paleo"), QStringLiteral("canvasExtent"), QString(), &ok);
  if (!ok) {
    QTimer::singleShot(0, this, [this] { m_impl->m_canvasCtl->zoomToFullExtent(); });
    return;
  }
  // 坏值分支与「键缺失」分支同口径：排队 zoomToFullExtent 兜底，并落一条
  // 警告——静默 return 会让画布停在不确定的默认范围且日志里查无此事。
  const auto fallbackFullExtent = [this](const QString &reason) {
    const QString msg =
        tr("工程 canvasExtent 值损坏（%1），已回退到全幅范围").arg(reason);
    QgsMessageLog::logMessage(msg, QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
    if (statusBar())
      paleo::ui::PaleoNotify::statusHint(this, msg, 12000);
    QTimer::singleShot(0, this, [this] { m_impl->m_canvasCtl->zoomToFullExtent(); });
  };
  const QStringList parts = raw.split(QLatin1Char(','));
  if (parts.size() != 4) {
    fallbackFullExtent(tr("坐标段数 %1 ≠ 4").arg(parts.size()));
    return;
  }
  bool conv[4] = {false, false, false, false};
  const double xmin = parts.at(0).toDouble(&conv[0]);
  const double ymin = parts.at(1).toDouble(&conv[1]);
  const double xmax = parts.at(2).toDouble(&conv[2]);
  const double ymax = parts.at(3).toDouble(&conv[3]);
  if (!conv[0] || !conv[1] || !conv[2] || !conv[3]) {
    fallbackFullExtent(tr("坐标不是合法数值"));
    return;
  }
  QgsRectangle e(xmin, ymin, xmax, ymax);
  if (e.isEmpty() || !std::isfinite(e.xMinimum()) || !std::isfinite(e.yMinimum())
      || e.width() > 1e8 || e.height() > 1e8) {
    fallbackFullExtent(tr("范围过大或不是有限数值"));
    return;
  }
  const auto savedCrs = m_impl->m_projectSvc->project()->readEntry("paleo", "canvasExtentCrs");
  const auto source = QgsCoordinateReferenceSystem::fromWkt(savedCrs.isEmpty() ? DataCatalog::localGridCrsWkt() : savedCrs);
  e = paleo::mapreference::mapExtent(m_impl->m_canvasCtl->canvas(), e, source);
  if (e.isEmpty())
  {
    fallbackFullExtent(tr("坐标系换算后范围为空"));
    return;
  }
  m_impl->m_canvasCtl->canvas()->setExtent(e);
  m_impl->m_canvasCtl->canvas()->refresh();
}

void PaleoMainWindow::resetProjectScopedState()
{
  resetUndoFocus();
  // 属性建模：作业取消（任务已随任务会话取消，这里同步收 UI 忙态的入口；
  // jobCompleted 到达时 finishPropertyModelRun 按「已取消」收尾）。
  m_impl->m_propModelCancel = true;
  cancelPropModelRun(); // #558：run 状态桥（懒建，未建时 no-op）
  if (m_impl->m_factorTask && m_impl->m_factorTask->running())
    m_impl->m_factorTask->requestCancel();

  // #154：预览标签全部关闭 + PreviewDoc 按 assetId 的会话缓存清空。
  if (m_impl->m_previewTabs)
    m_impl->m_previewTabs->closeAllTabs();
  if (m_impl->m_previewDoc)
    m_impl->m_previewDoc->resetProjectState();

  // #156：测井计算井集清空；新工程打开后从 catalog 重灌。
  m_impl->m_petroPhysWellIds.clear();

  ++m_impl->m_seismicOpenGeneration;
  if (m_impl->m_sectionWorkbench) m_impl->m_sectionWorkbench->cancelPreviewData();
  if (m_impl->m_seismicOpenTask)
    m_impl->m_seismicOpenTask->requestCancel();
  m_impl->m_seismicOpenPath.clear();
  if (m_impl->m_projectSeismicLoadStatus)
    m_impl->m_projectSeismicLoadStatus->hide();
  if (auto *progress = findChild<QProgressBar *>(QStringLiteral("projectSeismicLoadProgress")))
    progress->hide();
  // #158：3D 视图与剖面 dock 的地震体清空；新工程若有地震，打开后由
  // syncSeismicVolumeToDocks 重新装载。
  if (m_impl->m_seismic3dPanel)
    m_impl->m_seismic3dPanel->setVolume(nullptr);
  if (m_impl->m_sectionLink)
    m_impl->m_sectionLink->setActiveVolume(nullptr);
  else if (m_impl->m_seismicSectionDock)
    m_impl->m_seismicSectionDock->setVolume(nullptr);

  // #236：剖面解释态跨工程残留清理——会话/可登记属性结果/在途 SATV+预览/
  // 书签下拉清空（setVolume 只换体不清解释会话，链路在场时 dock 甚至收不到
  // setVolume(nullptr)）；不确定性图签（集合均值 · N 成员口径签）同理——
  // 只随集合面在画布期间存在，工程边界即关。
  if (m_impl->m_seismicSectionDock)
    m_impl->m_seismicSectionDock->resetInterpretationState();
  if (m_impl->m_decorMgr)
    m_impl->m_decorMgr->clearUncertaintyBadge();
  // #226：登记上下文随工程边界清空（新工程由 syncSeismicVolumeToDocks 重注；
  // 旧工程 catalog 指针下不得残留「可登记」上下文）。
  if (m_impl->m_seismicSectionDock)
    m_impl->m_seismicSectionDock->setInterpretationCatalog(nullptr, QString(), QString(),
                                                  QString());

  // #148：地图册在途一册取消（下一版边界停，不再碰旧工程图层），迟到结果
  // 作废；范围清空，新工程下次打开面板时按画布范围重新预填。
  if (m_impl->m_mapBookCtl)
    m_impl->m_mapBookCtl->resetProject();
  if (m_impl->m_mapBookPanel)
  {
    m_impl->m_mapBookPanel->setArea(PaleoMapBook::Area());
    m_impl->m_mapBookPanel->setOutputDir(QString());
  }

  // 临时配准水印跨工程残留：旧工程的临时层不随新工程存在——计数清零、
  // 水印关闭（RegistrationWorkflow 的计数只增不减且不接工程边界信号，
  // 窗口侧收口；否则新工程被永久误标「非权威坐标」）。
  m_impl->m_provisionalLayers = 0;
  if (m_impl->m_decorMgr)
    m_impl->m_decorMgr->setWatermarkEnabled(false);

  // 工程边界（2026-10-12 深化）：验证页收回上一工程的验证产物展示——
  // 问题/残差表、剖面导航 armed 载荷与摘要随工程清空（#371 反演面板同类
  // 缺口的非地震面；运行中验证由 workflow 会话守卫作废，页面只收展示态）。
  if (auto *validatePage = findChild<ValidatePage *>())
    validatePage->clearResults();

  resetProjectScopedTaskUi();
  if (m_impl->m_shellHooks)
    m_impl->m_shellHooks->runProjectResetHooks();
}

void PaleoMainWindow::resetProjectScopedTaskUi()
{
  // UIS-22：相图合成取消并复位（完整类型在 attach_models TU）。
  cancelFaciesMappingForProjectSwitch();

  // UIS-02：测井计算忙态/结果文案不得串工程。
  ++m_impl->m_petroPhysGeneration;
  if (m_impl->m_petroPhysTask)
    m_impl->m_petroPhysTask->requestCancel();
  if (auto *petro = findChild<paleo::petrophys::PetroPhysPanel *>())
  {
    petro->setBusy(false);
    petro->showResult(false, QString());
  }

  // UIS-18：导入队列随工程清空，避免排队项导入新工程。
  if (auto *dataPage = findChild<DataPage *>())
    if (auto *list = dataPage->listPanel())
      if (auto *queue = list->importQueuePanel())
        queue->resetForProjectSwitch();

  // UIS-17：布井面板按新工程 workflow 重灌，避免按旧序号 id 误删/误改。
  if (m_impl->m_wellSitingPanel)
    m_impl->m_wellSitingPanel->resetForProjectSwitch();
}

// C1/#282：编辑中且有未提交改动的矢量图层 → 保存/放弃/取消三选一。走编辑
// 服务（busy 挂账随 commit/rollback 清），无服务时直连 commitChanges/
// rollBack。offscreen（无头测试/渲染环境）且未注入询问 seam 时不弹模态框
// ——弹了没人点会挂死事件循环，保持旧行为直接放行。返回 false = 取消。
bool PaleoMainWindow::commitPendingLayer(const QString &nativeId, QString *error)
{
  if (!m_impl->m_projectSvc || !m_impl->m_projectSvc->project() || m_impl->m_projectSvc->isReadOnly()) return false;
  auto *layer = qobject_cast<QgsVectorLayer *>(m_impl->m_projectSvc->project()->mapLayer(nativeId));
  if (!layer) return false;
  if (auto *panel = findChild<AttributeTablePanel *>(); panel && panel->currentLayer() == layer) {
    // Flush the active cell or native feature form before committing the shared buffer.
    const auto reason = connect(panel, &AttributeTablePanel::editRefused, this,
                                [error](const QString &detail) { if (error) *error = detail; });
    const bool ok = panel->saveEditing();
    disconnect(reason);
    return ok;
  }
  if (m_impl->m_editSvc) return m_impl->m_editSvc->commitEdit(layer, error);
  const bool ok = layer->commitChanges();
  if (!ok && error) *error = layer->commitErrors().join(QLatin1Char('\n'));
  return ok;
}


// #282（UIS-09）：关窗/切换工程前的工程级脏状态检查。版面、图层样式、
// 图层树顺序、地图主题只活在 .qgz 里——此前 closeEvent 只查编辑缓冲、切换
// 路径（开新工程/新建/最近列表/openPath）根本不问，改动随 QgsProject::
// clear() 静默丢失（标题栏 [*] 曾是唯一线索）。收口成三选一：保存
//（writeProject 原子落盘）/ 放弃（照常关闭或切换）/ 取消（原地不动）。
// 返回 false = 取消。offscreen 且无 seam 时直接放行（无头自动化旧行为）。
bool PaleoMainWindow::maybeSaveProjectChain(bool *wellSectionDiscard, QStringList *layerDiscard)
{
  if (!resolveClusterDrafts()) return false;
  if (!resolveFaciesDrafts()) return false;
  if (!resolveCompositeEdits()) return false;
  if (!resolveInterpretationEdits()) return false;
  if (!resolveWellSectionEdits(wellSectionDiscard)) return false;
  if (m_impl->m_shellHooks && !m_impl->m_shellHooks->runUnsavedGuards()) return false;
  auto *stratSave = m_impl->m_shellHooks
      ? static_cast<paleo::host::IProjectSaveParticipant *>(
            m_impl->m_shellHooks->findUiBridgeRaw(
                QString::fromLatin1(paleo::host::UiBridgeIds::kStratigraphySaveParticipant)))
      : nullptr;
  if (stratSave && stratSave->isBusy()) {
    PaleoNotify::warning(this, stratSave->busyWarningTitle(), stratSave->busyWarningText());
    return false;
  }
  // 没有打开工程文件时，QgsProject 仍可能被标脏（空工程、标题 [*]）。
  // 关窗和换工程直接放行，不弹保存/放弃。
  if (!m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty())
    return true;
  if (!resolveDirtyLayerEdits(layerDiscard))
    return false;
  QgsProject *proj = m_impl->m_projectSvc->project();
  if ((!proj || !proj->isDirty()) && (!stratSave || !stratSave->hasUnsavedChanges()))
    return true; // 不脏：直接放行
  if (isOffscreen() && !m_impl->m_projectSaveAsk)
    return true;
  if (m_impl->m_isProjectReadOnly || (m_impl->m_projectStore && m_impl->m_projectStore->isReadOnly()))
  {
    // PW-008: a read-only instance must never write the .qgz another
    // instance holds the lock for — offer only Discard/Cancel.
    const QString roText =
        tr("当前工程以只读模式打开，改动无法保存。\n\n放弃改动并继续？");
    const auto roChoice =
        m_impl->m_projectSaveAsk
            ? m_impl->m_projectSaveAsk(tr("放弃工程改动？"), roText)
            : PaleoNotify::askSaveDiscard(this, PaleoNotify::AskIcon::Warning,
                                          tr("放弃工程改动？"), roText,
                                          QString(), tr("放弃"), tr("取消"));
    return roChoice != PaleoNotify::SaveChoice::Cancel
           && roChoice != PaleoNotify::SaveChoice::Save;
  }
  const QString text =
      tr("当前工程有未保存的改动（版面、图层样式、图层树顺序、地图主题等"
         "保存在工程文件里；地层对比的人工解释另存为数据服务修订）。\n\n继续之前是否保存？");
  const auto choice =
      m_impl->m_projectSaveAsk
          ? m_impl->m_projectSaveAsk(tr("保存工程改动？"), text)
          : PaleoNotify::askSaveDiscard(this, PaleoNotify::AskIcon::Warning,
                                        tr("保存工程改动？"), text,
                                        tr("保存"), tr("放弃"), tr("取消"));
  if (choice == PaleoNotify::SaveChoice::Cancel)
    return false;
  QString why;
  if (choice == PaleoNotify::SaveChoice::Save && !saveProjectThroughStore(nullptr, &why))
  {
    PaleoNotify::critical(this, tr("保存工程失败"),
                          tr("工程文件未能写入：%1\n当前工程保持不变。").arg(why));
    return false;
  }
  // 放弃：不写盘——随后的关闭/切换按既有语义丢弃（QgsProject::clear()）。
  return true;
}

bool PaleoMainWindow::saveProjectThroughStore(PaleoProjectStore *store, QString *error)
{
  auto fail = [error](const QString &why) {
    if (error)
      *error = why;
    return false;
  };
  if (!m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty())
    return fail(tr("无打开工程 — 无法保存"));
  if (!store)
    store = m_impl->m_projectStore;
  if (m_impl->m_isProjectReadOnly || m_impl->m_projectSvc->isReadOnly() || (store && store->isReadOnly()))
    return fail(tr("工程目录被另一个实例锁定——本实例只读，工程保存被拒绝"));
  auto *stratSave = m_impl->m_shellHooks
      ? static_cast<paleo::host::IProjectSaveParticipant *>(
            m_impl->m_shellHooks->findUiBridgeRaw(
                QString::fromLatin1(paleo::host::UiBridgeIds::kStratigraphySaveParticipant)))
      : nullptr;
  if (stratSave && stratSave->isBusy())
    return fail(tr("地层对比仍在计算，请等待完成或取消计算"));
  if (stratSave && stratSave->hasUnsavedChanges()) {
    const paleo::VoidResult saveRes = stratSave->savePendingChanges();
    if (!saveRes)
      return fail(saveRes.message().isEmpty() ? tr("地层解释修订未能保存，工程保持打开；请查看地层对比中的错误提示。") : saveRes.message());
  }
  auto writeQgz = [this] {
    saveCanvasExtent(); saveProjectDockLayout(); // display & dock layout v2 travel inside .qgz
    const bool ok = m_impl->m_projectSvc->writeProject();
    return PaleoProjectStore::WriteResult{
        ok, ok ? QString() : m_impl->m_projectSvc->lastErrors().join(QLatin1Char(';'))};
  };
  const PaleoProjectStore::WriteResult res =
      store ? store->saveAll([] { return PaleoProjectStore::WriteResult{true, QString()}; }, writeQgz)
            : writeQgz();
  if (!res.ok)
    return fail(res.error);
  return true;
}

void PaleoMainWindow::refreshCorrelationWells()
{
  if (!m_impl->m_previewDoc)
    return;
  m_impl->m_petroPhysWellIds = m_impl->m_previewDoc->assetIds(QStringLiteral("well_log"));
}


PaleoMainWindow::Impl::Impl() = default;
PaleoMainWindow::Impl::~Impl() = default;

QString PaleoMainWindow::currentPage() const { return m_impl ? m_impl->m_currentPage : QString(); }
void PaleoMainWindow::setProjectSaveAskForTesting(const ProjectSaveAsk &ask) { m_impl->m_projectSaveAsk = ask; }
void PaleoMainWindow::setWellSectionSaveAskForTesting(const ProjectSaveAsk &ask) { m_impl->m_wellSectionSaveAsk = ask; }
void PaleoMainWindow::setWellSectionEditsDirtyForTesting(bool dirty) { m_impl->m_wellSectionEditsDirty = dirty; }
QStringList PaleoMainWindow::petroPhysWellIds() const { return m_impl->m_petroPhysWellIds; }
void PaleoMainWindow::setPetroPhysWellIdsForTesting(const QStringList &ids) { m_impl->m_petroPhysWellIds = ids; }
bool PaleoMainWindow::isProjectReadOnly() const { return m_impl ? m_impl->m_isProjectReadOnly : false; }
paleo::docking::ShellWidgetRegistry *PaleoMainWindow::widgetRegistry() const { return m_impl ? m_impl->m_widgetRegistry : nullptr; }
paleo::docking::DockHost *PaleoMainWindow::dockHost() const { return m_impl ? m_impl->m_dockHost : nullptr; }
paleo::chrome::WorkbenchShell *PaleoMainWindow::workbenchShell() const { return m_impl ? m_impl->m_workbenchShell : nullptr; }
bool PaleoMainWindow::isWorkbenchShellActive() const { return m_impl && m_impl->m_workbenchShell != nullptr; }
bool PaleoMainWindow::isWorkbenchAttached() const { return m_impl && m_impl->m_workbenchAttached; }
void PaleoMainWindow::setProjectSetupWorkflowFactory(const std::function<ProjectSetupWorkflow *(QObject *)> &factory) { m_impl->m_projectSetupWorkflowFactory = factory; }
void PaleoMainWindow::setWellSectionWorkflowFactory(const std::function<WellSectionWorkflow *(DataCatalog *, QObject *)> &factory)
{
  m_impl->m_wellSectionWorkflowFactory = factory;
}
WellComposite::WellCompositeDerivedSink *PaleoMainWindow::wellCompositeDerivedSink() const { return m_impl->m_wellCompositeDerivedSink; }
seismic::SeismicSectionDockWidget *PaleoMainWindow::seismicSectionDock() const { return m_impl ? m_impl->m_seismicSectionDock : nullptr; }
seismic::Seismic3DViewPanel *PaleoMainWindow::seismic3dPanel() const { return m_impl ? m_impl->m_seismic3dPanel : nullptr; }
