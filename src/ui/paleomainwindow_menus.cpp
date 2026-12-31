// 层：视图
// paleomainwindow_menus — 主窗口命令与全局菜单装配（原 paleomainwindow_ribbon.cpp，P6 迁离 SARibbon）：
// 绑定五流程导航、地层对比命令、「文件」/「在线底图」/「帮助」菜单与布局面板菜单。
#include "paleomainwindow.h"
#include "qgis/onlinebasemap_canvas.h"
#include "paleomainwindow_impl.h"
#include "ui/docking/shellwidgetregistry.h"
#include "workspacefocus.h"
#include "paleomainwindow_internal.h"
#include "actionmirror.h"

#include "paleoicons.h"
#include "paleotheme.h"
#include "paleodockmanager.h"
#include "workspacedockdocuments.h"
#include "commandplacementui.h"
#include "commandactionbinder.h"
#include "../workflow/commanddispatcher.h"
#include "shortcuts/shortcutcatalog.h"
#include "pages/predictpage.h"
#include "pages/mappingworkbenchpage.h"
#include "help/helpsurface.h"
#include "datapreview/datapreviewtabs.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/onlinebasemap.h"
#include "../qgis/qgisuiutils.h"

#include <QAction>
#include <QContextMenuEvent>
#include <QDockWidget>
#include <QMenu>
#include <QPoint>
#include <QShortcut>
#include <QTabWidget>
#include <QTimer>

namespace {

void addOnlineBasemapMenu(QMenu *fileMenu, QgisProjectService *projectService,
                          QgisCanvasController *canvasController, CommandActionBinder *binder)
{
  auto *menu = fileMenu->addMenu(QObject::tr("网络底图预设"));
  menu->setObjectName(QStringLiteral("onlineBasemapPresetsMenu"));
  menu->setToolTipsVisible(true);
  for (const auto &source : paleo::onlinebasemap::sources()) {
    auto *action = menu->addAction(source.title);
    action->setObjectName(QStringLiteral("onlineBasemapPreset.") + source.id);
    action->setToolTip(source.description + QLatin1Char('\n') + source.attribution +
                       QLatin1Char('\n') + source.termsUrl);
    binder->route(action, QStringLiteral("project.basemap.online"),
                  {{QStringLiteral("presetId"), source.id}});
  }
  QObject::connect(fileMenu, &QMenu::aboutToShow, menu, [menu, projectService, canvasController] {
    QString reason;
    const bool ready = projectService && !projectService->isOpening() &&
                       !projectService->projectPath().isEmpty();
    const bool enabled = ready && canvasController &&
        paleo::onlinebasemap::canOverlay(canvasController->canvas(), &reason);
    menu->menuAction()->setEnabled(enabled);
    menu->setToolTip(ready ? reason : QObject::tr("请先打开工程并设置地理坐标配准"));
  });
}

} // namespace

void PaleoMainWindow::setupWorkbenchMenus()
{
  const auto addTask = [this](const QString &commandId, const QString &page,
                              const QString &type = {}) {
    auto *action = paleo::ui::commandplacement::createPlacedAction(commandId, this);
    bindCommand(commandId, [this, page, type](const QVariantMap &) {
      if (page == QLatin1String("predict") || page == QLatin1String("constraint")) {
        exitWorkspaceFocus(this);
        if (m_impl->m_rightDock) m_impl->m_rightDock->show();
      }
      showPage(page);
      if (!type.isEmpty() && m_impl->m_predictPage)
        m_impl->m_predictPage->selectPredictionType(type);
      if (!type.isEmpty() && m_impl->m_mappingPredictPage)
        m_impl->m_mappingPredictPage->selectPredictionKind(
            type == QLatin1String("well_log_facies") ? QStringLiteral("wells")
                                                     : QStringLiteral("seismic_clusters"));
      if (auto *tabs = findChild<QTabWidget *>(QStringLiteral("workbenchTabs.") + page))
        tabs->setCurrentIndex(0);
    });
    routeCommand(action, commandId);
  };
  addTask(QStringLiteral("view.open.data"), QStringLiteral("data"));
  addTask(QStringLiteral("view.open.correlation"), QStringLiteral("correlation"));

  const auto registerStratAction = [this](const QString &commandId, bool checkable = false) {
    auto *action = paleo::ui::commandplacement::createPlacedAction(commandId, this);
    if (checkable) action->setCheckable(true);
    action->setObjectName(QStringLiteral("action_") + commandId);
    bindCommand(commandId, [](const QVariantMap &) {});
    routeCommand(action, commandId);
    return action;
  };
  registerStratAction(QStringLiteral("stratigraphy.cluster"));
  registerStratAction(QStringLiteral("stratigraphy.framework"));
  registerStratAction(QStringLiteral("stratigraphy.sequence"));
  registerStratAction(QStringLiteral("stratigraphy.crosswell"));
  registerStratAction(QStringLiteral("stratigraphy.linkEdit"), true);
  registerStratAction(QStringLiteral("stratigraphy.undoEdit"));
  registerStratAction(QStringLiteral("stratigraphy.redoEdit"));
  registerStratAction(QStringLiteral("stratigraphy.saveVersion"));
  registerStratAction(QStringLiteral("stratigraphy.loadWells"));
  registerStratAction(QStringLiteral("stratigraphy.fitAll"));
  registerStratAction(QStringLiteral("stratigraphy.resultsTable"));
  registerStratAction(QStringLiteral("stratigraphy.advanced"));
  registerStratAction(QStringLiteral("stratigraphy.results"));

  addTask(QStringLiteral("view.open.wellPrediction"), QStringLiteral("predict"),
          QStringLiteral("well_log_facies"));
  addTask(QStringLiteral("view.open.singleFactor"), QStringLiteral("constraint"));
  addTask(QStringLiteral("view.open.seismicFacies"), QStringLiteral("predict"),
          QStringLiteral("seismic_facies"));

  registerPageShortcuts();
  buildFileMenu();
  buildGlobalCommandMenus();

  if (auto *s = paleo::shortcuts::bindShortcut(QStringLiteral("main.workspace.inspector"), this))
    connect(s, &QShortcut::activated, this, [this] { openWorkspaceInspector(); });
}

void PaleoMainWindow::buildFileMenu()
{
  auto *menu = new QMenu(this);
  menu->setObjectName(QStringLiteral("fileMenu"));
  menu->setToolTipsVisible(true);
  const auto projectBlock = [this]() -> QString {
    if (!m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty())
      return tr("请先打开工程");
    if (m_impl->m_projectSvc->isOpening())
      return tr("工程正在打开，请稍候");
    return {};
  };
  const auto item = [this, menu](const char *commandId, const QString &fallbackText = {},
                                 const char *fallbackName = nullptr) {
    const QString cid = QLatin1String(commandId);
    const auto p = paleo::command::CommandPlacementRegistry::placement(cid);
    QAction *a = paleo::ui::commandplacement::createPlacedAction(cid, menu);
    if (!fallbackText.isEmpty()) a->setText(fallbackText);
    if (fallbackName) a->setObjectName(QLatin1String(fallbackName));
    else if (!p.actionObjectName.isEmpty()) a->setObjectName(p.actionObjectName);
    menu->addAction(a);
    return routeCommand(a, cid);
  };
  item("project.new");
  item("project.open");
  item("project.newFromFolder");
  attachProjectSetupAction(menu);
  menu->addSeparator()->setObjectName(QStringLiteral("fileMenuSaveAnchor"));
  auto *exportMap = item("compose.export.pdf", tr("导出工程地图／地质图…"), "fileExportGeologicalMap");
  const auto refreshExport = [this, exportMap, projectBlock] {
    QString reason = projectBlock();
    if (reason.isEmpty() && !(m_impl->m_canvasCtl && m_impl->m_canvasCtl->hasLayers()))
      reason = tr("当前地图没有可导出的图层");
    PaleoActionMirror::applyGate(exportMap, reason);
  };
  refreshExport();
  connect(menu, &QMenu::aboutToShow, this, refreshExport);
  auto *offline = item("data.import.offlineBasemap", tr("导入工程离线底图…"),
                       "projectOfflineBasemapAction");
  offline->setIcon(QIcon());
  connect(menu, &QMenu::aboutToShow, this, [this, offline] {
    const auto st = commandDispatcher()->state(QStringLiteral("data.import.offlineBasemap"),
                                                commandDispatcher()->currentContext());
    PaleoActionMirror::applyGate(offline, st.enabled ? QString() : st.reason);
  });
  auto *mapSettings = item("project.mapSettings");
  connect(menu, &QMenu::aboutToShow, this, [this, mapSettings, projectBlock] {
    PaleoActionMirror::applyGate(mapSettings, projectBlock());
  });
  item("project.coordinateTools");
  if (m_impl->m_projectSvc)
    connect(m_impl->m_projectSvc, &QgisProjectService::mapConfigurationChanged, this, [this] {
      if (m_impl->m_previewTabs) {
        bool surveyOpen = false;
        for (int i = 0; i < m_impl->m_previewTabs->tabCount(); ++i)
          surveyOpen |= m_impl->m_previewTabs->assetIdAt(i) == QLatin1String("survey_area");
        if (surveyOpen) {
          m_impl->m_previewTabs->closeAssetTab(QStringLiteral("survey_area"));
          m_impl->m_previewTabs->openSurveyArea();
        }
      }
      if (m_impl->m_canvasCtl) QTimer::singleShot(0, this, [this] { m_impl->m_canvasCtl->zoomToFullExtent(); });
    });
  addOnlineBasemapMenu(menu, m_impl->m_projectSvc, m_impl->m_canvasCtl, commandBinder());
  item("project.home");
  menu->addSeparator();
  item("app.quit");
}

void PaleoMainWindow::buildGlobalCommandMenus()
{
  auto *openAgent = new QAction(PaleoIcons::commandIcon(QStringLiteral("aiAssistant")),
                                tr("AI Agent"), this);
  openAgent->setObjectName(QStringLiteral("openAiAgentAction"));
  openAgent->setEnabled(false);
  paleo::shortcuts::bindAction(QStringLiteral("main.agent.open"), openAgent);
  openAgent->setToolTip(
      tr("打开 AI Agent（%1）").arg(openAgent->shortcut().toString(QKeySequence::NativeText)));
  addAction(openAgent);

  auto *help = new paleo::help::HelpSurface(this);
  help->setAboutDetails({tr("QGIS：%1").arg(paleo::qgis::qgisVersion())});
  if (QMenu *helpMenu = help->menu())
    helpMenu->setObjectName(QStringLiteral("helpMenu"));
}

void PaleoMainWindow::showPanelMenu(const QPoint &globalPos)
{
  if (QMenu *menu = m_impl->m_dockManager->createMenu(this))
  {
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addSeparator();
    if (m_impl->m_faultPanelDock && m_impl->m_workspaceDocuments && m_impl->m_workspaceDocuments->isNativeDockMode())
    {
      QAction *faultAct = menu->addAction(tr("断层解释"));
      faultAct->setObjectName(QStringLiteral("faultPanelDockAction"));
      connect(faultAct, &QAction::triggered, this, [this] {
        WorkspaceDockDocuments::open(this, m_impl->m_faultPanelDock);
      });
    }
    if (m_impl->m_errorHistoryPanelDock || findChild<QWidget *>(QStringLiteral("errorHistoryPanel")))
    {
      QAction *history = menu->addAction(tr("错误历史"));
      history->setObjectName(QStringLiteral("errorHistoryAction"));
      routeCommand(history, QStringLiteral("view.errorHistory"));
    }
    QAction *dark = menu->addAction(tr("深色模式"));
    dark->setObjectName(QStringLiteral("themeToggleAction"));
    dark->setCheckable(true);
    dark->setChecked(PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark);
    routeCommand(dark, QStringLiteral("view.theme.dark"));
    QAction *compact = menu->addAction(tr("紧凑密度"));
    compact->setObjectName(QStringLiteral("densityToggleAction"));
    compact->setCheckable(true);
    compact->setChecked(PaleoTheme::currentDensity() == PaleoTheme::Density::Compact);
    routeCommand(compact, QStringLiteral("view.density.compact"));
    menu->popup(globalPos);
  }
}

void PaleoMainWindow::contextMenuEvent(QContextMenuEvent *event)
{
  QWidget *hit = childAt(event->pos());
  if (!hit)
  {
    showPanelMenu(event->globalPos());
    return;
  }
  for (QWidget *w = hit; w; w = w->parentWidget())
  {
    if (auto *dock = qobject_cast<QDockWidget *>(w))
    {
      if (dock->widget() && dock->widget()->isAncestorOf(hit))
        break;
      showPanelMenu(event->globalPos());
      return;
    }
  }
  QMainWindow::contextMenuEvent(event);
}
