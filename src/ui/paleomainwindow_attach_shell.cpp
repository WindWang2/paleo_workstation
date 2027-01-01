// 层：视图
// paleomainwindow_attach_shell — 壳面与全局组件接线（W4 拆分段）
#include "ui/docking/shellwidgetregistry.h"
#include "ui/chrome/workbenchinspector.h"
#include "ui/chrome/workbenchshell.h"
#include "../services/previewdoc.h"
#include "workspacefocus.h"
#include "workspacedockdocuments.h"
#include "ui/host/ipaleoview.h"
#include "ui/workspace/compositeviewtab.h"
#include "ui/workspace/viewoutlinehost.h"
#include "ui/workspace/workspaceinspectorpanel.h"
#include "ui/workspace/workspacestatusbar.h"
#include <algorithm>
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "commandactionbinder.h"
#include "../domain/stratigraphicunit.h"
#include "../qgis/commandlocatorfilter.h"

#include "paleoicons.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/qgislayerservice.h"
#include "../linkage/selectioncontext.h"
#include "../qgis/qgisprocessingservice.h"
#include "../qgis/qgisprocessingdialog.h"
#include "../qgis/qgiseditingservice.h"
#include "../qgis/qgislayoutservice.h"
#include "../services/paleotaskservice.h"
#include "../services/errorhub.h"
#include "../metadata/paleoprojectstore.h"
#include "../metadata/layermanifest.h"
#include "locator/paleolocatorfilters.h"
#include "releasepanel.h"
#include "taskpanel.h"
#include "attributetablepanel.h"
#include "edittools/editingtoolbar.h"
#include "edittools/editingsnappingstrip.h"
#include "../qgis/qgissnappingservice.h"
#include "../qgis/qgistopologyguard.h"
#include "layout/mapbookpanel.h"
#include "layout/mapbookcontroller.h"
#include "layoutdesignershell.h"
#include "ai/aiassistdock.h"                    // 方向51：AI 助手 dock
#include "pages/datapage.h"                     // 方向93：结果卡导航 → 数据页定位
#include "../workflow/aichatcontroller.h"
#include "../workflow/mappingworkbench.h"

#include "../catalog/datacatalog.h"
#include "shortcuts/shortcutcatalog.h" // 方向63：快捷键中央注册表

#include <QMessageBox>

#include <qgsmapcanvas.h>
#include <qgsmaptool.h>
#include <qgsproject.h>
#include <qgsmaplayer.h>
#include <qgsvectorlayer.h>
#include <qgslayertree.h>
#include <qgslayertreeview.h>
#include <qgslayertreelayer.h>
#include <qgsmessagelog.h>
#include <qgslocatorwidget.h>
#include <qgslocator.h>
#include <qgslayout.h>
#include <qgsprintlayout.h>
#include <qgsapplication.h>
#include <qgsprocessingalgorithm.h>
#include <qgsprocessingregistry.h>

#include <QAction>
#include <QDir>
#include <QDockWidget>
#include <QFileInfo>
#include <QGuiApplication>
#include <QLineEdit>
#include <QLayout>
#include <QMenu>
#include "notifications/paleonotify.h"
#include <QShortcut>
#include "paleonotify.h"
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTabWidget>
#include <QTextEdit>
#include <QToolButton>

namespace {
void reportStatus(QStatusBar *bar, const QString &msg, Qgis::MessageLevel level)
{
  QgsMessageLog::logMessage(msg, QStringLiteral("Paleo"), level);
  if (bar)
    bar->showMessage(msg, 12000);
}

void reportLayoutCreateFailed(PaleoMainWindow *host, const QString &msg, bool critical = false)
{
  reportStatus(host ? host->statusBar() : nullptr, msg,
               critical ? Qgis::MessageLevel::Critical : Qgis::MessageLevel::Warning);
  PaleoNotify::warning(host, PaleoMainWindow::tr("图件设计"), msg);
}

bool locatorHorizonAccepted(QgisLayerService *layers, const QString &horizon, QStatusBar *bar)
{
  if (!layers)
    return true;
  // 与 HorizonChipBar 同序：先层服务，接受后再改选择（#1158 / QGS-15）。
  layers->setActiveHorizon(horizon);
  if (layers->activeHorizon() == horizon)
    return true;
  reportStatus(bar,
               PaleoMainWindow::tr("正在编辑未保存内容——先保存或放弃编辑，再切换层位（定位器切换已拒绝）"),
               Qgis::MessageLevel::Warning);
  return false;
}

bool settleActiveViewOnProjectSave(WorkspaceDockDocuments *docs, QStatusBar *bar)
{
  bool hasAutoSavedObjectView = false;
  if (docs)
  {
    QWidget *cur = docs->currentDocumentContent();
    if (auto *comp = qobject_cast<CompositeViewTab *>(cur))
      cur = comp->paneContent(comp->focusedPaneId());
    if (auto *view = dynamic_cast<paleo::workspace::IPaleoView *>(cur))
    {
      hasAutoSavedObjectView =
          view->viewTypeId() == QLatin1String(paleo::workspace::ViewTypeIds::kSeismicSection);
      if (auto *session = view->editSession(); session && session->isDirty())
      {
        const paleo::VoidResult saved = session->save();
        if (!saved.hasValue())
        {
          const QString msg =
              PaleoMainWindow::tr("视图编辑保存失败：%1").arg(saved.message());
          if (bar)
            bar->showMessage(msg, 12000);
          if (ErrorHub *hub = ErrorHub::global())
            hub->raise(ErrorHub::Level::Warning, QStringLiteral("save"),
                       PaleoMainWindow::tr("保存工程后结算视图编辑失败"), saved.message());
          return hasAutoSavedObjectView;
        }
      }
    }
  }
  if (bar && hasAutoSavedObjectView)
    bar->showMessage(PaleoMainWindow::tr("工程已保存（剖面对象改动已实时写入工程库）"), 5000);
  return hasAutoSavedObjectView;
}
} // namespace

// ---------------------------------------------------------------------------
// 壳面接线：locator / 保存 / 底栏面板 / 处理算法 / 编辑工具 / 图件设计
// （W4 拆分段）——返回逻辑宿主编辑条供 setupContextToolbar 镜像进 ribbon。
// ---------------------------------------------------------------------------
PaleoEditingToolbar *PaleoMainWindow::attachShellSurfaces(
    PaleoProjectStore *store, QgisProcessingService *procSvc,
    QgisEditingService *editSvc, QgisLayoutService *layoutSvc,
    PaleoTaskService *taskSvc)
{
  m_impl->m_editSvc = editSvc; if (m_impl->m_projectSvc) m_impl->m_projectSvc->setEditingService(editSvc); // closeEvent 的保存/放弃编辑走服务（busy 挂账随终态清）
  // G05：约束编辑保存成功 → 提示下游影响已可分析（不自动改动任何成果版本；
  // 状态栏指路，分析与重算由用户在证据面板/数据图谱发起）。
  if (editSvc)
    connect(editSvc, &QgisEditingService::constraintsSaved, this,
            [this](const QString &horizon, const QStringList &changed,
                   const QStringList &removed) {
              paleo::ui::PaleoNotify::statusHint(this,
                  tr("约束已保存（%1：%2 变更 / %3 删除）——受影响成果可在数据图谱"
                     "「下游影响」或证据面板复核")
                      .arg(horizon)
                      .arg(changed.size())
                      .arg(removed.size()),
                  12000);
            });
  wireWorkspaceTaskStatus(taskSvc);

  // ---- 搜索定位器（嵌入标题栏）+ 保存工程命令 ----
  if (m_impl->m_layerSvc && m_impl->m_selection && m_impl->m_canvasCtl)
  {
    auto *locatorWidget = new QgsLocatorWidget(this);
    locatorWidget->setObjectName(QStringLiteral("paleoLocator"));
    locatorWidget->setMapCanvas(m_impl->m_canvasCtl->canvas());
    const QString locatorKey = paleo::shortcuts::displayKey(
        paleo::shortcuts::keyFor(QStringLiteral("main.locator.focus")));
    locatorWidget->setPlaceholderText(
        locatorKey.isEmpty() ? tr("搜索命令、井、层位")
                             : tr("搜索命令、井、层位  %1").arg(locatorKey));
    // QGIS 定位器把 Tab 留给补全/下一条、Esc 只收结果列表：键盘进了搜索框
    // 就出不来。装 Esc 出口（Tab 不动）；顺手给输入框补无障碍名。
    installLocatorKeyboardExit(locatorWidget);
    for (auto *edit : locatorWidget->findChildren<QLineEdit *>())
      if (edit->inherits("QgsLocatorLineEdit") && edit->accessibleName().isEmpty())
        edit->setAccessibleName(tr("搜索命令、井位和层位"));

    WellLocatorFilter::WellLayerProvider wellProvider = [this]() {
      QPair<QgsVectorLayer *, QString> out{nullptr, QString()};
      QgsMapLayer *l = m_impl->m_layerSvc->layer(QStringLiteral("wells"));
      if (!l)
        l = m_impl->m_layerSvc->instantiate(QStringLiteral("wells"));
      auto *vl = qobject_cast<QgsVectorLayer *>(l);
      if (!vl)
        return out;
      const int nameIdx = vl->fields().lookupField(QStringLiteral("name"));
      out.first = vl;
      out.second = nameIdx >= 0 ? QStringLiteral("name")
                                : (vl->fields().isEmpty() ? QString()
                                                          : vl->fields().at(0).name());
      return out;
    };
    locatorWidget->locator()->registerFilter(
        new WellLocatorFilter(wellProvider, m_impl->m_canvasCtl->canvas()));

    HorizonLocatorFilter::HorizonListProvider horizonProvider = [this]() {
      QStringList hs;
      QVector<LayerDeclaration> declared;
      QString manifestErr;
      if (!m_impl->m_layerSvc || !m_impl->m_layerSvc->tryDeclared(&declared, &manifestErr))
      {
        QgsMessageLog::logMessage(tr("层位搜索：图层清单读取失败：%1")
                                      .arg(manifestErr),
                                  QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
        return hs;
      }
      for (const LayerDeclaration &d : declared)
        if (!d.horizon.isEmpty() && !hs.contains(d.horizon) &&
            !(m_impl->m_selection ? m_impl->m_selection->isRetiredAnalysisHorizon(d.horizon) : paleo::strat::isRetiredLayerHorizon(d.horizon)))
          hs << d.horizon;
      hs.sort();
      return hs;
    };
    HorizonLocatorFilter::ActivateFn activate = [this](const QString &h) {
      QString editingName;
      if (m_impl->m_layerSvc && m_impl->m_layerSvc->isEditingAnyLayer(&editingName))
      {
        const QString msg =
            tr("正在编辑「%1」——先保存或放弃编辑，再切换层位（定位器切换已拒绝）")
                .arg(editingName);
        reportStatus(statusBar(), msg, Qgis::MessageLevel::Warning);
        return;
      }
      if (!locatorHorizonAccepted(m_impl->m_layerSvc, h, statusBar()))
        return;
      if (m_impl->m_selection)
        m_impl->m_selection->setActiveHorizon(h);
    };
    locatorWidget->locator()->registerFilter(
        new HorizonLocatorFilter(horizonProvider, activate));
    locatorWidget->locator()->registerFilter(new CommandLocatorFilter(
        [this] { return commandLocatorEntries(); }, [this](const QString &id) { triggerCommandFromLocator(id); }));

    auto *focus = paleo::shortcuts::bindShortcut(QStringLiteral("main.locator.focus"), this);
    connect(focus, &QShortcut::activated, locatorWidget, [locatorWidget] {
      locatorWidget->search(QString());
    });
  }

  if (store && m_impl->m_projectSvc)
  {
    auto *saveAct = new QAction(PaleoIcons::qgisTheme(QStringLiteral("mActionFileSave.svg")),
                                tr("保存工程"), this);
    saveAct->setObjectName(QStringLiteral("saveProjectAction"));
    paleo::shortcuts::setActionShortcutActive(QStringLiteral("main.project.save"), saveAct,
                                              m_impl->m_currentPage != QLatin1String("correlation"));
    const QString saveKey = paleo::shortcuts::displayKey(
        paleo::shortcuts::keyFor(QStringLiteral("main.project.save")));
    saveAct->setToolTip(
        saveKey.isEmpty() ? tr("保存工程") : tr("保存工程（%1）").arg(saveKey));
    auto saveFn = [this, store]() {
      if (!m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty())
      {
        QgsMessageLog::logMessage(tr("无打开工程 — 无法保存"),
                                QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
        return;
      }
      PaleoProjectStore::WriteResult res;
      res.ok = saveProjectThroughStore(store, &res.error);
      QgsMessageLog::logMessage(
          res.ok ? tr("工程已保存") : tr("保存失败：%1").arg(res.error),
          QStringLiteral("Paleo"),
          res.ok ? Qgis::MessageLevel::Info : Qgis::MessageLevel::Critical);
      if (res.ok)
      {
        if (statusBar()) showProjectSaveFeedback();
        (void)settleActiveViewOnProjectSave(m_impl->m_workspaceDocuments, statusBar());
        updateWindowTitle();
      }
      else if (QGuiApplication::platformName() != QLatin1String("offscreen"))
        PaleoNotify::critical(this, tr("保存工程失败"), res.error);
    };
    connect(saveAct, &QAction::triggered, this, saveFn);
    commandBinder()->bindNative(saveAct, QStringLiteral("project.save"));
    if (auto *fileMenu = findChild<QMenu *>(QStringLiteral("fileMenu")))
      for (QAction *a : fileMenu->actions())
        if (a->objectName() == QLatin1String("fileMenuSaveAnchor"))
        {
          fileMenu->insertAction(a, saveAct);
          fileMenu->insertSeparator(saveAct);
          break;
        }
  }

  // Release management tab in the bottom dock.
  attachReleasePanel(store);

  // Task panel replaces the placeholder in the 任务 tab (index 1); attribute
  // table joins as its own tab, fed by the instantiated-layer set.
  if (store)
    if (auto *bottomTabs = findChild<QTabWidget *>(QStringLiteral("bottomTabs")))
    {
      const int idx = bottomTabs->indexOf(
          bottomTabs->findChild<QTextEdit *>(QStringLiteral("tasksPlaceholder")));
      auto *taskPanel = new TaskPanel(store, taskSvc, bottomTabs);
      connect(taskPanel, &TaskPanel::graphRequested, this,
              [this, taskSvc](const QVariantMap &context, const QString &layer, quint64 session) {
        if (!taskSvc || session != taskSvc->session() || !m_impl->m_previewDoc || !m_impl->m_previewDoc->catalog()) {
          paleo::ui::PaleoNotify::statusHint(this, tr("该任务属于已关闭的工区"), 8000); return;
        }
        auto *cat = m_impl->m_previewDoc->catalog();
        if (!context.value("catalog_path").toString().isEmpty() &&
            context.value("catalog_path").toString() != cat->catalogPath()) {
          paleo::ui::PaleoNotify::statusHint(this, tr("该任务属于其他工区"), 8000); return;
        }
        const auto focus = context.value("graph_focus").toString();
        if (focus.startsWith("version:")) openDataGraph({}, focus.mid(8));
        else if (focus.startsWith("activity:")) openDataGraph({}, focus.mid(9));
        else if (focus.startsWith("asset:")) openDataGraph(focus.mid(6));
        else if (focus.startsWith("entity:")) openDataGraph({}, {}, focus.mid(7));
        else if (!context.value("version_id").toString().isEmpty()) openDataGraph({}, context.value("version_id").toString());
        else if (!layer.isEmpty() && m_impl->m_workbench) {
          const auto version = m_impl->m_workbench->versionForLayer(layer);
          if (version.id.isEmpty()) { paleo::ui::PaleoNotify::statusHint(this, tr("该任务暂未登记可追溯的成果版本"), 8000); return; }
          openDataGraph(version.assetId, version.id);
        } else openDataGraph();
      });
      if (idx >= 0)
      {
        QWidget *old = bottomTabs->widget(idx);
        bottomTabs->removeTab(idx);
        delete old;
        bottomTabs->insertTab(idx, taskPanel, tr("任务"));
      }
      else
        bottomTabs->addTab(taskPanel, tr("任务"));

      if (m_impl->m_layerSvc && m_impl->m_canvasCtl)
      {
        auto *attrPanel = new AttributeTablePanel(
            m_impl->m_canvasCtl->canvas(),
            [this](const QString &layerId) -> QgsVectorLayer * {
              QgsMapLayer *l = m_impl->m_layerSvc->layer(layerId);
              if (!l)
                l = QgsProject::instance()->mapLayer(layerId);
              if (!l)
                l = m_impl->m_layerSvc->instantiate(layerId);
              return qobject_cast<QgsVectorLayer *>(l);
            },
            bottomTabs);
        attrPanel->setObjectName(QStringLiteral("attributeTablePanel"));
        attrPanel->setEditingService(editSvc);
        auto refreshIds = [this, attrPanel] {
          QVector<LayerDeclaration> declared;
          QString manifestErr;
          if (!m_impl->m_layerSvc->tryDeclared(&declared, &manifestErr))
          {
            QgsMessageLog::logMessage(tr("属性表面板：图层清单读取失败：%1")
                                          .arg(manifestErr),
                                      QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
            return; // keep the existing layer list instead of blanking it
          }
          // 下拉名与图层列表一致：已上图取活图层名，未上图取声明标题。
          QStringList ids, names;
          for (const LayerDeclaration &d : declared)
          {
            ids << d.layerId;
            const QgsMapLayer *live = m_impl->m_layerSvc->layer(d.layerId);
            names << (live ? live->name() : d.title);
          }
          attrPanel->setLayerIds(ids, names);
        };
        refreshIds();
        connect(m_impl->m_layerSvc, &QgisLayerService::layerInstantiated, this,
                [refreshIds](const QString &) { refreshIds(); });
        connect(m_impl->m_layerSvc, &QgisLayerService::horizonReleased, this,
                [this, attrPanel, refreshIds](const QString &) {
                  refreshIds();
                  const QString cur = attrPanel->currentLayerId();
                  if (!cur.isEmpty() && (!m_impl->m_layerSvc->isInstantiated(cur) || !m_impl->m_layerSvc->layer(cur)))
                    attrPanel->showLayer(cur);
                });
        if (m_impl->m_projectSvc)
          connect(m_impl->m_projectSvc, &QgisProjectService::projectOpened, this,
                  [refreshIds](const QString &) { refreshIds(); });
        bottomTabs->setTabVisible(bottomTabs->addTab(attrPanel, tr("属性表")), false);
      }
    }

  // Processing 算法注册菜单（保留对象以维持命令入口与算法列表）。
  if (procSvc)
  {
    auto *menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("processingMenu"));
    const auto displayNameFor = [](const QString &id) {
      const QgsProcessingRegistry *reg = QgsApplication::processingRegistry();
      const QgsProcessingAlgorithm *alg = reg ? reg->algorithmById(id) : nullptr;
      return alg ? alg->displayName() : id;
    };
    const auto addAlgorithmAction = [this, procSvc, &displayNameFor](QMenu *m,
                                                                     const QString &id) {
      QAction *a = m->addAction(displayNameFor(id), this,
                                [this, procSvc, id]() {
                                  const auto res = paleo::processing_gui::showAlgorithmDialog(procSvc, id, QVariantMap(), this);
                                  if (!res)
                                    QgsMessageLog::logMessage(res.message(), QStringLiteral("Paleo"),
                                                              Qgis::MessageLevel::Warning);
                                });
      a->setToolTip(id);
    };
    for (const QString &id : procSvc->paleoAlgorithmIds())
      addAlgorithmAction(menu, id);
    QMap<QString, QMenu *> providerMenus;
    for (const QString &id : procSvc->algorithmIds())
    {
      if (id.startsWith(QLatin1String("paleo:")))
        continue;
      const QString provider = id.section(QLatin1Char(':'), 0, 0);
      QMenu *&sub = providerMenus[provider];
      if (!sub)
        sub = menu->addMenu(provider);
      addAlgorithmAction(sub, id);
    }
  }

  // 编辑工具 (wave/edit-tools): digitizing toolset — add/reshape/move/delete +
  // vertex editing routed through the editing service; undo/redo follows the
  // selected layer. Ribbon 形态：PaleoEditingToolbar 只当逻辑宿主（工具
  // 生命周期、图层下拉、门控/原因），本体不上屏；它的 QAction 进三个编图页
  // 的「要素编辑」组（setupContextToolbar），撤销/重做进快速访问栏。页作用域
  // = 只有编图链三页的页签里有这组命令。
  PaleoEditingToolbar *editTb = nullptr;
  if (m_impl->m_canvasCtl)
  {
    editTb = new PaleoEditingToolbar(m_impl->m_canvasCtl->canvas(), this);
    editTb->setObjectName(QStringLiteral("editingToolbar"));
    bindUndoGroup(editTb);
    if (editSvc)
      editTb->setEditingService(editSvc);
    if (m_impl->m_projectSvc)
      editTb->setProject(m_impl->m_projectSvc->project());
    // 层位业务规则按工具条头文件契约由宿主注入（保持工具条业务无关）：
    // 声明了层位的图层只在它属于当前活动层位时可编辑——.qgz 收编层/跨层
    // 位实例化层（验证等显式 instantiate）不再能从其它层位的页签进入编辑。
    // 层位无关（共享底图/井位）与用户自建层不受限；活动层位为空（工程
    // 刚打开、尚未点 chip）时不设限——没有可保护的层位上下文，静默清空
    // 下拉是比不过滤更差的行为。服务缺席（裸壳/测试）同样不过滤。
    // 生命周期：filter 归工具条所有并捕获 this——宿主必须活得比工具条久
    //（editTb 以 this 为 parent，析构序天然满足；改 reparent 前须复核）。
    editTb->setLayerFilter([this](const QgsVectorLayer *layer) {
      if (!m_impl->m_layerSvc || !m_impl->m_selection)
        return true;
      const QString id =
          layer->customProperty(QStringLiteral("paleoLayerId")).toString();
      if (id.isEmpty())
        return true; // 用户自建/收编层不受层位规则约束
      const QString active = m_impl->m_selection->activeHorizon();
      if (active.isEmpty())
        return true; // 无活动层位上下文：不设限
      const QString horizon = m_impl->m_layerSvc->declaration(id).horizon;
      if (horizon.isEmpty())
        return true; // 层位无关共享层
      return horizon == active;
    });
    editTb->refreshFromProject();
    if (m_impl->m_projectSvc)
    {
      connect(m_impl->m_projectSvc, &QgisProjectService::projectOpened, editTb,
              [editTb](const QString &) { editTb->refreshFromProject(); });
      if (QgsProject *proj = m_impl->m_projectSvc->project())
      {
        connect(proj, &QgsProject::layersAdded, editTb,
                [editTb](const QList<QgsMapLayer *> &) { editTb->refreshFromProject(); });
        connect(proj, &QgsProject::layersRemoved, editTb,
                [editTb](const QStringList &) { editTb->refreshFromProject(); });
      }
    }
    // 层位切换不必然伴随图层增删（目标层位图层已显式实例化时无信号）——
    // 过滤器随活动层位重算需要显式触发，否则下拉滞留旧层位的可编辑集。
    if (m_impl->m_selection)
      connect(m_impl->m_selection, &SelectionContext::activeHorizonChanged, editTb,
              [editTb](const QString &) { editTb->refreshFromProject(); });
    // The selected tree layer, canvas target and ribbon target form one context.
    QgsMapCanvas *canvas = m_impl->m_canvasCtl->canvas();
    connect(canvas, &QgsMapCanvas::mapToolSet, this, [this, canvas](QgsMapTool *tool, QgsMapTool *) {
      if (!tool || !tool->property("paleo-action").isValid() || !canvas->currentLayer() ||
          !m_impl->m_projectSvc || !m_impl->m_projectSvc->project() || !m_impl->m_projectSvc->project()->layerTreeRoot())
        return;
      auto *node = m_impl->m_projectSvc->project()->layerTreeRoot()->findLayer(canvas->currentLayer()->id());
      if (node && !node->isVisible())
      {
        node->setItemVisibilityCheckedParentRecursive(true);
        paleo::ui::PaleoNotify::statusHint(this, tr("已显示操作图层：%1").arg(canvas->currentLayer()->name()), 5000);
      }
    });
    auto *tree = findChild<QgsLayerTreeView *>(QStringLiteral("layerTreeView"));
    if (tree)
    {
      connect(tree, &QgsLayerTreeView::currentLayerChanged, editTb,
              [editTb, canvas, tree](QgsMapLayer *layer) {
        auto *vector = qobject_cast<QgsVectorLayer *>(layer);
        editTb->setCurrentLayer(vector);
        if (!editTb->isEditing() && (!vector || editTb->currentLayer() != vector)) {
          editTb->setCurrentLayer(nullptr);
          canvas->setCurrentLayer(layer);
        }
        // A refused switch restores the tree as well as the ribbon.
        const QSignalBlocker block(tree);
        tree->setCurrentLayer(canvas->currentLayer());
      });
      connect(editTb, &PaleoEditingToolbar::stateChanged, tree, [canvas, tree] {
        const QSignalBlocker block(tree);
        tree->setCurrentLayer(canvas->currentLayer());
      });
    }
    editTb->bindStatusMessages(statusBar());
    editTb->hide(); // 逻辑宿主，不进布局
    // 撤销/重做动作直挂 ribbon 与快速访问栏，不经 ButtonMirror——把编辑语义
    // 的帮助写在动作上，两侧按钮经 action 同步一起拿到。
    // 编辑工具栏把每个工具的用途存在 "hint" 属性里（§35 tooltip 轮换的真源）——
    // 统一回填成 whatsThis，ribbon 里的撤销/重做等镜像按钮随之带帮助。
    for (auto *a : editTb->findChildren<QAction *>())
      if (a->whatsThis().isEmpty() && !a->property("hint").toString().isEmpty())
        a->setWhatsThis(a->property("hint").toString());
  }
  attachMapBookSurface();

  // 图件设计入口：经 layout service 非模态打开设计器；setupContextToolbar 复用本处登记的句柄。
  if (layoutSvc)
  {
    auto *designerAct = new QAction(
        PaleoIcons::qgisTheme(QStringLiteral("mActionNewLayout.svg")), tr("图件设计"), this);
    designerAct->setObjectName(QStringLiteral("ribbonDesignerAction"));
    m_impl->m_designerAction = designerAct;
    registerProjectGateAction(designerAct);
    designerAct->setToolTip(tr("新建布局并打开图件设计器"));
    designerAct->setWhatsThis(tr("新建布局并打开图件设计器"));
    connect(designerAct, &QAction::triggered, this, [this, layoutSvc] {
      if (!m_impl->m_projectSvc || m_impl->m_projectSvc->projectPath().isEmpty())
      {
        const QString msg = tr("无打开工程 — 无法创建布局");
        reportLayoutCreateFailed(this, msg);
        return;
      }
      static int s_layoutSeq = 0;
      QString err;
      QgsLayout *layout = layoutSvc->createLayout(
          tr("布局 %1").arg(++s_layoutSeq), &err);
      if (!layout)
      {
        const QString msg = tr("创建布局失败：%1").arg(err);
        reportLayoutCreateFailed(this, msg, true);
        return;
      }
      auto *shell = newLayoutShell(layout); // #85 任务池 + #748 撤销组作用域
      presentLayoutShell(shell);
    });
  }
  return editTb;
}

void PaleoMainWindow::attachMapBookSurface()
{
  if (!m_impl->m_taskSvc || m_impl->m_mapBookPanel) return;
  m_impl->m_mapBookPanel = new PaleoMapBookPanel(this);
  m_impl->m_mapBookPanel->setObjectName(QStringLiteral("mapBookPanel"));
  if (m_impl->m_canvasCtl) m_impl->m_mapBookPanel->setMapCanvas(m_impl->m_canvasCtl->canvasWidget());
  m_impl->m_mapBookPanel->hide();
  connect(m_impl->m_mapBookPanel, &PaleoMapBookPanel::canvasVisibilityRequested, this,
          [this](bool visible) {
            if (!m_impl->m_workspaceDocuments) return;
            if (visible)
              m_impl->m_workspaceDocuments->openDocument(QStringLiteral("mapBookDock"));
            else
              m_impl->m_workspaceDocuments->closeDocument(QStringLiteral("mapBookDock"), false);
          });
  m_impl->m_mapBookCtl = new PaleoMapBookController(m_impl->m_mapBookPanel, m_impl->m_taskSvc, this);
  m_impl->m_mapBookCtl->setObjectName(QStringLiteral("mapBookController"));
  m_impl->m_mapBookCtl->setProjectProvider([this]() -> QObject * {
    return m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty() ? m_impl->m_projectSvc->project() : nullptr;
  });
  m_impl->m_mapBookCtl->setProjectDirProvider([this]() {
    return m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty()
               ? QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath() : QString();
  });
  m_impl->m_mapBookCtl->setLayersProvider([this]() {
    QList<QObject *> out;
    if (m_impl->m_canvasCtl && m_impl->m_canvasCtl->canvas()) {
      for (QgsMapLayer *layer : m_impl->m_canvasCtl->canvas()->layers())
        out.append(layer);
    }
    return out;
  });
  m_impl->m_mapBookCtl->setCrsTextProvider([this]() {
    return m_impl->m_canvasCtl && m_impl->m_canvasCtl->canvas()
               ? m_impl->m_canvasCtl->canvas()->mapSettings().destinationCrs().authid() : QString();
  });
  m_impl->m_mapBookCtl->setHorizonProvider(
      [this]() { return m_impl->m_selection ? m_impl->m_selection->activeHorizon() : QString(); });
  connect(m_impl->m_mapBookCtl, &PaleoMapBookController::statusMessage, this,
          [this](const QString &msg) { if (statusBar()) paleo::ui::PaleoNotify::statusHint(this, msg, 6000); });
  auto *mapBookAct = new QAction(
      PaleoIcons::qgisTheme(QStringLiteral("mActionAtlasSettings.svg")), tr("地图册"), this);
  mapBookAct->setObjectName(QStringLiteral("ribbonMapBookAction"));
  mapBookAct->setToolTip(tr("按网格分幅批量导出地图册"));
  mapBookAct->setWhatsThis(tr("按网格分幅批量导出地图册"));
  connect(mapBookAct, &QAction::triggered, this, [this] {
    if (!m_impl->m_mapBookPanel) return;
    if (!m_impl->m_mapBookCtl->busy() && !m_impl->m_mapBookPanel->area().valid() && m_impl->m_canvasCtl &&
        m_impl->m_canvasCtl->canvas())
    {
      const QgsRectangle e = m_impl->m_canvasCtl->canvas()->extent();
      PaleoMapBook::Area area;
      area.xMin = e.xMinimum(); area.yMin = e.yMinimum();
      area.xMax = e.xMaximum(); area.yMax = e.yMaximum();
      m_impl->m_mapBookPanel->setArea(area);
    }
    if (m_impl->m_mapBookPanel->outputDir().isEmpty() && m_impl->m_projectSvc &&
        !m_impl->m_projectSvc->projectPath().isEmpty())
      m_impl->m_mapBookPanel->setOutputDir(QDir(QFileInfo(m_impl->m_projectSvc->projectPath()).absolutePath())
                                       .filePath(QStringLiteral("exports/mapbook")));
    // P1/PR-0.4：地图册直接作为工作台标签打开，彻底退场旧 QDockWidget。
    if (m_impl->m_workspaceDocuments)
      m_impl->m_workspaceDocuments->openDocument(QStringLiteral("mapBookDock"));
  });
}

// ---------------------------------------------------------------------------
// AI Agent 停靠面板装配。重挂控制器保留原面板。
// ---------------------------------------------------------------------------
void PaleoMainWindow::attachAiAssistant(AiChatController *controller)
{
  if (!controller)
    return;
  auto *panel = paleo::docking::ShellWidgetRegistry::findIn<QDockWidget>(
      this, QStringLiteral("aiAgentDock"));
  auto *host = paleo::docking::ShellWidgetRegistry::findIn<QWidget>(
      this, QStringLiteral("aiAgentPanelHost"));
  if (!host || !host->layout())
    return;
  auto *existing = paleo::docking::ShellWidgetRegistry::findIn<AiAssistDock>(
      this, QStringLiteral("aiAssistantDock"));
  if (existing)
  {
    // 幂等分支：只把新控制器交给面板（面本身不重建，避免丢滚动位置）。
    existing->attachController(controller);
    return;
  }
  auto *dock = new AiAssistDock(controller, host);
  dock->setWorkspaceLabels([this] {
    QStringList labels;
    if (m_impl->m_projectSvc && !m_impl->m_projectSvc->projectPath().isEmpty())
      labels << tr("工程 %1").arg(QFileInfo(m_impl->m_projectSvc->projectPath()).completeBaseName());
    if (m_impl->m_inspectorPanel && !m_impl->m_inspectorPanel->activeViewTypeId().isEmpty()) {
      QString viewLabel = m_impl->m_inspectorPanel->viewValueText();
      if (m_impl->m_viewOutlineHost && m_impl->m_viewOutlineHost->isCompositePaneContext())
        viewLabel += tr("（组合分屏聚焦窗格）");
      labels << tr("当前视图 %1").arg(viewLabel);
    }
    if (m_impl->m_statusController && m_impl->m_statusController->channelPill()) {
      const auto ch = m_impl->m_statusController->channelPill()->channel();
      labels << (ch == paleo::workspace::LinkageChannel::None
                     ? tr("联动频道 独立")
                     : tr("联动频道 %1").arg(paleo::workspace::linkageChannelId(ch)));
    }
    const auto *layer = m_impl->m_canvasCtl && m_impl->m_canvasCtl->canvas() ? m_impl->m_canvasCtl->canvas()->currentLayer() : nullptr;
    const auto layerId = layer ? layer->customProperty("paleoLayerId").toString() : QString();
    const auto version = m_impl->m_workbench && !layerId.isEmpty() ? m_impl->m_workbench->versionForLayer(layerId) : CatalogVersion{};
    if (!version.id.isEmpty())
      labels << tr("主图 %1 · v%2（%3）").arg(layer->name()).arg(version.versionNumber).arg(version.id);
    else
      labels << tr("主图无已登记版本");
    return labels;
  });
  dock->setObjectName(QStringLiteral("aiAssistantDock"));
  if (m_impl->m_widgetRegistry)
    m_impl->m_widgetRegistry->registerWidget(QStringLiteral("aiAssistantDock"), dock);
  host->layout()->addWidget(dock);
  panel->toggleViewAction()->setEnabled(true);
  auto *open = findChild<QAction *>(QStringLiteral("openAiAgentAction"));
  panel->addAction(open);
  open->setEnabled(true);
  connect(open, &QAction::triggered, dock, [this, panel, dock] {
    exitWorkspaceFocus(this);
    setProperty("inspectorBeforeAgent", false);
    if (m_impl->m_workbenchShell && m_impl->m_workbenchShell->inspector()) {
      m_impl->m_workbenchShell->setInspectorVisible(true);
      m_impl->m_workbenchShell->inspector()->setCurrentTab(paleo::chrome::WorkbenchInspector::EvidenceTab);
    } else if (panel) {
      panel->show();
      panel->raise();
      if (panel->isFloating()) panel->activateWindow();
    }
    dock->focusComposer();
  });
  connect(panel->toggleViewAction(), &QAction::triggered, dock, [open](bool visible) {
    if (visible) open->trigger();
  });
  wireAgentFileImport(dock);
  // 「配置…」打开图形化配置对话框（方向62）。对话框只出表单值意图；
  // 落盘/钥匙串/应用编排走 controller->applyConfig（功能层），
  // 结果回灌对话框（失败停留，成功关窗）。钥匙串回调以对话框为
  // context——对话框先走则回调自然作废，不会悬垂。
  connect(dock, &AiAssistDock::configureRequested, this, [this] {
    (void)triggerCommand(QStringLiteral("ai.openConfiguration"));
  });
  // 会话管理（方向62）：dock 只发意图，打开/重命名/删除落编排器；
  // 删除的确认对话框归宿主（面板不管破坏性动作的确认）。
  connect(dock, &AiAssistDock::openSessionRequested, this,
          [this, dock](const QString &sessionId) {
            auto *controller = dock->controller();
            if (!controller)
              return;
            QString error;
            if (!controller->loadSession(sessionId, &error) && statusBar())
              paleo::ui::PaleoNotify::statusHint(this,
                error.isEmpty() ? tr("打开会话失败") : error, 6000);
          });
  connect(dock, &AiAssistDock::renameSessionRequested, this,
          [this, dock](const QString &sessionId, const QString &title) {
            auto *controller = dock->controller();
            if (!controller)
              return;
            QString error;
            if (!controller->renameSession(sessionId, title, &error) &&
                statusBar())
              paleo::ui::PaleoNotify::statusHint(this,
                error.isEmpty() ? tr("重命名会话失败") : error, 6000);
          });
  connect(dock, &AiAssistDock::deleteSessionRequested, this,
          [this, dock](const QString &sessionId) {
            auto *controller = dock->controller();
            if (!controller)
              return;
            // #481：破坏性确认走 PaleoNotify 统一出口（DESIGN.md Tier-2
            // 收敛契约），不再裸调 QMessageBox::question。
            if (!PaleoNotify::ask(
                    this, tr("删除会话"),
                    tr("删除后不可恢复，确定删除该会话？")))
              return;
            QString error;
            if (!controller->removeSession(sessionId, &error) && statusBar())
              paleo::ui::PaleoNotify::statusHint(this,
                error.isEmpty() ? tr("删除会话失败") : error, 6000);
          });
  // 方向 93：结果卡导航意图 → 数据页定位（先例：assetActivated 通道与
  // showPage("data") 的既有跳转口径）。跳转定位是导航不是数据修改。
  connect(dock, &AiAssistDock::assetNavigateRequested, this,
          [this](const QString &assetId) {
            if (assetId.isEmpty())
              return;
            showPage(QStringLiteral("data"));
            if (auto *dataPage = findChild<DataPage *>())
              dataPage->selectAsset(assetId);
          });
  connect(dock, &AiAssistDock::entityNavigateRequested, this,
          [this](const QString &entityId) {
            if (entityId.isEmpty())
              return;
            showPage(QStringLiteral("data"));
            if (auto *dataPage = findChild<DataPage *>())
              dataPage->selectAssetsForEntities({entityId});
          });
  connect(dock, &AiAssistDock::lineageNavigateRequested, this,
          [this](const QString &assetId, const QString &versionId) {
            if (assetId.isEmpty() || versionId.isEmpty())
              return;
            openDataGraph(assetId, versionId, {}, true);
          });
}

void PaleoMainWindow::showAttributeTable(const QString &layerId) {
  auto *panel = paleo::docking::ShellWidgetRegistry::findIn<AttributeTablePanel>(
      this, QStringLiteral("attributeTablePanel"));
  auto *tabs = paleo::docking::ShellWidgetRegistry::findIn<QTabWidget>(
      this, QStringLiteral("bottomTabs"));
  if (!panel || !tabs) return;
  panel->showLayer(layerId);
  if (const int idx = tabs->indexOf(panel); idx >= 0) tabs->setTabVisible(idx, true);
  tabs->setCurrentWidget(panel);
  if (m_impl->m_workbenchShell)
    m_impl->m_workbenchShell->setBottomVisible(true);
}

// 底栏「发布」页（§44 发布语义 UI）。三个注入面全部来自工程存储：
// 库路径、当前图层清单、以及 §6 单写实例降级的只读态——工程被另一实例
// 持锁时发布页不得往 project.sqlite 写 releases 行（只读连接不建表，
// createRelease 显式拒绝）。
void PaleoMainWindow::attachReleasePanel(PaleoProjectStore *store)
{
  if (!store)
    return;
  if (auto *bottomTabs = paleo::docking::ShellWidgetRegistry::findIn<QTabWidget>(
          this, QStringLiteral("bottomTabs")))
  {
    auto *releasePanel = new ReleasePanel(bottomTabs);
    releasePanel->setObjectName(QStringLiteral("releasePanel"));
    releasePanel->setProviders(
        [store]() { return store->metaDbPath(); },
        [this]() {
          QVector<LayerDeclaration> declared;
          QString manifestErr;
          if (m_impl->m_layerSvc && !m_impl->m_layerSvc->tryDeclared(&declared, &manifestErr))
            QgsMessageLog::logMessage(tr("发布面板：图层清单读取失败：%1")
                                          .arg(manifestErr),
                                      QStringLiteral("Paleo"), Qgis::MessageLevel::Warning);
          return declared;
        },
        [store]() { return store->isReadOnly(); });
    connect(releasePanel, &ReleasePanel::statusMessage, this,
            [this](const QString &msg) {
              QgsMessageLog::logMessage(msg, QStringLiteral("Paleo"), Qgis::MessageLevel::Info);
              if (statusBar())
                paleo::ui::PaleoNotify::statusHint(this, msg, 12000);
            });
    if (m_impl->m_projectSvc)
      connect(m_impl->m_projectSvc, &QgisProjectService::projectOpened, releasePanel,
              &ReleasePanel::refresh);
    // 锁状态变化（持锁/放锁）即时反映到创建入口，不等到下一次开工程。
    connect(store, &PaleoProjectStore::readOnlyChanged, releasePanel,
            &ReleasePanel::refresh);
    const int relIdx = bottomTabs->addTab(releasePanel, tr("发布"));
    bottomTabs->setTabVisible(relIdx, false);
  }
}

bool PaleoMainWindow::needsDraftSaveRetry(const QString &id) const
{
  return m_impl->m_workbench && m_impl->m_workbench->pendingEditSave(id) != MappingWorkbench::EditSaveStage::Idle;
}

void PaleoMainWindow::showProjectSaveFeedback()
{
  auto *bar = statusBar();
  auto *button = bar->findChild<QToolButton *>(QStringLiteral("projectPendingEdits"));
  if (button) { bar->removeWidget(button); button->setObjectName({}); button->deleteLater(); }
  button = new QToolButton(bar);
  button->setObjectName(QStringLiteral("projectPendingEdits"));
  button->setText(tr("保存图层编辑"));
  button->setPopupMode(QToolButton::InstantPopup);
  auto *menu = new QMenu(button);
  menu->setToolTipsVisible(true);
  button->setMenu(menu);
  QStringList names;
  const auto session = m_impl->m_projectSvc->sessionId();
  for (auto *mapLayer : m_impl->m_projectSvc->project()->mapLayers()) {
    auto *layer = qobject_cast<QgsVectorLayer *>(mapLayer);
    if (!layer || !layer->isEditable() || !layer->isModified()) continue;
    names << layer->name();
    auto *action = menu->addAction(tr("%1 · %2").arg(layer->name(), QgisEditingService::pendingEditSummary(layer)));
    connect(action, &QAction::triggered, this, [this, session, safe = QPointer<QgsVectorLayer>(layer)] {
      if (!safe || !m_impl->m_projectSvc || m_impl->m_projectSvc->sessionId() != session ||
          !safe->isEditable() || !safe->isModified()) return;
      QString error;
      const auto name = safe->name();
      const auto id = safe->customProperty("paleoLayerId").toString();
      const auto summary = QgisEditingService::pendingEditSummary(safe);
      if (!commitPendingLayer(safe->id(), &error)) paleo::ui::PaleoNotify::statusHint(this, tr("图层编辑未提交：%1").arg(error), 15000);
      else if (!id.startsWith("draft.")) paleo::ui::PaleoNotify::statusHint(this, tr("已保存「%1」：%2").arg(name, summary), 8000);
    });
    const QString ended = tr("「%1」的编辑已经结束，不能再提交").arg(layer->name());
    const auto disable = [menu, button, action, ended] {
      action->setEnabled(false);
      action->setToolTip(ended);
      const auto actions = menu->actions();
      if (std::none_of(actions.begin(), actions.end(), [](auto *item) { return item->isEnabled(); })) button->hide();
    };
    connect(layer, &QgsVectorLayer::editingStopped, action, disable);
    connect(layer, &QObject::destroyed, action, disable);
  }
  if (names.isEmpty()) {
    delete button;
    bar->showMessage(tr("工程已保存：%1").arg(m_impl->m_projectSvc->projectPath()), 5000);
    return;
  }
  bar->addPermanentWidget(button);
  connect(m_impl->m_projectSvc, &QgisProjectService::projectAboutToClose, button, &QWidget::hide);
  bar->showMessage(tr("工程已保存，以下图层仍有修改：%1").arg(names.join(QStringLiteral("、"))), 15000);
}

void PaleoMainWindow::wireWorkspaceTaskStatus(PaleoTaskService *taskSvc)
{
  if (taskSvc) {
    const auto watch = [this](PaleoTask *task) {
      if (task && !task->quiet())
        connect(task, &PaleoTask::changed, this, &PaleoMainWindow::syncTaskStatus);
      syncTaskStatus();
    };
    for (auto *task : taskSvc->tasks()) watch(task);
    connect(taskSvc, &PaleoTaskService::taskAdded, this, watch);
    connect(taskSvc, &PaleoTaskService::tasksChanged, this, &PaleoMainWindow::syncTaskStatus);
  }
}

void PaleoMainWindow::setEditingServices(QgisSnappingService *snappingSvc,
                                         QgisTopologyGuard *topologyGuard)
{
  m_impl->m_snappingSvc = snappingSvc;
  m_impl->m_topologyGuard = topologyGuard;
  if (m_impl->m_snappingSvc && m_impl->m_canvasCtl)
    m_impl->m_snappingSvc->bindCanvas(m_impl->m_canvasCtl->canvas());

  auto *editTb = findChild<PaleoEditingToolbar *>(QStringLiteral("editingToolbar"));
  if (editTb)
  {
    editTb->setSnappingService(m_impl->m_snappingSvc);
    editTb->setTopologyGuard(m_impl->m_topologyGuard);
  }

  auto *canvasPane = findChild<QWidget *>(QStringLiteral("canvasPane"));
  if (!canvasPane)
    return;
  if (!m_impl->m_snappingStrip)
  {
    m_impl->m_snappingStrip = new EditingSnappingStrip(canvasPane);
    if (auto *lay = qobject_cast<QVBoxLayout *>(canvasPane->layout()))
      lay->insertWidget(0, m_impl->m_snappingStrip);
    if (editTb)
    {
      connect(editTb, &PaleoEditingToolbar::stateChanged, m_impl->m_snappingStrip, [this, editTb] {
        if (!m_impl->m_snappingStrip)
          return;
        auto *layer = editTb->currentLayer();
        m_impl->m_snappingStrip->setActiveLayerId(layer ? layer->id() : QString());
        m_impl->m_snappingStrip->setVisible(editTb->isEditing());
      });
      connect(m_impl->m_snappingStrip, &EditingSnappingStrip::topologicalToggled, editTb,
              [editTb](bool on) {
                if (editTb->actionTopological() &&
                    editTb->actionTopological()->isChecked() != on)
                  editTb->actionTopological()->setChecked(on);
              });
    }
    connect(m_impl->m_snappingStrip, &EditingSnappingStrip::topologyIssuesFound, this,
            [this](const QString &, const QList<paleo::editing::TopologyIssue> &issues) {
              if (!statusBar())
                return;
              const QString msg = issues.isEmpty()
                  ? tr("拓扑质检通过：未发现无效几何或重叠")
                  : tr("拓扑质检发现 %1 处问题").arg(issues.size());
              paleo::ui::PaleoNotify::statusHint(this, msg, 8000);
            });
  }
  m_impl->m_snappingStrip->bindServices(m_impl->m_snappingSvc, m_impl->m_topologyGuard);
  if (editTb)
  {
    if (QWidget *inputBar = editTb->userInputBar())
      m_impl->m_snappingStrip->setUserInputWidget(inputBar);
    if (m_impl->m_workbenchShell)
    {
      if (QWidget *cad = editTb->cadDockWidget())
        m_impl->m_workbenchShell->addRightToolPanel(cad);
      if (QWidget *ve = editTb->vertexEditorWidget())
        m_impl->m_workbenchShell->addRightToolPanel(ve);
    }
    if (editTb->currentLayer())
      m_impl->m_snappingStrip->setActiveLayerId(editTb->currentLayer()->id());
  }
  m_impl->m_snappingStrip->setVisible(editTb && editTb->isEditing());
}
