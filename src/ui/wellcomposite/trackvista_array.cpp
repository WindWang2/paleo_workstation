// 层：视图
#include "trackvista.h"

#include "trackcurves_vista.h"
#include "ui/common/curvescale.h"
#include "ui/paleotheme_tokens.h"

#include <QCoreApplication>
#include <QImage>
#include <algorithm>
#include <cmath>

namespace WellComposite
{
namespace
{
QString vaTr(const char *s)
{
  return QCoreApplication::translate("WellComposite::VistaTrack", s);
}

void drawArrayHeader(QPainter &painter, const QRectF &rect, const QString &title,
                     const QString &leftLbl, const QString &midLbl, const QString &rightLbl,
                     bool withColorBar, bool fmiThermal, bool vdlBar)
{
  const auto &paper = PaleoTheme::tokens(PaleoTheme::Theme::Light);
  const auto &tok = PaleoTheme::tokens();
  painter.save();
  painter.setClipRect(rect);
  painter.fillRect(rect, paper.surfaceAlt);
  painter.setPen(paper.border);
  painter.drawLine(rect.topRight(), rect.bottomRight());
  painter.drawLine(rect.bottomLeft(), rect.bottomRight());

  QFont fTitle = painter.font();
  fTitle.setPointSize(tok.bodyPt);
  fTitle.setBold(true);
  painter.setFont(fTitle);
  painter.setPen(paper.text);
  const QRectF rTitle(rect.left() + 2.0, rect.top() + 2.0,
                      qMax<qreal>(0.0, rect.width() - 4.0), 16.0);
  painter.drawText(rTitle, Qt::AlignCenter,
                   painter.fontMetrics().elidedText(title, Qt::ElideRight,
                                                    static_cast<int>(rTitle.width())));

  QFont fScale = PaleoTheme::monoFont(tok.labelPt);
  fScale.setPointSize(tok.labelPt);
  painter.setFont(fScale);
  painter.setPen(paper.textMuted);
  const QRectF rLabels(rect.left() + 4.0, rTitle.bottom() + 2.0,
                       qMax<qreal>(0.0, rect.width() - 8.0), 14.0);
  painter.drawText(rLabels, Qt::AlignLeft | Qt::AlignVCenter, leftLbl);
  painter.drawText(rLabels, Qt::AlignCenter, midLbl);
  painter.drawText(rLabels, Qt::AlignRight | Qt::AlignVCenter, rightLbl);

  if (withColorBar)
  {
    const qreal barY = rect.bottom() - 12.0;
    const qreal barW = qMax<qreal>(12.0, rect.width() - 10.0);
    const QRectF bar(rect.left() + 5.0, barY, barW, 8.0);
    const int steps = qMax(8, static_cast<int>(barW));
    for (int i = 0; i < steps; ++i)
    {
      const float t = static_cast<float>(i) / static_cast<float>(qMax(1, steps - 1));
      const QColor col = vdlBar ? VistaPalette::sampleVdl(t * 2.0f - 1.0f)
                                : VistaPalette::sampleFmi(t, fmiThermal);
      painter.fillRect(QRectF(bar.left() + i, bar.top(), 1.5, bar.height()), col);
    }
    painter.setPen(paper.border);
    painter.drawRect(bar);
  }
  painter.restore();
}

void drawSimpleFrame(QPainter &painter, const QRectF &bodyRect)
{
  const auto &paper = PaleoTheme::tokens(PaleoTheme::Theme::Light);
  painter.fillRect(bodyRect, paper.surface);
  painter.setPen(paper.border);
  painter.drawLine(bodyRect.topRight(), bodyRect.bottomRight());
}

QVector<CurveData> collectChannelsByPrefix(const QVector<CurveData> &pool,
                                           const QStringList &prefixes)
{
  QVector<CurveData> out;
  for (const auto &c : pool)
  {
    if (c.isEmpty())
      continue;
    const QString up = c.name.toUpper();
    for (const QString &pf : prefixes)
    {
      if (up.startsWith(pf))
      {
        out.append(c);
        break;
      }
    }
  }
  std::sort(out.begin(), out.end(),
            [](const CurveData &a, const CurveData &b) { return a.name < b.name; });
  return out;
}
} // namespace

// ----------------------------------------------------------------------------
// 15. GasChromatographTrack
// ----------------------------------------------------------------------------
GasChromatographTrack::GasChromatographTrack(const QString &title, qreal width)
  : m_width(width)
{
  m_title = title.isEmpty() ? vaTr("气测录井") : title;
}

void GasChromatographTrack::populateFromCurves(const QVector<CurveData> &pool)
{
  m_curves.clear();
  struct Spec { QStringList aliases; QColor col; float w; Qt::PenStyle st; };
  const QVector<Spec> specs = {
      {{QStringLiteral("TG"), QStringLiteral("GTOT"), QStringLiteral("TOTAL_GAS")},
       VistaPalette::gasTgPen(), 1.6f, Qt::SolidLine},
      {{QStringLiteral("C1")}, VistaPalette::gasC1(), 1.2f, Qt::SolidLine},
      {{QStringLiteral("C2")}, VistaPalette::gasC2(), 1.1f, Qt::DashLine},
      {{QStringLiteral("C3")}, VistaPalette::gasC3(), 1.1f, Qt::DashDotLine},
      {{QStringLiteral("C4"), QStringLiteral("IC4"), QStringLiteral("NC4")},
       VistaPalette::gasC4(), 1.0f, Qt::DotLine},
  };
  for (const auto &sp : specs)
  {
    if (const CurveData *src = VistaPetrophys::findCurveByAliases(pool, sp.aliases))
    {
      CurveData c = *src;
      c.minScale = 0.01f;
      c.maxScale = 100.0f;
      c.isLogarithmic = true;
      c.color = sp.col;
      c.penWidth = sp.w;
      c.penStyle = sp.st;
      c.unit = QStringLiteral("%");
      m_curves.append(c);
    }
  }
}

QString GasChromatographTrack::trackToolTip(double depth) const
{
  if (m_curves.isEmpty())
    return title();
  QStringList rows{title()};
  for (const auto &c : m_curves)
    rows << QStringLiteral("%1: %2 %")
                .arg(c.name, QString::number(c.valueAtDepth(static_cast<float>(depth)), 'f', 3));
  return rows.join(QLatin1Char('\n'));
}

void GasChromatographTrack::paintHeader(QPainter &painter, const QRectF &headerRect, double /*currentDepth*/)
{
  drawArrayHeader(painter, headerRect, title(), QStringLiteral("0.01"),
                  vaTr("TG/C1-C4 (%)"), QStringLiteral("100"), false, false, false);
}

void GasChromatographTrack::paintBody(QPainter &painter, const QRectF &bodyRect,
                                      double topDepth, double bottomDepth, double pxPerMeter)
{
  painter.save();
  painter.setClipRect(bodyRect);
  drawSimpleFrame(painter, bodyRect);
  if (m_curves.isEmpty())
  {
    paintVistaMissingState(painter, bodyRect, title(),
                           {QStringLiteral("TG"), QStringLiteral("C1"),
                            QStringLiteral("C2"), QStringLiteral("C3")});
    painter.restore();
    return;
  }

  paintVistaLogGrid(painter, bodyRect, 0.01, 100.0, 3);
  for (int idx = 0; idx < m_curves.size(); ++idx)
  {
    const CurveData &c = m_curves.at(idx);
    const int n = qMin(c.depths.size(), c.values.size());
    QVector<QPointF> pts;
    for (int i = 0; i < n; ++i)
    {
      const float d = c.depths.at(i);
      const float v = c.values.at(i);
      if (d < topDepth - 10.0 || d > bottomDepth + 10.0 || !std::isfinite(v) || v <= 0.0f)
        continue;
      const double u = paleo::curvescale::normaliseClamped(v, 0.01, 100.0, true);
      if (std::isfinite(u))
        pts.append(QPointF(bodyRect.left() + u * bodyRect.width(),
                           bodyRect.top() + (d - topDepth) * pxPerMeter));
    }
    if (pts.size() >= 2)
    {
      if (idx == 0)
      {
        QPolygonF area = pts;
        area.append(QPointF(bodyRect.left(), pts.last().y()));
        area.append(QPointF(bodyRect.left(), pts.first().y()));
        painter.setPen(Qt::NoPen);
        painter.setBrush(VistaPalette::gasTgFill());
        painter.drawPolygon(area);
      }
      painter.setPen(QPen(c.color, c.penWidth, c.penStyle));
      painter.setBrush(Qt::NoBrush);
      painter.drawPolyline(pts.constData(), static_cast<int>(pts.size()));
    }
  }
  painter.restore();
}

// ----------------------------------------------------------------------------
// 16. StickPlotTrack
// ----------------------------------------------------------------------------
StickPlotTrack::StickPlotTrack(const QString &title, qreal width)
  : m_width(width)
{
  m_title = title.isEmpty() ? vaTr("岩心物性") : title;
}

void StickPlotTrack::populateFromCurves(const QVector<CurveData> &continuous,
                                        const QVector<CurveData> &discrete)
{
  m_series.clear();
  const auto findAny = [&](const QStringList &aliases) -> const CurveData * {
    if (const CurveData *d = VistaPetrophys::findCurveByAliases(discrete, aliases))
      return d;
    return VistaPetrophys::findCurveByAliases(continuous, aliases);
  };
  if (const CurveData *cpor = findAny({QStringLiteral("CPOR"), QStringLiteral("POR_CORE")}))
  {
    CurveData c = *cpor;
    c.minScale = 0.0f;
    c.maxScale = 35.0f;
    c.color = VistaPalette::stickPor();
    c.unit = QStringLiteral("%");
    m_series.append(c);
  }
  if (const CurveData *cperm = findAny({QStringLiteral("CPERM"), QStringLiteral("PERM_CORE")}))
  {
    CurveData c = *cperm;
    c.minScale = 0.1f;
    c.maxScale = 1000.0f;
    c.isLogarithmic = true;
    c.color = VistaPalette::stickPerm();
    c.unit = QStringLiteral("mD");
    m_series.append(c);
  }
  if (m_series.isEmpty())
  {
    for (const auto &d : discrete)
    {
      if (!d.isEmpty() && m_series.size() < 2)
      {
        CurveData c = d;
        c.color = m_series.isEmpty() ? VistaPalette::stickPor() : VistaPalette::stickPerm();
        m_series.append(c);
      }
    }
  }
}

QString StickPlotTrack::trackToolTip(double depth) const
{
  if (m_series.isEmpty())
    return title();
  QStringList rows{title()};
  for (const auto &c : m_series)
    rows << QStringLiteral("%1: %2 %3")
                .arg(c.name, QString::number(c.valueAtDepth(static_cast<float>(depth)), 'f', 2), c.unit);
  return rows.join(QLatin1Char('\n'));
}

void StickPlotTrack::paintHeader(QPainter &painter, const QRectF &headerRect, double /*currentDepth*/)
{
  drawArrayHeader(painter, headerRect, title(), QStringLiteral("0%"),
                  vaTr("CPOR | CPERM"), QStringLiteral("35%"), false, false, false);
}

void StickPlotTrack::paintBody(QPainter &painter, const QRectF &bodyRect,
                               double topDepth, double bottomDepth, double pxPerMeter)
{
  const auto &paper = PaleoTheme::tokens(PaleoTheme::Theme::Light);
  painter.save();
  painter.setClipRect(bodyRect);
  drawSimpleFrame(painter, bodyRect);
  if (m_series.isEmpty())
  {
    paintVistaMissingState(painter, bodyRect, title(),
                           {QStringLiteral("CPOR"), QStringLiteral("CPERM")});
    painter.restore();
    return;
  }

  for (int q = 1; q < 4; ++q)
  {
    painter.setPen(paper.surfaceAlt);
    const qreal x = bodyRect.left() + bodyRect.width() * (q * 0.25);
    painter.drawLine(QPointF(x, bodyRect.top()), QPointF(x, bodyRect.bottom()));
  }

  for (const auto &c : m_series)
  {
    const int n = qMin(c.depths.size(), c.values.size());
    for (int i = 0; i < n; ++i)
    {
      const float d = c.depths.at(i);
      const float v = c.values.at(i);
      if (d < topDepth || d > bottomDepth || !std::isfinite(v))
        continue;
      const double u = paleo::curvescale::normaliseClamped(v, c.minScale, c.maxScale, c.isLogarithmic);
      if (!std::isfinite(u))
        continue;
      const qreal x = bodyRect.left() + u * bodyRect.width();
      const qreal y = bodyRect.top() + (d - topDepth) * pxPerMeter;
      painter.setPen(QPen(c.color, 1.3));
      painter.drawLine(QPointF(bodyRect.left(), y), QPointF(x, y));
      painter.setBrush(c.color);
      painter.drawEllipse(QPointF(x, y), 3.0, 3.0);
    }
  }
  painter.restore();
}

// ----------------------------------------------------------------------------
// 17. WellTestTrack
// ----------------------------------------------------------------------------
WellTestTrack::WellTestTrack(const QString &title, qreal width)
  : m_width(width)
{
  m_title = title.isEmpty() ? vaTr("试油/射孔") : title;
}

void WellTestTrack::populateFromWellData(const ComprehensiveWellData &data)
{
  m_markers.clear();
  m_callouts.clear();
  for (const auto &sym : data.symbolItems)
  {
    if (sym.kind == SymbolKind::Perforation || sym.kind == SymbolKind::PressureTest)
      m_markers.append(sym);
  }
  for (const auto &ti : data.textIntervals)
  {
    if (ti.category.contains(QStringLiteral("试油")) ||
        ti.category.contains(QStringLiteral("射孔")) ||
        ti.category.contains(QStringLiteral("MDT"), Qt::CaseInsensitive) ||
        ti.category.contains(QStringLiteral("DST"), Qt::CaseInsensitive))
    {
      m_callouts.append(ti);
    }
  }
}

QString WellTestTrack::trackToolTip(double depth) const
{
  for (const auto &c : m_callouts)
    if (depth >= c.topDepth && depth <= c.bottomDepth)
      return QStringLiteral("%1\n%2: %3").arg(title(), c.category, c.text);
  return title();
}

void WellTestTrack::paintHeader(QPainter &painter, const QRectF &headerRect, double /*currentDepth*/)
{
  drawArrayHeader(painter, headerRect, title(), vaTr("射孔"),
                  vaTr("MDT"), vaTr("试油"), false, false, false);
}

void WellTestTrack::paintBody(QPainter &painter, const QRectF &bodyRect,
                              double topDepth, double bottomDepth, double pxPerMeter)
{
  const auto &tok = PaleoTheme::tokens();
  const auto &paper = PaleoTheme::tokens(PaleoTheme::Theme::Light);
  painter.save();
  painter.setClipRect(bodyRect);
  drawSimpleFrame(painter, bodyRect);
  if (m_markers.isEmpty() && m_callouts.isEmpty())
  {
    paintVistaMissingState(painter, bodyRect, title(),
                           {vaTr("射孔段"), vaTr("试油结论 / MDT")});
    painter.restore();
    return;
  }

  for (const auto &sym : m_markers)
  {
    if (sym.bottomDepth < topDepth || sym.topDepth > bottomDepth)
      continue;
    const qreal y0 = bodyRect.top() + (sym.topDepth - topDepth) * pxPerMeter;
    const qreal y1 = bodyRect.top() + (sym.bottomDepth - topDepth) * pxPerMeter;
    if (sym.kind == SymbolKind::Perforation)
    {
      const qreal cx = bodyRect.left() + 10.0;
      painter.setPen(QPen(VistaPalette::perfRed(), 2.0));
      painter.drawLine(QPointF(cx, y0), QPointF(cx, y1));
      painter.setPen(QPen(VistaPalette::perfRed(), 1.2));
      for (qreal ty = y0; ty <= y1; ty += 5.0)
        painter.drawLine(QPointF(cx, ty), QPointF(cx + 8.0, ty));
    }
    else
    {
      const QPointF c(bodyRect.left() + 26.0, (y0 + y1) * 0.5);
      const QPolygonF dia({QPointF(c.x(), c.y() - 5.0), QPointF(c.x() + 5.0, c.y()),
                           QPointF(c.x(), c.y() + 5.0), QPointF(c.x() - 5.0, c.y())});
      painter.setPen(QPen(VistaPalette::mdtPurple(), 1.3));
      painter.setBrush(VistaPalette::mdtFill());
      painter.drawPolygon(dia);
    }
  }

  QFont f = painter.font();
  f.setPointSize(tok.labelPt);
  painter.setFont(f);
  for (const auto &co : m_callouts)
  {
    if (co.bottomDepth < topDepth || co.topDepth > bottomDepth)
      continue;
    const qreal y0 = bodyRect.top() + (co.topDepth - topDepth) * pxPerMeter;
    const qreal y1 = bodyRect.top() + (co.bottomDepth - topDepth) * pxPerMeter;
    const QRectF r(bodyRect.left() + 34.0, y0, qMax<qreal>(24.0, bodyRect.width() - 38.0),
                   qMax<qreal>(18.0, y1 - y0));
    painter.fillRect(r, VistaPalette::dstAmberBg());
    painter.setPen(VistaPalette::dstAmberBorder());
    painter.drawRect(r);
    painter.setPen(paper.text);
    painter.drawText(r.adjusted(2.0, 1.0, -2.0, -1.0),
                     Qt::AlignCenter | Qt::TextWordWrap, co.text);
  }
  painter.restore();
}

// ----------------------------------------------------------------------------
// 18. BoreholeImageTrack
// ----------------------------------------------------------------------------
BoreholeImageTrack::BoreholeImageTrack(const QString &title, qreal width)
  : m_width(width)
{
  m_title = title.isEmpty() ? vaTr("电成像 FMI") : title;
}

void BoreholeImageTrack::populateFromCurves(const QVector<CurveData> &pool)
{
  const QVector<CurveData> ch = collectChannelsByPrefix(
      pool, {QStringLiteral("FMI"), QStringLiteral("EMI"), QStringLiteral("STAR"),
             QStringLiteral("UBI"), QStringLiteral("IMG_")});
  m_channels = ch.size() >= 8 ? ch : QVector<CurveData>{};
}

QString BoreholeImageTrack::trackToolTip(double depth) const
{
  if (m_channels.size() < 8)
    return title();
  return QStringLiteral("%1 (%2 ch)\nMD: %3 m")
      .arg(title()).arg(m_channels.size()).arg(QString::number(depth, 'f', 1));
}

void BoreholeImageTrack::paintHeader(QPainter &painter, const QRectF &headerRect, double /*currentDepth*/)
{
  drawArrayHeader(painter, headerRect, title(), QStringLiteral("0° N"),
                  QStringLiteral("E  S  W"), QStringLiteral("360° N"),
                  true, m_thermalPalette, false);
}

void BoreholeImageTrack::paintBody(QPainter &painter, const QRectF &bodyRect,
                                   double topDepth, double bottomDepth, double pxPerMeter)
{
  painter.save();
  painter.setClipRect(bodyRect);
  drawSimpleFrame(painter, bodyRect);
  if (m_channels.size() < 8)
  {
    paintVistaMissingState(painter, bodyRect, title(),
                           {QStringLiteral("FMI_00..FMI_63")});
    painter.restore();
    return;
  }

  const int chCount = m_channels.size();
  const int imgH = qBound(1, static_cast<int>(bodyRect.height()), 2048);
  QImage img(chCount, imgH, QImage::Format_RGB32);
  float gMin = 1e30f;
  float gMax = -1e30f;
  for (const auto &c : m_channels)
  {
    gMin = qMin(gMin, c.minScale);
    gMax = qMax(gMax, c.maxScale);
  }
  const float gSpan = qMax(1e-3f, gMax - gMin);

  for (int py = 0; py < imgH; ++py)
  {
    const float d = static_cast<float>(topDepth + (py / qMax(1e-6, pxPerMeter)));
    float rowMin = gMin;
    float rowMax = gMax;
    if (m_dynamicNorm)
    {
      rowMin = 1e30f;
      rowMax = -1e30f;
      for (const auto &c : m_channels)
      {
        const float v = c.valueAtDepth(d);
        if (std::isfinite(v))
        {
          rowMin = qMin(rowMin, v);
          rowMax = qMax(rowMax, v);
        }
      }
      if (rowMax - rowMin < 1e-4f)
      {
        rowMin = gMin;
        rowMax = gMax;
      }
    }
    const float span = m_dynamicNorm ? qMax(1e-4f, rowMax - rowMin) : gSpan;
    for (int cx = 0; cx < chCount; ++cx)
    {
      const float v = m_channels.at(cx).valueAtDepth(d);
      const float norm = std::isfinite(v) ? (v - rowMin) / span : 0.5f;
      img.setPixelColor(cx, py, VistaPalette::sampleFmi(norm, m_thermalPalette));
    }
  }
  painter.drawImage(bodyRect, img);
  painter.restore();
}

// ----------------------------------------------------------------------------
// 19. TadpoleTrack
// ----------------------------------------------------------------------------
TadpoleTrack::TadpoleTrack(const QString &title, qreal width)
  : m_width(width)
{
  m_title = title.isEmpty() ? vaTr("地层倾角") : title;
}

void TadpoleTrack::populateFromCurves(const QVector<CurveData> &pool)
{
  m_dipCurve = CurveData();
  m_azimCurve = CurveData();
  if (const CurveData *dip = VistaPetrophys::findCurveByAliases(
          pool, {QStringLiteral("DIP"), QStringLiteral("DEVI_DIP"), QStringLiteral("HDIP")}))
    m_dipCurve = *dip;
  if (const CurveData *az = VistaPetrophys::findCurveByAliases(
          pool, {QStringLiteral("AZIM"), QStringLiteral("AZI"), QStringLiteral("HAZI")}))
    m_azimCurve = *az;
}

QString TadpoleTrack::trackToolTip(double depth) const
{
  if (m_dipCurve.isEmpty() || m_azimCurve.isEmpty())
    return title();
  return QStringLiteral("%1\nDIP: %2°\nAZIM: %3°")
      .arg(title(),
           QString::number(m_dipCurve.valueAtDepth(static_cast<float>(depth)), 'f', 1),
           QString::number(m_azimCurve.valueAtDepth(static_cast<float>(depth)), 'f', 1));
}

void TadpoleTrack::paintHeader(QPainter &painter, const QRectF &headerRect, double /*currentDepth*/)
{
  drawArrayHeader(painter, headerRect, title(), QStringLiteral("0°"),
                  vaTr("倾角 DIP"), QStringLiteral("60°"), false, false, false);
}

void TadpoleTrack::paintBody(QPainter &painter, const QRectF &bodyRect,
                             double topDepth, double bottomDepth, double pxPerMeter)
{
  const auto &paper = PaleoTheme::tokens(PaleoTheme::Theme::Light);
  painter.save();
  painter.setClipRect(bodyRect);
  drawSimpleFrame(painter, bodyRect);
  if (m_dipCurve.isEmpty() || m_azimCurve.isEmpty())
  {
    paintVistaMissingState(painter, bodyRect, title(),
                           {QStringLiteral("DIP"), QStringLiteral("AZIM")});
    painter.restore();
    return;
  }

  for (int deg = 10; deg < 60; deg += 10)
  {
    painter.setPen(paper.surfaceAlt);
    const qreal x = bodyRect.left() + bodyRect.width() * (deg / 60.0);
    painter.drawLine(QPointF(x, bodyRect.top()), QPointF(x, bodyRect.bottom()));
  }

  const int n = qMin(m_dipCurve.depths.size(), m_dipCurve.values.size());
  painter.setPen(QPen(VistaPalette::tadpolePen(), 1.2));
  painter.setBrush(VistaPalette::tadpolePen());
  for (int i = 0; i < n; ++i)
  {
    const float d = m_dipCurve.depths.at(i);
    const float dip = m_dipCurve.values.at(i);
    if (d < topDepth || d > bottomDepth || !std::isfinite(dip))
      continue;
    const float az = m_azimCurve.valueAtDepth(d);
    if (!std::isfinite(az))
      continue;
    const double u = std::clamp(static_cast<double>(dip) / 60.0, 0.0, 1.0);
    const qreal x = bodyRect.left() + u * bodyRect.width();
    const qreal y = bodyRect.top() + (d - topDepth) * pxPerMeter;
    const double rad = static_cast<double>(az) * 3.14159265358979323846 / 180.0;
    const qreal tx = x + std::sin(rad) * 9.0;
    const qreal ty = y - std::cos(rad) * 9.0;
    painter.drawLine(QPointF(x, y), QPointF(tx, ty));
    painter.drawEllipse(QPointF(x, y), 2.8, 2.8);
  }
  painter.restore();
}

// ----------------------------------------------------------------------------
// 20. WaveformVdlTrack
// ----------------------------------------------------------------------------
WaveformVdlTrack::WaveformVdlTrack(const QString &title, qreal width)
  : m_width(width)
{
  m_title = title.isEmpty() ? vaTr("声波变密度 VDL") : title;
}

void WaveformVdlTrack::populateFromCurves(const QVector<CurveData> &pool)
{
  const QVector<CurveData> ch = collectChannelsByPrefix(
      pool, {QStringLiteral("WF"), QStringLiteral("VDL"), QStringLiteral("WV"),
             QStringLiteral("SONIC_WF")});
  m_channels = ch.size() >= 8 ? ch : QVector<CurveData>{};
}

QString WaveformVdlTrack::trackToolTip(double depth) const
{
  if (m_channels.size() < 8)
    return title();
  return QStringLiteral("%1 (%2 ch, ×%3)\nMD: %4 m")
      .arg(title()).arg(m_channels.size())
      .arg(QString::number(m_gain, 'f', 1))
      .arg(QString::number(depth, 'f', 1));
}

void WaveformVdlTrack::paintHeader(QPainter &painter, const QRectF &headerRect, double /*currentDepth*/)
{
  drawArrayHeader(painter, headerRect, title(), QStringLiteral("200"),
                  vaTr("μs"), QStringLiteral("1000"), true, false, true);
}

void WaveformVdlTrack::paintBody(QPainter &painter, const QRectF &bodyRect,
                                 double topDepth, double bottomDepth, double pxPerMeter)
{
  painter.save();
  painter.setClipRect(bodyRect);
  drawSimpleFrame(painter, bodyRect);
  if (m_channels.size() < 8)
  {
    paintVistaMissingState(painter, bodyRect, title(),
                           {QStringLiteral("WF_01..WF_64")});
    painter.restore();
    return;
  }

  const int chCount = m_channels.size();
  const int imgH = qBound(1, static_cast<int>(bodyRect.height()), 2048);
  QImage img(chCount, imgH, QImage::Format_RGB32);
  for (int py = 0; py < imgH; ++py)
  {
    const float d = static_cast<float>(topDepth + (py / qMax(1e-6, pxPerMeter)));
    for (int cx = 0; cx < chCount; ++cx)
    {
      const float v = m_channels.at(cx).valueAtDepth(d);
      const float amp = std::isfinite(v) ? v * m_gain : 0.0f;
      img.setPixelColor(cx, py, VistaPalette::sampleVdl(amp));
    }
  }
  painter.drawImage(bodyRect, img);
  painter.restore();
}

} // namespace WellComposite
