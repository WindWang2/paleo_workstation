// 层：视图
#include <QApplication>

#include "../domain/faciescatalog.h"
#include "../domain/faciestaxonomy.h"
#include "../domain/facieshierarchy.h"
#include "../domain/singlefactorrequest.h"
#include "../catalog/datacatalog_api.h"
#include "../services/commandspec.h"
#include "pages/mappingbasemapselector.h"
#include "../domain/seismicclusterproduct.h"
#include "../qgis/qgisstyleservice.h"
#include "../linkage/selectioncontext.h"
#include "../qgis/qgislayerorganizer.h"
#include "pages/faciesconsistencydialog.h"
#include "../qgis/draftautosave.h"
#include "../qgis/facieshierarchyrenderer.h"
#include "../qgis/faciesmaplegend.h"
#include "../qgis/clusterpatchpicker.h"
#include "workbench/clusterpatchinspector.h"
#include <QToolButton>
#include <QScrollArea>
#include "../qgis/factorstylewriter.h"
#include "../qgis/mappingartifactwriter.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgislayerprofile.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/qgiseditingservice.h"
#include "../services/paleotaskservice.h" // QPointer<PaleoTask>::running 需完整类型

#include "../workflow/mappingworkbench.h"
#include "../workflow/evidenceinteraction.h"
#include "datapreview/datapreviewtabs.h"
#include "decorations/paleodecorations.h"
#include "faciesdisplaycontrol.h"
#include "edittools/editingtoolbar.h"
#include "edittools/undogrouprouter.h"
#include "horizonchipbar.h"
#include "notifications/paleonotify.h"
#include "pages/composepage.h"
#include "pages/constraintpage.h"
#include "pages/datapage.h"
#include "seismicsection/seismicsectiondockwidget.h"
#include "wellcomposite/wellcompositepanel.h"
#include "pages/datagraphpage.h"
#include "pages/mappingworkbenchpage.h"
#include "pages/mappingreferencepanel.h"
#include "pages/pageshared.h"
#include "pages/predictpage.h"
#include "pages/wellpredictionpanel.h"
#include "paleoicons.h"
#include "paleotheme_tokens.h"
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "ui/chrome/workbenchinspector.h"
#include "ui/chrome/workbenchshell.h"
#include "ui/docking/shellwidgetregistry.h"
#include "workbench/mappingreferencepanelregistry.h"
#include "workspacefocus.h"
#include "workspacedocumentcaptions.h"
#include "domain/mapproductcaption.h"
#include "commandactionbinder.h"
#include "actionmirror.h"
#include <QAction>
#include <QDockWidget>
#include "paleofiledialog.h"
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QPushButton>
#include <QStackedLayout>
#include <QStackedWidget>
#include <QStatusBar>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QUndoStack>
#include <QVBoxLayout>
#include <algorithm>
#include "paleonotify.h"
#include <memory>
#include <qgslayertree.h>
#include <qgslayertreeview.h>
#include <qgscoordinatetransform.h>
#include <qgsexception.h>
#include <qgsmapcanvas.h>
#include <qgsmapmouseevent.h>
#include <qgsmaptoolidentify.h>
#include <qgsmaptoolpan.h>
#include <qgsproject.h>
#include <qgsrasterlayer.h>
#include <qgsrasterrenderer.h>
#include <qgsvectorlayer.h>
// ---------------------------------------------------------------------------
// #473 拆分：attachWorkbench 入口只留幂等守卫 + 页签构建 + 顺序编排
//（本函数原 1060 行）。各子域编排体逐字平移（行为守恒）：
//   - 证据面板/图谱联动 → attachWorkbenchEvidence（_evidence.cpp）
//   - 井预测修订域（dock/自动保存/右键改相）→ attachWorkbenchWells（_wells.cpp）
//   - 命令分发 lambda 链 → workbench/mappingworkbenchcommandcontroller（#749，原 _commands.cpp）
//   - 图例/上图/参考窗（显示编排域）→ 下方三个工厂（留在本 TU，含
//     Qt::white 纸面色 token 例外所在行）
//   （后续拆分）未保存编辑收口 resolve*Drafts/Edits → _unsaved.cpp（ui_size 闸）
// ---------------------------------------------------------------------------

namespace {
// D-03（full-audit-20261021）：一致性报告结果面——复用同一实例（按名查找，
// 缺则建并接井联动），每次报告刷新内容 + raise。此前每次完成 new 一个无
// 模式对话框，重复运行堆积。well_layer 随每次报告经属性刷新（井联动读
// 属性，不吃首份报告的陈旧捕获）。
// show 取 WorkbenchShowFn（返回是否显示成功）：井位定位以图层上图成功为
// 前提，失败即中止定位而非静默移动地图。
void showConsistencyReport(
    PaleoMainWindow *window, const QVariantMap &report,
    QgisCanvasController *canvasCtl, QgisLayerService *layerSvc,
    QgisProjectService *projectSvc,
    const std::function<bool(const QString &, QString *)> &show) {
  auto *dialog = window->findChild<FaciesConsistencyDialog *>(
      QStringLiteral("faciesConsistencyDialog"));
  if (!dialog) {
    dialog = new FaciesConsistencyDialog(window);
    dialog->setObjectName(QStringLiteral("faciesConsistencyDialog"));
    QObject::connect(dialog, &FaciesConsistencyDialog::wellActivated, window,
            [canvasCtl, layerSvc, projectSvc, show, dialog, window](
                const QString &, double x, double y) {
              const QString wellLayer = dialog->property("wellLayer").toString();
              // DESIGN.md「失败不写入、不移动地图」：定位链任一环失败即保持视图
              // 不变并如实报错。此前 CRS 转换抛异常（或井图层未实例化）后仍用
              // 未转换坐标 setCenter，地图会静默落到错误位置。
              const auto fail = [window](const QString &text) {
                paleo::ui::PaleoNotify::statusHint(window, text, 15000);
                PaleoNotify::warning(window, PaleoMainWindow::tr("井位定位失败"),
                                     text);
              };
              QString showError;
              if (!show(wellLayer, &showError)) {
                fail(showError.isEmpty()
                         ? PaleoMainWindow::tr("井图层 %1 未能显示，无法定位井位")
                               .arg(wellLayer)
                         : showError);
                return;
              }
              auto *layer = layerSvc->layer(wellLayer);
              if (!layer) {
                fail(PaleoMainWindow::tr("井图层 %1 尚未实例化，无法定位井位")
                         .arg(wellLayer));
                return;
              }
              QgsPointXY point(x, y);
              auto *canvas = canvasCtl->canvas();
              try {
                point = QgsCoordinateTransform(
                            layer->crs(),
                            canvas->mapSettings().destinationCrs(),
                            projectSvc->project())
                            .transform(point);
              } catch (const QgsCsException &e) {
                fail(PaleoMainWindow::tr("井图层坐标转换失败：%1").arg(e.what()));
                return;
              }
              canvas->setCenter(point);
              canvasCtl->canvas()->refresh();
            });
  }
  dialog->setProperty("wellLayer", report.value("well_layer").toString());
  dialog->setReport(report);
  dialog->show();
  dialog->raise();
  dialog->activateWindow();
}
QString rewriteWorkbenchError(const QgisProjectService *projectSvc, const QString &error) {
  if (projectSvc && !projectSvc->projectPath().isEmpty() &&
      !projectSvc->allowsProjectWritesAt(QFileInfo(projectSvc->projectPath()).absolutePath()) &&
      error.contains(QStringLiteral("另一个实例锁定")))
    return PaleoMainWindow::tr("工程位于数据盘以外，本实例只读——写入操作已拒绝");
  return error;
}
} // namespace

namespace {
// #748：画布 Ctrl+Z/Ctrl+Y 路由——会话内要素编辑优先，否则撤销工作台属性栈
//（固定显示层级 #741、会话外绘制约束 #742），状态栏报命令名。
void routeCanvasUndo(PaleoMainWindow *self, PaleoEditingToolbar *edit, MappingWorkbench *workbench) {
  if (!edit || !workbench)
    return;
  auto *stack = workbench->propertyEditStack();
  const auto owner = QPointer<MappingWorkbench>(workbench);
  const auto window = QPointer<PaleoMainWindow>(self);
  const auto step = [window, owner](bool undo) {
    if (!window || !owner)
      return false;
    auto *inspector = window->findChild<ClusterPatchInspector *>();
    if (inspector && inspector->canStep(undo)) return inspector->step(undo);
    auto *stack = owner->propertyEditStack();
    if (undo ? !stack->canUndo() : !stack->canRedo())
      return false;
    const QString text = undo ? stack->undoText() : stack->redoText();
    const bool ok = undo ? stack->undo() : stack->redo();
    if (window)
      paleo::ui::PaleoNotify::statusHint(window,
          (ok ? (undo ? PaleoMainWindow::tr("已撤销：%1") : PaleoMainWindow::tr("已重做：%1"))
              : (undo ? PaleoMainWindow::tr("撤销失败：%1") : PaleoMainWindow::tr("重做失败：%1")))
              .arg(text), 10000);
    return ok;
  };
  edit->setSecondaryUndo(PaleoUndoTarget{
      [owner, window](bool undo) {
        auto *inspector = window ? window->findChild<ClusterPatchInspector *>() : nullptr;
        if (inspector && inspector->canStep(undo)) return PaleoUndoStep{true, PaleoMainWindow::tr("调整图斑微相")};
        if (!owner)
          return PaleoUndoStep{};
        auto *stack = owner->propertyEditStack();
        return PaleoUndoStep{undo ? stack->canUndo() : stack->canRedo(),
                            undo ? stack->undoText() : stack->redoText()};
      },
      step});
  stack->setOnChanged([guard = QPointer<PaleoEditingToolbar>(edit)] {
    if (guard) guard->refreshUndoActions();
  });
}
bool matchesWorkbenchHorizon(const SelectionContext *selection,const QString &horizon) {
  return selection && (horizon==selection->activeHorizon() || horizon==paleo::strat::analysisLayerKey(selection->activeUnit()));
}

bool editingAnotherFaciesDraft(PaleoEditingToolbar *editor, QgsMapCanvas *canvas,
                               MappingWorkbench *workbench, const QString &productId) {
  const auto *layer = editor && editor->isEditing() ? editor->currentLayer() : nullptr;
  if (!layer || !canvas || canvas->currentLayer() != layer) return false;
  const auto draftId = layer->customProperty("paleoLayerId").toString();
  return draftId != productId && draftId.startsWith(QLatin1String("draft.")) && workbench->isFaciesPolygon(draftId);
}

// C-W6（#1000，自 attachWorkbench 拆出——file-budget 闸）:工作台页签与 ribbon
// 镜像的绑定段。绑定表只列**真实接线**的条目——「绘制约束线」「单因素」两个
// 命令由 ConstraintPage（workbenchTabs.constraint 的编图流程页签）独立拥有
// 方法入口（drawConstraintRequested / runConstraintPageIdw），图件页不替换；
// 此前表里的 page=1 条件跳过项是不可达配置，已删除，不做重复接线（否则
// IDW/绘制会双执行）。
void attachWorkbenchRibbonMirrors(PaleoMainWindow *self,
                                  const QList<MappingWorkbenchPage *> &pages,
                                  const QStringList &modes) {
  struct Binding {
    QString action;
    int page;
    QString command;
    QString legacy;
  };
  const QList<Binding> bindings{
      {"ribbonRunPrediction", 0, "predict", "runButton"},
      {"ribbonFuse", 2, "compose", "fuseButton"},
      {"ribbonPolygonize", 2, "polygonize", "polygonizeButton"},
      {"ribbonSaveVersion", 2, "save", "saveVersionButton"}};
  for (const auto &b : bindings) {
    // The visible parameter tab owns the ribbon action's readiness and intent.
    // Remirroring replaces the old event filter and connection atomically.
    auto *action = self->findChild<QAction *>(b.action);
    auto *tabs = self->findChild<QTabWidget *>("workbenchTabs." + modes[b.page]);
    if (!action || !tabs)
      continue;
    auto *primary = pages[b.page]->commandButton(b.command);
    // legacy 名是旧页面（tabs->widget(1)「高级工具」）上的真实按钮，不在
    // MappingWorkbenchPage 内，须在旧页面控件上查找。
    auto *legacy = tabs->widget(1) ? tabs->widget(1)->findChild<QPushButton *>(b.legacy)
                                   : nullptr;
    action->setMenu(nullptr);
    auto bind = [action, primary, legacy](int index) {
      PaleoActionMirror::mirror(action, index == 0 ? primary : legacy, true, false);
    };
    QObject::connect(tabs, &QTabWidget::currentChanged, self, bind);
    bind(tabs->currentIndex());
  }
  if (auto *tabs = self->findChild<QTabWidget *>("workbenchTabs.compose")) {
    for (const auto &name :
         {"ribbonThicknessChain", "ribbonPublish"})
      if (auto *action = self->findChild<QAction *>(name)) {
        action->setVisible(tabs->currentIndex() == 1);
        QObject::connect(tabs, &QTabWidget::currentChanged, action,
                [action](int index) { action->setVisible(index == 1); });
      }
  }
}
}
// C-W5（#997）：当前可见工作台页——按当前页签在三个 workbenchTabs 容器里
// 解析所属 MappingWorkbenchPage；触发时刻读取，反馈不落在隐藏的旧页面。
MappingWorkbenchPage *PaleoMainWindow::currentWorkbenchPage() const {
  auto *tabs = findChild<QTabWidget *>(QStringLiteral("workbenchTabs.") + currentPage());
  return tabs ? tabs->findChild<MappingWorkbenchPage *>() : nullptr;
}

void PaleoMainWindow::attachWorkbench(MappingWorkbench *workbench, EvidenceInteraction *evidence) {
  if (!workbench || m_impl->m_workbenchAttached)
    return;
  // C-W7：前置校验——必要基础对象（页面栈宿主、画布控制器）先于任何页面栈
  // 改动确认在场；失败直接返回且**不置完成标记**，装配可整体重试。
  // （m_selection 可缺席：#994 起切层回调一律判空；小宿主/测试壳按实际能力运行。）
  auto *host = findChild<QWidget *>("rightPanelHost");
  auto *stack = host ? qobject_cast<QStackedLayout *>(host->layout()) : nullptr;
  if (!stack || stack->count() < paleo::pagesinternal::kPageIds.size() || !m_impl->m_canvasCtl)
    return;
  m_impl->m_workbench = workbench;
  bindWorkbenchSelection(workbench);
  if (auto *chips = findChild<HorizonChipBar *>())
    chips->setAllowEmptyHorizons(true);
  auto *edit = findChild<PaleoEditingToolbar *>("editingToolbar");
  auto *constraint = m_impl->m_constraintPage.data();
  QList<MappingWorkbenchPage *> pages;
  int current = stack->currentIndex();
  const QStringList modes{"predict", "constraint", "compose"};
  for (int i = 0; i < modes.size(); ++i) {
    const int index = paleo::pagesinternal::kPageIds.indexOf(modes[i]);
    auto *old = stack->widget(index);
    stack->removeWidget(old);
    auto *tabs = new QTabWidget(host);
    tabs->setObjectName("workbenchTabs." + modes[i]);
    auto *page = new MappingWorkbenchPage(modes[i], workbench, tabs);
    if (modes[i] == QLatin1String("constraint")) {
      tabs->addTab(old, tr("编图流程"));
      tabs->addTab(page, tr("图件与版本"));
    } else {
      tabs->addTab(page, tr("编图流程"));
      tabs->addTab(old, tr("高级工具"));
    }
    stack->insertWidget(index, tabs);
    if (modes[i] == QLatin1String("predict")) m_impl->m_mappingPredictPage = page;
    pages << page; PaleoIcons::applyCommandIcons(page);
    // X9：后台索引同步完成后，页面若有未完成的反查则自动重发一次。
    connect(workbench, &MappingWorkbench::evidenceIndexSynced, page,
            [page](const QVariantMap &) { page->reissueReverseQuery(); });
  }
  stack->setCurrentIndex(current);
  // #473：证据面板/图谱联动接线（原 if (evidence) 块逐字平移）。
  if (evidence)
    attachWorkbenchEvidence(evidence, pages);
  if (m_impl->m_decorMgr) {
    m_impl->m_decorMgr->setNorthArrowEnabled(true);
    m_impl->m_decorMgr->setScaleBarEnabled(true);
  }
  // WS-C5：约束页「导入边界…」——面图层进 00_Data 共享置顶区（图层树
  // 布局器摆位），structural_idw 的 boundaryLayerId 从其声明选择。
  if (constraint)
    connect(constraint, &ConstraintPage::boundaryImportRequested, this,
            [this, workbench]() {
              const auto path = PaleoFileDialog::getOpenFileName(
                  this, tr("导入测区边界面图层"), QString(),
                  tr("矢量文件 (*.gpkg *.geojson *.json *.shp)"));
              if (path.isEmpty())
                return;
              QString error;
              if (workbench->importBoundaryLayer(path, &error))
                paleo::ui::PaleoNotify::statusHint(this, tr("测区边界已导入"), 8000);
              else
                paleo::ui::PaleoNotify::statusHint(this,
                    error.isEmpty() ? tr("测区边界导入失败") : error, 15000);
            });
  // #473：图例/上图/参考窗三个编排体拆至下方工厂（本 TU）。legend 薄转发
  // 保持默认实参（std::function 不携带默认实参），下游 legend()/legend(id)
  // 调用点零改动。
  const auto legendCore = makeWorkbenchLegend(workbench);
  auto legend = [legendCore](const QString &id = QString()) { legendCore(id); };
  auto *legendRefresh = new QTimer(this);
  legendRefresh->setSingleShot(true);
  legendRefresh->setInterval(50);
  connect(legendRefresh, &QTimer::timeout, this, [legend] { legend(); });
  connect(m_impl->m_canvasCtl->canvas(), &QgsMapCanvas::layersChanged, legendRefresh, qOverload<>(&QTimer::start));
  connect(m_impl->m_canvasCtl->canvas(), &QgsMapCanvas::scaleChanged, legendRefresh, qOverload<>(&QTimer::start));
  connect(m_impl->m_canvasCtl->canvas(), &QgsMapCanvas::currentLayerChanged, legendRefresh, qOverload<>(&QTimer::start));
  connect(workbench, &MappingWorkbench::changed, legendRefresh, qOverload<>(&QTimer::start));
  const auto watchLegendLayer = [this, legendRefresh](const QString &id) {
    if (auto *layer = m_impl->m_layerSvc->layer(id)) {
      connect(layer, &QgsMapLayer::rendererChanged, legendRefresh, qOverload<>(&QTimer::start));
      connect(layer, &QgsMapLayer::dataChanged, legendRefresh, qOverload<>(&QTimer::start));
    }
  };
  for (const auto &d : m_impl->m_layerSvc->declared()) watchLegendLayer(d.layerId);
  connect(m_impl->m_layerSvc, &QgisLayerService::layerInstantiated, this, watchLegendLayer);
  auto shown = std::make_shared<QHash<QString, QString>>();
  if (m_impl->m_projectSvc) {
    connect(m_impl->m_projectSvc, &QgisProjectService::projectOpened, this,
            [shown] { shown->clear(); });
  }
  const auto show = makeWorkbenchShow(workbench, legend, shown);
  const auto compare = makeWorkbenchCompare(workbench);
  if (edit)
    for (auto *action : {edit->actionAddPolygon(), edit->actionPaintFacies()})
      connect(action, &QAction::triggered, this, [this, compare, edit, workbench] {
        if (currentPage() != QLatin1String("compose")) return;
        if (edit->currentLayer() && workbench->needsEditEvidence(edit->currentLayer()->customProperty("paleoLayerId").toString())) return;
        // 首次绘面给出入口；用户关闭过参考面板后，不因再次绘面反复拉起。
        if (m_impl->m_referencePanelRegistry && !m_impl->m_referencePanelRegistry->panels().isEmpty()) return;
        QString error;
        compare(QString(), &error);
        m_impl->m_canvasCtl->canvas()->setFocus();
      });
  attachClusterInspector(workbench, show);
  routeCanvasUndo(this, edit, workbench);
  const auto wells = attachWorkbenchWells(workbench, edit, pages, legend, show, compare);
  auto *wellDock = wells.dock;
  const auto openWells = wells.openWells;
  workbench->updateDisplayScale(m_impl->m_canvasCtl->canvas()->scale());
  connect(m_impl->m_canvasCtl->canvas(), &QgsMapCanvas::scaleChanged, workbench,
          &MappingWorkbench::updateDisplayScale);
  attachFaciesDisplayControls(workbench);
  connect(workbench, &MappingWorkbench::displayChanged, this,
          [this, legend, workbench](const QString &id) {
            // 当前层可以是约束过程；固定层级仍要刷新真正的相图图例。
            if (workbench->supportsFaciesDisplay(id))
              legend(id);
            auto *layer = m_impl->m_canvasCtl->canvas()->currentLayer();
            if (layer &&
                layer->customProperty("paleoLayerId").toString() == id) {
              if (!workbench->supportsFaciesDisplay(id))
                legend(id);
              if (m_impl->m_profileSvc)
                m_impl->m_profileSvc->captureCurrentAsTheme(
                    QgisLayerProfileService::pageThemeName(currentPage()));
            }
          });
  // D-03（full-audit-20261021）：结果面复用（showConsistencyReport 内实现）。
  connect(workbench, &MappingWorkbench::consistencyReady, this,
          [this, show](const QVariantMap &report) {
            showConsistencyReport(this, report, m_impl->m_canvasCtl, m_impl->m_layerSvc,
                                  m_impl->m_projectSvc, show);
          });
  attachWorkbenchCommands(workbench, pages, edit, constraint, wells, legend, show, compare, shown);
  connect(workbench, &MappingWorkbench::polygonizeFinished, this,
          [this, pages](const QString &, const QString &productId,
                        const QString &error, bool cancelled) {
            if (!productId.isEmpty())
              return; // 成功走 productReady 收尾（上图 + 选中）
            const QString message =
                cancelled ? tr("相栅格转相面已取消或已过期（%1）。").arg(error)
                          : tr("相栅格转相面失败：%1").arg(error);
            for (auto *page : pages)
              page->showMessage(message);
            paleo::ui::PaleoNotify::statusHint(this, message, 10000);
          });
  connect(workbench, &MappingWorkbench::productReady, this,
          [this, show, pages, workbench, openWells,
           editor = QPointer<PaleoEditingToolbar>(edit), wellDock](const QString &h, const QString &id) {
            // A result can arrive while the user is drawing. Changing the native
            // current layer would discard the vertices in the unfinished polygon.
            const bool keepEditing =
                editingAnotherFaciesDraft(editor, m_impl->m_canvasCtl ? m_impl->m_canvasCtl->canvas() : nullptr,
                                          workbench, id);
            if (!keepEditing && matchesWorkbenchHorizon(m_impl->m_selection, h)) {
              QString error;
              if (!show(id, &error))
                paleo::ui::PaleoNotify::statusHint(this, error, 10000);
              if (workbench->versionForLayer(id).extra.value("result_scope").toString() == "current_formation")
                wellDock->hide();
              else if (!workbench->wellPredictions(id).isEmpty())
                openWells(id);
            } else {
              workbench->clearSuppressedProductZoom(); // 本次不上图：作废标记，别殃及用户下一次显示
            }
            for (auto *page : pages) {
              page->refresh();
              if (page->horizon() == h) {
                if (!keepEditing) page->selectLayer(id);
                page->showMessage(tr("已生成图件：%1").arg(workbench->declaration(id).title));
              }
            }
          });
  connect(workbench, &MappingWorkbench::errorOccurred, this,
          [this, pages](const QString &error) {
            const QString shown = rewriteWorkbenchError(m_impl->m_projectSvc, error);
            paleo::ui::PaleoNotify::statusHint(this, shown, 15000);
            for (auto *page : pages) page->showMessage(shown);
            PaleoNotify::warning(this, tr("编图操作未完成"), shown);
          });
  // #994：选择服务缺席的宿主不接切层联动（回调内已判空，这里连 connect 都省）。
  if (m_impl->m_selection) {
    connect(m_impl->m_selection, &SelectionContext::activeHorizonChanged, this,
            [legend] { legend(); });
    connect(m_impl->m_selection, &SelectionContext::activeHorizonChanged, this,
            [this, show, shown, pages](const QString &h) {
              QMetaObject::invokeMethod(
                  this,
                  [this, show, shown, pages, h, id = shown->value(h)] {
                    // 排队回调执行时选择服务可能已被拆除（#994）：判空后跳过。
                    if (!m_impl->m_selection || m_impl->m_selection->activeHorizon() != h ||
                        id.isEmpty() || shown->value(h) != id)
                      return;
                    QString error;
                    if (show(id, &error))
                      for (auto *page : pages)
                        if (page->horizon() == h)
                          page->selectLayer(id);
                  },
                  Qt::QueuedConnection);
            });
  }
  if (auto *tree = findChild<QgsLayerTreeView *>())
    connect(tree, &QgsLayerTreeView::currentLayerChanged, this,
            [legend](QgsMapLayer *layer) {
              legend(layer ? layer->customProperty("paleoLayerId").toString()
                           : QString());
            });
  const auto publishCommit = [this, workbench, pages](const QString &nativeId) {
              auto *layer = (m_impl->m_projectSvc && m_impl->m_projectSvc->project())
                                ? m_impl->m_projectSvc->project()->mapLayer(nativeId)
                                : nullptr;
              const auto id =
                  layer ? layer->customProperty("paleoLayerId").toString()
                        : QString();
              if (!id.startsWith("draft.") || !workbench->hasUnpublishedChanges(id))
                return;
              QString error;
              const bool ok = workbench->saveEditingVersion(id, &error);
              const auto message = ok ? tr("画布编辑已保存，当前成果版本为 v%1。").arg(workbench->versionForLayer(id).versionNumber) : error;
              paleo::ui::PaleoNotify::statusHint(this, message, 15000);
              for (auto *page : pages) {
                if (!ok && page->horizon() == workbench->declaration(id).horizon) page->selectLayer(id);
                page->showMessage(message);
              }
            };
  if (m_impl->m_editSvc) connect(m_impl->m_editSvc, &QgisEditingService::editCommitted, this, publishCommit);
  else if (edit) connect(edit, &PaleoEditingToolbar::editingStopped, this,
      [publishCommit](const QString &id, bool saved) { if (saved) publishCommit(id); });
  attachWorkbenchRibbonMirrors(this, pages, modes);
  attachMappingEntries(workbench, pages[2]);
  legend();
  // C-W7：完成标记只在全部接线成功后置位（与 attachWorkflows 的「成功才置位」
  // 契约同型，但两者职责不同、不合并）。此前标记在入口即写，前置失败后
  // 重试会被幂等守卫挡掉，半装配状态被当成已完成。
  m_impl->m_workbenchAttached = true;
}
void PaleoMainWindow::activateMappingCanvas(MappingWorkbenchPage *page) {
  const auto *docs = m_impl->m_workspaceDocuments;
  const bool native = docs && docs->isNativeDockMode();
  const bool offMap = native ? docs->currentSurface() != QLatin1String("compose")
                             : (m_impl->m_workspaceStack && m_impl->m_workspaceStack->currentIndex() != 0);
  if (currentPage() != QLatin1String("compose") || offMap) showPage(QStringLiteral("compose"));
  if (auto *tabs = findChild<QTabWidget *>("workbenchTabs.compose")) tabs->setCurrentWidget(page);
}
void PaleoMainWindow::attachMappingEntries(MappingWorkbench *workbench, MappingWorkbenchPage *page) {
  const auto openBasis = [this, page] {
    activateMappingCanvas(page);
    if (m_impl->m_rightDock) { m_impl->m_rightDock->show(); m_impl->m_rightDock->raise(); }
    page->showEditBasis();
  };
  {
    const auto spec = paleo::command::CommandRegistry::spec(QStringLiteral("compose.newMap"));
    auto *newMap = new QAction(PaleoIcons::qgisTheme("mActionNewMap.svg"),
                               QCoreApplication::translate("PaleoCommands", spec.title), page);
    newMap->setObjectName(QStringLiteral("ribbonNewMap"));
    auto *selector = page->findChild<MappingBaseMapSelector *>();
    const auto tip = QCoreApplication::translate("PaleoCommands", spec.tooltip);
    newMap->setWhatsThis(tip);
    const auto updateNewMap = [this, page, workbench, selector, newMap, tip] {
      QString reason;
      const auto *catalog = workbench->catalog();
      if (m_impl->m_projectSvc && m_impl->m_projectSvc->isOpening()) reason = tr("工程正在打开，请稍候");
      else if (!catalog || !catalog->isOpen()) reason = tr("请先打开工程");
      else if (isProjectReadOnly() || catalog->refusesWrites()) reason = tr("工程处于只读模式");
      else if (page->horizon().isEmpty()) reason = tr("请先选择层位");
      newMap->setEnabled(reason.isEmpty());
      newMap->setToolTip(reason.isEmpty() ? tip : reason);
      if (selector) selector->setStartBlockedReason(reason);
    };
    connect(page, &MappingWorkbenchPage::horizonChanged, newMap, updateNewMap);
    connect(workbench, &MappingWorkbench::catalogBound, newMap, updateNewMap);
    if (m_impl->m_projectSvc) connect(m_impl->m_projectSvc, &QgisProjectService::openActiveChanged, newMap, updateNewMap);
    connect(this, &PaleoMainWindow::projectReadOnlyChanged, newMap, updateNewMap);
    updateNewMap();
    bindActionCommand(newMap, spec.commandId, [page = QPointer<MappingWorkbenchPage>(page)](const QVariantMap &) {
      if (page) page->requestCommand(QStringLiteral("newMap"), {{"horizon", page->horizon()}});
    });
    auto *basis = new QAction(PaleoIcons::qgisTheme("mActionFormAnnotation.svg"), tr("解释依据…"), this);
    basis->setObjectName(QStringLiteral("ribbonEditBasis"));
    basis->setToolTip(tr("可选：查看后台自动生成的解释草稿，或手动补充本次解释说明与修改目的（编图不必需预先填写）。"));
    basis->setWhatsThis(basis->toolTip());
    bindCommand(QStringLiteral("compose.editBasis"), [openBasis](const QVariantMap &) { openBasis(); });
    routeCommand(basis, QStringLiteral("compose.editBasis"));
    auto *reference = new QAction(tr("参考证据"), this);
    reference->setObjectName(QStringLiteral("ribbonReferenceEvidence"));
    PaleoActionMirror::mirror(reference, page->commandButton("referencePanel"), false, false);
    commandBinder()->bindMirror(reference, QStringLiteral("compose.references"));
    reference->setWhatsThis(tr("打开参考证据面板，在面板内添加视图并选择证据，与主图联动对照绘制。"));
  }
  if (auto *edit = findChild<PaleoEditingToolbar *>("editingToolbar")) {
    const auto missingBasis = [workbench](const QgsVectorLayer *layer) {
      const auto id = layer ? layer->customProperty("paleoLayerId").toString() : QString();
      return workbench->isFaciesPolygon(id) && workbench->needsEditEvidence(id);
    };
    edit->setMutationGuard([this, page, openBasis, missingBasis](const QgsVectorLayer *layer) {
      if (!missingBasis(layer)) return true;
      openBasis();
      const auto message = tr("请填写右侧的解释说明，点击“启用手动解释依据”后再选择相面编辑工具。");
      page->showMessage(message);
      paleo::ui::PaleoNotify::statusHint(this, message, 15000);
      return false;
    });
    // A tool already armed before a unit/context change still has the workflow
    // mutation guard; bring its refusal back to the same reachable form.
    connect(edit, &PaleoEditingToolbar::editRefused, this, [edit, openBasis, missingBasis] {
      if (missingBasis(edit->currentLayer())) openBasis();
    });
  }
}

// ---------------------------------------------------------------------------
// #473 显示编排域工厂（逐字平移自 attachWorkbench 原地 lambda，行为守恒）：
// 图例 schema/标题组装（legend）、上图互斥与定制绘制序（show）、联动参考
// 窗构造（compare，含参考画布纸面色 token 例外行）。
// ---------------------------------------------------------------------------
PaleoMainWindow::WorkbenchLegendFn PaleoMainWindow::makeWorkbenchLegend(
    MappingWorkbench *workbench) {
  return [this, workbench](const QString &id = QString()) {
    if (!m_impl->m_decorMgr)
      return;
    // #994：无 SelectionContext 的宿主按空层位处理（图例无层位即清空面）。
    const auto h = m_impl->m_selection ? m_impl->m_selection->activeHorizon() : QString();
    auto *canvas = m_impl->m_canvasCtl->canvas();
    const auto visible = canvas->layers();
    const auto eligible = [&](QgsMapLayer *layer) {
      if (!layer || !layer->isInScaleRange(canvas->scale())) return false;
      const auto layerId = layer->customProperty("paleoLayerId").toString();
      const auto d = workbench->declaration(layerId);
      const auto extra = workbench->versionForLayer(layerId).extra;
      const bool raw = paleo::seismic::isRawClusterProduct(extra.value("kind").toString());
      if (!visible.contains(layer)) {
        // On an explicit cluster switch the native tree has already changed, while
        // its canvas bridge is still queued. Other legends follow the rendered layers.
        if (!raw || (layerId != id && layer != canvas->currentLayer())) return false;
        const auto *node = canvas->project() ? canvas->project()->layerTreeRoot()->findLayer(layer->id()) : nullptr;
        if (!node || !node->isVisible()) return false;
      }
      const auto horizon = d.horizon.isEmpty() ? extra.value("horizon").toString() : d.horizon;
      if (!horizon.isEmpty() && !matchesWorkbenchHorizon(m_impl->m_selection,horizon)) return false;
      return !layer->customProperty("paleo/faciesDisplayLegend").toList().isEmpty() ||
          raw ||
          workbench->supportsFaciesDisplay(layerId) ||
          paleo::singlefactor::isAnalysisFactorRaster(extra.value("kind").toString(), extra.value("value_source").toString()) ||
          paleo::singlefactor::rejectsQuantitativeUse(extra.value("kind").toString(), extra.value("value_source").toString());
    };
    auto *symbolLayer = m_impl->m_layerSvc->layer(id);
    if (!eligible(symbolLayer)) symbolLayer = canvas->currentLayer();
    if (!eligible(symbolLayer)) {
      symbolLayer = nullptr;
      for (auto *layer : visible) if (eligible(layer)) { symbolLayer = layer; break; }
    }
    const auto isCompanion = [](const QgsMapLayer *layer) {
      return layer && layer->customProperty(QStringLiteral("paleo.companionLayer")).toBool();
    };
    auto *document = m_impl->m_layerSvc->layer(id);
    if (document != symbolLayer && !visible.contains(document)) document = nullptr;
    if (isCompanion(document)) document = nullptr;
    auto *current = canvas->currentLayer();
    if (!document && current && visible.contains(current) && !isCompanion(current) &&
        !workbench->versionForLayer(current->customProperty("paleoLayerId").toString()).id.isEmpty())
      document = current;
    if (!document && !isCompanion(symbolLayer)) document = symbolLayer;
    if (!document && visible.contains(current) && !isCompanion(current)) document = current;
    if (!document) {
      for (auto *layer : visible) {
        if (!isCompanion(layer)) { document = layer; break; }
      }
    }
    QString documentTitle, documentDetail;
    if (document) {
      const auto source = document->customProperty("paleoLayerId").toString();
      const auto version = workbench->versionForLayer(source);
      documentTitle = version.extra.value(QStringLiteral("title")).toString();
      if (documentTitle.isEmpty()) documentTitle = document->name();
      documentDetail = workbench->declaration(source).horizon;
      if (documentDetail.isEmpty()) documentDetail = version.extra.value(QStringLiteral("horizon")).toString();
      const bool draft = source.startsWith(QStringLiteral("draft."));
      documentTitle = paleo::mapcaption::productTitle(documentTitle, documentDetail,
          version.extra.value(QStringLiteral("unitSelection")).toMap(),
          m_impl->m_selection ? m_impl->m_selection->activeUnit() : paleo::strat::UnitSelection{},
          draft || version.id.isEmpty() ? 0 : version.versionNumber);
      if (draft) {
        documentTitle = tr("工作副本 · %1").arg(documentTitle);
        if (!version.id.isEmpty() && version.versionNumber > 0) {
          if (!documentDetail.isEmpty()) documentDetail += QLatin1Char('\n');
          documentDetail += tr("已登记版本 v%1").arg(version.versionNumber);
        }
      }
    }
    setWorkspaceDocumentCaption(m_impl->m_visualizationTabs, QStringLiteral("compose"), documentTitle, documentDetail);
    if (h.isEmpty() || !symbolLayer) {
      m_impl->m_decorMgr->setFaciesLegend(QString(), {});
      return;
    }
    const auto layerId = symbolLayer->customProperty("paleoLayerId").toString();
    auto v = workbench->versionForLayer(layerId);
    auto d = workbench->declaration(layerId);
    const auto legendKind = v.extra.value("kind").toString();
    if (paleo::seismic::isRawClusterProduct(legendKind)) {
      m_impl->m_decorMgr->setFaciesLegend(tr("%1 · 地震聚类 · v%2").arg(h).arg(v.versionNumber),
          QgisStyleService::seismicClusterLegend(v.extra.value("cluster_ids").toList()));
      return;
    }
    const auto legendSource = v.extra.value("value_source").toString();
    const bool analysisRaster =
        paleo::singlefactor::isAnalysisFactorRaster(legendKind, legendSource);
    const bool cartographic =
        paleo::singlefactor::rejectsQuantitativeUse(legendKind, legendSource);
    const bool product = matchesWorkbenchHorizon(m_impl->m_selection,d.horizon) && workbench->supportsFaciesDisplay(layerId);
    QVariantList schema;
    if (product) {
      // 旧成果冻结的平级分类也迁进三级体系，图例不出现未定义相。
      FaciesTaxonomy::upgrade(v.extra.value("facies").toList(), &schema);
    } else schema = symbolLayer->customProperty("paleo/faciesDisplayLegend").toList();
    QString title = h.isEmpty() ? tr("请选择层位") : tr("%1 · 三级相图例").arg(h);
    if (product)
      title +=
          tr(" · v%1%2")
              .arg(v.versionNumber)
              .arg(v.extra.value("mock").toBool() ? tr(" Mock") : QString());
    if (analysisRaster || cartographic) {
      schema.clear();
      if (auto *r = qobject_cast<QgsRasterLayer *>(symbolLayer);
          r && r->renderer())
        for (const auto &item : r->renderer()->legendSymbologyItems())
          schema << QVariantMap{{"name", item.first},
                                {"color", item.second.name()}};
      title = cartographic
                  ? tr("%1 · 解释性制图 v%2").arg(h).arg(v.versionNumber)
                  : tr("%1 · 数值图例 v%2").arg(h).arg(v.versionNumber);
    } else if (legendKind.startsWith(QLatin1String("constraint")) ||
               legendKind == QLatin1String("contour_lines")) {
      schema.clear();
      title = tr("%1 · %2").arg(h, legendKind == QLatin1String("contour_lines")
                                       ? tr("等值线")
                                       : tr("约束线"));
    }
    if (product) {
      schema = workbench->displayLegend(layerId);
      auto *wellLayer = qobject_cast<QgsVectorLayer *>(symbolLayer);
      const bool wellResult = wellLayer && wellLayer->fields().indexOf("facies_intervals") >= 0;
      title = tr("%1 · %2 · v%3")
                  .arg(h, wellResult ? tr("测井预测 · %1").arg(FaciesHierarchy::title(workbench->resolvedLevel(layerId))) : FaciesHierarchy::title(workbench->resolvedLevel(layerId)))
                  .arg(v.versionNumber);
      // #522（显示锁定）：图例 schema 带非当前解析层级的相面时点名后缀。
      for (const auto &entry : schema)
        if (entry.toMap().value("level").toString() != workbench->resolvedLevel(layerId)) {
          title += tr(" · 含相面层级锁定");
          break;
        }
      if (v.extra.value("mock").toBool())
        title += tr(" · Mock");
    }
    if (!analysisRaster && !cartographic) schema = FaciesMapLegend::presentEntries(symbolLayer, schema);
    m_impl->m_decorMgr->setFaciesLegend(title, schema);
  };
}

PaleoMainWindow::WorkbenchShowFn PaleoMainWindow::makeWorkbenchShow(
    MappingWorkbench *workbench, const WorkbenchLegendFn &legend,
    const std::shared_ptr<QHash<QString, QString>> &shown) {
  return [this, workbench, legend, shown](const QString &id,
                                          QString *error) {
    if (id.startsWith(QLatin1String("sourcesink."))) {
      const auto r = workbench->overlaySourceSinkReference(id);
      if (!r) {
        if (error) *error = r.message();
        return false;
      }
      if (m_impl->m_canvasCtl && m_impl->m_canvasCtl->canvasIfCreated())
        m_impl->m_canvasCtl->canvasIfCreated()->refresh();
      return true;
    }
    const auto d = workbench->declaration(id);
    if (!d.horizon.isEmpty() && !matchesWorkbenchHorizon(m_impl->m_selection,d.horizon)) {
      if (error)
        *error = tr("请切换至图件所属层位 %1，或打开参考面板").arg(d.horizon);
      return false;
    }
    auto *layer = m_impl->m_layerSvc->instantiate(id, error);
    if (!layer)
      return false;
    // 初次实例化和编辑/比例尺变化已负责样式；显示缓存图层无需重建。
    auto *canvas = m_impl->m_canvasCtl->canvas();
    const bool wasFrozen = canvas->isFrozen();
    canvas->freeze(true);
    if (!canvas->mapTool()) {
      auto *pan = canvas->findChild<QgsMapToolPan *>("workbenchPan");
      if (!pan) {
        pan = new QgsMapToolPan(canvas);
        pan->setParent(canvas);
        pan->setObjectName("workbenchPan");
      }
      canvas->setMapTool(pan);
    }
    // Focus one generated result while retaining base data. History stays in
    // the result list and can be compared in independent panels.
    auto *treeRoot = (m_impl->m_projectSvc && m_impl->m_projectSvc->project())
                         ? m_impl->m_projectSvc->project()->layerTreeRoot()
                         : nullptr;
    if (treeRoot) {
      // The imported original can be an opaque polygon above its classified
      // copy. Keep unrelated reference maps visible when showing the result.
      const auto rawVersion = workbench->versionForLayer(id).extra.value("source_raw_version_id").toString();
      const auto original = rawVersion.isEmpty() ? QString() : QStringLiteral("paleomap.") + rawVersion;
      for (const auto &other : m_impl->m_layerSvc->declared())
        if (other.layerId != id && other.horizon == d.horizon &&
            (other.layerId == original || other.layerId.startsWith("product.") ||
             other.layerId.startsWith("factor.") ||
             other.layerId.startsWith("contours.") ||
             other.layerId.startsWith("cartographic.") ||
             other.layerId.startsWith("draft."))) {
          if (auto *old = m_impl->m_layerSvc->layer(other.layerId)) {
            if (old->customProperty(QStringLiteral("paleo.auxiliaryOverlay")).toBool() ||
                old->customProperty(QStringLiteral("paleo.companionLayer")).toBool() ||
                other.group == QLatin1String("06_Reference") ||
                other.group.startsWith(QLatin1String("06_Reference/")) ||
                other.layerId.startsWith(QLatin1String("source_sink.")))
              continue;
            if (auto *node = treeRoot->findLayer(old->id()))
              node->setItemVisibilityChecked(false);
          }
        }
      if (auto *node = treeRoot->findLayer(layer->id()))
        node->setItemVisibilityCheckedParentRecursive(true);
      if (auto *vector = qobject_cast<QgsVectorLayer *>(layer);
          vector && vector->fields().indexOf("facies_intervals") >= 0) {
        // 共享井位/维护表位于树顶部；显示预测时把本图件放到绘制顺序首位，
        // 否则同坐标的基础井点会盖住预测点及其相标注。
        auto order = treeRoot->layerOrder();
        order.removeAll(layer);
        order.prepend(layer);
        treeRoot->setCustomLayerOrder(order);
        treeRoot->setHasCustomLayerOrder(true);
      } else {
        // 自定义绘制顺序一旦生效，新实例化的产层会被追加到序列表尾
        //（画在最底），落在不透明的离线地形底图/阴影之下即整层不可见。
        // 按树序找位（facies-ux 2）：布局器已把图件收进所属地层组并按组序
        // 摆好，绘制序跟随树序——相面压在同层位相栅格之上、底图之上、
        // 井位等共享矢量之下。
        QgisLayerOrganizer::slotIntoCustomOrder(treeRoot, layer);
      }
    }
    if (auto *tree = findChild<QgsLayerTreeView *>())
      tree->setCurrentLayer(layer);
    canvas->setCurrentLayer(layer);
    if (m_impl->m_profileSvc)
      m_impl->m_profileSvc->captureCurrentAsTheme(
          QgisLayerProfileService::pageThemeName(currentPage()));
    // 创建编辑副本或保存版本后的上图保持当前视图；
    // 主动显示图件和新生成成果仍缩放定位。
    if (!workbench->consumeSuppressedProductZoom()) {
      const QString area=QStringLiteral("boundary.project_range");
      const bool factor=d.group==QLatin1String("04_SingleFactor")||d.group.startsWith(QLatin1String("04_SingleFactor/"));
      m_impl->m_canvasCtl->zoomToLayer(factor&&m_impl->m_layerSvc&&m_impl->m_layerSvc->layer(area)?area:id);
    }
    canvas->freeze(wasFrozen);
    if (!wasFrozen) canvas->refresh();
    legend(id);
    shown->insert(d.horizon, id);
    return true;
  };
}

PaleoMainWindow::WorkbenchShowFn PaleoMainWindow::makeWorkbenchCompare(
    MappingWorkbench *workbench) {
  Q_UNUSED(workbench); // #516：参考窗口体系由 MappingReferencePanel 承载
  return [this](const QString &id, QString *error) {
    return showMappingReference(id, error);
  };
}

void PaleoMainWindow::attachFaciesDisplayControls(MappingWorkbench *workbench) {
  const auto controls = findChildren<FaciesDisplayControl *>();
  auto *canvas = m_impl->m_canvasCtl->canvas();
  const auto refresh = [this, workbench, canvas, controls] {
    const auto visible = canvas->layers();
    const auto eligible = [this, workbench, canvas, &visible](QgsMapLayer *layer) {
      if (!layer || !layer->isValid() || !visible.contains(layer) ||
          !layer->isInScaleRange(canvas->scale())) return false;
      const auto id = layer->customProperty("paleoLayerId").toString();
      const auto horizon = workbench->declaration(id).horizon;
      if (m_impl->m_selection && !m_impl->m_selection->activeHorizon().isEmpty() &&
          !matchesWorkbenchHorizon(m_impl->m_selection,horizon)) return false;
      return !workbench->isWellPrediction(id) && workbench->supportsFaciesDisplay(id);
    };
    auto *target = canvas->currentLayer();
    if (!eligible(target)) {
      target = nullptr;
      for (auto *layer : visible) {
        if (!eligible(layer)) continue;
        target = layer; break;
      }
    }
    const auto id = target ? target->customProperty("paleoLayerId").toString() : QString();
    for (auto *control : controls)
      control->setState(id, target ? target->name() : QString(), workbench->displayMode(id),
          workbench->resolvedLevel(id), workbench->displayThresholds(),
          id.isEmpty() ? 0 : int(workbench->pinnedLevels(id).size()));
  };
  auto *timer = new QTimer(this); timer->setSingleShot(true); timer->setInterval(30);
  connect(timer, &QTimer::timeout, this, refresh);
  connect(canvas, &QgsMapCanvas::currentLayerChanged, this, [refresh] { refresh(); });
  connect(canvas, &QgsMapCanvas::layersChanged, this, refresh);
  connect(canvas, &QgsMapCanvas::scaleChanged, timer, qOverload<>(&QTimer::start));
  connect(workbench, &MappingWorkbench::displayChanged, timer, qOverload<>(&QTimer::start));
  connect(workbench, &MappingWorkbench::changed, timer, qOverload<>(&QTimer::start));
  if (m_impl->m_selection) connect(m_impl->m_selection, &SelectionContext::activeHorizonChanged, timer, qOverload<>(&QTimer::start));
  for (auto *control : controls) {
    connect(control, &FaciesDisplayControl::displayModeRequested, this,
        [this, workbench, refresh](const QString &id, const QString &mode) {
          QString error;
          if (!workbench->setDisplayMode(id, mode, &error)) paleo::ui::PaleoNotify::statusHint(this, error, 15000);
          refresh();
        });
    connect(control, &FaciesDisplayControl::thresholdsRequested, this,
        [this, workbench, refresh](double facies, double micro) {
          QString error;
          if (!workbench->setDisplayThresholds(facies, micro, &error)) paleo::ui::PaleoNotify::statusHint(this, error, 15000);
          refresh();
        });
  }
  refresh();
}

void PaleoMainWindow::attachClusterInspector(MappingWorkbench *workbench, const WorkbenchShowFn &show) {
  if (!m_impl->m_canvasCtl) return;
  QScrollArea *scroll = m_impl->m_rightDock ? qobject_cast<QScrollArea *>(m_impl->m_rightDock->widget()) : nullptr;
  QWidget *tasks = scroll ? scroll->takeWidget() : (m_impl->m_rightDock ? m_impl->m_rightDock->widget() : nullptr);
  if (!tasks)
    tasks = paleo::docking::ShellWidgetRegistry::findIn<QWidget>(this, QStringLiteral("rightPanelHost"));
  if (!tasks) return;
  QWidget *tabsParent = (m_impl->m_workbenchShell && m_impl->m_workbenchShell->inspector())
      ? static_cast<QWidget *>(m_impl->m_workbenchShell->inspector())
      : static_cast<QWidget *>(m_impl->m_rightDock);
  auto *tabs = new QTabWidget(tabsParent);
  tabs->setObjectName(QStringLiteral("workspaceContextTabs"));
  tabs->setAccessibleName(tr("右侧工作面板"));
  auto *inspector = new ClusterPatchInspector(workbench, tabs);
  inspector->setReadOnly(isProjectReadOnly());
  tasks->setParent(tabs);
  tabs->addTab(tasks, tr("任务"));
  tasks->show();
  tabs->addTab(inspector, tr("选中上下文"));
  if (m_impl->m_workbenchShell && m_impl->m_workbenchShell->inspector()) m_impl->m_workbenchShell->inspector()->setTaskParamsWidget(tabs);
  else if (scroll) scroll->setWidget(tabs);
  else if (m_impl->m_rightDock) m_impl->m_rightDock->setWidget(tabs);
  auto *canvas = m_impl->m_canvasCtl->canvas();
  auto *picker = new ClusterPatchPicker(canvas);
  connect(picker, &ClusterPatchPicker::cleared, inspector, &ClusterPatchInspector::clearSelection);
  connect(inspector, &ClusterPatchInspector::draftPreviewRequested, picker, &ClusterPatchPicker::previewDraft);
  connect(inspector, &ClusterPatchInspector::highlightRequested, picker, [picker](const QList<qint64> &ids) {
    picker->highlight(ids, PaleoTheme::tokens().focusRing);
  });
  connect(picker, &ClusterPatchPicker::picked, inspector, [this, workbench, inspector, tabs](const QString &id, qint64 fid) {
    const auto horizon = workbench->declaration(id).horizon;
    if (m_impl->m_selection && !matchesWorkbenchHorizon(m_impl->m_selection, horizon)) { inspector->clearSelection(); return; }
    if (!inspector->inspect(id, fid) || tabs->property("preferTask").toBool() ||
        tabs->property("inspectorManuallyHidden").toBool() || property("workspaceFocused").toBool()) return;
    tabs->setCurrentIndex(1);
    if (m_impl->m_workbenchShell && m_impl->m_workbenchShell->inspector()) {
      m_impl->m_workbenchShell->setInspectorVisible(true);
      m_impl->m_workbenchShell->inspector()->setCurrentTab(paleo::chrome::WorkbenchInspector::TaskTab);
    } else if (m_impl->m_rightDock && m_impl->m_rightDock->isHidden()) {
      m_impl->m_rightDock->show();
    }
  });
  connect(tabs, &QTabWidget::currentChanged, tabs, [tabs](int index) { tabs->setProperty("preferTask", index == 0); });
  if (m_impl->m_rightDock)
    connect(m_impl->m_rightDock, &PaleoDockWidget::userVisibilityChanged, tabs, [tabs](bool visible) {
      tabs->setProperty("inspectorManuallyHidden", !visible);
    });
  connect(workbench, &MappingWorkbench::catalogBound, tabs, [tabs] {
    tabs->setCurrentIndex(0);
    tabs->setProperty("preferTask", false);
    tabs->setProperty("inspectorManuallyHidden", false);
  });
  if (auto *open = findChild<QToolButton *>("workspaceInspectorButton")) {
    // 文档条「选中」入口：始终切到选中上下文页，避免整页任务表单抢首屏。
    connect(open, &QToolButton::clicked, tabs, [tabs] {
      tabs->setCurrentIndex(1);
      tabs->setProperty("preferTask", false);
    });
  }
  undoRouter()->registerScope(inspector, nullptr, {
    [inspector](bool undo) { return PaleoUndoStep{inspector->canStep(undo), tr("调整图斑微相")}; },
    [inspector](bool undo) { return inspector->step(undo); }
  });
  connect(inspector, &ClusterPatchInspector::versionSaved, this, [this, workbench, canvas, inspector, show](const QString &id, qint64 fid) {
    if (!canvas->currentLayer() || canvas->currentLayer()->customProperty("paleoLayerId").toString() != id) {
      QString error;
      workbench->suppressNextProductZoom();
      if (!show(id, &error)) {
        workbench->clearSuppressedProductZoom();
        paleo::ui::PaleoNotify::statusHint(this, error, 10000);
        return;
      }
    }
    inspector->inspect(id, fid);
  });
  if (m_impl->m_selection) {
    connect(m_impl->m_selection, &SelectionContext::activeHorizonChanged, inspector, &ClusterPatchInspector::clearSelection);
    connect(m_impl->m_selection, &SelectionContext::activeUnitChanged, inspector, &ClusterPatchInspector::clearSelection);
  }
  if (auto *edit = findChild<PaleoEditingToolbar *>()) {
    connect(inspector, &ClusterPatchInspector::historyChanged, edit, &PaleoEditingToolbar::refreshUndoActions);
  }
}

