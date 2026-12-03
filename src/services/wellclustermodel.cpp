// 层：数据
// services/wellclustermodel.cpp — 见 wellclustermodel.h。
#include "wellclustermodel.h"
// 重头 algorithms/cluster/cluster.h 由本 TU 直接 include（不经门面头出闸）。
#include "algorithms/cluster/cluster.h"
#include "faciesclassificationservice.h"
#include "wellcluster_internal.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <limits>

namespace paleo::well_cluster
{
namespace
{

constexpr double pi = 3.14159265358979323846;

bool finiteAll( const std::vector<double> &values )
{
  return std::all_of( values.begin(), values.end(), []( double v ) { return std::isfinite( v ); } );
}

QJsonArray doubleArray( const std::vector<double> &values )
{
  QJsonArray out;
  for( double v : values )
    out.append( v );
  return out;
}

// 严格数值数组：长度精确、每项为有限 JSON 数值（不接受 null/字符串/布尔）。
bool parseDoubleArray( const QJsonValue &value, size_t expected, std::vector<double> *out )
{
  if( !value.isArray() || size_t( value.toArray().size() ) != expected )
    return false;
  std::vector<double> values( expected );
  const QJsonArray array = value.toArray();
  for( size_t i = 0; i < expected; ++i )
    if( !detail::finiteNumber( array.at( int( i ) ), &values[i] ) )
      return false;
  *out = std::move( values );
  return true;
}

bool parseDoubleMatrix( const QJsonValue &value, size_t rows, size_t cols, std::vector<double> *out )
{
  if( !value.isArray() || size_t( value.toArray().size() ) != rows )
    return false;
  std::vector<double> values;
  values.reserve( rows * cols );
  const QJsonArray array = value.toArray();
  for( size_t r = 0; r < rows; ++r )
  {
    std::vector<double> row;
    if( !parseDoubleArray( array.at( int( r ) ), cols, &row ) )
      return false;
    values.insert( values.end(), row.begin(), row.end() );
  }
  *out = std::move( values );
  return true;
}

QJsonArray doubleMatrix( const std::vector<double> &values, size_t rows, size_t cols )
{
  QJsonArray out;
  for( size_t r = 0; r < rows; ++r )
    out.append( doubleArray( std::vector<double>( values.begin() + std::ptrdiff_t( r * cols ),
                                                  values.begin() + std::ptrdiff_t( ( r + 1 ) * cols ) ) ) );
  return out;
}

bool exactKeys( const QJsonObject &object, const QSet<QString> &keys )
{
  if( object.size() != keys.size() )
    return false;
  for( auto it = object.constBegin(); it != object.constEnd(); ++it )
    if( !keys.contains( it.key() ) )
      return false;
  return true;
}

bool stringArray( const QJsonValue &value, size_t expected, QStringList *out )
{
  if( !value.isArray() || size_t( value.toArray().size() ) != expected )
    return false;
  for( const QJsonValue &item : value.toArray() )
  {
    if( !item.isString() )
      return false;
    out->append( item.toString() );
  }
  return true;
}

cluster::Control controlOf( const std::function<bool()> &cancelled )
{
  cluster::Control ctl;
  ctl.cancelled = cancelled;
  return ctl;
}

} // namespace

CompactMatrix compactValidRows( const FrozenClusterSnapshot &snapshot )
{
  CompactMatrix out;
  const int d = snapshot.features();
  out.matrix.dimensions = size_t( d );
  const int n = snapshot.rows();
  for( int i = 0; i < n; ++i )
  {
    if( !snapshot.valid[size_t( i )] )
      continue;
    out.sourceRow.push_back( quint64( i ) );
    for( int f = 0; f < d; ++f )
      out.matrix.values.push_back( snapshot.values[size_t( f )][size_t( i )] );
  }
  return out;
}

QString validateClusterModel( const ClusterModel &model )
{
  const auto bad = []() { return QStringLiteral( "cluster_model_invalid" ); };
  const size_t k = size_t( model.k ), d = size_t( model.dimensions );
  if( model.k < kMinK || model.k > kMaxK || model.dimensions < kMinFeatures || model.dimensions > kMaxFeatures ||
      model.centers.size() != k * d || model.weights.size() != k || model.mean.size() != d || model.sd.size() != d ||
      model.constantColumns.size() != d || model.features.size() != d || model.populationN < 1 ||
      !finiteAll( model.centers ) || !finiteAll( model.weights ) || !finiteAll( model.mean ) || !finiteAll( model.sd ) )
    return bad();
  if( !std::all_of( model.sd.begin(), model.sd.end(), []( double v ) { return v > 0.0; } ) )
    return bad();
  if( model.isGmm() )
  {
    if( model.variances.size() != k * d || !finiteAll( model.variances ) )
      return bad();
    // 核的 predict 只校验正权重；适配器另校方差正且权重和为 1（不静默重归一化损坏模型）。
    for( double v : model.variances )
      if( !( v > 0.0 ) )
        return bad();
    for( double w : model.weights )
      if( !( w > 0.0 ) )
        return bad();
  }
  else if( model.method != QLatin1String( kMethodKMeans ) || !model.variances.empty() )
    return bad();
  else
  {
    // KMeans 经验占比：可为 0（重复中心时后者无样本），但不得为负。
    for( double w : model.weights )
      if( !( w >= 0.0 ) )
        return bad();
  }
  double sum = 0.0;
  for( double w : model.weights )
    sum += w;
  if( !std::isfinite( sum ) || std::abs( sum - 1.0 ) > kWeightSumTolerance )
    return bad();
  for( size_t j = 0; j < d; ++j )
  {
    const bool constant = model.constantColumns[j];
    if( constant ? model.sd[j] != 1.0 : !( model.sd[j] > 0.0 ) )
      return bad();
    if( !isBoundedText( model.features[j].curveName, 64 ) || !isBoundedText( model.features[j].unit, 32 ) )
      return bad();
  }
  if( model.rowsValid < 1 || model.rowsValid > model.rowsRequested || !detail::isHex64( model.sampleMatrixSha256 ) ||
      !detail::isHex64( model.maskSha256 ) || model.iterations < 0 || model.iterations > kMaxIterations ||
      !finiteAll( model.objectiveHistory ) || ( model.hasBic && !std::isfinite( model.bic ) ) )
    return bad();
  return {};
}

QByteArray encodeClusterModel( const ClusterModel &model, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return QByteArray{};
  };
  const QString invalid = validateClusterModel( model );
  if( !invalid.isEmpty() )
    return fail( invalid );
  const size_t k = size_t( model.k ), d = size_t( model.dimensions );
  QJsonArray features;
  for( size_t j = 0; j < d; ++j )
    features.append( QJsonObject{ { QStringLiteral( "slot" ), model.features[j].slot },
                                  { QStringLiteral( "curve_name" ), model.features[j].curveName },
                                  { QStringLiteral( "unit" ), model.features[j].unit } } );
  QJsonArray constantColumns;
  for( bool c : model.constantColumns )
    constantColumns.append( c );
  QJsonObject diagnostics{
      { QStringLiteral( "iterations" ), model.iterations },
      { QStringLiteral( "objective_history" ), doubleArray( model.objectiveHistory ) },
      { QStringLiteral( "objective" ), model.isGmm() ? QStringLiteral( "observed_log_likelihood" ) : QStringLiteral( "sse" ) },
      { QStringLiteral( "chunked_em" ), model.chunkedEm },
      { QStringLiteral( "likelihood_decreased" ), model.likelihoodDecreased },
      // cluster::Result 没有 converged/stop_reason；仅凭 ok 或 iterations<max 不能推定精确收敛原因。
      { QStringLiteral( "convergence" ), QStringLiteral( "unknown" ) } };
  if( model.hasBic )
    diagnostics.insert( QStringLiteral( "bic" ), model.bic );
  QJsonObject obj{
      { QStringLiteral( "schema" ), QString::fromLatin1( kModelSchema ) },
      { QStringLiteral( "capability_id" ), QString::fromLatin1( kCapabilityId ) },
      { QStringLiteral( "contract_version" ), kContractVersion },
      { QStringLiteral( "implementation_version" ), QString::fromLatin1( kImplementationVersion ) },
      { QStringLiteral( "method" ), model.method },
      { QStringLiteral( "k" ), model.k },
      { QStringLiteral( "dimensions" ), model.dimensions },
      { QStringLiteral( "centers" ), doubleMatrix( model.centers, k, d ) },
      { QStringLiteral( "weights" ), doubleArray( model.weights ) },
      { QStringLiteral( "normalization" ),
        QJsonObject{ { QStringLiteral( "kind" ), QString::fromLatin1( kTransformKind ) },
                     { QStringLiteral( "mean" ), doubleArray( model.mean ) },
                     { QStringLiteral( "sd" ), doubleArray( model.sd ) },
                     { QStringLiteral( "population_n" ), double( model.populationN ) },
                     { QStringLiteral( "constant_columns" ), constantColumns } } },
      { QStringLiteral( "features" ), features },
      { QStringLiteral( "processed" ), model.processed },
      { QStringLiteral( "training" ),
        QJsonObject{ { QStringLiteral( "operation_id" ), model.trainingOperationId },
                     { QStringLiteral( "well_entity_id" ), model.trainingWellEntityId },
                     { QStringLiteral( "model_well_id" ), model.trainingModelWellId },
                     { QStringLiteral( "rows_requested" ), model.rowsRequested },
                     { QStringLiteral( "rows_valid" ), model.rowsValid },
                     { QStringLiteral( "sample_matrix_sha256" ), model.sampleMatrixSha256 },
                     { QStringLiteral( "mask_sha256" ), model.maskSha256 },
                     { QStringLiteral( "k_requested" ), model.kRequested },
                     { QStringLiteral( "seed" ), model.seed },
                     { QStringLiteral( "max_iterations" ), model.maxIterations },
                     { QStringLiteral( "tolerance" ), kKernelTolerance },
                     { QStringLiteral( "variance_floor" ), kVarianceFloor } } },
      { QStringLiteral( "diagnostics" ), diagnostics },
      { QStringLiteral( "confidence_semantics" ),
        model.isGmm() ? QString::fromLatin1( kConfidenceGmm ) : QString::fromLatin1( kConfidenceKMeans ) },
      { QStringLiteral( "distance_semantics" ), QStringLiteral( "squared_euclidean_in_training_standardized_space" ) },
      { QStringLiteral( "label_semantics" ), QStringLiteral( "raw_0_based_center_index_no_geological_meaning" ) } };
  if( model.isGmm() )
    obj.insert( QStringLiteral( "variances" ), doubleMatrix( model.variances, k, d ) );
  const QByteArray bytes = QJsonDocument( obj ).toJson( QJsonDocument::Compact );
  if( bytes.isEmpty() || bytes.size() > kMaxModelBytes )
    return fail( QStringLiteral( "cluster_model_budget_exceeded" ) );
  if( code )
    code->clear();
  return bytes;
}

bool decodeClusterModel( QByteArrayView bytes, ClusterModel *model, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return false;
  };
  if( !model || bytes.isEmpty() || bytes.size() > kMaxModelBytes )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  const QJsonDocument doc = QJsonDocument::fromJson( QByteArray( bytes.data(), bytes.size() ) );
  if( !doc.isObject() )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  const QJsonObject obj = doc.object();
  static const QSet<QString> topKeys{ "schema", "capability_id", "contract_version", "implementation_version", "method",
                                      "k", "dimensions", "centers", "weights", "normalization", "features", "processed",
                                      "training", "diagnostics", "confidence_semantics", "distance_semantics",
                                      "label_semantics" };
  const bool hasVariances = obj.contains( QStringLiteral( "variances" ) );
  if( obj.size() != topKeys.size() + ( hasVariances ? 1 : 0 ) )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  for( auto it = obj.constBegin(); it != obj.constEnd(); ++it )
    if( !topKeys.contains( it.key() ) && it.key() != QLatin1String( "variances" ) )
      return fail( QStringLiteral( "cluster_model_invalid" ) );
  if( obj.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kModelSchema ) ||
      obj.value( QStringLiteral( "capability_id" ) ).toString() != QLatin1String( kCapabilityId ) )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  int contractVersion = 0;
  if( !detail::strictInt( obj.value( QStringLiteral( "contract_version" ) ), 1, std::numeric_limits<int>::max(), &contractVersion ) )
    return fail( QStringLiteral( "unsupported_version" ) );
  if( contractVersion != kContractVersion || obj.value( QStringLiteral( "implementation_version" ) ).toString() != QLatin1String( kImplementationVersion ) )
    return fail( QStringLiteral( "unsupported_version" ) );

  ClusterModel out;
  out.method = obj.value( QStringLiteral( "method" ) ).toString();
  if( out.method != QLatin1String( kMethodKMeans ) && out.method != QLatin1String( kMethodDiagGmm ) )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  if( !detail::strictInt( obj.value( QStringLiteral( "k" ) ), kMinK, kMaxK, &out.k ) ||
      !detail::strictInt( obj.value( QStringLiteral( "dimensions" ) ), kMinFeatures, kMaxFeatures, &out.dimensions ) )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  const size_t k = size_t( out.k ), d = size_t( out.dimensions );
  if( !parseDoubleMatrix( obj.value( QStringLiteral( "centers" ) ), k, d, &out.centers ) ||
      !parseDoubleArray( obj.value( QStringLiteral( "weights" ) ), k, &out.weights ) )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  if( out.isGmm() )
  {
    if( !parseDoubleMatrix( obj.value( QStringLiteral( "variances" ) ), k, d, &out.variances ) )
      return fail( QStringLiteral( "cluster_model_invalid" ) );
  }
  else if( obj.contains( QStringLiteral( "variances" ) ) )
    return fail( QStringLiteral( "cluster_model_invalid" ) );

  if( !obj.value( QStringLiteral( "normalization" ) ).isObject() )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  const QJsonObject norm = obj.value( QStringLiteral( "normalization" ) ).toObject();
  static const QSet<QString> normKeys{ "kind", "mean", "sd", "population_n", "constant_columns" };
  if( !exactKeys( norm, normKeys ) || norm.value( QStringLiteral( "kind" ) ).toString() != QLatin1String( kTransformKind ) ||
      !parseDoubleArray( norm.value( QStringLiteral( "mean" ) ), d, &out.mean ) ||
      !parseDoubleArray( norm.value( QStringLiteral( "sd" ) ), d, &out.sd ) ||
      !norm.value( QStringLiteral( "population_n" ) ).isDouble() ||
      !std::isfinite( norm.value( QStringLiteral( "population_n" ) ).toDouble() ) ||
      norm.value( QStringLiteral( "population_n" ) ).toDouble() != std::floor( norm.value( QStringLiteral( "population_n" ) ).toDouble() ) ||
      norm.value( QStringLiteral( "population_n" ) ).toDouble() < 1.0 ||
      norm.value( QStringLiteral( "population_n" ) ).toDouble() > double( kMaxWindowRows ) ||
      !norm.value( QStringLiteral( "constant_columns" ) ).isArray() || size_t( norm.value( QStringLiteral( "constant_columns" ) ).toArray().size() ) != d )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  out.populationN = qint64( norm.value( QStringLiteral( "population_n" ) ).toDouble() );
  for( const QJsonValue &c : norm.value( QStringLiteral( "constant_columns" ) ).toArray() )
  {
    if( !c.isBool() )
      return fail( QStringLiteral( "cluster_model_invalid" ) );
    out.constantColumns.push_back( c.toBool() );
  }

  if( !obj.value( QStringLiteral( "features" ) ).isArray() || size_t( obj.value( QStringLiteral( "features" ) ).toArray().size() ) != d ||
      !obj.value( QStringLiteral( "processed" ) ).isBool() )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  out.processed = obj.value( QStringLiteral( "processed" ) ).toBool();
  const QJsonArray features = obj.value( QStringLiteral( "features" ) ).toArray();
  for( size_t j = 0; j < d; ++j )
  {
    if( !features.at( int( j ) ).isObject() )
      return fail( QStringLiteral( "cluster_model_invalid" ) );
    const QJsonObject feature = features.at( int( j ) ).toObject();
    static const QSet<QString> featureKeys{ "slot", "curve_name", "unit" };
    ClusterModel::Feature entry;
    if( !exactKeys( feature, featureKeys ) ||
        !detail::strictInt( feature.value( QStringLiteral( "slot" ) ), 0, kMaxFeatures - 1, &entry.slot ) || entry.slot != int( j ) ||
        !feature.value( QStringLiteral( "curve_name" ) ).isString() || !feature.value( QStringLiteral( "unit" ) ).isString() )
      return fail( QStringLiteral( "cluster_model_invalid" ) );
    entry.curveName = feature.value( QStringLiteral( "curve_name" ) ).toString();
    entry.unit = feature.value( QStringLiteral( "unit" ) ).toString();
    out.features.push_back( entry );
  }

  if( !obj.value( QStringLiteral( "training" ) ).isObject() )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  const QJsonObject training = obj.value( QStringLiteral( "training" ) ).toObject();
  static const QSet<QString> trainingKeys{ "operation_id", "well_entity_id", "model_well_id", "rows_requested", "rows_valid",
                                           "sample_matrix_sha256", "mask_sha256", "k_requested", "seed", "max_iterations",
                                           "tolerance", "variance_floor" };
  if( !exactKeys( training, trainingKeys ) || !training.value( QStringLiteral( "operation_id" ) ).isString() ||
      !training.value( QStringLiteral( "well_entity_id" ) ).isString() || !training.value( QStringLiteral( "model_well_id" ) ).isString() ||
      !training.value( QStringLiteral( "k_requested" ) ).isString() || !training.value( QStringLiteral( "seed" ) ).isString() )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  out.trainingOperationId = training.value( QStringLiteral( "operation_id" ) ).toString();
  out.trainingWellEntityId = training.value( QStringLiteral( "well_entity_id" ) ).toString();
  out.trainingModelWellId = training.value( QStringLiteral( "model_well_id" ) ).toString();
  out.kRequested = training.value( QStringLiteral( "k_requested" ) ).toString();
  out.seed = training.value( QStringLiteral( "seed" ) ).toString();
  quint64 seedValue = 0;
  if( !isOpaqueId( out.trainingOperationId ) || !isDecimalId( out.trainingModelWellId, nullptr ) ||
      !isDecimalId( out.kRequested, nullptr ) || !detail::parseUint64Decimal( out.seed, &seedValue ) ||
      !detail::strictInt( training.value( QStringLiteral( "rows_requested" ) ), kMinWindowRows, kMaxWindowRows, &out.rowsRequested ) ||
      !detail::strictInt( training.value( QStringLiteral( "rows_valid" ) ), 1, kMaxWindowRows, &out.rowsValid ) ||
      !detail::strictInt( training.value( QStringLiteral( "max_iterations" ) ), kMinIterations, kMaxIterations, &out.maxIterations ) )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  out.sampleMatrixSha256 = training.value( QStringLiteral( "sample_matrix_sha256" ) ).toString();
  out.maskSha256 = training.value( QStringLiteral( "mask_sha256" ) ).toString();
  if( !training.value( QStringLiteral( "sample_matrix_sha256" ) ).isString() || !training.value( QStringLiteral( "mask_sha256" ) ).isString() ||
      training.value( QStringLiteral( "tolerance" ) ).toDouble( -1.0 ) != kKernelTolerance ||
      training.value( QStringLiteral( "variance_floor" ) ).toDouble( -1.0 ) != kVarianceFloor )
    return fail( QStringLiteral( "cluster_model_invalid" ) );

  if( !obj.value( QStringLiteral( "diagnostics" ) ).isObject() )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  const QJsonObject diagnostics = obj.value( QStringLiteral( "diagnostics" ) ).toObject();
  static const QSet<QString> diagKeys{ "iterations", "objective_history", "objective", "chunked_em", "likelihood_decreased", "convergence" };
  const bool hasBic = diagnostics.contains( QStringLiteral( "bic" ) );
  if( !( exactKeys( diagnostics, diagKeys ) || ( hasBic && diagnostics.size() == diagKeys.size() + 1 ) ) )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  if( !detail::strictInt( diagnostics.value( QStringLiteral( "iterations" ) ), 0, kMaxIterations, &out.iterations ) ||
      !parseDoubleArray( diagnostics.value( QStringLiteral( "objective_history" ) ), size_t( out.iterations + 1 ), &out.objectiveHistory ) ||
      diagnostics.value( QStringLiteral( "objective" ) ).toString() !=
          ( out.isGmm() ? QLatin1String( "observed_log_likelihood" ) : QLatin1String( "sse" ) ) ||
      !diagnostics.value( QStringLiteral( "chunked_em" ) ).isBool() || !diagnostics.value( QStringLiteral( "likelihood_decreased" ) ).isBool() ||
      diagnostics.value( QStringLiteral( "convergence" ) ).toString() != QLatin1String( "unknown" ) )
  {
    // GMM 似然回退时核弹回了最后一项：history 长度 = iterations；其余路径 = iterations + 1。
    out.objectiveHistory.clear();
    if( !out.isGmm() || !diagnostics.value( QStringLiteral( "likelihood_decreased" ) ).isBool() ||
        !diagnostics.value( QStringLiteral( "likelihood_decreased" ) ).toBool() ||
        !detail::strictInt( diagnostics.value( QStringLiteral( "iterations" ) ), 0, kMaxIterations, &out.iterations ) ||
        !parseDoubleArray( diagnostics.value( QStringLiteral( "objective_history" ) ), size_t( out.iterations ), &out.objectiveHistory ) )
      return fail( QStringLiteral( "cluster_model_invalid" ) );
    if( diagnostics.value( QStringLiteral( "objective" ) ).toString() != QLatin1String( "observed_log_likelihood" ) ||
        !diagnostics.value( QStringLiteral( "chunked_em" ) ).isBool() ||
        diagnostics.value( QStringLiteral( "convergence" ) ).toString() != QLatin1String( "unknown" ) )
      return fail( QStringLiteral( "cluster_model_invalid" ) );
  }
  out.chunkedEm = diagnostics.value( QStringLiteral( "chunked_em" ) ).toBool();
  out.likelihoodDecreased = diagnostics.value( QStringLiteral( "likelihood_decreased" ) ).toBool();
  if( hasBic )
  {
    if( !out.isGmm() || !detail::finiteNumber( diagnostics.value( QStringLiteral( "bic" ) ), &out.bic ) )
      return fail( QStringLiteral( "cluster_model_invalid" ) );
    out.hasBic = true;
  }
  else if( out.isGmm() )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  if( !out.isGmm() && ( out.chunkedEm || out.likelihoodDecreased ) )
    return fail( QStringLiteral( "cluster_model_invalid" ) );
  const QString confidence = obj.value( QStringLiteral( "confidence_semantics" ) ).toString();
  if( confidence != ( out.isGmm() ? QLatin1String( kConfidenceGmm ) : QLatin1String( kConfidenceKMeans ) ) ||
      obj.value( QStringLiteral( "distance_semantics" ) ).toString() != QLatin1String( "squared_euclidean_in_training_standardized_space" ) ||
      obj.value( QStringLiteral( "label_semantics" ) ).toString() != QLatin1String( "raw_0_based_center_index_no_geological_meaning" ) )
    return fail( QStringLiteral( "cluster_model_invalid" ) );

  const QString invalid = validateClusterModel( out );
  if( !invalid.isEmpty() )
    return fail( invalid );
  *model = std::move( out );
  if( code )
    code->clear();
  return true;
}

QString checkFeatureContract( const ClusterModel &model, const WellClusterPlan &plan )
{
  if( model.dimensions != plan.features.size() || model.processed != plan.processed )
    return QStringLiteral( "cluster_feature_contract_mismatch" );
  for( int j = 0; j < model.dimensions; ++j )
  {
    const FeaturePlan &feature = plan.features.at( j );
    if( feature.slot != j || model.features[size_t( j )].slot != j ||
        feature.curveName != model.features[size_t( j )].curveName || feature.unit != model.features[size_t( j )].unit )
      return QStringLiteral( "cluster_feature_contract_mismatch" );
  }
  // 认证模型自述的训练 FIT operation 必须等于宿主从日志解析出的 FIT 身份（不得用 APPLY 冒充 FIT）。
  if( plan.mode == QLatin1String( kModeApply ) && model.trainingOperationId != plan.sourceModel.fitOperationId )
    return QStringLiteral( "cluster_model_mismatch" );
  return {};
}

QString fitClusterModel( const WellClusterPlan &plan, const CompactMatrix &compact, const QString &operationId,
                         const BudgetCallbacks &budget, const std::function<bool()> &cancelled, ClusterPredictions *out )
{
  const auto fail = []( const QString &code ) { return code; };
  if( !out || plan.mode != QLatin1String( kModeFit ) || !plan.materialized || compact.matrix.dimensions != size_t( plan.features.size() ) ||
      !isOpaqueId( operationId ) )
    return fail( QStringLiteral( "cluster_invalid_plan" ) );
  const size_t n = compact.matrix.rows(), d = compact.matrix.dimensions;
  if( n < 1 || int( n ) != plan.validRows || !finiteAll( compact.matrix.values ) )
    return fail( QStringLiteral( "cluster_invalid_matrix" ) );
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  const ResourceEstimate est = estimateComputeResources( plan.rows, plan.validRows, int( d ), plan.fit.kRequested,
                                                         plan.fit.maxIterations, plan.fit.isGmm(), false );
  if( !est.ok )
    return fail( est.code );
  BudgetGuard guard( budget );
  if( !guard.reserve( est.computeMemoryBytes, kMaxComputeMemoryBytes ) )
    return fail( QStringLiteral( "budget_exceeded" ) );

  // 常量列按原始 compact 矩阵判定（列内 max == min），不靠 sd 是否恰为 1。
  std::vector<bool> constant( d, true );
  for( size_t j = 0; j < d; ++j )
    for( size_t i = 1; i < n && constant[j]; ++i )
      constant[j] = compact.matrix.values[i * d + j] == compact.matrix.values[j];

  // 训练变换：直接复用 FaciesClassificationService::standardizeMatrix 的全样本 Welford 总体口径
  //（常量列 sd=1）。其第二个归一化循环无取消检查，是一段真实有限工作段（O(n×d)）。
  cluster::Matrix matrix{ compact.matrix.dimensions, compact.matrix.values };
  std::vector<double> mean, sd;
  bool standardizeCancelled = false;
  if( !paleo::crossplot::FaciesClassificationService::standardizeMatrix( matrix, controlOf( cancelled ), mean, sd,
                                                                         &standardizeCancelled ) )
    return fail( standardizeCancelled ? QStringLiteral( "cancelled" ) : QStringLiteral( "cluster_transform_failed" ) );
  if( mean.size() != d || sd.size() != d || !finiteAll( mean ) || !finiteAll( sd ) || !finiteAll( matrix.values ) )
    return fail( QStringLiteral( "cluster_transform_failed" ) );
  for( size_t j = 0; j < d; ++j )
    if( !( sd[j] > 0.0 ) || ( constant[j] && sd[j] != 1.0 ) )
      return fail( QStringLiteral( "cluster_transform_failed" ) );
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  cluster::Options options;
  options.k = plan.fit.kRequested;
  options.maxIterations = plan.fit.maxIterations;
  options.seed = plan.fit.seed;
  options.tolerance = kKernelTolerance;
  options.varianceFloor = kVarianceFloor;
  // 永不传 0（无界责任度缓冲）：额度至少容纳一行 k 个 double；超出则由核走分块 EM。
  options.emChunkBudgetBytes = size_t( est.emBufferBytes > 0 ? est.emBufferBytes : qint64( plan.fit.kRequested ) * 8 );
  const cluster::Result result = plan.fit.isGmm() ? cluster::gmm( matrix, options, controlOf( cancelled ) )
                                                  : cluster::kmeans( matrix, options, controlOf( cancelled ) );
  if( !result.ok )
    return fail( result.cancelled ? QStringLiteral( "cancelled" ) : QStringLiteral( "cluster_fit_failed" ) );
  const size_t k = result.model.centers.rows();
  if( k < 1 || k > size_t( plan.fit.kRequested ) || result.model.centers.dimensions != d ||
      result.labels.size() != n || result.confidence.size() != n || result.squaredDistance.size() != n ||
      result.model.weights.size() != k || result.iterations < 0 || result.iterations > plan.fit.maxIterations ||
      !finiteAll( result.model.centers.values ) || !finiteAll( result.model.weights ) )
    return fail( QStringLiteral( "cluster_fit_invalid" ) );
  for( size_t i = 0; i < n; ++i )
  {
    const int label = result.labels[i];
    if( label < 0 || size_t( label ) >= k || !std::isfinite( result.confidence[i] ) || result.confidence[i] < 0.0 ||
        result.confidence[i] > 1.0 || !std::isfinite( result.squaredDistance[i] ) || result.squaredDistance[i] < 0.0 )
      return fail( QStringLiteral( "cluster_fit_invalid" ) );
  }
  if( plan.fit.isGmm() )
  {
    if( result.model.variances.size() != k * d || !std::isfinite( result.bic ) )
      return fail( QStringLiteral( "cluster_fit_invalid" ) );
    for( double v : result.model.variances )
      if( !( v >= kVarianceFloor ) )
        return fail( QStringLiteral( "cluster_fit_invalid" ) );
  }
  ClusterModel model;
  model.method = plan.fit.method;
  model.k = int( k );
  model.dimensions = int( d );
  model.centers = result.model.centers.values;
  model.variances = result.model.variances;
  model.weights = result.model.weights;
  model.mean = mean;
  model.sd = sd;
  model.constantColumns = constant;
  model.populationN = qint64( n );
  for( size_t j = 0; j < d; ++j )
  {
    ClusterModel::Feature feature;
    feature.slot = int( j );
    feature.curveName = plan.features[int( j )].curveName;
    feature.unit = plan.features[int( j )].unit;
    model.features.push_back( feature );
  }
  model.processed = plan.processed;
  model.trainingOperationId = operationId;
  model.trainingWellEntityId = plan.well.catalogEntityId;
  model.trainingModelWellId = QString::number( plan.well.modelWellId );
  model.rowsRequested = plan.rows;
  model.rowsValid = plan.validRows;
  model.sampleMatrixSha256 = plan.sampleMatrixSha256;
  model.maskSha256 = plan.maskSha256;
  model.kRequested = QString::number( plan.fit.kRequested );
  model.seed = detail::uint64Decimal( plan.fit.seed );
  model.maxIterations = plan.fit.maxIterations;
  model.iterations = result.iterations;
  model.objectiveHistory = result.objectiveHistory;
  model.bic = result.bic;
  model.hasBic = plan.fit.isGmm();
  model.chunkedEm = result.chunkedEm;
  model.likelihoodDecreased = result.likelihoodDecreased;
  const QString invalid = validateClusterModel( model );
  if( !invalid.isEmpty() )
    return fail( invalid );

  out->labels = std::move( result.labels );
  out->confidence = std::move( result.confidence );
  out->squaredDistance = std::move( result.squaredDistance );
  out->model = std::move( model );
  out->iterations = result.iterations;
  out->objectiveHistory = std::move( result.objectiveHistory );
  out->bic = result.bic;
  out->hasBic = plan.fit.isGmm();
  out->chunkedEm = result.chunkedEm;
  out->likelihoodDecreased = result.likelihoodDecreased;
  return {};
}

QString applyClusterModel( const ClusterModel &model, const WellClusterPlan &plan, const CompactMatrix &compact,
                           const BudgetCallbacks &budget, const std::function<bool()> &cancelled,
                           ClusterPredictions *out )
{
  const auto fail = []( const QString &code ) { return code; };
  if( !out || plan.mode != QLatin1String( kModeApply ) || !plan.materialized )
    return fail( QStringLiteral( "cluster_invalid_plan" ) );
  const QString invalid = validateClusterModel( model );
  if( !invalid.isEmpty() )
    return fail( invalid );
  const size_t n = compact.matrix.rows(), d = compact.matrix.dimensions;
  if( d != size_t( model.dimensions ) || n < 1 || int( n ) != plan.validRows || !finiteAll( compact.matrix.values ) )
    return fail( QStringLiteral( "cluster_invalid_matrix" ) );
  const QString contractErr = checkFeatureContract( model, plan );
  if( !contractErr.isEmpty() )
    return fail( contractErr );
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );

  const ResourceEstimate est = estimateComputeResources( plan.rows, plan.validRows, int( d ), model.k, 0, model.isGmm(), true );
  if( !est.ok )
    return fail( est.code );
  BudgetGuard guard( budget );
  if( !guard.reserve( est.computeMemoryBytes, kMaxComputeMemoryBytes ) )
    return fail( QStringLiteral( "budget_exceeded" ) );

  // APPLY 只用训练 mean/sd 做同一仿射变换（与 standardizeMatrix 第二循环同式）；
  // 禁止重估新井均值、重排序特征或调用 fit。新井在训练常量列上变化仍按已存 sd=1 计算。
  cluster::Matrix matrix;
  matrix.dimensions = d;
  matrix.values.assign( n * d, 0.0 );
  for( size_t i = 0; i < n; ++i )
  {
    if( ( i & 4095U ) == 0U && cancelled && cancelled() )
      return fail( QStringLiteral( "cancelled" ) );
    for( size_t j = 0; j < d; ++j )
      matrix.values[i * d + j] = ( compact.matrix.values[i * d + j] - model.mean[j] ) / model.sd[j];
  }
  if( !finiteAll( matrix.values ) )
    return fail( QStringLiteral( "cluster_transform_failed" ) );

  cluster::Model clusterModel;
  clusterModel.method = model.isGmm() ? cluster::Method::Gmm : cluster::Method::KMeans;
  clusterModel.centers.dimensions = d;
  clusterModel.centers.values = model.centers;
  clusterModel.variances = model.variances;
  clusterModel.weights = model.weights;
  const cluster::Result result = cluster::predict( matrix, clusterModel, controlOf( cancelled ) );
  if( !result.ok )
    return fail( result.cancelled ? QStringLiteral( "cancelled" ) : QStringLiteral( "cluster_predict_failed" ) );
  const size_t k = size_t( model.k );
  if( result.labels.size() != n || result.confidence.size() != n || result.squaredDistance.size() != n )
    return fail( QStringLiteral( "cluster_predict_invalid" ) );
  for( size_t i = 0; i < n; ++i )
  {
    const int label = result.labels[i];
    if( label < 0 || size_t( label ) >= k || !std::isfinite( result.confidence[i] ) || result.confidence[i] < 0.0 ||
        result.confidence[i] > 1.0 || !std::isfinite( result.squaredDistance[i] ) || result.squaredDistance[i] < 0.0 )
      return fail( QStringLiteral( "cluster_predict_invalid" ) );
  }
  out->labels = std::move( result.labels );
  out->confidence = std::move( result.confidence );
  out->squaredDistance = std::move( result.squaredDistance );
  out->model = model;
  out->iterations = model.iterations;
  out->objectiveHistory = model.objectiveHistory;
  out->bic = model.bic;
  out->hasBic = model.hasBic;
  out->chunkedEm = model.chunkedEm;
  out->likelihoodDecreased = model.likelihoodDecreased;
  return {};
}

} // namespace paleo::well_cluster
