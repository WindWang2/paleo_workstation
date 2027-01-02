// 层：视图
#include "ui/wellsection/wellsectionview.h"

#include "linkage/selectioncontext.h"
#include "linkage/viewlinkagehub.h"
#include "ui/paleotheme.h"
#include "ui/paleotheme_tokens.h"
#include "ui/wellsection/wellsectionpanel.h"
#include "ui/wellsection/wellsectionscene.h"

#include <QCoreApplication>
#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPointer>
#include <QSignalBlocker>
#include <QStringList>
#include <QToolButton>
#include <QUuid>
#include <QVBoxLayout>

#include <cmath>

namespace {

using namespace paleo::workspace;

// 情境按钮跟随源按钮的 enabled / tooltip / checked。setSeismicAvailable
// 改 tooltip 与 enabled 走事件；程序化 setChecked 走 toggled（不发 clicked）。
class ToolButtonFollow : public QObject {
public:
  ToolButtonFollow(QToolButton *src, QToolButton *dst)
      : QObject(dst), m_src(src), m_dst(dst) {
    src->installEventFilter(this);
    connect(src, &QToolButton::toggled, this, [this](bool) { sync(); });
    sync();
  }

protected:
  bool eventFilter(QObject *obj, QEvent *ev) override {
    if (obj == m_src.data() && (ev->type() == QEvent::EnabledChange ||
                                ev->type() == QEvent::ToolTipChange))
      sync();
    return QObject::eventFilter(obj, ev);
  }

private:
  void sync() {
    if (!m_src || !m_dst)
      return;
    m_dst->setEnabled(m_src->isEnabled());
    if (!m_src->toolTip().isEmpty())
      m_dst->setToolTip(m_src->toolTip());
    if (m_dst->isCheckable() && m_dst->isChecked() != m_src->isChecked()) {
      const QSignalBlocker block(m_dst);
      m_dst->setChecked(m_src->isChecked());
    }
  }

  QPointer<QToolButton> m_src;
  QPointer<QToolButton> m_dst;
};

class WellSectionViewFactory final : public IPaleoViewFactory {
public:
  explicit WellSectionViewFactory(WellSectionViewHooks hooks)
      : m_hooks(std::move(hooks)) {
    m_desc.viewTypeId = QString::fromLatin1(ViewTypeIds::kWellSection);
    m_desc.displayName = QCoreApplication::translate("BuiltinViewFactories", "连井剖面");
    m_desc.iconName = QStringLiteral("mActionJoinLines.svg");
    m_desc.capabilities = ViewCapability::Editable | ViewCapability::MultiInstance |
                          ViewCapability::SupportsCursorSync | ViewCapability::SupportsDepthTimeSync |
                          ViewCapability::SupportsUndoRedo | ViewCapability::SupportsStratigraphicContext;
    m_desc.bindings = {
        {QString::fromLatin1(DataItemKinds::kWellSection), {}, ViewBindingRole::Primary, 20},
    };
  }

  const ViewTypeDescriptor &descriptor() const override { return m_desc; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request,
                                         QWidget *parent) override {
    const QString instanceId =
        QStringLiteral("well_section:") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    auto *view = new WellSectionView(instanceId, m_hooks, parent);
    view->setLinkageChannel(request.linkageChannel);
    if (request.primaryItem.isValid()) {
      (void)view->bindPrimary(request.primaryItem);
    }
    if (m_hooks.onViewCreated) {
      m_hooks.onViewCreated(view);
    }
    return paleo::Result<IPaleoView *>::ok(view);
  }

private:
  ViewTypeDescriptor m_desc;
  WellSectionViewHooks m_hooks;
};

} // namespace

WellSectionView::WellSectionView(const QString &instanceId,
                                 WellSectionViewHooks hooks,
                                 QWidget *parent)
    : QWidget(parent),
      m_instanceId(instanceId),
      m_hooks(std::move(hooks)) {
  setObjectName(QStringLiteral("wellSectionView.") + m_instanceId);
  setProperty("paleo.viewInstanceId", m_instanceId);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
  setMinimumSize(0, 0);

  auto *lay = new QVBoxLayout(this);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(0);
  m_panel = new WellSectionPanel(m_hooks.selection, this);
  m_panel->setMinimumSize(0, 0);
  lay->addWidget(m_panel, 1);

  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->registerView(
        m_instanceId,
        m_channel,
        ViewCapability::SupportsCursorSync | ViewCapability::SupportsDepthTimeSync |
            ViewCapability::SupportsSelectionSync | ViewCapability::SupportsStratigraphicContext,
        [this](const ViewLinkageEvent &ev) { onLinkageEvent(ev); });
  }
  wirePanelSignals();
  refreshMetricsReadout();
}

WellSectionView::~WellSectionView() {
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->unregisterView(m_instanceId);
  }
}

QString WellSectionView::viewTypeId() const {
  return QString::fromLatin1(ViewTypeIds::kWellSection);
}

QList<DataItemRef> WellSectionView::boundItems() const {
  QList<DataItemRef> items;
  if (m_primaryItem.isValid()) items.append(m_primaryItem);
  for (const DataItemRef &ov : m_overlayItems) items.append(ov);
  return items;
}

paleo::VoidResult WellSectionView::bindPrimary(const DataItemRef &item) {
  m_primaryItem = item;
  if (item.kind == QLatin1String(DataItemKinds::kWellSection) && !item.id.trimmed().isEmpty()) {
    m_sectionId = item.id.trimmed();
    if (m_hooks.loadSection && m_panel) {
      (void)m_hooks.loadSection(m_panel, m_sectionId);
    }
  }
  refreshMetricsReadout();
  publishCompanionFootprint();
  emit titleChanged(title());
  return paleo::VoidResult::ok({});
}

paleo::VoidResult WellSectionView::addOverlayItem(const DataItemRef &item) {
  if (!item.isValid()) {
    return paleo::VoidResult::error(QStringLiteral("view.invalid_overlay"), tr("无效的叠加对象"));
  }
  if (item.kind == QLatin1String(DataItemKinds::kModelWell)) {
    // 模型井 id 是数据模型数值井号，剖面井列表只认 catalog 实体井 id：
    // 经壳层注入的解析钩子换算，解析不到明确报错而不是把井号当实体 id。
    bool ok = false;
    const qlonglong modelWellId = item.id.trimmed().toLongLong(&ok);
    const QString wellId =
        (ok && modelWellId > 0 && m_hooks.resolveModelWellId)
            ? m_hooks.resolveModelWellId(modelWellId)
            : QString();
    if (wellId.isEmpty()) {
      return paleo::VoidResult::error(QStringLiteral("view.overlay_unresolved"),
                                      tr("未找到井 %1").arg(item.id.trimmed()));
    }
    if (!m_overlayItems.contains(item)) {
      m_overlayItems.append(item);
    }
    if (m_panel) {
      QStringList ids = m_panel->wellIds();
      if (!ids.contains(wellId)) {
        ids.append(wellId);
        m_panel->setWellIds(ids);
      }
      refreshMetricsReadout();
      publishCompanionFootprint();
      emit titleChanged(title());
    }
    return paleo::VoidResult::ok({});
  }
  if (!m_overlayItems.contains(item)) {
    m_overlayItems.append(item);
  }
  if (m_panel && item.kind == QLatin1String(DataItemKinds::kCatalogAsset)) {
    m_panel->setSeismicEnabled(true);
  }
  return paleo::VoidResult::ok({});
}

bool WellSectionView::removeOverlayItem(const DataItemRef &item) {
  return m_overlayItems.removeAll(item) > 0;
}

QString WellSectionView::title() const {
  const bool named = !m_sectionId.isEmpty() && m_sectionId != QLatin1String("default");
  if (m_panel && !m_panel->wells().isEmpty()) {
    return named ? tr("连井剖面 · %1 (%2 井)").arg(m_sectionId).arg(m_panel->wells().size())
                 : tr("连井剖面 (%1 井)").arg(m_panel->wells().size());
  }
  return named ? tr("连井剖面 · %1").arg(m_sectionId) : tr("连井剖面");
}

void WellSectionView::setCompanionVisualState(CompanionVisualState state) {
  if (m_visualState == state) return;
  m_visualState = state;
  publishCompanionFootprint();
}

void WellSectionView::setEmbeddedToolbarVisible(bool visible) {
  if (m_panel)
    m_panel->setEmbeddedToolbarVisible(visible);
}

bool WellSectionView::isEmbeddedToolbarVisible() const {
  return m_panel && m_panel->isEmbeddedToolbarVisible();
}

QWidget *WellSectionView::createContextToolWidget(QWidget *parent) {
  if (!m_panel)
    return nullptr;
  auto *host = new QWidget(parent);
  host->setObjectName(QStringLiteral("wellSectionContextTools.") + m_instanceId);
  auto *lay = new QHBoxLayout(host);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);
  auto mirrorBtn = [this, host, lay](const char *srcObj, const QString &ctxObj,
                                     const QString &text, const QString &tip) {
    auto *src = m_panel->findChild<QToolButton *>(QLatin1String(srcObj));
    if (!src)
      return;
    auto *b = new QToolButton(host);
    b->setObjectName(ctxObj);
    if (text.isEmpty()) {
      b->setIcon(src->icon());
      b->setIconSize(src->iconSize());
      b->setAccessibleName(src->accessibleName());
    }
    b->setText(text);
    b->setToolTip(tip);
    b->setAutoRaise(true);
    b->setFixedHeight(24);
    b->setFocusPolicy(Qt::TabFocus);
    b->setCheckable(src->isCheckable());
    b->setChecked(src->isChecked());
    b->setEnabled(src->isEnabled());
    if (!src->toolTip().isEmpty())
      b->setToolTip(src->toolTip());
    new ToolButtonFollow(src, b);
    if (QMenu *menu = src->menu()) {
      b->setMenu(menu);
      // 地震钮是 MenuButtonPopup：主击切换叠合，箭头才出菜单。整钮
      // InstantPopup 会把叠合开关吞掉。
      b->setPopupMode(src->popupMode());
      connect(src, &QObject::destroyed, b, [b] { b->setMenu(nullptr); });
      if (src->isCheckable() && src->popupMode() != QToolButton::InstantPopup)
        connect(b, &QToolButton::clicked, src, &QToolButton::click);
    } else {
      // 无菜单：非勾选钮与可勾选钮（断层投绘）都转发 click——click() 会
      // 自行翻转并发出 clicked，真实开关逻辑接在源按钮 clicked 上；勾选
      // 态回写由 ToolButtonFollow 跟随源 toggled（源端不阻塞信号）。
      connect(b, &QToolButton::clicked, src, &QToolButton::click);
    }
    lay->addWidget(b);
  };
  mirrorBtn("wellSectionWellsButton", QStringLiteral("wsCtxWells"), tr("选井"), tr("选择连井的井与顺序"));
  mirrorBtn("wellSectionFromSelectionButton", QStringLiteral("wsCtxFromSelection"), {}, {});
  mirrorBtn("wellSectionTracksButton", QStringLiteral("wsCtxTracks"), tr("井道"), tr("设置井道与分层"));
  mirrorBtn("wellSectionLithoSourceButton", QStringLiteral("wsCtxLithoSource"), {}, {});
  mirrorBtn("wellSectionTopsSourceButton", QStringLiteral("wsCtxTopsSource"), {}, {});
  mirrorBtn("wellSectionThemeButton", QStringLiteral("wsCtxTheme"), {}, {});
  mirrorBtn("wellSectionFlattenButton", QStringLiteral("wsCtxDatum"), tr("基准"), tr("深度/海拔/拉平基准"));
  mirrorBtn("wellSectionSpacingButton", QStringLiteral("wsCtxSpacing"), tr("井距"), tr("井距模式"));
  mirrorBtn("wellSectionSeismicButton", QStringLiteral("wsCtxSeismic"), tr("地震"), tr("叠合地震剖面"));
  mirrorBtn("sectionHorizonToggle", QStringLiteral("wsCtxHorizon"), tr("地震层位"), tr("叠加地震层位"));
  mirrorBtn("secondaryHorizonToggle", QStringLiteral("wsCtxHorizon2"), tr("二级层位"), tr("叠加二级地震层位"));
  mirrorBtn("wellSectionFaultButton", QStringLiteral("wsCtxFault"), tr("断层"), tr("叠合断层"));
  mirrorBtn("wellSectionFenceButton", QStringLiteral("wsCtxFence"), tr("栅状图"), tr("打开栅状图"));
  mirrorBtn("wellSectionFitButton", QStringLiteral("wsCtxFit"), tr("适应"), tr("适应窗口"));
  mirrorBtn("wellSectionExportButton", QStringLiteral("wsCtxExport"), tr("导出"), tr("导出连井剖面"));
  // 数据提示（缺测斜、坏表等）原在顶栏右端；悬停列出全部条目。
  auto *notes = new QLabel(host);
  notes->setObjectName(QStringLiteral("wsCtxWarnings"));
  PaleoTheme::styleTextRole(notes, PaleoTheme::TextRole::Warning);
  lay->addWidget(notes);
  const auto syncNotes = [this, notes] {
    const QStringList &warnings = m_panel->warnings();
    notes->setText(WellSectionPanel::tr("%1 条提示").arg(warnings.size()));
    notes->setToolTip(warnings.join(QLatin1Char('\n')));
    notes->setVisible(!warnings.isEmpty());
  };
  connect(m_panel, &WellSectionPanel::statusSummaryChanged, notes, syncNotes);
  syncNotes();
  return host;
}

void WellSectionView::setLinkageChannel(LinkageChannel channel) {
  m_channel = channel;
  if (m_hooks.linkageHub) {
    m_hooks.linkageHub->setViewChannel(m_instanceId, channel);
  }
  publishCompanionFootprint();
}

void WellSectionView::onLinkageEvent(const ViewLinkageEvent &event) {
  if (!m_panel || event.originViewId == m_instanceId) {
    return;
  }
  if (event.kind == LinkageEventKind::StratigraphicContext) {
    if (!event.activeHorizon.trimmed().isEmpty()) {
      m_statusReadout.modeBadge = event.activeHorizon.trimmed();
      emit statusReadoutChanged(m_statusReadout);
    }
    return;
  }
  if (m_channel == LinkageChannel::None || event.channel != m_channel) {
    return;
  }
  if (event.kind == LinkageEventKind::SelectionSync &&
      ViewLinkageHub::isWellSelectionDomain(event.selectionDomain) &&
      !event.selectedIds.isEmpty()) {
    m_panel->selectWell(event.selectedIds.first());
  } else if (event.kind == LinkageEventKind::LocationFocus) {
    if (!event.wellId.isEmpty()) m_panel->selectWell(event.wellId);
    if (event.hasMdMeters && std::isfinite(event.mdMeters)) {
      m_statusReadout.cursorText = tr("MD %1 m").arg(QString::number(event.mdMeters, 'f', 1));
      emit statusReadoutChanged(m_statusReadout);
    } else if (event.hasTwtMs && std::isfinite(event.twtMs)) {
      m_statusReadout.cursorText = tr("TWT %1 ms").arg(QString::number(event.twtMs, 'f', 1));
      emit statusReadoutChanged(m_statusReadout);
    }
  } else if (event.kind == LinkageEventKind::SpatialCursor && event.cursorVisible) {
    if (event.hasMdMeters && std::isfinite(event.mdMeters)) {
      m_statusReadout.cursorText = tr("MD %1 m").arg(QString::number(event.mdMeters, 'f', 1));
      emit statusReadoutChanged(m_statusReadout);
    } else if (event.hasTwtMs && std::isfinite(event.twtMs)) {
      m_statusReadout.cursorText = tr("TWT %1 ms").arg(QString::number(event.twtMs, 'f', 1));
      emit statusReadoutChanged(m_statusReadout);
    }
  }
}

QVariantMap WellSectionView::saveViewState() const {
  QVariantMap state;
  if (!m_panel) {
    return state;
  }
  state.insert(QStringLiteral("wellIds"), m_panel->wellIds());
  state.insert(QStringLiteral("themeId"), m_panel->themeId());
  state.insert(QStringLiteral("highlightEnabled"), m_panel->highlightEnabled());
  state.insert(QStringLiteral("seismicEnabled"), m_panel->seismicEnabled());
  state.insert(QStringLiteral("faultsEnabled"), m_panel->faultsEnabled());
  state.insert(QStringLiteral("flattenTop"), m_panel->flattenTop());
  state.insert(QStringLiteral("spacingMode"), static_cast<int>(m_panel->spacingMode()));
  state.insert(QStringLiteral("depthDomain"), static_cast<int>(m_panel->depthDomain()));
  return state;
}

paleo::VoidResult WellSectionView::restoreViewState(const QVariantMap &state) {
  if (!m_panel) {
    return paleo::VoidResult::ok({});
  }
  const QString themeId = state.value(QStringLiteral("themeId")).toString();
  if (!themeId.isEmpty()) {
    m_panel->setThemeId(themeId);
  }
  if (state.contains(QStringLiteral("highlightEnabled"))) {
    m_panel->setHighlightEnabled(state.value(QStringLiteral("highlightEnabled")).toBool());
  }
  if (state.contains(QStringLiteral("seismicEnabled"))) {
    m_panel->setSeismicEnabled(state.value(QStringLiteral("seismicEnabled")).toBool());
  }
  if (state.contains(QStringLiteral("faultsEnabled"))) {
    m_panel->setFaultsEnabled(state.value(QStringLiteral("faultsEnabled")).toBool());
  }
  if (state.contains(QStringLiteral("flattenTop"))) {
    m_panel->setFlattenTop(state.value(QStringLiteral("flattenTop")).toString());
  }
  if (state.contains(QStringLiteral("spacingMode"))) {
    const int mode = state.value(QStringLiteral("spacingMode")).toInt();
    m_panel->setSpacingMode(static_cast<wellsection::SpacingMode>(mode));
  }
  if (state.contains(QStringLiteral("depthDomain"))) {
    const int dom = state.value(QStringLiteral("depthDomain")).toInt();
    m_panel->setDepthDomain(static_cast<wellsection::DepthDomain>(dom));
  }
  const QStringList wellIds = state.value(QStringLiteral("wellIds")).toStringList();
  if (!wellIds.isEmpty()) {
    m_panel->setWellIds(wellIds);
  }
  refreshMetricsReadout();
  publishCompanionFootprint();
  emit titleChanged(title());
  return paleo::VoidResult::ok({});
}

void WellSectionView::publishCompanionFootprint() {
  if (!m_hooks.linkageHub || !m_panel) {
    return;
  }
  QVector<QPointF> points;
  QStringList wellIds;
  QString crsSpec;
  bool mixedCrs = false;
  for (const wellsection::Well &w : m_panel->wells()) {
    if (w.hasCoordinates() && std::isfinite(w.x) && std::isfinite(w.y)) {
      points.append(QPointF(w.x, w.y));
      wellIds.append(w.id);
      const QString wCrs = w.crs.trimmed();
      if (!wCrs.isEmpty()) {
        if (crsSpec.isEmpty())
          crsSpec = wCrs;
        else if (crsSpec.compare(wCrs, Qt::CaseInsensitive) != 0)
          mixedCrs = true;
      }
    }
  }
  if (points.size() < 2 || mixedCrs) {
    if (mixedCrs)
      qWarning("WellSectionView::publishCompanionFootprint: mixed well CRS detected, skipping footprint");
    m_hooks.linkageHub->removeFootprint(m_instanceId, QStringLiteral("well_section_line"));
    return;
  }
  const QString secId =
      !m_sectionId.isEmpty()
          ? m_sectionId
          : (m_primaryItem.kind == QLatin1String(DataItemKinds::kWellSection)
                 ? m_primaryItem.id.trimmed()
                 : QString());
  SpatialCompanionFootprint fp;
  fp.viewInstanceId = m_instanceId;
  fp.footprintId = QStringLiteral("well_section_line");
  fp.title = title();
  fp.sourceViewType = QString::fromLatin1(ViewTypeIds::kWellSection);
  if (!secId.isEmpty()) {
    fp.objectRef = {QString::fromLatin1(DataItemKinds::kWellSection), secId, {}, {}};
    fp.objectKey = fp.objectRef.toCanonicalKey();
  }
  fp.visualState = m_visualState;
  fp.channel = m_channel;
  fp.geometryKind = CompanionGeometryKind::Polyline;
  fp.crsWktOrAuthId = crsSpec;
  fp.strokeWidthMm = (m_visualState == CompanionVisualState::Active) ? 0.9 : 0.6;
  fp.dashed = (m_visualState == CompanionVisualState::ReferenceVisible);
  fp.snappable = true;
  CompanionFeature feat;
  feat.featureKey = secId.isEmpty() ? m_instanceId : secId;
  feat.label = title();
  feat.vertices = std::move(points);
  feat.role = QStringLiteral("well_section_line");
  feat.attributes.insert(QStringLiteral("wellIds"), wellIds.join(QLatin1Char(',')));
  if (fp.objectRef.isValid()) {
    feat.attributes.insert(QStringLiteral("paleo_object_kind"), fp.objectRef.kind);
    feat.attributes.insert(QStringLiteral("paleo_object_id"), fp.objectRef.id);
  }
  fp.features.append(std::move(feat));
  m_hooks.linkageHub->publishFootprint(fp);
}

void WellSectionView::wirePanelSignals() {
  if (!m_panel) {
    return;
  }
  if (auto *view = m_panel->graphicsView()) {
    connect(view, &wellsectionui::View::hoverChanged, this, [this](const QString &text) {
      m_statusReadout.cursorText = text;
      emit statusReadoutChanged(m_statusReadout);
    });
  }
  connect(m_panel, &WellSectionPanel::wellClicked, this, [this](const QString &wellId) {
    if (!m_hooks.linkageHub || m_channel == LinkageChannel::None || wellId.isEmpty()) {
      return;
    }
    ViewLinkageEvent ev;
    ev.kind = LinkageEventKind::SelectionSync;
    ev.channel = m_channel;
    ev.originViewId = m_instanceId;
    ev.selectionDomain = QStringLiteral("wellpanel");
    ev.selectedIds = {wellId};
    m_hooks.linkageHub->publish(std::move(ev));
  });
  connect(m_panel, &WellSectionPanel::statusSummaryChanged, this, &WellSectionView::refreshMetricsReadout);
  connect(m_panel, &WellSectionPanel::wellIdsChanged, this, [this](const QStringList &) {
    refreshMetricsReadout();
    publishCompanionFootprint();
    emit titleChanged(title());
  });
}

void WellSectionView::refreshMetricsReadout() {
  if (!m_panel) {
    return;
  }
  const QString status = m_panel->statusText().trimmed();
  m_statusReadout.primaryMetrics = status.isEmpty() ? tr("连井剖面") : status;
  emit statusReadoutChanged(m_statusReadout);
}

std::shared_ptr<IPaleoViewFactory> createWellSectionViewFactory(WellSectionViewHooks hooks) {
  return std::make_shared<WellSectionViewFactory>(std::move(hooks));
}
