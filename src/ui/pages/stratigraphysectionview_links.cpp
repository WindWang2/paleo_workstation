// 层：视图
#include "stratigraphysectionview.h"

#include "ui/paleotheme_tokens.h"
#include "ui/wellsection/wellsectionscene.h"

#include <QEvent>
#include <QGraphicsItem>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <utility>

namespace {

bool contactDrawn(const QVector<QPair<double, double>> &seen, double yl, double yr) {
  for (const auto &p : seen) {
    if (std::abs(p.first - yl) <= 1.2 && std::abs(p.second - yr) <= 1.2)
      return true;
  }
  return false;
}

double pathDistance(const QPainterPath &path, const QPointF &scenePos) {
  double bestDist = 1e9;
  for (const auto &poly : path.toSubpathPolygons()) {
    for (int k = 1; k < poly.size(); ++k) {
      const QPointF a = poly[k - 1];
      const QPointF b = poly[k];
      const QPointF d = b - a;
      const double len2 = QPointF::dotProduct(d, d);
      const double u = len2 > 0.0
                           ? qBound(0.0, QPointF::dotProduct(scenePos - a, d) / len2, 1.0)
                           : 0.0;
      bestDist = std::min(bestDist, QLineF(scenePos, a + u * d).length());
    }
  }
  return bestDist;
}

void drawConflictBadge(QPainter *p, const QPainterPath &path,
                       const PaleoTheme::ThemeTokens &t) {
  if (path.isEmpty())
    return;
  const QPointF mid = path.pointAtPercent(0.5);
  QFont f = p->font();
  f.setPointSize(std::max(7, t.labelPt - 1));
  f.setBold(true);
  p->save();
  p->setFont(f);
  p->setPen(Qt::NoPen);
  p->setBrush(t.error);
  p->drawEllipse(mid, 6.0, 6.0);
  p->setPen(t.onPrimary);
  p->drawText(QRectF(mid.x() - 6.0, mid.y() - 6.0, 12.0, 12.0),
              Qt::AlignCenter, QStringLiteral("!"));
  p->restore();
}

void drawHorizonMidPill(QPainter *p, const QPainterPath &path, const QString &text,
                      const QColor &accent, const QColor &bgColor,
                      const PaleoTheme::ThemeTokens &t, QVector<double> &usedY) {
  if (path.isEmpty() || text.isEmpty())
    return;
  const QPointF mid = path.pointAtPercent(0.5);
  for (double uy : usedY)
    if (std::abs(uy - mid.y()) < 15.0)
      return;
  usedY.append(mid.y());

  QFont f = p->font();
  f.setPointSize(std::max(7, t.labelPt - 1));
  const QFontMetricsF fm(f);
  const double pw = fm.horizontalAdvance(text) + t.spacingSm;
  const double ph = fm.height() + 1.0;
  const QRectF r(mid.x() - pw * 0.5, mid.y() - ph * 0.5, pw, ph);
  QColor bg = bgColor;
  bg.setAlpha(228);
  p->save();
  p->setFont(f);
  p->setBrush(bg);
  p->setPen(QPen(accent, 0.9));
  p->drawRoundedRect(r, t.radiusSm, t.radiusSm);
  p->setPen(accent);
  p->drawText(r, Qt::AlignCenter | Qt::TextSingleLine, text);
  p->restore();
}

void paintGapZoneFills(
    QPainter *p,
    const wellsectionui::RenderState &st,
    bool colored,
    const QVector<const StratigraphySectionView::CorrelationLink *> &horizonLinks,
    const QVector<const StratigraphySectionView::CorrelationLink *> &l4Links,
    const QVector<const StratigraphySectionView::CorrelationLink *> &l3Links,
    const QVector<const StratigraphySectionView::CorrelationLink *> &legacyFallback,
    bool hasHorizonOrCycle,
    const std::function<QPainterPath(double, double, double)> &makePath,
    const std::function<double(const StratigraphySectionView::CorrelationLink &)> &offsetOf) {
  if (!st.theme.zoneFill)
    return;
  if (horizonLinks.size() >= 2) {
    for (int k = 0; k + 1 < horizonLinks.size(); ++k) {
      const QPainterPath top = makePath(
          horizonLinks[k]->leftMd, horizonLinks[k]->rightMd, offsetOf(*horizonLinks[k]));
      const QPainterPath bot = makePath(
          horizonLinks[k + 1]->leftMd, horizonLinks[k + 1]->rightMd,
          offsetOf(*horizonLinks[k + 1]));
      if (top.isEmpty() || bot.isEmpty()) continue;
      QPainterPath band = top;
      band.connectPath(bot.toReversed());
      band.closeSubpath();
      QColor fill = colored
                        ? PaleoTheme::sectionHorizonColor(horizonLinks[k]->name)
                        : wellsection::zoneColor(st.zoneOrder.indexOf(horizonLinks[k]->name));
      fill.setAlpha(colored ? 46 : 115);
      p->fillPath(band, fill);
    }
  } else if (!hasHorizonOrCycle && legacyFallback.size() >= 2) {
    for (int k = 0; k + 1 < legacyFallback.size(); ++k) {
      const QPainterPath top = makePath(
          legacyFallback[k]->leftMd, legacyFallback[k]->rightMd, offsetOf(*legacyFallback[k]));
      const QPainterPath bot = makePath(
          legacyFallback[k + 1]->leftMd, legacyFallback[k + 1]->rightMd,
          offsetOf(*legacyFallback[k + 1]));
      if (top.isEmpty() || bot.isEmpty()) continue;
      QPainterPath band = top;
      band.connectPath(bot.toReversed());
      band.closeSubpath();
      QColor fill = colored
                        ? PaleoTheme::sectionHorizonColor(legacyFallback[k]->name)
                        : wellsection::zoneColor(st.zoneOrder.indexOf(legacyFallback[k]->name));
      fill.setAlpha(colored ? 51 : 140);
      p->fillPath(band, fill);
    }
  }

  const auto &ribbonSource = !l4Links.isEmpty() ? l4Links : l3Links;
  for (const auto *lk : ribbonSource) {
    if (!std::isfinite(lk->leftBottomMd) || !std::isfinite(lk->rightBottomMd))
      continue;
    const double off = offsetOf(*lk);
    const QPainterPath top = makePath(lk->leftMd, lk->rightMd, off);
    const QPainterPath bot = makePath(lk->leftBottomMd, lk->rightBottomMd, off);
    if (top.isEmpty() || bot.isEmpty()) continue;
    QPainterPath band = top;
    band.connectPath(bot.toReversed());
    band.closeSubpath();
    QColor fill = PaleoTheme::cyclePolarityColor(lk->direction);
    fill.setAlpha(46);
    p->fillPath(band, fill);
  }
}

void paintCycleTierStrokes(
    QPainter *p,
    const wellsectionui::RenderState &st,
    int gapIdx,
    const QString &hoverLinkId,
    const QVector<const StratigraphySectionView::CorrelationLink *> &tier,
    const QString &lvl,
    double baseWidth,
    const std::function<QPainterPath(double, double, double)> &makePath,
    const std::function<double(const StratigraphySectionView::CorrelationLink &)> &offsetOf) {
  QVector<QPair<double, double>> seenContacts;
  for (const auto *lk : tier) {
    const double off = offsetOf(*lk);
    const QPainterPath top = makePath(lk->leftMd, lk->rightMd, off);
    const bool confirmed = lk->status == QLatin1String("confirmed");
    const bool isManual = lk->source == QLatin1String("manual");
    const bool isL4 = lvl == QLatin1String("L4");
    QColor color = isManual ? PaleoTheme::crosswellManualColor()
                            : PaleoTheme::crosswellDraftColor(lvl);
    double w = confirmed ? (baseWidth + 0.3) : baseWidth;
    if (lk->linkId == hoverLinkId) w += 1.0;
    QPen pen(color, w, Qt::SolidLine);
    if (isL4) {
      pen.setStyle(Qt::CustomDashLine);
      pen.setDashPattern({5.0, 3.5});
    }
    p->setPen(pen);
    p->setBrush(Qt::NoBrush);
    if (!top.isEmpty()) {
      const double yl = st.yForMd(gapIdx, lk->leftMd);
      const double yr = st.yForMd(gapIdx + 1, lk->rightMd);
      if (!contactDrawn(seenContacts, yl, yr)) {
        p->drawPath(top);
        seenContacts.append({yl, yr});
      }
    }
    if (std::isfinite(lk->leftBottomMd) && std::isfinite(lk->rightBottomMd)) {
      const QPainterPath bot = makePath(lk->leftBottomMd, lk->rightBottomMd, off);
      if (!bot.isEmpty()) {
        const double yl = st.yForMd(gapIdx, lk->leftBottomMd);
        const double yr = st.yForMd(gapIdx + 1, lk->rightBottomMd);
        if (!contactDrawn(seenContacts, yl, yr)) {
          p->drawPath(bot);
          seenContacts.append({yl, yr});
        }
      }
    }
  }
}

void paintGapNonCycleLinks(
    QPainter *p,
    const wellsectionui::RenderState &st,
    int gapIdx,
    bool colored,
    const QString &hoverLinkId,
    const PaleoTheme::ThemeTokens &t,
    const PaleoTheme::ThemeTokens &light,
    const StratigraphySectionView::CorrelationLinkSet &set,
    const std::function<QPainterPath(double, double, double)> &makePath,
    const std::function<double(const StratigraphySectionView::CorrelationLink &)> &offsetOf) {
  const double x0 = st.columnRight(gapIdx);
  const double x1 = st.columnLeft(gapIdx + 1);
  const double gapW = x1 - x0;
  QVector<double> usedHorizonLabelY;
  for (const auto &lk : set.links) {
    const bool isL3L4 = (lk.level == QLatin1String("L4") || lk.level == QLatin1String("L3"));
    if (isL3L4 && !lk.dangling && !lk.conflict)
      continue;

    const double off = offsetOf(lk);
    const QPainterPath path = makePath(lk.leftMd, lk.rightMd, off);
    QColor color = colored ? PaleoTheme::sectionHorizonColor(lk.name) : st.theme.link;
    Qt::PenStyle style = Qt::SolidLine;
    double width = (lk.level == QLatin1String("horizon"))
                       ? 1.85
                       : (colored ? 1.6 : st.theme.linkWidth);
    if (lk.source == QLatin1String("manual")) {
      color = PaleoTheme::crosswellManualColor();
      style = (lk.status == QLatin1String("confirmed")) ? Qt::SolidLine : Qt::DashLine;
      width = 2.2;
    } else if (lk.status == QLatin1String("review") && lk.level != QLatin1String("horizon")) {
      color = PaleoTheme::crosswellDraftColor(lk.level);
      style = Qt::DashDotLine;
    }
    if (lk.conflict) {
      color = t.error;
      color.setAlpha(185);
      style = Qt::DotLine;
      width = 1.4;
    }
    if (lk.dangling) {
      color = t.error;
      style = Qt::DashLine;
      width = 1.6;
    }
    if (lk.linkId == hoverLinkId) width += 1.0;

    p->setPen(QPen(color, width, style));
    p->setBrush(Qt::NoBrush);
    if (!path.isEmpty()) {
      p->drawPath(path);
      if (lk.conflict && gapW >= 36.0)
        drawConflictBadge(p, path, t);
      else if (lk.level == QLatin1String("horizon") && !lk.dangling && gapW >= 54.0)
        drawHorizonMidPill(p, path, lk.name, color, light.surface, t, usedHorizonLabelY);
      continue;
    }

    const double yl = std::isfinite(lk.leftMd) ? st.yForMd(gapIdx, lk.leftMd) : qQNaN();
    const double yr = std::isfinite(lk.rightMd) ? st.yForMd(gapIdx + 1, lk.rightMd) : qQNaN();
    const double stub = std::min(28.0, gapW * 0.4);
    if (std::isfinite(yl)) {
      p->drawLine(QPointF(x0, yl), QPointF(x0 + stub, yl));
      p->drawEllipse(QPointF(x0 + stub, yl), 3.0, 3.0);
    } else if (std::isfinite(yr)) {
      p->drawLine(QPointF(x1, yr), QPointF(x1 - stub, yr));
      p->drawEllipse(QPointF(x1 - stub, yr), 3.0, 3.0);
    }
  }
}

} // namespace

void StratigraphySectionView::paintPersistentLinks(QPainter *p) const {
  const auto &st = m_st;
  const auto &t = PaleoTheme::tokens();
  const auto &light = PaleoTheme::tokens(PaleoTheme::Theme::Light);
  const bool colored = (m_themeId == QLatin1String("colored"));

  for (int gapIdx : st.customLinkGaps) {
    if (gapIdx < 0 || gapIdx + 1 >= m_baseWells.size() || gapIdx + 1 >= st.wells.size())
      continue;
    const auto *set = correlationLinkSet(
        m_baseWells[gapIdx].wellId, m_baseWells[gapIdx + 1].wellId);
    if (!set || set->links.isEmpty())
      continue;

    const auto offsetOf = [&](const CorrelationLink &lk) {
      return (m_linkDrag == LinkDrag::Bend && m_bendLinkId == lk.linkId)
                 ? m_bendLive
                 : lk.controlOffset;
    };
    const auto makePath = [&](double leftMd, double rightMd, double off) {
      return persistentLinkPath(gapIdx, leftMd, rightMd, off);
    };

    QVector<const CorrelationLink *> horizonLinks;
    QVector<const CorrelationLink *> l4Links;
    QVector<const CorrelationLink *> l3Links;
    QVector<const CorrelationLink *> legacyFallback;
    bool hasHorizonOrCycle = false;

    for (const auto &lk : set->links) {
      if (lk.level == QLatin1String("horizon")) {
        hasHorizonOrCycle = true;
        if (!lk.dangling && !lk.conflict) horizonLinks.append(&lk);
      } else if (lk.level == QLatin1String("L4") || lk.level == QLatin1String("L3")) {
        hasHorizonOrCycle = true;
        if (!lk.dangling && !lk.conflict) {
          if (lk.level == QLatin1String("L3")) l3Links.append(&lk);
          else l4Links.append(&lk);
        }
      } else if (!lk.dangling && !lk.conflict) {
        legacyFallback.append(&lk);
      }
    }

    paintGapZoneFills(p, st, colored, horizonLinks, l4Links, l3Links, legacyFallback,
                      hasHorizonOrCycle, makePath, offsetOf);
    paintCycleTierStrokes(p, st, gapIdx, m_hoverLinkId, l4Links,
                          QStringLiteral("L4"), 1.2, makePath, offsetOf);
    paintCycleTierStrokes(p, st, gapIdx, m_hoverLinkId, l3Links,
                          QStringLiteral("L3"), 1.8, makePath, offsetOf);
    paintGapNonCycleLinks(p, st, gapIdx, colored, m_hoverLinkId, t, light,
                          *set, makePath, offsetOf);
  }

  if (m_linkDrag == LinkDrag::NewLink) {
    p->setPen(QPen(t.primary, 1.6, Qt::DashLine));
    p->drawLine(m_linkDragStartScene, m_linkDragCurrentScene);
  }
}

QString StratigraphySectionView::linkHoverSummary(const QString &linkId) const {
  if (linkId.isEmpty())
    return {};
  for (const auto &set : m_linkSets) {
    for (const auto &lk : set.links) {
      if (lk.linkId != linkId)
        continue;
      const QString levelText =
          lk.source == QLatin1String("manual") ? tr("人工")
          : lk.level == QLatin1String("horizon") ? tr("大层")
          : lk.level == QLatin1String("L3") ? tr("三级旋回")
          : lk.level == QLatin1String("L4") ? tr("四级旋回")
                                            : lk.level;
      const QString stateText =
          lk.dangling ? tr("端点缺失")
          : lk.conflict ? tr("顺序冲突·待复核")
          : lk.status == QLatin1String("confirmed") ? tr("已确认")
                                                    : tr("待复核");
      QString depthText;
      if (std::isfinite(lk.leftBottomMd) && std::isfinite(lk.rightBottomMd)) {
        depthText = tr("左 %1–%2 m ↔ 右 %3–%4 m")
                        .arg(lk.leftMd, 0, 'f', 1)
                        .arg(lk.leftBottomMd, 0, 'f', 1)
                        .arg(lk.rightMd, 0, 'f', 1)
                        .arg(lk.rightBottomMd, 0, 'f', 1);
      } else {
        depthText = tr("左 %1 m ↔ 右 %2 m")
                        .arg(std::isfinite(lk.leftMd) ? QString::number(lk.leftMd, 'f', 1)
                                                      : QStringLiteral("—"),
                             std::isfinite(lk.rightMd) ? QString::number(lk.rightMd, 'f', 1)
                                                       : QStringLiteral("—"));
      }
      QString out = tr("连线 %1（%2 · %3） · %4").arg(lk.name, levelText, stateText, depthText);
      if (lk.source != QLatin1String("manual") && lk.score > 0.0 &&
          lk.level != QLatin1String("horizon")) {
        out += tr(" · 相似分 %1").arg(lk.score, 0, 'f', 2);
      }
      if (!lk.reviewReason.isEmpty())
        out += QStringLiteral(" · ") + lk.reviewReason;
      return out;
    }
  }
  return {};
}

QPainterPath StratigraphySectionView::persistentLinkPath(
    int gapIdx, double leftMd, double rightMd, double controlOffset) const {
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
  if (std::abs(controlOffset) > 1e-9) {
    const QPointF ctrl((x0 + x1) * 0.5 + controlOffset * (x1 - x0), (yl + yr) * 0.5);
    path.quadTo(ctrl, p1);
  } else if (m_st.theme.curvedLinks) {
    const double midX = (x0 + x1) * 0.5;
    path.cubicTo(QPointF(midX, yl), QPointF(midX, yr), QPointF(x1, yr));
  } else {
    path.lineTo(p1);
  }
  return path;
}

QString StratigraphySectionView::hitPersistentLink(
    const QPointF &scenePos, int *gapOut, double *offsetOut) const {
  QString best;
  double bestDist = 6.0;
  bool bestManual = false;
  for (int gapIdx : m_st.customLinkGaps) {
    if (gapIdx < 0 || gapIdx + 1 >= m_baseWells.size())
      continue;
    const auto *set = correlationLinkSet(
        m_baseWells[gapIdx].wellId, m_baseWells[gapIdx + 1].wellId);
    if (!set)
      continue;
    for (const auto &lk : set->links) {
      const double off =
          (m_linkDrag == LinkDrag::Bend && m_bendLinkId == lk.linkId)
              ? m_bendLive
              : lk.controlOffset;
      double dist = pathDistance(persistentLinkPath(gapIdx, lk.leftMd, lk.rightMd, off), scenePos);
      if (std::isfinite(lk.leftBottomMd) && std::isfinite(lk.rightBottomMd)) {
        dist = std::min(dist, pathDistance(
            persistentLinkPath(gapIdx, lk.leftBottomMd, lk.rightBottomMd, off), scenePos));
      }
      const bool isManual = (lk.source == QLatin1String("manual"));
      if (dist < bestDist - 1e-6 || (std::abs(dist - bestDist) <= 1e-6 && isManual && !bestManual)) {
        bestDist = dist;
        best = lk.linkId;
        bestManual = isManual;
        if (gapOut) *gapOut = gapIdx;
        if (offsetOut) *offsetOut = lk.controlOffset;
      }
    }
  }
  return best;
}

bool StratigraphySectionView::handleLinkEditEvent(QObject *, QEvent *event) {
  if (event->type() == QEvent::MouseButtonPress) {
    auto *me = static_cast<QMouseEvent *>(event);
    const QPointF sp = m_view->mapToScene(me->pos());
    if (me->button() == Qt::RightButton) {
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
    if (!hit.isEmpty() && hitGap >= 0) {
      m_linkDrag = LinkDrag::Bend;
      m_bendLinkId = hit;
      m_bendGapWidth = std::max(1.0, m_st.columnLeft(hitGap + 1) - m_st.columnRight(hitGap));
      m_bendMidX = (m_st.columnRight(hitGap) + m_st.columnLeft(hitGap + 1)) * 0.5;
      m_bendLive = off;
      m_view->viewport()->setCursor(Qt::SizeHorCursor);
      if (m_overlayItem) m_overlayItem->update();
      return true;
    }
    const int col = m_st.columnAtX(sp.x());
    const double md = (col >= 0 && col < m_baseWells.size())
                          ? m_st.mdOfDisplay(col, m_st.displayAtY(sp.y()))
                          : qQNaN();
    if (std::isfinite(md)) {
      m_linkDrag = LinkDrag::NewLink;
      m_linkDragCol = col;
      m_linkDragWellId = m_baseWells[col].wellId;
      m_linkDragStartMd = md;
      m_linkDragStartScene = sp;
      m_linkDragCurrentScene = sp;
      m_view->viewport()->setCursor(Qt::CrossCursor);
      if (m_overlayItem) m_overlayItem->update();
      return true;
    }
    return false;
  }
  if (event->type() == QEvent::MouseMove) {
    auto *me = static_cast<QMouseEvent *>(event);
    const QPointF sp = m_view->mapToScene(me->pos());
    if (m_linkDrag == LinkDrag::Bend) {
      m_bendLive = qBound(-1.0, 2.0 * (sp.x() - m_bendMidX) / m_bendGapWidth, 1.0);
      if (m_overlayItem) m_overlayItem->update();
      return true;
    }
    if (m_linkDrag == LinkDrag::NewLink) {
      m_linkDragCurrentScene = sp;
      if (m_overlayItem) m_overlayItem->update();
      return true;
    }
    const QString hit = hitPersistentLink(sp);
    if (hit != m_hoverLinkId) {
      m_hoverLinkId = hit;
      if (m_overlayItem) m_overlayItem->update();
      updateReadout(hit.isEmpty() ? QString() : linkHoverSummary(hit));
    }
    m_view->viewport()->setCursor(hit.isEmpty() ? Qt::CrossCursor : Qt::SizeHorCursor);
    return true;
  }
  if (event->type() == QEvent::MouseButtonRelease) {
    auto *me = static_cast<QMouseEvent *>(event);
    if (me->button() != Qt::LeftButton || m_linkDrag == LinkDrag::None)
      return false;
    if (m_linkDrag == LinkDrag::Bend) {
      const QString id = m_bendLinkId;
      const double off = m_bendLive;
      m_linkDrag = LinkDrag::None;
      m_view->viewport()->setCursor(Qt::CrossCursor);
      if (m_overlayItem) m_overlayItem->update();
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
    if (m_overlayItem) m_overlayItem->update();
    if (std::isfinite(endMd) && startCol >= 0 && std::abs(endCol - startCol) == 1 &&
        m_baseWells[endCol].wellId != startWell) {
      if (startCol < endCol)
        emit manualLinkDragged(startWell, startMd, m_baseWells[endCol].wellId, endMd);
      else
        emit manualLinkDragged(m_baseWells[endCol].wellId, endMd, startWell, startMd);
    }
    return true;
  }
  return false;
}
