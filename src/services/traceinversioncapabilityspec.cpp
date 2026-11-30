// 层：数据
// services/traceinversioncapabilityspec.cpp — 见 traceinversioncapabilityspec.h。
#include "traceinversioncapabilityspec.h"

namespace paleo::trace_inversion_atom
{
namespace
{

AlgorithmParamField optionalParam( const QString &name, AlgorithmParamField::Type type )
{
  AlgorithmParamField field;
  field.key = name;
  field.type = type;
  field.required = false;
  field.applyDefaultWhenAbsent = false;
  return field;
}

AlgorithmParamField doubleParam( const QString &name, bool hasMin, double minValue, bool hasMax, double maxValue,
                                 bool hasDefault = false, double defaultValue = 0.0 )
{
  AlgorithmParamField field = optionalParam( name, AlgorithmParamField::Double );
  field.hasMin = hasMin;
  field.minValue = minValue;
  field.hasMax = hasMax;
  field.maxValue = maxValue;
  if( hasDefault )
  {
    field.applyDefaultWhenAbsent = true;
    field.defaultValue = defaultValue;
  }
  return field;
}

AlgorithmParamField intParam( const QString &name, int minValue, int maxValue, int defaultValue )
{
  AlgorithmParamField field = optionalParam( name, AlgorithmParamField::Int );
  field.hasMin = true;
  field.minValue = double( minValue );
  field.hasMax = true;
  field.maxValue = double( maxValue );
  field.applyDefaultWhenAbsent = true;
  field.defaultValue = defaultValue;
  return field;
}

AlgorithmParamField listParam( const QString &name, const QStringList &values, const QString &def, bool required = false )
{
  AlgorithmParamField field = optionalParam( name, AlgorithmParamField::InList );
  field.required = required;
  if( !def.isEmpty() )
  {
    field.applyDefaultWhenAbsent = true;
    field.defaultValue = def;
  }
  for( const QString &value : values )
  {
    AlgorithmParamOption option;
    option.label = value;
    option.value = value;
    field.options.append( option );
  }
  return field;
}

AlgoPort outputPort( const QString &id, const QString &extension, qint64 maxBytes )
{
  AlgoPort port;
  port.id = id;
  port.kind = QStringLiteral( "file" );
  port.required = true;
  port.unit = QString::fromLatin1( kDimensionlessUnit );
  port.axis = QStringLiteral( "TWT" );
  port.constraints = { { QStringLiteral( "fileExtension" ), extension },
                       { QStringLiteral( "resultType" ), QStringLiteral( "agent_result/" ) + extension },
                       { QStringLiteral( "maxBytes" ), QVariant::fromValue<qlonglong>( maxBytes ) } };
  return port;
}

} // namespace

bool methodFromId( const QString &id, Method *method )
{
  if( id == QLatin1String( kMethodBandlimited ) )
  {
    if( method )
      *method = Method::Bandlimited;
    return true;
  }
  if( id == QLatin1String( kMethodSparseSpike ) )
  {
    if( method )
      *method = Method::SparseSpike;
    return true;
  }
  return false;
}

QString methodId( Method method )
{
  return method == Method::SparseSpike ? QString::fromLatin1( kMethodSparseSpike )
                                       : QString::fromLatin1( kMethodBandlimited );
}

QString relativeSemanticsId( Method method )
{
  return method == Method::SparseSpike ? QString::fromLatin1( kSemanticsSparseSeedOneRatio )
                                       : QString::fromLatin1( kSemanticsBandlimitedLogRelative );
}

bool lambdaModeFromId( const QString &id, LambdaMode *mode )
{
  if( id == QLatin1String( kLambdaModeFixed ) )
  {
    if( mode )
      *mode = LambdaMode::Fixed;
    return true;
  }
  if( id == QLatin1String( kLambdaModeAutoExisting ) )
  {
    if( mode )
      *mode = LambdaMode::AutoExisting;
    return true;
  }
  return false;
}

QString lambdaModeId( LambdaMode mode )
{
  return mode == LambdaMode::Fixed ? QString::fromLatin1( kLambdaModeFixed )
                                   : QString::fromLatin1( kLambdaModeAutoExisting );
}

bool paramMinimumExclusive( const QString &name )
{
  return name == QLatin1String( key::kWaveletFreqHz ) || name == QLatin1String( key::kWaveletLengthMs ) ||
         name == QLatin1String( key::kAmplitudeScale ) || name == QLatin1String( key::kLambda );
}

QStringList optionalParams( Method method )
{
  QStringList keys{ QString::fromLatin1( key::kWaveletPhaseDeg ),
                    QString::fromLatin1( key::kAmplitudeScaleBasis ),
                    QString::fromLatin1( key::kMaxClampedFraction ) };
  if( method == Method::SparseSpike )
  {
    keys << QString::fromLatin1( key::kMaxIterations )
         << QString::fromLatin1( key::kRelativeTolerance );
  }
  return keys;
}

QStringList applicableParams( Method method )
{
  QStringList keys{ QString::fromLatin1( key::kMethod ),
                    QString::fromLatin1( key::kWaveletType ),
                    QString::fromLatin1( key::kWaveletFreqHz ),
                    QString::fromLatin1( key::kWaveletLengthMs ),
                    QString::fromLatin1( key::kWaveletPhaseDeg ),
                    QString::fromLatin1( key::kAmplitudeScale ),
                    QString::fromLatin1( key::kAmplitudeScaleBasis ),
                    QString::fromLatin1( key::kMaxClampedFraction ) };
  if( method == Method::SparseSpike )
  {
    keys << QString::fromLatin1( key::kLambdaMode )
         << QString::fromLatin1( key::kLambda )
         << QString::fromLatin1( key::kMaxIterations )
         << QString::fromLatin1( key::kRelativeTolerance );
  }
  return keys;
}

QStringList requiredParams( Method method, const QString &lambdaMode, bool *ok )
{
  bool valid = true;
  QStringList keys{ QString::fromLatin1( key::kMethod ),
                    QString::fromLatin1( key::kWaveletType ),
                    QString::fromLatin1( key::kWaveletFreqHz ),
                    QString::fromLatin1( key::kWaveletLengthMs ),
                    QString::fromLatin1( key::kAmplitudeScale ) };
  if( method == Method::SparseSpike )
  {
    keys << QString::fromLatin1( key::kLambdaMode );
    if( lambdaMode == QLatin1String( kLambdaModeFixed ) )
      keys << QString::fromLatin1( key::kLambda );
    else if( lambdaMode != QLatin1String( kLambdaModeAutoExisting ) )
      valid = false;
  }
  if( ok )
    *ok = valid;
  return keys;
}

CapabilitySpec traceRelativeInversionCapabilitySpec()
{
  CapabilitySpec spec;
  spec.capabilityId = QLatin1String( kCapabilityId );
  spec.contractVersion = kContractVersion;
  spec.kind = CapabilityKind::Compute;
  spec.algorithmId = QLatin1String( kAlgorithmId );
  spec.algorithmContractVersion = kAlgorithmContractVersion;
  spec.exposure = CapabilityExposure::Callable;
  spec.exposureReason = QStringLiteral(
      "whole-trace single seismic trace relative impedance inversion (bandlimited log-relative "
      "or sparse-spike seed-one ratio) over host-discovered projected SegyQuickV1 seismic volume "
      "with explicit Ricker wavelet and explicit amplitude_scale; lowFreq=nullptr; bounded "
      "4-port output (REFLECTIVITY.f32, RELATIVE.f32, WAVELET.json, QC.json); prepare freezes "
      "immutable trace+wavelet snapshot, compute-only stages private outputs, publish commits "
      "existing computed outputs without recomputing" );
  spec.aliases = { QString::fromLatin1( kComputeToolName ) };
  spec.publishEffect = QStringLiteral( "optional" );
  spec.cancelSupported = true;
  spec.resumeSupported = false;
  spec.restartable = true;
  spec.operatorShapes = { QStringLiteral( "whole-trace:fft-waterlevel" ),
                          QStringLiteral( "whole-trace:fista-l1" ) };
  return spec;
}

void appendTraceRelativeInversionSpec( QVector<AlgorithmSpec> *specs )
{
  if( !specs )
    return;
  AlgorithmSpec spec;
  spec.id = QLatin1String( kAlgorithmId );
  spec.displayName = QStringLiteral( "Single-trace relative impedance inversion (agent v1)" );
  spec.engine = QStringLiteral( "native_cpp" );
  spec.complete = true;
  spec.contractVersion = kAlgorithmContractVersion;
  spec.implementationVersion = QLatin1String( kImplementationVersion );
  spec.executionShape = AlgorithmExecutionShape::WholeTrace;
  spec.reproducibility = AlgorithmReproducibility::Deterministic;
  spec.cancelSupported = true;

  AlgoPort tracePort;
  tracePort.id = QStringLiteral( "TRACE" );
  tracePort.kind = QStringLiteral( "seismic_trace" );
  tracePort.required = true;
  tracePort.axis = QStringLiteral( "TWT" );
  tracePort.constraints = { { QStringLiteral( "selection" ), QStringLiteral( "host_discovered_input_ref" ) },
                            { QStringLiteral( "minSamples" ), kMinTraceSamples },
                            { QStringLiteral( "maxSamples" ), kMaxTraceSamples } };
  spec.inputs = { tracePort };

  spec.outputs = { outputPort( QString::fromLatin1( kReflectivityPort ), QStringLiteral( "f32" ), kMaxPortF32Bytes ),
                   outputPort( QString::fromLatin1( kRelativePort ), QStringLiteral( "f32" ), kMaxPortF32Bytes ),
                   outputPort( QString::fromLatin1( kWaveletPort ), QStringLiteral( "json" ), kMaxWaveletJsonBytes ),
                   outputPort( QString::fromLatin1( kQcPort ), QStringLiteral( "json" ), kMaxQcJsonBytes ) };

  AlgorithmParamField scaleBasis = optionalParam( QString::fromLatin1( key::kAmplitudeScaleBasis ),
                                                  AlgorithmParamField::String );
  scaleBasis.applyDefaultWhenAbsent = true;
  scaleBasis.defaultValue = QString::fromLatin1( kDefaultAmplitudeScaleBasis );

  spec.params = {
      listParam( QString::fromLatin1( key::kMethod ),
                 { QString::fromLatin1( kMethodBandlimited ), QString::fromLatin1( kMethodSparseSpike ) },
                 QString(), true ),
      listParam( QString::fromLatin1( key::kWaveletType ),
                 { QString::fromLatin1( kWaveletTypeRicker ) },
                 QString(), true ),
      doubleParam( QString::fromLatin1( key::kWaveletFreqHz ), true, 0.0, false, 0.0 ),
      doubleParam( QString::fromLatin1( key::kWaveletLengthMs ), true, 0.0, false, 0.0 ),
      doubleParam( QString::fromLatin1( key::kWaveletPhaseDeg ), true, -180.0, true, 180.0, true, 0.0 ),
      doubleParam( QString::fromLatin1( key::kAmplitudeScale ), true, 0.0, false, 0.0 ),
      scaleBasis,
      doubleParam( QString::fromLatin1( key::kMaxClampedFraction ), true, 0.0, true, 1.0, true, 0.05 ),
      listParam( QString::fromLatin1( key::kLambdaMode ),
                 { QString::fromLatin1( kLambdaModeFixed ), QString::fromLatin1( kLambdaModeAutoExisting ) },
                 QString() ),
      doubleParam( QString::fromLatin1( key::kLambda ), true, 0.0, false, 0.0 ),
      intParam( QString::fromLatin1( key::kMaxIterations ), kMinSparseIterations, kMaxSparseIterations, 200 ),
      doubleParam( QString::fromLatin1( key::kRelativeTolerance ), true, 1e-9, true, 1e-1, true, 1e-4 ) };

  specs->append( spec );
}

} // namespace paleo::trace_inversion_atom
