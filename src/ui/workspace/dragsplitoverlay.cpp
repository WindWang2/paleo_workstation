// 层：视图
#include "ui/workspace/dragsplitoverlay.h"

#include "ui/paleotheme_tokens.h"

#include <QPainter>
#include <QPaintEvent>

DragSplitOverlay::DragSplitOverlay(QWidget *parent) : QWidget(parent) {
  setObjectName(QStringLiteral("dragSplitOverlay"));
  setAttribute(Qt::WA_TransparentForMouseEvents, true);
  setAttribute(Qt::WA_NoSystemBackground, true);
  hide();
}

DragSplitOverlay::DropZone DragSplitOverlay::hitTest(const QRect &bounds, const QPoint &pos) {
  if (!bounds.isValid() || !bounds.contains(pos)) {
    return DropZone::None;
  }
  const int edgeW = qMax(12, bounds.width() / 5);
  const int edgeH = qMax(12, bounds.height() / 5);
  const int distLeft = pos.x() - bounds.left();
  const int distRight = bounds.right() - pos.x();
  const int distTop = pos.y() - bounds.top();
  const int distBottom = bounds.bottom() - pos.y();

  const int minDist = qMin(qMin(distLeft, distRight), qMin(distTop, distBottom));
  if (distLeft == minDist && distLeft < edgeW) {
    return DropZone::SplitLeft;
  }
  if (distRight == minDist && distRight < edgeW) {
    return DropZone::SplitRight;
  }
  if (distTop == minDist && distTop < edgeH) {
    return DropZone::SplitTop;
  }
  if (distBottom == minDist && distBottom < edgeH) {
    return DropZone::SplitBottom;
  }
  return DropZone::CenterOverlay;
}

void DragSplitOverlay::setPreview(DropZone zone, bool compatible, const QString &caption) {
  m_zone = zone;
  m_compatible = compatible;
  m_caption = caption;
  if (parentWidget()) {
    setGeometry(parentWidget()->rect());
  }
  if (zone == DropZone::None) {
    hide();
  } else {
    raise();
    show();
    update();
  }
}

void DragSplitOverlay::clearPreview() {
  m_zone = DropZone::None;
  m_caption.clear();
  hide();
}

QRect DragSplitOverlay::zoneRect(const QRect &bounds) const {
  const int halfW = bounds.width() / 2;
  const int halfH = bounds.height() / 2;
  switch (m_zone) {
  case DropZone::SplitLeft:
    return QRect(bounds.left(), bounds.top(), halfW, bounds.height());
  case DropZone::SplitRight:
    return QRect(bounds.left() + halfW, bounds.top(), bounds.width() - halfW, bounds.height());
  case DropZone::SplitTop:
    return QRect(bounds.left(), bounds.top(), bounds.width(), halfH);
  case DropZone::SplitBottom:
    return QRect(bounds.left(), bounds.top() + halfH, bounds.width(), bounds.height() - halfH);
  case DropZone::CenterOverlay:
    return bounds.adjusted(4, 4, -4, -4);
  case DropZone::None:
    return {};
  }
  return {};
}

void DragSplitOverlay::paintEvent(QPaintEvent *) {
  if (m_zone == DropZone::None) {
    return;
  }
  const QRect target = zoneRect(rect());
  if (!target.isValid()) {
    return;
  }
  const auto &t = PaleoTheme::tokens();
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing, true);

  QColor stroke = m_compatible ? t.primaryText : t.textMuted;
  QColor fill = stroke;
  fill.setAlpha(m_compatible ? 24 : 18);

  QPen pen(stroke, m_zone == DropZone::CenterOverlay ? 1.5 : 2.0);
  if (m_zone == DropZone::CenterOverlay || !m_compatible) {
    pen.setStyle(Qt::DashLine);
  }
  p.setPen(pen);
  p.setBrush(fill);
  p.drawRect(target.adjusted(1, 1, -1, -1));

  if (!m_caption.isEmpty()) {
    const QFont f = PaleoTheme::bodyFont();
    p.setFont(f);
    const QFontMetrics fm(f);
    const int padX = t.spacingSm;
    const int padY = t.spacingXs;
    const QSize textSz = fm.size(Qt::TextSingleLine, m_caption);
    const QRect pill(target.center().x() - (textSz.width() / 2 + padX),
                     target.center().y() - (textSz.height() / 2 + padY),
                     textSz.width() + padX * 2,
                     textSz.height() + padY * 2);
    p.setPen(QPen(stroke, 1.0));
    p.setBrush(t.surface);
    p.drawRoundedRect(pill, t.radiusSm, t.radiusSm);
    p.setPen(t.text);
    p.drawText(pill, Qt::AlignCenter, m_caption);
  }
}
