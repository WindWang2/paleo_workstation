// 层：数据
// services/synthetictracecapabilityspec.cpp — 见 synthetictracecapabilityspec.h。
#include "synthetictracecapabilityspec.h"

namespace paleo::synthetic_atom
{
namespace
{

AlgoPort inputPort( const QString &id, const QString &kind, const QString &unit = {} )
{
  AlgoPort port;
  port.id = id;
  port.kind = kind;
  port.required = true;
  port.unit = unit;
  port.axis = QStringLiteral( "MD" );
  return port;
}

AlgoPort outputPort( const QString &id, const QString &extension, const QString &unit,
                     const QString &axis, const QString &encoding, qint64 maxBytes, bool diagnostic )
{
  AlgoPort port;
  port.id = id;
  port.kind = QStringLiteral( "file" );
  port.required = true;
  port.unit = unit;
  port.axis = axis;
  port.constraints = { { QStringLiteral( "fileExtension" ), extension },
                       { QStringLiteral( "resultType" ), QStringLiteral( "agent_result/" ) + extension },
                       { QStringLiteral( "encoding" ), encoding },
                       { QStringLiteral( "maxBytes" ), QVariant::fromValue<qlonglong>( maxBytes ) } };
  if( diagnostic )
    port.constraints.insert( QStringLiteral( "diagnostic" ), true );
  return port;
}

} // namespace

CapabilitySpec syntheticTraceCapabilitySpec()
{
  CapabilitySpec spec;
  spec.capabilityId = QLatin1String( kCapabilityId );
  spec.contractVersion = kContractVersion;
  spec.kind = CapabilityKind::Compute;
  spec.algorithmId = QLatin1String( kAlgorithmId );
  spec.algorithmContractVersion = kAlgorithmContractVersion;
  spec.exposure = CapabilityExposure::Callable;
  spec.exposureReason = QStringLiteral(
      "native AC/DEN + explicit confirmed per-well time-depth synthetic seismogram (fixed 2 ms "
      "TWT axis aligned to retained-interface min-100ms start, normalized float32 amplitude); "
      "strict identical-axis MD window and declared MD reference domain; 3-port output "
      "(TIME.f64le, AMPLITUDE.f32le, QC.json); prepare freezes immutable snapshot, compute-only "
      "stages private outputs, publish commits existing outputs without recomputing" );
  spec.aliases = { QString::fromLatin1( kComputeToolName ) };
  spec.publishEffect = QStringLiteral( "optional" );
  spec.cancelSupported = true;
  spec.resumeSupported = false;
  spec.restartable = true;
  spec.operatorShapes = { QStringLiteral( "whole-window:ricker-convolution" ) };
  return spec;
}

void appendSyntheticTraceSpec( QVector<AlgorithmSpec> *specs )
{
  if( !specs )
    return;
  AlgorithmSpec spec;
  spec.id = QLatin1String( kAlgorithmId );
  spec.displayName = QStringLiteral( "Well log synthetic seismogram (agent v1)" );
  spec.engine = QStringLiteral( "native_cpp" );
  spec.complete = true;
  spec.contractVersion = kAlgorithmContractVersion;
  spec.implementationVersion = QLatin1String( kImplementationVersion );
  spec.executionShape = AlgorithmExecutionShape::WholeTrace;
  spec.reproducibility = AlgorithmReproducibility::Deterministic;
  spec.cancelSupported = true;

  AlgoPort acPort = inputPort( QStringLiteral( "AC" ), QStringLiteral( "well_curve_window" ),
                               QString::fromLatin1( kCanonicalAcUnit ) );
  acPort.constraints = { { QStringLiteral( "minSamples" ), kMinCurveSamples },
                         { QStringLiteral( "maxSamples" ), kMaxCurveSamples },
                         { QStringLiteral( "depthOrigin" ), QStringLiteral( "Declared" ) } };
  AlgoPort denPort = inputPort( QStringLiteral( "DEN" ), QStringLiteral( "well_curve_window" ),
                                QString::fromLatin1( kCanonicalDenUnit ) );
  denPort.constraints = acPort.constraints;
  AlgoPort tdPort = inputPort( QStringLiteral( "TIME_DEPTH" ), QStringLiteral( "time_depth_relation" ),
                               QString::fromLatin1( kCanonicalTimeUnit ) );
  tdPort.constraints = { { QStringLiteral( "selection" ), QStringLiteral( "confirmed_primary_unique" ) },
                         { QStringLiteral( "maxPoints" ), kMaxTdPoints } };
  spec.inputs = { acPort, denPort, tdPort };

  spec.outputs = {
      outputPort( QString::fromLatin1( kTimePort ), QStringLiteral( "f64le" ),
                  QString::fromLatin1( kCanonicalTimeUnit ), QString::fromLatin1( kCanonicalTimeType ),
                  QStringLiteral( "ieee754-f64-le" ), kMaxTimePortBytes, false ),
      outputPort( QString::fromLatin1( kAmplitudePort ), QStringLiteral( "f32le" ),
                  QString::fromLatin1( kDimensionlessUnit ), QString::fromLatin1( kCanonicalTimeType ),
                  QStringLiteral( "ieee754-f32-le" ), kMaxAmplitudePortBytes, false ),
      outputPort( QString::fromLatin1( kQcPort ), QStringLiteral( "json" ), QString(), QString(),
                  QStringLiteral( "utf8-json" ), kMaxQcJsonBytes, false ) };

  AlgorithmParamField ricker;
  ricker.key = QString::fromLatin1( key::kRickerHz );
  ricker.label = QStringLiteral( "Ricker wavelet dominant frequency (Hz)" );
  ricker.type = AlgorithmParamField::Double;
  ricker.required = false;
  ricker.applyDefaultWhenAbsent = true;
  ricker.defaultValue = kDefaultRickerHz;
  ricker.hasMin = true;
  ricker.minValue = kMinExclusiveRickerHz;
  ricker.hasMax = true;
  ricker.maxValue = kMaxExclusiveRickerHz;
  ricker.decimals = 3;
  spec.params = { ricker };

  specs->append( spec );
}

} // namespace paleo::synthetic_atom
