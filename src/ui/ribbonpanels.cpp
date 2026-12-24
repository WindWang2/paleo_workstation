// 层：视图
// ribbonpanels — W4 壳瘦身：buildRibbonPanels/addEditingPanel 自
// paleomainwindow.cpp 迁出（仍是 PaleoMainWindow 成员函数，定义在本 TU）。
// 页面板按钮是状态源：ribbon 动作经 PaleoRibbon::mirror 镜像它们。
#include "paleomainwindow.h"
#include "workspacedockdocuments.h"
#include "windowsizing_internal.h"

#include "paleotheme.h"
#include "paleoicons.h"
#include "paleoribbon.h"
#include "commandactionbinder.h" // U1：动作 → 统一命令注册表
#include "ribboncollapse.h"
#include "ribbontitlefit.h"
#include "faciesdisplaycontrol.h"

#include "pages/pagepanels.h"
#include "datapreview/datapreviewtabs.h"
#include "ui/seismicsection/seismicsectiondockwidget.h"
#include "ui/seismic3d/seismic3dviewpanel.h"
#include "ui/seismic3d/seismic3dviewportwidget.h"
#include "webviewpanel.h"
#include "../qgis/qgiscanvascontroller.h"
#include "../qgis/qgisprojectservice.h"
#include "../qgis/qgislayerservice.h"

#include "../catalog/datacatalog.h"
#include "../linkage/selectioncontext.h"

#include <qgsmapcanvas.h>
#include <qgsmaptoolpan.h>
#include <qgsmaptoolzoom.h>
#include "maptools/identifypopup.h"
#include <qgsproject.h>
#include <qgslayertree.h>
#include <qgsvectorlayer.h>
#include <qgsmessagelog.h>
#include "edittools/editingtoolbar.h"

#include <QAbstractItemModel>
#include <QAction>
#include <QComboBox>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSpinBox>
#include <QSignalBlocker>
#include <QToolButton>
#include <QWidgetAction>

// Ribbon 命令组：每个页签按「做事的顺序」排组——数据管理（导入 → 列表 →
// 预览）、智能预测（运行 → 叠加对照 → 编辑 → 地图 → 结果）、单因素图（输入
// → 处理 → 输出 → 编辑 → 更多）、智能编图（编图链 → 编辑 → 地图 →
// 图件输出 → 版本）、验证（验证 → 联动定位 → 地图 → 发布）。
// 页面板按钮是状态源：ribbon 动作经 PaleoRibbon::mirror 镜像它们。
// ---------------------------------------------------------------------------
namespace {
// 「矢量编辑」组内 movePanel 会在构建中途同步 doLayout，此后再加的组只置脏、
// 不落几何（停在 x=0 叠放，直到下一次缩放/滚动）；构建完统一重排一次。
void relayoutRibbonCategories(SARibbonBar *bar) {
  bar->updateRibbonGeometry();
  bar->iterateCategory([](SARibbonCategory *c) {
    if (auto *lay = qobject_cast<SARibbonCategoryLayout *>(c->layout()))
      lay->doLayout();
    return true;
  });
  // #860：组全部就位后接管自适应折叠（大→小→仅图标→下拉，滚动箭头兜底）。
  PaleoRibbon::enableAdaptiveCollapse(bar);
  PaleoRibbon::enableTitleRowFit(bar); // 标题行页签优先
}

void wirePreviewMaximize(QAction *action, DataPreviewTabs *preview,
                         WorkspaceDockDocuments *documents)
{
  const auto sync = [action, preview] {
    const bool any = preview->tabCount() > 0;
    action->setEnabled(any);
    action->setToolTip(any ? PaleoMainWindow::tr("暂时收起数据列表和属性面板，让预览占满工作区（不同于文档条上的「专注」）")
                           : PaleoMainWindow::tr("先在数据列表里选一条数据打开预览"));
  };
  if (documents) {
    QObject::connect(documents, &WorkspaceDockDocuments::currentChanged, action, sync);
    QObject::connect(documents, &WorkspaceDockDocuments::documentClosed, action, sync,
                     Qt::QueuedConnection); // removeTab 后再读 tabCount
  }
  sync();
}
} // namespace

void PaleoMainWindow::bindPreviewMaximizeCommand(QAction *action, QToolButton *button,
                                                 DataPreviewTabs *preview)
{
  bindActionCommand(action, QStringLiteral("data.preview.maximize"),
                    [button = QPointer<QToolButton>(button), preview = QPointer<DataPreviewTabs>(preview)](
                        const QVariantMap &params) {
    if (preview && preview->tabCount() > 0)
      preview->activateLastPreview();
    if (button)
      button->setChecked(CommandActionBinder::targetChecked(params, button->isChecked()));
  });
}

void PaleoMainWindow::buildRibbonPanels(DataPage *data, PredictPage *predict,
                                        ConstraintPage *constraint, ComposePage *compose,
                                        ValidatePage *validate, PaleoEditingToolbar *editTb)
{
  SARibbonBar *bar = ribbonBar();
  if (!bar)
    return;
  bar->beginUpdate();

  const auto icon = [](const char *name) { return PaleoIcons::qgisTheme(QLatin1String(name)); };
  const auto newAction = [this](const QString &text, const QIcon &ic, const QString &tip,
                                const char *name) {
    auto *a = new QAction(ic, text, this);
    a->setObjectName(QLatin1String(name));
    if (!tip.isEmpty())
    {
      a->setToolTip(tip);
      a->setWhatsThis(tip); // 用途串即帮助文本——Shift+F1 走同一句话，不另写
    }
    return a;
  };
  // 镜像命令：面板按钮存在才建（空工作流的测试壳照样能跑）。
  // U1：镜像动作同时登记成命令 commandId（触发经 CommandDispatcher → 激活镜像源）。
  const auto mirrored = [this, &newAction](QWidget *page, const char *buttonName, const char *commandId,
                                           const QString &text, const QIcon &ic, const char *actionName,
                                           bool syncText = false, bool hideSource = true) -> QAction * {
    auto *b = page ? page->findChild<QAbstractButton *>(QLatin1String(buttonName)) : nullptr;
    if (!b)
      return nullptr;
    QAction *a = newAction(text, ic, QString(), actionName);
    PaleoRibbon::mirror(a, b, syncText, hideSource);
    return commandBinder()->bindMirror(a, QLatin1String(commandId));
  };
  const auto addLarge = [](SARibbonPanel *p, QAction *a, bool run = false) {
    if (!p || !a)
      return;
    p->addLargeAction(a);
    if (run)
      PaleoRibbon::markRun(PaleoRibbon::buttonFor(p, a));
  };
  const auto addSmall = [](SARibbonPanel *p, QAction *a) {
    if (p && a)
      p->addSmallAction(a);
  };
  const auto panel = [](SARibbonCategory *cat, const QString &title, const char *name) {
    SARibbonPanel *p = cat->addPanel(title);
    p->setObjectName(QLatin1String(name));
    return p;
  };

  // ---- 共享动作（多个页签复用同一颗 QAction）----
  // 「参数」= 右侧 dock 的 toggleViewAction：文案随页（预测参数/单因素参数…）。
  QAction *paramsAct = m_rightDock ? m_rightDock->toggleViewAction() : nullptr;
  if (paramsAct)
  {
    commandBinder()->bindNative(paramsAct, QStringLiteral("view.params"));
    paramsAct->setIcon(icon("mActionOptions.svg"));
    paramsAct->setToolTip(tr("显示/隐藏右侧参数面板"));
    paramsAct->setWhatsThis(tr("显示/隐藏右侧参数面板"));
  }
  auto *bottomTabs = findChild<QTabWidget *>(QStringLiteral("bottomTabs"));
  // 命令动作：处理器登记到 commandId，动作只路由（同一命令可有多颗动作）。
  const auto commandAction = [this](QAction *a, const char *id, std::function<void(const QVariantMap &)> h) {
    return bindActionCommand(a, QLatin1String(id), std::move(h)); // 状态跟随动作（禁用带原因）
  };
  const auto bottomAction = [this, bottomTabs, &newAction, &commandAction](
                                QWidget *tab, const char *commandId, const QString &text, const QIcon &ic,
                                const QString &tip, const char *name,
                                std::function<void()> after = {}) -> QAction * {
    if (!tab || !bottomTabs)
      return nullptr;
    return commandAction(newAction(text, ic, tip, name), commandId, [this, bottomTabs, tab, after](const QVariantMap &) {
      m_bottomDock->show();
      m_bottomDock->raise();
      bottomTabs->setCurrentWidget(tab);
      if (after)
        after();
    });
  };
  // 「测井对比」底栏页签已按用户要求移除（2026-10-11），ribbon 不再挂入口；
  // 多井曲线对比走下面的连井剖面 dock。

  // 连井剖面 dock 开关（三个编图页共用同一 QAction）。
  QAction *wellSectionAct = nullptr;
  if (m_wellSectionDock)
  {
    wellSectionAct = commandAction(newAction(tr("连井剖面"), icon("mLayoutItemElevationProfile.svg"),
                                             tr("打开「连井剖面」文档：多井对比、分层连线与井间地震。与顶部工作流的「地层对比」面不是同一视图。"),
                                             "ribbonWellSectionAction"),
                                   "view.wellSection", [this](const QVariantMap &) {
      WorkspaceDockDocuments::open(this, m_wellSectionDock);
    });
  }
  QAction *attrAct = bottomAction(findChild<QWidget *>(QStringLiteral("attributeTablePanel")), "view.attributeTable",
                                  tr("属性表"), icon("mActionOpenTable.svg"),
                                  tr("在底部面板打开图层属性表"), "ribbonAttributeTableAction", [this] {
      if (!m_canvasCtl)
        return;
      if (auto *layer = qobject_cast<QgsVectorLayer *>(m_canvasCtl->canvas()->currentLayer())) {
        const QString id = layer->customProperty(QStringLiteral("paleoLayerId")).toString();
        showAttributeTable(id.isEmpty() ? layer->id() : id);
      }
    });
  QAction *releaseAct = bottomAction(findChild<QWidget *>(QStringLiteral("releasePanel")), "view.releases",
                                     tr("发布记录"), icon("mActionHistory.svg"),
                                     tr("在底部面板查看已发布的版本"), "ribbonReleaseAction");
  QAction *toValidate = commandAction(newAction(tr("送交验证"), icon("mActionSharingExport.svg"),
                                                tr("切到验证页，用井点残差检查当前成果"), "ribbonToValidateAction"),
                                      "view.open.validate",
                                      [this](const QVariantMap &) { showPage(QStringLiteral("validate")); });

  // 地图导航：原生 QGIS 工具；setAction 让工具激活/停用时自动勾选/取消。
  QAction *panAct = nullptr, *zoomInAct = nullptr, *zoomOutAct = nullptr, *fullAct = nullptr,
         *identifyAct = nullptr;
  if (m_canvasCtl)
  {
    QgsMapCanvas *cv = m_canvasCtl->canvas();
    const auto toolAction = [this, &newAction, &commandAction](QgsMapTool *tool, const char *commandId,
                                                               const QString &text, const QIcon &ic,
                                                               const QString &tip, const char *name) {
      QAction *a = newAction(text, ic, tip, name);
      a->setCheckable(true);
      tool->setAction(a);
      return commandAction(a, commandId, [this, tool](const QVariantMap &) {
        m_canvasCtl->setMapTool(tool);
        m_canvasCtl->canvas()->setFocus(Qt::OtherFocusReason);
      });
    };
    panAct = toolAction(new QgsMapToolPan(cv), "map.pan", tr("平移"), icon("mActionPan.svg"),
                        tr("拖动平移地图"), "ribbonPanAction");
    zoomInAct = toolAction(new QgsMapToolZoom(cv, false), "map.zoomIn", tr("放大"), icon("mActionZoomIn.svg"),
                           tr("点击或框选放大"), "ribbonZoomInAction");
    zoomOutAct = toolAction(new QgsMapToolZoom(cv, true), "map.zoomOut", tr("缩小"), icon("mActionZoomOut.svg"),
                            tr("点击或框选缩小"), "ribbonZoomOutAction");
    fullAct = commandAction(newAction(tr("全图"), icon("mActionZoomFullExtent.svg"), tr("缩放到全部图层"),
                                      "ribbonZoomFullAction"),
                            "map.zoomFull", [this](const QVariantMap &) { m_canvasCtl->zoomToFullExtent(); });
    identifyAct = toolAction(createIdentifyTool(cv, new IdentifyPopup(cv)), "map.identify", tr("识别"),
                             icon("mActionIdentify.svg"), tr("指针落到要素上时显示悬浮信息，多个命中可切换"),
                             "ribbonIdentifyAction");
  }
  const auto navPanel = [&](SARibbonCategory *cat) {
    if (!panAct || !cat || cat->findChild<SARibbonPanel *>(QStringLiteral("ribbonNavPanel")))
      return; // #824 后单因素图/验证并入同一页签：共用组只建一次
    SARibbonPanel *p = panel(cat, tr("地图"), "ribbonNavPanel");
    addLarge(p, panAct);
    addSmall(p, identifyAct);
    addSmall(p, zoomInAct);
    addSmall(p, zoomOutAct);
    addSmall(p, fullAct);
  };

  // ================= 数据管理 =================
  if (SARibbonCategory *cat = categoryForPage(QStringLiteral("data")))
  {
    addDataImportRibbon(cat, data);

    if (data)
    {
      SARibbonPanel *lp = panel(cat, tr("数据列表"), "ribbonPanel.data.list");
      QAction *unresolved = newAction(tr("只看未决"), icon("mActionFilter2.svg"),
                                      tr("只显示还有未决关联的数据"), "ribbonUnresolvedFilter");
      unresolved->setCheckable(true);
      commandAction(unresolved, "data.list.unresolved",
                    [data = QPointer<DataPage>(data), unresolved](const QVariantMap &p) { // 缺 checked = 取反
        if (data) data->setUnresolvedFilter(CommandActionBinder::targetChecked(p, unresolved->isChecked()));
      });
      // 过滤条显隐（「清除过滤」、导入确认框的「查看未决」）回写勾选态。
      if (auto *filterBar = data->findChild<QWidget *>(QStringLiteral("unresolvedFilterBar")))
        PaleoRibbon::followVisibility(unresolved, filterBar);
      addLarge(lp, unresolved);
      QAction *refresh = newAction(tr("刷新列表"), icon("mActionRefresh.svg"),
                                   tr("按数据目录重建列表"), "ribbonRefreshList");
      commandAction(refresh, "data.list.refresh", [data = QPointer<DataPage>(data)](const QVariantMap &) {
        if (data) data->refreshAssetTable();
      });
      addLarge(lp, refresh);
      QAction *graph = newAction(tr("资料图谱"), icon("mActionAllEdits.svg"),
                                 tr("查看文件资料关联、版本与成果来源"), "ribbonDataGraph");
      commandAction(graph, "data.graph.open", [data = QPointer<DataPage>(data)](const QVariantMap &) {
        if (data) data->openDataGraph();
      });
      addLarge(lp, graph);
    }

    auto *maxBtn = m_previewTabs
                       ? m_previewTabs->findChild<QToolButton *>(QStringLiteral("previewMaxButton"))
                       : nullptr;
    auto *preview = m_previewTabs;
    auto *documents = m_workspaceDocuments;
    if (maxBtn && preview)
    {
      SARibbonPanel *vp = panel(cat, tr("数据预览"), "ribbonPanel.data.preview");
      QAction *maxAct = newAction(tr("最大化预览"), PaleoIcons::maximize(), QString(),
                                  "ribbonPreviewMaximize");
      maxAct->setCheckable(true);
      maxAct->setWhatsThis(tr("暂时收起数据列表和属性面板，让预览占满工作区（不同于文档条上的「专注」）"));
      bindPreviewMaximizeCommand(maxAct, maxBtn, preview);
      connect(maxBtn, &QAbstractButton::toggled, maxAct, [maxAct](bool on) {
        maxAct->setChecked(on);
        maxAct->setText(on ? tr("还原预览") : tr("最大化预览"));
        maxAct->setIcon(on ? PaleoIcons::restore() : PaleoIcons::maximize());
      });
      // 没有打开的预览时不可用（禁用必带原因，§35）。
      wirePreviewMaximize(maxAct, preview, documents);
      addLarge(vp, maxAct);
    }

    SARibbonPanel *sp = panel(cat, tr("地震视口"), "ribbonPanel.data.seismic");
    addLarge(sp, routeCommand(newAction(tr("三维视口"), icon("3d.svg"), tr("打开三维地震体立体视口"),
                                        "ribbonActionSeismic3D"), QStringLiteral("view.seismic3d")));
    addLarge(sp, routeCommand(newAction(tr("地震剖面"), icon("mIconRasterLayer.svg"),
                                        tr("打开二维地震与井震标定剖面"), "ribbonActionSeismic2D"),
                              QStringLiteral("view.seismic2d")));
  }

  // ================= 智能预测 =================
  if (SARibbonCategory *cat = categoryForPage(QStringLiteral("predict")))
  {
    SARibbonPanel *p = panel(cat, tr("预测运行"), "ribbonPanel.predict.run");
    addLarge(p, registerProjectGateAction(mirrored(predict, "runButton", "predict.run", tr("运行预测"), icon("mActionStart.svg"),
                      "ribbonRunPrediction")),
          true);
    addLarge(p, paramsAct);
    if (attrAct)
    {
      // 保留锚点 ribbonPanel.predict.compare（地震剖面插件挂载 ribbonPredictSeismicSectionObjects）。
      // 原三维/二维视口按钮与「数据管理 › 地震视口」重复，已去重。
      SARibbonPanel *cp = panel(categoryForPage(QStringLiteral("seismic")), tr("地震浏览与对照"), "ribbonPanel.predict.compare");
      addLarge(cp, attrAct);
    }
    if (wellSectionAct)
      addLarge(panel(cat, tr("连井分析"), "ribbonPanel.predict.correlation"),
            wellSectionAct);
    addEditingPanel(cat, editTb);
    navPanel(cat);
  }

  // ================= 单因素图 =================（反馈 #19：buildConstraintRibbon）
  if (SARibbonCategory *cat = categoryForPage(QStringLiteral("constraint")))
    buildConstraintRibbon(cat, constraint, editTb,
                          {paramsAct, toValidate, wellSectionAct, panAct, identifyAct, zoomInAct,
                           zoomOutAct, fullAct});

  // ================= 智能编图 =================
  if (SARibbonCategory *cat = categoryForPage(QStringLiteral("compose")))
  {
    SARibbonPanel *p = panel(cat, tr("编图链"), "ribbonPanel.compose.chain");
    addLarge(p, registerProjectGateAction(mirrored(compose, "thicknessChainButton", "compose.thicknessChain", tr("生成等厚图"),
                      icon("processingAlgorithm.svg"), "ribbonThicknessChain", true)),
          true);
    addSmall(p, mirrored(compose, "fuseButton", "compose.fuse", tr("合成编图"), icon("processingModel.svg"),
                      "ribbonFuse"));
    addSmall(p, mirrored(compose, "polygonizeButton", "compose.polygonize", tr("转为相多边形"),
                      icon("mActionCapturePolygon.svg"), "ribbonPolygonize"));
    addSmall(p, paramsAct); // R6 #860
    if (wellSectionAct)
      addLarge(panel(cat, tr("连井分析"), "ribbonPanel.compose.correlation"),
            wellSectionAct);
    addEditingPanel(cat, editTb);
    navPanel(cat);

    SARibbonPanel *op = panel(cat, tr("图件输出"), "ribbonPanel.compose.output");
    addLarge(op, registerProjectGateAction(mirrored(compose, "exportPdfButton", "compose.export.pdf", tr("导出地质图"), icon("mActionSaveAsPDF.svg"),
                       "ribbonExportPdf")));
    if (QAction *designer = commandBinder()->bindNative(m_designerAction.data(),
                                                        QStringLiteral("compose.designer")))
    {
      addSmall(op, designer); // R6 #860：次要输出改小按钮，1920 少横向溢出
      if (auto *b = PaleoRibbon::buttonFor(op, designer))
      {
        b->setObjectName(QStringLiteral("designerButton"));
        b->setAccessibleName(tr("打开图件设计器"));
      }
    }
    if (QAction *mapBook = commandBinder()->bindNative(findChild<QAction *>(QStringLiteral("ribbonMapBookAction")),
                                                       QStringLiteral("compose.mapbook")))
    {
      addSmall(op, mapBook); // R6 #860
      if (auto *b = PaleoRibbon::buttonFor(op, mapBook))
      {
        b->setObjectName(QStringLiteral("mapBookButton"));
        b->setAccessibleName(tr("打开地图册批量导出"));
      }
    }

    // R6 #860：版本动作并入「图件输出」，少一组标题/分隔，1920 少 › 滚动
    addSmall(op, registerProjectGateAction(mirrored(compose, "saveVersionButton", "compose.saveVersion", tr("保存版本"), icon("mActionFileSaveAs.svg"),
                       "ribbonSaveVersion", true)));
    addSmall(op, mirrored(compose, "publishButton", "compose.publish", tr("发布"), icon("mActionSharing.svg"),
                       "ribbonPublish"));
    addSmall(op, toValidate); buildSourceSinkRibbonPanel(cat);
  }

  // ================= 验证 =================
  if (SARibbonCategory *cat = categoryForPage(QStringLiteral("validate")))
  {
    SARibbonPanel *p = panel(cat, tr("验证"), "ribbonPanel.validate.run");
    addLarge(p, registerProjectGateAction(mirrored(validate, "runButton", "validate.run", tr("运行验证"), icon("mActionStart.svg"),
                      "ribbonRunValidation")),
          true);
    // paramsAct 已挂在同页签（compose）的「编图链」组，不重复添加。
    QAction *section = mirrored(validate, "openSeismicSectionButton", "validate.openSection", tr("看这条剖面"),
                                icon("mIconRasterLayer.svg"), "ribbonOpenSection");
    if (section)
    {
      SARibbonPanel *lp = panel(cat, tr("联动定位"), "ribbonPanel.validate.locate");
      addLarge(lp, section);
    }
    navPanel(cat);
    if (releaseAct)
      addLarge(panel(cat, tr("发布"), "ribbonPanel.validate.release"), releaseAct);
  }

  if (auto *sections = commandBinder()->bindNative(findChild<QAction *>("sectionWorkbenchAction"),
                                                   QStringLiteral("view.sectionWorkbench"))) {
    for (const auto &page : {"data", "predict", "compose"}) // 单因素图页在「更多」菜单
      if (auto *cat = categoryForPage(QString::fromLatin1(page)))
        addLarge(panel(cat, tr("井震剖面"), "ribbonPanel.sections"), sections);
  }

  bindSeismicViewCommands();
  bar->endUpdate();
  relayoutRibbonCategories(bar);
}

// view.seismic3d / view.seismic2d：数据管理与地震相分析两个页签共用的处理器。
void PaleoMainWindow::bindSeismicViewCommands()
{
  bindCommand(QStringLiteral("view.seismic3d"), [this](const QVariantMap &) {
    syncSeismicVolumeToDocks(true);
    if (!m_seismic3dDock)
      return;
    WorkspaceDockDocuments::open(this, m_seismic3dDock);
    if (m_seismic3dPanel && m_seismic3dPanel->viewport()) {
      m_seismic3dPanel->viewport()->fitToBounds();
      m_seismic3dPanel->viewport()->update();
    }
  });
  bindCommand(QStringLiteral("view.seismic2d"), [this](const QVariantMap &) {
    syncSeismicVolumeToDocks(true);
    WorkspaceDockDocuments::open(this, m_seismicSectionDock);
  });
}

namespace {
SARibbonPanel *addPartitionPanel(SARibbonCategory *category, PaleoEditingToolbar *toolbar) {
  auto *panel = category->addPanel(QObject::tr("相面分区"));
  panel->setObjectName("ribbonFaciesPartitionPanel");
  panel->addLargeAction(toolbar->actionFaciesOperations(), QToolButton::InstantPopup);
  auto *master = toolbar->partitionCodeCombo();
  auto *combo = new QComboBox(panel); combo->setObjectName("ribbonPartitionFaciesCode");
  combo->setModel(master->model()); combo->setMinimumContentsLength(14);
  combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  combo->setAccessibleName(master->accessibleName()); panel->addSmallWidget(combo);
  const auto sync = [master, combo, panel] {
    const QSignalBlocker blocked(combo); combo->setCurrentIndex(master->currentIndex());
    combo->setEnabled(master->isEnabled()); combo->setToolTip(master->toolTip());
    panel->setToolTip(master->toolTip());
  };
  QObject::connect(combo, &QComboBox::activated, master, [master](int index) { master->setCurrentIndex(index); });
  QObject::connect(master, &QComboBox::currentIndexChanged, combo, sync);
  QObject::connect(toolbar, &PaleoEditingToolbar::stateChanged, combo, sync);
  sync();
  return panel;
}
}
// 编辑条共享动作本身即实现（QAction 由 PaleoEditingToolbar 门控/勾选）：只打 commandId，
// 幂等（三个编图页签共用同一批动作）。
void PaleoMainWindow::bindEditingCommands(PaleoEditingToolbar *editTb)
{
  if (!editTb)
    return;
  const std::pair<QAction *, const char *> natives[] = {
      {editTb->actionSelect(), "edit.select"},       {editTb->actionAddFeature(), "edit.addFeature"},
      {editTb->actionReshape(), "edit.reshape"},     {editTb->actionMove(), "edit.move"},
      {editTb->actionSplitFeature(), "edit.splitFeature"},
      {editTb->actionAddRing(), "edit.addRing"},
      {editTb->actionVertexEdit(), "edit.vertex"},
      {editTb->actionDeleteSelection(), "edit.deleteSelection"},
      {editTb->actionFaciesOperations(), "edit.faciesOperations"},
      {editTb->actionAddPoint(), "edit.addPoint"},   {editTb->actionAddLine(), "edit.addLine"},
      {editTb->actionAddPolygon(), "edit.addPolygon"}, {editTb->actionSplitFacies(), "edit.facies.split"},
      {editTb->actionPaintFacies(), "edit.facies.paint"}, {editTb->actionMergeFacies(), "edit.facies.merge"},
      {editTb->actionTopological(), "edit.topological"}, {editTb->actionCrossLayerTopo(), "edit.crossLayerTopo"},
      {editTb->actionEditMode(), "edit.mode"},       {editTb->actionSave(), "edit.save"},
      {editTb->actionCancel(), "edit.cancel"},       {editTb->actionUndo(), "edit.undo"},
      {editTb->actionRedo(), "edit.redo"}};
  for (const auto &[action, id] : natives)
    commandBinder()->bindNative(action, QLatin1String(id));
  commandBinder()->bindNative(editTb->actionDeleteFeatures(), QStringLiteral("edit.deleteFeatures"),
                              CommandActionBinder::MenuBehavior::TriggerPrimaryAction);
}

void PaleoMainWindow::addEditingPanel(SARibbonCategory *category, PaleoEditingToolbar *editTb,
                                      bool compact)
{
  // #824 后单因素图并入「单井相分析」页签：同一页签只挂一个「矢量编辑」组。
  if (!category || category->findChild<SARibbonPanel *>(QStringLiteral("ribbonEditPanel")))
    return;
  if (!compact)
    addFaciesDisplayPanel(category);
  if (!editTb)
    return;
  SARibbonPanel *p = category->addPanel(tr("矢量编辑"));
  p->setObjectName(QStringLiteral("ribbonEditPanel"));

  // 目标图层：共享编辑条下拉的 model（●标记编辑中图层，同一份数据）；用户
  // 选择经 setCurrentLayer 回写——与编辑条自身 activated 同一路径。
  QComboBox *master = editTb->layerCombo();
  auto *combo = new QComboBox(p);
  combo->setObjectName(QStringLiteral("ribbonEditLayerCombo"));
  combo->setAccessibleName(tr("当前矢量图层"));
  combo->setToolTip(tr("与图层树同步；选择要素不进入编辑，修改要素时自动开始编辑"));
  combo->setPlaceholderText(tr("选择可编辑图层"));
  combo->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  combo->setMinimumContentsLength(12);
  combo->setMaximumWidth(paleo::ui_detail::charColumns(combo, 28)); // R6 #845：字符宽口径
  combo->setModel(master->model());
  auto *state = new QLabel(p);
  state->setObjectName(QStringLiteral("ribbonEditState"));
  connect(combo, &QComboBox::activated, editTb, [editTb, combo](int i) {
    editTb->setCurrentLayer(qvariant_cast<QgsVectorLayer *>(combo->itemData(i)));
  });
  const auto sync = [combo, state, master, editTb] {
    combo->setCurrentIndex(master->currentIndex());
    state->setText(editTb->stateLabel()->text());
    state->setToolTip(state->text());
  };
  connect(master, &QComboBox::currentIndexChanged, combo, sync);
  connect(editTb, &PaleoEditingToolbar::stateChanged, combo, sync);
  // 编辑条重建下拉时屏蔽了自身信号——model 变化与会话切换后排队再对一次。
  QAbstractItemModel *model = master->model();
  connect(model, &QAbstractItemModel::modelReset, combo, sync, Qt::QueuedConnection);
  connect(model, &QAbstractItemModel::rowsInserted, combo, sync, Qt::QueuedConnection);
  connect(model, &QAbstractItemModel::rowsRemoved, combo, sync, Qt::QueuedConnection);
  connect(editTb, &PaleoEditingToolbar::editingStarted, combo, sync, Qt::QueuedConnection);
  connect(editTb, &PaleoEditingToolbar::editingStopped, combo, sync, Qt::QueuedConnection);
  sync();
  auto *context = category->addPanel(tr("编辑图层"));
  context->setObjectName(QStringLiteral("ribbonEditContextPanel"));
  // Insert the context before the tools to keep the workflow left-to-right.
  category->movePanel(category->panelIndex(context), category->panelIndex(p));
  state->setMaximumWidth(paleo::ui_detail::charColumns(state, 28));
  state->setToolTip(editTb->stateLabel()->text());
  context->addSmallWidget(combo);
  context->addSmallWidget(state);

  bindEditingCommands(editTb);
  context->addSmallAction(editTb->actionSelect());
  p->addLargeAction(editTb->actionAddFeature(), QToolButton::MenuButtonPopup);
  p->addSmallAction(editTb->actionReshape());
  p->addSmallAction(editTb->actionMove());
  p->addSmallAction(editTb->actionSplitFeature());
  p->addSmallAction(editTb->actionAddRing());
  p->addSmallAction(editTb->actionDeleteFeatures(), QToolButton::MenuButtonPopup);
  p->addSmallAction(editTb->actionVertexEdit());
  auto *partition = addPartitionPanel(category, editTb);
  auto *session = category->addPanel(tr("编辑会话"));
  session->setObjectName(QStringLiteral("ribbonEditSessionPanel"));
  session->addSmallAction(editTb->actionTopological());
  session->addSmallAction(editTb->actionCrossLayerTopo());
  session->addSmallAction(editTb->actionEditMode());
  session->addSmallAction(editTb->actionSave());
  session->addSmallAction(editTb->actionCancel());
  const auto showTargetTools = [p, session, partition, editTb] {
    const bool writable = editTb->actionEditMode()->isEnabled();
    p->setVisible(writable);
    session->setVisible(writable);
    partition->setVisible(editTb->actionFaciesOperations()->isEnabled());
  };
  connect(editTb, &PaleoEditingToolbar::stateChanged, p, showTargetTools);
  showTargetTools();
  auto *settings = category->addPanel(tr("吸附与撤销"));
  settings->setObjectName(QStringLiteral("ribbonEditingSettingsPanel"));
  const auto mirrorSpin = [settings](QSpinBox *source, const QString &name, const QString &prefix) {
    auto *spin = new QSpinBox(settings);
    spin->setObjectName(name);
    spin->setRange(source->minimum(), source->maximum());
    spin->setFont(source->font());
    spin->setPrefix(prefix);
    spin->setSuffix(source->suffix());
    spin->setToolTip(source->toolTip());
    spin->setAccessibleName(source->accessibleName());
    spin->setValue(source->value());
    QObject::connect(spin, &QSpinBox::valueChanged, source, &QSpinBox::setValue);
    QObject::connect(source, &QSpinBox::valueChanged, spin, &QSpinBox::setValue);
    settings->addSmallWidget(spin);
  };
  mirrorSpin(editTb->snapToleranceSpin(), QStringLiteral("ribbonEditingSnapToleranceSpin"), tr("吸附 "));
  mirrorSpin(editTb->undoDepthSpin(), QStringLiteral("ribbonEditingUndoDepthSpin"), tr("撤销 "));
  settings->addSmallAction(editTb->actionUndo());
  settings->addSmallAction(editTb->actionRedo());

}

// ---------------------------------------------------------------------------
// 单因素图页签（反馈 #19）：自 buildRibbonPanels 析出（file_budget 防增长闸）。
// 反馈 #19：按 输入 → 处理 → 输出 三组排布，与参数面板三段一致；少用组
//（连井、井震剖面、地图导航、相图显示）收进「更多」溢出菜单；编辑工具常驻，
// 动作对象不变（objectName/快捷键/帮助清单照常命中）。
// shared = {参数, 送交验证, 连井剖面, 平移, 识别, 放大, 缩小, 全图}（可为空）。
void PaleoMainWindow::buildConstraintRibbon(SARibbonCategory *cat, ConstraintPage *constraint,
                                            PaleoEditingToolbar *editTb,
                                            const QList<QAction *> &shared)
{
  const auto at = [&shared](int i) { return i < shared.size() ? shared.at(i) : nullptr; };
  QAction *paramsAct = at(0), *toValidate = at(1), *wellSectionAct = at(2), *panAct = at(3),
          *identifyAct = at(4), *zoomInAct = at(5), *zoomOutAct = at(6), *fullAct = at(7);
  const auto icon = [](const char *name) { return PaleoIcons::qgisTheme(QLatin1String(name)); };
  const auto newAction = [this](const QString &text, const QIcon &ic, const QString &tip,
                                const char *name) {
    auto *a = new QAction(ic, text, this);
    a->setObjectName(QLatin1String(name));
    if (!tip.isEmpty()) {
      a->setToolTip(tip);
      a->setWhatsThis(tip);
    }
    return a;
  };
  // U1：镜像动作同时登记成命令 commandId（触发经 CommandDispatcher → 激活镜像源）。
  const auto mirrored = [this, &newAction](QWidget *page, const char *buttonName, const char *commandId,
                                           const QString &text, const QIcon &ic, const char *actionName,
                                           bool syncText = false, bool hideSource = true) -> QAction * {
    auto *b = page ? page->findChild<QAbstractButton *>(QLatin1String(buttonName)) : nullptr;
    if (!b)
      return nullptr;
    QAction *a = newAction(text, ic, QString(), actionName);
    PaleoRibbon::mirror(a, b, syncText, hideSource);
    return commandBinder()->bindMirror(a, QLatin1String(commandId));
  };
  const auto addLarge = [](SARibbonPanel *p, QAction *a, bool run = false) {
    if (!p || !a)
      return;
    p->addLargeAction(a);
    if (run)
      PaleoRibbon::markRun(PaleoRibbon::buttonFor(p, a));
  };
  const auto addSmall = [](SARibbonPanel *p, QAction *a) {
    if (p && a)
      p->addSmallAction(a);
  };
  const auto panel = [](SARibbonCategory *c, const QString &title, const char *name) {
    SARibbonPanel *p = c->addPanel(title);
    p->setObjectName(QLatin1String(name));
    return p;
  };
  SARibbonPanel *inp = panel(cat, tr("1. 获取单因素"), "ribbonPanel.constraint.input");
  Q_UNUSED(paramsAct); // paramsAct 已挂在同页签（predict）的「预测运行」组，不重复添加。
  addLarge(inp, mirrored(constraint, "extractWellFactorsButton", "singlefactor.acquire", tr("获取单因素"),
                         icon("mIconPointLayer.svg"), "ribbonExtractWellFactors", false, false));

  SARibbonPanel *lines = panel(cat, tr("2. 约束线（可选）"), "ribbonPanel.constraint.constraints");
  SARibbonPanel *ip = panel(cat, tr("3. 生成等值图"), "ribbonPanel.constraint.idw");
  addLarge(ip, registerProjectGateAction(mirrored(constraint, "factorOneClickButton", "singlefactor.oneclick", tr("生成等值图"),
                        icon("processingModel.svg"), "ribbonFactorOneClick", false, false)), true);
  QAction *runFactor = registerProjectGateAction(mirrored(constraint, "generateFactorButton", "constraint.idw", tr("生成单因素图"),
                                icon("mActionStart.svg"), "ribbonRunIdw", false, false));
  if (auto *method = constraint ? constraint->findChild<QComboBox *>(QStringLiteral("factorMethodCombo")) : nullptr) {
    const auto updateMethod = [runFactor, method] {
      if (runFactor) runFactor->setText(QObject::tr("生成 · %1").arg(method->currentText()));
    };
    updateMethod(); connect(method, &QComboBox::currentIndexChanged, this, updateMethod);
  }
  // 约束属于处理段的可选项：小按钮。
  auto *shape = constraint ? constraint->findChild<QComboBox *>(QStringLiteral("shapeCombo"))
                           : nullptr;
  QAction *draw = nullptr;
  if (auto *b = constraint ? constraint->findChild<QAbstractButton *>(QStringLiteral("drawButton")) : nullptr)
  {
    draw = newAction(tr("绘制约束"), icon("mActionCaptureLine.svg"), QString(), "ribbonDrawConstraint");
    PaleoRibbon::mirror(draw, b);
    // constraint.draw 参数 shape = 形状下拉序号：先切形状再激活绘制（下拉菜单与 Ctrl+K 同一命令）。
    commandBinder()->bindMirror(draw, QStringLiteral("constraint.draw"),
                                [shape = QPointer<QComboBox>(shape)](const QVariantMap &p) {
      if (shape && p.contains(QStringLiteral("shape")))
        shape->setCurrentIndex(p.value(QStringLiteral("shape")).toInt());
    });
  }
  if (draw)
  {
    // 拆分按钮：主体按参数面板当前形状画；下拉直接挑形状开画。
    if (shape)
    {
      auto *menu = new QMenu(this);
      menu->setObjectName(QStringLiteral("ribbonConstraintShapeMenu"));
      for (int i = 0; i < shape->count(); ++i)
        routeCommand(menu->addAction(shape->itemText(i)), QStringLiteral("constraint.draw"),
                     {{QStringLiteral("shape"), i}});
      draw->setMenu(menu);
      lines->addSmallAction(draw, QToolButton::MenuButtonPopup);
    }
    else
      addSmall(lines, draw);
  }
  addLarge(lines, mirrored(constraint, "breakLineButton", "constraint.breakLine", tr("间隔线"), icon("mActionCaptureLine.svg"), "ribbonDrawBreakLine", false, false));
  addLarge(lines, mirrored(constraint, "directionButton", "constraint.direction", tr("方向线"), icon("mActionCaptureLine.svg"), "ribbonDrawDirection", false, false));
  addSmall(lines, mirrored(constraint, "barrierImportButton", "constraint.importBarrier", tr("导入间隔线"), icon("mActionAddLayer.svg"), "ribbonImportBarrier", false, false));
  addSmall(lines, mirrored(constraint, "directionImportButton", "constraint.importDirection", tr("导入方向线"), icon("mActionAddLayer.svg"), "ribbonImportDirection", false, false));

  SARibbonPanel *op = panel(cat, tr("4. 等值线（可选）"), "ribbonPanel.constraint.result");
  addLarge(op, mirrored(constraint, "contourButton", "singlefactor.contours", tr("提取等值线"),
                        icon("mActionAddLayer.svg"), "ribbonFactorContour", false, false));
  addLarge(op, toValidate);

  addEditingPanel(cat, editTb, /*compact=*/true);

  // 溢出：「更多」菜单（objectName ribbonConstraintMoreMenu）。
  SARibbonPanel *mp = panel(cat, tr("更多"), "ribbonPanel.constraint.more");
  QAction *more = commandBinder()->bindNative(newAction(tr("更多"), icon("mActionOptions.svg"),
                                                       tr("连井剖面、井震剖面、地图导航、相图显示、捕捉与撤销"),
                                                       "ribbonConstraintMoreAction"),
                                             QStringLiteral("view.more.constraint"));
  auto *menu = new QMenu(this);
  menu->setObjectName(QStringLiteral("ribbonConstraintMoreMenu"));
  menu->addSection(tr("逐步运行"));
  if (runFactor) menu->addAction(runFactor);
  menu->addSection(tr("剖面"));
  if (wellSectionAct)
    menu->addAction(wellSectionAct);
  if (auto *sections = findChild<QAction *>("sectionWorkbenchAction"))
    menu->addAction(sections);
  if (panAct) {
    menu->addSection(tr("地图"));
    for (QAction *a : {panAct, identifyAct, zoomInAct, zoomOutAct, fullAct})
      if (a)
        menu->addAction(a);
  }
  addEditingSettingsMenu(menu, editTb);
  more->setMenu(menu);
  mp->addLargeAction(more, QToolButton::InstantPopup);
}

void PaleoMainWindow::addEditingSettingsMenu(QMenu *menu, PaleoEditingToolbar *editTb)
{
  if (!menu)
    return;
  menu->addSection(tr("相图显示"));
  auto *facies = new QWidgetAction(menu);
  facies->setObjectName(QStringLiteral("ribbonFaciesDisplayMenuAction"));
  facies->setDefaultWidget(new FaciesDisplayControl(menu));
  menu->addAction(facies);
  if (!editTb)
    return;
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

void PaleoMainWindow::addFaciesDisplayPanel(SARibbonCategory *category) {
  if (!category) return;
  auto *panel = category->addPanel(tr("相图显示"));
  panel->setObjectName("ribbonFaciesDisplayPanel");
  panel->addLargeWidget(new FaciesDisplayControl(panel));
}

void PaleoMainWindow::addDataImportRibbon(SARibbonCategory *category, DataPage *data) {
  auto *panel = category->addPanel(tr("数据导入")); panel->setObjectName("ribbonPanel.data.import");
  const struct { const char *button; const char *action; const char *command; const char *text; const char *icon; bool large; } entries[] = {
    {"importPaleomap", "ribbonImportPaleomap", "data.import.paleomap", QT_TR_NOOP("导入现有古地理图"), "mIconPolygonLayer.svg", true},
    {"importOfflineBasemap", "ribbonImportOfflineBasemap", "data.import.offlineBasemap", QT_TR_NOOP("导入离线底图"), "mIconRasterLayer.svg", false},
    {"importPaleomapFolder", "ribbonImportPaleomapFolder", "data.import.paleomapFolder", QT_TR_NOOP("导入图件文件夹"), "mIconFolderOpen.svg", false},
    {"importFiles", "ribbonImportFiles", "data.import.files", QT_TR_NOOP("导入文件"), "mActionFileOpen.svg", false},
    {"importFolder", "ribbonImportFolder", "data.import.folder", QT_TR_NOOP("导入工区文件夹"), "mIconFolderOpen.svg", true},
    {"importWells", "ribbonImportWells", "data.import.wells", QT_TR_NOOP("导入井数据"), "mIconPointLayer.svg", false},
    {"importWellLogs", "ribbonImportWellLogs", "data.import.wellLogs", QT_TR_NOOP("导入测井数据"), "mIconLineLayer.svg", false},
    {"importSeismic", "ribbonImportSeismic", "data.import.seismic", QT_TR_NOOP("导入地震数据"), "mIconRasterLayer.svg", false},
    {"importBoundary", "ribbonImportBoundary", "data.import.boundary", QT_TR_NOOP("导入边界数据"), "mIconPolygonLayer.svg", false}
  };
  QMenu *moreMenu = nullptr;
  for (const auto &entry : entries) {
    auto *button = data ? data->findChild<QAbstractButton *>(QLatin1String(entry.button)) : nullptr; if (!button) continue;
    auto *action = new QAction(PaleoIcons::qgisTheme(QLatin1String(entry.icon)), tr(entry.text), this); action->setObjectName(QLatin1String(entry.action));
    PaleoRibbon::mirror(registerProjectGateAction(action), button);
    commandBinder()->bindMirror(action, QLatin1String(entry.command));
    if (entry.large) {
      panel->addLargeAction(action);
    } else {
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
    panel->addLargeAction(moreAction, QToolButton::InstantPopup);
  }
}

void PaleoMainWindow::buildSourceSinkRibbonPanel(SARibbonCategory *cat)
{
  if (!cat) return;
  SARibbonPanel *ss = cat->addPanel(tr("源汇"));
  ss->setObjectName(QStringLiteral("ribbonPanel.compose.sourcesink"));
  const auto makeAct = [this](const QString &cmdId, const QString &text, const char *iconName, const char *objName) {
    auto *act = new QAction(PaleoIcons::qgisTheme(iconName), text, this);
    act->setObjectName(QString::fromLatin1(objName));
    routeCommand(act, cmdId);
    return registerProjectGateAction(act);
  };
  ss->addLargeAction(makeAct(QStringLiteral("compose.sourcesink.new"), tr("新建源汇系统"), "mActionNewMap.svg", "ribbonSourceSinkNew"));
  ss->addSmallAction(makeAct(QStringLiteral("compose.sourcesink.drawSource"), tr("绘制源"), "mActionCapturePoint.svg", "ribbonSourceSinkDrawSource"));
  ss->addSmallAction(makeAct(QStringLiteral("compose.sourcesink.drawSink"), tr("绘制汇"), "mActionCapturePolygon.svg", "ribbonSourceSinkDrawSink"));
  ss->addSmallAction(makeAct(QStringLiteral("compose.sourcesink.importFromSeismic"), tr("引入地震源点"), "mActionAddLayer.svg", "ribbonSourceSinkImportSeismic"));
  ss->addSmallAction(makeAct(QStringLiteral("compose.sourcesink.open"), tr("打开 / 编辑"), "mActionToggleEditing.svg", "ribbonSourceSinkOpen"));
  ss->addSmallAction(makeAct(QStringLiteral("compose.sourcesink.editAzimuth"), tr("编辑源方位"), "mActionPropertiesWidget.svg", "ribbonSourceSinkEditAzimuth"));
  ss->addSmallAction(makeAct(QStringLiteral("compose.sourcesink.saveVersion"), tr("保存版本"), "mActionFileSave.svg", "ribbonSourceSinkSaveVersion"));
  ss->addSmallAction(makeAct(QStringLiteral("compose.sourcesink.publish"), tr("发布成果"), "mActionSaveMapAsImage.svg", "ribbonSourceSinkPublish"));
  ss->addSmallAction(makeAct(QStringLiteral("compose.sourcesink.exportVector"), tr("导出矢量"), "mActionFileSaveAs.svg", "ribbonSourceSinkExportVector"));
}
