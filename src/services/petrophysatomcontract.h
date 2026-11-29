// 层：数据
// services/petrophysatomcontract.h — J1 曲线原子的纯值数据合同（无 Qt 控件、无宿主对象）。
//
// 三个部分：
//   1. 请求解码（decodeCurveRequest）：工具实参与宿主 ExecuteRequest 共用同一严格
//      解码器——阶段、WellRef、角色 input_ref、采样窗、公式参数按公式合同逐项判定；
//      模型给出的引用/参数一律是不可信输入，只在宿主解析后才成为身份。
//   2. 单位与核前提（resolve*Unit / finalizeCurvePlan）：复用 wellnumeric 的已知
//      词表，但其「空单位按标准单位」的遗留分支不对本外部合同放行；曲线与常数
//      换算到同一核单位后再校验核前提（ρma>ρf、Δtf>Δtma、Cp≥1、a/m/n/Rw 正有限）。
//   3. 冻结计划（PetrophysCurvePlan）：prepare 物化后持久化的唯一事实来源；
//      compute/publish/恢复只消费它，严格 JSON 往返，不接受未知键。
#pragma once

#include "domain/documentsource.h"
#include "domain/wellref.h"
#include "petrophyscapabilityspec.h"

#include <QJsonObject>
#include <QString>
#include <QVariantMap>
#include <QVector>

#include <functional>

class DataCatalog;

namespace paleo::petrophys_atom
{

// ---- 单位词表（v1 闭合；未知/空单位一律 Unknown，不猜）----
enum class UnitFamily
{
  Unknown,
  DepthMetre,         // → 米
  DepthFoot,          // → 米（× 0.3048）
  DensityGPerCc,      // → g/cc
  DensityKgPerM3,     // → g/cc（× 0.001）
  AcousticUsPerM,     // → µs/m
  AcousticUsPerFt,    // → µs/m（× 1/0.3048）
  Percent,            // 孔隙度百分数
  Fraction,           // 孔隙度体积分数
  ResistivityMetre,   // Ω·m 族（不换算，只要求同族）
  ResistivityFoot,    // Ω·ft 族
  Response            // 其它已声明响应单位（如 GR 的 API/GAPI）：原样使用
};
struct UnitResolution
{
  UnitFamily family = UnitFamily::Unknown;
  double scale = 0.0;    // 原值 × scale → 规范单位
  QString canonicalUnit; // 规范单位标签
};
QString normalizeUnit( const QString &unit ); // trim + 去尾点 + 大写
UnitResolution resolveDepthUnit( const QString &unit );
UnitResolution resolveDensityUnit( const QString &unit );
UnitResolution resolveAcousticUnit( const QString &unit );
UnitResolution resolvePorosityUnit( const QString &unit );
UnitResolution resolveResistivityUnit( const QString &unit );
// GR 等响应单位：只要求已声明、有界，不换算。
UnitResolution resolveResponseUnit( const QString &unit );

// ---- well_curves 的 input_ref（严格形状）----
// 它是定位证据，不是授权：重放/读取时宿主必须复验其解析到当前允许范围内的
// 实际对象与精确版本。
struct InputRef
{
  document::SourceRef source;
  QString sourceVersionId;
  qlonglong wellId = 0, logSetId = 0, curveId = 0, totalSamples = 0;
  QString unit, depthType, depthUnit, depthReference; // 目录声明值
  QString wellboreKey;                                // 可空：well-level 来源
};
// 键集合封闭、标识为规范十进制字符串；井/文档须与请求一致。
bool parseInputRef( const QJsonObject &json, const document::WellRef &well, InputRef *ref,
                    QString *code );
QJsonObject inputRefJson( const InputRef &ref );

// ---- 解码后的请求 ----
struct CurveRequest
{
  QString phase; // prepare | compute-only | publish
  document::WellRef well;
  Formula formula = Formula::VshLinear;
  bool archieInlineDensity = false;
  QVector<InputRef> roles; // 与 rolesForFormula 同序
  Role driverRole = Role::GR;
  qlonglong firstSample = 0;
  int sampleCount = 0;
  bool processed = true;
  QString sourceOperationId; // compute-only / publish 的唯一输入
  QVariantMap parameters;    // prepare：经形状校验的原值
};
// 空串 = 通过。arguments 即工具实参（publish_intent/contract_version/binding_mode/
// inputs/parameters）；宿主路径以同一组键从 ExecuteRequest 合成后调用。
QString decodeCurveRequest( const QJsonObject &arguments, CurveRequest *request );

// ---- 冻结计划 ----
struct RolePlan
{
  Role role = Role::GR;
  InputRef ref;
  QString curveName;     // 物化后回填
  UnitResolution unit;   // 声明单位 → 规范单位
  bool resampled = false;   // 对齐方式：true = 线性重采样，false = 精确同轴
  qint64 samples = 0, missing = 0, sourceNull = 0, thresholdAnomaly = 0, edited = 0;
  qint64 uncovered = 0, resampleMissing = 0;
};

struct PetrophysCurvePlan
{
  int contractVersion = kContractVersion;
  QString implementationVersion = QString::fromLatin1( kImplementationVersion );
  document::WellRef well;
  QString wellName;
  QString wellboreStatus; // unconfirmed | confirmed
  QString wellboreKey;
  qlonglong firstSample = 0;
  int sampleCount = 0;
  bool processed = true;
  Formula formula = Formula::VshLinear;
  bool archieInlineDensity = false;
  Role driverRole = Role::GR;
  QString depthUnit, depthReference; // 驱动角色的已声明 MD 单位/基准
  double mdFirst = 0.0, mdLast = 0.0; // 驱动轴首末深度（对齐后回填）
  bool axisResolved = false;
  QVector<RolePlan> roles;
  QVariantMap effectiveParameters; // AlgorithmSpec 默认值补齐后的有效参数（原值）
  QVariantMap canonical;           // 规范单位下的核输入
  QString grBaselineMode;
  double grBaselineMin = 0.0, grBaselineMax = 0.0; // 实际基线（窗口极值在物化后回填）
  bool grBaselineResolved = false;
  QString grBaselineUnit;
  bool qcBandEnabled = true;
  double qcLo = 0.0, qcHi = 1.0;
  QString outputMnemonic, outputDescription;
  QString snapshotPath, snapshotSha256; // 工程相对路径 / 内容摘要
  qint64 snapshotBytes = 0;
  QVariantMap readMetrics, estimate;

  QJsonObject toJson() const;
  static bool fromJson( const QJsonObject &json, PetrophysCurvePlan *plan, QString *code );
};

// 形状 + 语义一致性（恢复、compute 立项前、发布前共用）。materialized=true 时
// 还要求物化凭据齐全（快照、驱动轴范围、各角色计量）。空串 = 通过。
QString validateCurvePlan( const PetrophysCurvePlan &plan, bool materialized );
// 绑定快照的计划摘要：不含 snapshot/sourceVerification 两键的规范 JSON 的 SHA-256。
QString curvePlanDigest( const PetrophysCurvePlan &plan );
// 供宿主解析后、物化前建立计划（公式/角色/窗口/有效参数/规范常数/核前提）。
QString finalizeCurvePlan( const CurveRequest &request, PetrophysCurvePlan *plan );
// 严格外部实参 → 解码 → 建立计划（任一步失败返回同一机器码）。
QString finalizeCurvePlan( const QJsonObject &arguments, PetrophysCurvePlan *plan );
// 有界、不含路径的模型可见事实（prepare 回包）。
QJsonObject curvePlanFacts( const PetrophysCurvePlan &plan );
// I/O 之前的 checked 资源估算（结构估算，非 RSS 实测）；溢出或超合同 → ok=false。
QVariantMap estimateCurveResources( int roleCount, int samples, bool *ok );
// 内容寻址快照的工程相对路径（.paleo/capability-ops/petrophys-snapshots/<sha>/curves.bin）。
QString petrophysSnapshotRelativePath( const QString &sha256 );

bool isValidMnemonic( const QString &mnemonic );
bool isBoundedText( const QString &text, int maximum = kMaxTextLength );
bool isDecimalId( const QString &text, qlonglong *value, bool allowZero = false );
// operationId 形态：非空、≤256、仅字母数字与 -/_。
bool isOpaqueId( const QString &text );

} // namespace paleo::petrophys_atom
