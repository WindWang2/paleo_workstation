// 层：视图
#include "trackvista.h"

#include "depthtools.h"
#include "ui/paleotheme_tokens.h"

#include <QCoreApplication>
#include <algorithm>
#include <cmath>

namespace WellComposite
{
namespace
{
QString vtTr(const char *s)
{
  return QCoreApplication::translate("WellComposite::VistaTrack", s);
}

void drawSimpleHeaderBase(QPainter &painter, const QRectF &rect, const QString &title,
                          const QString &subtitle)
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
                      qMax<qreal>(0.0, rect.width() - 4.0), qMin<qreal>(18.0, rect.height() * 0.42));
  painter.drawText(rTitle, Qt::AlignCenter,
                   painter.fontMetrics().elidedText(title, Qt::ElideRight,
                                                    static_cast<int>(rTitle.width())));

  if (!subtitle.isEmpty())
  {
    QFont fSub = PaleoTheme::monoFont(tok.labelPt);
    fSub.setPointSize(tok.labelPt);
    painter.setFont(fSub);
    painter.setPen(paper.textMuted);
    const QRectF rSub(rect.left() + 3.0, rTitle.bottom() + 2.0,
                      qMax<qreal>(0.0, rect.width() - 6.0),
                      qMax<qreal>(0.0, rect.bottom() - rTitle.bottom() - 4.0));
    painter.drawText(rSub, Qt::AlignCenter | Qt::TextWordWrap, subtitle);
  }
  painter.restore();
}

void drawBodyFrame(QPainter &painter, const QRectF &bodyRect)
{
  const auto &paper = PaleoTheme::tokens(PaleoTheme::Theme::Light);
  painter.fillRect(bodyRect, paper.surface);
  painter.setPen(paper.border);
  painter.drawLine(bodyRect.topRight(), bodyRect.bottomRight());
}
} // namespace

void paintVistaMissingState(QPainter &painter, const QRectF &bodyRect,
                            const QString &trackTitle,
                            const QStringList &requiredMnemonics)
{
  const auto &paper = PaleoTheme::tokens(PaleoTheme::Theme::Light);
  const auto &tok = PaleoTheme::tokens();
  painter.save();
  painter.setClipRect(bodyRect);

  const qreal pad = qMin<qreal>(8.0, bodyRect.width() * 0.08);
  const qreal boxH = qMin<qreal>(110.0, qMax<qreal>(56.0, bodyRect.height() - pad * 2.0));
  const qreal boxY = bodyRect.top() + qMin<qreal>(28.0, qMax<qreal>(pad, (bodyRect.height() - boxH) * 0.15));
  const QRectF box(bodyRect.left() + pad, boxY, qMax<qreal>(24.0, bodyRect.width() - pad * 2.0), boxH);

  painter.setBrush(VistaPalette::missingBg());
  painter.setPen(QPen(VistaPalette::missingBorder(), 1.0, Qt::DashLine));
  painter.drawRect(box);

  QFont fHead = painter.font();
  fHead.setPointSize(tok.labelPt);
  fHead.setBold(true);
  painter.setFont(fHead);
  painter.setPen(paper.text);
  painter.drawText(box.adjusted(4.0, 6.0, -4.0, -4.0),
                   Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                   vtTr("缺少源数据"));

  QFont fBody = PaleoTheme::monoFont(tok.labelPt);
  fBody.setPointSize(tok.labelPt);
  painter.setFont(fBody);
  painter.setPen(paper.textMuted);
  const QString req = requiredMnemonics.isEmpty()
                          ? trackTitle
                          : vtTr("需要: %1").arg(requiredMnemonics.join(QStringLiteral(", ")));
  painter.drawText(box.adjusted(4.0, 26.0, -4.0, -4.0),
                   Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, req);
  painter.restore();
}

// ----------------------------------------------------------------------------
// 11. ElevationTrack
// ----------------------------------------------------------------------------
ElevationTrack::ElevationTrack(const QString &title, qreal width)
  : m_width(width)
{
  m_title = title.isEmpty() ? vtTr("高程/井斜") : title;
}

double ElevationTrack::tvdAtMd(double md) const
{
  if (m_mdTvdSamples.isEmpty())
    return md;
  if (md <= m_mdTvdSamples.first().first)
    return m_mdTvdSamples.first().second;
  if (md >= m_mdTvdSamples.last().first)
    return m_mdTvdSamples.last().second;
  for (int i = 0; i < m_mdTvdSamples.size() - 1; ++i)
  {
    const auto &a = m_mdTvdSamples.at(i);
    const auto &b = m_mdTvdSamples.at(i + 1);
    if (md >= a.first && md <= b.first)
    {
      const double span = b.first - a.first;
      if (std::abs(span) < 1e-9)
        return a.second;
      return a.second + (b.second - a.second) * ((md - a.first) / span);
    }
  }
  return md;
}

QString ElevationTrack::trackToolTip(double depth) const
{
  const double tvd = tvdAtMd(depth);
  QString text = QStringLiteral("%1\nMD: %2 m\nTVD: %3 m")
                     .arg(title(), QString::number(depth, 'f', 1), QString::number(tvd, 'f', 1));
  if (std::isfinite(m_kbElevation))
    text += QStringLiteral("\nTVDSS: %1 m").arg(QString::number(m_kbElevation - tvd, 'f', 1));
  if (!m_devCurve.isEmpty())
    text += QStringLiteral("\nDEV: %1°").arg(QString::number(m_devCurve.valueAtDepth(static_cast<float>(depth)), 'f', 1));
  return text;
}

void ElevationTrack::paintHeader(QPainter &painter, const QRectF &headerRect, double /*currentDepth*/)
{
  const QString sub = m_devCurve.isEmpty()
                          ? (std::isfinite(m_kbElevation) ? vtTr("TVDSS (m)\nKB %1").arg(QString::number(m_kbElevation, 'f', 1))
                                                          : vtTr("TVD (m)\n(直井近似)"))
                          : vtTr("TVD | DEV\n0-30°");
  drawSimpleHeaderBase(painter, headerRect, title(), sub);
}

void ElevationTrack::paintBody(QPainter &painter, const QRectF &bodyRect,
                               double topDepth, double bottomDepth, double pxPerMeter)
{
  const auto &paper = PaleoTheme::tokens(PaleoTheme::Theme::Light);
  const auto &tok = PaleoTheme::tokens();
  painter.save();
  painter.setClipRect(bodyRect);
  drawBodyFrame(painter, bodyRect);

  if (std::isfinite(pxPerMeter) && pxPerMeter > 0.0 && bottomDepth >= topDepth)
  {
    double step = DepthTools::niceStepFor(pxPerMeter, 36.0);
    if (step * pxPerMeter < 36.0)
      step *= std::pow(10.0, std::ceil(std::log10(36.0 / (step * pxPerMeter))));
    const double first = std::ceil(topDepth / step);
    const double last = std::floor(bottomDepth / step);
    const int count = qBound(0, static_cast<int>(last - first + 1.0), 400);
    QFont f = PaleoTheme::monoFont(tok.labelPt);
    f.setPointSize(tok.labelPt);
    painter.setFont(f);

    for (int i = 0; i < count; ++i)
    {
      const double md = (first + i) * step;
      const double tvd = tvdAtMd(md);
      const double val = std::isfinite(m_kbElevation) ? (m_kbElevation - tvd) : tvd;
      const qreal y = bodyRect.top() + (md - topDepth) * pxPerMeter;
      painter.setPen(paper.border);
      painter.drawLine(QPointF(bodyRect.left(), y), QPointF(bodyRect.left() + 6.0, y));
      painter.setPen(paper.text);
      painter.drawText(QRectF(bodyRect.left() + 8.0, y - 8.0, bodyRect.width() - 10.0, 16.0),
                       Qt::AlignLeft | Qt::AlignVCenter, QString::number(val, 'f', 0));
    }
  }

  if (!m_devCurve.isEmpty())
  {
    QVector<QPointF> pts;
    const int n = qMin(m_devCurve.depths.size(), m_devCurve.values.size());
    for (int i = 0; i < n; ++i)
    {
      const float d = m_devCurve.depths.at(i);
      const float v = m_devCurve.values.at(i);
      if (d < topDepth - 10.0 || d > bottomDepth + 10.0 || !std::isfinite(v))
        continue;
      const double u = std::clamp(static_cast<double>(v) / 30.0, 0.0, 1.0);
      pts.append(QPointF(bodyRect.left() + u * bodyRect.width(),
                         bodyRect.top() + (d - topDepth) * pxPerMeter));
    }
    if (pts.size() >= 2)
    {
      painter.setPen(QPen(VistaPalette::devCurvePen(), 1.4));
      painter.drawPolyline(pts.constData(), static_cast<int>(pts.size()));
    }
  }
  painter.restore();
}

// ----------------------------------------------------------------------------
// 12. SequenceCycleTrack
// ----------------------------------------------------------------------------
SequenceCycleTrack::SequenceCycleTrack(const QString &title, qreal width)
  : m_width(width)
{
  m_title = title.isEmpty() ? vtTr("层序/旋回") : title;
}

QString SequenceCycleTrack::trackToolTip(double depth) const
{
  for (const auto &s : m_sequences)
    if (depth >= s.topDepth && depth <= s.bottomDepth)
      return QStringLiteral("%1\n%2 (%3–%4 m)")
          .arg(title(), s.name, QString::number(s.topDepth, 'f', 1), QString::number(s.bottomDepth, 'f', 1));
  return title();
}

void SequenceCycleTrack::paintHeader(QPainter &painter, const QRectF &headerRect, double /*currentDepth*/)
{
  drawSimpleHeaderBase(painter, headerRect, title(), vtTr("层序 | 旋回"));
}

void SequenceCycleTrack::paintBody(QPainter &painter, const QRectF &bodyRect,
                                   double topDepth, double bottomDepth, double pxPerMeter)
{
  const auto &paper = PaleoTheme::tokens(PaleoTheme::Theme::Light);
  const auto &tok = PaleoTheme::tokens();
  painter.save();
  painter.setClipRect(bodyRect);
  drawBodyFrame(painter, bodyRect);

  if (m_sequences.isEmpty() && m_cycles.isEmpty())
  {
    paintVistaMissingState(painter, bodyRect, title(), {vtTr("层序单元"), vtTr("旋回符号")});
    painter.restore();
    return;
  }

  const qreal midX = bodyRect.left() + bodyRect.width() * 0.56;
  painter.setPen(paper.border);
  painter.drawLine(QPointF(midX, bodyRect.top()), QPointF(midX, bodyRect.bottom()));

  QFont f = painter.font();
  f.setPointSize(tok.labelPt);
  painter.setFont(f);
  for (int i = 0; i < m_sequences.size(); ++i)
  {
    const auto &s = m_sequences.at(i);
    if (s.bottomDepth < topDepth || s.topDepth > bottomDepth)
      continue;
    const qreal y0 = bodyRect.top() + (s.topDepth - topDepth) * pxPerMeter;
    const qreal y1 = bodyRect.top() + (s.bottomDepth - topDepth) * pxPerMeter;
    const QRectF cell(bodyRect.left(), y0, midX - bodyRect.left(), qMax<qreal>(2.0, y1 - y0));
    painter.fillRect(cell, i % 2 == 0 ? VistaPalette::seqBgWarm() : VistaPalette::seqBgAlt());
    painter.setPen(paper.border);
    painter.drawRect(cell);
    if (cell.height() >= 14.0)
    {
      painter.setPen(paper.text);
      painter.drawText(cell.adjusted(2.0, 1.0, -2.0, -1.0), Qt::AlignCenter | Qt::TextWordWrap, s.name);
    }
  }

  const qreal cycW = bodyRect.right() - midX;
  for (const auto &sym : m_cycles)
  {
    if (sym.bottomDepth < topDepth || sym.topDepth > bottomDepth)
      continue;
    const qreal y0 = bodyRect.top() + (sym.topDepth - topDepth) * pxPerMeter;
    const qreal y1 = bodyRect.top() + (sym.bottomDepth - topDepth) * pxPerMeter;
    const qreal cx = midX + cycW * 0.5;
    const qreal half = qMax<qreal>(5.0, cycW * 0.38);
    if (sym.kind == SymbolKind::PositiveCycle)
    {
      const QPolygonF tri({QPointF(cx - half, y1), QPointF(cx + half, y1), QPointF(cx, y0)});
      painter.setPen(QPen(VistaPalette::cycleUpFiningPen(), 1.2));
      painter.setBrush(VistaPalette::cycleUpFiningFill());
      painter.drawPolygon(tri);
    }
    else if (sym.kind == SymbolKind::NegativeCycle)
    {
      const QPolygonF tri({QPointF(cx - half, y0), QPointF(cx + half, y0), QPointF(cx, y1)});
      painter.setPen(QPen(VistaPalette::cycleUpCoarseningPen(), 1.2));
      painter.setBrush(VistaPalette::cycleUpCoarseningFill());
      painter.drawPolygon(tri);
    }
  }
  painter.restore();
}

// ----------------------------------------------------------------------------
// 13. VolumetricTrack
// ----------------------------------------------------------------------------
VolumetricTrack::VolumetricTrack(const QString &title, qreal width)
  : m_width(width)
{
  m_title = title.isEmpty() ? vtTr("矿物流体体积") : title;
}

void VolumetricTrack::computeFromCurves(const QVector<CurveData> &pool,
                                        const VistaPetrophys::PetroParams &params)
{
  m_params = params;
  m_samples = VistaPetrophys::evaluateFromPool(pool, params, &m_missingCurves);
}

QString VolumetricTrack::trackToolTip(double depth) const
{
  if (m_samples.isEmpty())
    return title();
  auto it = std::lower_bound(m_samples.cbegin(), m_samples.cend(), static_cast<float>(depth),
                             [](const VistaPetrophys::PetroSample &s, float d) { return s.depth < d; });
  if (it == m_samples.cend())
    --it;
  return QStringLiteral("%1\nVsh: %2%  PHIE: %3%\nSw: %4%  K: %5 mD")
      .arg(title(),
           QString::number(it->vsh * 100.0f, 'f', 1),
           QString::number(it->phie * 100.0f, 'f', 1),
           QString::number(it->sw * 100.0f, 'f', 1),
           QString::number(it->permMd, 'f', 2));
}

void VolumetricTrack::paintHeader(QPainter &painter, const QRectF &headerRect, double /*currentDepth*/)
{
  const auto &tok = PaleoTheme::tokens();
  drawSimpleHeaderBase(painter, headerRect, title(), vtTr("0%          100%"));
  painter.save();
  const qreal chipY = headerRect.bottom() - 16.0;
  const qreal chipW = qMax<qreal>(12.0, (headerRect.width() - 12.0) / 4.0);
  const QColor cols[4] = {VistaPalette::volShale(), VistaPalette::volMatrix(),
                          VistaPalette::volOil(), VistaPalette::volWater()};
  const QString labels[4] = {vtTr("泥"), vtTr("岩"), vtTr("油"), vtTr("水")};
  QFont f = painter.font();
  f.setPointSize(tok.labelPt);
  painter.setFont(f);
  for (int i = 0; i < 4; ++i)
  {
    const QRectF r(headerRect.left() + 6.0 + i * chipW, chipY, chipW - 2.0, 12.0);
    painter.fillRect(r, cols[i]);
    painter.setPen(i >= 2 ? VistaPalette::payTextLight() : VistaPalette::payTextDark());
    painter.drawText(r, Qt::AlignCenter, labels[i]);
  }
  painter.restore();
}

void VolumetricTrack::paintBody(QPainter &painter, const QRectF &bodyRect,
                                double topDepth, double bottomDepth, double pxPerMeter)
{
  painter.save();
  painter.setClipRect(bodyRect);
  drawBodyFrame(painter, bodyRect);

  if (m_samples.isEmpty())
  {
    const QStringList need = m_missingCurves.isEmpty()
                                 ? QStringList{QStringLiteral("GR"), QStringLiteral("DEN/CNL/AC"), QStringLiteral("RT")}
                                 : m_missingCurves;
    paintVistaMissingState(painter, bodyRect, title(), need);
    painter.restore();
    return;
  }

  const auto itStart = std::lower_bound(
      m_samples.cbegin(), m_samples.cend(), static_cast<float>(topDepth - 10.0),
      [](const VistaPetrophys::PetroSample &s, float d) { return s.depth < d; });
  int i0 = static_cast<int>(itStart - m_samples.cbegin());
  if (i0 > 0)
    --i0;

  QVector<double> ys, x0, x1, x2, x3, x4;
  for (int i = i0; i < m_samples.size(); ++i)
  {
    const auto &s = m_samples.at(i);
    if (s.depth > bottomDepth + 10.0)
      break;
    const qreal y = bodyRect.top() + (s.depth - topDepth) * pxPerMeter;
    const qreal l = bodyRect.left();
    const qreal w = bodyRect.width();
    ys.append(y);
    x0.append(l);
    x1.append(l + s.vsh * w);
    x2.append(l + (s.vsh + s.vMatrix) * w);
    x3.append(l + (s.vsh + s.vMatrix + s.vHydrocarbon) * w);
    x4.append(l + w);
  }

  const auto drawBand = [&](const QVector<double> &a, const QVector<double> &b, const QColor &col) {
    if (ys.size() < 2)
      return;
    QPolygonF poly;
    poly.reserve(ys.size() * 2);
    for (int i = 0; i < ys.size(); ++i)
      poly.append(QPointF(a.at(i), ys.at(i)));
    for (int i = ys.size() - 1; i >= 0; --i)
      poly.append(QPointF(b.at(i), ys.at(i)));
    painter.setPen(Qt::NoPen);
    painter.setBrush(col);
    painter.drawPolygon(poly);
  };

  drawBand(x0, x1, VistaPalette::volShale());
  drawBand(x1, x2, VistaPalette::volMatrix());
  drawBand(x2, x3, VistaPalette::volOil());
  drawBand(x3, x4, VistaPalette::volWater());

  painter.setPen(QPen(VistaPalette::volGridLine(), 0.8, Qt::DotLine));
  for (int q = 1; q <= 3; ++q)
  {
    const qreal gx = bodyRect.left() + bodyRect.width() * (q * 0.25);
    painter.drawLine(QPointF(gx, bodyRect.top()), QPointF(gx, bodyRect.bottom()));
  }
  painter.restore();
}

// ----------------------------------------------------------------------------
// 14. PayConclusionTrack
// ----------------------------------------------------------------------------
PayConclusionTrack::PayConclusionTrack(const QString &title, qreal width)
  : m_width(width)
{
  m_title = title.isEmpty() ? vtTr("解释结论") : title;
}

void PayConclusionTrack::populateFromWellData(const ComprehensiveWellData &data,
                                              const QVector<VistaPetrophys::PetroSample> &petro)
{
  m_zones.clear();
  int seq = 1;
  for (const auto &sym : data.symbolItems)
  {
    PayFluid fl;
    QString lbl;
    switch (sym.kind)
    {
    case SymbolKind::OilShow: fl = PayFluid::Oil; lbl = vtTr("油层"); break;
    case SymbolKind::GasShow: fl = PayFluid::Gas; lbl = vtTr("气层"); break;
    case SymbolKind::OilWater: fl = PayFluid::OilWater; lbl = vtTr("油水同层"); break;
    case SymbolKind::WaterShow: fl = PayFluid::Water; lbl = vtTr("水层"); break;
    case SymbolKind::Dry: fl = PayFluid::Dry; lbl = vtTr("干层"); break;
    default: continue;
    }
    if (sym.bottomDepth <= sym.topDepth)
      continue;
    m_zones.append({sym.topDepth, sym.bottomDepth, fl, QString::number(seq++),
                    sym.label.isEmpty() ? lbl : sym.label, false});
  }

  if (m_zones.isEmpty() && !petro.isEmpty())
  {
    int start = -1;
    double swSum = 0.0;
    int cnt = 0;
    auto flushZone = [&](int endIdx) {
      if (start < 0 || endIdx <= start)
        return;
      const float t = petro.at(start).depth;
      const float b = petro.at(endIdx).depth;
      if (b - t < 1.5f)
        return;
      const double avgSw = swSum / qMax(1, cnt);
      const PayFluid fl = avgSw < 0.45 ? PayFluid::Oil : (avgSw < 0.65 ? PayFluid::OilWater : PayFluid::Water);
      const QString lbl = fl == PayFluid::Oil ? vtTr("油层*") : (fl == PayFluid::OilWater ? vtTr("油水*") : vtTr("水层*"));
      m_zones.append({t, b, fl, QString::number(seq++), lbl, true});
    };
    for (int i = 0; i < petro.size(); ++i)
    {
      const bool pay = petro.at(i).phie >= 0.08f && petro.at(i).vsh <= 0.40f;
      if (pay)
      {
        if (start < 0)
        {
          start = i;
          swSum = 0.0;
          cnt = 0;
        }
        swSum += petro.at(i).sw;
        ++cnt;
      }
      else if (start >= 0)
      {
        flushZone(i - 1);
        start = -1;
      }
    }
    if (start >= 0)
      flushZone(petro.size() - 1);
  }
}

QString PayConclusionTrack::trackToolTip(double depth) const
{
  for (const auto &z : m_zones)
  {
    if (depth >= z.topDepth && depth <= z.bottomDepth)
    {
      const QString tag = z.derived ? vtTr(" (物性推演)") : QString();
      return QStringLiteral("%1\n#%2 %3%4\n%5–%6 m (%7 m)")
          .arg(title(), z.layerNo, z.label, tag,
               QString::number(z.topDepth, 'f', 1),
               QString::number(z.bottomDepth, 'f', 1),
               QString::number(z.bottomDepth - z.topDepth, 'f', 1));
    }
  }
  return title();
}

void PayConclusionTrack::paintHeader(QPainter &painter, const QRectF &headerRect, double /*currentDepth*/)
{
  drawSimpleHeaderBase(painter, headerRect, title(), vtTr("油/气/水/干"));
}

void PayConclusionTrack::paintBody(QPainter &painter, const QRectF &bodyRect,
                                   double topDepth, double bottomDepth, double pxPerMeter)
{
  const auto &tok = PaleoTheme::tokens();
  painter.save();
  painter.setClipRect(bodyRect);
  drawBodyFrame(painter, bodyRect);

  if (m_zones.isEmpty())
  {
    paintVistaMissingState(painter, bodyRect, title(), {vtTr("解释结论表"), vtTr("物性曲线")});
    painter.restore();
    return;
  }

  QFont f = painter.font();
  f.setPointSize(tok.labelPt);
  f.setBold(true);
  painter.setFont(f);

  for (const auto &z : m_zones)
  {
    if (z.bottomDepth < topDepth || z.topDepth > bottomDepth)
      continue;
    const qreal y0 = bodyRect.top() + (z.topDepth - topDepth) * pxPerMeter;
    const qreal y1 = bodyRect.top() + (z.bottomDepth - topDepth) * pxPerMeter;
    const QRectF r(bodyRect.left() + 4.0, y0, qMax<qreal>(8.0, bodyRect.width() - 8.0),
                   qMax<qreal>(6.0, y1 - y0));

    if (z.fluid == PayFluid::Oil)
    {
      painter.fillRect(r, VistaPalette::payOil());
    }
    else if (z.fluid == PayFluid::Gas)
    {
      painter.fillRect(QRectF(r.left(), r.top(), r.width(), r.height() * 0.5), VistaPalette::payOil());
      painter.fillRect(QRectF(r.left(), r.top() + r.height() * 0.5, r.width(), r.height() * 0.5),
                       VistaPalette::payGas());
    }
    else if (z.fluid == PayFluid::OilWater)
    {
      const QPolygonF pTop({r.topLeft(), r.topRight(), r.bottomLeft()});
      const QPolygonF pBot({r.topRight(), r.bottomRight(), r.bottomLeft()});
      painter.setPen(Qt::NoPen);
      painter.setBrush(VistaPalette::payOil());
      painter.drawPolygon(pTop);
      painter.setBrush(VistaPalette::payWater());
      painter.drawPolygon(pBot);
    }
    else if (z.fluid == PayFluid::Water)
    {
      painter.fillRect(r, VistaPalette::payWater());
    }
    else
    {
      painter.fillRect(r, VistaPalette::payDry());
    }

    painter.setPen(VistaPalette::payBorder());
    painter.setBrush(Qt::NoBrush);
    painter.drawRect(r);

    if (r.height() >= 14.0)
    {
      const bool lightText = (z.fluid == PayFluid::Oil || z.fluid == PayFluid::Water ||
                              z.fluid == PayFluid::OilWater);
      painter.setPen(lightText ? VistaPalette::payTextLight() : VistaPalette::payTextDark());
      const QString txt = QStringLiteral("#%1 %2").arg(z.layerNo, z.label);
      painter.drawText(r.adjusted(2.0, 0.0, -2.0, 0.0), Qt::AlignCenter,
                       painter.fontMetrics().elidedText(txt, Qt::ElideRight,
                                                        static_cast<int>(r.width() - 4.0)));
    }
  }
  painter.restore();
}

} // namespace WellComposite
