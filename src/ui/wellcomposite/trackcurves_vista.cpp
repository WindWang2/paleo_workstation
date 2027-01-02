// 层：视图
#include "trackcurves_vista.h"

#include "domain/wellvista_palette.h"
#include "ui/common/curvescale.h"
#include "ui/paleotheme_tokens.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace WellComposite
{
namespace
{

QString formatScaleValue(float v)
{
  if (!std::isfinite(v))
    return QStringLiteral("NaN");
  if (std::abs(v) >= 10000.0f || (std::abs(v) < 0.01f && v != 0.0f))
    return QString::number(v, 'g', 3);
  if (std::abs(v) >= 100.0f)
    return QString::number(static_cast<int>(std::round(v)));
  return QString::number(v, 'f', std::abs(v) < 10.0f ? 2 : 1);
}

double normUnclamped(double v, double minVal, double maxVal, bool logScale)
{
  if (!std::isfinite(v) || !std::isfinite(minVal) || !std::isfinite(maxVal))
    return std::numeric_limits<double>::quiet_NaN();
  if (logScale)
  {
    if (v <= 0.0 || minVal <= 0.0 || maxVal <= 0.0)
      return std::numeric_limits<double>::quiet_NaN();
    const double l0 = std::log10(minVal);
    const double l1 = std::log10(maxVal);
    if (std::abs(l1 - l0) < 1e-12)
      return std::numeric_limits<double>::quiet_NaN();
    return (std::log10(v) - l0) / (l1 - l0);
  }
  if (std::abs(maxVal - minVal) < 1e-12)
    return std::numeric_limits<double>::quiet_NaN();
  return (v - minVal) / (maxVal - minVal);
}

int beginSampleIndex(const CurveData &c, double top)
{
  const int n = qMin(c.depths.size(), c.values.size());
  if (n <= 0)
    return 0;
  const bool ordered = std::isfinite(c.depths.first()) &&
                       std::isfinite(c.depths.at(n - 1)) &&
                       c.depths.first() <= c.depths.at(n - 1);
  if (!ordered)
    return 0;
  const int idx = static_cast<int>(
      std::lower_bound(c.depths.cbegin(), c.depths.cbegin() + n, top) - c.depths.cbegin());
  return idx > 0 ? idx - 1 : 0;
}

void fillSignedBands(QPainter &painter, const QVector<double> &ys,
                     const QVector<double> &xA, const QVector<double> &xB,
                     const QColor &posFill, const QColor &negFill)
{
  const int n = ys.size();
  if (n < 2)
    return;
  int start = 0;
  while (start < n - 1)
  {
    const double d0 = xA.at(start) - xB.at(start);
    const bool sign = (d0 >= 0.0);
    int end = start + 1;
    while (end < n && ((xA.at(end) - xB.at(end)) >= 0.0) == sign)
      ++end;

    const QColor &fill = sign ? posFill : negFill;
    if (fill.alpha() > 0 && end - start >= 2)
    {
      QPolygonF poly;
      poly.reserve((end - start) * 2);
      for (int i = start; i < end; ++i)
        poly.append(QPointF(xA.at(i), ys.at(i)));
      for (int i = end - 1; i >= start; --i)
        poly.append(QPointF(xB.at(i), ys.at(i)));
      painter.setPen(Qt::NoPen);
      painter.setBrush(fill);
      painter.drawPolygon(poly);
    }
    start = (end - start >= 2) ? end - 1 : end;
    if (end >= n)
      break;
  }
}

} // namespace

void paintVistaCurveHeader(QPainter &painter, const CurveTrack &track,
                           const QRectF &headerRect, double currentDepth,
                           const QString &windowStatus)
{
  const auto &paper = PaleoTheme::tokens(PaleoTheme::Theme::Light);
  const auto &tok = PaleoTheme::tokens();

  painter.save();
  painter.setClipRect(headerRect);
  painter.fillRect(headerRect, paper.surfaceAlt);
  painter.setPen(paper.border);
  painter.drawLine(headerRect.topRight(), headerRect.bottomRight());
  painter.drawLine(headerRect.bottomLeft(), headerRect.bottomRight());

  const qreal titleH = qMin<qreal>(16.0, headerRect.height() * 0.34);
  QFont fTitle = painter.font();
  fTitle.setPointSize(tok.bodyPt);
  fTitle.setBold(true);
  painter.setFont(fTitle);
  painter.setPen(paper.text);
  const QRectF titleRect(headerRect.left() + 2.0, headerRect.top() + 1.0,
                         qMax<qreal>(0.0, headerRect.width() - 4.0), titleH);
  const QString elidedTitle = painter.fontMetrics().elidedText(
      track.title(), Qt::ElideRight, static_cast<int>(titleRect.width()));
  painter.drawText(titleRect, Qt::AlignCenter, elidedTitle);

  const QVector<CurveData> curves = track.curves();
  if (curves.isEmpty())
  {
    if (!windowStatus.isEmpty())
    {
      painter.setPen(paper.textMuted);
      QFont fStatus = painter.font();
      fStatus.setPointSize(tok.labelPt);
      fStatus.setBold(false);
      painter.setFont(fStatus);
      const QRectF statusRect = headerRect.adjusted(4.0, titleH + 2.0, -4.0, -2.0);
      const QString elided = painter.fontMetrics().elidedText(
          windowStatus, Qt::ElideRight, static_cast<int>(statusRect.width()));
      painter.drawText(statusRect, Qt::AlignHCenter | Qt::AlignTop, elided);
    }
    painter.restore();
    return;
  }

  const int count = curves.size();
  const qreal topY = headerRect.top() + titleH + 1.0;
  const qreal slotH = qMax<qreal>(12.0, (headerRect.bottom() - topY - 1.0) / count);
  QFont fScale = PaleoTheme::monoFont(tok.labelPt);
  fScale.setPointSize(tok.labelPt);
  QFont fName = painter.font();
  fName.setPointSize(tok.labelPt);
  fName.setBold(true);

  for (int i = 0; i < count; ++i)
  {
    const CurveData &c = curves.at(i);
    const qreal y0 = topY + i * slotH;
    const qreal y1 = y0 + slotH;
    const QRectF row(headerRect.left() + 3.0, y0, qMax<qreal>(0.0, headerRect.width() - 6.0), slotH);

    // Top hairline separator
    painter.setPen(QPen(paper.border, 0.5));
    painter.drawLine(QPointF(headerRect.left(), y0), QPointF(headerRect.right(), y0));

    // Left / right scales + centered name(unit)
    const QString leftTxt = formatScaleValue(c.minScale);
    const QString rightTxt = formatScaleValue(c.maxScale);
    QString centerTxt = c.unit.isEmpty() ? c.name : QStringLiteral("%1(%2)").arg(c.name, c.unit);
    if (currentDepth > 0.0 && !c.isEmpty())
    {
      const float val = c.valueAtDepth(static_cast<float>(currentDepth));
      if (std::isfinite(val))
        centerTxt += QStringLiteral(" %1").arg(formatScaleValue(val));
    }

    const qreal textBottom = y1 - 3.0;
    const QRectF textBand(row.left(), row.top(), row.width(), qMax<qreal>(1.0, textBottom - row.top()));
    painter.setPen(c.color);
    painter.setFont(fScale);
    const QFontMetrics fmScale(fScale);
    const int sideW = static_cast<int>(qMin<qreal>(row.width() * 0.28, 46.0));
    if (row.width() > 64.0)
    {
      painter.drawText(QRectF(textBand.left(), textBand.top(), sideW, textBand.height()),
                       Qt::AlignLeft | Qt::AlignVCenter,
                       fmScale.elidedText(leftTxt, Qt::ElideRight, sideW));
      painter.drawText(QRectF(textBand.right() - sideW, textBand.top(), sideW, textBand.height()),
                       Qt::AlignRight | Qt::AlignVCenter,
                       fmScale.elidedText(rightTxt, Qt::ElideLeft, sideW));
    }

    painter.setFont(fName);
    const qreal midPad = row.width() > 64.0 ? sideW + 2.0 : 0.0;
    const QRectF midRect(textBand.left() + midPad, textBand.top(),
                         qMax<qreal>(0.0, textBand.width() - midPad * 2.0), textBand.height());
    const QString elidedName = painter.fontMetrics().elidedText(
        centerTxt, Qt::ElideRight, static_cast<int>(midRect.width()));
    painter.drawText(midRect, Qt::AlignCenter, elidedName);

    // Colored pen-style scale bar rule + end ticks
    const qreal ruleY = y1 - 2.0;
    const qreal penW = std::clamp(static_cast<double>(c.penWidth) + 0.5, 1.4, 2.4);
    painter.setPen(QPen(c.color, penW, c.penStyle));
    painter.drawLine(QPointF(row.left(), ruleY), QPointF(row.right(), ruleY));
    painter.setPen(QPen(c.color, 1.0));
    painter.drawLine(QPointF(row.left(), ruleY - 3.0), QPointF(row.left(), ruleY));
    painter.drawLine(QPointF(row.right(), ruleY - 3.0), QPointF(row.right(), ruleY));

    if (track.wrapAround() && i == 0 && row.width() > 24.0)
    {
      painter.drawLine(QPointF(row.left(), ruleY - 3.0), QPointF(row.left() + 3.0, ruleY - 5.0));
      painter.drawLine(QPointF(row.right(), ruleY - 3.0), QPointF(row.right() - 3.0, ruleY - 5.0));
    }
  }

  painter.restore();
}

void paintVistaLogGrid(QPainter &painter, const QRectF &bodyRect,
                       double minScale, double maxScale, int gridDensity)
{
  if (gridDensity <= 0 || minScale <= 0.0 || maxScale <= 0.0 ||
      std::abs(maxScale - minScale) < 1e-12)
    return;

  const double loVal = qMin(minScale, maxScale);
  const double hiVal = qMax(minScale, maxScale);
  const double loExp = std::log10(qMax(1e-6, loVal));
  const double hiExp = std::log10(qMax(1e-5, hiVal));
  const double span = hiExp - loExp;
  if (span <= 1e-9)
    return;

  const bool reversed = minScale > maxScale;
  const int kMin = static_cast<int>(std::floor(loExp)) - 1;
  const int kMax = static_cast<int>(std::ceil(hiExp)) + 1;
  const bool antialias = painter.testRenderHint(QPainter::Antialiasing);
  painter.setRenderHint(QPainter::Antialiasing, false);

  const QColor majorColor = VistaPalette::logMajorGrid();
  const QColor minorColor = VistaPalette::logMinorGrid();

  for (int k = kMin; k <= kMax; ++k)
  {
    const double base = std::pow(10.0, static_cast<double>(k));
    for (int m = 1; m <= 9; ++m)
    {
      if (m > 1)
      {
        if (gridDensity == 1)
          continue;
        if (gridDensity == 2 && m != 2 && m != 5)
          continue;
      }
      const double v = base * static_cast<double>(m);
      const double lv = std::log10(v);
      if (lv <= loExp + 1e-9 || lv >= hiExp - 1e-9)
        continue;
      double u = (lv - loExp) / span;
      if (reversed)
        u = 1.0 - u;
      const qreal x = bodyRect.left() + u * bodyRect.width();
      painter.setPen(QPen(m == 1 ? majorColor : minorColor, 1.0));
      painter.drawLine(QPointF(x, bodyRect.top()), QPointF(x, bodyRect.bottom()));
    }
  }

  painter.setRenderHint(QPainter::Antialiasing, antialias);
}

void paintVistaCurveFill(QPainter &painter, const CurveTrack &track,
                         const QRectF &bodyRect, double topDepth,
                         double bottomDepth, double pxPerMeter)
{
  const CurveFillMode mode = track.fillMode();
  const QVector<CurveData> curves = track.curves();
  if (mode == CurveFillMode::None || curves.isEmpty())
    return;

  const CurveData &c0 = curves.at(0);
  if (c0.isEmpty())
    return;

  const int n0 = qMin(c0.depths.size(), c0.values.size());
  const double winTop = topDepth - 10.0;
  const double winBottom = bottomDepth + 10.0;
  const bool ordered = std::isfinite(c0.depths.first()) &&
                       std::isfinite(c0.depths.at(n0 - 1)) &&
                       c0.depths.first() <= c0.depths.at(n0 - 1);

  const auto xOf = [&](double v, const CurveData &c) {
    const double u = paleo::curvescale::normaliseClamped(v, c.minScale, c.maxScale, c.isLogarithmic);
    return std::isfinite(u) ? bodyRect.left() + u * bodyRect.width()
                            : std::numeric_limits<double>::quiet_NaN();
  };

  QVector<double> ys;
  QVector<double> xA;
  QVector<double> xB;
  ys.reserve(256);
  xA.reserve(256);
  xB.reserve(256);

  const bool twoCurveMode = (mode == CurveFillMode::DenCnlCrossover ||
                             mode == CurveFillMode::RtRxoInvasion);
  if (twoCurveMode && curves.size() < 2)
    return;

  const double baseNorm = paleo::curvescale::normaliseClamped(
      track.baselineValue(), c0.minScale, c0.maxScale, c0.isLogarithmic);
  const double baseX = std::isfinite(baseNorm)
                           ? bodyRect.left() + baseNorm * bodyRect.width()
                           : bodyRect.center().x();

  const auto flushSegment = [&]() {
    if (ys.size() >= 2)
    {
      if (mode == CurveFillMode::GrSandShale)
        fillSignedBands(painter, ys, xA, xB, VistaPalette::grShaleFill(), VistaPalette::grSandFill());
      else if (mode == CurveFillMode::CaliBitWashout)
        fillSignedBands(painter, ys, xA, xB, VistaPalette::caliWashoutFill(), QColor(Qt::transparent));
      else if (mode == CurveFillMode::DenCnlCrossover)
        fillSignedBands(painter, ys, xA, xB, VistaPalette::shaleCrossoverFill(), VistaPalette::gasCrossoverFill());
      else if (mode == CurveFillMode::RtRxoInvasion)
        fillSignedBands(painter, ys, xA, xB, VistaPalette::invasionHighFill(), VistaPalette::invasionLowFill());
      else
      {
        const QColor fill(c0.color.red(), c0.color.green(), c0.color.blue(), 64);
        fillSignedBands(painter, ys, xA, xB, fill, fill);
      }
    }
    ys.clear();
    xA.clear();
    xB.clear();
  };

  for (int i = beginSampleIndex(c0, winTop); i < n0; ++i)
  {
    const float d = c0.depths.at(i);
    if (ordered && d > winBottom)
      break;
    if (!std::isfinite(d) || d < winTop || d > winBottom)
      continue;
    const double xa = xOf(c0.values.at(i), c0);
    if (!std::isfinite(xa))
    {
      flushSegment();
      continue;
    }

    double xb = baseX;
    if (mode == CurveFillMode::LeftBaseline)
      xb = bodyRect.left();
    else if (mode == CurveFillMode::RightBaseline)
      xb = bodyRect.right();
    else if (mode == CurveFillMode::CaliBitWashout && curves.size() >= 2)
    {
      const double bitVal = curves.at(1).valueAtDepth(d);
      xb = xOf(bitVal, c0);
    }
    else if (twoCurveMode)
    {
      const CurveData &c1 = curves.at(1);
      const double v1 = c1.valueAtDepth(d);
      xb = xOf(v1, c1);
    }
    if (!std::isfinite(xb))
    {
      flushSegment();
      continue;
    }

    ys.append(bodyRect.top() + (d - topDepth) * pxPerMeter);
    xA.append(xa);
    xB.append(xb);
  }
  flushSegment();
}

void paintVistaWrapContinuous(QPainter &painter, const CurveData &c,
                              const QRectF &bodyRect, double topDepth,
                              double bottomDepth, double pxPerMeter)
{
  const int n = qMin(c.depths.size(), c.values.size());
  if (n <= 0 || bodyRect.width() <= 0.0)
    return;

  const double winTop = topDepth - 20.0;
  const double winBottom = bottomDepth + 20.0;
  const bool ordered = std::isfinite(c.depths.first()) &&
                       std::isfinite(c.depths.at(n - 1)) &&
                       c.depths.first() <= c.depths.at(n - 1);

  painter.setPen(QPen(c.color, c.penWidth, c.penStyle));
  painter.setBrush(Qt::NoBrush);

  QVector<QPointF> poly;
  poly.reserve(512);
  int prevBand = 0;
  bool hasPrev = false;

  const auto flush = [&]() {
    if (poly.size() >= 2)
      painter.drawPolyline(poly.constData(), static_cast<int>(poly.size()));
    poly.clear();
  };

  for (int i = beginSampleIndex(c, winTop); i < n; ++i)
  {
    const float d = c.depths.at(i);
    if (ordered && d > winBottom)
      break;
    if (!std::isfinite(d) || d < winTop || d > winBottom)
      continue;

    const double u = paleo::curvescale::normalise(c.values.at(i), c.minScale, c.maxScale, c.isLogarithmic);
    if (!std::isfinite(u))
    {
      flush();
      hasPrev = false;
      continue;
    }

    const int band = static_cast<int>(std::floor(u));
    const double wrapped = u - static_cast<double>(band);
    const qreal x = bodyRect.left() + wrapped * bodyRect.width();
    const qreal y = bodyRect.top() + (d - topDepth) * pxPerMeter;

    if (hasPrev && band != prevBand)
    {
      flush();
      const qreal tickX = band > prevBand ? bodyRect.right() : bodyRect.left();
      const qreal tickDir = band > prevBand ? -3.0 : 3.0;
      painter.drawLine(QPointF(tickX, y), QPointF(tickX + tickDir, y - 3.0));
    }

    poly.append(QPointF(x, y));
    prevBand = band;
    hasPrev = true;
  }
  flush();
}

} // namespace WellComposite
