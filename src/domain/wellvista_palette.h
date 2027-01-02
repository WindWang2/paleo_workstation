// 层：数据
#pragma once

#include <QColor>
#include <QString>
#include <QStringList>
#include <QVector>

#include <algorithm>
#include <cmath>
#include <limits>

#include "domain/wellcompositemodel.h"

// domain/wellvista_palette — ResForm Vista 单井综合柱状图的纯地质符号色板与
// 岩石物理预览计算（QtCore/QtGui，零 QtWidgets，供 ui/wellcomposite 安全消费）。

namespace WellComposite
{

struct VistaPalette
{
  // Drafting paper & grid accents
  static QColor paperBg() { return QColor(QStringLiteral("#FFFFFF")); }
  static QColor headerRuleBg() { return QColor(QStringLiteral("#F8FAFC")); }
  static QColor logMajorGrid() { return QColor(QStringLiteral("#B8C4D4")); }
  static QColor logMinorGrid() { return QColor(QStringLiteral("#E2E8F0")); }
  static QColor missingBg() { return QColor(QStringLiteral("#F8FAFC")); }
  static QColor missingBorder() { return QColor(QStringLiteral("#94A3B8")); }

  // Curve baseline / washout / crossover / invasion fills
  static QColor grSandFill() { return QColor(250, 204, 21, 105); }
  static QColor grShaleFill() { return QColor(120, 144, 110, 95); }
  static QColor caliWashoutFill() { return QColor(245, 158, 11, 110); }
  static QColor gasCrossoverFill() { return QColor(220, 38, 38, 120); }
  static QColor shaleCrossoverFill() { return QColor(71, 128, 134, 85); }
  static QColor invasionHighFill() { return QColor(219, 39, 119, 90); }
  static QColor invasionLowFill() { return QColor(37, 99, 235, 90); }

  // Curve preset pen colors
  static QColor grPen() { return QColor(QStringLiteral("#15803D")); }
  static QColor spPen() { return QColor(QStringLiteral("#0284C7")); }
  static QColor caliPen() { return QColor(QStringLiteral("#B45309")); }
  static QColor bitPen() { return QColor(QStringLiteral("#475569")); }
  static QColor rtPen() { return QColor(QStringLiteral("#DC2626")); }
  static QColor rxoPen() { return QColor(QStringLiteral("#7C3AED")); }
  static QColor riPen() { return QColor(QStringLiteral("#2563EB")); }
  static QColor denPen() { return QColor(QStringLiteral("#DC2626")); }
  static QColor cnlPen() { return QColor(QStringLiteral("#2563EB")); }
  static QColor acPen() { return QColor(QStringLiteral("#0D9488")); }
  static QColor phiePen() { return QColor(QStringLiteral("#059669")); }
  static QColor permPen() { return QColor(QStringLiteral("#9333EA")); }
  static QColor swPen() { return QColor(QStringLiteral("#1D4ED8")); }

  // Volumetric (0-100%)
  static QColor volShale() { return QColor(QStringLiteral("#9CA38F")); }
  static QColor volMatrix() { return QColor(QStringLiteral("#FDE68A")); }
  static QColor volOil() { return QColor(QStringLiteral("#EF4444")); }
  static QColor volWater() { return QColor(QStringLiteral("#3B82F6")); }
  static QColor volGridLine() { return QColor(QStringLiteral("#CBD5E1")); }

  // Pay conclusions
  static QColor payOil() { return QColor(QStringLiteral("#DC2626")); }
  static QColor payGas() { return QColor(QStringLiteral("#FACC15")); }
  static QColor payWater() { return QColor(QStringLiteral("#2563EB")); }
  static QColor payDry() { return QColor(QStringLiteral("#E2E8F0")); }
  static QColor payBorder() { return QColor(QStringLiteral("#334155")); }
  static QColor payTextLight() { return QColor(QStringLiteral("#FFFFFF")); }
  static QColor payTextDark() { return QColor(QStringLiteral("#0F172A")); }

  // Gas chromatograph
  static QColor gasTgFill() { return QColor(220, 38, 38, 60); }
  static QColor gasTgPen() { return QColor(QStringLiteral("#B91C1C")); }
  static QColor gasC1() { return QColor(QStringLiteral("#16A34A")); }
  static QColor gasC2() { return QColor(QStringLiteral("#2563EB")); }
  static QColor gasC3() { return QColor(QStringLiteral("#D97706")); }
  static QColor gasC4() { return QColor(QStringLiteral("#7C3AED")); }

  // Stick plot, well test, cycle & dipmeter
  static QColor stickPor() { return QColor(QStringLiteral("#059669")); }
  static QColor stickPerm() { return QColor(QStringLiteral("#9333EA")); }
  static QColor perfRed() { return QColor(QStringLiteral("#DC2626")); }
  static QColor mdtPurple() { return QColor(QStringLiteral("#7C3AED")); }
  static QColor mdtFill() { return QColor(QStringLiteral("#EDE9FE")); }
  static QColor dstAmberBg() { return QColor(QStringLiteral("#FEF3C7")); }
  static QColor dstAmberBorder() { return QColor(QStringLiteral("#D97706")); }
  static QColor cycleUpFiningFill() { return QColor(QStringLiteral("#FEF3C7")); }
  static QColor cycleUpFiningPen() { return QColor(QStringLiteral("#D97706")); }
  static QColor cycleUpCoarseningFill() { return QColor(QStringLiteral("#DBEAFE")); }
  static QColor cycleUpCoarseningPen() { return QColor(QStringLiteral("#2563EB")); }
  static QColor seqBgAlt() { return QColor(QStringLiteral("#F1F5F9")); }
  static QColor seqBgWarm() { return QColor(QStringLiteral("#FEF9C3")); }
  static QColor tadpolePen() { return QColor(QStringLiteral("#0F172A")); }
  static QColor devCurvePen() { return QColor(QStringLiteral("#0284C7")); }

  // Array colormaps
  static QColor sampleFmi(float norm01, bool thermal = false)
  {
    const float t = std::clamp(norm01, 0.0f, 1.0f);
    struct Stop { float pos; int r, g, b; };
    static const Stop kBrown[5] = {
        {0.00f, 45, 22, 8},
        {0.25f, 118, 58, 18},
        {0.50f, 186, 112, 34},
        {0.75f, 232, 188, 96},
        {1.00f, 255, 248, 220},
    };
    static const Stop kThermal[5] = {
        {0.00f, 28, 8, 12},
        {0.25f, 140, 24, 18},
        {0.50f, 220, 88, 20},
        {0.75f, 248, 190, 48},
        {1.00f, 255, 252, 230},
    };
    const Stop *s = thermal ? kThermal : kBrown;
    for (int i = 0; i < 4; ++i)
    {
      if (t <= s[i + 1].pos)
      {
        const float u = (t - s[i].pos) / (s[i + 1].pos - s[i].pos);
        return QColor(static_cast<int>(s[i].r + (s[i + 1].r - s[i].r) * u),
                      static_cast<int>(s[i].g + (s[i + 1].g - s[i].g) * u),
                      static_cast<int>(s[i].b + (s[i + 1].b - s[i].b) * u));
      }
    }
    return QColor(s[4].r, s[4].g, s[4].b);
  }

  static QColor sampleVdl(float signedAmp)
  {
    const float t = std::clamp(signedAmp, -1.0f, 1.0f);
    if (t >= 0.0f)
    {
      return QColor(255,
                    static_cast<int>(255.0f - 210.0f * t),
                    static_cast<int>(255.0f - 215.0f * t));
    }
    const float k = -t;
    return QColor(static_cast<int>(255.0f - 218.0f * k),
                  static_cast<int>(255.0f - 165.0f * k),
                  255);
  }
};

namespace VistaPetrophys
{

struct PetroParams
{
  double grMin = 15.0;
  double grMax = 115.0;
  double rhoMatrix = 2.65;
  double rhoFluid = 1.00;
  double rw = 0.08;
  double a = 1.0;
  double m = 2.0;
  double n = 2.0;
};

struct PetroSample
{
  float depth = 0.0f;
  float vsh = 0.0f;
  float phie = 0.0f;
  float sw = 1.0f;
  float permMd = 0.01f;
  float vMatrix = 0.0f;
  float vHydrocarbon = 0.0f;
  float vWater = 0.0f;
};

inline const CurveData *findCurveByAliases(const QVector<CurveData> &pool,
                                           const QStringList &aliases)
{
  for (const QString &alias : aliases)
  {
    for (const auto &c : pool)
    {
      if (!c.isEmpty() && c.name.compare(alias, Qt::CaseInsensitive) == 0)
        return &c;
    }
  }
  for (const QString &alias : aliases)
  {
    const QString up = alias.toUpper();
    for (const auto &c : pool)
    {
      if (!c.isEmpty() && c.name.toUpper().startsWith(up))
        return &c;
    }
  }
  return nullptr;
}

inline QVector<PetroSample> evaluateFromPool(const QVector<CurveData> &pool,
                                             const PetroParams &p,
                                             QStringList *missingOut = nullptr)
{
  const CurveData *gr = findCurveByAliases(
      pool, {QStringLiteral("GR"), QStringLiteral("CGR"), QStringLiteral("GAMMA")});
  const CurveData *den = findCurveByAliases(
      pool, {QStringLiteral("DEN"), QStringLiteral("ZDEN"), QStringLiteral("RHOB")});
  const CurveData *cnl = findCurveByAliases(
      pool, {QStringLiteral("CNL"), QStringLiteral("CNCF"), QStringLiteral("NPHI")});
  const CurveData *ac = findCurveByAliases(
      pool, {QStringLiteral("AC"), QStringLiteral("DT"), QStringLiteral("DTC")});
  const CurveData *rt = findCurveByAliases(
      pool, {QStringLiteral("RT"), QStringLiteral("RLLD"), QStringLiteral("RD"),
             QStringLiteral("ILD"), QStringLiteral("AT90"), QStringLiteral("LLD")});
  const CurveData *porDirect = findCurveByAliases(
      pool, {QStringLiteral("PHIE"), QStringLiteral("POR"), QStringLiteral("CPOR")});
  const CurveData *swDirect = findCurveByAliases(pool, {QStringLiteral("SW")});
  const CurveData *permDirect = findCurveByAliases(
      pool, {QStringLiteral("PERM"), QStringLiteral("K"), QStringLiteral("CPERM")});

  const bool hasPorosity = (den || cnl || ac || porDirect);
  if (missingOut)
  {
    missingOut->clear();
    if (!gr)
      missingOut->append(QStringLiteral("GR"));
    if (!hasPorosity)
      missingOut->append(QStringLiteral("DEN/CNL/AC"));
    if (!rt && !swDirect)
      missingOut->append(QStringLiteral("RT"));
  }
  if (!hasPorosity || (!gr && !porDirect))
    return {};

  const CurveData *axis = gr ? gr : (porDirect ? porDirect : (den ? den : (cnl ? cnl : ac)));
  if (!axis || axis->isEmpty())
    return {};

  const int n = qMin(axis->depths.size(), axis->values.size());
  const double grSpan = std::max(1.0, p.grMax - p.grMin);
  const double rhoSpan = std::max(0.1, p.rhoMatrix - p.rhoFluid);

  QVector<PetroSample> out;
  out.reserve(n);
  for (int i = 0; i < n; ++i)
  {
    const float d = axis->depths.at(i);
    if (!std::isfinite(d))
      continue;

    double vsh = 0.25;
    if (gr)
    {
      const float gv = gr->valueAtDepth(d);
      if (!std::isfinite(gv) || gv < -900.0f)
        continue;
      const double igr = std::clamp((static_cast<double>(gv) - p.grMin) / grSpan, 0.0, 1.0);
      vsh = std::clamp(0.33 * (std::pow(2.0, 2.0 * igr) - 1.0), 0.0, 0.95);
    }

    double phit = 0.0;
    int porCount = 0;
    if (porDirect)
    {
      double pv = porDirect->valueAtDepth(d);
      if (std::isfinite(pv) && pv > -900.0)
      {
        if (pv > 1.5)
          pv /= 100.0;
        phit = std::clamp(pv, 0.0, 0.45);
        porCount = 1;
      }
    }
    if (porCount == 0)
    {
      double sum = 0.0;
      if (den)
      {
        const double dv = den->valueAtDepth(d);
        if (std::isfinite(dv) && dv > 0.5 && dv < 4.0)
        {
          sum += std::clamp((p.rhoMatrix - dv) / rhoSpan, 0.0, 0.45);
          ++porCount;
        }
      }
      if (cnl)
      {
        double nv = cnl->valueAtDepth(d);
        if (std::isfinite(nv) && nv > -900.0)
        {
          if (nv > 1.5)
            nv /= 100.0;
          sum += std::clamp(nv, 0.0, 0.45);
          ++porCount;
        }
      }
      if (porCount == 0 && ac)
      {
        const double av = ac->valueAtDepth(d);
        if (std::isfinite(av) && av > 40.0 && av < 300.0)
        {
          sum += std::clamp((av - 55.5) / (189.0 - 55.5), 0.0, 0.45);
          ++porCount;
        }
      }
      if (porCount > 0)
        phit = sum / static_cast<double>(porCount);
    }

    const double phie = porDirect
                            ? std::clamp(phit, 0.001, 0.42)
                            : std::clamp(phit * (1.0 - 0.65 * vsh), 0.001, 0.42);
    double sw = 1.0;
    if (swDirect)
    {
      double sv = swDirect->valueAtDepth(d);
      if (std::isfinite(sv) && sv > -900.0)
      {
        if (sv > 1.5)
          sv /= 100.0;
        sw = std::clamp(sv, 0.02, 1.0);
      }
    }
    else if (rt)
    {
      const double rv = rt->valueAtDepth(d);
      if (std::isfinite(rv) && rv > 0.01)
      {
        const double ratio = (p.a * p.rw) / (rv * std::pow(phie, p.m));
        sw = std::clamp(std::pow(std::max(0.0, ratio), 1.0 / std::max(0.5, p.n)), 0.02, 1.0);
      }
    }

    double perm = 0.01;
    if (permDirect)
    {
      const double kv = permDirect->valueAtDepth(d);
      if (std::isfinite(kv) && kv > 0.0)
        perm = std::clamp(kv, 0.01, 5000.0);
    }
    else
    {
      const double swi = std::max(0.05, sw);
      perm = std::clamp(10000.0 * std::pow(phie, 4.5) / (swi * swi), 0.01, 5000.0);
    }

    const double vh = std::clamp(phie * (1.0 - sw), 0.0, 1.0);
    const double vw = std::clamp(phie * sw, 0.0, 1.0);
    const double vshClamped = std::clamp(vsh, 0.0, std::max(0.0, 1.0 - vh - vw));
    const double vm = std::max(0.0, 1.0 - vshClamped - vh - vw);

    PetroSample s;
    s.depth = d;
    s.vsh = static_cast<float>(vshClamped);
    s.phie = static_cast<float>(phie);
    s.sw = static_cast<float>(sw);
    s.permMd = static_cast<float>(perm);
    s.vMatrix = static_cast<float>(vm);
    s.vHydrocarbon = static_cast<float>(vh);
    s.vWater = static_cast<float>(vw);
    out.append(s);
  }
  return out;
}

inline QVector<CurveData> synthesizePetroCurves(const QVector<CurveData> &pool,
                                                const PetroParams &p)
{
  QVector<CurveData> curves;
  const QVector<PetroSample> samples = evaluateFromPool(pool, p);
  if (samples.isEmpty())
    return curves;

  CurveData phie;
  phie.name = QStringLiteral("PHIE");
  phie.unit = QStringLiteral("%");
  phie.minScale = 0.0f;
  phie.maxScale = 40.0f;
  phie.color = VistaPalette::phiePen();
  phie.penWidth = 1.4f;

  CurveData perm;
  perm.name = QStringLiteral("PERM");
  perm.unit = QStringLiteral("mD");
  perm.minScale = 0.01f;
  perm.maxScale = 1000.0f;
  perm.isLogarithmic = true;
  perm.color = VistaPalette::permPen();
  perm.penWidth = 1.2f;
  perm.penStyle = Qt::DashLine;

  CurveData sw;
  sw.name = QStringLiteral("SW");
  sw.unit = QStringLiteral("%");
  sw.minScale = 0.0f;
  sw.maxScale = 100.0f;
  sw.color = VistaPalette::swPen();
  sw.penWidth = 1.3f;

  phie.depths.reserve(samples.size());
  phie.values.reserve(samples.size());
  perm.depths.reserve(samples.size());
  perm.values.reserve(samples.size());
  sw.depths.reserve(samples.size());
  sw.values.reserve(samples.size());

  for (const auto &s : samples)
  {
    phie.depths.append(s.depth);
    phie.values.append(s.phie * 100.0f);
    perm.depths.append(s.depth);
    perm.values.append(s.permMd);
    sw.depths.append(s.depth);
    sw.values.append(s.sw * 100.0f);
  }
  curves << phie << perm << sw;
  return curves;
}

} // namespace VistaPetrophys

} // namespace WellComposite
