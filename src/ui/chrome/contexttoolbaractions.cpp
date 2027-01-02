// 层：视图
// chrome/contexttoolbaractions — 上下文工具条动作构建：页面板命令、镜像动作、编辑工具与菜单绑定
// （原 ribbonpanels.cpp，P6 已迁离 SARibbon；PR-0.3 更名并收口 QGIS 直连）。
// 页面板按钮仍是命令状态源：动作经 PaleoActionMirror::mirror 镜像并统一走 CommandDispatcher。
#include "../paleomainwindow.h"
#include "../paleomainwindow_impl.h"
#include "../workspacedockdocuments.h"
#include "workbenchshell.h"
#include "../actionmirror.h"
#include "../commandplacementui.h"
#include "../commandactionbinder.h"
#include "../faciesdisplaycontrol.h"
#include "../paleoicons.h"
#include "../pages/pagepanels.h"
#include "../datapreview/datapreviewtabs.h"
#include "ui/seismic3d/seismic3dviewpanel.h"
#include "ui/seismic3d/seismic3dviewportwidget.h"
#include "ui/seismicsection/seismicsectiondockwidget.h"
#include "../maptools/identifypopup.h"
#include "../edittools/editingtoolbar.h"
#include "../../qgis/qgiscanvascontroller.h"
#include "../../qgis/qgiscanvasnavigation.h"

#include <QAbstractButton>
#include <QAction>
#include <QComboBox>
#include <QMenu>
#include <QPointer>
#include <QSpinBox>
#include <QTabWidget>
#include <QToolButton>
#include <QWidgetAction>

namespace {

void wirePreviewMaximize(QAction *action, DataPreviewTabs *preview,
                         WorkspaceDockDocuments *documents)
{
  const auto sync = [action, preview] {
    const bool any = preview->tabCount() > 0;
    action->setEnabled(any);
    action->setToolTip(
        any ? PaleoMainWindow::tr("暂时收起数据列表和属性面板，让预览占满工作区（不同于文档条上的「专注」）")
            : PaleoMainWindow::tr("先在数据列表里选一条数据打开预览"));
  };
  if (documents) {
    QObject::connect(documents, &WorkspaceDockDocuments::currentChanged, action, sync);
    QObject::connect(documents, &WorkspaceDockDocuments::documentClosed, action, sync,
                     Qt::QueuedConnection);
  }
  sync();
}

} // namespace

void PaleoMainWindow::bindPreviewMaximizeCommand(QAction *action, QToolButton *button,
                                                 DataPreviewTabs *preview)
{
  bindActionCommand(action, QStringLiteral("data.preview.maximize"),
                    [button = QPointer<QToolButton>(button),
                     preview = QPointer<DataPreviewTabs>(preview)](const QVariantMap &params) {
    if (preview && preview->tabCount() > 0)
      preview->activateLastPreview();
    if (button)
      button->setChecked(CommandActionBinder::targetChecked(params, button->isChecked()));
  });
}

void PaleoMainWindow::setupContextToolbar(DataPage *data, PredictPage *predict,
                                        ConstraintPage *constraint, ComposePage *compose,
                                        ValidatePage *validate, PaleoEditingToolbar *editTb)
{
  const auto placed = [this](const char *commandId, const QIcon &fallback = {}) {
    return paleo::ui::commandplacement::createPlacedAction(QLatin1String(commandId), this, fallback);
  };
  const auto placedMirror = [this, &placed](QWidget *page, const char *commandId,
                                            bool syncText = false,
                                            bool hideSource = true) -> QAction * {
    const QString cid = QLatin1String(commandId);
    const auto cp = paleo::command::CommandPlacementRegistry::placement(cid);
    auto *b = (page && !cp.mirrorButtonName.isEmpty())
                  ? page->findChild<QAbstractButton *>(cp.mirrorButtonName)
                  : nullptr;
    if (!b) return nullptr;
    QAction *a = placed(commandId);
    a->setToolTip(QString());
    a->setWhatsThis(QString());
    PaleoActionMirror::mirror(a, b, syncText, hideSource);
    if (cp.projectGate) registerProjectGateAction(a);
    return commandBinder()->bindMirror(a, cid);
  };

  if (QAction *paramsAct = m_impl->m_rightDock ? m_impl->m_rightDock->toggleViewAction() : nullptr)
  {
    const auto cp = paleo::command::CommandPlacementRegistry::placement(QStringLiteral("view.params"));
    commandBinder()->bindNative(paramsAct, QStringLiteral("view.params"));
    paramsAct->setIcon(paleo::ui::commandplacement::resolvedIcon(cp));
    const QString tip = paleo::ui::commandplacement::resolvedTooltip(cp);
    paramsAct->setToolTip(tip);
    paramsAct->setWhatsThis(tip);
  }

  auto *bottomTabs = findChild<QTabWidget *>(QStringLiteral("bottomTabs"));
  const auto commandAction = [this](QAction *a, const char *id,
                                    std::function<void(const QVariantMap &)> h) {
    return bindActionCommand(a, QLatin1String(id), std::move(h));
  };
  const auto bottomAction = [this, bottomTabs, &placed, &commandAction](
                                QWidget *tab, const char *commandId,
                                std::function<void()> after = {}) -> QAction * {
    if (!tab || !bottomTabs) return nullptr;
    return commandAction(placed(commandId), commandId,
                         [this, bottomTabs, tab, after](const QVariantMap &) {
      if (const int idx = bottomTabs->indexOf(tab); idx >= 0) bottomTabs->setTabVisible(idx, true);
      bottomTabs->setCurrentWidget(tab);
      if (m_impl->m_workbenchShell)
        m_impl->m_workbenchShell->setBottomVisible(true);
      if (after) after();
    });
  };

  QAction *wellSectionAct = nullptr;
  if (m_impl->m_wellSectionPanel)
    wellSectionAct = commandAction(placed("view.wellSection"), "view.wellSection",
                                   [this](const QVariantMap &) {
      if (m_impl->m_workspaceDocuments) m_impl->m_workspaceDocuments->openDocument(QStringLiteral("wellSectionDock"));
    });
  (void)bottomAction(findChild<QWidget *>(QStringLiteral("attributeTablePanel")),
                     "view.attributeTable", [this] {
    if (!m_impl->m_canvasCtl) return;
    QString layerId;
    if (paleo::qgis::canvasnav::currentVectorLayerId(m_impl->m_canvasCtl, &layerId))
      showAttributeTable(layerId);
  });
  (void)bottomAction(findChild<QWidget *>(QStringLiteral("releasePanel")), "view.releases");
  QAction *toValidate = commandAction(placed("view.open.validate"), "view.open.validate",
                                      [this](const QVariantMap &) { showPage(QStringLiteral("validate")); });

  QAction *panAct = nullptr, *zoomInAct = nullptr, *zoomOutAct = nullptr,
          *fullAct = nullptr, *identifyAct = nullptr;
  if (m_impl->m_canvasCtl)
  {
    namespace canvasnav = paleo::qgis::canvasnav;
    const auto toolAction = [this, &placed, &commandAction](canvasnav::Tool kind, const char *commandId,
                                                            IdentifyPresenter *presenter = nullptr) {
      QAction *a = placed(commandId);
      a->setCheckable(true);
      canvasnav::attachTool(m_impl->m_canvasCtl, a, kind, presenter);
      return commandAction(a, commandId, [this, a](const QVariantMap &) {
        canvasnav::activateAttachedTool(m_impl->m_canvasCtl, a);
      });
    };
    panAct = toolAction(canvasnav::Tool::Pan, "map.pan");
    zoomInAct = toolAction(canvasnav::Tool::ZoomIn, "map.zoomIn");
    zoomOutAct = toolAction(canvasnav::Tool::ZoomOut, "map.zoomOut");
    fullAct = commandAction(placed("map.zoomFull"), "map.zoomFull",
                            [this](const QVariantMap &) { m_impl->m_canvasCtl->zoomToFullExtent(); });
    identifyAct = toolAction(canvasnav::Tool::Identify, "map.identify",
                             new IdentifyPopup(m_impl->m_canvasCtl->canvasWidget()));
  }

  addDataImportCommands(data);
  if (data)
  {
    QAction *unresolved = placed("data.list.unresolved");
    unresolved->setCheckable(true);
    commandAction(unresolved, "data.list.unresolved",
                  [data = QPointer<DataPage>(data), unresolved](const QVariantMap &p) {
      if (data) data->setUnresolvedFilter(CommandActionBinder::targetChecked(p, unresolved->isChecked()));
    });
    if (auto *filterBar = data->findChild<QWidget *>(QStringLiteral("unresolvedFilterBar")))
      PaleoActionMirror::followVisibility(unresolved, filterBar);
    commandAction(placed("data.list.refresh"), "data.list.refresh",
                  [data = QPointer<DataPage>(data)](const QVariantMap &) {
      if (data) data->refreshAssetTable();
    });
    commandAction(placed("data.graph.open"), "data.graph.open",
                  [data = QPointer<DataPage>(data)](const QVariantMap &) {
      if (data) data->openDataGraph();
    });
  }

  auto *maxBtn = m_impl->m_previewTabs
                     ? m_impl->m_previewTabs->findChild<QToolButton *>(QStringLiteral("previewMaxButton"))
                     : nullptr;
  if (maxBtn && m_impl->m_previewTabs)
  {
    QAction *maxAct = placed("data.preview.maximize", PaleoIcons::maximize());
    maxAct->setCheckable(true);
    maxAct->setToolTip(QString());
    bindPreviewMaximizeCommand(maxAct, maxBtn, m_impl->m_previewTabs);
    connect(maxBtn, &QAbstractButton::toggled, maxAct, [maxAct](bool on) {
      maxAct->setChecked(on);
      maxAct->setText(on ? tr("还原预览") : tr("最大化预览"));
      maxAct->setIcon(on ? PaleoIcons::restore() : PaleoIcons::maximize());
    });
    wirePreviewMaximize(maxAct, m_impl->m_previewTabs, m_impl->m_workspaceDocuments);
  }
  routeCommand(placed("view.seismic3d"), QStringLiteral("view.seismic3d"));
  routeCommand(placed("view.seismic2d"), QStringLiteral("view.seismic2d"));

  placedMirror(predict, "predict.run");
  addEditingCommands(editTb);
  buildConstraintCommands(constraint, editTb,
                          {toValidate, wellSectionAct, panAct, identifyAct, zoomInAct, zoomOutAct, fullAct});

  placedMirror(compose, "compose.thicknessChain", true);
  placedMirror(compose, "compose.fuse");
  placedMirror(compose, "compose.polygonize");
  placedMirror(compose, "compose.export.pdf");
  commandBinder()->bindNative(m_impl->m_designerAction.data(), QStringLiteral("compose.designer"));
  commandBinder()->bindNative(findChild<QAction *>(QStringLiteral("ribbonMapBookAction")),
                              QStringLiteral("compose.mapbook"));
  placedMirror(compose, "compose.saveVersion", true);
  placedMirror(compose, "compose.publish");
  buildSourceSinkActions();

  placedMirror(validate, "validate.run");
  placedMirror(validate, "validate.openSection");

  commandBinder()->bindNative(findChild<QAction *>(QStringLiteral("sectionWorkbenchAction")),
                              QStringLiteral("view.sectionWorkbench"));
  bindSeismicViewCommands();
  refreshWorkbenchShellCommands();
}

void PaleoMainWindow::bindSeismicViewCommands()
{
  bindCommand(QStringLiteral("view.seismic3d"), [this](const QVariantMap &) {
    syncSeismicVolumeToDocks(true);
    if (!m_impl->m_seismic3dPanel || !m_impl->m_workspaceDocuments) return;
    m_impl->m_workspaceDocuments->openDocument(QStringLiteral("seismic3dDock"));
    if (m_impl->m_seismic3dPanel && m_impl->m_seismic3dPanel->viewport()) {
      m_impl->m_seismic3dPanel->viewport()->fitToBounds();
      m_impl->m_seismic3dPanel->viewport()->update();
    }
  });
  bindCommand(QStringLiteral("view.seismic2d"), [this](const QVariantMap &) {
    syncSeismicVolumeToDocks(true);
    if (m_impl->m_workspaceDocuments) m_impl->m_workspaceDocuments->openDocument(QStringLiteral("seismicSectionDock"));
  });
  bindCommand(QStringLiteral("view.open.faciesMapping"), [this](const QVariantMap &) {
    if (!m_impl->m_faciesMappingPanel || !m_impl->m_workspaceDocuments) return;
    showPage(QStringLiteral("compose"));
    m_impl->m_workspaceDocuments->openDocument(QStringLiteral("faciesMappingDock"));
  });
  bindCommand(QStringLiteral("view.open.propertyModel"), [this](const QVariantMap &) {
    if (!m_impl->m_propModelPanel || !m_impl->m_workspaceDocuments) return;
    showPage(QStringLiteral("compose"));
    m_impl->m_workspaceDocuments->openDocument(QStringLiteral("propertyModelDock"));
  });
}

void PaleoMainWindow::bindEditingCommands(PaleoEditingToolbar *editTb)
{
  if (!editTb) return;
  const std::pair<QAction *, const char *> natives[] = {
      {editTb->actionSelect(), "edit.select"},
      {editTb->actionAddFeature(), "edit.addFeature"},
      {editTb->actionReshape(), "edit.reshape"},
      {editTb->actionMove(), "edit.move"},
      {editTb->actionSplitFeature(), "edit.splitFeature"},
      {editTb->actionAddRing(), "edit.addRing"},
      {editTb->actionVertexEdit(), "edit.vertex"},
      {editTb->actionDeleteSelection(), "edit.deleteSelection"},
      {editTb->actionFaciesOperations(), "edit.faciesOperations"},
      {editTb->actionAddPoint(), "edit.addPoint"},
      {editTb->actionAddLine(), "edit.addLine"},
      {editTb->actionAddPolygon(), "edit.addPolygon"},
      {editTb->actionSplitFacies(), "edit.facies.split"},
      {editTb->actionPaintFacies(), "edit.facies.paint"},
      {editTb->actionMergeFacies(), "edit.facies.merge"},
      {editTb->actionTopological(), "edit.topological"},
      {editTb->actionCrossLayerTopo(), "edit.crossLayerTopo"},
      {editTb->actionEditMode(), "edit.mode"},
      {editTb->actionSave(), "edit.save"},
      {editTb->actionCancel(), "edit.cancel"},
      {editTb->actionUndo(), "edit.undo"},
      {editTb->actionRedo(), "edit.redo"},
      {editTb->actionCaptureStraight(), "edit.capture.straight"},
      {editTb->actionCaptureCircular(), "edit.capture.circular"},
      {editTb->actionCaptureStreaming(), "edit.capture.streaming"},
      {editTb->actionCaptureBezier(), "edit.capture.bezier"},
      {editTb->actionCaptureNurbs(), "edit.capture.nurbs"},
      {editTb->actionCaptureShape(), "edit.capture.shape"},
      {editTb->actionOpenFormAfterAdd(), "edit.addOpenForm"},
      {editTb->actionVertexAllLayers(), "edit.vertexAllLayers"},
      {editTb->actionVertexEditorPanel(), "edit.vertexEditor"},
      {editTb->actionCopyMove(), "edit.copyMove"},
      {editTb->actionSplitParts(), "edit.splitParts"},
      {editTb->actionMergeFeatures(), "edit.mergeFeatures"},
      {editTb->actionMergeAttributes(), "edit.mergeAttributes"},
      {editTb->actionRotate(), "edit.rotate"},
      {editTb->actionScale(), "edit.scale"},
      {editTb->actionSimplify(), "edit.simplify"},
      {editTb->actionOffsetCurve(), "edit.offsetCurve"},
      {editTb->actionReverseLine(), "edit.reverseLine"},
      {editTb->actionTrimExtend(), "edit.trimExtend"},
      {editTb->actionFillRing(), "edit.fillRing"},
      {editTb->actionDeleteRing(), "edit.deleteRing"},
      {editTb->actionAddPart(), "edit.addPart"},
      {editTb->actionDeletePart(), "edit.deletePart"},
      {editTb->actionCutFeatures(), "edit.cut"},
      {editTb->actionCopyFeatures(), "edit.copy"},
      {editTb->actionPasteFeatures(), "edit.paste"},
      {editTb->actionCad(), "edit.cad"}};
  for (const auto &[action, id] : natives)
    commandBinder()->bindNative(action, QLatin1String(id));
  commandBinder()->bindNative(editTb->actionDeleteFeatures(), QStringLiteral("edit.deleteFeatures"),
                              CommandActionBinder::MenuBehavior::TriggerPrimaryAction);
}

void PaleoMainWindow::addEditingCommands(PaleoEditingToolbar *editTb)
{
  if (!editTb) return;
  bindEditingCommands(editTb);
}

void PaleoMainWindow::buildConstraintCommands(ConstraintPage *constraint,
                                              PaleoEditingToolbar *editTb,
                                              const QList<QAction *> &shared)
{
  const auto at = [&shared](int i) { return i < shared.size() ? shared.at(i) : nullptr; };
  QAction *toValidate = at(0), *wellSectionAct = at(1), *panAct = at(2),
          *identifyAct = at(3), *zoomInAct = at(4), *zoomOutAct = at(5), *fullAct = at(6);
  const auto placed = [this](const char *commandId) {
    return paleo::ui::commandplacement::createPlacedAction(QLatin1String(commandId), this);
  };
  const auto placedMirror = [this, &placed](QWidget *page, const char *commandId,
                                            bool syncText = false,
                                            bool hideSource = false) -> QAction * {
    const QString cid = QLatin1String(commandId);
    const auto cp = paleo::command::CommandPlacementRegistry::placement(cid);
    auto *b = (page && !cp.mirrorButtonName.isEmpty())
                  ? page->findChild<QAbstractButton *>(cp.mirrorButtonName)
                  : nullptr;
    if (!b) return nullptr;
    QAction *a = placed(commandId);
    a->setToolTip(QString());
    a->setWhatsThis(QString());
    PaleoActionMirror::mirror(a, b, syncText, hideSource);
    if (cp.projectGate) registerProjectGateAction(a);
    return commandBinder()->bindMirror(a, cid);
  };

  placedMirror(constraint, "singlefactor.acquire");
  placedMirror(constraint, "singlefactor.oneclick");
  QAction *runFactor = placedMirror(constraint, "constraint.idw");
  if (auto *method = constraint ? constraint->findChild<QComboBox *>(QStringLiteral("factorMethodCombo")) : nullptr) {
    const auto updateMethod = [runFactor, method] {
      if (runFactor) runFactor->setText(QObject::tr("生成 · %1").arg(method->currentText()));
    };
    updateMethod();
    connect(method, &QComboBox::currentIndexChanged, this, updateMethod);
  }
  auto *shape = constraint ? constraint->findChild<QComboBox *>(QStringLiteral("shapeCombo")) : nullptr;
  QAction *draw = nullptr;
  const auto drawCp = paleo::command::CommandPlacementRegistry::placement(QStringLiteral("constraint.draw"));
  if (auto *b = constraint ? constraint->findChild<QAbstractButton *>(drawCp.mirrorButtonName) : nullptr)
  {
    draw = placed("constraint.draw");
    draw->setToolTip(QString());
    draw->setWhatsThis(QString());
    PaleoActionMirror::mirror(draw, b);
    commandBinder()->bindMirror(draw, QStringLiteral("constraint.draw"),
                                [shape = QPointer<QComboBox>(shape)](const QVariantMap &p) {
      if (shape && p.contains(QStringLiteral("shape")))
        shape->setCurrentIndex(p.value(QStringLiteral("shape")).toInt());
    });
  }
  if (draw && shape)
  {
    auto *menu = new QMenu(this);
    menu->setObjectName(QStringLiteral("ribbonConstraintShapeMenu"));
    for (int i = 0; i < shape->count(); ++i)
      routeCommand(menu->addAction(shape->itemText(i)), QStringLiteral("constraint.draw"),
                   {{QStringLiteral("shape"), i}});
    draw->setMenu(menu);
  }
  placedMirror(constraint, "constraint.breakLine");
  placedMirror(constraint, "constraint.direction");
  placedMirror(constraint, "constraint.importBarrier");
  placedMirror(constraint, "constraint.importDirection");
  placedMirror(constraint, "singlefactor.contours");
  (void)toValidate;

  QAction *more = commandBinder()->bindNative(placed("view.more.constraint"),
                                              QStringLiteral("view.more.constraint"));
  auto *menu = new QMenu(this);
  menu->setObjectName(QStringLiteral("ribbonConstraintMoreMenu"));
  menu->addSection(tr("逐步运行"));
  if (runFactor) menu->addAction(runFactor);
  menu->addSection(tr("剖面"));
  if (wellSectionAct) menu->addAction(wellSectionAct);
  if (auto *sections = findChild<QAction *>(QStringLiteral("sectionWorkbenchAction")))
    menu->addAction(sections);
  if (panAct) {
    menu->addSection(tr("地图"));
    for (QAction *a : {panAct, identifyAct, zoomInAct, zoomOutAct, fullAct})
      if (a) menu->addAction(a);
  }
  addEditingSettingsMenu(menu, editTb);
  more->setMenu(menu);
}

void PaleoMainWindow::addEditingSettingsMenu(QMenu *menu, PaleoEditingToolbar *editTb)
{
  if (!menu) return;
  menu->addSection(tr("相图显示"));
  auto *facies = new QWidgetAction(menu);
  facies->setObjectName(QStringLiteral("ribbonFaciesDisplayMenuAction"));
  facies->setDefaultWidget(new FaciesDisplayControl(menu));
  menu->addAction(facies);
  if (!editTb) return;
  menu->addSection(tr("捕捉与撤销"));
  const auto mirrorSpin = [menu](QSpinBox *source, const QString &name, const QString &prefix) {
    auto *spin = new QSpinBox(menu);
    spin->setObjectName(name);
    spin->setRange(source->minimum(), source->maximum());
    spin->setPrefix(prefix);
    spin->setSuffix(source->suffix());
    spin->setToolTip(source->toolTip());
    spin->setAccessibleName(source->accessibleName());
    spin->setValue(source->value());
    QObject::connect(spin, &QSpinBox::valueChanged, source, &QSpinBox::setValue);
    QObject::connect(source, &QSpinBox::valueChanged, spin, &QSpinBox::setValue);
    auto *wa = new QWidgetAction(menu);
    wa->setDefaultWidget(spin);
    menu->addAction(wa);
  };
  mirrorSpin(editTb->snapToleranceSpin(), QStringLiteral("ribbonConstraintSnapToleranceSpin"), tr("捕捉 "));
  mirrorSpin(editTb->undoDepthSpin(), QStringLiteral("ribbonConstraintUndoDepthSpin"), tr("撤销 "));
  menu->addAction(editTb->actionUndo());
  menu->addAction(editTb->actionRedo());
}

void PaleoMainWindow::addDataImportCommands(DataPage *data)
{
  const auto placements = paleo::command::CommandPlacementRegistry::forRibbonPanel(
      QStringLiteral("ribbonPanel.data.import"));
  QMenu *moreMenu = nullptr;
  for (const auto &entry : placements) {
    if (!entry.ownerPluginId.isEmpty() || entry.mirrorButtonName.isEmpty()) continue;
    auto *button = data ? data->findChild<QAbstractButton *>(entry.mirrorButtonName) : nullptr;
    if (!button) continue;
    auto *action = paleo::ui::commandplacement::createPlacedAction(entry.commandId, this);
    action->setToolTip(QString());
    action->setWhatsThis(QString());
    if (entry.projectGate) registerProjectGateAction(action);
    PaleoActionMirror::mirror(action, button);
    commandBinder()->bindMirror(action, entry.commandId);
    if (entry.ribbonMode == paleo::command::RibbonButtonMode::OverflowMenu) {
      if (!moreMenu) {
        moreMenu = new QMenu(this);
        moreMenu->setObjectName(QStringLiteral("ribbonImportMoreMenu"));
        moreMenu->setToolTipsVisible(true);
      }
      moreMenu->addAction(action);
    }
  }
  if (moreMenu) {
    auto *moreAction = new QAction(PaleoIcons::qgisTheme(QStringLiteral("mActionAddLayer.svg")),
                                   tr("专项导入"), this);
    moreAction->setObjectName(QStringLiteral("ribbonImportMoreAction"));
    const QString tip = tr("按数据类型导入：离线底图、图件文件夹、单文件、井/测井/地震/边界数据");
    moreAction->setToolTip(tip);
    moreAction->setWhatsThis(tip);
    moreAction->setMenu(moreMenu);
  }
}

void PaleoMainWindow::buildSourceSinkActions()
{
  const auto placements = paleo::command::CommandPlacementRegistry::forRibbonPanel(
      QStringLiteral("ribbonPanel.compose.sourcesink"));
  for (const auto &entry : placements) {
    auto *act = paleo::ui::commandplacement::createPlacedAction(entry.commandId, this);
    routeCommand(act, entry.commandId);
    if (entry.projectGate) registerProjectGateAction(act);
  }
  refreshWorkbenchShellCommands();
}
