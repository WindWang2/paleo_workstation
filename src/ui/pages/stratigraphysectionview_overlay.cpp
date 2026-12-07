// 层：视图
#include "stratigraphysectionview.h"

#include "ui/paleotheme.h"
#include "ui/wellsection/wellsectionscene.h"

#include <QEvent>
#include <QGraphicsItem>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>

#include <algorithm>
#include <cmath>

class StratigraphySectionView::BoundaryOverlayItem final : public QGraphicsItem {
public:
  explicit BoundaryOverlayItem(StratigraphySectionView *owner)
      : m_owner(owner)
  {
    setZValue(10.0);
  }

  void relayout()
  {
    prepareGeometryChange();
    update();
  }

  QRectF boundingRect() const override
  {
    return {0.0, 0.0, m_owner->m_st.sceneWidth(), m_owner->m_st.sceneHeight()};
  }

  void paint(QPainter *p, const QStyleOptionGraphicsItem *, QWidget *) override
  {
    const auto &st = m_owner->m_st;
    const auto &t = PaleoTheme::tokens();
    const auto &light = PaleoTheme::tokens(PaleoTheme::Theme::Light);
    QFont labelFont = p->font();
    labelFont.setPointSize(t.labelPt);

    const auto drawPill = [&](double left, double y, const QString &text,
                              const QColor &accent, const QFont &font) {
      const QFontMetricsF fm(font);
      const double pw = std::min(st.columnWidth() - 4.0, fm.horizontalAdvance(text) + t.spacingSm);
      const double ph = fm.height() + 2.0;
      const double topY = y - ph >= 2.0 ? y - ph - 1.0 : y + 2.0;
      const QRectF r(left + 2.0, topY, pw, ph);
      QColor bg = light.surface;
      bg.setAlpha(230);
      p->setBrush(bg);
      p->setPen(QPen(accent, 1.0));
      p->drawRoundedRect(r, t.radiusSm, t.radiusSm);
      p->setFont(font);
      p->setPen(accent);
      p->drawText(r.adjusted(2.0, 0.0, -2.0, 0.0), Qt::AlignCenter | Qt::TextSingleLine, text);
    };

    for (int col = 0; col < m_owner->m_baseWells.size() && col < st.wells.size(); ++col)
    {
      const qlonglong wid = m_owner->m_baseWells[col].wellId;
      const double left = st.columnLeft(col);
      const double right = st.columnRight(col);
      for (const auto &m : m_owner->m_boundariesByWell.value(wid))
      {
        if (!m.isCandidate || !std::isfinite(m.md))
          continue;
        const double y = st.yForMd(col, m.md);
        if (!std::isfinite(y))
          continue;
        p->setPen(QPen(t.warningText, 1.4, Qt::DashLine));
        p->drawLine(QPointF(left, y), QPointF(right, y));
        drawPill(left, y, StratigraphySectionView::tr("候选 %1").arg(m.label),
                 t.warningText, labelFont);
      }
    }

    const int selCol = m_owner->columnIndexForWell(m_owner->m_selectedWellId);
    if (selCol >= 0)
    {
      const double left = st.columnLeft(selCol);
      const double right = st.columnRight(selCol);
      if (std::isfinite(m_owner->m_selectedCycleTop) &&
          std::isfinite(m_owner->m_selectedCycleBottom) &&
          m_owner->m_selectedCycleBottom > m_owner->m_selectedCycleTop)
      {
        const double y0 = st.yForMd(selCol, m_owner->m_selectedCycleTop);
        const double y1 = st.yForMd(selCol, m_owner->m_selectedCycleBottom);
        if (std::isfinite(y0) && std::isfinite(y1) && y1 > y0)
        {
          QColor fill = t.primary;
          fill.setAlpha(40);
          p->fillRect(QRectF(left, y0, right - left, y1 - y0), fill);
          p->setPen(QPen(t.primary, 1.6));
          p->drawLine(QPointF(left, y0), QPointF(right, y0));
          p->drawLine(QPointF(left, y1), QPointF(right, y1));
        }
      }
      if (!m_owner->m_selectedBoundaryId.isEmpty())
      {
        for (const auto &m : m_owner->m_boundariesByWell.value(m_owner->m_selectedWellId))
        {
          if (m.id != m_owner->m_selectedBoundaryId || !std::isfinite(m.md))
            continue;
          const bool draggingThis = m_owner->m_dragActive &&
                                    m_owner->m_dragWellId == m_owner->m_selectedWellId &&
                                    m_owner->m_dragBoundaryId == m.id;
          if (draggingThis)
            break;
          const double y = st.yForMd(selCol, m.md);
          if (!std::isfinite(y))
            break;
          p->setPen(QPen(t.primary, 2.4));
          p->drawLine(QPointF(left, y), QPointF(right, y));
          drawPill(left, y, m.label, t.primary, labelFont);
          break;
        }
      }
    }

    if (m_owner->m_dragActive && m_owner->m_dragCol >= 0 && m_owner->m_dragCol < st.wells.size())
    {
      const double left = st.columnLeft(m_owner->m_dragCol);
      const double right = st.columnRight(m_owner->m_dragCol);
      if (m_owner->m_dragRange.second > m_owner->m_dragRange.first)
      {
        p->setPen(QPen(t.textMuted, 1.0, Qt::DotLine));
        for (double boundMd : {m_owner->m_dragRange.first, m_owner->m_dragRange.second})
        {
          const double by = st.yForMd(m_owner->m_dragCol, boundMd);
          if (std::isfinite(by))
            p->drawLine(QPointF(left, by), QPointF(right, by));
        }
      }
      const double y = st.yForMd(m_owner->m_dragCol, m_owner->m_dragCurrentMd);
      if (std::isfinite(y))
      {
        p->setPen(QPen(t.error, 2.2));
        p->drawLine(QPointF(left, y), QPointF(right, y));
        const QString text =
            m_owner->m_dragFreePlacement
                ? StratigraphySectionView::tr("%1 m · 自由").arg(
                      QString::number(m_owner->m_dragCurrentMd, 'f', 2))
                : QStringLiteral("%1 m").arg(QString::number(m_owner->m_dragCurrentMd, 'f', 2));
        drawPill(left, y, text, t.error, PaleoTheme::monoFont(t.labelPt));
      }
    }

    const int pickCol = m_owner->columnIndexForWell(m_owner->m_pickedWellId);
    if (pickCol >= 0 && std::isfinite(m_owner->m_pickedMd))
    {
      const double y = st.yForMd(pickCol, m_owner->m_pickedMd);
      if (std::isfinite(y))
      {
        const double left = st.columnLeft(pickCol);
        const double right = st.columnRight(pickCol);
        p->setPen(QPen(t.primary, 1.2, Qt::DashLine));
        p->drawLine(QPointF(left, y), QPointF(right, y));
        drawPill(left, y,
                 QStringLiteral("%1 m").arg(QString::number(m_owner->m_pickedMd, 'f', 1)),
                 t.primary, PaleoTheme::monoFont(t.labelPt));
      }
    }

    paintPersistentLinks(p);
  }

private:
  void paintPersistentLinks(QPainter *p) const
  {
    const auto &st = m_owner->m_st;
    const auto &t = PaleoTheme::tokens();
    const bool colored = (m_owner->m_themeId == QLatin1String("colored"));

    for (int gapIdx : st.customLinkGaps)
    {
      if (gapIdx < 0 || gapIdx + 1 >= m_owner->m_baseWells.size() || gapIdx + 1 >= st.wells.size())
        continue;
      const auto *set = m_owner->correlationLinkSet(
          m_owner->m_baseWells[gapIdx].wellId, m_owner->m_baseWells[gapIdx + 1].wellId);
      if (!set || set->links.isEmpty())
        continue;

      const double x0 = st.columnRight(gapIdx);
      const double x1 = st.columnLeft(gapIdx + 1);
      QVector<const StratigraphySectionView::CorrelationLink *> resolved;
      QVector<QPainterPath> paths;
      resolved.reserve(set->links.size());
      paths.reserve(set->links.size());
      for (const auto &lk : set->links)
      {
        const double off =
            (m_owner->m_linkDrag == StratigraphySectionView::LinkDrag::Bend &&
             m_owner->m_bendLinkId == lk.linkId)
                ? m_owner->m_bendLive
                : lk.controlOffset;
        const QPainterPath path =
            m_owner->persistentLinkPath(gapIdx, lk.leftMd, lk.rightMd, off);
        if (!lk.dangling && !path.isEmpty())
        {
          resolved.append(&lk);
          paths.append(path);
        }
      }

      if (st.theme.zoneFill && paths.size() >= 2)
      {
        for (int k = 0; k + 1 < paths.size(); ++k)
        {
          QPainterPath band = paths[k];
          band.connectPath(paths[k + 1].toReversed());
          band.closeSubpath();
          const QString &name = resolved[k]->name;
          QColor fill = colored
                            ? PaleoTheme::sectionHorizonColor(name)
                            : wellsection::zoneColor(st.zoneOrder.indexOf(name));
          fill.setAlpha(colored ? 51 : 140);
          p->fillPath(band, fill);
        }
      }

      for (const auto &lk : set->links)
      {
        const double off =
            (m_owner->m_linkDrag == StratigraphySectionView::LinkDrag::Bend &&
             m_owner->m_bendLinkId == lk.linkId)
                ? m_owner->m_bendLive
                : lk.controlOffset;
        const QPainterPath path =
            m_owner->persistentLinkPath(gapIdx, lk.leftMd, lk.rightMd, off);
        QColor color = colored ? PaleoTheme::sectionHorizonColor(lk.name) : st.theme.link;
        Qt::PenStyle style = Qt::SolidLine;
        double width = colored ? 1.6 : st.theme.linkWidth;
        if (lk.status == QLatin1String("review"))
        {
          color = t.warning;
          style = Qt::DashDotLine;
        }
        if (lk.dangling)
        {
          color = t.error;
          style = Qt::DashLine;
        }
        if (lk.source == QLatin1String("manual"))
        {
          if (!lk.dangling)
            style = Qt::SolidLine;
          width += 0.6;
        }
        if (lk.linkId == m_owner->m_hoverLinkId)
          width += 1.0;
        p->setPen(QPen(color, width, style));
        p->setBrush(Qt::NoBrush);
        if (!path.isEmpty())
        {
          p->drawPath(path);
          continue;
        }
        const double yl = std::isfinite(lk.leftMd) ? st.yForMd(gapIdx, lk.leftMd) : qQNaN();
        const double yr = std::isfinite(lk.rightMd) ? st.yForMd(gapIdx + 1, lk.rightMd) : qQNaN();
        if (std::isfinite(yl))
        {
          const double stub = std::min(28.0, (x1 - x0) * 0.4);
          p->drawLine(QPointF(x0, yl), QPointF(x0 + stub, yl));
          p->drawEllipse(QPointF(x0 + stub, yl), 3.0, 3.0);
        }
        else if (std::isfinite(yr))
        {
          const double stub = std::min(28.0, (x1 - x0) * 0.4);
          p->drawLine(QPointF(x1, yr), QPointF(x1 - stub, yr));
          p->drawEllipse(QPointF(x1 - stub, yr), 3.0, 3.0);
        }
      }
    }

    if (m_owner->m_linkDrag == StratigraphySectionView::LinkDrag::NewLink)
    {
      p->setPen(QPen(t.primary, 1.6, Qt::DashLine));
      p->drawLine(m_owner->m_linkDragStartScene, m_owner->m_linkDragCurrentScene);
    }
  }

  StratigraphySectionView *m_owner = nullptr;
};

QGraphicsItem *StratigraphySectionView::createOverlayItem()
{
  return new BoundaryOverlayItem(this);
}

void StratigraphySectionView::relayoutOverlayItem()
{
  if (m_overlayItem)
    static_cast<BoundaryOverlayItem *>(m_overlayItem)->relayout();
}

bool StratigraphySectionView::eventFilter(QObject *watched, QEvent *event)
{
  if (event->type() == QEvent::KeyPress && m_linkDrag != LinkDrag::None)
  {
    auto *ke = static_cast<QKeyEvent *>(event);
    if (ke->key() == Qt::Key_Escape)
    {
      m_linkDrag = LinkDrag::None;
      m_view->viewport()->setCursor(m_linkEditMode && m_editable ? Qt::CrossCursor : Qt::ArrowCursor);
      if (m_overlayItem)
        m_overlayItem->update();
      return true;
    }
  }
  if (event->type() == QEvent::KeyPress && m_dragActive)
  {
    auto *ke = static_cast<QKeyEvent *>(event);
    if (ke->key() == Qt::Key_Escape)
    {
      applyLiveDragMd(m_dragCol, m_dragLabel, m_dragOrigMd);
      m_dragActive = false;
      m_dragMoved = false;
      m_dragCol = -1;
      m_view->viewport()->setCursor(Qt::ArrowCursor);
      updateReadout();
      return true;
    }
  }
  if (watched != m_view->viewport())
    return QWidget::eventFilter(watched, event);

  if (m_linkEditMode && m_editable && handleLinkEditEvent(watched, event))
    return true;

  if (event->type() == QEvent::MouseButtonPress)
  {
    auto *me = static_cast<QMouseEvent *>(event);
    const QPointF sp = m_view->mapToScene(me->pos());
    const int col = m_st.columnAtX(sp.x());
    if (me->button() == Qt::LeftButton && col >= 0 && col < m_baseWells.size())
    {
      const qlonglong wid = m_baseWells[col].wellId;
      m_selectedWellId = wid;
      m_st.selected = col;
      m_header->update();
      m_view->viewport()->update();
      emit wellSelected(wid);
      if (const BoundaryMarker *hit = hitBoundary(col, sp.y()))
      {
        emit boundarySelected(wid, hit->id);
        if (m_editable && !hit->isCandidate)
        {
          const double cursorMd = m_st.mdOfDisplay(col, m_st.displayAtY(sp.y()));
          m_dragActive = true;
          m_dragMoved = false;
          m_dragCol = col;
          m_dragWellId = wid;
          m_dragBoundaryId = hit->id;
          m_dragLabel = hit->label;
          m_dragOrigMd = hit->md;
          m_dragCurrentMd = hit->md;
          m_dragGrabOffset = std::isfinite(cursorMd) ? (hit->md - cursorMd) : 0.0;
          m_dragFreePlacement = me->modifiers().testFlag(Qt::AltModifier);
          m_pressPos = me->pos();
          m_dragRange = m_dragRangeCallback ? m_dragRangeCallback(wid, hit->id)
                                            : QPair<double, double>{0.0, 0.0};
          if (m_overlayItem)
            m_overlayItem->update();
        }
        return true;
      }
      if (const wellsection::CycleSegment *chit = hitCycle(col, sp.x(), sp.y()))
      {
        emit cycleSelected(wid, chit->id);
        return true;
      }
      m_pickPressCol = col;
      m_panning = false;
      m_pickPressPos = me->pos();
      m_lastPanPos = me->pos();
      return true;
    }
    if (me->button() == Qt::RightButton && col >= 0 && col < m_baseWells.size())
    {
      if (const BoundaryMarker *hit = hitBoundary(col, sp.y()))
      {
        emit boundarySelected(m_baseWells[col].wellId, hit->id);
        return true;
      }
      if (const wellsection::CycleSegment *chit = hitCycle(col, sp.x(), sp.y()))
      {
        emit cycleSelected(m_baseWells[col].wellId, chit->id);
        return true;
      }
    }
  }
  else if (event->type() == QEvent::MouseMove)
  {
    auto *me = static_cast<QMouseEvent *>(event);
    const QPointF sp = m_view->mapToScene(me->pos());
    if (m_dragActive)
    {
      const double cursorMd = m_st.mdOfDisplay(m_dragCol, m_st.displayAtY(sp.y()));
      if (!std::isfinite(cursorMd))
        return true;
      if ((me->pos() - m_pressPos).manhattanLength() >= 2)
        m_dragMoved = true;
      double nextMd = cursorMd + m_dragGrabOffset;
      if (m_dragRange.second > m_dragRange.first)
        nextMd = qBound(m_dragRange.first, nextMd, m_dragRange.second);
      m_dragCurrentMd = nextMd;
      m_dragFreePlacement = me->modifiers().testFlag(Qt::AltModifier);
      applyLiveDragMd(m_dragCol, m_dragLabel, nextMd);
      updateReadout(tr("拖动 %1 · MD %2 m").arg(m_dragLabel, QString::number(nextMd, 'f', 2)));
      return true;
    }
    if (m_pickPressCol >= 0 && (me->buttons() & Qt::LeftButton))
    {
      if (!m_panning && (me->pos() - m_pickPressPos).manhattanLength() > 6)
      {
        m_panning = true;
        m_view->viewport()->setCursor(Qt::ClosedHandCursor);
      }
      if (m_panning)
      {
        const QPoint delta = me->pos() - m_lastPanPos;
        m_lastPanPos = me->pos();
        m_hasLockedRange = false;
        m_view->horizontalScrollBar()->setValue(m_view->horizontalScrollBar()->value() - delta.x());
        m_view->verticalScrollBar()->setValue(m_view->verticalScrollBar()->value() - delta.y());
        return true;
      }
    }
    updateIdleHover(sp);
    return false;
  }
  else if (event->type() == QEvent::MouseButtonRelease)
  {
    auto *me = static_cast<QMouseEvent *>(event);
    if (m_dragActive && me->button() == Qt::LeftButton)
    {
      const qlonglong wid = m_dragWellId;
      const QString bid = m_dragBoundaryId;
      const double finalMd = m_dragCurrentMd;
      const bool moved = m_dragMoved;
      const bool freePlace = me->modifiers().testFlag(Qt::AltModifier) || m_dragFreePlacement;
      m_dragActive = false;
      m_dragMoved = false;
      m_dragCol = -1;
      m_view->viewport()->setCursor(Qt::ArrowCursor);
      if (m_overlayItem)
        m_overlayItem->update();
      updateReadout();
      if (moved)
        emit boundaryMoved(wid, bid, finalMd, freePlace);
      return true;
    }
    if (m_pickPressCol >= 0 && me->button() == Qt::LeftButton)
    {
      const int col = m_pickPressCol;
      const bool wasPan = m_panning;
      m_pickPressCol = -1;
      m_panning = false;
      m_view->viewport()->setCursor(Qt::ArrowCursor);
      if (!wasPan && col >= 0 && col < m_baseWells.size())
      {
        const QPointF sp = m_view->mapToScene(me->pos());
        const double md = m_st.mdOfDisplay(col, m_st.displayAtY(sp.y()));
        if (std::isfinite(md))
        {
          m_pickedWellId = m_baseWells[col].wellId;
          m_pickedMd = md;
          if (m_overlayItem)
            m_overlayItem->update();
          emit depthPicked(m_pickedWellId, md);
        }
      }
      return true;
    }
  }
  return QWidget::eventFilter(watched, event);
}

void StratigraphySectionView::updateIdleHover(const QPointF &sp)
{
  const int col = m_st.columnAtX(sp.x());
  const BoundaryMarker *hit = (col >= 0 && m_editable) ? hitBoundary(col, sp.y()) : nullptr;
  if (hit && !hit->isCandidate)
  {
    m_view->viewport()->setCursor(Qt::SizeVerCursor);
    return;
  }
  if (const wellsection::CycleSegment *chit = (col >= 0 ? hitCycle(col, sp.x(), sp.y()) : nullptr))
  {
    m_view->viewport()->setCursor(Qt::PointingHandCursor);
    const QString levelText = chit->level == 3 ? tr("三级") : tr("四级");
    const QString dirText = chit->direction > 0 ? tr("正旋回")
                          : chit->direction < 0 ? tr("反旋回")
                                                : tr("方向待定");
    updateReadout(tr("%1 · %2（%3 · %4）%5–%6 m")
                      .arg(m_st.wells[col].name, chit->name, levelText, dirText)
                      .arg(chit->topMd, 0, 'f', 1)
                      .arg(chit->baseMd, 0, 'f', 1));
    return;
  }
  m_view->viewport()->setCursor(Qt::ArrowCursor);
}

const StratigraphySectionView::BoundaryMarker *StratigraphySectionView::hitBoundary(
    int col, double sceneY) const
{
  if (col < 0 || col >= m_baseWells.size() || !std::isfinite(sceneY))
    return nullptr;
  const qlonglong wid = m_baseWells[col].wellId;
  const auto it = m_boundariesByWell.constFind(wid);
  if (it == m_boundariesByWell.cend())
    return nullptr;
  const BoundaryMarker *best = nullptr;
  double bestDist = 6.0;
  for (const auto &m : it.value())
  {
    if (!std::isfinite(m.md))
      continue;
    const double y = m_st.yForMd(col, m.md);
    if (!std::isfinite(y))
      continue;
    const double dist = std::abs(y - sceneY);
    if (dist < bestDist - 1e-6 ||
        (std::abs(dist - bestDist) <= 1e-6 && best && best->isCandidate && !m.isCandidate))
    {
      bestDist = dist;
      best = &m;
    }
  }
  return best;
}

const wellsection::CycleSegment *StratigraphySectionView::hitCycle(
    int col, double sceneX, double sceneY) const
{
  if (col < 0 || col >= m_st.wells.size() || !std::isfinite(sceneX) || !std::isfinite(sceneY))
    return nullptr;
  const double colLeft = m_st.columnLeft(col);
  double x = colLeft;
  bool inCycleTrack = false;
  double trackLeft = 0.0, trackWidth = 0.0;
  for (const auto &tr : m_st.tpl.tracks)
  {
    const double tw = qBound(24, tr.width, 200);
    if (tr.kind == wellsection::TrackKind::Cycle && sceneX >= x && sceneX <= x + tw)
    {
      inCycleTrack = true;
      trackLeft = x;
      trackWidth = tw;
      break;
    }
    x += tw;
  }
  if (!inCycleTrack)
    return nullptr;

  bool hasL3 = false, hasL4 = false;
  for (const auto &well : m_st.wells)
    for (const auto &c : well.cycles)
      if (c.level == 3) hasL3 = true; else hasL4 = true;
  const bool split = hasL3 && hasL4;
  const bool wantL3 = split && (sceneX < trackLeft + trackWidth * 0.5);

  const double md = m_st.mdOfDisplay(col, m_st.displayAtY(sceneY));
  if (!std::isfinite(md))
    return nullptr;

  const wellsection::CycleSegment *best = nullptr;
  double bestSpan = std::numeric_limits<double>::infinity();
  for (const auto &c : m_st.wells[col].cycles)
  {
    if (split && ((c.level == 3) != wantL3))
      continue;
    if (c.topMd <= md && md <= c.baseMd)
    {
      const double span = c.baseMd - c.topMd;
      if (span < bestSpan)
      {
        bestSpan = span;
        best = &c;
      }
    }
  }
  return best;
}

QPoint StratigraphySectionView::pointForWellCycle(qlonglong wellId, const QString &cycleId) const
{
  const int col = columnIndexForWell(wellId);
  if (col < 0 || col >= m_st.wells.size() || cycleId.isEmpty())
    return {};
  const wellsection::CycleSegment *found = nullptr;
  for (const auto &c : m_st.wells[col].cycles)
    if (c.id == cycleId)
    {
      found = &c;
      break;
    }
  if (!found)
    return {};

  bool hasL3 = false, hasL4 = false;
  for (const auto &well : m_st.wells)
    for (const auto &c : well.cycles)
      if (c.level == 3) hasL3 = true; else hasL4 = true;
  const bool split = hasL3 && hasL4;

  double x = m_st.columnLeft(col);
  for (const auto &tr : m_st.tpl.tracks)
  {
    const double tw = qBound(24, tr.width, 200);
    if (tr.kind == wellsection::TrackKind::Cycle)
    {
      const double sx = split
          ? (found->level == 3 ? x + tw * 0.25 : x + tw * 0.75)
          : (x + tw * 0.5);
      const double sy = m_st.yForMd(col, (found->topMd + found->baseMd) * 0.5);
      return std::isfinite(sy) ? m_view->mapFromScene(QPointF(sx, sy)) : QPoint{};
    }
    x += tw;
  }
  return {};
}

void StratigraphySectionView::applyLiveDragMd(int col, const QString &label, double md)
{
  if (col < 0 || col >= m_st.wells.size() || !std::isfinite(md))
    return;
  auto updateTops = [&](QVector<wellsection::Top> &tops) {
    for (auto &t : tops)
      if (t.name == label)
      {
        t.md = md;
        break;
      }
    std::sort(tops.begin(), tops.end(), [](const auto &a, const auto &b) {
      return a.md < b.md;
    });
  };
  updateTops(m_st.wells[col].tops);
  if (m_st.wells[col].correlationTops)
    updateTops(*m_st.wells[col].correlationTops);
  if (col < m_colItems.size())
    m_colItems[col]->update();
  if (col > 0 && col - 1 < m_gapItems.size())
    m_gapItems[col - 1]->update();
  if (col < m_gapItems.size())
    m_gapItems[col]->update();
  if (m_overlayItem)
    m_overlayItem->update();
}

QPainterPath StratigraphySectionView::persistentLinkPath(
    int gapIdx, double leftMd, double rightMd, double controlOffset) const
{
  if (gapIdx < 0 || gapIdx + 1 >= m_st.wells.size() ||
      !std::isfinite(leftMd) || !std::isfinite(rightMd))
    return {};
  const double yl = m_st.yForMd(gapIdx, leftMd);
  const double yr = m_st.yForMd(gapIdx + 1, rightMd);
  if (!std::isfinite(yl) || !std::isfinite(yr))
    return {};
  const double x0 = m_st.columnRight(gapIdx);
  const double x1 = m_st.columnLeft(gapIdx + 1);
  const QPointF p0(x0, yl);
  const QPointF p1(x1, yr);
  QPainterPath path(p0);
  if (std::abs(controlOffset) > 1e-9)
  {
    const QPointF ctrl((x0 + x1) * 0.5 + controlOffset * (x1 - x0), (yl + yr) * 0.5);
    path.quadTo(ctrl, p1);
  }
  else if (m_st.theme.curvedLinks)
  {
    const double midX = (x0 + x1) * 0.5;
    path.cubicTo(QPointF(midX, yl), QPointF(midX, yr), QPointF(x1, yr));
  }
  else
  {
    path.lineTo(p1);
  }
  return path;
}

QString StratigraphySectionView::hitPersistentLink(
    const QPointF &scenePos, int *gapOut, double *offsetOut) const
{
  QString best;
  double bestDist = 6.0;
  for (int gapIdx : m_st.customLinkGaps)
  {
    if (gapIdx < 0 || gapIdx + 1 >= m_baseWells.size())
      continue;
    const auto *set = correlationLinkSet(
        m_baseWells[gapIdx].wellId, m_baseWells[gapIdx + 1].wellId);
    if (!set)
      continue;
    for (const auto &lk : set->links)
    {
      const double off =
          (m_linkDrag == LinkDrag::Bend && m_bendLinkId == lk.linkId)
              ? m_bendLive
              : lk.controlOffset;
      const QPainterPath path =
          persistentLinkPath(gapIdx, lk.leftMd, lk.rightMd, off);
      for (const auto &poly : path.toSubpathPolygons())
      {
        for (int k = 1; k < poly.size(); ++k)
        {
          const QPointF a = poly[k - 1];
          const QPointF b = poly[k];
          const QPointF d = b - a;
          const double len2 = QPointF::dotProduct(d, d);
          const double u = len2 > 0.0
                               ? qBound(0.0, QPointF::dotProduct(scenePos - a, d) / len2, 1.0)
                               : 0.0;
          const double dist = QLineF(scenePos, a + u * d).length();
          if (dist < bestDist)
          {
            bestDist = dist;
            best = lk.linkId;
            if (gapOut)
              *gapOut = gapIdx;
            if (offsetOut)
              *offsetOut = lk.controlOffset;
          }
        }
      }
    }
  }
  return best;
}

bool StratigraphySectionView::handleLinkEditEvent(QObject *, QEvent *event)
{
  if (event->type() == QEvent::MouseButtonPress)
  {
    auto *me = static_cast<QMouseEvent *>(event);
    const QPointF sp = m_view->mapToScene(me->pos());
    if (me->button() == Qt::RightButton)
    {
      double off = 0.0;
      const QString hit = hitPersistentLink(sp, nullptr, &off);
      if (!hit.isEmpty())
        emit linkMenuRequested(hit, off, me->globalPosition().toPoint());
      return true;
    }
    if (me->button() != Qt::LeftButton)
      return false;
    int hitGap = -1;
    double off = 0.0;
    const QString hit = hitPersistentLink(sp, &hitGap, &off);
    if (!hit.isEmpty() && hitGap >= 0)
    {
      m_linkDrag = LinkDrag::Bend;
      m_bendLinkId = hit;
      m_bendGapWidth = std::max(1.0, m_st.columnLeft(hitGap + 1) - m_st.columnRight(hitGap));
      m_bendMidX = (m_st.columnRight(hitGap) + m_st.columnLeft(hitGap + 1)) * 0.5;
      m_bendLive = off;
      m_view->viewport()->setCursor(Qt::SizeHorCursor);
      if (m_overlayItem)
        m_overlayItem->update();
      return true;
    }
    const int col = m_st.columnAtX(sp.x());
    const double md = (col >= 0 && col < m_baseWells.size())
                          ? m_st.mdOfDisplay(col, m_st.displayAtY(sp.y()))
                          : qQNaN();
    if (std::isfinite(md))
    {
      m_linkDrag = LinkDrag::NewLink;
      m_linkDragCol = col;
      m_linkDragWellId = m_baseWells[col].wellId;
      m_linkDragStartMd = md;
      m_linkDragStartScene = sp;
      m_linkDragCurrentScene = sp;
      m_view->viewport()->setCursor(Qt::CrossCursor);
      if (m_overlayItem)
        m_overlayItem->update();
      return true;
    }
    return false;
  }
  if (event->type() == QEvent::MouseMove)
  {
    auto *me = static_cast<QMouseEvent *>(event);
    const QPointF sp = m_view->mapToScene(me->pos());
    if (m_linkDrag == LinkDrag::Bend)
    {
      m_bendLive = qBound(-1.0, 2.0 * (sp.x() - m_bendMidX) / m_bendGapWidth, 1.0);
      if (m_overlayItem)
        m_overlayItem->update();
      return true;
    }
    if (m_linkDrag == LinkDrag::NewLink)
    {
      m_linkDragCurrentScene = sp;
      if (m_overlayItem)
        m_overlayItem->update();
      return true;
    }
    const QString hit = hitPersistentLink(sp);
    if (hit != m_hoverLinkId)
    {
      m_hoverLinkId = hit;
      if (m_overlayItem)
        m_overlayItem->update();
    }
    m_view->viewport()->setCursor(hit.isEmpty() ? Qt::CrossCursor : Qt::SizeHorCursor);
    return true;
  }
  if (event->type() == QEvent::MouseButtonRelease)
  {
    auto *me = static_cast<QMouseEvent *>(event);
    if (me->button() != Qt::LeftButton || m_linkDrag == LinkDrag::None)
      return false;
    if (m_linkDrag == LinkDrag::Bend)
    {
      const QString id = m_bendLinkId;
      const double off = m_bendLive;
      m_linkDrag = LinkDrag::None;
      m_view->viewport()->setCursor(Qt::CrossCursor);
      if (m_overlayItem)
        m_overlayItem->update();
      emit linkBendDragged(id, off);
      return true;
    }
    const QPointF sp = m_view->mapToScene(me->pos());
    const int endCol = m_st.columnAtX(sp.x());
    const double endMd = (endCol >= 0 && endCol < m_baseWells.size())
                             ? m_st.mdOfDisplay(endCol, m_st.displayAtY(sp.y()))
                             : qQNaN();
    const int startCol = m_linkDragCol;
    const qlonglong startWell = m_linkDragWellId;
    const double startMd = m_linkDragStartMd;
    m_linkDrag = LinkDrag::None;
    m_view->viewport()->setCursor(Qt::CrossCursor);
    if (m_overlayItem)
      m_overlayItem->update();
    if (std::isfinite(endMd) && startCol >= 0 && std::abs(endCol - startCol) == 1 &&
        m_baseWells[endCol].wellId != startWell)
    {
      if (startCol < endCol)
        emit manualLinkDragged(startWell, startMd, m_baseWells[endCol].wellId, endMd);
      else
        emit manualLinkDragged(m_baseWells[endCol].wellId, endMd, startWell, startMd);
    }
    return true;
  }
  return false;
}
