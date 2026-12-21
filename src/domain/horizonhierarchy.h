// 层：数据
#pragma once

#include "domain/paleoexport.h"

#include <QString>
#include <QStringList>
#include <QVector>
#include <QtGlobal>

namespace paleo::horizon
{

// 地震层位两级分类（彻底替代历史 S1–S4 自动四等分）。
enum class HorizonLevel
{
  Primary = 1,   // 一级地震层位（如 New_horizom：T30..T85、Tg）
  Secondary = 2  // 二级地震层位（如 horizon_charisma：(70-72)1_charisma）
};

struct ParsedSecondaryName
{
  bool matched = false;
  QString rawName;         // 原始文件/资源名，如 "(85-tg)1_charisma"
  QString topToken;        // 括号内上界原始词，如 "85"
  QString bottomToken;     // 括号内下界原始词，如 "tg"
  int sourceIndex = 0;     // 尾号（仅来源展示与无共同点兜底，绝不代表地层 TWT 顺序）
  QString canonicalTop;    // 唯一命中一级层位名后的规范名，如 "T85"
  QString canonicalBottom; // 唯一命中一级层位名后的规范名，如 "Tg"

  bool resolvedParents() const
  {
    return matched && !canonicalTop.isEmpty() && !canonicalBottom.isEmpty();
  }
  QString parentIntervalKey() const
  {
    return resolvedParents() ? (canonicalTop + QStringLiteral("–") + canonicalBottom) : QString();
  }
};

// 解析 Charisma 二级层位名：^(<top>-<bottom>)<index>_charisma$（大小写不敏感）。
// token 匹配一级名单时支持直接大小写不敏感匹配（tg -> Tg）或补 "T" 前缀（70 -> T70）。
// 零命中或多义命中时 canonical* 保持空串，不猜测归属。
PALEO_CORE_SDK_EXPORT ParsedSecondaryName parseSecondaryHorizonName(
    const QString &name, const QStringList &primaryBoundaries = {});

// 判定层位层级：先按名称语法（_charisma 命名模式），再参考可选来源路径提示（如 horizon_charisma）。
PALEO_CORE_SDK_EXPORT HorizonLevel classifyHorizonLevel(
    const QString &name, const QString &sourcePathHint = {});

// 共同 (inline, crossline) 格点采样（仅用于拓扑定序与边界交叉诊断，不改写原始 Z）。
struct HorizonGridPoint
{
  qint64 inlineNo = 0;
  qint64 crosslineNo = 0;
  double twtMs = 0.0;
};

struct HorizonPairDiagnostic
{
  QString upperName;
  QString lowerName;
  int commonPoints = 0;
  int invertedCount = 0;
  int equalCount = 0;
  double inversionRatio = 0.0;
  double minDeltaMs = 0.0;
  double medianDeltaMs = 0.0;
  double maxDeltaMs = 0.0;
};

struct HorizonOrderInput
{
  QString name;
  int fallbackIndex = 0;
  double meanTwtMs = 0.0;
  bool hasMeanTwt = false;
  QVector<HorizonGridPoint> samples;
};

struct HorizonOrderResult
{
  QStringList orderedNames;                   // 浅 → 深（共同格点 TWT 拓扑序）
  bool usedFallbackOrder = false;             // 存在无共同格点或成环时为 true
  QVector<HorizonPairDiagnostic> adjacent;    // 相邻对统计（含交叉数/分位数）
  QVector<HorizonPairDiagnostic> inversions;  // 发生交叉（invertedCount > 0）的对
  QStringList warnings;                       // 可读诊断文案
};

// 按共同 (inline, crossline) 格点上的 TWT 多数方向拓扑排序（浅 → 深）。
// 绝不默认按文件名尾号排序（实测 (70-72) 序列为 1<2<3<7<4<8<5<9<6，(72-73) 为 4<1<5<2<3）。
// 若指定 parentTop/parentBottom，且在 inputs 中缺失或出现与二级层位交叉，均如实记录诊断而不修改 Z。
PALEO_CORE_SDK_EXPORT HorizonOrderResult orderHorizonsByColocatedTwt(
    const QVector<HorizonOrderInput> &inputs,
    const QString &parentTopName = {},
    const QString &parentBottomName = {});

struct HorizonBoundaryPair
{
  QString top;
  QString bottom;
  QString displayLabel() const { return top + QStringLiteral("–") + bottom; }
};

// 在一级层段 [parentTop, parentBottom] 内按已排好 TWT 序的二级层位派生相邻二级层段。
// secondaryOrdered 为空时返回空（调用方直接使用一级整段）。
PALEO_CORE_SDK_EXPORT QVector<HorizonBoundaryPair> deriveSecondaryIntervals(
    const QString &parentTop, const QString &parentBottom,
    const QStringList &secondaryOrdered);

// 展示简称：去掉末尾 "_charisma"（大小写不敏感）；其余原样返回。
PALEO_CORE_SDK_EXPORT QString shortHorizonDisplayName(const QString &rawName);

// 按中文语义输出层级标签（供树节点与诊断共用，单一词表源）。
PALEO_CORE_SDK_EXPORT QString horizonLevelLabel(HorizonLevel level);

} // namespace paleo::horizon
