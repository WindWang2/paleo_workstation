// 层：视图
#include "workbenchcontexttoolbar.h"

#include "ui/host/activeviewtracker.h"
#include "ui/host/ipaleoview.h"
#include "ui/paleoicons.h"
#include "ui/paleotheme.h"

#include <QAction>
#include <QComboBox>
#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QIcon>
#include <QLineEdit>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QScrollArea>
#include <QStackedWidget>
#include <QToolButton>

#include <utility>

namespace paleo::chrome {
namespace {

constexpr int kToolbarHeight = 32;
constexpr int kToolBtnSize = 24;
constexpr int kIconPx = 16;

QToolButton *makeToolBtn(QAction *act, QWidget *parent, bool textBeside = false) {
  auto *b = new QToolButton(parent);
  b->setDefaultAction(act);
  b->setAutoRaise(true); b->ensurePolished(); b->setFocusPolicy(Qt::TabFocus);
  b->setIconSize(QSize(kIconPx, kIconPx));
  if (textBeside || act->icon().isNull()) {
    b->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    b->setFixedHeight(kToolBtnSize);
  } else {
    b->setToolButtonStyle(Qt::ToolButtonIconOnly);
    b->setFixedSize(kToolBtnSize, kToolBtnSize);
  }
  return b;
}

void clearLayoutWidgets(QHBoxLayout *lay) {
  if (!lay)
    return;
  while (QLayoutItem *it = lay->takeAt(0)) {
    delete it->widget();
    delete it;
  }
}

QString channelLabel(paleo::workspace::LinkageChannel ch) {
  switch (ch) {
  case paleo::workspace::LinkageChannel::A:
    return QCoreApplication::translate("WorkbenchContextToolbar", "联动 A");
  case paleo::workspace::LinkageChannel::B:
    return QCoreApplication::translate("WorkbenchContextToolbar", "联动 B");
  case paleo::workspace::LinkageChannel::C:
    return QCoreApplication::translate("WorkbenchContextToolbar", "联动 C");
  case paleo::workspace::LinkageChannel::None:
    return QCoreApplication::translate("WorkbenchContextToolbar", "独立");
  }
  return QCoreApplication::translate("WorkbenchContextToolbar", "独立");
}

// A primaryText、B successText、C warningText、独立 textMuted，随主题翻转。
QColor channelColor(paleo::workspace::LinkageChannel ch) {
  const auto &t = PaleoTheme::tokens();
  switch (ch) {
  case paleo::workspace::LinkageChannel::A:
    return t.primaryText;
  case paleo::workspace::LinkageChannel::B:
    return t.successText;
  case paleo::workspace::LinkageChannel::C:
    return t.warningText;
  case paleo::workspace::LinkageChannel::None:
    return t.textMuted;
  }
  return t.textMuted;
}

QIcon channelSwatchIcon(const QColor &color) {
  QPixmap pm(12, 12);
  pm.fill(Qt::transparent);
  QPainter painter(&pm);
  painter.setPen(Qt::NoPen);
  painter.setBrush(color);
  painter.drawRect(QRect(2, 2, 8, 8));
  return QIcon(pm);
}

QToolButton *addSourceSinkMenuButton(QHash<QString, QAction *> &ssById,
                                      QHBoxLayout *lay,
                                      QWidget *parent) {
  auto addGroup = [&](QMenu *menu, std::initializer_list<const char *> ids) {
    bool added = false;
    for (const char *id : ids)
      if (QAction *a = ssById.take(QLatin1String(id))) { menu->addAction(a); added = true; }
    return added;
  };
  if (ssById.isEmpty())
    return nullptr;
  auto *btn = new QToolButton(parent);
  btn->setObjectName(QStringLiteral("workbenchSourceSinkMenuBtn"));
  btn->setAutoRaise(true);
  btn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionCapturePoint.svg")));
  btn->setIconSize(QSize(kIconPx, kIconPx));
  btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  btn->setText(QCoreApplication::translate("WorkbenchContextToolbar", "源汇"));
  btn->setToolTip(QCoreApplication::translate("WorkbenchContextToolbar", "绘制源/汇、引入地震源点与管理当前层段源汇系统"));
  btn->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt));
  btn->setFixedHeight(kToolBtnSize);
  btn->setPopupMode(QToolButton::InstantPopup);
  auto *menu = new QMenu(btn);
  menu->setObjectName(QStringLiteral("workbenchSourceSinkMenu"));
  menu->setToolTipsVisible(true);
  const bool g1 = addGroup(menu, {"compose.sourcesink.drawSource", "compose.sourcesink.drawSink",
                                  "compose.sourcesink.editAzimuth"});
  if (g1) menu->addSeparator();
  const bool g2 = addGroup(menu, {"compose.sourcesink.importFromSeismic",
                                  "compose.sourcesink.importSinkFromFacies"});
  if (g2) menu->addSeparator();
  addGroup(menu, {"compose.sourcesink.new", "compose.sourcesink.open"});
  for (auto it = ssById.cbegin(); it != ssById.cend(); ++it)
    menu->addAction(it.value());
  ssById.clear();
  btn->setMenu(menu);
  lay->addWidget(btn);
  return btn;
}

QWidget *makeStageHost(const QString &objName, QWidget *parent) {
  auto *w = new QWidget(parent);
  w->setObjectName(objName);
  auto *l = new QHBoxLayout(w);
  l->setContentsMargins(0, 0, 0, 0);
  l->setSpacing(PaleoTheme::tokens().spacingXs);
  return w;
}

} // namespace

WorkbenchContextToolbar::WorkbenchContextToolbar(QWidget *parent)
    : ChromePanel(Surface::Surface, parent) {
  setObjectName(QStringLiteral("workbenchContextToolbar"));
  setBorderEdges(Qt::BottomEdge);
  setFixedHeight(kToolbarHeight);

  const auto &t = PaleoTheme::tokens();
  auto *h = new QHBoxLayout(this);
  h->setContentsMargins(t.spacingSm, 0, t.spacingSm, 0);
  h->setSpacing(t.spacingXs);

  m_leftScroll = new QScrollArea(this);
  m_leftScroll->setObjectName(QStringLiteral("workbenchContextScroll"));
  m_leftScroll->setFrameShape(QFrame::NoFrame);
  m_leftScroll->setWidgetResizable(false);
  m_leftScroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
  m_leftScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
  m_leftScroll->setSizeAdjustPolicy(QAbstractScrollArea::AdjustIgnored);
  m_leftScroll->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
  m_leftScroll->setFixedHeight(kToolbarHeight - 1);
  m_leftScroll->setAutoFillBackground(false);
  m_leftScroll->viewport()->setAutoFillBackground(false);

  m_leftHost = new QWidget(m_leftScroll);
  m_leftHost->setObjectName(QStringLiteral("workbenchContextLeftHost"));
  m_leftHost->setAutoFillBackground(false);
  auto *lh = new QHBoxLayout(m_leftHost);
  lh->setContentsMargins(0, 0, 0, 0);
  lh->setSpacing(t.spacingXs);

  m_spatialSlot = new QWidget(m_leftHost);
  m_spatialSlot->setObjectName(QStringLiteral("workbenchSpatialSlot"));
  m_spatialSlot->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
  m_spatialLay = new QHBoxLayout(m_spatialSlot);
  m_spatialLay->setContentsMargins(0, 0, 0, 0);
  m_spatialLay->setSpacing(t.spacingXs);
  lh->addWidget(m_spatialSlot);

  m_spatialDivider = new ChromeDivider(Qt::Vertical, m_leftHost);
  lh->addWidget(m_spatialDivider);

  m_mapToolsHost = new QWidget(m_leftHost);
  m_mapToolsHost->setObjectName(QStringLiteral("workbenchMapToolsHost"));
  m_mapToolsLay = new QHBoxLayout(m_mapToolsHost);
  m_mapToolsLay->setContentsMargins(0, 0, 0, 0);
  m_mapToolsLay->setSpacing(0);
  lh->addWidget(m_mapToolsHost);

  m_editToolsHost = new QWidget(m_leftHost);
  m_editToolsHost->setObjectName(QStringLiteral("workbenchEditToolsHost"));
  m_editToolsLay = new QHBoxLayout(m_editToolsHost);
  m_editToolsLay->setContentsMargins(0, 0, 0, 0);
  m_editToolsLay->setSpacing(0);
  m_editToolsHost->setVisible(false);
  lh->addWidget(m_editToolsHost);

  m_stratToolsHost = new QWidget(m_leftHost);
  m_stratToolsHost->setObjectName(QStringLiteral("workbenchStratToolsHost"));
  m_stratToolsLay = new QHBoxLayout(m_stratToolsHost);
  m_stratToolsLay->setContentsMargins(0, 0, 0, 0);
  m_stratToolsLay->setSpacing(t.spacingXs);
  m_stratToolsHost->setVisible(false);
  lh->addWidget(m_stratToolsHost);

  m_viewToolsStack = new QStackedWidget(m_leftHost);
  m_viewToolsStack->setObjectName(QStringLiteral("workbenchViewToolsStack"));
  m_viewToolsStack->setSizePolicy(QSizePolicy::Maximum, QSizePolicy::Fixed);
  m_viewToolsStack->setFixedHeight(kToolBtnSize);
  m_viewToolsStack->setVisible(false);
  lh->addWidget(m_viewToolsStack);

  m_pluginToolsHost = new QWidget(m_leftHost);
  m_pluginToolsHost->setObjectName(QStringLiteral("workbenchPluginToolsHost"));
  m_pluginToolsLay = new QHBoxLayout(m_pluginToolsHost);
  m_pluginToolsLay->setContentsMargins(0, 0, 0, 0);
  m_pluginToolsLay->setSpacing(t.spacingXs);
  m_pluginToolsHost->setVisible(false);
  lh->addWidget(m_pluginToolsHost);

  m_moreBtn = new QToolButton(m_leftHost);
  m_moreBtn->setObjectName(QStringLiteral("workbenchContextMoreButton"));
  m_moreBtn->setAutoRaise(true);
  m_moreBtn->setText(tr("更多"));
  m_moreBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionOptions.svg")));
  m_moreBtn->setIconSize(QSize(kIconPx, kIconPx));
  m_moreBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  m_moreBtn->setFixedHeight(kToolBtnSize);
  m_moreBtn->setPopupMode(QToolButton::InstantPopup);
  m_moreMenu = new QMenu(m_moreBtn);
  m_moreMenu->setToolTipsVisible(true);
  m_moreBtn->setMenu(m_moreMenu);
  m_moreBtn->setVisible(false);
  lh->addWidget(m_moreBtn);
  lh->addStretch(1);
  m_leftScroll->setWidget(m_leftHost);
  h->addWidget(m_leftScroll, 1);
  initWorkspaceControlsSlot(h);
  h->addWidget(new ChromeDivider(Qt::Vertical, this));

  m_editCapsule = new ChromeCapsule(this);
  m_editCapsule->setObjectName(QStringLiteral("workbenchEditCapsule"));
  m_editCapsule->setInteractive(true);
  connect(m_editCapsule, &ChromeCapsule::clicked, this, [this] {
    if (!m_readOnly)
      emit editModeToggleRequested();
  });
  h->addWidget(m_editCapsule);

  m_channelBtn = new QToolButton(this);
  m_channelBtn->setObjectName(QStringLiteral("workbenchChannelButton"));
  m_channelBtn->setAutoRaise(true);
  m_channelBtn->setFixedHeight(kToolBtnSize);
  m_channelBtn->setFont(PaleoTheme::bodyFont(t.labelPt));
  m_channelBtn->setPopupMode(QToolButton::InstantPopup);
  m_channelMenu = new QMenu(m_channelBtn);
  const paleo::workspace::LinkageChannel channels[] = {
      paleo::workspace::LinkageChannel::A,
      paleo::workspace::LinkageChannel::B,
      paleo::workspace::LinkageChannel::C,
      paleo::workspace::LinkageChannel::None,
  };
  for (auto ch : channels) {
    QAction *a = m_channelMenu->addAction(channelLabel(ch));
    a->setData(static_cast<int>(ch));
    connect(a, &QAction::triggered, this, [this, ch] {
      setLinkageChannel(ch);
      emit linkageChannelSelected(ch);
    });
  }
  m_channelBtn->setMenu(m_channelMenu);
  m_channelBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  m_channelBtn->setIconSize(QSize(12, 12));
  h->addWidget(m_channelBtn);

  m_outputBtn = new QToolButton(this);
  m_outputBtn->setObjectName(QStringLiteral("workbenchOutputButton"));
  m_outputBtn->setAutoRaise(true); m_outputBtn->ensurePolished(); m_outputBtn->setFocusPolicy(Qt::TabFocus);
  m_outputBtn->setText(tr("输出"));
  m_outputBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionSharingExport.svg")));
  m_outputBtn->setIconSize(QSize(kIconPx, kIconPx));
  m_outputBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  m_outputBtn->setAccessibleName(tr("输出与验证菜单"));
  m_outputBtn->setFixedHeight(kToolBtnSize);
  m_outputBtn->setFont(PaleoTheme::bodyFont(t.labelPt));
  m_outputBtn->setPopupMode(QToolButton::InstantPopup);
  m_outputMenu = new QMenu(m_outputBtn);
  m_outputMenu->setObjectName(QStringLiteral("workbenchOutputMenu"));
  m_outputMenu->setToolTipsVisible(true);
  connect(m_outputMenu, &QMenu::aboutToShow, this, [this] { syncCommandStates(m_bridge); });
  m_outputBtn->setMenu(m_outputMenu);
  h->addWidget(m_outputBtn);

  setLinkageChannel(m_channel);
  syncEditCapsule();
}

void WorkbenchContextToolbar::rebuildCommands(const WorkbenchCommandBridge &bridge) {
  m_bridge = bridge;
  clearLayoutWidgets(m_mapToolsLay);
  clearLayoutWidgets(m_editToolsLay);
  clearLayoutWidgets(m_stratToolsLay);
  for (QAction *act : std::as_const(m_actions)) {
    if (!act)
      continue;
    QObject *p = act->parent();
    if (p == m_mapToolsHost || p == m_editToolsHost || p == m_stratToolsHost || p == this)
      delete act;
  }
  m_actions.clear();
  m_editOnlyActions.clear();
  m_moreMenu->clear();

  const auto items = paleo::command::CommandPlacementRegistry::forShellSurface(
      paleo::command::ShellContextToolbar);
  QHash<QString, bool> consumed;
  buildModuleStageGroups(items, bridge, consumed);
  buildSpatialToolGroup(items, bridge, consumed);
  buildStratigraphyToolGroup(items, bridge, consumed);

  for (const auto &cp : items) {
    if (consumed.value(cp.commandId))
      continue;
    QAction *act = makeCommandAction(cp, bridge, m_moreMenu);
    m_moreMenu->addAction(act);
    m_actions.append(act);
    if (cp.editModeOnly)
      m_editOnlyActions.append(act);
  }
  m_moreBtn->setVisible(!m_moreMenu->isEmpty());
  buildOutputMenu(bridge);
  applyDefaultMenuIcons();
  setViewContext(m_moduleId, m_viewTypeId, m_showSpatial);
  applyEditState();
}

void WorkbenchContextToolbar::buildSpatialToolGroup(
    const QVector<paleo::command::CommandPlacement> &items,
    const WorkbenchCommandBridge &bridge,
    QHash<QString, bool> &consumed) {
  QList<QAction *> navActs, constraintActs, historyActs;
  QAction *selectAct = nullptr, *attrAct = nullptr, *drawSecAct = nullptr, *editAct = nullptr, *maxAct = nullptr;
  QHash<QString, QAction *> editById, sourceSinkById;

  for (const auto &cp : items) {
    const QString &grp = cp.shellGroup;
    if (grp == QLatin1String("map.nav")) {
      QAction *act = makeCommandAction(cp, bridge, m_mapToolsHost);
      navActs.append(act); m_actions.append(act); consumed.insert(cp.commandId, true);
    } else if (cp.commandId.startsWith(QLatin1String("compose.sourcesink."))) {
      QAction *act = makeCommandAction(cp, bridge, m_mapToolsHost);
      sourceSinkById.insert(cp.commandId, act);
      m_actions.append(act); consumed.insert(cp.commandId, true);
    } else if (cp.commandId == QLatin1String("edit.select") ||
               cp.commandId == QLatin1String("edit.mode") ||
               cp.commandId == QLatin1String("map.drawSeismicSection") ||
               cp.commandId == QLatin1String("view.attributeTable") ||
               cp.commandId == QLatin1String("data.preview.maximize")) {
      QAction *act = makeCommandAction(cp, bridge, m_mapToolsHost);
      if (cp.commandId == QLatin1String("edit.select")) selectAct = act;
      else if (cp.commandId == QLatin1String("view.attributeTable")) attrAct = act;
      else if (cp.commandId == QLatin1String("map.drawSeismicSection")) drawSecAct = act;
      else if (cp.commandId == QLatin1String("edit.mode")) editAct = act;
      else maxAct = act;
      m_actions.append(act); consumed.insert(cp.commandId, true);
    } else if (grp == QLatin1String("task.constraint") || grp == QLatin1String("constraint.more")) {
      QAction *act = makeCommandAction(cp, bridge, m_mapToolsHost);
      constraintActs.append(act); m_actions.append(act); consumed.insert(cp.commandId, true);
    } else if (grp == QLatin1String("map.edit.history")) {
      QAction *act = makeCommandAction(cp, bridge, m_mapToolsHost);
      historyActs.append(act); m_actions.append(act); consumed.insert(cp.commandId, true);
    } else if (cp.editModeOnly) {
      QAction *act = makeCommandAction(cp, bridge, m_editToolsHost);
      m_actions.append(act); m_editOnlyActions.append(act);
      editById.insert(cp.commandId, act); consumed.insert(cp.commandId, true);
    }
  }

  for (QAction *a : navActs) m_mapToolsLay->addWidget(makeToolBtn(a, m_mapToolsHost));
  if (selectAct) m_mapToolsLay->addWidget(makeToolBtn(selectAct, m_mapToolsHost));
  if (attrAct) { m_attrTableBtn = makeToolBtn(attrAct, m_mapToolsHost); m_mapToolsLay->addWidget(m_attrTableBtn); }
  if (drawSecAct || editAct) {
    m_mapActionDivider = new ChromeDivider(Qt::Vertical, m_mapToolsHost);
    m_mapToolsLay->addSpacing(PaleoTheme::tokens().spacingXs);
    m_mapToolsLay->addWidget(m_mapActionDivider);
    m_mapToolsLay->addSpacing(PaleoTheme::tokens().spacingXs);
  }
  if (m_dataStageHost) m_mapToolsLay->addWidget(m_dataStageHost);
  if (m_predictStageHost) m_mapToolsLay->addWidget(m_predictStageHost);
  if (m_seismicStageHost) m_mapToolsLay->addWidget(m_seismicStageHost);
  if (drawSecAct) {
    m_seismicSectionBtn = makeToolBtn(drawSecAct, m_mapToolsHost, true);
    m_seismicSectionBtn->setObjectName(QStringLiteral("workbenchDrawSectionBtn"));
    m_seismicSectionBtn->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt));
    m_seismicSectionBtn->setCheckable(true);
    m_mapToolsLay->addWidget(m_seismicSectionBtn);
  }
  m_sourceSinkMenuBtn = addSourceSinkMenuButton(sourceSinkById, m_mapToolsLay, m_mapToolsHost);
  if (editAct) {
    m_editModeBtn = makeToolBtn(editAct, m_mapToolsHost, true);
    m_editModeBtn->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt));
    m_mapToolsLay->addWidget(m_editModeBtn);
  }
  m_mapMenuDivider = new ChromeDivider(Qt::Vertical, m_mapToolsHost);
  m_mapToolsLay->addSpacing(PaleoTheme::tokens().spacingXs);
  m_mapToolsLay->addWidget(m_mapMenuDivider);
  m_mapToolsLay->addSpacing(PaleoTheme::tokens().spacingXs);
  if (m_composeChainMenuBtn) m_mapToolsLay->addWidget(m_composeChainMenuBtn);
  if (m_referenceMenuBtn) m_mapToolsLay->addWidget(m_referenceMenuBtn);
  m_constraintMenuBtn = addCompactMenuButton(tr("约束"), QStringLiteral("workbenchConstraintMenuBtn"),
                                             constraintActs, m_mapToolsLay, m_mapToolsHost);
  if (!historyActs.isEmpty())
    m_historyMenuBtn = addCompactMenuButton(tr("历史"), QStringLiteral("workbenchHistoryMenuBtn"),
                                            historyActs, m_mapToolsLay, m_mapToolsHost);
  if (maxAct) { m_dataMaximizeBtn = makeToolBtn(maxAct, m_mapToolsHost); m_mapToolsLay->addWidget(m_dataMaximizeBtn); }

  auto takeActs = [&editById](std::initializer_list<const char *> ids) {
    QList<QAction *> out;
    for (const char *id : ids)
      if (QAction *a = editById.take(QLatin1String(id)))
        out.append(a);
    return out;
  };
  auto takeOne = [&editById](const char *id) -> QAction * {
    return editById.take(QLatin1String(id));
  };

  if (QAction *saveAct = takeOne("edit.save"))
    m_editToolsLay->addWidget(makeToolBtn(saveAct, m_editToolsHost));
  if (QAction *cancelAct = takeOne("edit.cancel"))
    m_editToolsLay->addWidget(makeToolBtn(cancelAct, m_editToolsHost));

  // 添加▾ (点/线/面 + 绘制方式▾ + 形状▾ + 绘制后填写属性)
  const QList<QAction *> addBase = takeActs({"edit.addFeature", "edit.addPoint", "edit.addLine", "edit.addPolygon"});
  const QList<QAction *> techActs = takeActs({"edit.capture.straight", "edit.capture.circular",
                                              "edit.capture.streaming", "edit.capture.bezier",
                                              "edit.capture.nurbs"});
  QAction *shapeAct = takeOne("edit.capture.shape");
  QAction *openFormAct = takeOne("edit.addOpenForm");
  if (!addBase.isEmpty() || !techActs.isEmpty() || shapeAct || openFormAct) {
    auto *btn = new QToolButton(m_editToolsHost);
    btn->setObjectName(QStringLiteral("workbenchAddFeatureMenuBtn"));
    btn->setAutoRaise(true);
    btn->setText(tr("添加"));
    btn->setToolTip(tr("添加要素与绘制方式"));
    btn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionAdd.svg")));
    btn->setIconSize(QSize(kIconPx, kIconPx));
    btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    btn->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt));
    btn->setFixedHeight(kToolBtnSize);
    btn->setPopupMode(QToolButton::InstantPopup);
    auto *menu = new QMenu(btn);
    menu->setToolTipsVisible(true);
    for (QAction *a : addBase)
      menu->addAction(a);
    if (!techActs.isEmpty() || shapeAct) {
      menu->addSeparator();
      auto *techMenu = menu->addMenu(tr("绘制方式"));
      techMenu->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionDigitizeWithSegment.svg")));
      techMenu->setToolTipsVisible(true);
      for (QAction *a : techActs)
        techMenu->addAction(a);
      QMenu *shapeSub = (bridge.submenuFor ? bridge.submenuFor(QStringLiteral("edit.capture.shape")) : nullptr);
      if (shapeSub) {
        shapeSub->setTitle(tr("形状"));
        shapeSub->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionDigitizeShape.svg")));
        techMenu->addMenu(shapeSub);
      } else if (shapeAct) {
        techMenu->addAction(shapeAct);
      }
    }
    if (openFormAct) {
      menu->addSeparator();
      menu->addAction(openFormAct);
    }
    btn->setMenu(menu);
    m_editToolsLay->addWidget(btn);
  }

  // 节点▾ / 移动▾ / 删除▾ / 分割▾ / 合并▾ / 几何▾ / 剪贴板▾ / CAD / 相面▾ / 源汇▾
  auto addGroup = [this](const QString &title, const QString &objName,
                         const QList<QAction *> &acts, const QList<QAction *> &extra = {}) {
    if (acts.isEmpty() && extra.isEmpty())
      return;
    QToolButton *b = addCompactMenuButton(title, objName, acts, m_editToolsLay, m_editToolsHost);
    if (b && b->menu() && !extra.isEmpty()) {
      if (!acts.isEmpty())
        b->menu()->addSeparator();
      for (QAction *a : extra)
        b->menu()->addAction(a);
    } else if (!b && !extra.isEmpty()) {
      addCompactMenuButton(title, objName, extra, m_editToolsLay, m_editToolsHost);
    }
  };

  addGroup(tr("节点"), QStringLiteral("workbenchVertexMenuBtn"),
           takeActs({"edit.vertex", "edit.vertexAllLayers"}),
           takeActs({"edit.vertexEditor"}));
  addGroup(tr("移动"), QStringLiteral("workbenchMoveMenuBtn"),
           takeActs({"edit.move", "edit.copyMove"}));
  addGroup(tr("删除"), QStringLiteral("workbenchDeleteMenuBtn"),
           takeActs({"edit.deleteFeatures", "edit.deleteSelection"}));
  addGroup(tr("分割"), QStringLiteral("workbenchSplitMenuBtn"),
           takeActs({"edit.splitFeature", "edit.splitParts"}));
  addGroup(tr("合并"), QStringLiteral("workbenchMergeMenuBtn"),
           takeActs({"edit.mergeFeatures", "edit.mergeAttributes"}));
  addGroup(tr("几何"), QStringLiteral("workbenchGeometryMenuBtn"),
           takeActs({"edit.rotate", "edit.scale", "edit.simplify", "edit.reshape",
                     "edit.offsetCurve", "edit.reverseLine", "edit.trimExtend"}),
           takeActs({"edit.addRing", "edit.fillRing", "edit.deleteRing",
                     "edit.addPart", "edit.deletePart"}));
  addGroup(tr("剪贴板"), QStringLiteral("workbenchClipboardMenuBtn"),
           takeActs({"edit.cut", "edit.copy", "edit.paste"}));
  if (QAction *cadAct = takeOne("edit.cad")) {
    auto *cadBtn = makeToolBtn(cadAct, m_editToolsHost);
    cadBtn->setObjectName(QStringLiteral("workbenchCadBtn"));
    m_editToolsLay->addWidget(cadBtn);
  }
  addGroup(tr("相面"), QStringLiteral("workbenchFaciesMenuBtn"),
           takeActs({"edit.faciesOperations", "edit.facies.split",
                     "edit.facies.paint", "edit.facies.merge"}),
           takeActs({"edit.topological", "edit.crossLayerTopo"}));

  for (auto it = editById.cbegin(); it != editById.cend(); ++it)
    m_editToolsLay->addWidget(makeToolBtn(it.value(), m_editToolsHost));
}

void WorkbenchContextToolbar::buildModuleStageGroups(
    const QVector<paleo::command::CommandPlacement> &items,
    const WorkbenchCommandBridge &bridge,
    QHash<QString, bool> &consumed) {
  QHash<QString, QAction *> byId;
  for (const auto &cp : items) {
    static const QSet<QString> kStageIds = {
        QStringLiteral("data.graph.open"), QStringLiteral("view.open.data"),
        QStringLiteral("view.open.wellPrediction"), QStringLiteral("view.open.singleFactor"),
        QStringLiteral("singlefactor.acquire"), QStringLiteral("singlefactor.oneclick"),
        QStringLiteral("constraint.idw"), QStringLiteral("singlefactor.contours"),
        QStringLiteral("view.seismic3d"), QStringLiteral("view.seismic2d"),
        QStringLiteral("view.seismicSectionObjects"), QStringLiteral("view.open.seismicFacies"),
        QStringLiteral("compose.newMap"), QStringLiteral("compose.editPaleomap"),
        QStringLiteral("compose.thicknessChain"), QStringLiteral("compose.fuse"),
        QStringLiteral("compose.polygonize"), QStringLiteral("compose.editBasis"),
        QStringLiteral("compose.overlayLayer"), QStringLiteral("compose.references"),
        QStringLiteral("compose.splitMap2D"), QStringLiteral("compose.splitReferenceView")};
    if (kStageIds.contains(cp.commandId)) {
      QAction *a = makeCommandAction(cp, bridge, m_mapToolsHost);
      byId.insert(cp.commandId, a); m_actions.append(a); consumed.insert(cp.commandId, true);
    }
  }
  auto addTxt = [&](QWidget *host, const char *id) {
    if (QAction *a = byId.take(QLatin1String(id))) {
      auto *b = makeToolBtn(a, host, true);
      b->setFont(PaleoTheme::bodyFont(PaleoTheme::tokens().labelPt));
      qobject_cast<QHBoxLayout *>(host->layout())->addWidget(b);
    }
  };
  auto takeList = [&](std::initializer_list<const char *> ids) {
    QList<QAction *> out;
    for (const char *id : ids) if (QAction *a = byId.take(QLatin1String(id))) out.append(a);
    return out;
  };
  m_dataStageHost = makeStageHost(QStringLiteral("workbenchDataStageTools"), m_mapToolsHost);
  addTxt(m_dataStageHost, "data.graph.open");
  addTxt(m_dataStageHost, "view.open.data");

  m_predictStageHost = makeStageHost(QStringLiteral("workbenchPredictStageTools"), m_mapToolsHost);
  addTxt(m_predictStageHost, "view.open.wellPrediction");
  addCompactMenuButton(tr("单因素"), QStringLiteral("workbenchSingleFactorMenuBtn"),
                       takeList({"singlefactor.acquire", "singlefactor.oneclick", "constraint.idw",
                                 "singlefactor.contours", "view.open.singleFactor"}),
                       qobject_cast<QHBoxLayout *>(m_predictStageHost->layout()), m_predictStageHost);

  m_seismicStageHost = makeStageHost(QStringLiteral("workbenchSeismicStageTools"), m_mapToolsHost);
  for (const char *id : {"view.seismic3d", "view.seismic2d", "view.seismicSectionObjects", "view.open.seismicFacies"})
    addTxt(m_seismicStageHost, id);

  m_composeChainMenuBtn = addCompactMenuButton(
      tr("编图链"), QStringLiteral("workbenchComposeChainMenuBtn"),
      takeList({"compose.newMap", "compose.editPaleomap", "compose.thicknessChain",
                "compose.fuse", "compose.polygonize", "compose.editBasis"}),
      m_mapToolsLay, m_mapToolsHost);
  if (m_composeChainMenuBtn) m_mapToolsLay->removeWidget(m_composeChainMenuBtn);

  QList<QAction *> refOverlay = takeList({"compose.overlayLayer"});
  QList<QAction *> refViews = takeList({"compose.references", "compose.splitMap2D",
                                        "compose.splitReferenceView"});
  if (!refOverlay.isEmpty() || !refViews.isEmpty()) {
    auto *btn = addCompactMenuButton(tr("参考 / 同屏"), QStringLiteral("workbenchReferenceMenuBtn"),
                                     refOverlay, m_mapToolsLay, m_mapToolsHost);
    if (btn && btn->menu()) {
      btn->menu()->setObjectName(QStringLiteral("workbenchReferenceMenu"));
      btn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionShowAllLayers.svg")));
      btn->setIconSize(QSize(kIconPx, kIconPx));
      btn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
      btn->setToolTip(tr("叠加平面参考图层、打开参考证据或同屏分屏对照其他视图"));
      if (!refOverlay.isEmpty() && !refViews.isEmpty()) btn->menu()->addSeparator();
      for (QAction *a : refViews) btn->menu()->addAction(a);
    }
    m_referenceMenuBtn = btn;
    if (m_referenceMenuBtn) m_mapToolsLay->removeWidget(m_referenceMenuBtn);
  }
}

void WorkbenchContextToolbar::buildStratigraphyToolGroup(
    const QVector<paleo::command::CommandPlacement> &items,
    const WorkbenchCommandBridge &bridge,
    QHash<QString, bool> &consumed) {
  QList<QAction *> flowActs;
  QList<QAction *> editActs;
  QList<QAction *> viewActs;
  for (const auto &cp : items) {
    if (cp.shellGroup == QLatin1String("strat.flow") ||
        cp.commandId == QLatin1String("view.wellSection")) {
      QAction *act = makeCommandAction(cp, bridge, m_stratToolsHost);
      flowActs.append(act);
      m_actions.append(act);
      consumed.insert(cp.commandId, true);
    } else if (cp.shellGroup == QLatin1String("strat.edit")) {
      QAction *act = makeCommandAction(cp, bridge, m_stratToolsHost);
      editActs.append(act);
      m_actions.append(act);
      consumed.insert(cp.commandId, true);
    } else if (cp.shellGroup == QLatin1String("strat.view")) {
      QAction *act = makeCommandAction(cp, bridge, m_stratToolsHost);
      viewActs.append(act);
      m_actions.append(act);
      consumed.insert(cp.commandId, true);
    }
  }
  for (QAction *a : flowActs)
    m_stratToolsLay->addWidget(makeToolBtn(a, m_stratToolsHost, true));
  addCompactMenuButton(tr("改接"), QStringLiteral("workbenchStratEditBtn"),
                       editActs, m_stratToolsLay, m_stratToolsHost);
  addCompactMenuButton(tr("工具"), QStringLiteral("workbenchStratViewBtn"),
                       viewActs, m_stratToolsLay, m_stratToolsHost);
}

void WorkbenchContextToolbar::buildOutputMenu(const WorkbenchCommandBridge &bridge) {
  m_outputMenu->clear();
  const auto items = paleo::command::CommandPlacementRegistry::forShellSurface(
      paleo::command::ShellOutputMenu);
  QString lastGroup;
  for (const auto &cp : items) {
    if (!lastGroup.isEmpty() && cp.shellGroup != lastGroup)
      m_outputMenu->addSeparator();
    lastGroup = cp.shellGroup;
    QAction *act = makeCommandAction(cp, bridge, m_outputMenu);
    m_outputMenu->addAction(act);
    m_actions.append(act);
  }
}

void WorkbenchContextToolbar::syncCommandStates(const WorkbenchCommandBridge &bridge) {
  m_bridge = bridge;
  for (QAction *act : m_actions)
    syncCommandActionState(act, bridge);
  syncEditCapsule();
}

void WorkbenchContextToolbar::setStratigraphicWidget(QWidget *widget) {
  if (m_stratWidget == widget)
    return;
  if (m_stratWidget) {
    m_spatialLay->removeWidget(m_stratWidget);
    m_stratWidget->hide();
  }
  m_stratWidget = widget;
  if (m_stratWidget) {
    m_stratWidget->setParent(m_spatialSlot);
      if (auto *sl = m_stratWidget->layout()) {
        sl->setContentsMargins(0, 0, 0, 0);
        sl->setSpacing(PaleoTheme::tokens().spacingXs);
      }
    for (auto *cb : m_stratWidget->findChildren<QComboBox *>()) {
      const QString obj = cb->objectName();
      const bool isScheme = obj == QLatin1String("subIntervalSchemeCombo");
      const bool isRev = obj == QLatin1String("subIntervalRevisionCombo");
      cb->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
      cb->setMinimumContentsLength(isScheme ? 8 : (isRev ? 6 : 4));
      cb->setMaximumWidth(isScheme ? 216 : (isRev ? 172 : 124));
      if (auto *le = cb->lineEdit())
        le->setCursorPosition(0);
      if (cb->focusPolicy() == Qt::StrongFocus || cb->focusPolicy() == Qt::WheelFocus)
        cb->setFocusPolicy(Qt::ClickFocus);
    }
    m_spatialLay->addWidget(m_stratWidget);
    m_stratWidget->setVisible(m_showSpatial);
  }
  m_spatialSlot->setVisible(m_showSpatial && m_stratWidget != nullptr);
  m_spatialDivider->setVisible(m_spatialSlot->isVisible());
  syncLeftHostSize();
}

void WorkbenchContextToolbar::setActiveViewTools(const QString &viewTypeId,
                                                 paleo::workspace::IPaleoView *activeView) {
  if (!m_viewToolsStack)
    return;
  QWidget *toolWidget = nullptr;
  if (activeView) {
    const QString instanceId = activeView->viewInstanceId();
    toolWidget = m_cachedViewTools.value(instanceId).data();
    if (!toolWidget && !instanceId.isEmpty()) {
      toolWidget = activeView->createContextToolWidget(m_viewToolsStack);
      if (toolWidget) {
        m_viewToolsStack->addWidget(toolWidget);
        m_cachedViewTools.insert(instanceId, toolWidget);
        if (auto *viewObj = dynamic_cast<QObject *>(activeView)) {
          connect(viewObj, &QObject::destroyed, this,
                  [this, instanceId] { clearCachedViewTools(instanceId); });
        }
      }
    }
  }
  if (toolWidget) {
    m_viewToolsStack->setCurrentWidget(toolWidget);
    m_viewToolsStack->setVisible(true);
  } else {
    m_viewToolsStack->setVisible(false);
  }
  m_viewTypeId = viewTypeId;
  const bool isMapView = viewTypeId.isEmpty() ||
                         viewTypeId == QLatin1String(paleo::workspace::ViewTypeIds::kMap2D);
  const bool isStrat = m_moduleId == QLatin1String("correlation") ||
                       viewTypeId == QLatin1String(paleo::workspace::ViewTypeIds::kStratigraphyCorr);
  if (m_mapToolsHost)
    m_mapToolsHost->setVisible(isMapView && !isStrat);
  if (m_stratToolsHost)
    m_stratToolsHost->setVisible(isStrat);
  if (m_editToolsHost)
    m_editToolsHost->setVisible(isMapView && !isStrat && m_editing && !m_readOnly);
  syncMapAuxButtonsVisibility();
  syncLeftHostSize();
}

void WorkbenchContextToolbar::clearCachedViewTools(const QString &viewInstanceId) {
  const auto it = m_cachedViewTools.find(viewInstanceId);
  if (it == m_cachedViewTools.end())
    return;
  QWidget *w = it.value().data();
  m_cachedViewTools.erase(it);
  if (w && m_viewToolsStack) {
    m_viewToolsStack->removeWidget(w);
    w->hide(); w->setParent(nullptr); w->deleteLater();
  }
  if (m_viewToolsStack && m_viewToolsStack->count() == 0)
    m_viewToolsStack->setVisible(false);
  syncLeftHostSize();
}

paleo::workspace::ActiveViewTracker *WorkbenchContextToolbar::activeViewTracker() const {
  return m_activeViewTracker.data();
}

void WorkbenchContextToolbar::bindActiveViewTracker(paleo::workspace::ActiveViewTracker *tracker) {
  if (m_activeViewTracker == tracker) return;
  QObject::disconnect(m_trackerActiveConn);
  QObject::disconnect(m_trackerUnregConn);
  m_activeViewTracker = tracker;
  if (!m_activeViewTracker) { m_viewSessionActive = m_viewEditing = m_viewReadOnly = false; applyEditState(); return; }
  m_trackerActiveConn = connect(
      m_activeViewTracker, &paleo::workspace::ActiveViewTracker::activeViewChanged, this,
      [this](const QString &id, paleo::workspace::IPaleoView *v, const QString &) { syncFromTrackedView(id, v); });
  m_trackerUnregConn = connect(
      m_activeViewTracker, &paleo::workspace::ActiveViewTracker::viewUnregistered, this,
      [this](const QString &id) { clearCachedViewTools(id); });
  if (!m_activeViewTracker->activeViewId().isEmpty())
    syncFromTrackedView(m_activeViewTracker->activeViewId(), m_activeViewTracker->activeView());
  else { m_viewSessionActive = m_viewEditing = m_viewReadOnly = false; applyEditState(); }
}

void WorkbenchContextToolbar::syncFromTrackedView(const QString &viewId, paleo::workspace::IPaleoView *activeView) {
  m_activeViewId = viewId;
  if (!activeView) {
    // 无活跃视图或传统 QWidget 面板：隐藏上一个视图的工具、通道与空间槽。
    setActiveViewTools(QString(), nullptr);
    setLinkageChannel(paleo::workspace::LinkageChannel::None);
    setViewContext(m_moduleId, QString(), false);
    m_viewSessionActive = false; m_viewEditing = false; m_viewReadOnly = false;
    applyEditState();
    return;
  }
  const QString vt = activeView->viewTypeId();
  namespace VT = paleo::workspace::ViewTypeIds;
  const bool showSpatial = vt != QLatin1String(VT::kStratigraphyCorr) && vt != QLatin1String(VT::kDashboard) &&
                           vt != QLatin1String(VT::kDataGraph) && vt != QLatin1String(VT::kCrossplot) &&
                           vt != QLatin1String(VT::kTable) && vt != QLatin1String(VT::kOffice) &&
                           vt != QLatin1String(VT::kImageGeoref);
  setLinkageChannel(activeView->linkageChannel());
  setViewContext(m_moduleId, vt, showSpatial);
  setActiveViewTools(vt, activeView);
  // 工具按 viewInstanceId() 缓存；以注册 id 建别名，注销时按注册 id 也能清掉该控件。
  QWidget *tool = m_cachedViewTools.value(activeView->viewInstanceId()).data();
  if (tool && !viewId.isEmpty() && !m_cachedViewTools.contains(viewId)) {
    m_cachedViewTools.insert(viewId, tool);
    connect(tool, &QObject::destroyed, this, [this, viewId] { m_cachedViewTools.remove(viewId); });
  }
  const auto *s = activeView->editSession();
  m_viewSessionActive = s != nullptr; m_viewEditing = s && s->editState() == paleo::workspace::ViewEditState::Editing;
  m_viewReadOnly = s && s->editState() == paleo::workspace::ViewEditState::ReadOnly;
  applyEditState();
}

bool WorkbenchContextToolbar::isViewToolsVisible() const {
  return m_viewToolsStack && !m_viewToolsStack->isHidden();
}

void WorkbenchContextToolbar::setViewContext(const QString &moduleId,
                                             const QString &viewTypeId,
                                             bool showSpatial) {
  m_moduleId = moduleId;
  m_viewTypeId = viewTypeId;
  const bool isMapView = viewTypeId.isEmpty() ||
                         viewTypeId == QLatin1String(paleo::workspace::ViewTypeIds::kMap2D);
  const bool isStrat = moduleId == QLatin1String("correlation") ||
                       viewTypeId == QLatin1String(paleo::workspace::ViewTypeIds::kStratigraphyCorr);
  m_showSpatial = showSpatial && !isStrat;
  if (m_spatialSlot)
    m_spatialSlot->setVisible(m_showSpatial && m_stratWidget != nullptr && !(m_editing && !m_readOnly));
  if (m_spatialDivider)
    m_spatialDivider->setVisible(m_spatialSlot && m_spatialSlot->isVisible());
  if (m_mapToolsHost)
    m_mapToolsHost->setVisible(isMapView && !isStrat);
  if (m_stratToolsHost)
    m_stratToolsHost->setVisible(isStrat);
  if (m_editToolsHost)
    m_editToolsHost->setVisible(isMapView && !isStrat && m_editing && !m_readOnly);
  syncMapAuxButtonsVisibility();
  syncLeftHostSize();
}

void WorkbenchContextToolbar::resizeEvent(QResizeEvent *event) {
  ChromePanel::resizeEvent(event);
  syncLeftHostSize();
}

void WorkbenchContextToolbar::changeEvent(QEvent *event) {
  ChromePanel::changeEvent(event);
  if (event && (event->type() == QEvent::ApplicationPaletteChange ||
                event->type() == QEvent::StyleChange)) {
    syncChannelChrome();
  }
}

void WorkbenchContextToolbar::syncLeftHostSize() {
  if (!m_leftScroll || !m_leftHost)
    return;
  for (QHBoxLayout *sub : {m_spatialLay, m_mapToolsLay, m_editToolsLay, m_stratToolsLay}) {
    if (sub) {
      sub->invalidate();
      sub->activate();
    }
  }
  if (QLayout *outer = layout())
    outer->activate();
  if (QLayout *lay = m_leftHost->layout()) {
    lay->invalidate();
    lay->activate();
  }
  syncWorkspaceControlsCompact();
  syncEditButtonsCompact();
  const int hintW = m_leftHost->sizeHint().width(); const int vpW = m_leftScroll->viewport()->width();
  m_leftHost->resize(qMax(hintW, vpW), kToolbarHeight - 1);
  syncWorkspaceControlsDivider();
}

void WorkbenchContextToolbar::setEditState(bool editing, bool readOnly) {
  m_baseEditing = editing;
  m_projectReadOnly = readOnly;
  applyEditState();
}

void WorkbenchContextToolbar::applyEditState() {
  // 活动视图自带编辑会话时以会话状态为准，否则回落到外部（编辑工具条）状态；项目只读与会话只读分开保存。
  m_editing = m_viewSessionActive ? m_viewEditing : m_baseEditing;
  m_readOnly = m_projectReadOnly || (m_viewSessionActive && m_viewReadOnly);
  const bool isMapView = m_viewTypeId.isEmpty() ||
                         m_viewTypeId == QLatin1String(paleo::workspace::ViewTypeIds::kMap2D);
  const bool isStrat = m_moduleId == QLatin1String("correlation") ||
                       m_viewTypeId == QLatin1String(paleo::workspace::ViewTypeIds::kStratigraphyCorr);
  const bool showEdit = isMapView && !isStrat && m_editing && !m_readOnly;
  if (m_spatialSlot)
    m_spatialSlot->setVisible(m_showSpatial && m_stratWidget != nullptr && !(m_editing && !m_readOnly));
  if (m_spatialDivider)
    m_spatialDivider->setVisible(m_spatialSlot && m_spatialSlot->isVisible());
  if (m_editToolsHost)
    m_editToolsHost->setVisible(showEdit);
  syncMapAuxButtonsVisibility();
  syncEditCapsule();
  syncLeftHostSize();
}

void WorkbenchContextToolbar::setLinkageChannel(paleo::workspace::LinkageChannel channel) {
  m_channel = channel;
  syncChannelChrome();
}

void WorkbenchContextToolbar::setLinkagePeerLabels(const QStringList &peerLabels) {
  if (m_linkagePeerLabels == peerLabels) return;
  m_linkagePeerLabels = peerLabels;
  syncChannelChrome();
}

void WorkbenchContextToolbar::syncChannelChrome() {
  if (m_channelMenu) {
    for (QAction *act : m_channelMenu->actions()) {
      if (act->property("paleo.linkagePeerItem").toBool()) {
        m_channelMenu->removeAction(act);
        delete act;
        continue;
      }
      if (!act->isSeparator()) {
        const auto ch = static_cast<paleo::workspace::LinkageChannel>(act->data().toInt());
        act->setIcon(channelSwatchIcon(channelColor(ch)));
      }
    }
    if (m_channel != paleo::workspace::LinkageChannel::None) {
      auto *sep = m_channelMenu->addSeparator();
      sep->setProperty("paleo.linkagePeerItem", true);
      auto *hdr = m_channelMenu->addAction(
          m_linkagePeerLabels.isEmpty()
              ? tr("同频道在线视图：暂无")
              : tr("同频道在线视图 (%1)").arg(m_linkagePeerLabels.size()));
      hdr->setObjectName(QStringLiteral("linkagePeerHeader"));
      hdr->setEnabled(false);
      hdr->setProperty("paleo.linkagePeerItem", true);
      for (const QString &lbl : m_linkagePeerLabels) {
        auto *p = m_channelMenu->addAction(QStringLiteral("  · ") + lbl);
        p->setEnabled(false);
        p->setProperty("paleo.linkagePeerItem", true);
      }
    }
  }
  if (!m_channelBtn)
    return;
  m_channelBtn->setText(channelLabel(m_channel));
  m_channelBtn->setAccessibleName(channelLabel(m_channel));
  m_channelBtn->setIcon(channelSwatchIcon(channelColor(m_channel)));
  if (m_channel == paleo::workspace::LinkageChannel::None) {
    m_channelBtn->setToolTip(tr("当前视图独立运行，不与其他视图联动"));
  } else if (m_linkagePeerLabels.isEmpty()) {
    m_channelBtn->setToolTip(tr("%1 · 当前频道暂无其他联动视图").arg(channelLabel(m_channel)));
  } else {
    m_channelBtn->setToolTip(tr("%1 · 正在与 %2 个视图联动：\n%3")
                                 .arg(channelLabel(m_channel))
                                 .arg(m_linkagePeerLabels.size())
                                 .arg(m_linkagePeerLabels.join(QLatin1Char('\n'))));
  }
  QPalette pal = m_channelBtn->palette();
  const QColor color = channelColor(m_channel);
  pal.setColor(QPalette::ButtonText, color);
  pal.setColor(QPalette::WindowText, color);
  pal.setColor(QPalette::Text, color);
  m_channelBtn->setPalette(pal);
}

bool WorkbenchContextToolbar::isSpatialSlotVisible() const {
  return m_spatialSlot && !m_spatialSlot->isHidden();
}

bool WorkbenchContextToolbar::isEditToolsVisible() const {
  return m_editToolsHost && !m_editToolsHost->isHidden();
}

void WorkbenchContextToolbar::syncEditCapsule() {
  if (!m_editCapsule)
    return;
  const bool is3dView = m_viewTypeId == QLatin1String(paleo::workspace::ViewTypeIds::kSeismic3D);
  m_editCapsule->setVisible(!is3dView);
  if (is3dView) return;
  if (m_readOnly) {
    m_editCapsule->setText(tr("只读")); m_editCapsule->setKind(ChromeCapsule::Kind::Neutral);
    m_editCapsule->setInteractive(false);
    m_editCapsule->setToolTip(tr("工程只读，不能切换编辑状态"));
  } else {
    // 胶囊点击转发 edit.mode；不可用时退化为状态指示，避免「点了没反应」。
    const QAction *mode = m_editModeBtn ? m_editModeBtn->defaultAction() : nullptr;
    const bool canToggle = m_editing || (mode && mode->isEnabled());
    m_editCapsule->setText(m_editing ? tr("编辑中") : tr("浏览"));
    m_editCapsule->setKind(m_editing ? ChromeCapsule::Kind::Warning : ChromeCapsule::Kind::Neutral);
    m_editCapsule->setInteractive(canToggle);
    if (canToggle)
      m_editCapsule->setToolTip(m_editing ? tr("点击退出编辑模式") : tr("点击进入编辑模式"));
    else if (mode && !mode->toolTip().isEmpty())
      m_editCapsule->setToolTip(mode->toolTip());
    else
      m_editCapsule->setToolTip(tr("当前没有可编辑的图层"));
  }
}
WorkbenchContextToolbar::~WorkbenchContextToolbar() {
  for (const auto &w : std::as_const(m_cachedViewTools)) if (w) QObject::disconnect(w, nullptr, this, nullptr);
  QObject::disconnect(m_trackerActiveConn); QObject::disconnect(m_trackerUnregConn);
}
} // namespace paleo::chrome
