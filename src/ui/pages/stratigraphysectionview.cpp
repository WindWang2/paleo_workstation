// 层：视图
#include "stratigraphysectionview.h"

#include "ui/notifications/paleonotify.h"
#include "ui/paleoicons.h"
#include "ui/paleotheme.h"
#include "ui/wellsection/wellsectiondialogs.h"
#include "ui/wellsection/wellsectionscene.h"
#include "workflow/wellsectionexport.h"

#include <QActionGroup>
#include "../paleofiledialog.h"
#include <QGraphicsItem>
#include <QGraphicsScene>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QPdfWriter>
#include <QPushButton>
#include <QScopedValueRollback>
#include <QScrollBar>
#include <QShowEvent>
#include <QSvgGenerator>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <limits>

namespace {
wellsection::SectionTemplate defaultStratigraphyTemplate()
{
  wellsection::SectionTemplate tpl = wellsection::SectionTemplate::defaults();
  tpl.topFilter = wellsection::TopFilter::All;
  for (auto &track : tpl.tracks)
  {
    if (track.kind == wellsection::TrackKind::Zone)
    {
      track.title = QObject::tr("层位");
      track.width = 64; // 避免 T32-T35 / T40-T50 / T73-T80 右侧裁切
    }
    else if (track.kind == wellsection::TrackKind::Lithology)
      track.width = 68; // 避免「岩性解释…」表头窄列挤压折行
  }
  wellsection::TrackSpec cycle;
  cycle.kind = wellsection::TrackKind::Cycle;
  cycle.title = QObject::tr("旋回");
  cycle.width = 64;
  tpl.tracks << cycle;
  return tpl;
}

QString stripStaleSuffix(const QString &name)
{
  return name.endsWith(QStringLiteral(" *")) ? name.chopped(2) : name;
}
} // namespace

StratigraphySectionView::StratigraphySectionView(QWidget *parent)
    : QWidget(parent), m_tpl(defaultStratigraphyTemplate())
{
  m_st.theme = wellsection::SectionTheme::byId(m_themeId);
  m_st.tpl = m_tpl;
  m_st.datum = wellsection::Datum{wellsection::DatumMode::Depth, QString()};

  m_scene = new QGraphicsScene(this);
  m_scene->setBackgroundBrush(m_st.theme.paper);
  m_view = new wellsectionui::View(&m_st, m_scene, this);
  m_view->setObjectName(QStringLiteral("stratigraphySectionView"));
  m_view->setAccessibleName(tr("地层对比连井剖面画布"));
  m_view->viewport()->installEventFilter(this);
  m_view->installEventFilter(this);

  m_header = new wellsectionui::HeaderWidget(&m_st, this);
  m_header->setObjectName(QStringLiteral("stratigraphySectionHeader"));
  m_header->setAllowRemove(false);
  m_header->setVisible(false);

  auto *bar = new QWidget(this);
  bar->setObjectName(QStringLiteral("stratigraphySectionToolBar"));
  buildToolbar(bar);

  m_empty = new QWidget(this);
  m_empty->setObjectName(QStringLiteral("stratigraphySectionEmpty"));
  PaleoTheme::applyThemedStyleSheet(m_empty, [] {
    return QStringLiteral("#stratigraphySectionEmpty { background: %1; }")
        .arg(PaleoTheme::tokens().surface.name());
  });
  auto *emptyLay = new QVBoxLayout(m_empty);
  auto *emptyLabel = new QLabel(tr("请在左侧勾选井并点击「加载井道图」"), m_empty);
  emptyLabel->setObjectName(QStringLiteral("stratigraphySectionEmptyLabel"));
  emptyLabel->setAlignment(Qt::AlignCenter);
  PaleoTheme::styleMutedCaption(emptyLabel);
  auto *emptyLoadBtn = new QPushButton(tr("加载井道图"), m_empty);
  emptyLoadBtn->setObjectName(QStringLiteral("stratigraphyEmptyLoadBtn"));
  connect(emptyLoadBtn, &QPushButton::clicked, this, &StratigraphySectionView::loadWellsRequested);
  emptyLay->addStretch(1);
  emptyLay->addWidget(emptyLabel, 0, Qt::AlignHCenter);
  emptyLay->addWidget(emptyLoadBtn, 0, Qt::AlignHCenter);
  emptyLay->addStretch(1);

  auto *cell = new QGridLayout;
  cell->setContentsMargins(0, 0, 0, 0);
  cell->setSpacing(0);
  cell->addWidget(m_view, 0, 0);
  cell->addWidget(m_empty, 0, 0);

  auto *root = new QVBoxLayout(this);
  root->setContentsMargins(0, 0, 0, 0);
  root->setSpacing(0);
  root->addWidget(bar);
  root->addWidget(m_header);
  root->addLayout(cell, 1);

  connect(m_view->horizontalScrollBar(), &QScrollBar::valueChanged, m_header,
          &wellsectionui::HeaderWidget::setScrollOffset);
  connect(m_view->verticalScrollBar(), &QScrollBar::valueChanged, this, [this] {
    if (!m_syncingScroll)
    {
      m_hasLockedRange = false;
      emitRangeChanged();
    }
  });
  connect(m_view, &wellsectionui::View::depthZoomRequested, this,
          [this](double f, double anchorDepth, int vpY) {
            zoomDepth(f, anchorDepth, vpY);
          });
  connect(m_view, &wellsectionui::View::gapZoomRequested, this, [this](double f) {
    m_autoGap = false;
    m_st.gapPx = qBound(m_st.minGap(), m_st.gapPx * f, m_st.maxGap());
    applyLayout();
  });
  connect(m_view, &wellsectionui::View::viewportResized, this, [this] {
    if (m_refitPending || m_st.wells.isEmpty())
      return;
    m_refitPending = true;
    QTimer::singleShot(0, this, [this] {
      m_refitPending = false;
      if (m_st.wells.isEmpty())
        return;
      if (m_hasLockedRange)
        setDisplayDepthRange(m_lockedRange.first, m_lockedRange.second);
      else if (m_autoGap)
        applyLayout();
    });
  });
  connect(m_view, &wellsectionui::View::hoverChanged, this, [this](const QString &text) {
    m_hoverText = text;
    updateReadout();
  });
  connect(m_header, &wellsectionui::HeaderWidget::wellClicked, this, [this](int idx) {
    if (idx >= 0 && idx < m_baseWells.size())
    {
      m_selectedWellId = m_baseWells[idx].wellId;
      m_st.selected = idx;
      m_header->update();
      m_view->viewport()->update();
      emit wellSelected(m_selectedWellId);
    }
  });
  connect(m_header, &wellsectionui::HeaderWidget::reorderRequested, this,
          [this](int from, int to) {
            if (!m_editable || from < 0 || from >= m_baseWells.size() ||
                to < 0 || to >= m_baseWells.size() || from == to)
              return;
            m_baseWells.move(from, to);
            QList<qlonglong> order;
            for (const auto &w : m_baseWells)
              order.append(w.wellId);
            rebuildState(true);
            rebuildItems();
            emit wellOrderChanged(order);
          });

  syncToolbarState();
  updateReadout();
}

StratigraphySectionView::~StratigraphySectionView()
{
  m_syncingScroll = true;
  if (m_view)
  {
    m_view->removeEventFilter(this);
    if (m_view->viewport())
      m_view->viewport()->removeEventFilter(this);
    if (m_view->verticalScrollBar())
      m_view->verticalScrollBar()->disconnect(this);
    if (m_view->horizontalScrollBar() && m_header)
      m_view->horizontalScrollBar()->disconnect(m_header);
    m_view->disconnect(this);
    m_view->setScene(nullptr);
  }
  if (m_header)
    m_header->disconnect(this);
  if (m_scene)
    m_scene->clear();
  m_colItems.clear();
  m_gapItems.clear();
  m_overlayItem = nullptr;
}

QSize StratigraphySectionView::sizeHint() const
{
  return QSize(640, 360);
}

void StratigraphySectionView::buildToolbar(QWidget *bar)
{
  PaleoTheme::applyThemedStyleSheet(bar, [] {
    const auto &t = PaleoTheme::tokens();
    return QStringLiteral("#stratigraphySectionToolBar { background: %1; border-bottom: 1px solid %2; }")
               .arg(t.surfaceAlt.name(), t.border.name()) +
           PaleoTheme::toolButtonStyleSheet();
  });
  auto *lay = new QHBoxLayout(bar);
  const int xs = PaleoTheme::tokens().spacingXs;
  lay->setContentsMargins(xs, xs / 2, xs, xs / 2);
  lay->setSpacing(xs);

  const auto mkBtn = [bar, lay](const char *obj, const char *icon, const QString &tip) {
    auto *b = new QToolButton(bar);
    b->setObjectName(QLatin1String(obj));
    b->setIcon(PaleoIcons::qgisTheme(QLatin1String(icon)));
    b->setIconSize(PaleoIcons::toolbarSize());
    b->setAutoRaise(true);
    b->setToolTip(tip);
    b->setAccessibleName(tip);
    lay->addWidget(b);
    return b;
  };

  m_tracksBtn = mkBtn("stratigraphyTracksButton", "mActionFilterTableFields.svg",
                      tr("设置显示的井道与参与连井的分层"));
  connect(m_tracksBtn, &QToolButton::clicked, this, [this] { openTracksDialog(); });

  m_themeBtn = mkBtn("stratigraphyThemeButton", "propertyicons/symbology.svg",
                     tr("剖面显示主题（彩色分层 / 经典 / 简洁）"));
  m_themeMenu = new QMenu(m_themeBtn);
  {
    auto *grp = new QActionGroup(m_themeMenu);
    grp->setExclusive(true);
    for (const auto &preset : wellsection::SectionTheme::presets())
    {
      QAction *a = m_themeMenu->addAction(preset.name);
      a->setObjectName(QStringLiteral("stratigraphyTheme_%1").arg(preset.id));
      a->setCheckable(true);
      a->setData(preset.id);
      grp->addAction(a);
      const QString id = preset.id;
      connect(a, &QAction::triggered, this, [this, id] { setThemeId(id); });
    }
  }
  m_themeBtn->setMenu(m_themeMenu);
  m_themeBtn->setPopupMode(QToolButton::InstantPopup);

  m_spacingBtn = mkBtn("stratigraphySpacingButton", "mActionMeasure.svg",
                       tr("井距：等距 / 按井口距离比例"));
  m_spacingMenu = new QMenu(m_spacingBtn);
  {
    auto *grp = new QActionGroup(m_spacingMenu);
    grp->setExclusive(true);
    const auto addSpacing = [&](const QString &title, wellsection::SpacingMode mode) {
      QAction *a = m_spacingMenu->addAction(title);
      a->setCheckable(true);
      a->setData(int(mode));
      grp->addAction(a);
      connect(a, &QAction::triggered, this, [this, mode] { setSpacingMode(mode); });
    };
    addSpacing(tr("等距"), wellsection::SpacingMode::Equal);
    addSpacing(tr("按井口距离比例"), wellsection::SpacingMode::Proportional);
  }
  m_spacingBtn->setMenu(m_spacingMenu);
  m_spacingBtn->setPopupMode(QToolButton::InstantPopup);
  m_spacingBtn->setCheckable(true);

  m_fitBtn = mkBtn("stratigraphySectionFitButton", "mActionZoomFullExtent.svg",
                   tr("适应窗口（Ctrl+滚轮纵向缩放，Ctrl+Shift+滚轮调整井间距）"));
  connect(m_fitBtn, &QToolButton::clicked, this, [this] { emit fitRequested(); });

  m_exportBtn = mkBtn("stratigraphySectionExportButton", "mActionSaveMapAsImage.svg",
                      tr("导出连井剖面图（PNG / PDF / SVG / CSV）"));
  connect(m_exportBtn, &QToolButton::clicked, this, [this] {
    const QString path = PaleoFileDialog::getSaveFileName(
        this, tr("导出当前连井图"), QString(),
        tr("PNG 图片 (*.png);;PDF 文档 (*.pdf);;SVG 矢量图 (*.svg);;层位井深表 CSV (*.csv)"));
    if (!path.isEmpty() && !exportTo(path))
      PaleoNotify::critical(this, tr("导出失败"),
                            tr("写入失败，请检查路径与写入权限：%1").arg(path));
  });

  lay->addStretch(1);
  m_readout = new QLabel(bar);
  m_readout->setObjectName(QStringLiteral("stratigraphySectionReadout"));
  PaleoTheme::styleMutedCaption(m_readout);
  lay->addWidget(m_readout);
}

void StratigraphySectionView::clearWells()
{
  m_baseWells.clear();
  m_boundariesByWell.clear();
  m_cyclesByWell.clear();
  m_linkSets.clear();
  m_st.customLinkGaps.clear();
  m_availableMnemonics.clear();
  m_dragActive = false;
  m_linkDrag = LinkDrag::None;
  m_hoverLinkId.clear();
  m_pickPressCol = -1;
  clearPickedDepth();
  rebuildState(false);
  rebuildItems();
  m_empty->setVisible(true);
  m_header->setVisible(false);
  updateReadout();
}

void StratigraphySectionView::setBaseWells(const QVector<WellInput> &wells,
                                           const QStringList &availableMnemonics)
{
  m_baseWells = wells;
  m_availableMnemonics = availableMnemonics;
  m_dragActive = false;
  m_pickPressCol = -1;
  rebuildState(false);
  rebuildItems();
  m_empty->setVisible(m_baseWells.isEmpty());
  m_header->setVisible(!m_baseWells.isEmpty());
  updateReadout();
}

void StratigraphySectionView::setBoundaries(const QHash<qlonglong, QVector<BoundaryMarker>> &byWell)
{
  m_boundariesByWell = byWell;
  if (m_dragActive)
    m_dragActive = false;
  rebuildState(true);
  if (m_colItems.size() != m_st.wells.size())
    rebuildItems();
  else
    applyLayout();
}

void StratigraphySectionView::setCycles(
    const QHash<qlonglong, QVector<wellsection::CycleSegment>> &byWell)
{
  m_cyclesByWell = byWell;
  for (int i = 0; i < m_baseWells.size() && i < m_st.wells.size(); ++i)
    m_st.wells[i].cycles = m_cyclesByWell.value(m_baseWells[i].wellId);
  if (m_header)
    m_header->relayout();
  for (auto *it : m_colItems)
    it->update();
  if (m_overlayItem)
    m_overlayItem->update();
}

void StratigraphySectionView::updateDerivedCurves(
    const QHash<qlonglong, QVector<wellsection::Curve>> &curvesByWell)
{
  bool changed = false;
  for (int i = 0; i < m_baseWells.size(); ++i)
  {
    const qlonglong wid = m_baseWells[i].wellId;
    const auto &incoming = curvesByWell.value(wid);
    for (const auto &c : incoming)
    {
      const QString baseName = stripStaleSuffix(c.mnemonic);
      bool replaced = false;
      for (auto &existing : m_baseWells[i].baseWell.curves)
      {
        if (stripStaleSuffix(existing.mnemonic) == baseName)
        {
          existing = c;
          replaced = true;
          break;
        }
      }
      if (!replaced)
        m_baseWells[i].baseWell.curves.append(c);
      for (auto &track : m_tpl.tracks)
      {
        if (track.kind != wellsection::TrackKind::Curve)
          continue;
        for (auto &cs : track.curves)
          if (stripStaleSuffix(cs.mnemonic) == baseName)
            cs.mnemonic = c.mnemonic;
      }
      if (!m_availableMnemonics.contains(c.mnemonic, Qt::CaseInsensitive))
        m_availableMnemonics.append(c.mnemonic);
      changed = true;
    }
  }
  if (!changed)
    return;
  rebuildState(true);
  applyLayout();
}

void StratigraphySectionView::setEditable(bool editable)
{
  m_editable = editable;
  if (!editable && (m_dragActive || m_linkDrag != LinkDrag::None))
  {
    m_dragActive = false;
    m_linkDrag = LinkDrag::None;
    m_view->viewport()->setCursor(Qt::ArrowCursor);
    rebuildState(true);
    applyLayout();
  }
  else if (!editable && m_view && m_view->viewport())
  {
    m_view->viewport()->setCursor(Qt::ArrowCursor);
  }
}

void StratigraphySectionView::setCorrelationLinkSets(const QVector<CorrelationLinkSet> &sets)
{
  m_linkSets = sets;
  syncCustomLinkGaps();
  for (auto *it : m_gapItems)
    it->update();
  if (m_overlayItem)
    m_overlayItem->update();
}

const StratigraphySectionView::CorrelationLinkSet *
StratigraphySectionView::correlationLinkSet(qlonglong leftWellId,
                                              qlonglong rightWellId) const
{
  for (const auto &set : m_linkSets)
    if (set.leftWellId == leftWellId && set.rightWellId == rightWellId)
      return &set;
  return nullptr;
}

void StratigraphySectionView::setLinkEditMode(bool on)
{
  if (m_linkEditMode == on)
    return;
  m_linkEditMode = on;
  m_linkDrag = LinkDrag::None;
  m_dragActive = false;
  m_pickPressCol = -1;
  m_hoverLinkId.clear();
  if (m_view && m_view->viewport())
    m_view->viewport()->setCursor(on && m_editable ? Qt::CrossCursor : Qt::ArrowCursor);
  if (m_overlayItem)
    m_overlayItem->update();
  updateReadout();
  emit linkEditModeChanged(on);
}

void StratigraphySectionView::setDatumMarker(const QString &markerName)
{
  const wellsection::Datum next =
      markerName.isEmpty()
          ? wellsection::Datum{wellsection::DatumMode::Depth, QString()}
          : wellsection::Datum{wellsection::DatumMode::Flatten, markerName};
  if (next == m_st.datum)
    return;
  m_st.datum = next;
  m_st.offsets.clear();
  for (const auto &w : m_st.wells)
    m_st.offsets << wellsection::datumOffset(w, m_st.datum, wellsection::DepthDomain::MD);
  m_fullWindow = wellsection::depthWindow(m_st.wells, m_st.datum, wellsection::DepthDomain::MD);
  ++m_st.curveVersion;
  applyLayout();
  if (m_overlayItem)
    m_overlayItem->update();
  updateReadout();
}

void StratigraphySectionView::setDragRangeCallback(DragRangeCallback cb)
{
  m_dragRangeCallback = std::move(cb);
}

void StratigraphySectionView::setSelectionHighlight(qlonglong wellId, const QString &boundaryId,
                                                    double cycleTop, double cycleBottom,
                                                    const QString &cycleId)
{
  m_selectedWellId = wellId;
  m_selectedBoundaryId = boundaryId;
  m_selectedCycleTop = cycleTop;
  m_selectedCycleBottom = cycleBottom;
  m_st.selectedCycleWellId = cycleId.isEmpty() ? QString() : QString::number(wellId);
  m_st.selectedCycleId = cycleId;
  if (!boundaryId.isEmpty() || (std::isfinite(cycleTop) && cycleBottom > cycleTop))
  {
    m_pickedWellId = 0;
    m_pickedMd = qQNaN();
  }
  m_st.selected = columnIndexForWell(wellId);
  if (m_header)
    m_header->update();
  for (auto *it : m_colItems)
    it->update();
  if (m_overlayItem)
    m_overlayItem->update();
}

void StratigraphySectionView::clearPickedDepth()
{
  m_pickedWellId = 0;
  m_pickedMd = qQNaN();
  if (m_overlayItem)
    m_overlayItem->update();
}

void StratigraphySectionView::setSectionTemplate(const wellsection::SectionTemplate &t)
{
  m_tpl = t;
  rebuildState(true);
  applyLayout();
  if (m_header)
    m_header->update();
}

void StratigraphySectionView::setThemeId(const QString &id)
{
  m_themeId = wellsection::SectionTheme::byId(id).id;
  m_st.theme = wellsection::SectionTheme::byId(m_themeId);
  m_scene->setBackgroundBrush(m_st.theme.paper);
  rebuildState(true);
  applyLayout();
  if (m_header)
    m_header->update();
  syncToolbarState();
}

void StratigraphySectionView::setSpacingMode(wellsection::SpacingMode mode)
{
  if (m_spacing == mode)
    return;
  m_spacing = mode;
  rebuildGapWidths();
  applyLayout();
  syncToolbarState();
  updateReadout();
}

void StratigraphySectionView::setDisplayDepthRange(double top, double bottom)
{
  if (!(bottom > top))
    return;
  m_lockedRange = {top, bottom};
  m_hasLockedRange = true;

  const int n = m_st.wells.size();
  const int vw = m_view->maximumViewportSize().width();
  if (m_autoGap && n >= 2 && vw > 0)
  {
    const double g = (vw - 2.0 * m_st.margin - n * m_st.columnWidth()) / (n - 1);
    m_st.gapPx = qBound(m_st.minGap(), g, m_st.maxGap());
  }

  if (!isVisible() || m_view->viewport()->height() <= 4)
  {
    m_st.window = {top, bottom};
    ++m_st.curveVersion;
    applyLayout();
    emitRangeChanged();
    return;
  }

  const QScopedValueRollback<bool> guard(m_syncingScroll, true);
  for (int pass = 0; pass < 2; ++pass)
  {
    const int vh = std::max(5, m_view->viewport()->height());
    const double ppm = qBound(0.02, double(vh) / (bottom - top), 500.0);
    const double fullTop = std::min(m_fullWindow.top, top);
    const double fullBase = std::max(m_fullWindow.base, bottom);
    const int k = std::max(0, int(std::ceil((top - fullTop) * ppm)));
    m_st.window.top = top - double(k) / ppm;
    m_st.window.base = fullBase;
    m_st.pxPerMeter = ppm;
    ++m_st.curveVersion;
    applyLayout();
    m_view->verticalScrollBar()->setValue(k);
    if (m_view->viewport()->height() == vh)
      break;
  }
  emitRangeChanged();
}

QPair<double, double> StratigraphySectionView::displayDepthRange() const
{
  if (!m_view || !isVisible() || m_view->viewport()->height() <= 4)
    return m_hasLockedRange ? m_lockedRange
                            : QPair<double, double>{m_st.window.top, m_st.window.base};
  const int vh = m_view->viewport()->height();
  const int sb = m_view->verticalScrollBar()->value();
  return {m_st.displayAtY(sb), m_st.displayAtY(sb + vh)};
}

double StratigraphySectionView::displayOffset(qlonglong wellId) const
{
  const int idx = columnIndexForWell(wellId);
  return idx >= 0 ? m_st.offsets.value(idx, 0.0) : 0.0;
}

QPair<double, double> StratigraphySectionView::wellDepthRange(qlonglong wellId) const
{
  const int idx = columnIndexForWell(wellId);
  if (idx < 0 || idx >= m_st.wells.size())
    return {qQNaN(), qQNaN()};
  const auto &w = m_st.wells[idx];
  double lo = std::numeric_limits<double>::infinity();
  double hi = -lo;
  for (const auto &top : w.tops)
    if (std::isfinite(top.md))
    {
      lo = std::min(lo, top.md);
      hi = std::max(hi, top.md);
    }
  for (const auto &c : w.curves)
    for (float d : c.depths)
      if (std::isfinite(d))
      {
        lo = std::min(lo, double(d));
        hi = std::max(hi, double(d));
      }
  return std::isfinite(lo) ? QPair<double, double>{lo, hi}
                           : QPair<double, double>{qQNaN(), qQNaN()};
}

void StratigraphySectionView::zoomDepth(double factor, double anchorDisplayDepth, int viewportY)
{
  if (!(factor > 0.0))
    return;
  m_hasLockedRange = false;
  const int vh = std::max(1, m_view->viewport()->height());
  const int sb = m_view->verticalScrollBar()->value();
  if (!std::isfinite(anchorDisplayDepth))
    anchorDisplayDepth = m_st.displayAtY(sb + vh * 0.5);
  if (viewportY < 0)
    viewportY = qRound(m_st.yForDisplay(anchorDisplayDepth) - sb);
  const QScopedValueRollback<bool> guard(m_syncingScroll, true);
  m_st.pxPerMeter = qBound(0.02, m_st.pxPerMeter * factor, 500.0);
  ++m_st.curveVersion;
  applyLayout();
  const double newY = m_st.yForDisplay(anchorDisplayDepth);
  m_view->verticalScrollBar()->setValue(qRound(newY - viewportY));
  emitRangeChanged();
}

QImage StratigraphySectionView::renderImage(double scale) const
{
  const double w = m_st.sceneWidth();
  const double bodyH = m_st.sceneHeight();
  const double headerH = m_header ? m_header->headerHeight()
                                  : wellsectionui::HeaderWidget::kHeight;
  const double h = headerH + bodyH;
  QImage img(std::max(1, int(std::ceil(w * scale))),
             std::max(1, int(std::ceil(h * scale))),
             QImage::Format_ARGB32_Premultiplied);
  img.fill(m_st.theme.paper);
  QPainter p(&img);
  p.setRenderHint(QPainter::Antialiasing);
  p.scale(scale, scale);
  if (m_header)
    m_header->paintContents(&p, 0.0);
  m_scene->render(&p, QRectF(0, headerH, w, bodyH), QRectF(0, 0, w, bodyH));
  return img;
}

bool StratigraphySectionView::exportTo(const QString &path) const
{
  if (path.endsWith(QLatin1String(".csv"), Qt::CaseInsensitive))
    return wellsection::exportTopsCsv(
        path, wellsection::topsTable(m_st.wells, m_st.datum, m_st.domain).csv());

  const double w = m_st.sceneWidth();
  const double bodyH = m_st.sceneHeight();
  const double headerH = m_header ? m_header->headerHeight()
                                  : wellsectionui::HeaderWidget::kHeight;
  const double h = headerH + bodyH;

  if (path.endsWith(QLatin1String(".svg"), Qt::CaseInsensitive))
  {
    QSvgGenerator gen;
    gen.setFileName(path);
    gen.setSize(QSize(std::max(1, int(std::ceil(w))), std::max(1, int(std::ceil(h)))));
    gen.setViewBox(QRect(0, 0, int(w), int(h)));
    gen.setTitle(tr("地层对比连井剖面"));
    QPainter p(&gen);
    if (!p.isActive())
      return false;
    p.setRenderHint(QPainter::Antialiasing);
    if (m_header)
      m_header->paintContents(&p, 0.0);
    m_scene->render(&p, QRectF(0, headerH, w, bodyH), QRectF(0, 0, w, bodyH));
    return p.isActive() && p.end();
  }
  if (path.endsWith(QLatin1String(".pdf"), Qt::CaseInsensitive))
  {
    QPdfWriter writer(path);
    writer.setResolution(96);
    writer.setPageSize(QPageSize(QSizeF(w * 72.0 / 96.0, h * 72.0 / 96.0), QPageSize::Point));
    QPainter p(&writer);
    if (!p.isActive())
      return false;
    p.setRenderHint(QPainter::Antialiasing);
    if (m_header)
      m_header->paintContents(&p, 0.0);
    m_scene->render(&p, QRectF(0, headerH, w, bodyH), QRectF(0, 0, w, bodyH));
    return p.isActive() && p.end();
  }
  return renderImage(1.0).save(path);
}

qlonglong StratigraphySectionView::wellIdAt(int index) const
{
  return (index >= 0 && index < m_baseWells.size()) ? m_baseWells[index].wellId : 0;
}

const wellsection::Well *StratigraphySectionView::wellAt(int index) const
{
  return (index >= 0 && index < m_st.wells.size()) ? &m_st.wells[index] : nullptr;
}

int StratigraphySectionView::linkCount() const
{
  int count = 0;
  for (int i = 0; i + 1 < m_st.wells.size(); ++i)
  {
    if (m_st.customLinkGaps.contains(i) && i + 1 < m_baseWells.size())
    {
      if (const auto *set = correlationLinkSet(m_baseWells[i].wellId, m_baseWells[i + 1].wellId))
        count += set->links.size();
      continue;
    }
    for (const auto &lk : m_st.linksForGap(i))
      if (wellsection::linkConnected(m_st.linkOverrides, m_st.wells[i].id,
                                     m_st.wells[i + 1].id, lk.name))
        ++count;
  }
  return count;
}

qreal StratigraphySectionView::boundarySceneY(qlonglong wellId, const QString &label) const
{
  const int idx = columnIndexForWell(wellId);
  if (idx < 0 || idx >= m_st.wells.size())
    return qQNaN();
  const double md = m_st.wells[idx].topMd(label);
  return std::isfinite(md) ? m_st.yForMd(idx, md) : qQNaN();
}

QPoint StratigraphySectionView::pointForWellMd(qlonglong wellId, double md) const
{
  const int idx = columnIndexForWell(wellId);
  if (idx < 0 || idx >= m_st.wells.size() || !std::isfinite(md))
    return {};
  const double sx = m_st.columnLeft(idx) + m_st.columnWidth() * 0.5;
  const double sy = m_st.yForMd(idx, md);
  return std::isfinite(sy) ? m_view->mapFromScene(QPointF(sx, sy)) : QPoint{};
}

QWidget *StratigraphySectionView::canvasViewport() const
{
  return m_view ? m_view->viewport() : nullptr;
}

void StratigraphySectionView::showEvent(QShowEvent *event)
{
  QWidget::showEvent(event);
  if (m_hasLockedRange && !m_st.wells.isEmpty())
    QTimer::singleShot(0, this, [this] {
      if (m_hasLockedRange && !m_st.wells.isEmpty())
        setDisplayDepthRange(m_lockedRange.first, m_lockedRange.second);
    });
}

void StratigraphySectionView::rebuildState(bool keepViewRange)
{
  QVector<wellsection::Well> unfiltered;
  unfiltered.reserve(m_baseWells.size());
  for (const auto &wi : m_baseWells)
  {
    wellsection::Well w = wi.baseWell;
    QVector<wellsection::Top> tops;
    for (const auto &m : m_boundariesByWell.value(wi.wellId))
      if (!m.isCandidate && std::isfinite(m.md))
        tops.append({m.label, m.md, m.isL4Only});
    if (!tops.isEmpty())
    {
      std::sort(tops.begin(), tops.end(), [](const auto &a, const auto &b) {
        return a.md < b.md;
      });
      w.tops = tops;
    }
    else
    {
      w.tops = wi.referenceTops;
    }
    w.cycles = m_cyclesByWell.value(wi.wellId);
    unfiltered.append(std::move(w));
  }

  m_st.wells = wellsection::filterTops(unfiltered, m_tpl);
  const bool colored = (m_themeId == QLatin1String("colored"));
  for (auto &w : m_st.wells)
  {
    if (colored)
      w.correlationTops = w.tops;
    else
      w.correlationTops.reset();
  }
  m_st.domain = wellsection::DepthDomain::MD;
  m_st.offsets.clear();
  for (const auto &w : m_st.wells)
    m_st.offsets << wellsection::datumOffset(w, m_st.datum, m_st.domain);
  m_st.zoneOrder = wellsection::orderedTopNames(m_st.wells);
  m_st.tpl = m_tpl;
  m_st.selected = columnIndexForWell(m_selectedWellId);
  m_fullWindow = wellsection::depthWindow(m_st.wells, m_st.datum, m_st.domain);
  if (!keepViewRange)
    m_st.window = m_fullWindow;
  ++m_st.curveVersion;
  syncCustomLinkGaps();
}

void StratigraphySectionView::syncCustomLinkGaps()
{
  m_st.customLinkGaps.clear();
  for (int i = 0; i + 1 < m_baseWells.size() && i + 1 < m_st.wells.size(); ++i)
  {
    const CorrelationLinkSet *set =
        correlationLinkSet(m_baseWells[i].wellId, m_baseWells[i + 1].wellId);
    if (set && !set->links.isEmpty())
      m_st.customLinkGaps.insert(i);
  }
}

void StratigraphySectionView::rebuildItems()
{
  for (auto *it : m_colItems)
    delete it;
  for (auto *it : m_gapItems)
    delete it;
  delete m_overlayItem;
  m_colItems.clear();
  m_gapItems.clear();
  m_overlayItem = nullptr;

  for (int i = 0; i < m_st.wells.size(); ++i)
  {
    auto *col = new wellsectionui::ColumnItem(&m_st, i);
    m_scene->addItem(col);
    m_colItems << col;
    if (i + 1 < m_st.wells.size())
    {
      auto *gap = new wellsectionui::GapItem(&m_st, i);
      gap->setZValue(-1.0);
      gap->setLinkHoverCallback([this](const QString &text) { updateReadout(text); });
      m_scene->addItem(gap);
      m_gapItems << gap;
    }
  }
  if (!m_st.wells.isEmpty())
  {
    m_overlayItem = createOverlayItem();
    m_scene->addItem(m_overlayItem);
  }
  applyLayout();
}

void StratigraphySectionView::applyLayout()
{
  rebuildGapWidths();
  ++m_st.layoutVersion;
  for (auto *it : m_colItems)
    it->relayout();
  for (auto *it : m_gapItems)
    it->relayout();
  relayoutOverlayItem();
  const QRectF r(0.0, 0.0, m_st.sceneWidth(), m_st.sceneHeight());
  if (m_scene->sceneRect() != r)
    m_scene->setSceneRect(r);
  if (m_header)
    m_header->relayout();
}

void StratigraphySectionView::rebuildGapWidths()
{
  m_st.gapWidths =
      m_spacing == wellsection::SpacingMode::Proportional
          ? wellsection::gapWidthsFor(m_st.wells, m_spacing,
                                      (m_st.wells.size() - 1) * m_st.gapPx,
                                      m_st.minGap(), m_st.maxGap())
          : QVector<double>();
}

void StratigraphySectionView::syncToolbarState()
{
  if (m_themeMenu)
    for (QAction *a : m_themeMenu->actions())
      if (a->isCheckable())
        a->setChecked(a->data().toString() == m_themeId);
  if (m_spacingMenu)
    for (QAction *a : m_spacingMenu->actions())
      if (a->isCheckable())
        a->setChecked(a->data().toInt() == int(m_spacing));
  if (m_spacingBtn)
    m_spacingBtn->setChecked(m_spacing == wellsection::SpacingMode::Proportional);
}

void StratigraphySectionView::updateReadout(const QString &text)
{
  if (!m_readout)
    return;
  if (!text.isEmpty())
  {
    m_readout->setText(text);
    return;
  }
  if (!m_hoverText.isEmpty())
  {
    m_readout->setText(m_hoverText);
    return;
  }
  if (m_baseWells.isEmpty())
  {
    m_readout->clear();
    return;
  }
  QString s = tr("%1 口井").arg(m_baseWells.size());
  if (!m_st.datum.flattenTop.isEmpty())
    s += tr(" · 拉平于 %1").arg(m_st.datum.flattenTop);
  if (!m_linkSets.isEmpty()) {
    int totalLinks = 0, conflicts = 0;
    for (const auto &set : m_linkSets) {
      totalLinks += set.links.size();
      for (const auto &lk : set.links)
        if (lk.conflict) ++conflicts;
    }
    if (totalLinks > 0)
      s += tr(" · 连线 %1").arg(totalLinks);
    if (conflicts > 0)
      s += tr("（冲突 %1）").arg(conflicts);
  }
  if (m_linkEditMode)
    s += tr(" · 连井编辑");
  if (m_spacing == wellsection::SpacingMode::Proportional && m_baseWells.size() >= 2)
  {
    const QStringList unpos = wellsection::unpositionedWellNames(m_st.wells, m_spacing);
    if (!unpos.isEmpty())
      s += tr(" · 未定位井 %1（按等距绘制）").arg(unpos.join(u'、'));
  }
  m_readout->setText(s);
}

void StratigraphySectionView::openTracksDialog()
{
  WellSectionTracksDialog dlg(m_tpl, m_availableMnemonics, this);
  dlg.setTopNames(m_st.zoneOrder);
  if (dlg.exec() != QDialog::Accepted)
    return;
  const auto next = dlg.result();
  const bool mnemonicsChanged = next.mnemonics() != m_tpl.mnemonics();
  setSectionTemplate(next);
  if (mnemonicsChanged)
    emit templateMnemonicsChanged();
}

void StratigraphySectionView::emitRangeChanged()
{
  const auto r = displayDepthRange();
  emit displayDepthRangeChanged(r.first, r.second);
}

int StratigraphySectionView::columnIndexForWell(qlonglong wellId) const
{
  if (!wellId)
    return -1;
  for (int i = 0; i < m_baseWells.size(); ++i)
    if (m_baseWells[i].wellId == wellId)
      return i;
  return -1;
}
