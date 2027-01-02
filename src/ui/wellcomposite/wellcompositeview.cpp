// 层：视图
#include "ui/wellcomposite/wellcompositeview.h"

#include "linkage/selectioncontext.h"
#include "linkage/timedepthbridge.h"
#include "linkage/viewlinkagehub.h"
#include <QScopedValueRollback>
#include "ui/paleotheme_tokens.h"
#include "ui/wellcomposite/editsession.h"
#include "ui/wellcomposite/trackops.h"
#include "ui/wellcomposite/trackregistry.h"
#include "ui/wellcomposite/wellcompositecanvas.h"
#include "ui/wellcomposite/wellcompositepanel.h"

#include <QComboBox>
#include <QCoreApplication>
#include <QHBoxLayout>
#include <QMenu>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>

#include <cmath>

namespace WellComposite {
namespace {

using namespace paleo::workspace;

class WellCompositeEditSessionAdapter final : public IViewEditSession {
public:
  explicit WellCompositeEditSessionAdapter(WellCompositePanel *panel, bool *readOnlyFlag)
      : m_panel(panel), m_readOnlyFlag(readOnlyFlag) {}

  ViewEditState editState() const override {
    if (m_readOnlyFlag && *m_readOnlyFlag) return ViewEditState::ReadOnly;
    if (m_panel && m_panel->hasUnsavedDerivedEdits()) return ViewEditState::Editing;
    return ViewEditState::Inspect;
  }
  bool isDirty() const override {
    return m_panel && m_panel->hasUnsavedDerivedEdits();
  }
  bool canUndo() const override {
    if (m_readOnlyFlag && *m_readOnlyFlag) return false;
    auto *session = m_panel ? m_panel->editSession() : nullptr;
    return session && session->stack() && session->stack()->canUndo();
  }
  bool canRedo() const override {
    if (m_readOnlyFlag && *m_readOnlyFlag) return false;
    auto *session = m_panel ? m_panel->editSession() : nullptr;
    return session && session->stack() && session->stack()->canRedo();
  }
  QString undoDescription() const override {
    auto *session = m_panel ? m_panel->editSession() : nullptr;
    return (session && session->stack()) ? session->stack()->undoText() : QString();
  }
  QString redoDescription() const override {
    auto *session = m_panel ? m_panel->editSession() : nullptr;
    return (session && session->stack()) ? session->stack()->redoText() : QString();
  }
  bool undo() override {
    if (!canUndo()) return false;
    m_panel->editSession()->stack()->undo();
    return true;
  }
  bool redo() override {
    if (!canRedo()) return false;
    m_panel->editSession()->stack()->redo();
    return true;
  }
  paleo::VoidResult save() override {
    if (!m_panel) {
      return paleo::VoidResult::error(QStringLiteral("well.view_disposed"),
                                      QCoreApplication::translate("WellCompositeView", "柱状图视图已销毁"));
    }
    if (m_readOnlyFlag && *m_readOnlyFlag) {
      return paleo::VoidResult::error(QStringLiteral("well.readonly"),
                                      QCoreApplication::translate("WellCompositeView", "当前工程为只读状态"));
    }
    if (!m_panel->hasUnsavedDerivedEdits()) return paleo::VoidResult::ok({});
    return m_panel->saveDerived()
               ? paleo::VoidResult::ok({})
               : paleo::VoidResult::error(QStringLiteral("well.save_failed"),
                                          QCoreApplication::translate("WellCompositeView", "派生井柱状图保存未完成"));
  }
  void discardChanges() override {
    if (auto *session = m_panel ? m_panel->editSession() : nullptr)
      session->markSaved();
  }
  void setReadOnly(bool readOnly) override {
    if (m_readOnlyFlag) *m_readOnlyFlag = readOnly;
    if (!m_panel) return;
    if (readOnly) m_panel->setEditMode(false);
    // F7-1：面板同拍持有只读态（拒绝 sidecar 写入/刷新控件），并转发给
    // EditSession（资产只读语义与旧路径一致）。
    m_panel->setReadOnly(
        readOnly,
        readOnly ? QCoreApplication::translate("WellCompositeView", "当前工程为只读状态")
                 : QString());
  }

private:
  QPointer<WellCompositePanel> m_panel;
  bool *m_readOnlyFlag = nullptr;
};

class WellCompositeViewFactory final : public IPaleoViewFactory {
public:
  explicit WellCompositeViewFactory(WellCompositeViewHooks hooks)
      : m_hooks(std::move(hooks)) {
    m_desc.viewTypeId = QString::fromLatin1(ViewTypeIds::kWellComposite);
    m_desc.displayName = QCoreApplication::translate("BuiltinViewFactories", "单井柱状图");
    m_desc.iconName = QStringLiteral("mIconPointLayer.svg");
    m_desc.capabilities = ViewCapability::Editable | ViewCapability::MultiInstance |
                          ViewCapability::SupportsCursorSync | ViewCapability::SupportsDepthTimeSync |
                          ViewCapability::SupportsSelectionSync | ViewCapability::SupportsUndoRedo |
                          ViewCapability::SupportsStratigraphicContext;
    const QString kAsset = QString::fromLatin1(DataItemKinds::kCatalogAsset);
    m_desc.bindings = {
        {QString::fromLatin1(DataItemKinds::kModelWell), {}, ViewBindingRole::Primary, 20},
        {kAsset, QStringLiteral("well_log"), ViewBindingRole::Primary, 20},
        {kAsset, QStringLiteral("well_stratification"), ViewBindingRole::Secondary, 8},
        {kAsset, QStringLiteral("time_depth"), ViewBindingRole::Secondary, 8},
    };
  }

  const ViewTypeDescriptor &descriptor() const override { return m_desc; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request,
                                         QWidget *parent) override {
    const QString instanceId =
        QStringLiteral("well_composite:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto *view = new WellCompositeView(instanceId, m_hooks, parent);
    view->setLinkageChannel(request.linkageChannel);
    // F7-1：只读态先于数据装配下发——装配期坏 sidecar 备份等写路径同样受控。
    if (m_hooks.isReadOnly && m_hooks.isReadOnly())
      view->setReadOnly(true);
    if (request.primaryItem.isValid())
      (void)view->bindPrimary(request.primaryItem);
    if (m_hooks.onViewCreated)
      m_hooks.onViewCreated(view);
    return paleo::Result<IPaleoView *>::ok(view);
  }

private:
  ViewTypeDescriptor m_desc;
  WellCompositeViewHooks m_hooks;
};

} // namespace

WellCompositeView::WellCompositeView(const QString &instanceId,
                                     WellCompositeViewHooks hooks,
                                     QWidget *parent)
    : QWidget(parent),
      m_instanceId(instanceId),
      m_hooks(std::move(hooks)) {
  setObjectName(QStringLiteral("wellCompositeView.") + m_instanceId);
  setProperty("paleo.viewInstanceId", m_instanceId);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMinimumSize(0, 0);

  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);
  m_panel = new WellCompositePanel(this);
  m_panel->setMinimumSize(0, 0);
  m_panel->setWellHeaderVisible(true);
  // 视图内面板的 TOP/marker 编辑必须经派生 sink 登记：无接收者时 saveDerived 如实失败。
  m_panel->setProperty("paleo.requireDerivedSink", true);
  if (m_hooks.watchDerivedSink)
    m_hooks.watchDerivedSink(m_panel);
  if (m_hooks.selection)
    m_panel->bindSelectionContext(m_hooks.selection);
  lay->addWidget(m_panel, 1);

  m_editSession = std::make_unique<WellCompositeEditSessionAdapter>(m_panel, &m_readOnly);
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->registerView(
        m_instanceId, m_channel,
        ViewCapability::SupportsCursorSync | ViewCapability::SupportsDepthTimeSync |
            ViewCapability::SupportsSelectionSync | ViewCapability::SupportsStratigraphicContext,
        [this](const ViewLinkageEvent &ev) { onLinkageEvent(ev); });
  }
  wirePanelSignals();
}

WellCompositeView::~WellCompositeView() {
  if (m_hooks.linkageHub)
    m_hooks.linkageHub->unregisterView(m_instanceId);
}

QString WellCompositeView::viewTypeId() const {
  return QString::fromLatin1(ViewTypeIds::kWellComposite);
}

QList<DataItemRef> WellCompositeView::boundItems() const {
  return m_primaryItem.isValid() ? QList<DataItemRef>{m_primaryItem} : QList<DataItemRef>{};
}

paleo::VoidResult WellCompositeView::bindPrimary(const DataItemRef &item) {
  m_primaryItem = item;
  if (m_panel && m_hooks.loadWellData)
    m_hooks.loadWellData(m_panel, item);
  publishCompanionFootprint();
  emit titleChanged(title());
  return paleo::VoidResult::ok({});
}

QString WellCompositeView::title() const {
  if (m_panel && !m_panel->wellName().trimmed().isEmpty())
    return m_panel->wellName();
  return tr("单井柱状图");
}

void WellCompositeView::setEmbeddedChromeVisible(bool visible) {
  m_shellManagedChrome = !visible;
  if (m_panel)
    m_panel->setEmbeddedChromeVisible(visible);
}

bool WellCompositeView::isEmbeddedChromeVisible() const {
  return m_panel && m_panel->isEmbeddedChromeVisible();
}

void WellCompositeView::prepareForReparent(bool toFloating) {
  Q_UNUSED(toFloating);
}

void WellCompositeView::finishReparent(bool isFloating) {
  m_floating = isFloating;
  if (m_panel)
    m_panel->setEmbeddedChromeVisible(isFloating ? true : !m_shellManagedChrome);
}

QWidget *WellCompositeView::createContextToolWidget(QWidget *parent) {
  if (!m_panel)
    return nullptr;
  auto *host = new QWidget(parent);
  host->setObjectName(QStringLiteral("wellCompositeContextTools.") + m_instanceId);
  auto *lay = new QHBoxLayout(host);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);
  QPointer<WellCompositePanel> panel(m_panel);

  auto *scale = new QComboBox(host);
  scale->setObjectName(QStringLiteral("wcCtxScale"));
  scale->setEditable(true);
  scale->setFixedHeight(24);
  scale->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  scale->setMinimumContentsLength(6);
  scale->addItems({QStringLiteral("1:200"), QStringLiteral("1:500"),
                   QStringLiteral("1:1000"), QStringLiteral("1:2000"), tr("自适应")});
  if (auto *src = m_panel->findChild<QComboBox *>(QStringLiteral("scaleCombo"))) {
    scale->setCurrentText(src->currentText());
    connect(scale, &QComboBox::currentTextChanged, src, &QComboBox::setCurrentText);
    connect(src, &QComboBox::currentTextChanged, scale, &QComboBox::setCurrentText);
  }
  lay->addWidget(scale);

  auto addBtn = [host, lay](const QString &name, const QString &text, const QString &tip) {
    auto *b = new QToolButton(host);
    b->setObjectName(name);
    b->setText(text);
    b->setToolTip(tip);
    b->setAutoRaise(true);
    b->setFixedHeight(24);
    b->setFocusPolicy(Qt::TabFocus);
    lay->addWidget(b);
    return b;
  };
  connect(addBtn(QStringLiteral("wcCtxZoomOut"), QStringLiteral("−"), tr("深度缩小")),
          &QToolButton::clicked, host, [panel] { if (panel) panel->triggerZoomOut(); });
  connect(addBtn(QStringLiteral("wcCtxZoomIn"), QStringLiteral("+"), tr("深度放大")),
          &QToolButton::clicked, host, [panel] { if (panel) panel->triggerZoomIn(); });
  connect(addBtn(QStringLiteral("wcCtxFit"), tr("适应"), tr("适应深度范围")),
          &QToolButton::clicked, host, [panel] { if (panel) panel->triggerResetZoom(); });
  connect(addBtn(QStringLiteral("wcCtxGoto"), tr("跳深度"), tr("跳转到指定深度")),
          &QToolButton::clicked, host, [panel] { if (panel) panel->triggerGotoDepth(); });

  // 图件模板切换菜单
  auto *tplBtn = addBtn(QStringLiteral("wcCtxTemplate"), tr("图件模板"), tr("切换 ResForm Vista 综合图模板"));
  auto *tplMenu = new QMenu(tplBtn);
  tplBtn->setMenu(tplMenu);
  tplBtn->setPopupMode(QToolButton::InstantPopup);
  connect(tplMenu, &QMenu::aboutToShow, tplBtn, [tplMenu, panel] {
    tplMenu->clear();
    const QString cur = panel ? panel->currentChartTemplateId() : QStringLiteral("default");
    for (const auto &info : TrackOps::vistaTemplateCatalog()) {
      QAction *act = tplMenu->addAction(info.title);
      act->setToolTip(info.description);
      act->setCheckable(true);
      act->setChecked(info.id == cur);
      connect(act, &QAction::triggered, tplMenu, [panel, id = info.id] {
        if (panel) panel->applyChartTemplate(id);
      });
    }
  });

  // + 新增图道分类菜单（覆盖注册表全部用户可建道）
  auto *addTrackBtn = addBtn(QStringLiteral("wcCtxAddTrack"), tr("＋新增道"), tr("向当前综合柱状图添加新井道"));
  auto *addMenu = new QMenu(addTrackBtn);
  addTrackBtn->setMenu(addMenu);
  addTrackBtn->setPopupMode(QToolButton::InstantPopup);
  const auto populateGroup = [addMenu, panel](const QString &groupTitle, const QStringList &ids) {
    QMenu *sub = addMenu->addMenu(groupTitle);
    const auto &reg = TrackRegistry::instance();
    for (const QString &id : ids) {
      if (!reg.contains(id)) continue;
      QAction *a = sub->addAction(reg.displayName(id));
      connect(a, &QAction::triggered, addMenu, [panel, id] {
        if (panel) panel->addTrackByTypeId(id);
      });
    }
  };
  populateGroup(tr("地层与深度道"), {QStringLiteral("elevation"), QStringLiteral("strat"), QStringLiteral("formation"),
                                     QStringLiteral("sand_group"), QStringLiteral("sequence"), QStringLiteral("litho"),
                                     QStringLiteral("facies")});
  populateGroup(tr("常规测井曲线道"), {QStringLiteral("curve"), QStringLiteral("gr"), QStringLiteral("curve_res"),
                                       QStringLiteral("curve_por"), QStringLiteral("discrete")});
  populateGroup(tr("岩石物理与解释道"), {QStringLiteral("curve_petro"), QStringLiteral("volumetric"),
                                         QStringLiteral("pay"), QStringLiteral("symbol"), QStringLiteral("text")});
  populateGroup(tr("录井岩心与测试道"), {QStringLiteral("gas"), QStringLiteral("core"), QStringLiteral("stick"),
                                         QStringLiteral("welltest"), QStringLiteral("image")});
  populateGroup(tr("特殊成像与阵列道"), {QStringLiteral("fmi"), QStringLiteral("tadpole"), QStringLiteral("vdl")});

  auto *hdrBtn = addBtn(QStringLiteral("wcCtxHeader"), tr("图头"), tr("显示或隐藏工程井头框"));
  hdrBtn->setCheckable(true);
  hdrBtn->setChecked(m_panel->isWellHeaderVisible());
  connect(hdrBtn, &QToolButton::toggled, host, [panel](bool on) {
    if (panel) panel->setWellHeaderVisible(on);
  });

  auto *snapBtn = addBtn(QStringLiteral("wcCtxSnap"), tr("吸附"), tr("深度标尺吸附整刻度与标志层"));
  snapBtn->setCheckable(true);
  if (auto *srcSnap = m_panel->findChild<QToolButton *>(QStringLiteral("btnCompSnap"))) {
    snapBtn->setChecked(srcSnap->isChecked());
    connect(snapBtn, &QToolButton::toggled, srcSnap, &QToolButton::setChecked);
    connect(srcSnap, &QToolButton::toggled, snapBtn, &QToolButton::setChecked);
  } else if (auto *cv = m_panel->canvas()) {
    snapBtn->setChecked(cv->snapEnabled());
    connect(snapBtn, &QToolButton::toggled, cv, &WellCompositeCanvas::setSnapEnabled);
  }

  auto *bmBtn = addBtn(QStringLiteral("wcCtxBookmarks"), tr("书签"), tr("深度书签"));
  if (auto *srcBm = m_panel->findChild<QToolButton *>(QStringLiteral("btnCompBookmarks"));
      srcBm && srcBm->menu()) {
    QMenu *menu = srcBm->menu();
    bmBtn->setMenu(menu);
    bmBtn->setPopupMode(QToolButton::InstantPopup);
    connect(menu, &QObject::destroyed, bmBtn, [bmBtn] { bmBtn->setMenu(nullptr); });
    connect(srcBm, &QObject::destroyed, bmBtn, [bmBtn] { bmBtn->setMenu(nullptr); });
  }

  auto *editBtn = addBtn(QStringLiteral("wcCtxEditTops"), tr("TOPs编辑"), tr("进入标志层/区间编辑模式"));
  editBtn->setCheckable(true);
  editBtn->setEnabled(!m_readOnly);
  editBtn->setChecked(m_panel->editMode());
  if (auto *srcEdit = m_panel->findChild<QToolButton *>(QStringLiteral("btnCompEdit"))) {
    connect(editBtn, &QToolButton::toggled, srcEdit, &QToolButton::setChecked);
    connect(srcEdit, &QToolButton::toggled, editBtn, &QToolButton::setChecked);
    connect(srcEdit, &QObject::destroyed, editBtn, [editBtn] { editBtn->setEnabled(false); });
  } else {
    connect(editBtn, &QToolButton::toggled, host, [panel](bool on) {
      if (panel) panel->setEditMode(on);
    });
  }

  connect(addBtn(QStringLiteral("wcCtxConfig"), tr("道配置"), tr("测井道配置与排列管理")),
          &QToolButton::clicked, host, [panel] { if (panel) panel->triggerConfigCurves(); });
  auto *expBtn = addBtn(QStringLiteral("wcCtxExport"), tr("导出"), tr("导出柱状图"));
  if (auto *srcExp = m_panel->findChild<QToolButton *>(QStringLiteral("btnCompExport"));
      srcExp && srcExp->menu()) {
    QMenu *menu = srcExp->menu();
    expBtn->setMenu(menu);
    expBtn->setPopupMode(QToolButton::InstantPopup);
    connect(menu, &QObject::destroyed, expBtn, [expBtn] { expBtn->setMenu(nullptr); });
    connect(srcExp, &QObject::destroyed, expBtn, [expBtn] { expBtn->setMenu(nullptr); });
  } else {
    connect(expBtn, &QToolButton::clicked, host, [panel] { if (panel) panel->triggerExportPdf(); });
  }
  return host;
}

bool WellCompositeView::isDirty() const {
  return m_panel && m_panel->hasUnsavedDerivedEdits();
}

bool WellCompositeView::mayClose() {
  return !m_panel || m_panel->resolveUnsavedEdits();
}

void WellCompositeView::setReadOnly(bool readOnly) {
  if (m_editSession)
    m_editSession->setReadOnly(readOnly);
  else
    m_readOnly = readOnly;
}

void WellCompositeView::setLinkageChannel(LinkageChannel channel) {
  m_channel = channel;
  if (m_hooks.linkageHub)
    m_hooks.linkageHub->setViewChannel(m_instanceId, channel);
}

void WellCompositeView::onLinkageEvent(const ViewLinkageEvent &event) {
  if (event.originViewId == m_instanceId)
    return;
  QScopedValueRollback<bool> guard(m_applyingRemoteLinkage, true);
  if (event.kind == LinkageEventKind::StratigraphicContext) {
    if (!event.activeHorizon.trimmed().isEmpty()) {
      m_statusReadout.modeBadge = event.activeHorizon.trimmed();
      emit statusReadoutChanged(m_statusReadout);
    }
    return;
  }
  if (m_channel == LinkageChannel::None || event.channel != m_channel || !m_panel || !m_panel->canvas())
    return;
  double targetMd = qQNaN();
  if (event.hasMdMeters && std::isfinite(event.mdMeters)) {
    targetMd = event.mdMeters;
  } else if (event.hasWorldZ && std::isfinite(event.worldZ)) {
    targetMd = event.worldZ;
  } else if (event.hasTwtMs && std::isfinite(event.twtMs) && m_hooks.timeDepthBridge) {
    const QString wid = event.wellId.isEmpty() ? m_panel->wellName() : event.wellId;
    const auto conv = m_hooks.timeDepthBridge->twtMsToMd(wid, event.twtMs);
    if (conv.ok) targetMd = conv.value;
  }
  if (!std::isfinite(targetMd))
    return;
  if (event.kind == LinkageEventKind::LocationFocus) {
    m_panel->canvas()->setScrollDepth(targetMd, false);
    publishDepthReadout(targetMd);
  } else if (event.kind == LinkageEventKind::SpatialCursor && event.cursorVisible) {
    publishDepthReadout(targetMd);
  }
}

QVariantMap WellCompositeView::saveViewState() const {
  QVariantMap state;
  if (m_panel) {
    state.insert(QStringLiteral("wellName"), m_panel->wellName());
    state.insert(QStringLiteral("modelWellId"), m_panel->modelWellId());
    state.insert(QStringLiteral("depthFeet"), m_panel->depthUnitFeet());
    state.insert(QStringLiteral("gapThresholdM"), m_panel->gapThresholdMeters());
    state.insert(QStringLiteral("editMode"), m_panel->editMode());
    state.insert(QStringLiteral("wellHeaderVisible"), m_panel->isWellHeaderVisible());
    state.insert(QStringLiteral("chartTemplateId"), m_panel->currentChartTemplateId());
  }
  return state;
}

paleo::VoidResult WellCompositeView::restoreViewState(const QVariantMap &state) {
  if (!m_panel)
    return paleo::VoidResult::ok({});
  const QString wellName = state.value(QStringLiteral("wellName")).toString();
  if (!wellName.isEmpty())
    m_panel->setWellName(wellName);
  if (state.contains(QStringLiteral("depthFeet")))
    m_panel->setDepthUnitFeet(state.value(QStringLiteral("depthFeet")).toBool());
  if (state.contains(QStringLiteral("gapThresholdM")))
    m_panel->setGapThresholdMeters(state.value(QStringLiteral("gapThresholdM")).toDouble());
  if (state.contains(QStringLiteral("wellHeaderVisible")))
    m_panel->setWellHeaderVisible(state.value(QStringLiteral("wellHeaderVisible")).toBool());
  if (const QString tpl = state.value(QStringLiteral("chartTemplateId")).toString();
      !tpl.isEmpty() && tpl != m_panel->currentChartTemplateId())
    m_panel->applyChartTemplate(tpl);
  if (!m_readOnly && state.contains(QStringLiteral("editMode")))
    m_panel->setEditMode(state.value(QStringLiteral("editMode")).toBool());
  publishCompanionFootprint();
  emit titleChanged(title());
  return paleo::VoidResult::ok({});
}

void WellCompositeView::publishCompanionFootprint() {
  if (!m_hooks.linkageHub)
    return;
  QString wellId;
  QString wellName;
  QPointF pt;
  QString crsSpec;
  const bool ok = m_hooks.resolveWellLocation &&
                  m_hooks.resolveWellLocation(m_primaryItem, &wellId, &wellName, &pt, &crsSpec) &&
                  std::isfinite(pt.x()) && std::isfinite(pt.y());
  if (!ok) {
    m_hooks.linkageHub->removeFootprint(m_instanceId, QStringLiteral("well_anchor"));
    return;
  }
  const QString displayWell = wellName.trimmed().isEmpty() ? title() : wellName.trimmed();
  SpatialCompanionFootprint fp;
  fp.viewInstanceId = m_instanceId;
  fp.footprintId = QStringLiteral("well_anchor");
  fp.title = tr("当前井位 · %1").arg(displayWell);
  fp.sourceViewType = QString::fromLatin1(ViewTypeIds::kWellComposite);
  fp.channel = m_channel;
  fp.geometryKind = CompanionGeometryKind::Point;
  fp.crsWktOrAuthId = crsSpec.trimmed();
  fp.snappable = true;
  CompanionFeature feat;
  feat.featureKey = wellId.isEmpty() ? m_primaryItem.id : wellId;
  feat.label = displayWell;
  feat.vertices = {pt};
  feat.role = QStringLiteral("well_composite_anchor");
  feat.attributes.insert(QStringLiteral("wellId"), wellId);
  feat.attributes.insert(QStringLiteral("wellName"), displayWell);
  fp.features.append(std::move(feat));
  m_hooks.linkageHub->publishFootprint(fp);
}

void WellCompositeView::wirePanelSignals() {
  if (!m_panel)
    return;
  connect(m_panel, &WellCompositePanel::wellLoaded, this, [this](const QString &) {
    reapplyReadOnlyToPanel();
    emit titleChanged(title());
  });
  // 装配完成（含 LAS 路径）会新建 EditSession：只读工程须重新灌入只读态。
  connect(m_panel, &WellCompositePanel::faciesDataChanged, this,
          [this](const ComprehensiveWellData &) { reapplyReadOnlyToPanel(); });
  if (auto *canvas = m_panel->canvas()) {
    connect(canvas, &WellCompositeCanvas::depthHovered, this, [this](double depth) {
      publishDepthReadout(depth);
      if (m_applyingRemoteLinkage || !m_hooks.linkageHub || m_channel == LinkageChannel::None ||
          !std::isfinite(depth))
        return;
      ViewLinkageEvent ev;
      ev.kind = LinkageEventKind::SpatialCursor;
      ev.channel = m_channel;
      ev.originViewId = m_instanceId;
      ev.cursorVisible = true;
      ev.wellId = m_panel->wellName();
      ev.mdMeters = depth;
      ev.hasMdMeters = true;
      if (m_hooks.timeDepthBridge) (void)m_hooks.timeDepthBridge->enrichEvent(ev);
      m_hooks.linkageHub->publishThrottled(ev, 16);
    });
    connect(canvas, &WellCompositeCanvas::depthClicked, this, [this](double depth) {
      publishDepthReadout(depth);
      if (m_applyingRemoteLinkage || !m_hooks.linkageHub || m_channel == LinkageChannel::None ||
          !std::isfinite(depth))
        return;
      ViewLinkageEvent ev;
      ev.kind = LinkageEventKind::LocationFocus;
      ev.channel = m_channel;
      ev.originViewId = m_instanceId;
      ev.cursorVisible = true;
      ev.wellId = m_panel->wellName();
      ev.mdMeters = depth;
      ev.hasMdMeters = true;
      QString wellId, wellName, crsSpec;
      QPointF pt;
      if (m_hooks.resolveWellLocation &&
          m_hooks.resolveWellLocation(m_primaryItem, &wellId, &wellName, &pt, &crsSpec) &&
          std::isfinite(pt.x()) && std::isfinite(pt.y())) {
        if (!wellId.isEmpty()) ev.wellId = wellId;
        ev.worldX = pt.x();
        ev.worldY = pt.y();
        ev.crsAuthId = crsSpec;
      }
      if (m_hooks.timeDepthBridge) (void)m_hooks.timeDepthBridge->enrichEvent(ev);
      m_hooks.linkageHub->publish(ev);
    });
  }
}

void WellCompositeView::reapplyReadOnlyToPanel() {
  if (!m_panel || !m_readOnly)
    return;
  m_panel->setEditMode(false);
  // setReadOnly 同时把只读态灌入新建的 EditSession（装配完成会重建会话）。
  m_panel->setReadOnly(true,
                       QCoreApplication::translate("WellCompositeView", "当前工程为只读状态"));
}

void WellCompositeView::publishDepthReadout(double depth) {
  if (!m_panel || !std::isfinite(depth))
    return;
  const bool feet = m_panel->depthUnitFeet();
  const double value = feet ? depth * 3.280839895 : depth;
  const QString unit = feet ? QStringLiteral("ft") : QStringLiteral("m");
  QString cursor = tr("MD %1 %2").arg(QString::number(value, 'f', 1), unit);
  const QString suffix = m_panel->depthReadoutSuffix(depth);
  if (!suffix.isEmpty())
    cursor += QStringLiteral(" · ") + suffix;
  m_statusReadout.cursorText = cursor;
  m_statusReadout.primaryMetrics = m_panel->wellName().isEmpty() ? tr("单井柱状图") : m_panel->wellName();
  m_statusReadout.modeBadge = m_readOnly ? tr("只读") : (m_panel->editMode() ? tr("编辑") : QString());
  emit statusReadoutChanged(m_statusReadout);
}

std::shared_ptr<IPaleoViewFactory> createWellCompositeViewFactory(WellCompositeViewHooks hooks) {
  return std::make_shared<WellCompositeViewFactory>(std::move(hooks));
}

} // namespace WellComposite
