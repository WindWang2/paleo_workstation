// 层：功能
#pragma once
// propertymodelworkflow_internal.h — PR-2.1：propertymodelworkflow.cpp 拆分后跨 TU 共用的
// 内部辅助。原为该 .cpp 的两个匿名命名空间，函数体逐字一致，自由函数加 inline 以免重复符号。

#include "propertymodelworkflow.h"
#include "workflowerrors_internal.h"
#include "../catalog/datacatalog.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QHash>
#include <QRegularExpression>
#include <QString>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace
{


using paleo::workflow_detail::setError;

inline QString num(double v) { return QString::number(v, 'g', 17); }

inline void appendFloatHash(QCryptographicHash *hash, const std::vector<float> &values)
{
  if (!values.empty())
    hash->addData(reinterpret_cast<const char *>(values.data()),
                  static_cast<int>(values.size() * sizeof(float)));
}

inline QString resolveSurfacePath(const QString &projectDir, const QString &path)
{
  if (path.isEmpty())
    return path;
  if (QDir::isAbsolutePath(path))
    return QDir::cleanPath(path);
  return QDir::cleanPath(QFileInfo(QDir(projectDir).filePath(path)).absoluteFilePath());
}

inline std::vector<paleo::stratgrid::WellCurve>
sortedWells(const std::vector<paleo::stratgrid::WellCurve> &wells)
{
  std::vector<paleo::stratgrid::WellCurve> out = wells;
  std::stable_sort(out.begin(), out.end(),
                   [](const paleo::stratgrid::WellCurve &a, const paleo::stratgrid::WellCurve &b) {
                     return a.wellId < b.wellId;
                   });
  return out;
}

// 按 wellId 稳定排序后的去重曲线名（空名跳过）。provenance 与 catalog extra 共用。
inline QString curveProvenance(const std::vector<paleo::stratgrid::WellCurve> &wells)
{
  QStringList names;
  for (const paleo::stratgrid::WellCurve &well : sortedWells(wells))
  {
    if (well.curveName.isEmpty() || names.contains(well.curveName))
      continue;
    names.append(well.curveName);
  }
  return names.join(QLatin1Char(','));
}

struct HorizonPick
{
  QString path;
  bool found = false;
};

inline bool stemMatchesToken(const QString &label, const QString &token, bool *exact)
{
  const QString stem = QFileInfo(label).completeBaseName(); if (token.isEmpty() || stem.isEmpty()) return false;
  const QRegularExpression re(QStringLiteral("(?<![A-Za-z0-9])") + QRegularExpression::escape(token) + QStringLiteral("(?![A-Za-z0-9])"));
  if (!re.match(stem).hasMatch()) return false; // 边界匹配：T7 不得命中 T70
  if (stem == token) *exact = true; return true;
}

inline HorizonPick findHorizonRaster(DataCatalog *catalog, const QString &projectDir, const QString &token)
{
  HorizonPick best;
  if (!catalog || token.isEmpty())
    return best;
  bool have = false;
  bool bestExact = false;
  // #127 同型：versionNumber 是资产内局部序号，跨资产不可比。跨资产的「更新」
  // 用 catalog 版本表的提交序（行序，重开稳定）。
  QHash<QString, int> commitOrder;
  {
    const QVector<CatalogVersion> all = catalog->versions();
    commitOrder.reserve(all.size());
    for (int i = 0; i < all.size(); ++i)
      commitOrder.insert(all.at(i).id, i);
  }
  int bestOrder = -1;
  for (const CatalogAsset &asset : catalog->assets())
  {
    if (asset.type != QLatin1String("horizon"))
      continue;
    const QVector<CatalogVersion> versions = catalog->versionsForAsset(asset.id);
    CatalogVersion latest;
    bool haveVer = false;
    for (const CatalogVersion &version : versions)
    {
      if (!haveVer || version.versionNumber > latest.versionNumber)
      {
        latest = version;
        haveVer = true;
      }
    }
    if (!haveVer)
      continue;
    const QString path = DataCatalog::resolvedVersionPath(projectDir, latest);
    if (path.isEmpty())
      continue;
    bool matched = false;
    bool exact = false;
    if (stemMatchesToken(asset.displayName, token, &exact))
      matched = true;
    for (const CatalogVersion &version : versions)
    {
      if (stemMatchesToken(version.fileName, token, &exact))
        matched = true;
    }
    if (!matched)
      continue;
    const int order = commitOrder.value(latest.id, -1);
    const bool better = !have || (exact && !bestExact) || (exact == bestExact && order > bestOrder);
    if (!better)
      continue;
    have = true;
    bestExact = exact;
    bestOrder = order;
    best.path = path;
    best.found = true;
  }
  return best;
}


// WKT POLYGON/MULTIPOLYGON → 外环坐标对（孔洞不另取——编图产物是无重叠
// 邻接瓦片，孔洞口径递延）。解析不出 ≥3 点 → 空。
inline std::vector<std::vector<std::pair<double, double>>>
outerRingsFromWkt(const QString &wkt)
{
  std::vector<std::vector<std::pair<double, double>>> rings;
  const QString trimmed = wkt.trimmed();
  if (!trimmed.contains(QLatin1String("POLYGON"), Qt::CaseInsensitive))
    return rings;
  static const QRegularExpression numRe(
      QStringLiteral("[-+]?(?:\\d+\\.?\\d*|\\.\\d+)(?:[eE][-+]?\\d+)?"));
  const QStringList chunks = trimmed.split(QLatin1Char('('));
  for (const QString &chunk : chunks)
  {
    QRegularExpressionMatchIterator it = numRe.globalMatch(chunk);
    std::vector<double> nums;
    while (it.hasNext())
      nums.push_back(it.next().captured().toDouble());
    std::vector<std::pair<double, double>> pts;
    for (std::size_t i = 0; i + 1 < nums.size(); i += 2)
      pts.emplace_back(nums[i], nums[i + 1]);
    if (pts.size() >= 3)
      rings.push_back(std::move(pts));
  }
  return rings;
}


} // namespace
