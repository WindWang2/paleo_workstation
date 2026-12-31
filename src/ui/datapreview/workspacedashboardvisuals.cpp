// 层：视图
#include "workspacedashboardvisuals.h"
#include "../paleotheme.h"
#include "../workspace/workspacelayoutpresets.h"

#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QPaintEvent>
#include <QPixmap>
#include <QStyleOptionButton>
#include <QtMath>

namespace paleo::dashboard {
namespace {

QColor blendAlpha(const QColor &c, int alpha) {
  QColor out = c;
  out.setAlpha(alpha);
  return out;
}

bool drawGeoGlyph(QPainter &p, DashboardIconKind kind, qreal x, qreal y, qreal w, qreal h, const QColor &color) {
  switch (kind) {

  case DashboardIconKind::Workspace: {
    // 地质叠层六边形/菱形工作台徽章
    QPolygonF top;
    top << QPointF(x + w * 0.50, y + h * 0.12)
        << QPointF(x + w * 0.88, y + h * 0.32)
        << QPointF(x + w * 0.50, y + h * 0.52)
        << QPointF(x + w * 0.12, y + h * 0.32);
    p.drawPolygon(top);
    QPainterPath mid;
    mid.moveTo(x + w * 0.14, y + h * 0.54);
    mid.lineTo(x + w * 0.50, y + h * 0.72);
    mid.lineTo(x + w * 0.86, y + h * 0.54);
    p.drawPath(mid);
    QPainterPath bot;
    bot.moveTo(x + w * 0.14, y + h * 0.72);
    bot.lineTo(x + w * 0.50, y + h * 0.90);
    bot.lineTo(x + w * 0.86, y + h * 0.72);
    p.drawPath(bot);
    break;
  }
  case DashboardIconKind::Well: {
    // 井架 + 井口圆环 + 井眼垂线
    p.drawLine(QPointF(x + w * 0.50, y + h * 0.12), QPointF(x + w * 0.24, y + h * 0.86));
    p.drawLine(QPointF(x + w * 0.50, y + h * 0.12), QPointF(x + w * 0.76, y + h * 0.86));
    p.drawLine(QPointF(x + w * 0.34, y + h * 0.56), QPointF(x + w * 0.66, y + h * 0.56));
    p.drawLine(QPointF(x + w * 0.16, y + h * 0.86), QPointF(x + w * 0.84, y + h * 0.86));
    p.setBrush(color);
    p.drawEllipse(QPointF(x + w * 0.50, y + h * 0.34), w * 0.08, h * 0.08);
    break;
  }
  case DashboardIconKind::Survey: {
    // 测区多边形网格
    QRectF box(x + w * 0.14, y + h * 0.16, w * 0.72, h * 0.68);
    p.drawRoundedRect(box, w * 0.10, h * 0.10);
    p.drawLine(QPointF(box.left() + box.width() * 0.33, box.top()),
               QPointF(box.left() + box.width() * 0.33, box.bottom()));
    p.drawLine(QPointF(box.left() + box.width() * 0.67, box.top()),
               QPointF(box.left() + box.width() * 0.67, box.bottom()));
    p.drawLine(QPointF(box.left(), box.top() + box.height() * 0.50),
               QPointF(box.right(), box.top() + box.height() * 0.50));
    break;
  }
  case DashboardIconKind::Assets: {
    // 数据库圆柱堆栈
    QRectF topOval(x + w * 0.18, y + h * 0.14, w * 0.64, h * 0.24);
    p.drawEllipse(topOval);
    p.drawLine(QPointF(topOval.left(), topOval.center().y()),
               QPointF(topOval.left(), y + h * 0.76));
    p.drawLine(QPointF(topOval.right(), topOval.center().y()),
               QPointF(topOval.right(), y + h * 0.76));
    p.drawArc(QRectF(x + w * 0.18, y + h * 0.40, w * 0.64, h * 0.24), 180 * 16, 180 * 16);
    p.drawArc(QRectF(x + w * 0.18, y + h * 0.64, w * 0.64, h * 0.24), 180 * 16, 180 * 16);
    break;
  }
  case DashboardIconKind::PaleoMap: {
    // 等值线古地理图
    QRectF box(x + w * 0.14, y + h * 0.14, w * 0.72, h * 0.72);
    p.drawRoundedRect(box, w * 0.14, h * 0.14);
    QPainterPath wave1;
    wave1.moveTo(x + w * 0.22, y + h * 0.42);
    wave1.cubicTo(x + w * 0.38, y + h * 0.24, x + w * 0.60, y + h * 0.54, x + w * 0.78, y + h * 0.36);
    p.drawPath(wave1);
    QPainterPath wave2;
    wave2.moveTo(x + w * 0.22, y + h * 0.66);
    wave2.cubicTo(x + w * 0.42, y + h * 0.52, x + w * 0.58, y + h * 0.78, x + w * 0.78, y + h * 0.62);
    p.drawPath(wave2);
    break;
  }
  case DashboardIconKind::Map: {
    // 三折地图
    QPainterPath fold;
    fold.moveTo(x + w * 0.14, y + h * 0.26);
    fold.lineTo(x + w * 0.38, y + h * 0.16);
    fold.lineTo(x + w * 0.62, y + h * 0.26);
    fold.lineTo(x + w * 0.86, y + h * 0.16);
    fold.lineTo(x + w * 0.86, y + h * 0.74);
    fold.lineTo(x + w * 0.62, y + h * 0.84);
    fold.lineTo(x + w * 0.38, y + h * 0.74);
    fold.lineTo(x + w * 0.14, y + h * 0.84);
    fold.closeSubpath();
    p.drawPath(fold);
    p.drawLine(QPointF(x + w * 0.38, y + h * 0.16), QPointF(x + w * 0.38, y + h * 0.74));
    p.drawLine(QPointF(x + w * 0.62, y + h * 0.26), QPointF(x + w * 0.62, y + h * 0.84));
    break;
  }
  default:
    return false;
  }
  return true;
}

void drawUiGlyph(QPainter &p, DashboardIconKind kind, qreal x, qreal y, qreal w, qreal h, const QColor &color) {
  switch (kind) {
  case DashboardIconKind::Refresh: {
    QRectF arcR(x + w * 0.18, y + h * 0.18, w * 0.64, h * 0.64);
    p.drawArc(arcR, 35 * 16, 285 * 16);
    p.drawLine(QPointF(x + w * 0.78, y + h * 0.18), QPointF(x + w * 0.78, y + h * 0.40));
    p.drawLine(QPointF(x + w * 0.78, y + h * 0.40), QPointF(x + w * 0.56, y + h * 0.40));
    break;
  }
  case DashboardIconKind::Import: {
    p.drawLine(QPointF(x + w * 0.50, y + h * 0.16), QPointF(x + w * 0.50, y + h * 0.66));
    p.drawLine(QPointF(x + w * 0.30, y + h * 0.46), QPointF(x + w * 0.50, y + h * 0.66));
    p.drawLine(QPointF(x + w * 0.70, y + h * 0.46), QPointF(x + w * 0.50, y + h * 0.66));
    QPainterPath tray;
    tray.moveTo(x + w * 0.18, y + h * 0.64);
    tray.lineTo(x + w * 0.18, y + h * 0.84);
    tray.lineTo(x + w * 0.82, y + h * 0.84);
    tray.lineTo(x + w * 0.82, y + h * 0.64);
    p.drawPath(tray);
    break;
  }
  case DashboardIconKind::DataGraph: {
    const QPointF n1(x + w * 0.24, y + h * 0.28);
    const QPointF n2(x + w * 0.76, y + h * 0.26);
    const QPointF n3(x + w * 0.50, y + h * 0.76);
    p.drawLine(n1, n2);
    p.drawLine(n1, n3);
    p.drawLine(n2, n3);
    p.setBrush(color);
    const qreal nr = w * 0.10;
    p.drawEllipse(n1, nr, nr);
    p.drawEllipse(n2, nr, nr);
    p.drawEllipse(n3, nr, nr);
    break;
  }
  case DashboardIconKind::OpenProject: {
    QPainterPath folder;
    folder.moveTo(x + w * 0.14, y + h * 0.24);
    folder.lineTo(x + w * 0.42, y + h * 0.24);
    folder.lineTo(x + w * 0.50, y + h * 0.34);
    folder.lineTo(x + w * 0.86, y + h * 0.34);
    folder.lineTo(x + w * 0.86, y + h * 0.80);
    folder.lineTo(x + w * 0.14, y + h * 0.80);
    folder.closeSubpath();
    p.drawPath(folder);
    break;
  }
  case DashboardIconKind::NewProject: {
    QPainterPath doc;
    doc.moveTo(x + w * 0.22, y + h * 0.14);
    doc.lineTo(x + w * 0.60, y + h * 0.14);
    doc.lineTo(x + w * 0.78, y + h * 0.32);
    doc.lineTo(x + w * 0.78, y + h * 0.86);
    doc.lineTo(x + w * 0.22, y + h * 0.86);
    doc.closeSubpath();
    p.drawPath(doc);
    p.drawLine(QPointF(x + w * 0.50, y + h * 0.46), QPointF(x + w * 0.50, y + h * 0.70));
    p.drawLine(QPointF(x + w * 0.38, y + h * 0.58), QPointF(x + w * 0.62, y + h * 0.58));
    break;
  }
  case DashboardIconKind::ShieldOk:
  case DashboardIconKind::ShieldWarn:
  case DashboardIconKind::ShieldError: {
    QPainterPath shield;
    shield.moveTo(x + w * 0.50, y + h * 0.12);
    shield.lineTo(x + w * 0.84, y + h * 0.26);
    shield.lineTo(x + w * 0.84, y + h * 0.52);
    shield.quadTo(x + w * 0.84, y + h * 0.76, x + w * 0.50, y + h * 0.88);
    shield.quadTo(x + w * 0.16, y + h * 0.76, x + w * 0.16, y + h * 0.52);
    shield.lineTo(x + w * 0.16, y + h * 0.26);
    shield.closeSubpath();
    p.drawPath(shield);
    if (kind == DashboardIconKind::ShieldOk) {
      p.drawLine(QPointF(x + w * 0.35, y + h * 0.52), QPointF(x + w * 0.46, y + h * 0.63));
      p.drawLine(QPointF(x + w * 0.46, y + h * 0.63), QPointF(x + w * 0.67, y + h * 0.40));
    } else if (kind == DashboardIconKind::ShieldWarn) {
      p.drawLine(QPointF(x + w * 0.50, y + h * 0.36), QPointF(x + w * 0.50, y + h * 0.55));
      p.setBrush(color);
      p.drawEllipse(QPointF(x + w * 0.50, y + h * 0.67), w * 0.04, h * 0.04);
    } else {
      p.drawLine(QPointF(x + w * 0.38, y + h * 0.40), QPointF(x + w * 0.62, y + h * 0.64));
      p.drawLine(QPointF(x + w * 0.62, y + h * 0.40), QPointF(x + w * 0.38, y + h * 0.64));
    }
    break;
  }
  case DashboardIconKind::Checklist: {
    p.drawLine(QPointF(x + w * 0.18, y + h * 0.32), QPointF(x + w * 0.26, y + h * 0.40));
    p.drawLine(QPointF(x + w * 0.26, y + h * 0.40), QPointF(x + w * 0.38, y + h * 0.24));
    p.drawLine(QPointF(x + w * 0.48, y + h * 0.32), QPointF(x + w * 0.84, y + h * 0.32));
    p.drawLine(QPointF(x + w * 0.18, y + h * 0.68), QPointF(x + w * 0.26, y + h * 0.76));
    p.drawLine(QPointF(x + w * 0.26, y + h * 0.76), QPointF(x + w * 0.38, y + h * 0.60));
    p.drawLine(QPointF(x + w * 0.48, y + h * 0.68), QPointF(x + w * 0.84, y + h * 0.68));
    break;
  }
  case DashboardIconKind::History: {
    QRectF circle(x + w * 0.16, y + h * 0.16, w * 0.68, h * 0.68);
    p.drawEllipse(circle);
    p.drawLine(QPointF(x + w * 0.50, y + h * 0.32), QPointF(x + w * 0.50, y + h * 0.52));
    p.drawLine(QPointF(x + w * 0.50, y + h * 0.52), QPointF(x + w * 0.66, y + h * 0.60));
    break;
  }
  case DashboardIconKind::Layout: {
    QRectF box(x + w * 0.14, y + h * 0.16, w * 0.72, h * 0.68);
    p.drawRoundedRect(box, w * 0.10, h * 0.10);
    p.drawLine(QPointF(x + w * 0.48, box.top()), QPointF(x + w * 0.48, box.bottom()));
    p.drawLine(QPointF(x + w * 0.48, y + h * 0.50), QPointF(box.right(), y + h * 0.50));
    break;
  }
  case DashboardIconKind::Horizon: {
    QPainterPath p1;
    p1.moveTo(x + w * 0.14, y + h * 0.30);
    p1.cubicTo(x + w * 0.36, y + h * 0.18, x + w * 0.64, y + h * 0.42, x + w * 0.86, y + h * 0.28);
    p.drawPath(p1);
    QPainterPath p2;
    p2.moveTo(x + w * 0.14, y + h * 0.54);
    p2.cubicTo(x + w * 0.36, y + h * 0.42, x + w * 0.64, y + h * 0.66, x + w * 0.86, y + h * 0.52);
    p.drawPath(p2);
    QPainterPath p3;
    p3.moveTo(x + w * 0.14, y + h * 0.78);
    p3.cubicTo(x + w * 0.36, y + h * 0.66, x + w * 0.64, y + h * 0.90, x + w * 0.86, y + h * 0.76);
    p.drawPath(p3);
    break;
  }
  case DashboardIconKind::Document: {
    QPainterPath doc;
    doc.moveTo(x + w * 0.22, y + h * 0.14);
    doc.lineTo(x + w * 0.58, y + h * 0.14);
    doc.lineTo(x + w * 0.78, y + h * 0.34);
    doc.lineTo(x + w * 0.78, y + h * 0.86);
    doc.lineTo(x + w * 0.22, y + h * 0.86);
    doc.closeSubpath();
    p.drawPath(doc);
    p.drawLine(QPointF(x + w * 0.34, y + h * 0.54), QPointF(x + w * 0.66, y + h * 0.54));
    p.drawLine(QPointF(x + w * 0.34, y + h * 0.70), QPointF(x + w * 0.58, y + h * 0.70));
    break;
  }
  case DashboardIconKind::Reset: {
    QRectF arcR(x + w * 0.20, y + h * 0.20, w * 0.60, h * 0.60);
    p.drawArc(arcR, 145 * 16, -280 * 16);
    p.drawLine(QPointF(x + w * 0.22, y + h * 0.20), QPointF(x + w * 0.22, y + h * 0.42));
    p.drawLine(QPointF(x + w * 0.22, y + h * 0.42), QPointF(x + w * 0.44, y + h * 0.42));
    break;
  }
  case DashboardIconKind::ArrowRight: {
    p.drawLine(QPointF(x + w * 0.20, y + h * 0.50), QPointF(x + w * 0.80, y + h * 0.50));
    p.drawLine(QPointF(x + w * 0.56, y + h * 0.26), QPointF(x + w * 0.80, y + h * 0.50));
    p.drawLine(QPointF(x + w * 0.56, y + h * 0.74), QPointF(x + w * 0.80, y + h * 0.50));
    break;
  }
  default:
    break;
  }
}

void drawVectorGlyph(QPainter &p, DashboardIconKind kind, const QRectF &r, const QColor &color) {
  p.save();
  p.setRenderHint(QPainter::Antialiasing, true);
  const qreal w = r.width();
  const qreal h = r.height();
  const qreal x = r.left();
  const qreal y = r.top();
  const qreal stroke = qMax<qreal>(1.45, w * 0.095);
  p.setPen(QPen(color, stroke, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  p.setBrush(Qt::NoBrush);
  if (!drawGeoGlyph(p, kind, x, y, w, h, color)) {
    drawUiGlyph(p, kind, x, y, w, h, color);
  }
  p.restore();
}

QColor assetChartColor(int index) { return PaleoTheme::dashboardSeriesColor(index); }

} // namespace

QIcon dashboardIcon(DashboardIconKind kind, int logicalSize, const QColor &color) {
  const QColor fg = color.isValid() ? color : PaleoTheme::tokens().text;
  const int dpr = 2;
  QPixmap pm(logicalSize * dpr, logicalSize * dpr);
  pm.setDevicePixelRatio(dpr);
  pm.fill(Qt::transparent);
  QPainter p(&pm);
  drawVectorGlyph(p, kind, QRectF(1.0, 1.0, logicalSize - 2.0, logicalSize - 2.0), fg);
  return QIcon(pm);
}

// ---- DashboardIconBadge ----
DashboardIconBadge::DashboardIconBadge(DashboardIconKind kind, const QColor &accent,
                                       int boxSize, int iconSize, QWidget *parent)
    : QWidget(parent), m_kind(kind), m_accent(accent), m_boxSize(boxSize), m_iconSize(iconSize) {
  setFixedSize(m_boxSize, m_boxSize);
}

void DashboardIconBadge::setKindAndAccent(DashboardIconKind kind, const QColor &accent) {
  m_kind = kind;
  m_accent = accent;
  update();
}

QSize DashboardIconBadge::sizeHint() const { return {m_boxSize, m_boxSize}; }
QSize DashboardIconBadge::minimumSizeHint() const { return {m_boxSize, m_boxSize}; }

void DashboardIconBadge::paintEvent(QPaintEvent *) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing, true);
  const bool dark = PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark;
  const QColor bg = blendAlpha(m_accent, dark ? 52 : 28);
  const QColor border = blendAlpha(m_accent, dark ? 95 : 55);
  const QRectF r = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
  const qreal rad = qMin<qreal>(10.0, m_boxSize * 0.28);
  p.setPen(QPen(border, 1.0));
  p.setBrush(bg);
  p.drawRoundedRect(r, rad, rad);

  const qreal pad = (m_boxSize - m_iconSize) * 0.5;
  const QColor glyphColor = dark ? m_accent.lighter(135) : m_accent;
  drawVectorGlyph(p, m_kind, QRectF(pad, pad, m_iconSize, m_iconSize), glyphColor);
}

// ---- DashboardMiniBar ----
DashboardMiniBar::DashboardMiniBar(const QColor &accent, QWidget *parent)
    : QWidget(parent), m_accent(accent) {
  setFixedHeight(6);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void DashboardMiniBar::setFraction(double ratio) {
  m_ratio = qBound(0.0, ratio, 1.0);
  update();
}

void DashboardMiniBar::setAccent(const QColor &accent) {
  m_accent = accent;
  update();
}

QSize DashboardMiniBar::sizeHint() const { return {120, 6}; }
QSize DashboardMiniBar::minimumSizeHint() const { return {40, 6}; }

void DashboardMiniBar::paintEvent(QPaintEvent *) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing, true);
  const auto &t = PaleoTheme::tokens();
  const QRectF track = QRectF(rect()).adjusted(0, 1, 0, -1);
  const qreal rad = track.height() * 0.5;
  p.setPen(Qt::NoPen);
  p.setBrush(t.surfaceAlt);
  p.drawRoundedRect(track, rad, rad);

  if (m_ratio > 0.005) {
    QRectF fill = track;
    fill.setWidth(qMax<qreal>(track.height(), track.width() * m_ratio));
    p.setBrush(m_accent);
    p.drawRoundedRect(fill, rad, rad);
  }
}

// ---- DashboardCompletionRingWidget ----
DashboardCompletionRingWidget::DashboardCompletionRingWidget(QWidget *parent)
    : QWidget(parent) {
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  setMinimumHeight(148);
}

void DashboardCompletionRingWidget::setProgress(int completedSlots, int totalSlots,
                                                int /*horizonCount*/) {
  m_completed = qMax(0, completedSlots);
  m_total = qMax(0, totalSlots);
  update();
}

QSize DashboardCompletionRingWidget::sizeHint() const { return {260, 152}; }
QSize DashboardCompletionRingWidget::minimumSizeHint() const { return {180, 148}; }

void DashboardCompletionRingWidget::paintEvent(QPaintEvent *) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing, true);
  const auto &t = PaleoTheme::tokens();
  const bool dark = PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark;

  const qreal pct = m_total > 0 ? static_cast<qreal>(m_completed) / m_total : 0.0;
  const int pctInt = qRound(pct * 100.0);

  const qreal ringSize = qMin<qreal>(height() - 12.0, 134.0);
  const qreal stroke = 11.5;
  const qreal cx = width() * 0.5;
  const qreal cy = height() * 0.5;
  const QRectF ringRect(cx - ringSize * 0.5 + stroke * 0.5,
                        cy - ringSize * 0.5 + stroke * 0.5,
                        ringSize - stroke, ringSize - stroke);

  // 背景淡光环
  p.setPen(Qt::NoPen);
  p.setBrush(blendAlpha(t.primary, dark ? 22 : 12));
  p.drawEllipse(ringRect.adjusted(stroke * 0.7, stroke * 0.7, -stroke * 0.7, -stroke * 0.7));

  // 轨道圆环
  QPen trackPen(t.surfaceAlt, stroke, Qt::SolidLine, Qt::RoundCap);
  p.setPen(trackPen);
  p.setBrush(Qt::NoBrush);
  p.drawEllipse(ringRect);

  // 进度弧（语义色：>=80% 绿，>=40% 主蓝，<40% 琥珀）
  const QColor arcColor = pct >= 0.80 ? t.success : (pct >= 0.40 ? t.primary : t.warning);
  if (pct > 0.005) {
    QPen arcPen(arcColor, stroke, Qt::SolidLine, Qt::RoundCap);
    p.setPen(arcPen);
    const int span16 = -qRound(pct * 360.0 * 16.0);
    p.drawArc(ringRect, 90 * 16, span16);
  }

  // 中心大百分比
  QFont numFont = PaleoTheme::monoFont(t.displayPt);
  numFont.setPointSize(t.displayPt + 7);
  numFont.setBold(true);
  p.setFont(numFont);
  p.setPen(t.text);
  const QRectF numRect(cx - ringSize * 0.44, cy - 22.0, ringSize * 0.88, 28.0);
  p.drawText(numRect, Qt::AlignCenter, QStringLiteral("%1%").arg(pctInt));

  // 中心下行副标
  QFont subFont = PaleoTheme::bodyFont(t.labelPt);
  p.setFont(subFont);
  p.setPen(t.textMuted);
  const QString subText = m_total > 0
      ? tr("%1/%2 环节").arg(m_completed).arg(m_total)
      : tr("暂无层位");
  const QRectF subRect(cx - ringSize * 0.44, cy + 8.0, ringSize * 0.88, 18.0);
  p.drawText(subRect, Qt::AlignCenter, subText);
}

// ---- DashboardStageDotsWidget ----
DashboardStageDotsWidget::DashboardStageDotsWidget(const std::array<bool, 5> &present,
                                                   const QString &horizonLabel,
                                                   QWidget *parent)
    : QWidget(parent), m_present(present) {
  static const char *kStageNames[5] = {"测井预测", "地震预测", "单因素图", "编图成果", "图件输出"};
  QStringList tips;
  tips.reserve(5);
  for (int i = 0; i < 5; ++i) {
    tips.append(QStringLiteral("%1：%2").arg(QString::fromUtf8(kStageNames[i]),
                                            present[i] ? tr("已完成") : tr("待补齐")));
  }
  setToolTip(QStringLiteral("%1\n%2").arg(horizonLabel, tips.join(QLatin1Char('\n'))));
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  setFixedHeight(28);
}

QSize DashboardStageDotsWidget::sizeHint() const { return {316, 28}; }
QSize DashboardStageDotsWidget::minimumSizeHint() const { return {250, 28}; }

void DashboardStageDotsWidget::paintEvent(QPaintEvent *) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing, true);
  const auto &t = PaleoTheme::tokens();
  const bool dark = PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark;
  static const char *kShort[5] = {"测井", "地震", "单因素", "编图", "输出"};

  const qreal gap = 5.0;
  const qreal cellW = (width() - gap * 4.0) / 5.0;
  const qreal cellH = height() - 2.0;

  QFont f = PaleoTheme::bodyFont(t.labelPt);
  f.setWeight(QFont::Medium);
  p.setFont(f);

  for (int i = 0; i < 5; ++i) {
    const QRectF r(i * (cellW + gap) + 0.5, 1.0, cellW - 1.0, cellH);
    if (m_present[i]) {
      p.setPen(QPen(blendAlpha(t.success, dark ? 165 : 105), 1.0));
      p.setBrush(blendAlpha(t.success, dark ? 56 : 28));
      const qreal chipRad = t.radiusSm + 2.0;
      p.drawRoundedRect(r, chipRad, chipRad);
      // 左侧小对勾 + 右侧环节名
      const QColor fg = dark ? t.success.lighter(138) : t.successText;
      const qreal cx = r.left() + 7.0;
      const qreal cy = r.center().y();
      p.setPen(QPen(fg, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
      p.drawLine(QPointF(cx, cy), QPointF(cx + 2.8, cy + 2.8));
      p.drawLine(QPointF(cx + 2.8, cy + 2.8), QPointF(cx + 7.4, cy - 2.6));
      p.setPen(fg);
      p.drawText(QRectF(r.left() + 16.0, r.top(), r.width() - 18.0, r.height()),
                 Qt::AlignVCenter | Qt::AlignCenter, QString::fromUtf8(kShort[i]));
    } else {
      p.setPen(QPen(t.border, 1.0, Qt::DashLine));
      p.setBrush(blendAlpha(t.surfaceAlt, dark ? 130 : 175));
      const qreal chipRad = t.radiusSm + 2.0;
      p.drawRoundedRect(r, chipRad, chipRad);
      p.setPen(t.textMuted);
      p.drawText(r, Qt::AlignCenter, QString::fromUtf8(kShort[i]));
    }
  }
}

// ---- DashboardMatrixLegendWidget ----
DashboardMatrixLegendWidget::DashboardMatrixLegendWidget(QWidget *parent)
    : QWidget(parent) {
  setFixedHeight(22);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

QSize DashboardMatrixLegendWidget::sizeHint() const { return {320, 22}; }
QSize DashboardMatrixLegendWidget::minimumSizeHint() const { return {180, 22}; }

void DashboardMatrixLegendWidget::paintEvent(QPaintEvent *) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing, true);
  const auto &t = PaleoTheme::tokens();
  const bool dark = PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark;

  QFont f = PaleoTheme::bodyFont(t.labelPt);
  p.setFont(f);
  const QFontMetrics fm(f);

  qreal x = 0.0;
  const qreal cy = height() * 0.5;

  // 已完成图例
  const QRectF okBox(x, cy - 6.0, 12.0, 12.0);
  p.setPen(QPen(blendAlpha(t.success, dark ? 180 : 120), 1.0));
  p.setBrush(blendAlpha(t.success, dark ? 62 : 34));
  const qreal boxRad = t.radiusSm;
  p.drawRoundedRect(okBox, boxRad, boxRad);
  p.setPen(QPen(dark ? t.success.lighter(135) : t.successText, 1.4, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
  p.drawLine(QPointF(okBox.left() + 3.0, okBox.top() + 6.3), QPointF(okBox.left() + 5.2, okBox.top() + 8.5));
  p.drawLine(QPointF(okBox.left() + 5.2, okBox.top() + 8.5), QPointF(okBox.left() + 9.2, okBox.top() + 3.8));
  x += 16.0;

  const QString okText = tr("已有成果");
  p.setPen(t.textMuted);
  p.drawText(QRectF(x, 0, fm.horizontalAdvance(okText) + 4, height()), Qt::AlignVCenter | Qt::AlignLeft, okText);
  x += fm.horizontalAdvance(okText) + 14.0;

  // 待补齐图例
  const QRectF missBox(x, cy - 6.0, 12.0, 12.0);
  p.setPen(QPen(t.border, 1.0, Qt::DashLine));
  p.setBrush(t.surfaceAlt);
  p.drawRoundedRect(missBox, boxRad, boxRad);
  x += 16.0;

  const QString missText = tr("待补齐环节");
  p.setPen(t.textMuted);
  p.drawText(QRectF(x, 0, width() - x, height()), Qt::AlignVCenter | Qt::AlignLeft,
             fm.elidedText(missText, Qt::ElideRight, qMax(0, static_cast<int>(width() - x))));
}

// ---- DashboardAssetChartWidget ----
DashboardAssetChartWidget::DashboardAssetChartWidget(QWidget *parent)
    : QWidget(parent) {
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void DashboardAssetChartWidget::setBreakdown(const QVector<WorkspaceDashboardAssetTypeStat> &items,
                                             int totalAssets) {
  m_items = items;
  m_totalAssets = qMax(0, totalAssets);
  const int rows = qMin(m_items.size(), 8);
  const int h = rows > 0 ? rows * 36 + 10 : 54;
  setMinimumHeight(h);
  setMaximumHeight(h);
  updateGeometry();
  update();
}

QSize DashboardAssetChartWidget::sizeHint() const {
  const int rows = qMin(m_items.size(), 8);
  return {360, rows > 0 ? rows * 36 + 10 : 54};
}

QSize DashboardAssetChartWidget::minimumSizeHint() const {
  const int rows = qMin(m_items.size(), 8);
  return {200, rows > 0 ? rows * 36 + 10 : 54};
}

void DashboardAssetChartWidget::paintEvent(QPaintEvent *) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing, true);
  const auto &t = PaleoTheme::tokens();

  if (m_items.isEmpty()) {
    p.setFont(PaleoTheme::bodyFont(t.bodyPt));
    p.setPen(t.textMuted);
    p.drawText(rect(), Qt::AlignCenter, tr("尚未登记任何资料资产"));
    return;
  }

  const int rows = qMin(m_items.size(), 8);
  int maxCount = 1;
  for (int i = 0; i < rows; ++i) maxCount = qMax(maxCount, m_items[i].count);

  const QFont labelFont = PaleoTheme::bodyFont(t.bodyPt);
  QFont numFont = PaleoTheme::monoFont(t.labelPt);
  numFont.setWeight(QFont::DemiBold);
  const QFontMetrics lfm(labelFont);

  const qreal labelColW = qMin<qreal>(104.0, width() * 0.34);
  const qreal numColW = 74.0;
  const qreal barLeft = labelColW + 8.0;
  const qreal barW = qMax<qreal>(36.0, width() - barLeft - numColW - 8.0);
  const qreal rowH = 36.0;

  for (int i = 0; i < rows; ++i) {
    const auto &item = m_items[i];
    const qreal y = 4.0 + i * rowH;
    const qreal cy = y + rowH * 0.5;
    const QColor c = assetChartColor(i);

    // 彩色圆点
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawEllipse(QPointF(5.0, cy), 3.8, 3.8);

    // 类别名称
    p.setFont(labelFont);
    p.setPen(t.text);
    const QString elided = lfm.elidedText(item.label, Qt::ElideRight, static_cast<int>(labelColW - 14));
    p.drawText(QRectF(15.0, y, labelColW - 15.0, rowH), Qt::AlignVCenter | Qt::AlignLeft, elided);

    // 背景轨
    const QRectF track(barLeft, cy - 5.0, barW, 10.0);
    p.setPen(Qt::NoPen);
    p.setBrush(t.surfaceAlt);
    const qreal barRad = track.height() * 0.5;
    p.drawRoundedRect(track, barRad, barRad);

    // 彩色比例条；数量为 0 时不绘制，避免显示虚假数据
    if (item.count > 0) {
      const qreal frac = static_cast<qreal>(item.count) / maxCount;
      QRectF fill = track;
      fill.setWidth(qMax<qreal>(10.0, barW * frac));
      p.setBrush(c);
      p.drawRoundedRect(fill, barRad, barRad);
    }

    // 右对齐等宽数量 + 占比
    p.setFont(numFont);
    p.setPen(t.textMuted);
    const int pct = m_totalAssets > 0 ? qRound(100.0 * item.count / m_totalAssets) : 0;
    const QString valText = QStringLiteral("%1 (%2%)").arg(item.count).arg(pct);
    p.drawText(QRectF(width() - numColW, y, numColW, rowH),
               Qt::AlignVCenter | Qt::AlignRight, valText);
  }
}

// ---- DashboardLayoutPresetButton ----
DashboardLayoutPresetButton::DashboardLayoutPresetButton(const QString &presetId,
                                                         const QString &label,
                                                         QWidget *parent)
    : QPushButton(label, parent), m_presetId(presetId), m_label(label) {
  setCursor(Qt::PointingHandCursor);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  setMinimumHeight(62);
}

QSize DashboardLayoutPresetButton::sizeHint() const { return {150, 64}; }
QSize DashboardLayoutPresetButton::minimumSizeHint() const { return {110, 62}; }

void DashboardLayoutPresetButton::paintEvent(QPaintEvent *) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing, true);
  const auto &t = PaleoTheme::tokens();
  const bool dark = PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark;

  QStyleOptionButton opt;
  initStyleOption(&opt);
  const bool hovered = opt.state.testFlag(QStyle::State_MouseOver);
  const bool pressed = opt.state.testFlag(QStyle::State_Sunken);

  const QRectF card = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
  QColor bg = pressed ? t.surfaceAlt : (hovered ? t.surfaceAltRaised : t.surface);
  QColor border = hovered ? t.primary : t.border;
  p.setPen(QPen(border, 1.0));
  p.setBrush(bg);
  const qreal cardRad = t.radiusMd;
  p.drawRoundedRect(card, cardRad, cardRad);

  // 线框缩略图区域（左侧 46x32）
  const qreal thumbW = 44.0;
  const qreal thumbH = 30.0;
  const QRectF thumb(card.left() + 10.0, card.center().y() - thumbH * 0.5, thumbW, thumbH);
  const QColor paneFill = blendAlpha(t.primary, dark ? 48 : 26);
  const QColor paneAlt = blendAlpha(t.textMuted, dark ? 42 : 24);
  const QColor paneBorder = hovered ? t.primary : blendAlpha(t.primary, dark ? 150 : 110);

  const qreal thumbRad = t.radiusSm - 1.0;
  p.setPen(QPen(paneBorder, 1.0));
  using namespace paleo::workspace;
  if (m_presetId == QLatin1String(WorkspaceLayoutPresetIds::kMapDataSplit)) {
    p.setBrush(paneFill);
    p.drawRoundedRect(QRectF(thumb.left(), thumb.top(), thumbW * 0.56, thumbH), thumbRad, thumbRad);
    p.setBrush(paneAlt);
    p.drawRoundedRect(QRectF(thumb.left() + thumbW * 0.62, thumb.top(), thumbW * 0.38, thumbH), thumbRad, thumbRad);
  } else if (m_presetId == QLatin1String(WorkspaceLayoutPresetIds::kGeologyInterpret)) {
    p.setBrush(paneFill);
    p.drawRoundedRect(QRectF(thumb.left(), thumb.top(), thumbW * 0.54, thumbH), thumbRad, thumbRad);
    p.setBrush(paneAlt);
    p.drawRoundedRect(QRectF(thumb.left() + thumbW * 0.60, thumb.top(), thumbW * 0.40, thumbH * 0.45), thumbRad, thumbRad);
    p.drawRoundedRect(QRectF(thumb.left() + thumbW * 0.60, thumb.top() + thumbH * 0.55, thumbW * 0.40, thumbH * 0.45), thumbRad, thumbRad);
  } else if (m_presetId == QLatin1String(WorkspaceLayoutPresetIds::kDataAnalysis)) {
    p.setBrush(paneAlt);
    p.drawRoundedRect(QRectF(thumb.left(), thumb.top(), thumbW * 0.32, thumbH), thumbRad, thumbRad);
    p.setBrush(paneFill);
    p.drawRoundedRect(QRectF(thumb.left() + thumbW * 0.38, thumb.top(), thumbW * 0.62, thumbH), thumbRad, thumbRad);
  } else {
    // 默认单图专注
    p.setBrush(paneFill);
    const qreal fullRad = t.radiusSm;
    p.drawRoundedRect(thumb, fullRad, fullRad);
    p.setPen(QPen(paneBorder, 1.0, Qt::DashLine));
    p.drawLine(QPointF(thumb.left() + 6, thumb.bottom() - 8), QPointF(thumb.right() - 6, thumb.top() + 8));
  }

  // 右侧名称
  QFont f = PaleoTheme::bodyFont(t.bodyPt);
  f.setWeight(QFont::DemiBold);
  p.setFont(f);
  p.setPen(hovered ? t.primaryText : t.text);
  const QRectF textR(thumb.right() + 10.0, card.top() + 6.0,
                     qMax<qreal>(20.0, card.right() - thumb.right() - 18.0),
                     card.height() - 12.0);
  p.drawText(textR, Qt::AlignVCenter | Qt::AlignLeft | Qt::TextWordWrap, m_label);
}

// ---- DashboardEmptyIllustrationWidget ----
DashboardEmptyIllustrationWidget::DashboardEmptyIllustrationWidget(QWidget *parent)
    : QWidget(parent) {
  setFixedSize(148, 96);
}

QSize DashboardEmptyIllustrationWidget::sizeHint() const { return {148, 96}; }
QSize DashboardEmptyIllustrationWidget::minimumSizeHint() const { return {148, 96}; }

void DashboardEmptyIllustrationWidget::paintEvent(QPaintEvent *) {
  QPainter p(this);
  p.setRenderHint(QPainter::Antialiasing, true);
  const auto &t = PaleoTheme::tokens();
  const bool dark = PaleoTheme::currentTheme() == PaleoTheme::Theme::Dark;

  const QRectF box = QRectF(rect()).adjusted(4, 4, -4, -4);
  p.setPen(QPen(blendAlpha(t.primary, dark ? 95 : 55), 1.0));
  p.setBrush(blendAlpha(t.primary, dark ? 28 : 14));
  const qreal boxRad = t.radiusLg + t.spacingXs;
  p.drawRoundedRect(box, boxRad, boxRad);

  // 淡测网背景线
  p.setPen(QPen(blendAlpha(t.border, dark ? 110 : 160), 1.0, Qt::DotLine));
  for (int i = 1; i <= 3; ++i) {
    const qreal gx = box.left() + box.width() * (i / 4.0);
    p.drawLine(QPointF(gx, box.top() + 10), QPointF(gx, box.bottom() - 10));
  }
  for (int i = 1; i <= 2; ++i) {
    const qreal gy = box.top() + box.height() * (i / 3.0);
    p.drawLine(QPointF(box.left() + 10, gy), QPointF(box.right() - 10, gy));
  }

  // 三条地质等值线波浪
  QPainterPath c1;
  c1.moveTo(box.left() + 14, box.top() + 34);
  c1.cubicTo(box.left() + 48, box.top() + 12, box.left() + 92, box.top() + 52, box.right() - 14, box.top() + 26);
  p.setPen(QPen(blendAlpha(t.primary, dark ? 170 : 130), 1.6));
  p.setBrush(Qt::NoBrush);
  p.drawPath(c1);

  QPainterPath c2;
  c2.moveTo(box.left() + 14, box.top() + 58);
  c2.cubicTo(box.left() + 54, box.top() + 36, box.left() + 86, box.top() + 74, box.right() - 14, box.top() + 50);
  p.setPen(QPen(blendAlpha(t.success, dark ? 170 : 135), 1.6));
  p.drawPath(c2);

  // 4 个发光井位点
  const QPointF wells[] = {
      {box.left() + 36, box.top() + 32},
      {box.left() + 76, box.top() + 44},
      {box.left() + 108, box.top() + 30},
      {box.left() + 56, box.top() + 64},
  };
  for (const auto &pt : wells) {
    p.setPen(Qt::NoPen);
    p.setBrush(blendAlpha(t.primary, 45));
    p.drawEllipse(pt, 7.0, 7.0);
    p.setBrush(t.primary);
    p.drawEllipse(pt, 3.2, 3.2);
  }
}

} // namespace paleo::dashboard
