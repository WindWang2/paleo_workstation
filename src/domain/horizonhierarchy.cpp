// 层：数据
#include "horizonhierarchy.h"

#include <QHash>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace paleo::horizon
{
namespace
{

QString matchPrimaryToken(const QString &token, const QStringList &primaryBoundaries)
{
  const QString trimmed = token.trimmed();
  if (trimmed.isEmpty() || primaryBoundaries.isEmpty())
    return {};
  QStringList exactMatches;
  for (const QString &candidate : primaryBoundaries)
  {
    if (candidate.compare(trimmed, Qt::CaseInsensitive) == 0)
      exactMatches.append(candidate);
  }
  if (exactMatches.size() == 1)
    return exactMatches.front();
  if (exactMatches.size() > 1)
    return {};

  // Charisma 常见缩写：如 "(70-72)1_charisma" 中的 "70" 对应一级层位 "T70"。
  if (!trimmed.startsWith(QLatin1Char('T'), Qt::CaseInsensitive))
  {
    const QString prefixed = QLatin1Char('T') + trimmed;
    QStringList prefMatches;
    for (const QString &candidate : primaryBoundaries)
    {
      if (candidate.compare(prefixed, Qt::CaseInsensitive) == 0)
        prefMatches.append(candidate);
    }
    if (prefMatches.size() == 1)
      return prefMatches.front();
  }
  return {};
}

// 同一 (inline, crossline) 多点时取均值并按 (inline, crossline) 升序整理。
QVector<HorizonGridPoint> normalizeSamples(QVector<HorizonGridPoint> pts)
{
  QVector<HorizonGridPoint> clean;
  clean.reserve(pts.size());
  for (const auto &p : pts)
  {
    if (std::isfinite(p.twtMs))
      clean.append(p);
  }
  std::sort(clean.begin(), clean.end(), [](const HorizonGridPoint &a, const HorizonGridPoint &b) {
    return a.inlineNo != b.inlineNo ? a.inlineNo < b.inlineNo : a.crosslineNo < b.crosslineNo;
  });
  QVector<HorizonGridPoint> merged;
  merged.reserve(clean.size());
  for (qsizetype i = 0; i < clean.size();)
  {
    qsizetype j = i + 1;
    double sum = clean[i].twtMs;
    while (j < clean.size() && clean[j].inlineNo == clean[i].inlineNo &&
           clean[j].crosslineNo == clean[i].crosslineNo)
    {
      sum += clean[j].twtMs;
      ++j;
    }
    HorizonGridPoint out = clean[i];
    out.twtMs = sum / double(j - i);
    merged.append(out);
    i = j;
  }
  return merged;
}

struct PairStats
{
  int common = 0;
  int above = 0; // a < b
  int below = 0; // a > b
  int equal = 0;
  QVector<double> diffsBMinusA;
};

PairStats compareSortedGrids(const QVector<HorizonGridPoint> &a,
                             const QVector<HorizonGridPoint> &b)
{
  PairStats st;
  qsizetype ia = 0;
  qsizetype ib = 0;
  while (ia < a.size() && ib < b.size())
  {
    const bool aLess = a[ia].inlineNo != b[ib].inlineNo
                           ? a[ia].inlineNo < b[ib].inlineNo
                           : a[ia].crosslineNo < b[ib].crosslineNo;
    if (aLess)
    {
      ++ia;
      continue;
    }
    const bool bLess = b[ib].inlineNo != a[ia].inlineNo
                           ? b[ib].inlineNo < a[ia].inlineNo
                           : b[ib].crosslineNo < a[ia].crosslineNo;
    if (bLess)
    {
      ++ib;
      continue;
    }
    ++st.common;
    const double d = b[ib].twtMs - a[ia].twtMs;
    st.diffsBMinusA.append(d);
    if (d > 0.0)
      ++st.above;
    else if (d < 0.0)
      ++st.below;
    else
      ++st.equal;
    ++ia;
    ++ib;
  }
  return st;
}

HorizonPairDiagnostic makeDiagnostic(const QString &upperName, const QString &lowerName,
                                     const PairStats &st, bool reverse)
{
  HorizonPairDiagnostic d;
  d.upperName = upperName;
  d.lowerName = lowerName;
  d.commonPoints = st.common;
  d.equalCount = st.equal;
  if (st.common == 0)
    return d;
  d.invertedCount = reverse ? st.above : st.below;
  d.inversionRatio = double(d.invertedCount) / double(st.common);
  QVector<double> deltas;
  deltas.reserve(st.diffsBMinusA.size());
  for (double v : st.diffsBMinusA)
    deltas.append(reverse ? -v : v);
  std::sort(deltas.begin(), deltas.end());
  d.minDeltaMs = deltas.front();
  d.medianDeltaMs = deltas[deltas.size() / 2];
  d.maxDeltaMs = deltas.back();
  return d;
}

double effectiveMean(const HorizonOrderInput &in, const QVector<HorizonGridPoint> &norm)
{
  if (in.hasMeanTwt && std::isfinite(in.meanTwtMs))
    return in.meanTwtMs;
  if (norm.isEmpty())
    return std::numeric_limits<double>::infinity();
  double sum = 0.0;
  for (const auto &p : norm)
    sum += p.twtMs;
  return sum / double(norm.size());
}

} // namespace

ParsedSecondaryName parseSecondaryHorizonName(const QString &name,
                                              const QStringList &primaryBoundaries)
{
  ParsedSecondaryName out;
  out.rawName = name.trimmed();
  if (out.rawName.isEmpty())
    return out;
  static const QRegularExpression re(
      QStringLiteral(R"(^\(([^()\s-]+)-([^()\s-]+)\)(\d+)(?:_charisma)?$)"),
      QRegularExpression::CaseInsensitiveOption);
  const auto m = re.match(out.rawName);
  if (!m.hasMatch())
    return out;
  bool okIdx = false;
  const int idx = m.captured(3).toInt(&okIdx);
  if (!okIdx || idx <= 0)
    return out;
  out.matched = true;
  out.topToken = m.captured(1).trimmed();
  out.bottomToken = m.captured(2).trimmed();
  out.sourceIndex = idx;
  if (!primaryBoundaries.isEmpty())
  {
    out.canonicalTop = matchPrimaryToken(out.topToken, primaryBoundaries);
    out.canonicalBottom = matchPrimaryToken(out.bottomToken, primaryBoundaries);
  }
  return out;
}

HorizonLevel classifyHorizonLevel(const QString &name, const QString &sourcePathHint)
{
  if (parseSecondaryHorizonName(name).matched)
    return HorizonLevel::Secondary;
  const QString normPath = sourcePathHint.toLower();
  if (normPath.contains(QStringLiteral("horizon_charisma")) ||
      normPath.contains(QStringLiteral("horizon_custom")) ||
      name.trimmed().endsWith(QStringLiteral("_charisma"), Qt::CaseInsensitive))
    return HorizonLevel::Secondary;
  return HorizonLevel::Primary;
}

HorizonOrderResult orderHorizonsByColocatedTwt(const QVector<HorizonOrderInput> &inputs,
                                               const QString &parentTopName,
                                               const QString &parentBottomName)
{
  HorizonOrderResult result;
  const qsizetype n = inputs.size();
  if (n == 0)
    return result;

  QVector<QVector<HorizonGridPoint>> grids(n);
  QVector<double> means(n);
  for (qsizetype i = 0; i < n; ++i)
  {
    grids[i] = normalizeSamples(inputs[i].samples);
    means[i] = effectiveMean(inputs[i], grids[i]);
  }

  // 两两比较共同 (IL, XL) 格点。
  QVector<PairStats> matrix(n * n);
  QVector<QVector<qsizetype>> succ(n);
  QVector<int> indeg(n, 0);
  for (qsizetype i = 0; i < n; ++i)
  {
    for (qsizetype j = i + 1; j < n; ++j)
    {
      const PairStats st = compareSortedGrids(grids[i], grids[j]);
      matrix[i * n + j] = st;
      if (st.common == 0 || st.above == st.below)
      {
        result.usedFallbackOrder = true;
        result.warnings.append(
            QStringLiteral("层位 %1 与 %2 %3，按平均时间/次级顺序就位")
                .arg(inputs[i].name, inputs[j].name,
                     st.common == 0 ? QStringLiteral("无共同网格点")
                                    : QStringLiteral("在共同网格点上深浅持平")));
        continue;
      }
      const qsizetype upper = st.above > st.below ? i : j;
      const qsizetype lower = upper == i ? j : i;
      succ[upper].append(lower);
      ++indeg[lower];
    }
  }

  // 可选：强制记录 parentTop / parentBottom 相对其他层位的诊断（不覆盖真实投票关系）。
  const auto shallower = [&](qsizetype a, qsizetype b) {
    if (std::isfinite(means[a]) && std::isfinite(means[b]) && std::abs(means[a] - means[b]) > 1e-6)
      return means[a] < means[b];
    if (inputs[a].fallbackIndex != inputs[b].fallbackIndex)
      return inputs[a].fallbackIndex < inputs[b].fallbackIndex;
    return inputs[a].name < inputs[b].name;
  };

  QVector<bool> emitted(n, false);
  QVector<qsizetype> order;
  order.reserve(n);
  for (qsizetype step = 0; step < n; ++step)
  {
    qsizetype pick = -1;
    bool hasZero = false;
    for (qsizetype k = 0; k < n; ++k)
    {
      if (emitted[k])
        continue;
      const bool kZero = indeg[k] == 0;
      if (pick < 0 || (kZero && !hasZero) || (kZero == hasZero && shallower(k, pick)))
      {
        pick = k;
        hasZero = kZero;
      }
    }
    if (!hasZero)
    {
      result.usedFallbackOrder = true;
      result.warnings.append(
          QStringLiteral("层位排序存在局部成环，已按平均时间释放节点 %1").arg(inputs[pick].name));
    }
    emitted[pick] = true;
    order.append(pick);
    for (qsizetype s : succ[pick])
    {
      if (indeg[s] > 0)
        --indeg[s];
    }
  }

  result.orderedNames.reserve(n);
  for (qsizetype idx : order)
    result.orderedNames.append(inputs[idx].name);

  // 输出相邻对统计与交叉清单（诚实保留，不改 Z）。
  for (qsizetype p = 0; p + 1 < n; ++p)
  {
    const qsizetype u = order[p];
    const qsizetype l = order[p + 1];
    const bool rev = u > l;
    const PairStats &st = rev ? matrix[l * n + u] : matrix[u * n + l];
    const auto diag = makeDiagnostic(inputs[u].name, inputs[l].name, st, rev);
    result.adjacent.append(diag);
    if (diag.invertedCount > 0)
    {
      result.inversions.append(diag);
      result.warnings.append(
          QStringLiteral("层位 %1 与 %2 在 %3/%4 个共同格点存在交叉（最小 ΔTWT=%5 ms）")
              .arg(diag.upperName, diag.lowerName)
              .arg(diag.invertedCount)
              .arg(diag.commonPoints)
              .arg(QString::number(diag.minDeltaMs, 'f', 2)));
    }
  }

  if (!parentTopName.isEmpty() && !result.orderedNames.isEmpty() &&
      result.orderedNames.front().compare(parentTopName, Qt::CaseInsensitive) != 0)
  {
    result.warnings.append(
        QStringLiteral("一级上界 %1 未位于排序最浅端（当前最浅：%2），请核对层位交叉或拾取")
            .arg(parentTopName, result.orderedNames.front()));
  }
  if (!parentBottomName.isEmpty() && !result.orderedNames.isEmpty() &&
      result.orderedNames.back().compare(parentBottomName, Qt::CaseInsensitive) != 0)
  {
    result.warnings.append(
        QStringLiteral("一级下界 %1 未位于排序最深端（当前最深：%2），请核对层位交叉或拾取")
            .arg(parentBottomName, result.orderedNames.back()));
  }

  return result;
}

QVector<HorizonBoundaryPair> deriveSecondaryIntervals(const QString &parentTop,
                                                      const QString &parentBottom,
                                                      const QStringList &secondaryOrdered)
{
  QVector<HorizonBoundaryPair> out;
  if (parentTop.isEmpty() || parentBottom.isEmpty() || secondaryOrdered.isEmpty())
    return out;
  QStringList chain;
  chain.reserve(secondaryOrdered.size() + 2);
  chain.append(parentTop);
  for (const QString &s : secondaryOrdered)
  {
    if (!s.trimmed().isEmpty())
      chain.append(s.trimmed());
  }
  chain.append(parentBottom);
  out.reserve(chain.size() - 1);
  for (qsizetype i = 0; i + 1 < chain.size(); ++i)
    out.append({chain[i], chain[i + 1]});
  return out;
}

QString shortHorizonDisplayName(const QString &rawName)
{
  const QString trimmed = rawName.trimmed();
  static const QRegularExpression suffix(QStringLiteral(R"(_charisma$)"),
                                         QRegularExpression::CaseInsensitiveOption);
  if (suffix.match(trimmed).hasMatch())
  {
    QString out = trimmed;
    out.remove(suffix);
    return out;
  }
  return trimmed;
}

QString horizonLevelLabel(HorizonLevel level)
{
  return level == HorizonLevel::Secondary ? QStringLiteral("二级层位")
                                          : QStringLiteral("一级层位");
}

} // namespace paleo::horizon
