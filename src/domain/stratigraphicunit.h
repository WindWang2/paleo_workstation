// 层：数据
#pragma once
#include <QString>
#include <QStringList>
#include <QPair>
#include <QMetaType>
#include <QVariantMap>
#include <QVector>

// 相邻地震界面间的完整层段是分析和成果的空间范围。
namespace paleo::strat
{

struct UnitSelection
{
  QString schemeId;
  QString revision;      // 空 = 当前头修订（执行前必须解析为具体修订再写入任务记录）
  QString intervalId;
  QString subIntervalId; // 识别历史小层身份，禁止将其作为完整层段使用
  bool aggregate = true; // 沿用既有完整层段的持久化身份
  int subIndex = 0;
  QString displayName;   // 仅用于显示，不参与身份
  // 父单元上下界面名（由方案派生写入，禁止调用方自行拆分显示名）。
  // 仅作历史图层键桥接（constraints.<top>）；身份仍是 intervalId。
  QString topBoundary;
  QString bottomBoundary;
  // 可选：一级层段内的二级实测地震层段（来自 horizon_charisma 等 TWT 有序界面对）。
  // 两者同时为空 = 一级整段；两者同时非空 = 该一级层段内的二级层段。
  // 严禁借用已退役的 subIntervalId / subIndex 字段。
  QString secondaryTop;
  QString secondaryBottom;

  bool isSecondaryInterval() const
  {
    return !secondaryTop.isEmpty() && !secondaryBottom.isEmpty();
  }
  bool isValid() const
  {
    if ( schemeId.isEmpty() || intervalId.isEmpty() )
      return false;
    if ( secondaryTop.isEmpty() != secondaryBottom.isEmpty() )
      return false;
    return aggregate && subIntervalId.isEmpty() && subIndex == 0;
  }
  bool operator==( const UnitSelection &o ) const
  {
    return schemeId == o.schemeId && revision == o.revision && intervalId == o.intervalId &&
           subIntervalId == o.subIntervalId && aggregate == o.aggregate &&
           subIndex == o.subIndex && secondaryTop == o.secondaryTop &&
           secondaryBottom == o.secondaryBottom;
  }
};

// 结果缓存键：方案 + 修订 + 单元身份 + 几何指纹 + 参数摘要。显示名不进键。
QString cacheKey( const UnitSelection &selection, const QString &unitFingerprint, const QString &parameterSha256 );

// 图层/资产命名用的稳定令牌（如 "agg-int-xxxx"）；无效选择回空。
QString layerToken( const UnitSelection &selection );

// 识别旧成果持久化的自动小层身份。
bool isRetiredLayerHorizon( const QString &horizon );
bool isRetiredAnalysisResult( const QVariantMap &metadata );

enum class LabelKind
{
  Boundary,      // 单一界面名（T70）——不是单元，不能直接承载成果
  Interval,      // 相邻界面对（T70–T71）
  NonAdjacent,   // 跨多个父单元的旧段（如 T70–T72），不能直接改名为单元
  Unknown
};

struct LabelClassification
{
  LabelKind kind = LabelKind::Unknown;
  QString top;
  QString bottom;
};

// 按有序界面名单（浅→深）分类一个历史标签。不按名字猜测：只有完整匹配
// 「界面」或「相邻界面对」才给出对应类别。
LabelClassification classifyLabel( const QString &label, const QStringList &orderedBoundaries );

// 有序界面 → 父单元（相邻对）。界面名单来自工程参数，不写死任何层位。
QVector<QPair<QString, QString>> adjacentIntervals( const QStringList &orderedBoundaries );

// 任务参数 / 信号载荷往返（显示名不参与身份；缺字段 → 无效选择）。
QVariantMap toMap( const UnitSelection &selection );
UnitSelection fromMap( const QVariantMap &map );

// 分析成果图层键：有效 UnitSelection → layerToken；否则回落 legacyHorizon（旧界面标签）。
// 调用方不得再自行拆分「T70–T71」字符串。
QString analysisLayerKey( const UnitSelection &selection, const QString &legacyHorizon = {} );

// 人类可读的一级/二级层段显示路径：
//   · 一级：displayName（回退 topBoundary–bottomBoundary / intervalId）
//   · 二级：parentLabel / shortSecondaryTop–shortSecondaryBottom（避免裸哈希键出现在界面）
QString unitDisplayPath( const UnitSelection &selection );

} // namespace paleo::strat

Q_DECLARE_METATYPE( paleo::strat::UnitSelection )
