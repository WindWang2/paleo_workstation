// 层：数据
// services/wellclustercapabilityspec.cpp — 见 wellclustercapabilityspec.h。
#include "wellclustercapabilityspec.h"

namespace paleo::well_cluster
{
namespace
{

AlgoPort outputPort( const QString &id, const QString &extension, const QString &encoding, qint64 maxBytes )
{
  AlgoPort port;
  port.id = id;
  port.kind = QStringLiteral( "file" );
  port.required = true;
  port.axis = QStringLiteral( "MD" );
  port.constraints = { { QStringLiteral( "fileExtension" ), extension },
                       { QStringLiteral( "resultType" ), QStringLiteral( "agent_result/" ) + extension },
                       { QStringLiteral( "encoding" ), encoding },
                       { QStringLiteral( "maxBytes" ), QVariant::fromValue<qlonglong>( maxBytes ) } };
  return port;
}

} // namespace

CapabilitySpec wellClusterCapabilitySpec()
{
  CapabilitySpec spec;
  spec.capabilityId = QLatin1String( kCapabilityId );
  spec.contractVersion = kContractVersion;
  spec.kind = CapabilityKind::Compute;
  spec.algorithmId = QLatin1String( kAlgorithmId );
  spec.algorithmContractVersion = kAlgorithmContractVersion;
  spec.exposure = CapabilityExposure::Callable;
  spec.exposureReason = QStringLiteral(
      "native KMeans / diagonal GMM over an explicit ordered 2-8 curve window of one well (declared MD, "
      "identical axis, population Welford standardization); fit freezes the exact sample matrix and saves "
      "the actual model with its training transform; apply reuses that authenticated model on another well "
      "via cluster::predict without refitting; 4-port output (MODEL.json, LABELS.las, ROWS.bin, QC.json); "
      "cluster ids are raw 0-based center order without geological meaning; prepare freezes an immutable "
      "snapshot, compute-only stages private outputs, publish commits existing outputs without recomputing" );
  spec.aliases = { QString::fromLatin1( kComputeToolName ) };
  spec.publishEffect = QStringLiteral( "optional" );
  spec.cancelSupported = true;
  spec.resumeSupported = false;
  spec.restartable = true;
  spec.operatorShapes = { QStringLiteral( "whole-window:row-clustering" ) };
  return spec;
}

void appendWellClusterSpec( QVector<AlgorithmSpec> *specs )
{
  if( !specs )
    return;
  AlgorithmSpec spec;
  spec.id = QLatin1String( kAlgorithmId );
  spec.displayName = QStringLiteral( "Well log curve clustering model (agent v1)" );
  spec.engine = QStringLiteral( "native_cpp" );
  spec.complete = true;
  spec.contractVersion = kAlgorithmContractVersion;
  spec.implementationVersion = QLatin1String( kImplementationVersion );
  spec.executionShape = AlgorithmExecutionShape::WholeTrace;
  spec.reproducibility = AlgorithmReproducibility::Deterministic;
  spec.cancelSupported = true;

  AlgoPort featuresPort;
  featuresPort.id = QStringLiteral( "FEATURES" );
  featuresPort.kind = QStringLiteral( "well_curve_window" );
  featuresPort.required = true;
  featuresPort.axis = QStringLiteral( "MD" );
  featuresPort.cardinalityMin = kMinFeatures;
  featuresPort.cardinalityMax = kMaxFeatures;
  featuresPort.constraints = { { QStringLiteral( "minFeatures" ), kMinFeatures },
                               { QStringLiteral( "maxFeatures" ), kMaxFeatures },
                               { QStringLiteral( "minSamples" ), kMinWindowRows },
                               { QStringLiteral( "maxSamples" ), kMaxWindowRows },
                               { QStringLiteral( "depthOrigin" ), QStringLiteral( "Declared" ) },
                               { QStringLiteral( "unitPolicy" ), QStringLiteral( "declared_no_conversion" ) } };
  AlgoPort modelPort;
  modelPort.id = QString::fromLatin1( kModelPort );
  modelPort.kind = QStringLiteral( "cluster_model" );
  modelPort.required = false; // 仅 apply 消费；fit 不接受模型输入
  modelPort.constraints = { { QStringLiteral( "schema" ), QString::fromLatin1( kModelSchema ) },
                            { QStringLiteral( "source" ), QStringLiteral( "fit_model_port_only" ) } };
  spec.inputs = { featuresPort, modelPort };

  spec.outputs = {
      outputPort( QString::fromLatin1( kModelPort ), QStringLiteral( "json" ), QStringLiteral( "utf8-json" ),
                  kMaxModelBytes ),
      outputPort( QString::fromLatin1( kLabelsPort ), QStringLiteral( "las" ), QStringLiteral( "las2-text" ),
                  kMaxLasTextBytes ),
      outputPort( QString::fromLatin1( kRowsPort ), QStringLiteral( "bin" ), QStringLiteral( "row40-le-v1" ),
                  kMaxRowsPortBytes ),
      outputPort( QString::fromLatin1( kQcPort ), QStringLiteral( "json" ), QStringLiteral( "utf8-json" ),
                  kMaxQcJsonBytes ) };

  AlgorithmParamField method;
  method.key = QString::fromLatin1( key::kMethod );
  method.label = QStringLiteral( "Clustering method" );
  method.type = AlgorithmParamField::InList;
  method.required = false;
  method.applyDefaultWhenAbsent = true;
  method.defaultValue = QString::fromLatin1( kMethodKMeans );
  method.options = { { QStringLiteral( "KMeans" ), QString::fromLatin1( kMethodKMeans ) },
                     { QStringLiteral( "Diagonal GMM" ), QString::fromLatin1( kMethodDiagGmm ) } };
  AlgorithmParamField k;
  k.key = QString::fromLatin1( key::kK );
  k.label = QStringLiteral( "Requested number of clusters" );
  k.type = AlgorithmParamField::Int;
  k.required = false;
  k.applyDefaultWhenAbsent = true;
  k.defaultValue = kDefaultK;
  k.hasMin = true;
  k.minValue = kMinK;
  k.hasMax = true;
  k.maxValue = kMaxK;
  AlgorithmParamField seed;
  seed.key = QString::fromLatin1( key::kSeed );
  seed.label = QStringLiteral("Random seed (uint64 decimal string)");
  seed.type = AlgorithmParamField::String;
  seed.required = false;
  seed.applyDefaultWhenAbsent = true;
  seed.defaultValue = QString::fromLatin1( kDefaultSeed );
  AlgorithmParamField iterations;
  iterations.key = QString::fromLatin1( key::kMaxIterations );
  iterations.label = QStringLiteral( "Maximum iterations" );
  iterations.type = AlgorithmParamField::Int;
  iterations.required = false;
  iterations.applyDefaultWhenAbsent = true;
  iterations.defaultValue = kDefaultIterations;
  iterations.hasMin = true;
  iterations.minValue = kMinIterations;
  iterations.hasMax = true;
  iterations.maxValue = kMaxIterations;
  spec.params = { method, k, seed, iterations };
  specs->append( spec );
}

} // namespace paleo::well_cluster
