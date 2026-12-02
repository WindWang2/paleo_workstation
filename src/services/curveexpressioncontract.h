// 层：数据
// services/curveexpressioncontract.h — M4 受管测井曲线受限表达式原子的纯值合同与冻结计划。
#pragma once

#include "curveexpressioncapabilityspec.h"
#include "curveexpressioncompiler.h"
#include "petrophysatomcontract.h"

#include <QJsonObject>
#include <QString>
#include <QVariantMap>
#include <QVector>

namespace paleo::curve_expr_atom
{

struct CurveWindowSpec
{
  paleo::petrophys_atom::InputRef ref;
  qlonglong firstSample = 0;
  int sampleCount = 0;

  bool operator==( const CurveWindowSpec & ) const = default;
};

struct VariableBindingSpec
{
  QString alias;
  CurveWindowSpec window;

  bool operator==( const VariableBindingSpec & ) const = default;
};

struct CurveExpressionRequest
{
  QString phase; // prepare | compute-only | publish
  document::WellRef well;
  CurveWindowSpec axis;
  QVector<VariableBindingSpec> variables;
  bool processed = true;
  QString sourceOperationId;
  QString expression;
  QString outputMnemonic;
  QString outputDescription;
  QString outputUnitAnnotation;
};

struct CurveExpressionReadRequest
{
  QString operationId;
  QString view = QStringLiteral( "samples" ); // summary | recipe | samples
  int firstRow = 0;
  int rowCount = 0; // 0 = 使用默认页长
  bool hasRowCount = false;
  QString cursor;
};

struct FrozenAxisPlan
{
  CurveWindowSpec window;
  QString curveName;
  QString canonicalDepthUnit = QStringLiteral( "M" );
  double depthScaleToMetres = 1.0;
  double mdFirstM = 0.0;
  double mdLastM = 0.0;
  bool axisResolved = false;
};

struct FrozenVariablePlan
{
  QString alias;
  int slot = 0;
  CurveWindowSpec window;
  QString curveName;
  QString canonicalDepthUnit = QStringLiteral( "M" );
  double depthScaleToMetres = 1.0;
  bool reusedAxisRead = false;
  qint64 samples = 0;
  qint64 finiteCount = 0;
  qint64 missingCount = 0;
  qint64 sourceNullCount = 0;
  qint64 sourceNanCount = 0;
  qint64 sourcePosInfCount = 0;
  qint64 sourceNegInfCount = 0;
  qint64 thresholdAnomalyCount = 0;
  qint64 editedCount = 0;
  qint64 finiteThresholdAnomalyCount = 0;
  qint64 finiteEditedCount = 0;
};

struct CurveExpressionPlan
{
  int contractVersion = kContractVersion;
  QString implementationVersion = QString::fromLatin1( kImplementationVersion );
  QString compilerVersion = QString::fromLatin1( kCompilerVersion );
  QString inputNormalizationVersion = QString::fromLatin1( kInputNormalizationVersion );
  document::WellRef well;
  QString wellName;
  QString wellboreStatus; // well_level | confirmed
  QString wellboreKey;
  bool processed = true;
  int sampleCount = 0;
  QString expression;
  int astNodeCount = 0;
  int astMaxTreeDepth = 0;
  QString programDigest;
  FrozenAxisPlan axis;
  QVector<FrozenVariablePlan> variables; // 严格按 compiled.usedVariables 槽位序冻结
  QString outputMnemonic;
  QString outputDescription;
  QString unitStatus = QString::fromLatin1( kUnitStatusUnknown ); // unknown | caller_declared_unverified
  QString outputUnitAnnotation;
  QString snapshotPath;
  QString snapshotSha256;
  qint64 snapshotBytes = 0;
  QVariantMap readMetrics;
  QVariantMap estimate;

  QStringList variableAliases() const;
  QJsonObject toJson() const;
  static bool fromJson( const QJsonObject &json, CurveExpressionPlan *plan, QString *code );
};

bool isValidOutputMnemonic( const QString &mnemonic );
bool isSingleLineBoundedText( const QString &text, int maximum, bool allowEmpty = false );
bool isDeclaredNonUnknownText( const QString &text, int maximum );
bool hasAuthorityOverrideKey( const QJsonObject &arguments );

// 严格外部请求解码（准备/继承两类阶段互斥；先过编译与工作量估算，再进宿主解析）。
QString decodeCurveExpressionRequest( const QJsonObject &arguments, CurveExpressionRequest *request,
                                      CompileFailure *compileFailure = nullptr,
                                      QString *field = nullptr );

QString decodeCurveExpressionReadRequest( const QJsonObject &arguments,
                                          CurveExpressionReadRequest *request,
                                          QString *field = nullptr );

// 从已解码请求建立未物化冻结计划（重编译取得规范程序摘要 + 资源预检）。
QString finalizeCurveExpressionPlan( const CurveExpressionRequest &request,
                                     CurveExpressionPlan *plan,
                                     CompileFailure *compileFailure = nullptr );

QString finalizeCurveExpressionPlan( const QJsonObject &arguments,
                                     CurveExpressionPlan *plan,
                                     CompileFailure *compileFailure = nullptr,
                                     QString *field = nullptr );

QString validateCurveExpressionPlan( const CurveExpressionPlan &plan, bool materialized );
QString curveExpressionPlanDigest( const CurveExpressionPlan &plan );
QJsonObject curveExpressionPlanFacts( const CurveExpressionPlan &plan );

// checked 资源/内存估算（结构估算，非 RSS 实测）；溢出或超首版硬上限时 ok=false。
QVariantMap estimateCurveExpressionResources( int uniqueChannelCount, int sampleCount,
                                              int astNodeCount, int usedVarCount, bool *ok );

// 内容寻址冻结快照相对路径：.paleo/capability-ops/curveexpr-snapshots/<sha256>/snapshot.bin
QString curveExpressionSnapshotRelativePath( const QString &sha256 );

} // namespace paleo::curve_expr_atom
