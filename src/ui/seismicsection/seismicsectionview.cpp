// 层：视图
#include "ui/seismicsection/seismicsectionview.h"

#include "domain/seismic/seismicsectionintersection.h"
#include "linkage/viewlinkagehub.h"
#include "ui/notifications/paleonotify.h"
#include "ui/paleoicons.h"
#include "ui/paleotheme.h"
#include <QFrame>
#include "ui/seismicsection/seismicsectioncanvas.h"
#include "ui/seismicsection/seismicsectionobjectdialogs.h"
#include "workflow/seismicsectionobjectcontroller.h"

#include <QAction>
#include <QComboBox>
#include <QCoreApplication>
#include <QDialog>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QToolButton>
#include <QUndoCommand>
#include <QUndoStack>
#include <QUuid>
#include <QVBoxLayout>
#include <QWidgetAction>

#include <algorithm>
#include <cmath>

namespace seismic {
namespace {

using paleo::seismicobj::SectionPointMarker;
using paleo::seismicobj::SectionZoneAnnotation;
using paleo::seismicobj::SeismicSectionObject;
using paleo::seismicobj::SeismicSectionObjectController;
using namespace paleo::workspace;

QString sectionHistoryTip(bool readOnly, bool can, bool undo) {
  if (readOnly) return SeismicSectionView::tr("只读工程不允许编辑剖面标注");
  return can ? (undo ? SeismicSectionView::tr("撤销") : SeismicSectionView::tr("重做")) : (undo ? SeismicSectionView::tr("没有可撤销的操作") : SeismicSectionView::tr("没有可重做的操作"));
}
class SectionSnapshotUndoCommand final : public QUndoCommand {
public:
  SectionSnapshotUndoCommand(SeismicSectionObjectController *controller, QWidget *host,
                             SeismicSectionObject before, SeismicSectionObject after,
                             const QString &text, bool alreadyApplied)
      : QUndoCommand(text), m_controller(controller), m_host(host),
        m_before(std::move(before)), m_after(std::move(after)), m_skipRedo(alreadyApplied) {}

  void undo() override { write(m_before, false); }
  void redo() override {
    if (m_skipRedo) {
      m_skipRedo = false;
      return;
    }
    write(m_after, true);
  }

private:
  void write(const SeismicSectionObject &snap, bool reconcile) {
    if (!m_controller) return;
    // reconcile：编辑/重做按点位移动规则重算 Auto 地层绑定或标记待复核。
    const auto res = m_controller->applySectionSnapshot(snap, QString(), reconcile);
    if (res) return;
    const QString fallback =
        QCoreApplication::translate("SeismicSectionView", "剖面标注没有写入工程");
    PaleoNotify::warning(m_host, QCoreApplication::translate("SeismicSectionView", "剖面标注未写入"),
                         res.message().isEmpty() ? fallback : res.message());
    if (reconcile) setObsolete(true); // 失败的重做不留在栈上，避免被当成已保存
  }

  QPointer<SeismicSectionObjectController> m_controller;
  QPointer<QWidget> m_host;
  SeismicSectionObject m_before;
  SeismicSectionObject m_after;
  bool m_skipRedo = false;
};

class SeismicViewEditSession final : public IViewEditSession {
public:
  explicit SeismicViewEditSession(QUndoStack *stack) : m_stack(stack) {}

  ViewEditState editState() const override {
    if (m_readOnly) return ViewEditState::ReadOnly;
    return isDirty() ? ViewEditState::Editing : ViewEditState::Inspect;
  }
  bool isDirty() const override { return m_stack && !m_stack->isClean(); }
  bool canUndo() const override { return !m_readOnly && m_stack && m_stack->canUndo(); }
  bool canRedo() const override { return !m_readOnly && m_stack && m_stack->canRedo(); }
  QString undoDescription() const override { return m_stack ? m_stack->undoText() : QString(); }
  QString redoDescription() const override { return m_stack ? m_stack->redoText() : QString(); }
  bool undo() override {
    if (!canUndo()) return false;
    m_stack->undo();
    return true;
  }
  bool redo() override {
    if (!canRedo()) return false;
    m_stack->redo();
    return true;
  }
  paleo::VoidResult save() override {
    if (m_stack) m_stack->setClean();
    return paleo::VoidResult::ok({});
  }
  void discardChanges() override {
    if (!m_stack) return;
    // 点位/区间在入栈时已写入工程；放弃要 undo 回干净索引，不能只清脏标记。
    const int clean = m_stack->cleanIndex();
    m_stack->setIndex(clean < 0 ? 0 : clean);
  }
  void setReadOnly(bool readOnly) override { m_readOnly = readOnly; }

private:
  QPointer<QUndoStack> m_stack;
  bool m_readOnly = false;
};

void normalizeMarkerCoords(const SeismicSectionObject &sec, SectionPointMarker &m) {
  // 与控制器 Auto 域对齐：始终回写 tracePos；缺平面则补齐；有平面则刷新 distanceM。
  m.traceFrac = std::clamp(m.traceFrac, 0.0, 1.0);
  if (sec.profile.traceCount > 1) {
    m.tracePos = m.traceFrac * double(sec.profile.traceCount - 1);
  }
  if (!sec.planar.isValid()) return;
  double x = qQNaN();
  double y = qQNaN();
  double d = 0.0;
  if (!sec.planar.pointAtFraction(m.traceFrac, &x, &y, &d)) return;
  if (!std::isfinite(m.mapX) || !std::isfinite(m.mapY)) {
    m.mapX = x;
    m.mapY = y;
  }
  m.distanceM = d;
}

QString formatTieSummary(const paleo::seismicobj::SectionIntersection &it) {
  const QString name = it.otherLineCode.isEmpty() ? it.otherSectionName : it.otherLineCode;
  if (it.horizonDiffs.isEmpty()) {
    return QCoreApplication::translate("SeismicSectionView", "相交剖面：%1（点击跳转）").arg(name);
  }
  QStringList lines;
  lines << QCoreApplication::translate("SeismicSectionView", "相交剖面：%1 · 层位闭合差").arg(name);
  for (const auto &d : it.horizonDiffs) {
    lines << QStringLiteral("%1: %2 ms").arg(d.horizonName, QString::number(d.deltaMs, 'f', 1));
  }
  return lines.join(QLatin1Char('\n'));
}

QToolButton *makeCompactBtn(QWidget *parent, const QString &objName, const QString &text,
                            bool checkable = false) {
  auto *b = new QToolButton(parent);
  b->setObjectName(objName);
  b->setText(text);
  b->setCheckable(checkable);
  PaleoTheme::styleToolButton(b);
  return b;
}

class SeismicSectionViewFactory final : public IPaleoViewFactory {
public:
  SeismicSectionViewFactory(SeismicSectionObjectController *controller,
                            SeismicSectionViewFactoryHooks hooks)
      : m_controller(controller), m_hooks(std::move(hooks)) {
    m_desc.viewTypeId = QString::fromLatin1(ViewTypeIds::kSeismicSection);
    m_desc.displayName = QCoreApplication::translate("BuiltinViewFactories", "地震剖面视图");
    m_desc.iconName = QStringLiteral("mActionElevationProfile.svg");
    m_desc.capabilities = ViewCapability::Editable | ViewCapability::MultiInstance |
                          ViewCapability::SupportsOverlayDrop | ViewCapability::SupportsCursorSync |
                          ViewCapability::SupportsDepthTimeSync | ViewCapability::SupportsUndoRedo |
                          ViewCapability::SupportsExport | ViewCapability::SupportsStratigraphicContext;
    m_desc.bindings = {
        {QString::fromLatin1(DataItemKinds::kSeismicSectionObject), {}, ViewBindingRole::Primary, 20},
        {QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("seismic"), ViewBindingRole::Secondary, 10},
        {QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("horizon"), ViewBindingRole::Overlay, 10},
        {QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("fault_set"), ViewBindingRole::Overlay, 10},
        {QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("fault"), ViewBindingRole::Overlay, 10},
        {QString::fromLatin1(DataItemKinds::kCatalogAsset), QStringLiteral("well_stratification"), ViewBindingRole::Overlay, 10},
        {QString::fromLatin1(DataItemKinds::kModelWell), {}, ViewBindingRole::Overlay, 10},
    };
  }

  const ViewTypeDescriptor &descriptor() const override { return m_desc; }

  paleo::Result<IPaleoView *> createView(const ViewOpenRequest &request, QWidget *parent) override {
    QString secId = request.primaryItem.kind == QLatin1String(DataItemKinds::kSeismicSectionObject)
                        ? request.primaryItem.id
                        : QString();
    if (secId.isEmpty() && m_controller) {
      secId = m_controller->activeSectionId();
      if (secId.isEmpty() && !m_controller->collection().sections.isEmpty()) {
        secId = m_controller->collection().sections.first().id;
      }
    }
    const QString suffix = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
    const QString instId = secId.isEmpty()
                               ? QStringLiteral("seismic_section:%1").arg(suffix)
                               : QStringLiteral("seismic_section:%1:%2").arg(secId, suffix);
    auto *view = new SeismicSectionView(instId, m_controller.data(), parent);
    view->setLinkageChannel(request.linkageChannel);
    if (m_hooks.linkageHub) view->setLinkageHub(m_hooks.linkageHub);
    if (m_hooks.isReadOnly) view->setReadOnly(m_hooks.isReadOnly());
    if (m_hooks.onViewCreated) m_hooks.onViewCreated(view);
    if (m_hooks.loadSectionData) view->setSectionLoader(m_hooks.loadSectionData);
    if (!secId.isEmpty()) {
      view->bindSectionId(secId);
    } else if (view->canvas()) {
      view->canvas()->setNoDataReason(QCoreApplication::translate(
          "SeismicSectionView",
          "尚未选择地震剖面：在平面图点击「绘制剖面」或在「工区数据」双击剖面"));
    }
    if (m_hooks.jumpToIntersection) QObject::connect(view, &SeismicSectionView::intersectionJumpRequested, view, m_hooks.jumpToIntersection);
    if (m_hooks.projectTo3D) QObject::connect(view, &SeismicSectionView::projectTo3DRequested, view, m_hooks.projectTo3D);
    if (m_hooks.exportPresentation) QObject::connect(view, &SeismicSectionView::exportPresentationRequested, view, m_hooks.exportPresentation);
    if (m_hooks.markAsEvidence) QObject::connect(view, &SeismicSectionView::markAsEvidenceRequested, view, m_hooks.markAsEvidence);
    if (m_hooks.addMarkerAsSource) {
      QObject::connect(view, &SeismicSectionView::addMarkerAsSourceRequested, view,
                       m_hooks.addMarkerAsSource);
    }
    return paleo::Result<IPaleoView *>::ok(view);
  }

private:
  ViewTypeDescriptor m_desc;
  QPointer<SeismicSectionObjectController> m_controller;
  SeismicSectionViewFactoryHooks m_hooks;
};

} // namespace

SeismicSectionView::SeismicSectionView(const QString &instanceId,
                                       SeismicSectionObjectController *controller,
                                       QWidget *parent)
    : QWidget(parent),
      m_instanceId(instanceId),
      m_controller(controller),
      m_undoStack(new QUndoStack(this)),
      m_editSession(std::make_unique<SeismicViewEditSession>(m_undoStack)) {
  setObjectName(QStringLiteral("seismicSectionView"));
  setMinimumWidth(0);

  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);

  buildToolbar();
  m_canvas = new SeismicSectionCanvas(this);
  m_canvas->setObjectName(QStringLiteral("seismicSectionViewCanvas"));
  root->addWidget(m_canvas, 1);

  connect(m_undoStack, &QUndoStack::cleanChanged, this, [this](bool clean) {
    emit dirtyStateChanged(!clean);
  });
  connect(m_undoStack, &QUndoStack::canUndoChanged, m_btnUndo,
          [this](bool can) { m_btnUndo->setEnabled(!m_readOnly && can); m_btnUndo->setToolTip(sectionHistoryTip(m_readOnly, can, true)); });
  connect(m_undoStack, &QUndoStack::canRedoChanged, m_btnRedo,
          [this](bool can) { m_btnRedo->setEnabled(!m_readOnly && can); m_btnRedo->setToolTip(sectionHistoryTip(m_readOnly, can, false)); });
  m_btnUndo->setEnabled(false);
  m_btnRedo->setEnabled(false);

  wireCanvasAndController();
}

SeismicSectionView::~SeismicSectionView() {
  if (m_linkageHub) {
    m_linkageHub->unregisterView(m_instanceId);
  }
}

void SeismicSectionView::setLinkageHub(ViewLinkageHub *hub) {
  if (m_linkageHub == hub) return;
  if (m_linkageHub) {
    m_linkageHub->unregisterView(m_instanceId);
  }
  m_linkageHub = hub;
  if (m_linkageHub) {
    m_linkageHub->registerView(
        m_instanceId, m_channel,
        ViewCapability::SupportsCursorSync | ViewCapability::SupportsDepthTimeSync |
            ViewCapability::SupportsStratigraphicContext,
        [this](const ViewLinkageEvent &ev) { onLinkageEvent(ev); });
    publishCompanionFootprints();
  }
}

void SeismicSectionView::buildToolbar() {
  const auto &tok = PaleoTheme::tokens();
  auto *bar = new QWidget(this);
  m_toolbar = bar;
  bar->setObjectName(QStringLiteral("seismicSectionViewToolbar"));
  PaleoTheme::applyThemedStyleSheet(bar, [] {
    const auto &t = PaleoTheme::tokens();
    return QStringLiteral("QWidget { background: %1; border-bottom: 1px solid %2; }")
        .arg(t.surface.name(), t.border.name());
  });
  auto *lay = new QHBoxLayout(bar);
  lay->setContentsMargins(tok.spacingXs, tok.spacingXs, tok.spacingXs, tok.spacingXs);
  lay->setSpacing(std::max(2, tok.spacingXs / 2));

  m_btnZoomIn = makeCompactBtn(bar, QStringLiteral("ssvZoomIn"), QStringLiteral("+"));
  m_btnZoomIn->setToolTip(tr("放大"));
  m_btnZoomOut = makeCompactBtn(bar, QStringLiteral("ssvZoomOut"), QStringLiteral("−"));
  m_btnZoomOut->setToolTip(tr("缩小"));
  m_btnFit = makeCompactBtn(bar, QStringLiteral("ssvFit"), tr("适应"));
  lay->addWidget(m_btnZoomIn);
  lay->addWidget(m_btnZoomOut);
  lay->addWidget(m_btnFit);

  m_cboColorMap = new QComboBox(bar);
  m_cboColorMap->setObjectName(QStringLiteral("ssvColorMap"));
  m_cboColorMap->addItems({tr("红白蓝"), tr("灰度"), tr("彩虹"), tr("蓝白红"),
                           tr("黑白蓝"), tr("红白黑"), tr("绿白品红"), tr("青白橙")});
  m_cboColorMap->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_cboColorMap->setMinimumContentsLength(3);
  lay->addWidget(m_cboColorMap);

  m_cboDisplayMode = new QComboBox(bar);
  m_cboDisplayMode->setObjectName(QStringLiteral("ssvDisplayMode"));
  m_cboDisplayMode->addItems({tr("密度"), tr("波形"), tr("混合")});
  m_cboDisplayMode->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_cboDisplayMode->setMinimumContentsLength(2);
  lay->addWidget(m_cboDisplayMode);

  m_btnPointMode = makeCompactBtn(bar, QStringLiteral("ssvPointMode"), tr("标点"), true);
  m_btnPointMode->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionCapturePoint.svg")));
  m_btnPointMode->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  m_btnPointMode->setToolTip(tr("点位标注（单击剖面落点，自动投影到平面图）"));
  m_btnZoneMode = makeCompactBtn(bar, QStringLiteral("ssvZoneMode"), tr("标区"), true);
  m_btnZoneMode->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionCapturePolygon.svg")));
  m_btnZoneMode->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  m_btnZoneMode->setToolTip(tr("区间标注（拖曳框选剖面区间）"));
  lay->addWidget(m_btnPointMode);
  lay->addWidget(m_btnZoneMode);

  m_btnUndo = makeCompactBtn(bar, QStringLiteral("ssvUndo"), QStringLiteral("↩"));
  m_btnUndo->setToolTip(sectionHistoryTip(m_readOnly, m_undoStack && m_undoStack->canUndo(), true));
  m_btnRedo = makeCompactBtn(bar, QStringLiteral("ssvRedo"), QStringLiteral("↪"));
  m_btnRedo->setToolTip(sectionHistoryTip(m_readOnly, m_undoStack && m_undoStack->canRedo(), false));
  lay->addWidget(m_btnUndo);
  lay->addWidget(m_btnRedo);

  lay->addStretch(1);

  m_btnMore = makeCompactBtn(bar, QStringLiteral("ssvMore"), tr("更多"));
  m_btnMore->setPopupMode(QToolButton::InstantPopup);
  auto *moreMenu = new QMenu(m_btnMore);
  auto *gainHost = new QWidget(moreMenu);
  auto *gainLay = new QHBoxLayout(gainHost);
  gainLay->setContentsMargins(tok.spacingSm, tok.spacingXs, tok.spacingSm, tok.spacingXs);
  gainLay->addWidget(new QLabel(tr("增益："), gainHost));
  m_spinGain = new QDoubleSpinBox(gainHost);
  m_spinGain->setRange(0.1, 5.0);
  m_spinGain->setSingleStep(0.1);
  m_spinGain->setValue(1.0);
  m_spinGain->setSuffix(QStringLiteral("x"));
  gainLay->addWidget(m_spinGain);
  auto *gainAct = new QWidgetAction(moreMenu);
  gainAct->setDefaultWidget(gainHost);
  moreMenu->addAction(gainAct);
  moreMenu->addSeparator();
  auto *actWells = moreMenu->addAction(tr("显示井轨迹"));
  actWells->setCheckable(true);
  actWells->setChecked(true);
  auto *actTops = moreMenu->addAction(tr("显示地层分层"));
  actTops->setCheckable(true);
  actTops->setChecked(true);
  auto *actHorizons = moreMenu->addAction(tr("显示地震层位"));
  actHorizons->setCheckable(true);
  actHorizons->setChecked(false);
  moreMenu->addSeparator();
  auto *actProject3D = moreMenu->addAction(tr("投影到 3D 幕帘"));
  auto *actExportPres = moreMenu->addAction(tr("汇报导出 (PNG/SVG/PDF)…"));
  m_btnMore->setMenu(moreMenu);
  lay->addWidget(m_btnMore);

  connect(actProject3D, &QAction::triggered, this, [this] {
    if (!m_sectionId.isEmpty()) emit projectTo3DRequested(m_sectionId);
  });
  connect(actExportPres, &QAction::triggered, this, [this] {
    if (!m_sectionId.isEmpty()) emit exportPresentationRequested(m_sectionId);
  });

  connect(actWells, &QAction::toggled, this, [this](bool on) {
    if (m_canvas) m_canvas->setShowWells(on);
  });
  connect(actTops, &QAction::toggled, this, [this](bool on) {
    if (m_canvas) m_canvas->setShowFormationTops(on);
  });
  connect(actHorizons, &QAction::toggled, this, [this](bool on) {
    if (m_canvas) m_canvas->setHorizonOverlaysVisible(on);
  });

  if (auto *root = qobject_cast<QVBoxLayout *>(layout())) {
    root->addWidget(bar);
  }
}

void SeismicSectionView::wireCanvasAndController() {
  connect(m_btnZoomIn, &QToolButton::clicked, m_canvas, &SeismicSectionCanvas::zoomIn);
  connect(m_btnZoomOut, &QToolButton::clicked, m_canvas, &SeismicSectionCanvas::zoomOut);
  connect(m_btnFit, &QToolButton::clicked, m_canvas, &SeismicSectionCanvas::fitToWindow);
  connect(m_cboColorMap, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
    m_canvas->setColorMap(static_cast<SectionColorMapType>(idx));
  });
  connect(m_cboDisplayMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
    m_canvas->setDisplayMode(static_cast<SectionDisplayMode>(idx));
  });
  connect(m_spinGain, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, [this](double v) {
    m_canvas->setGain(static_cast<float>(v));
  });
  connect(m_btnUndo, &QToolButton::clicked, m_undoStack, &QUndoStack::undo);
  connect(m_btnRedo, &QToolButton::clicked, m_undoStack, &QUndoStack::redo);

  connect(m_btnPointMode, &QToolButton::toggled, this, [this](bool on) {
    if (m_readOnly && on) { m_btnPointMode->setChecked(false); return; }
    if (on) m_btnZoneMode->setChecked(false);
    m_canvas->setPickMode(on ? SectionPickMode::PointMarker : SectionPickMode::None);
    m_canvas->syncCornerAnnotationState(!m_sectionId.isEmpty(), m_readOnly, on, m_btnZoneMode->isChecked());
  });
  connect(m_btnZoneMode, &QToolButton::toggled, this, [this](bool on) {
    if (m_readOnly && on) { m_btnZoneMode->setChecked(false); return; }
    if (on) m_btnPointMode->setChecked(false);
    m_canvas->setPickMode(on ? SectionPickMode::ZoneBox : SectionPickMode::None);
    m_canvas->syncCornerAnnotationState(!m_sectionId.isEmpty(), m_readOnly, m_btnPointMode->isChecked(), on);
  });
  connect(m_canvas, &SeismicSectionCanvas::cornerPointModeToggled, m_btnPointMode, &QToolButton::setChecked);
  connect(m_canvas, &SeismicSectionCanvas::cornerZoneModeToggled, m_btnZoneMode, &QToolButton::setChecked);
  connect(m_canvas, &SeismicSectionCanvas::blankContextRequested, this,
          [this](double tf, double twt, double dep, double mx, double my, const QPoint &gp) {
            QMenu menu(this);
            QAction *add = menu.addAction(PaleoIcons::qgisTheme(QStringLiteral("mActionCapturePoint.svg")), tr("在此添加标注点…"));
            add->setEnabled(!m_readOnly);
            connect(add, &QAction::triggered, this, [this, tf, twt, dep, mx, my] { handlePointMarkerPlaced(0, tf, twt, dep, mx, my); });
            QAction *pm = menu.addAction(tr("点位标注模式")); pm->setCheckable(true); pm->setChecked(m_btnPointMode->isChecked()); pm->setEnabled(!m_readOnly);
            connect(pm, &QAction::triggered, m_btnPointMode, &QToolButton::setChecked);
            QAction *zm = menu.addAction(tr("区间标注模式")); zm->setCheckable(true); zm->setChecked(m_btnZoneMode->isChecked()); zm->setEnabled(!m_readOnly);
            connect(zm, &QAction::triggered, m_btnZoneMode, &QToolButton::setChecked);
            menu.exec(gp);
          });

  connect(m_canvas, &SeismicSectionCanvas::pointMarkerPlaced,
          this, &SeismicSectionView::handlePointMarkerPlaced);
  connect(m_canvas, &SeismicSectionCanvas::pointMarkerMoved,
          this, &SeismicSectionView::handlePointMarkerMoved);
  connect(m_canvas, &SeismicSectionCanvas::pointMarkerContextRequested,
          this, &SeismicSectionView::handlePointMarkerContextMenu);
  connect(m_canvas, &SeismicSectionCanvas::pointMarkerClicked, this, [this](const QString &markerId) {
    if (m_controller && !m_sectionId.isEmpty()) {
      m_controller->selectMarker(m_sectionId, markerId);
      emit markerLocateRequested(m_sectionId, markerId);
    }
  });
  connect(m_canvas, &SeismicSectionCanvas::zoneAnnotationPlaced,
          this, &SeismicSectionView::handleZonePlaced);
  connect(m_canvas, &SeismicSectionCanvas::zoneAnnotationClicked, this, [this](const QString &zoneId) {
    if (m_controller && !m_sectionId.isEmpty()) m_controller->selectZone(m_sectionId, zoneId);
  });
  connect(m_canvas, &SeismicSectionCanvas::intersectionLineClicked,
          this, &SeismicSectionView::intersectionJumpRequested);

  connect(m_canvas, &SeismicSectionCanvas::traceHovered, this,
          [this](int traceIdx, double twtMs, double depthM, float amp, double mapX, double mapY) {
            const double frac = m_canvas->traceCount() > 1
                                    ? double(traceIdx) / double(m_canvas->traceCount() - 1)
                                    : 0.0;
            const double distM = frac * m_canvas->totalDistanceM();
            m_statusReadout.cursorText =
                tr("道 %1 · %2 m · TWT %3 ms · %4 · (%5, %6)")
                    .arg(traceIdx)
                    .arg(QString::number(distM, 'f', 0))
                    .arg(QString::number(twtMs, 'f', 1))
                    .arg(QString::number(amp, 'f', 3))
                    .arg(std::isfinite(mapX) ? QString::number(mapX, 'f', 1) : QStringLiteral("—"))
                    .arg(std::isfinite(mapY) ? QString::number(mapY, 'f', 1) : QStringLiteral("—"));
            Q_UNUSED(depthM);
            emit statusReadoutChanged(m_statusReadout);
            if (m_channel != LinkageChannel::None) {
              if (m_linkageHub) {
                ViewLinkageEvent ev;
                ev.kind = LinkageEventKind::SpatialCursor;
                ev.channel = m_channel;
                ev.originViewId = m_instanceId;
                ev.cursorVisible = true;
                ev.worldX = mapX;
                ev.worldY = mapY;
                ev.sectionId = m_sectionId;
                ev.traceFraction = frac;
                ev.twtMs = twtMs;
                ev.hasTwtMs = true;
                m_linkageHub->publish(ev);
              } else if (m_controller) {
                m_controller->onSectionCursorMoved(frac, twtMs, mapX, mapY);
              }
            }
          });
  connect(m_canvas, &SeismicSectionCanvas::traceHoverLeft, this, [this] {
    if (m_channel == LinkageChannel::None) return;
    if (m_linkageHub) {
      ViewLinkageEvent ev;
      ev.kind = LinkageEventKind::SpatialCursor;
      ev.channel = m_channel;
      ev.originViewId = m_instanceId;
      ev.cursorVisible = false;
      ev.sectionId = m_sectionId;
      m_linkageHub->publish(ev);
    } else if (m_controller) {
      m_controller->onSectionCursorLeft();
    }
  });

  if (m_controller) {
    connect(m_controller, &SeismicSectionObjectController::collectionChanged,
            this, &SeismicSectionView::syncFromController);
    connect(m_controller, &SeismicSectionObjectController::sectionUpdated,
            this, &SeismicSectionView::syncFromController);
    connect(m_controller, &SeismicSectionObjectController::activeMarkerChanged,
            this, &SeismicSectionView::syncFromController);
    connect(m_controller, &SeismicSectionObjectController::activeZoneChanged,
            this, &SeismicSectionView::syncFromController);
    connect(m_controller, &SeismicSectionObjectController::activeSectionChanged,
            this, [this](const QString &) { publishCompanionFootprints(); });
  }
}

void SeismicSectionView::setSectionLoader(
    std::function<void(SeismicSectionView *, const paleo::seismicobj::SeismicSectionObject &)> loader) {
  m_sectionLoader = std::move(loader);
}

void SeismicSectionView::bindSectionId(const QString &sectionId) {
  if (m_sectionId == sectionId) return;
  m_sectionId = sectionId;
  syncFromController();
  if (m_canvas)
    m_canvas->syncCornerAnnotationState(!m_sectionId.isEmpty(), m_readOnly,
      m_btnPointMode && m_btnPointMode->isChecked(), m_btnZoneMode && m_btnZoneMode->isChecked());
  if (m_sectionLoader && m_controller && !m_sectionId.isEmpty()) {
    if (const auto *sec = m_controller->sectionById(m_sectionId)) m_sectionLoader(this, *sec);
  }
  emit titleChanged(title());
}

void SeismicSectionView::publishCompanionFootprints() {
  if (!m_linkageHub) return;
  const auto *sec = (m_controller && !m_sectionId.isEmpty())
                        ? m_controller->sectionById(m_sectionId)
                        : nullptr;
  if (!sec) {
    m_linkageHub->clearViewFootprints(m_instanceId);
    return;
  }

  if (!sec->planar.isValid() || !sec->planar.visibleOnMap) {
    m_linkageHub->removeFootprint(m_instanceId, QStringLiteral("section_line"));
  } else {
    QVector<QPointF> lineVerts;
    lineVerts.reserve(sec->planar.polyline.size());
    for (const auto &pt : sec->planar.polyline) {
      if (std::isfinite(pt.first) && std::isfinite(pt.second)) {
        lineVerts.append(QPointF(pt.first, pt.second));
      }
    }
    if (lineVerts.size() >= 2) {
      const CompanionVisualState vState =
          (m_controller && m_controller->activeSectionId() == sec->id)
              ? CompanionVisualState::Active
              : CompanionVisualState::OpenInactive;
      SpatialCompanionFootprint lineFp;
      lineFp.viewInstanceId = m_instanceId;
      lineFp.footprintId = QStringLiteral("section_line");
      lineFp.objectRef = {QString::fromLatin1(DataItemKinds::kSeismicSectionObject), sec->id, {}, {}};
      lineFp.visualState = vState;
      lineFp.title = tr("地震剖面 · %1").arg(sec->name);
      lineFp.sourceViewType = QString::fromLatin1(ViewTypeIds::kSeismicSection);
      lineFp.channel = m_channel;
      lineFp.geometryKind = CompanionGeometryKind::Polyline;
      lineFp.crsWktOrAuthId = sec->planar.crs;
      lineFp.strokeWidthMm = 1.1;
      lineFp.snappable = true;
      CompanionFeature lineFeat;
      lineFeat.featureKey = sec->id;
      const QString baseLbl = sec->lineCode.isEmpty() ? sec->name : sec->lineCode;
      lineFeat.label = (!sec->planar.startLabel.isEmpty() && !sec->planar.endLabel.isEmpty())
                           ? QStringLiteral("%1 (%2-%3)").arg(baseLbl, sec->planar.startLabel, sec->planar.endLabel)
                           : baseLbl;
      lineFeat.vertices = std::move(lineVerts);
      lineFeat.role = QStringLiteral("seismic_section_line");
      lineFeat.attributes.insert(QStringLiteral("sectionId"), sec->id);
      lineFeat.attributes.insert(QStringLiteral("sectionName"), sec->name);
      lineFeat.attributes.insert(QStringLiteral("lineCode"), sec->lineCode);
      lineFp.features.append(std::move(lineFeat));
      m_linkageHub->publishFootprint(lineFp);
    } else {
      m_linkageHub->removeFootprint(m_instanceId, QStringLiteral("section_line"));
    }
  }

  QVector<CompanionFeature> mkFeatures;
  for (const auto &mk : sec->markers) {
    if (!mk.visible) continue;
    double mx = mk.mapX;
    double my = mk.mapY;
    if (!(std::isfinite(mx) && std::isfinite(my))) {
      if (!sec->planar.pointAtFraction(mk.traceFrac, &mx, &my)) continue;
    }
    if (!(std::isfinite(mx) && std::isfinite(my))) continue;
    CompanionFeature f;
    f.featureKey = mk.id;
    f.label = mk.name;
    f.vertices = {QPointF(mx, my)};
    f.role = QStringLiteral("seismic_marker");
    f.attributes.insert(QStringLiteral("sectionId"), sec->id);
    f.attributes.insert(QStringLiteral("sectionName"), sec->name);
    f.attributes.insert(QStringLiteral("markerId"), mk.id);
    f.attributes.insert(QStringLiteral("markerName"), mk.name);
    f.attributes.insert(QStringLiteral("category"), mk.category);
    f.attributes.insert(QStringLiteral("traceFrac"), mk.traceFrac);
    f.attributes.insert(QStringLiteral("twtMs"), mk.twtMs);
    if (std::isfinite(mk.depthM)) f.attributes.insert(QStringLiteral("depthM"), mk.depthM);
    f.attributes.insert(QStringLiteral("unitId"), mk.strat.unitId);
    f.attributes.insert(QStringLiteral("unitPath"), mk.strat.unitPath);
    f.attributes.insert(QStringLiteral("stratumName"), mk.stratumName);
    f.attributes.insert(QStringLiteral("wellId"), mk.wellId);
    mkFeatures.append(std::move(f));
  }
  if (!mkFeatures.isEmpty()) {
    SpatialCompanionFootprint mkFp;
    mkFp.viewInstanceId = m_instanceId;
    mkFp.footprintId = QStringLiteral("section_markers");
    mkFp.objectRef = {QString::fromLatin1(DataItemKinds::kSeismicSectionObject), sec->id, {}, {}};
    mkFp.visualState = (m_controller && m_controller->activeSectionId() == sec->id)
                           ? CompanionVisualState::Active : CompanionVisualState::OpenInactive;
    mkFp.title = tr("剖面标注点 · %1").arg(sec->name);
    mkFp.sourceViewType = QString::fromLatin1(ViewTypeIds::kSeismicSection);
    mkFp.channel = m_channel;
    mkFp.geometryKind = CompanionGeometryKind::Point;
    mkFp.crsWktOrAuthId = sec->planar.crs;
    mkFp.snappable = true;
    mkFp.features = std::move(mkFeatures);
    m_linkageHub->publishFootprint(mkFp);
  } else {
    m_linkageHub->removeFootprint(m_instanceId, QStringLiteral("section_markers"));
  }
}

void SeismicSectionView::syncFromController() {
  if (!m_controller || !m_canvas) return;
  const auto *sec = m_controller->sectionById(m_sectionId);
  if (!sec) {
    m_canvas->setPointMarkerOverlays({});
    m_canvas->setZoneOverlays({});
    m_canvas->setIntersectionOverlays({});
    publishCompanionFootprints();
    return;
  }

  const QString activeMarker =
      m_controller->activeSectionId() == m_sectionId ? m_controller->activeMarkerId() : QString();
  QVector<SeismicSectionCanvas::SectionPointMarkerDisplay> markers;
  markers.reserve(sec->markers.size());
  for (const auto &m : sec->markers) {
    markers.append({m.id, m.name, m.category, m.traceFrac, m.twtMs,
                    QColor(m.colorHex), !activeMarker.isEmpty() && m.id == activeMarker,
                    m.visible, m.symbolShape, m.note});
  }
  m_canvas->setPointMarkerOverlays(markers);

  const QString activeZone =
      m_controller->activeSectionId() == m_sectionId ? m_controller->activeZoneId() : QString();
  QVector<SeismicSectionCanvas::SectionZoneDisplay> zones;
  zones.reserve(sec->zones.size());
  for (const auto &z : sec->zones) {
    zones.append({z.id, z.name, z.category, z.startFrac, z.endFrac, z.topTwtMs, z.bottomTwtMs,
                  QColor(z.colorHex), z.note, !activeZone.isEmpty() && z.id == activeZone, z.visible});
  }
  m_canvas->setZoneOverlays(zones);

  const auto hits = m_controller->intersectionsForSection(m_sectionId, true);
  QVector<SeismicSectionCanvas::SectionIntersectionDisplay> inters;
  inters.reserve(hits.size());
  for (const auto &h : hits) {
    inters.append({h.otherSectionId,
                   h.otherLineCode.isEmpty() ? h.otherSectionName : h.otherLineCode,
                   h.thisFrac, h.otherFrac, formatTieSummary(h)});
  }
  m_canvas->setIntersectionOverlays(inters);
  publishCompanionFootprints();
}

bool SeismicSectionView::applySectionSnapshotEdit(const QString &label,
                                                  const SeismicSectionObject &before,
                                                  const SeismicSectionObject &after) {
  if (m_readOnly || !m_controller || !m_undoStack) return false;
  const auto saved = m_controller->applySectionSnapshot(after, QString(), true);
  if (!saved) {
    PaleoNotify::warning(this, tr("剖面标注未写入"),
                         saved.message().isEmpty() ? tr("剖面标注没有写入工程") : saved.message());
    return false;
  }
  m_undoStack->push(new SectionSnapshotUndoCommand(
      m_controller, this, before, after, label, true));
  return true;
}

void SeismicSectionView::handlePointMarkerPlaced(int traceCol, double traceFrac, double twtMs,
                                                 double depthM, double mapX, double mapY) {
  if (m_readOnly || !m_controller || m_sectionId.isEmpty()) return;
  const auto *existing = m_controller->sectionById(m_sectionId);
  if (!existing) return;
  const SeismicSectionObject before = *existing;
  SeismicSectionObject after = before;
  SectionPointMarker mk;
  mk.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  mk.name = tr("标注点 %1").arg(after.markers.size() + 1);
  mk.category = tr("亮点");
  mk.tracePos = traceCol;
  mk.traceFrac = traceFrac;
  mk.twtMs = twtMs;
  mk.depthM = depthM;
  mk.mapX = mapX;
  mk.mapY = mapY;
  normalizeMarkerCoords(after, mk);
  after.markers.append(mk);
  if (applySectionSnapshotEdit(tr("添加点位 %1").arg(mk.name), before, after))
    m_controller->selectMarker(m_sectionId, mk.id);
}

void SeismicSectionView::handlePointMarkerMoved(const QString &markerId, double traceFrac,
                                                double twtMs, double depthM, double mapX, double mapY) {
  if (m_readOnly || !m_controller || m_sectionId.isEmpty()) return;
  const auto *existing = m_controller->sectionById(m_sectionId);
  if (!existing) return;
  const SeismicSectionObject before = *existing;
  SeismicSectionObject after = before;
  auto *mk = after.findMarker(markerId);
  if (!mk) return;
  mk->traceFrac = traceFrac;
  mk->twtMs = twtMs;
  mk->depthM = depthM;
  mk->mapX = mapX;
  mk->mapY = mapY;
  normalizeMarkerCoords(after, *mk);
  applySectionSnapshotEdit(tr("移动点位 %1").arg(mk->name), before, after);
}

void SeismicSectionView::handlePointMarkerContextMenu(const QString &markerId,
                                                      const QPoint &globalPos) {
  if (!m_controller || m_sectionId.isEmpty()) return;
  const auto *existing = m_controller->sectionById(m_sectionId);
  if (!existing) return;
  const auto *mk = existing->findMarker(markerId);
  if (!mk) return;
  const SeismicSectionObject before = *existing;

  QMenu menu(this);
  auto *locAct = menu.addAction(tr("在平面图定位"));
  connect(locAct, &QAction::triggered, this, [this, markerId] {
    if (m_controller) m_controller->locateMarker(m_sectionId, markerId);
  });
  auto *evAct = menu.addAction(tr("记为解释证据"));
  evAct->setEnabled(!m_readOnly);
  if (m_readOnly) evAct->setToolTip(tr("只读工程不允许修改证据挂接"));
  connect(evAct, &QAction::triggered, this, [this, markerId] {
    emit markAsEvidenceRequested(m_sectionId, markerId);
  });
  auto *srcAct = menu.addAction(tr("添加为源汇系统「源」…"));
  srcAct->setEnabled(!m_readOnly);
  if (m_readOnly) srcAct->setToolTip(tr("只读工程不允许添加源汇源点"));
  connect(srcAct, &QAction::triggered, this, [this, markerId] {
    emit addMarkerAsSourceRequested(m_sectionId, markerId);
  });
  auto *editAct = menu.addAction(tr("编辑标注详情…"));
  editAct->setEnabled(!m_readOnly);
  if (m_readOnly) editAct->setToolTip(tr("只读工程不允许编辑标注"));
  connect(editAct, &QAction::triggered, this, [this, before, markerId] {
    if (m_readOnly) return;
    const auto *seed = before.findMarker(markerId);
    if (!seed) return;
    QStringList strata;
    for (const auto &s : before.strata) strata << s.name;
    paleo::seismicobj::SectionPointMarkerEditDialog dlg(*seed, strata, this);
    if (dlg.exec() != QDialog::Accepted) return;
    SeismicSectionObject after = before;
    if (auto *target = after.findMarker(markerId)) *target = dlg.result();
    applySectionSnapshotEdit(tr("编辑点位"), before, after);
  });
  auto *delAct = menu.addAction(tr("删除标注"));
  delAct->setEnabled(!m_readOnly);
  if (m_readOnly) delAct->setToolTip(tr("只读工程不允许删除标注"));
  connect(delAct, &QAction::triggered, this, [this, before, markerId] {
    if (m_readOnly) return;
    SeismicSectionObject after = before;
    for (int i = 0; i < after.markers.size(); ++i) {
      if (after.markers.at(i).id == markerId) {
        after.markers.removeAt(i);
        break;
      }
    }
    applySectionSnapshotEdit(tr("删除点位"), before, after);
  });
  menu.exec(globalPos);
}

void SeismicSectionView::handleZonePlaced(double startFrac, double endFrac,
                                          double topTwtMs, double bottomTwtMs) {
  if (m_readOnly || !m_controller || m_sectionId.isEmpty()) return;
  const auto *existing = m_controller->sectionById(m_sectionId);
  if (!existing) return;
  const SeismicSectionObject before = *existing;
  SeismicSectionObject after = before;
  SectionZoneAnnotation z;
  z.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  z.name = tr("异常带 %1").arg(after.zones.size() + 1);
  z.startFrac = startFrac;
  z.endFrac = endFrac;
  z.topTwtMs = topTwtMs;
  z.bottomTwtMs = bottomTwtMs;
  after.zones.append(z.normalized());
  if (applySectionSnapshotEdit(tr("添加区间 %1").arg(z.name), before, after))
    m_controller->selectZone(m_sectionId, z.id);
}

QString SeismicSectionView::viewTypeId() const {
  return QString::fromLatin1(ViewTypeIds::kSeismicSection);
}

DataItemRef SeismicSectionView::primaryItem() const {
  if (m_sectionId.isEmpty()) return {};
  return {QString::fromLatin1(DataItemKinds::kSeismicSectionObject), m_sectionId, {}, {}};
}

paleo::VoidResult SeismicSectionView::bindPrimary(const DataItemRef &item) {
  if (item.kind == QLatin1String(DataItemKinds::kSeismicSectionObject)) {
    bindSectionId(item.id);
  }
  return paleo::VoidResult::ok({});
}

QString SeismicSectionView::title() const {
  if (m_controller && !m_sectionId.isEmpty()) {
    if (const auto *sec = m_controller->sectionById(m_sectionId)) {
      return sec->lineCode.isEmpty() ? sec->name
                                     : QStringLiteral("%1 (%2)").arg(sec->name, sec->lineCode);
    }
  }
  return tr("地震剖面");
}

bool SeismicSectionView::isDirty() const {
  return m_editSession && m_editSession->isDirty();
}

void SeismicSectionView::setEmbeddedToolbarVisible(bool visible) {
  if (m_toolbar)
    m_toolbar->setVisible(visible);
}

bool SeismicSectionView::isEmbeddedToolbarVisible() const {
  return m_toolbar && !m_toolbar->isHidden();
}

QWidget *SeismicSectionView::createContextToolWidget(QWidget *parent) {
  auto *host = new QWidget(parent);
  host->setObjectName(QStringLiteral("seismicSectionContextTools.") + m_instanceId);
  auto *lay = new QHBoxLayout(host);
  lay->setContentsMargins(0, 0, 0, 0);
  lay->setSpacing(PaleoTheme::tokens().spacingXs);
  auto addBtn = [host, lay](const QString &name, const QString &text, const QString &tip, bool checkable = false) {
    auto *b = new QToolButton(host);
    b->setObjectName(name); b->setText(text); b->setToolTip(tip);
    b->setAutoRaise(true); b->setCheckable(checkable); b->setFixedHeight(24); b->setFocusPolicy(Qt::TabFocus);
    lay->addWidget(b); return b;
  };
  auto mirrorCombo = [host, lay](const QString &name, int minChars, QComboBox *src) {
    auto *c = new QComboBox(host);
    c->setObjectName(name); c->setFixedHeight(24);
    c->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon); c->setMinimumContentsLength(minChars);
    if (src) {
      for (int i = 0; i < src->count(); ++i) c->addItem(src->itemText(i));
      c->setCurrentIndex(src->currentIndex());
      connect(c, QOverload<int>::of(&QComboBox::currentIndexChanged), src, &QComboBox::setCurrentIndex);
      connect(src, QOverload<int>::of(&QComboBox::currentIndexChanged), c, &QComboBox::setCurrentIndex);
    }
    lay->addWidget(c); return c;
  };
  auto mirrorToggle = [](QToolButton *dst, QToolButton *src) {
    if (!src) return;
    dst->setChecked(src->isChecked()); dst->setEnabled(src->isEnabled());
    connect(dst, &QToolButton::toggled, src, &QToolButton::setChecked);
    connect(src, &QToolButton::toggled, dst, &QToolButton::setChecked);
  };
  QPointer<SeismicSectionView> self(this);
  connect(addBtn(QStringLiteral("ssvCtxZoomIn"), QStringLiteral("+"), tr("放大")), &QToolButton::clicked, host, [self] { if (self && self->m_canvas) self->m_canvas->zoomIn(); });
  connect(addBtn(QStringLiteral("ssvCtxZoomOut"), QStringLiteral("−"), tr("缩小")), &QToolButton::clicked, host, [self] { if (self && self->m_canvas) self->m_canvas->zoomOut(); });
  connect(addBtn(QStringLiteral("ssvCtxFit"), tr("适应"), tr("适应窗口")), &QToolButton::clicked, host, [self] { if (self && self->m_canvas) self->m_canvas->fitToWindow(); });
  mirrorCombo(QStringLiteral("ssvCtxColorMap"), 3, m_cboColorMap);
  mirrorCombo(QStringLiteral("ssvCtxDisplayMode"), 2, m_cboDisplayMode);
  auto *sep = new QFrame(host); sep->setFrameShape(QFrame::VLine); sep->setFixedHeight(16); lay->addWidget(sep);
  auto *ptBtn = addBtn(QStringLiteral("ssvCtxPointMode"), tr("标点"), tr("点位标注（单击剖面落点，自动投影到平面图）"), true);
  ptBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionCapturePoint.svg"))); ptBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  auto *znBtn = addBtn(QStringLiteral("ssvCtxZoneMode"), tr("标区"), tr("区间标注（拖曳框选剖面区间）"), true);
  znBtn->setIcon(PaleoIcons::qgisTheme(QStringLiteral("mActionCapturePolygon.svg"))); znBtn->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
  mirrorToggle(ptBtn, m_btnPointMode);
  mirrorToggle(znBtn, m_btnZoneMode);
  auto *undoBtn = addBtn(QStringLiteral("ssvCtxUndo"), QStringLiteral("↩"), sectionHistoryTip(m_readOnly, m_undoStack && m_undoStack->canUndo(), true));
  auto *redoBtn = addBtn(QStringLiteral("ssvCtxRedo"), QStringLiteral("↪"), sectionHistoryTip(m_readOnly, m_undoStack && m_undoStack->canRedo(), false));
  if (m_undoStack) {
    undoBtn->setEnabled(!m_readOnly && m_undoStack->canUndo());
    redoBtn->setEnabled(!m_readOnly && m_undoStack->canRedo());
    connect(undoBtn, &QToolButton::clicked, m_undoStack, &QUndoStack::undo);
    connect(redoBtn, &QToolButton::clicked, m_undoStack, &QUndoStack::redo);
    connect(m_undoStack, &QUndoStack::canUndoChanged, undoBtn, [self, undoBtn](bool can) {
      undoBtn->setEnabled(self && !self->m_readOnly && can); if (self) undoBtn->setToolTip(sectionHistoryTip(self->m_readOnly, can, true)); });
    connect(m_undoStack, &QUndoStack::canRedoChanged, redoBtn, [self, redoBtn](bool can) {
      redoBtn->setEnabled(self && !self->m_readOnly && can); if (self) redoBtn->setToolTip(sectionHistoryTip(self->m_readOnly, can, false)); });
  }
  connect(this, &SeismicSectionView::readOnlyChanged, host, [self, ptBtn, znBtn, undoBtn, redoBtn](bool ro) {
    const QString roReason = tr("只读工程不允许编辑剖面标注");
    auto syncToggle = [&](QToolButton *btn, const QString &tip) {
      if (ro) { const QSignalBlocker b(btn); btn->setChecked(false); }
      btn->setEnabled(!ro); btn->setToolTip(ro ? roReason : tip);
    };
    syncToggle(ptBtn, tr("点位标注"));
    syncToggle(znBtn, tr("区间标注"));
    undoBtn->setEnabled(!ro && self && self->m_undoStack && self->m_undoStack->canUndo());
    if (self) undoBtn->setToolTip(sectionHistoryTip(ro, self->m_undoStack && self->m_undoStack->canUndo(), true));
    redoBtn->setEnabled(!ro && self && self->m_undoStack && self->m_undoStack->canRedo());
    if (self) redoBtn->setToolTip(sectionHistoryTip(ro, self->m_undoStack && self->m_undoStack->canRedo(), false));
  });
  return host;
}

void SeismicSectionView::setReadOnly(bool readOnly) {
  m_readOnly = readOnly;
  if (m_editSession) m_editSession->setReadOnly(readOnly);
  const QString roReason = tr("只读工程不允许编辑剖面标注");
  auto syncToggle = [&](QToolButton *btn, const QString &tip) {
    if (!btn) return;
    if (readOnly) { const QSignalBlocker blocker(btn); btn->setChecked(false); }
    btn->setEnabled(!readOnly); btn->setToolTip(readOnly ? roReason : tip);
  };
  syncToggle(m_btnPointMode, tr("点位标注")); syncToggle(m_btnZoneMode, tr("区间标注"));
  if (m_canvas) {
    m_canvas->syncCornerAnnotationState(!m_sectionId.isEmpty(), readOnly, m_btnPointMode && m_btnPointMode->isChecked(), m_btnZoneMode && m_btnZoneMode->isChecked());
    if (readOnly) m_canvas->setPickMode(SectionPickMode::None);
  }
  if (m_btnUndo) {
    const bool c = m_undoStack && m_undoStack->canUndo();
    m_btnUndo->setEnabled(!readOnly && c); m_btnUndo->setToolTip(sectionHistoryTip(readOnly, c, true));
  }
  if (m_btnRedo) {
    const bool c = m_undoStack && m_undoStack->canRedo();
    m_btnRedo->setEnabled(!readOnly && c); m_btnRedo->setToolTip(sectionHistoryTip(readOnly, c, false));
  }
  emit readOnlyChanged(readOnly);
}
void SeismicSectionView::setLinkageChannel(LinkageChannel channel) {
  m_channel = channel;
  if (m_linkageHub) m_linkageHub->setViewChannel(m_instanceId, channel);
}
void SeismicSectionView::onLinkageEvent(const ViewLinkageEvent &event) {
  if (!m_canvas || m_channel == LinkageChannel::None || event.channel != m_channel || event.originViewId == m_instanceId) return;
  if (event.kind == LinkageEventKind::SpatialCursor) {
    if (!event.cursorVisible) { m_canvas->setMapSyncCursor(false, 0.0); return; }
    if (m_controller && std::isfinite(event.worldX) && std::isfinite(event.worldY)) {
      if (const auto *sec = m_controller->sectionById(m_sectionId); sec && sec->planar.isValid()) {
        double frac = 0.0, dist = 0.0, perp = 0.0;
        if (sec->planar.projectMapPoint(event.worldX, event.worldY, &frac, &dist, &perp)) m_canvas->setMapSyncCursor(true, frac);
      }
    }
  } else if (event.kind == LinkageEventKind::LocationFocus && event.sectionId == m_sectionId && event.traceFraction >= 0.0) {
    m_canvas->centerOnTraceFrac(event.traceFraction, event.hasTwtMs ? event.twtMs : qQNaN());
  }
}
QVariantMap SeismicSectionView::saveViewState() const {
  QVariantMap state{{QStringLiteral("sectionId"), m_sectionId}};
  if (m_cboColorMap) state.insert(QStringLiteral("colorMap"), m_cboColorMap->currentIndex());
  if (m_cboDisplayMode) state.insert(QStringLiteral("displayMode"), m_cboDisplayMode->currentIndex());
  if (m_spinGain) state.insert(QStringLiteral("gain"), m_spinGain->value());
  return state;
}
paleo::VoidResult SeismicSectionView::restoreViewState(const QVariantMap &state) {
  if (state.contains(QStringLiteral("sectionId"))) bindSectionId(state.value(QStringLiteral("sectionId")).toString());
  if (state.contains(QStringLiteral("colorMap")) && m_cboColorMap) m_cboColorMap->setCurrentIndex(state.value(QStringLiteral("colorMap")).toInt());
  if (state.contains(QStringLiteral("displayMode")) && m_cboDisplayMode) m_cboDisplayMode->setCurrentIndex(state.value(QStringLiteral("displayMode")).toInt());
  if (state.contains(QStringLiteral("gain")) && m_spinGain) m_spinGain->setValue(state.value(QStringLiteral("gain")).toDouble());
  return paleo::VoidResult::ok({});
}
std::shared_ptr<IPaleoViewFactory> createSeismicSectionViewFactory(SeismicSectionObjectController *controller, SeismicSectionViewFactoryHooks hooks) {
  return std::make_shared<SeismicSectionViewFactory>(controller, std::move(hooks));
}
} // namespace seismic
