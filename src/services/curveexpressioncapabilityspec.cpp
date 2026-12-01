// 层：数据
// services/curveexpressioncapabilityspec.cpp — 见 curveexpressioncapabilityspec.h。
#include "curveexpressioncapabilityspec.h"

namespace paleo::curve_expr_atom
{
namespace
{

AlgoPort curveInputPort( const QString &id, bool required, int cardinalityMax )
{
  AlgoPort port;
  port.id = id;
  port.kind = QStringLiteral( "curve" );
  port.required = required;
  port.cardinalityMax = cardinalityMax;
  port.axis = QStringLiteral( "MD" );
  port.constraints = { { QStringLiteral( "depthOrigin" ), QStringLiteral( "Declared" ) },
                       { QStringLiteral( "selection" ), QStringLiteral( "host_resolved_input_ref" ) },
                       { QStringLiteral( "maxSamples" ), kMaxSamples } };
  return port;
}

AlgoPort outputPort( const QString &id, const QString &extension, const QString &resultType,
                     qint64 maxBytes )
{
  AlgoPort port;
  port.id = id;
  port.kind = QStringLiteral( "file" );
  port.required = true;
  port.unit = QString(); // 输出单位默认 unknown / 不在 LAS 或端口中伪装物理量纲
  port.axis = id == QLatin1String( kQcPort ) ? QString() : QStringLiteral( "MD" );
  port.constraints = { { QStringLiteral( "fileExtension" ), extension },
                       { QStringLiteral( "resultType" ), resultType },
                       { QStringLiteral( "maxBytes" ), QVariant::fromValue<qlonglong>( maxBytes ) } };
  return port;
}

AlgorithmParamField stringParam( const QString &name, bool required )
{
  AlgorithmParamField field;
  field.key = name;
  field.label = name;
  field.type = AlgorithmParamField::String;
  field.required = required;
  field.applyDefaultWhenAbsent = false;
  return field;
}

} // namespace

bool BudgetGuard::reserve( qint64 bytes, qint64 hardCeiling )
{
  releaseNow();
  if( bytes <= 0 || bytes > hardCeiling )
    return false;
  if( m_callbacks.limit )
  {
    const qint64 hostLimit = m_callbacks.limit();
    if( hostLimit > 0 && bytes > hostLimit )
      return false;
  }
  if( m_callbacks.tryReserve && !m_callbacks.tryReserve( bytes ) )
    return false;
  m_reservedBytes = bytes;
  m_active = true;
  return true;
}

void BudgetGuard::releaseNow()
{
  if( !m_active )
    return;
  const qint64 bytes = m_reservedBytes;
  m_reservedBytes = 0;
  m_active = false;
  if( m_callbacks.release && bytes > 0 )
    m_callbacks.release( bytes );
}

CapabilitySpec curveExpressionCapabilitySpec()
{
  CapabilitySpec spec;
  spec.capabilityId = QLatin1String( kCapabilityId );
  spec.contractVersion = kContractVersion;
  spec.kind = CapabilityKind::Compute;
  spec.algorithmId = QLatin1String( kAlgorithmId );
  spec.algorithmContractVersion = kAlgorithmContractVersion;
  spec.exposure = CapabilityExposure::Callable;
  spec.exposureReason = QStringLiteral(
      "bounded curveexpr DSL point-wise computation on one explicit well, one declared-MD axis window "
      "and 0..8 host-resolved strictly co-axial alias bindings; prepare freezes bounded values, "
      "compute-only runs chunked evaluation producing OUTPUT/ROWS/QC, publish commits without recomputing" );
  spec.aliases = { QString::fromLatin1( kToolName ) };
  spec.publishEffect = QStringLiteral( "optional" );
  spec.cancelSupported = true;
  spec.resumeSupported = false;
  spec.restartable = true;
  spec.operatorShapes = { QStringLiteral( "md-window:scalar" ) };
  return spec;
}

void appendCurveExpressionSpec( QVector<AlgorithmSpec> *specs )
{
  if( !specs )
    return;
  AlgorithmSpec spec;
  spec.id = QLatin1String( kAlgorithmId );
  spec.displayName = QStringLiteral( "Curve expression (agent v1)" );
  spec.engine = QStringLiteral( "native_cpp" );
  spec.complete = true;
  spec.contractVersion = kAlgorithmContractVersion;
  spec.implementationVersion = QLatin1String( kImplementationVersion );
  spec.executionShape = AlgorithmExecutionShape::Scalar;
  spec.reproducibility = AlgorithmReproducibility::Deterministic;
  spec.cancelSupported = true;
  spec.inputs = { curveInputPort( QStringLiteral( "AXIS" ), true, 1 ),
                  curveInputPort( QStringLiteral( "VARIABLES" ), false, kMaxVariables ) };
  spec.outputs = {
      outputPort( QString::fromLatin1( kOutputPort ), QStringLiteral( "las" ),
                  QStringLiteral( "agent_result/las" ), kMaxCombinedOutputBytes ),
      outputPort( QString::fromLatin1( kRowsPort ), QStringLiteral( "bin" ),
                  QStringLiteral( "agent_result/bin" ), kMaxCombinedOutputBytes ),
      outputPort( QString::fromLatin1( kQcPort ), QStringLiteral( "json" ),
                  QStringLiteral( "agent_result/json" ), kMaxQcBytes ) };
  spec.params = { stringParam( QString::fromLatin1( key::kExpression ), true ),
                  stringParam( QString::fromLatin1( key::kOutputMnemonic ), true ),
                  stringParam( QString::fromLatin1( key::kOutputDescription ), false ),
                  stringParam( QString::fromLatin1( key::kOutputUnitAnnotation ), false ) };
  specs->append( spec );
}

} // namespace paleo::curve_expr_atom
