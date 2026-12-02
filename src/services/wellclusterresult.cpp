// 层：数据
// services/wellclusterresult.cpp — 见 wellclusterresult.h。
#include "wellclusterresult.h"
#include "io/lasparser.h"
#include "io/laswriter.h"
#include "toolresultprotocol.h"
#include "wellcluster_internal.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace paleo::well_cluster
{
namespace
{

constexpr int kLasPrecision = 6;
const QString kNullTokenText = QStringLiteral( "-999.2500" );

bool regularFile( const QFileInfo &info )
{
  const bool junction = false
#ifdef Q_OS_WIN
      || info.isJunction()
#endif
      ;
  return info.isFile() && !info.isSymLink() && !junction;
}

bool writeAndVerify( const QString &path, const QByteArray &expectedBytes, QString *shaOut, qint64 *sizeOut )
{
  QSaveFile saver( path );
  if( !saver.open( QIODevice::WriteOnly ) || saver.write( expectedBytes ) != expectedBytes.size() || !saver.commit() )
    return false;
  const QFileInfo fi( path );
  if( !regularFile( fi ) || fi.size() != expectedBytes.size() )
    return false;
  QFile file( path );
  if( !file.open( QIODevice::ReadOnly ) )
    return false;
  const QByteArray readBack = file.read( expectedBytes.size() + 1 );
  if( readBack != expectedBytes )
    return false;
  *shaOut = QString::fromLatin1( QCryptographicHash::hash( readBack, QCryptographicHash::Sha256 ).toHex() );
  *sizeOut = readBack.size();
  return true;
}

void appendF64OrNan( QByteArray *bytes, double value )
{
  if( std::isfinite( value ) )
    detail::appendF64( bytes, value );
  else
    detail::appendU64( bytes, detail::canonicalNanBits() );
}

bool readU64Bits( QByteArrayView bytes, qsizetype *pos, quint64 *out )
{
  return detail::readU64( bytes, pos, out );
}

QString lasText( double value )
{
  return std::isfinite( value ) ? QString::number( value, 'f', kLasPrecision ) : kNullTokenText;
}

QJsonArray doubleArray( const std::vector<double> &values )
{
  QJsonArray out;
  for( double v : values )
    out.append( v );
  return out;
}

QJsonObject modelSemanticsJson( const ClusterModel &model )
{
  QJsonObject out{ { QStringLiteral( "method" ), model.method },
                   { QStringLiteral( "k_effective" ), model.k },
                   { QStringLiteral( "k_requested" ), model.kRequested },
                   { QStringLiteral( "dimensions" ), model.dimensions },
                   { QStringLiteral( "confidence_semantics" ),
                     model.isGmm() ? QString::fromLatin1( kConfidenceGmm ) : QString::fromLatin1( kConfidenceKMeans ) },
                   { QStringLiteral( "distance_semantics" ), QStringLiteral( "squared_euclidean_in_training_standardized_space" ) },
                   { QStringLiteral( "label_semantics" ), QStringLiteral( "raw_0_based_center_index_no_geological_meaning" ) },
                   { QStringLiteral( "iterations" ), model.iterations },
                   { QStringLiteral( "max_iterations" ), model.maxIterations },
                   { QStringLiteral( "seed" ), model.seed },
                   { QStringLiteral( "objective" ), model.isGmm() ? QStringLiteral( "observed_log_likelihood" ) : QStringLiteral( "sse" ) },
                   { QStringLiteral( "objective_history" ), doubleArray( model.objectiveHistory ) },
                   { QStringLiteral( "chunked_em" ), model.chunkedEm },
                   { QStringLiteral( "likelihood_decreased" ), model.likelihoodDecreased },
                   { QStringLiteral( "convergence" ), QStringLiteral( "unknown" ) },
                   { QStringLiteral( "transform" ),
                     QJsonObject{ { QStringLiteral( "kind" ), QString::fromLatin1( kTransformKind ) },
                                  { QStringLiteral( "mean" ), doubleArray( model.mean ) },
                                  { QStringLiteral( "sd" ), doubleArray( model.sd ) },
                                  { QStringLiteral( "population_n" ), double( model.populationN ) },
                                  { QStringLiteral( "constant_columns" ), [ &model ]() {
                                      QJsonArray out;
                                      for( bool c : model.constantColumns )
                                        out.append( c );
                                      return out;
                                    }() } } } };
  if( model.hasBic )
    out.insert( QStringLiteral( "bic" ), model.bic );
  return out;
}

QJsonArray featuresJson( const WellClusterPlan &plan, bool withRefs )
{
  QJsonArray out;
  for( const FeaturePlan &feature : plan.features )
  {
    QJsonObject entry{ { QStringLiteral( "slot" ), feature.slot },
                       { QStringLiteral( "curve_name" ), feature.curveName },
                       { QStringLiteral( "unit" ), feature.unit },
                       { QStringLiteral( "first_sample" ), feature.window.firstSample },
                       { QStringLiteral( "sample_count" ), feature.window.sampleCount },
                       { QStringLiteral( "missing_count" ), double( feature.missingCount ) },
                       { QStringLiteral( "non_finite_count" ), double( feature.nonFiniteCount ) },
                       { QStringLiteral( "null_count" ), double( feature.nullCount ) },
                       { QStringLiteral( "out_of_range_count" ), double( feature.outOfRangeCount ) },
                       { QStringLiteral( "edited_count" ), double( feature.editedCount ) } };
    if( withRefs )
      entry.insert( QStringLiteral( "input_ref" ), curveInputRefJson( feature.window.ref ) );
    out.append( entry );
  }
  return out;
}

QJsonObject buildQc( const WellClusterPlan &plan, const ClusterModel &model, const QString &operationId,
                     const QString &modelSha, qint64 modelBytes, const QString &labelsSha, qint64 labelsBytes,
                     const QString &rowsSha, qint64 rowsBytes, double maxMdQuant, double maxConfQuant, double maxDistQuant )
{
  QJsonObject well{ { QStringLiteral( "entity_id" ), plan.well.catalogEntityId },
                    { QStringLiteral( "model_well_id" ), QString::number( plan.well.modelWellId ) },
                    { QStringLiteral( "wellbore_scope" ), plan.wellboreScope },
                    { QStringLiteral( "md_reference" ), plan.mdReference },
                    { QStringLiteral( "processed" ), plan.processed } };
  if( !plan.wellboreKey.isEmpty() )
    well.insert( QStringLiteral( "wellbore_key" ), plan.wellboreKey );
  QJsonObject fitSource{ { QStringLiteral( "operation_id" ), model.trainingOperationId },
                         { QStringLiteral( "well_entity_id" ), model.trainingWellEntityId },
                         { QStringLiteral( "rows_requested" ), model.rowsRequested },
                         { QStringLiteral( "rows_valid" ), model.rowsValid },
                         { QStringLiteral( "sample_matrix_sha256" ), model.sampleMatrixSha256 },
                         { QStringLiteral( "mask_sha256" ), model.maskSha256 } };
  QJsonObject out{ { QStringLiteral( "schema" ), QString::fromLatin1( kQcSchema ) },
                   { QStringLiteral( "operation_id" ), operationId },
                   { QStringLiteral( "capability_id" ), QString::fromLatin1( kCapabilityId ) },
                   { QStringLiteral( "contract_version" ), kContractVersion },
                   { QStringLiteral( "implementation_version" ), QString::fromLatin1( kImplementationVersion ) },
                   { QStringLiteral( "mode" ), plan.mode },
                   { QStringLiteral( "well" ), well },
                   { QStringLiteral( "features" ), featuresJson( plan, true ) },
                   { QStringLiteral( "rows" ),
                     QJsonObject{ { QStringLiteral( "requested" ), plan.rows },
                                  { QStringLiteral( "valid" ), plan.validRows },
                                  { QStringLiteral( "excluded" ), plan.rows - plan.validRows },
                                  { QStringLiteral( "exclusion_policy" ), QStringLiteral( "any_feature_missing_or_non_finite_excludes_row" ) },
                                  { QStringLiteral( "gap_bridging" ), false } } },
                   { QStringLiteral( "axis" ),
                     QJsonObject{ { QStringLiteral( "unit" ), QString::fromLatin1( kCanonicalMdUnit ) },
                                  { QStringLiteral( "first_md_m" ), plan.firstMdM },
                                  { QStringLiteral( "last_md_m" ), plan.lastMdM } } },
                   { QStringLiteral( "model" ), modelSemanticsJson( model ) },
                   { QStringLiteral( "fit_source" ), fitSource },
                   { QStringLiteral( "sample_matrix_sha256" ), plan.sampleMatrixSha256 },
                   { QStringLiteral( "mask_sha256" ), plan.maskSha256 },
                   { QStringLiteral( "snapshot_sha256" ), plan.snapshotSha256 },
                   { QStringLiteral( "plan_digest" ), wellClusterPlanDigest( plan ) },
                   { QStringLiteral( "las" ),
                     QJsonObject{ { QStringLiteral( "value_precision" ), kLasPrecision },
                                  { QStringLiteral( "null_token" ), kNullTokenText },
                                  { QStringLiteral( "max_abs_quant_error_md_m" ), maxMdQuant },
                                  { QStringLiteral( "max_abs_quant_error_confidence" ), maxConfQuant },
                                  { QStringLiteral( "max_abs_quant_error_dist2" ), maxDistQuant },
                                  { QStringLiteral( "equivalent_to_rows_bin" ), false } } },
                   { QStringLiteral( "ports" ),
                     QJsonArray{ QJsonObject{ { QStringLiteral( "port_id" ), QString::fromLatin1( kModelPort ) },
                                              { QStringLiteral( "byte_size" ), QString::number( modelBytes ) },
                                              { QStringLiteral( "sha256" ), modelSha } },
                                 QJsonObject{ { QStringLiteral( "port_id" ), QString::fromLatin1( kLabelsPort ) },
                                              { QStringLiteral( "byte_size" ), QString::number( labelsBytes ) },
                                              { QStringLiteral( "sha256" ), labelsSha } },
                                 QJsonObject{ { QStringLiteral( "port_id" ), QString::fromLatin1( kRowsPort ) },
                                              { QStringLiteral( "byte_size" ), QString::number( rowsBytes ) },
                                              { QStringLiteral( "sha256" ), rowsSha } } } } };
  if( plan.mode == QLatin1String( kModeApply ) )
  {
    out.insert( QStringLiteral( "apply_source" ),
                QJsonObject{ { QStringLiteral( "fit_operation_id" ), plan.sourceModel.fitOperationId },
                             { QStringLiteral( "record_operation_id" ), plan.sourceModel.recordOperationId },
                             { QStringLiteral( "model_sha256" ), plan.sourceModel.sha256 },
                             { QStringLiteral( "published_model_version_id" ), plan.sourceModel.publishedModelVersionId } } );
  }
  return out;
}

bool portMatches( const QJsonObject &port, const QString &id, const ManifestPortDigest &digest )
{
  bool sizeOk = false;
  const qint64 size = port.value( QStringLiteral( "byte_size" ) ).toString().toLongLong( &sizeOk );
  return port.value( QStringLiteral( "port_id" ) ).toString() == id && sizeOk && size == digest.byteSize &&
         port.value( QStringLiteral( "sha256" ) ).toString() == digest.sha256;
}

int effectiveEnvelope( int maxEnvelopeBytes )
{
  return maxEnvelopeBytes > 0 ? qMin( maxEnvelopeBytes, paleo::chat::kResultHardBytes ) : paleo::chat::kResultHardBytes;
}

QJsonObject pageHeader( const QString &operationId, const QString &computedBy, const QJsonObject &operationJson )
{
  return { { QStringLiteral( "operation_id" ), operationId },
           { QStringLiteral( "computed_by_operation_id" ), computedBy },
           { QStringLiteral( "operation" ), operationJson } };
}

} // namespace

QString computeWellClusterOutputs( const WellClusterPlan &plan, const FrozenClusterSnapshot &snapshot,
                                   const QString &privateDir, const QString &operationId, const BudgetCallbacks &budget,
                                   const std::function<bool()> &cancelled, ClusterComputeResult *out )
{
  const auto fail = []( const QString &code ) { return code; };
  if( !out || !plan.materialized || operationId.isEmpty() || privateDir.isEmpty() )
    return fail( QStringLiteral( "cluster_invalid_plan" ) );
  if( cancelled && cancelled() )
    return fail( QStringLiteral( "cancelled" ) );
  const bool apply = plan.mode == QLatin1String( kModeApply );
  if( snapshot.rows() != plan.rows || snapshot.features() != plan.features.size() )
    return fail( QStringLiteral( "cluster_snapshot_mismatch" ) );

  // FIT：按冻结输入得到训练变换并拟合；APPLY：解码认证模型、同一仿射变换、cluster::predict。
  ClusterPredictions predictions;
  QByteArray modelBytes;
  if( apply )
  {
    ClusterModel model;
    QString code;
    if( !decodeClusterModel( snapshot.modelBytes, &model, &code ) )
      return fail( code.isEmpty() ? QStringLiteral( "cluster_model_invalid" ) : code );
    const QString contractErr = checkFeatureContract( model, plan );
    if( !contractErr.isEmpty() )
      return fail( contractErr );
    const CompactMatrix compact = compactValidRows( snapshot );
    code = applyClusterModel( model, plan, compact, budget, cancelled, &predictions );
    if( !code.isEmpty() )
      return fail( code );
    modelBytes = snapshot.modelBytes; // 与原 FIT MODEL 逐字节一致
  }
  else
  {
    const CompactMatrix compact = compactValidRows( snapshot );
    const QString code = fitClusterModel( plan, compact, operationId, budget, cancelled, &predictions );
    if( !code.isEmpty() )
      return fail( code );
    QString encodeCode;
    modelBytes = encodeClusterModel( predictions.model, &encodeCode );
    if( modelBytes.isEmpty() )
      return fail( encodeCode.isEmpty() ? QStringLiteral( "cluster_model_invalid" ) : encodeCode );
  }

  // 回填到 N 个原始请求行：无效行 cluster=-1、canonical NaN、validity=0；MD 保留有限真实值。
  const int n = plan.rows;
  const size_t validCount = predictions.labels.size();
  if( int( validCount ) != plan.validRows )
    return fail( QStringLiteral( "cluster_predict_invalid" ) );
  std::vector<int> labels( size_t( n ), -1 );
  std::vector<double> confidence( size_t( n ), std::numeric_limits<double>::quiet_NaN() );
  std::vector<double> distance( size_t( n ), std::numeric_limits<double>::quiet_NaN() );
  const CompactMatrix compact = compactValidRows( snapshot );
  for( size_t c = 0; c < validCount; ++c )
  {
    const size_t row = size_t( compact.sourceRow[c] );
    if( !snapshot.valid[row] )
      return fail( QStringLiteral( "cluster_snapshot_mismatch" ) );
    labels[row] = predictions.labels[c];
    confidence[row] = predictions.confidence[c];
    distance[row] = predictions.squaredDistance[c];
  }

  QByteArray rowsBytes;
  rowsBytes.reserve( qsizetype( n ) * kRowRecordBytes );
  for( int i = 0; i < n; ++i )
  {
    if( ( i & 4095U ) == 0U && cancelled && cancelled() )
      return fail( QStringLiteral( "cancelled" ) );
    const size_t r = size_t( i );
    if( !std::isfinite( snapshot.mdM[r] ) )
      return fail( QStringLiteral( "cluster_axis_invalid" ) );
    detail::appendU64( &rowsBytes, quint64( i ) );
    detail::appendF64( &rowsBytes, snapshot.mdM[r] );
    detail::appendI32( &rowsBytes, qint32( labels[r] ) );
    appendF64OrNan( &rowsBytes, confidence[r] );
    appendF64OrNan( &rowsBytes, distance[r] );
    detail::appendU32( &rowsBytes, snapshot.valid[r] ? 1U : 0U );
  }
  if( rowsBytes.size() != qsizetype( n ) * kRowRecordBytes || rowsBytes.size() > kMaxRowsPortBytes )
    return fail( QStringLiteral( "cluster_output_invalid" ) );
  // 显式按 LE 字节流解码复核每行记录。
  for( int i = 0; i < n; ++i )
  {
    QJsonObject row;
    const QString code = decodeRowRecord( rowsBytes, i, &row );
    if( !code.isEmpty() )
      return fail( code );
  }

  // LABELS.las：LasWriter 固定 6 位小数；MD 舍入折叠或与 NULL token 冲突即拒绝。
  double maxMdQuant = 0.0, maxConfQuant = 0.0, maxDistQuant = 0.0;
  double previousRoundedMd = std::numeric_limits<double>::quiet_NaN();
  QList<LasCurve> lasCurves( 5 );
  lasCurves[0].name = QStringLiteral( "DEPT" );
  lasCurves[0].unit = QStringLiteral( "M" );
  lasCurves[0].descr = QStringLiteral("measured depth" );
  lasCurves[1].name = QStringLiteral( "CLUSTER" );
  lasCurves[1].unit = QStringLiteral( "INDEX" );
  lasCurves[1].descr = QStringLiteral("raw 0-based cluster index, no geological meaning" );
  lasCurves[2].name = QStringLiteral( "CONFIDENCE" );
  lasCurves[2].unit = QStringLiteral( "FRACTION" );
  lasCurves[2].descr = QString::fromLatin1( predictions.model.isGmm() ? "maximum posterior" : "relative squared distance margin" );
  lasCurves[3].name = QStringLiteral( "DIST2" );
  lasCurves[3].unit = QStringLiteral( "SD2" );
  lasCurves[3].descr = QStringLiteral("squared distance in training standardized space" );
  lasCurves[4].name = QStringLiteral( "VALID" );
  lasCurves[4].unit = QStringLiteral( "FLAG" );
  lasCurves[4].descr = QStringLiteral("1 = all features finite and non-missing" );
  for( int i = 0; i < n; ++i )
  {
    const size_t r = size_t( i );
    const double roundedMd = lasText( snapshot.mdM[r] ).toDouble();
    if( lasText( snapshot.mdM[r] ) == kNullTokenText || !std::isfinite( roundedMd ) )
      return fail( QStringLiteral( "cluster_las_null_conflict" ) );
    if( i > 0 && !( roundedMd > previousRoundedMd ) )
      return fail( QStringLiteral( "cluster_las_md_folded" ) );
    previousRoundedMd = roundedMd;
    maxMdQuant = std::max( maxMdQuant, std::abs( roundedMd - snapshot.mdM[r] ) );
    const bool valid = snapshot.valid[r] != 0;
    if( valid )
    {
      maxConfQuant = std::max( maxConfQuant, std::abs( lasText( confidence[r] ).toDouble() - confidence[r] ) );
      maxDistQuant = std::max( maxDistQuant, std::abs( lasText( distance[r] ).toDouble() - distance[r] ) );
    }
    lasCurves[0].values.append( snapshot.mdM[r] );
    lasCurves[1].values.append( valid ? double( labels[r] ) : std::numeric_limits<double>::quiet_NaN() );
    lasCurves[2].values.append( valid ? confidence[r] : std::numeric_limits<double>::quiet_NaN() );
    lasCurves[3].values.append( valid ? distance[r] : std::numeric_limits<double>::quiet_NaN() );
    lasCurves[4].values.append( valid ? 1.0 : 0.0 );
  }

  const QDir dir( privateDir );
  if( !dir.exists() && !QDir().mkpath( privateDir ) )
    return fail( QStringLiteral( "cluster_output_write_failed" ) );
  const QString modelPath = dir.filePath( QStringLiteral( "model.json" ) );
  const QString labelsPath = dir.filePath( QStringLiteral( "labels.las" ) );
  const QString rowsPath = dir.filePath( QStringLiteral( "rows.bin" ) );
  const QString qcPath = dir.filePath( QStringLiteral( "qc.json" ) );

  if( modelBytes.isEmpty() || modelBytes.size() > kMaxModelBytes )
    return fail( QStringLiteral( "cluster_model_budget_exceeded" ) );
  ClusterComputeResult res;
  if( !writeAndVerify( modelPath, modelBytes, &res.modelSha256, &res.modelBytes ) )
    return fail( QStringLiteral( "cluster_output_write_failed" ) );
  if( !writeAndVerify( rowsPath, rowsBytes, &res.rowsSha256, &res.rowsBytes ) )
    return fail( QStringLiteral( "cluster_output_write_failed" ) );

  LasWriteOptions lasOptions;
  lasOptions.wellName = plan.well.catalogEntityId;
  lasOptions.valuePrecision = kLasPrecision;
  QString lasError;
  if( !LasWriter::writeLasFile( labelsPath, lasCurves, lasOptions, &lasError ) )
    return fail( QStringLiteral( "cluster_output_write_failed" ) );
  // 读回验证：行数、DEPT 舍入值、VALID 标志、有效行数值与无效行 NULL 均与写前一致。
  {
    QStringList names;
    QList<LasCurve> parsed;
    if( !LasParser::parse( labelsPath, names, parsed, &lasError ) || parsed.size() != 5 || names.size() != 5 ||
        names != ( QStringList{ QStringLiteral( "DEPT" ), QStringLiteral( "CLUSTER" ), QStringLiteral( "CONFIDENCE" ),
                                 QStringLiteral( "DIST2" ), QStringLiteral( "VALID" ) } ) )
      return fail( QStringLiteral( "cluster_las_readback_mismatch" ) );
    for( const LasCurve &curve : parsed )
      if( curve.values.size() != n )
        return fail( QStringLiteral( "cluster_las_readback_mismatch" ) );
    for( int i = 0; i < n; ++i )
    {
      const size_t r = size_t( i );
      const bool valid = snapshot.valid[r] != 0;
      if( parsed.at( 0 ).values.at( i ) != lasText( snapshot.mdM[r] ).toDouble() ||
          parsed.at( 4 ).values.at( i ) != ( valid ? 1.0 : 0.0 ) )
        return fail( QStringLiteral( "cluster_las_readback_mismatch" ) );
      if( valid )
      {
        if( parsed.at( 1 ).values.at( i ) != double( labels[r] ) ||
            parsed.at( 2 ).values.at( i ) != lasText( confidence[r] ).toDouble() ||
            parsed.at( 3 ).values.at( i ) != lasText( distance[r] ).toDouble() )
          return fail( QStringLiteral( "cluster_las_readback_mismatch" ) );
      }
      else if( std::isfinite( parsed.at( 1 ).values.at( i ) ) || std::isfinite( parsed.at( 2 ).values.at( i ) ) ||
               std::isfinite( parsed.at( 3 ).values.at( i ) ) )
        return fail( QStringLiteral( "cluster_las_readback_mismatch" ) );
    }
  }
  {
    QFile labelsFile( labelsPath );
    const QFileInfo info( labelsPath );
    if( !regularFile( info ) || info.size() > kMaxLasTextBytes || !labelsFile.open( QIODevice::ReadOnly ) )
      return fail( QStringLiteral( "cluster_output_invalid" ) );
    const QByteArray labelsBytes = labelsFile.readAll();
    res.labelsBytes = labelsBytes.size();
    res.labelsSha256 = QString::fromLatin1( QCryptographicHash::hash( labelsBytes, QCryptographicHash::Sha256 ).toHex() );
  }

  const QJsonObject qcObj =
      buildQc( plan, predictions.model, operationId, res.modelSha256, res.modelBytes, res.labelsSha256, res.labelsBytes,
               res.rowsSha256, res.rowsBytes, maxMdQuant, maxConfQuant, maxDistQuant );
  const QByteArray qcBytes = QJsonDocument( qcObj ).toJson( QJsonDocument::Compact );
  if( qcBytes.isEmpty() || qcBytes.size() > kMaxQcJsonBytes )
    return fail( QStringLiteral( "cluster_qc_budget_exceeded" ) );
  if( !writeAndVerify( qcPath, qcBytes, &res.qcSha256, &res.qcBytes ) )
    return fail( QStringLiteral( "cluster_output_write_failed" ) );

  res.modelPath = modelPath;
  res.labelsPath = labelsPath;
  res.rowsPath = rowsPath;
  res.qcPath = qcPath;

  const ManifestPortDigest modelDigest{ res.modelBytes, res.modelSha256 };
  const QString fitOperationId = apply ? plan.sourceModel.fitOperationId : operationId;
  QVariantMap summary{
      { QStringLiteral( "mode" ), plan.mode },
      { QStringLiteral( "method" ), predictions.model.method },
      { QStringLiteral( "k_requested" ), predictions.model.kRequested },
      { QStringLiteral( "k_effective" ), predictions.model.k },
      { QStringLiteral( "dimensions" ), predictions.model.dimensions },
      { QStringLiteral( "rows" ), plan.rows },
      { QStringLiteral( "valid_rows" ), plan.validRows },
      { QStringLiteral( "excluded_rows" ), plan.rows - plan.validRows },
      { QStringLiteral( "iterations" ), predictions.model.iterations },
      { QStringLiteral( "convergence" ), QStringLiteral( "unknown" ) },
      { QStringLiteral( "likelihood_decreased" ), predictions.model.likelihoodDecreased },
      { QStringLiteral( "chunked_em" ), predictions.model.chunkedEm },
      { QStringLiteral( "confidence_semantics" ),
        predictions.model.isGmm() ? QString::fromLatin1( kConfidenceGmm ) : QString::fromLatin1( kConfidenceKMeans ) },
      { QStringLiteral( "label_semantics" ), QStringLiteral( "raw_0_based_center_index_no_geological_meaning" ) },
      { QStringLiteral( "well_entity_id" ), plan.well.catalogEntityId },
      { QStringLiteral( "model_well_id" ), QString::number( plan.well.modelWellId ) },
      { QStringLiteral( "md_reference" ), plan.mdReference },
      { QStringLiteral( "processed" ), plan.processed },
      { QStringLiteral( "model_ref" ), modelRefFromManifest( fitOperationId, modelDigest ) },
      { QStringLiteral( "ports" ),
        QJsonObject{ { QString::fromLatin1( kModelPort ), QJsonObject{ { QStringLiteral( "sha256" ), res.modelSha256 },
                                                                   { QStringLiteral( "byte_size" ), QString::number( res.modelBytes ) } } },
                     { QString::fromLatin1( kLabelsPort ), QJsonObject{ { QStringLiteral( "sha256" ), res.labelsSha256 },
                                                                      { QStringLiteral( "byte_size" ), QString::number( res.labelsBytes ) } } },
                     { QString::fromLatin1( kRowsPort ), QJsonObject{ { QStringLiteral( "sha256" ), res.rowsSha256 },
                                                                    { QStringLiteral( "byte_size" ), QString::number( res.rowsBytes ) } } },
                     { QString::fromLatin1( kQcPort ), QJsonObject{ { QStringLiteral( "sha256" ), res.qcSha256 },
                                                                  { QStringLiteral( "byte_size" ), QString::number( res.qcBytes ) } } } } } };
  if( apply )
  {
    summary.insert( QStringLiteral( "source_fit_operation_id" ), plan.sourceModel.fitOperationId );
    summary.insert( QStringLiteral( "training_rows_valid" ), predictions.model.rowsValid );
  }
  QJsonArray summaryFeatures;
  for( const FeaturePlan &feature : plan.features )
    summaryFeatures.append( QJsonObject{ { QStringLiteral( "slot" ), feature.slot },
                                         { QStringLiteral( "curve_name" ), feature.curveName },
                                         { QStringLiteral( "unit" ), feature.unit } } );
  summary.insert( QStringLiteral( "features" ), summaryFeatures );
  res.summary = std::move( summary );
  *out = std::move( res );
  return {};
}

QJsonObject modelRefFromManifest( const QString &fitOperationId, const ManifestPortDigest &model )
{
  return { { QStringLiteral( "contract_version" ), kContractVersion },
           { QStringLiteral( "implementation_version" ), QString::fromLatin1( kImplementationVersion ) },
           { QStringLiteral( "operation_id" ), fitOperationId },
           { QStringLiteral( "port_id" ), QString::fromLatin1( kModelPort ) },
           { QStringLiteral( "sha256" ), model.sha256 },
           { QStringLiteral( "byte_size" ), QString::number( model.byteSize ) } };
}

QVariantMap wellClusterPortExtra( const WellClusterPlan &plan, const ClusterComputeResult &result, const QString &portId )
{
  QVariantMap extra{ { QStringLiteral( "kind" ), QStringLiteral( "agent_result_well_cluster" ) },
                     { QStringLiteral( "capability_id" ), QString::fromLatin1( kCapabilityId ) },
                     { QStringLiteral( "contract_version" ), kContractVersion },
                     { QStringLiteral( "port_id" ), portId },
                     { QStringLiteral( "mode" ), plan.mode },
                     { QStringLiteral( "well_entity_id" ), plan.well.catalogEntityId },
                     { QStringLiteral( "model_well_id" ), QString::number( plan.well.modelWellId ) },
                     { QStringLiteral( "wellbore_scope" ), plan.wellboreScope },
                     { QStringLiteral( "md_reference" ), plan.mdReference },
                     { QStringLiteral( "processed" ), plan.processed },
                     { QStringLiteral( "rows" ), plan.rows },
                     { QStringLiteral( "valid_rows" ), plan.validRows },
                     { QStringLiteral( "model_sha256" ), result.modelSha256 },
                     { QStringLiteral( "confidence_semantics" ), result.summary.value( QStringLiteral( "confidence_semantics" ) ) } };
  if( !plan.wellboreKey.isEmpty() )
    extra.insert( QStringLiteral( "wellbore_key" ), plan.wellboreKey );
  if( plan.mode == QLatin1String( kModeApply ) )
  {
    extra.insert( QStringLiteral( "source_fit_operation_id" ), plan.sourceModel.fitOperationId );
    extra.insert( QStringLiteral( "source_fit_model_sha256" ), plan.sourceModel.sha256 );
  }
  return extra;
}

QString parseWellClusterQc( const QByteArray &qcBytes, const QString &expectedOperationId, const QString &expectedComputedBy,
                            const WellClusterPlan &plan, const ManifestPortDigest &model, const ManifestPortDigest &labels,
                            const ManifestPortDigest &rows, ParsedWellClusterQc *out )
{
  const auto invalid = []() { return QStringLiteral( "cluster_result_invalid" ); };
  if( qcBytes.isEmpty() || qcBytes.size() > kMaxQcJsonBytes )
    return invalid();
  const QJsonDocument doc = QJsonDocument::fromJson( qcBytes );
  if( !doc.isObject() )
    return invalid();
  const QJsonObject qc = doc.object();
  if( qc.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kQcSchema ) ||
      qc.value( QStringLiteral( "capability_id" ) ).toString() != QLatin1String( kCapabilityId ) ||
      qc.value( QStringLiteral( "contract_version" ) ).toInt( -1 ) != kContractVersion ||
      qc.value( QStringLiteral( "implementation_version" ) ).toString() != QLatin1String( kImplementationVersion ) )
    return invalid();
  const QString qcOp = qc.value( QStringLiteral( "operation_id" ) ).toString();
  const QString expectedBy = expectedComputedBy.isEmpty() ? expectedOperationId : expectedComputedBy;
  if( qcOp != expectedBy || qc.value( QStringLiteral( "mode" ) ).toString() != plan.mode )
    return invalid();
  const QJsonObject rowsJson = qc.value( QStringLiteral( "rows" ) ).toObject();
  const int requested = rowsJson.value( QStringLiteral( "requested" ) ).toInt( -1 );
  const int valid = rowsJson.value( QStringLiteral( "valid" ) ).toInt( -1 );
  if( requested != plan.rows || valid != plan.validRows || rows.byteSize != qint64( requested ) * kRowRecordBytes )
    return invalid();
  if( qc.value( QStringLiteral( "sample_matrix_sha256" ) ).toString() != plan.sampleMatrixSha256 ||
      qc.value( QStringLiteral( "mask_sha256" ) ).toString() != plan.maskSha256 ||
      qc.value( QStringLiteral( "plan_digest" ) ).toString() != wellClusterPlanDigest( plan ) )
    return invalid();

  const QJsonArray ports = qc.value( QStringLiteral( "ports" ) ).toArray();
  if( ports.size() != 3 )
    return invalid();
  bool seenModel = false, seenLabels = false, seenRows = false;
  for( const QJsonValue &val : ports )
  {
    const QJsonObject port = val.toObject();
    const QString id = port.value( QStringLiteral( "port_id" ) ).toString();
    if( id == QLatin1String( kModelPort ) )
      seenModel = portMatches( port, id, model );
    else if( id == QLatin1String( kLabelsPort ) )
      seenLabels = portMatches( port, id, labels );
    else if( id == QLatin1String( kRowsPort ) )
      seenRows = portMatches( port, id, rows );
    else
      return invalid();
  }
  if( !seenModel || !seenLabels || !seenRows )
    return invalid();

  ParsedWellClusterQc parsed;
  parsed.operationId = expectedOperationId;
  parsed.computedByOperationId = qcOp;
  parsed.mode = plan.mode;
  parsed.wellJson = qc.value( QStringLiteral( "well" ) ).toObject();
  parsed.featuresJson = qc.value( QStringLiteral( "features" ) ).toArray();
  parsed.rowsJson = rowsJson;
  parsed.axisJson = qc.value( QStringLiteral( "axis" ) ).toObject();
  parsed.modelJson = qc.value( QStringLiteral( "model" ) ).toObject();
  parsed.fitSourceJson = qc.value( QStringLiteral( "fit_source" ) ).toObject();
  parsed.applySourceJson = qc.value( QStringLiteral( "apply_source" ) ).toObject();
  parsed.lasJson = qc.value( QStringLiteral( "las" ) ).toObject();
  parsed.sampleMatrixSha256 = plan.sampleMatrixSha256;
  parsed.maskSha256 = plan.maskSha256;
  parsed.model = model;
  parsed.labels = labels;
  parsed.rows = rows;
  parsed.validRows = valid;
  parsed.rowsRequested = requested;
  *out = std::move( parsed );
  return {};
}

QString decodeRowRecord( QByteArrayView bytes, int index, QJsonObject *row, int expectedRow )
{
  const auto invalid = []() { return QStringLiteral( "cluster_result_invalid" ); };
  const int rowNumber = expectedRow >= 0 ? expectedRow : index;
  qsizetype pos = qsizetype( index ) * kRowRecordBytes;
  if( index < 0 || pos + kRowRecordBytes > bytes.size() )
    return invalid();
  quint64 rowIndex = 0, confBits = 0, distBits = 0;
  double md = 0.0;
  qint32 cluster = 0;
  quint32 validity = 0;
  if( !detail::readU64( bytes, &pos, &rowIndex ) || !detail::readF64Bits( bytes, &pos, &md ) ||
      !detail::readI32( bytes, &pos, &cluster ) || !readU64Bits( bytes, &pos, &confBits ) ||
      !readU64Bits( bytes, &pos, &distBits ) || !detail::readU32( bytes, &pos, &validity ) )
    return invalid();
  if( rowIndex != quint64( rowNumber ) || !std::isfinite( md ) || validity > 1U )
    return invalid();
  double confidence = 0.0, distance = 0.0;
  std::memcpy( &confidence, &confBits, sizeof( confidence ) );
  std::memcpy( &distance, &distBits, sizeof( distance ) );
  const bool valid = validity == 1U;
  if( valid )
  {
    if( cluster < 0 || cluster >= kMaxK || !std::isfinite( confidence ) || confidence < 0.0 || confidence > 1.0 ||
        !std::isfinite( distance ) || distance < 0.0 )
      return invalid();
  }
  else if( cluster != -1 || confBits != detail::canonicalNanBits() || distBits != detail::canonicalNanBits() )
    return invalid();
  if( row )
  {
    *row = { { QStringLiteral( "row" ), rowNumber }, { QStringLiteral( "md_m" ), md }, { QStringLiteral( "cluster" ), int( cluster ) },
             { QStringLiteral( "confidence" ), valid ? QJsonValue( confidence ) : QJsonValue( QJsonValue::Null ) },
             { QStringLiteral( "dist2" ), valid ? QJsonValue( distance ) : QJsonValue( QJsonValue::Null ) },
             { QStringLiteral( "valid" ), valid } };
  }
  return {};
}

QString encodeWellClusterCursor( const WellClusterReadCursor &state )
{
  const QJsonObject obj{ { QStringLiteral( "schema" ), QString::fromLatin1( kReadCursorSchema ) },
                         { QStringLiteral( "op" ), state.operationId },
                         { QStringLiteral( "scope" ), state.scopeHash },
                         { QStringLiteral( "artifact" ), state.artifactSha256 },
                         { QStringLiteral( "view" ), state.view },
                         { QStringLiteral( "next" ), state.nextIndex },
                         { QStringLiteral( "count" ), state.count } };
  return QString::fromLatin1( QJsonDocument( obj ).toJson( QJsonDocument::Compact ).toBase64( QByteArray::Base64UrlEncoding ) );
}

bool decodeWellClusterCursor( const QString &cursor, const QString &expectedOperationId, const QString &expectedScopeHash,
                              const QString &expectedArtifactSha, const QString &expectedView, WellClusterReadCursor *out,
                              QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return false;
  };
  const QByteArray decoded = QByteArray::fromBase64( cursor.toLatin1(), QByteArray::Base64UrlEncoding );
  const QJsonDocument doc = QJsonDocument::fromJson( decoded );
  if( !doc.isObject() )
    return fail( QStringLiteral( "invalid_cursor" ) );
  const QJsonObject obj = doc.object();
  if( obj.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kReadCursorSchema ) )
    return fail( QStringLiteral( "invalid_cursor" ) );
  if( obj.value( QStringLiteral( "op" ) ).toString() != expectedOperationId ||
      obj.value( QStringLiteral( "scope" ) ).toString() != expectedScopeHash )
    return fail( QStringLiteral( "cursor_scope_mismatch" ) );
  if( obj.value( QStringLiteral( "view" ) ).toString() != expectedView )
    return fail( QStringLiteral( "cursor_view_mismatch" ) );
  if( obj.value( QStringLiteral( "artifact" ) ).toString() != expectedArtifactSha )
    return fail( QStringLiteral( "result_changed" ) );
  const int next = obj.value( QStringLiteral( "next" ) ).toInt( -1 );
  const int count = obj.value( QStringLiteral( "count" ) ).toInt( -1 );
  if( next < 0 || next > kMaxWindowRows || count < 1 || count > kMaxReadRows )
    return fail( QStringLiteral( "invalid_cursor" ) );
  out->operationId = expectedOperationId;
  out->scopeHash = expectedScopeHash;
  out->artifactSha256 = expectedArtifactSha;
  out->view = expectedView;
  out->nextIndex = next;
  out->count = count;
  return true;
}

QJsonObject buildWellClusterSummaryPage( const ParsedWellClusterQc &qc, const QString &operationId, const QString &computedBy,
                                         const QJsonObject &operationJson, const QJsonObject &modelRef, int maxEnvelopeBytes,
                                         QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return QJsonObject{};
  };
  const int envelope = effectiveEnvelope( maxEnvelopeBytes );
  if( envelope < paleo::chat::kMinimumEnvelopeBytes )
    return fail( QStringLiteral( "page_budget_too_small" ) );
  QJsonArray featuresCompact;
  for( const QJsonValue &v : qc.featuresJson )
  {
    const QJsonObject f = v.toObject();
    featuresCompact.append( QJsonObject{ { QStringLiteral( "slot" ), f.value( QStringLiteral( "slot" ) ) },
                                         { QStringLiteral( "curve_name" ), f.value( QStringLiteral( "curve_name" ) ) },
                                         { QStringLiteral( "unit" ), f.value( QStringLiteral( "unit" ) ) } } );
  }
  QJsonObject modelCompact{ { QStringLiteral( "method" ), qc.modelJson.value( QStringLiteral( "method" ) ) },
                            { QStringLiteral( "k_effective" ), qc.modelJson.value( QStringLiteral( "k_effective" ) ) },
                            { QStringLiteral( "dimensions" ), qc.modelJson.value( QStringLiteral( "dimensions" ) ) },
                            { QStringLiteral( "confidence_semantics" ), qc.modelJson.value( QStringLiteral( "confidence_semantics" ) ) },
                            { QStringLiteral( "iterations" ), qc.modelJson.value( QStringLiteral( "iterations" ) ) },
                            { QStringLiteral( "convergence" ), qc.modelJson.value( QStringLiteral( "convergence" ) ) },
                            { QStringLiteral( "transform" ), qc.modelJson.value( QStringLiteral( "transform" ) ) } };
  const auto makePayload = [&]( bool compact ) {
    QJsonObject obj{ { QStringLiteral( "ok" ), true },
                     { QStringLiteral( "code" ), QStringLiteral( "ok" ) },
                     { QStringLiteral( "contract" ), QString::fromLatin1( kReadContract ) },
                     { QStringLiteral( "view" ), QStringLiteral( "summary" ) },
                     { QStringLiteral( "computed_by_operation_id" ), qc.computedByOperationId },
                     { QStringLiteral( "operation" ), operationJson },
                     { QStringLiteral( "mode" ), qc.mode },
                     { QStringLiteral( "rows" ), qc.rowsJson },
                     { QStringLiteral( "features" ), compact ? featuresCompact : qc.featuresJson },
                     { QStringLiteral( "model" ), compact ? modelCompact : qc.modelJson },
                     { QStringLiteral( "model_ref" ), modelRef },
                     { QStringLiteral( "artifact" ),
                       QJsonObject{ { QStringLiteral( "model_sha256" ), qc.model.sha256 },
                                    { QStringLiteral( "labels_sha256" ), qc.labels.sha256 },
                                    { QStringLiteral( "rows_sha256" ), qc.rows.sha256 },
                                    { QStringLiteral( "rows_byte_size" ), QString::number( qc.rows.byteSize ) } } } };
    if( !compact )
    {
      obj.insert( QStringLiteral( "well" ), qc.wellJson );
      obj.insert( QStringLiteral( "axis" ), qc.axisJson );
      obj.insert( QStringLiteral( "fit_source" ), qc.fitSourceJson );
      obj.insert( QStringLiteral( "las" ), qc.lasJson );
      obj.insert( QStringLiteral( "sample_matrix_sha256" ), qc.sampleMatrixSha256 );
      obj.insert( QStringLiteral( "mask_sha256" ), qc.maskSha256 );
      if( qc.mode == QLatin1String( kModeApply ) )
        obj.insert( QStringLiteral( "apply_source" ), qc.applySourceJson );
    }
    return obj;
  };
  if( paleo::chat::resultEnvelopeBytes( makePayload( false ), true, envelope ) <= envelope )
    return makePayload( false );
  if( paleo::chat::resultEnvelopeBytes( makePayload( true ), true, envelope ) <= envelope )
    return makePayload( true );
  return fail( QStringLiteral( "page_budget_too_small" ) );
}

QJsonObject buildWellClusterModelPage( const ClusterModel &model, int firstIndex, int requestedCount, const QString &operationId,
                                       const QString &scopeHash, const QString &modelSha256, const QJsonObject &operationJson,
                                       const QJsonObject &modelRef, int maxEnvelopeBytes, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return QJsonObject{};
  };
  const int envelope = effectiveEnvelope( maxEnvelopeBytes );
  if( envelope < paleo::chat::kMinimumEnvelopeBytes )
    return fail( QStringLiteral( "page_budget_too_small" ) );
  if( firstIndex < 0 || firstIndex >= model.k || requestedCount < 1 )
    return fail( QStringLiteral( "cluster_read_out_of_range" ) );
  const int actual = qMin( requestedCount, model.k - firstIndex );
  const size_t d = size_t( model.dimensions );
  const auto centerRow = [&]( int index ) {
    QJsonObject row{ { QStringLiteral( "index" ), index } };
    QJsonArray center, variance;
    for( size_t j = 0; j < d; ++j )
    {
      center.append( model.centers[size_t( index ) * d + j] );
      if( model.isGmm() )
        variance.append( model.variances[size_t( index ) * d + j] );
    }
    row.insert( QStringLiteral( "center" ), center );
    if( model.isGmm() )
      row.insert( QStringLiteral( "variance" ), variance );
    row.insert( QStringLiteral( "weight" ), model.weights[size_t( index )] );
    return row;
  };
  const auto makePayload = [&]( int count, bool compact ) {
    QJsonArray rows;
    for( int i = 0; i < count; ++i )
      rows.append( centerRow( firstIndex + i ) );
    const int next = firstIndex + count;
    const bool hasMore = next < model.k;
    QJsonObject page{ { QStringLiteral( "first_index" ), firstIndex },
                      { QStringLiteral( "requested_count" ), requestedCount },
                      { QStringLiteral( "returned_count" ), count },
                      { QStringLiteral( "total_centers" ), model.k },
                      { QStringLiteral( "has_more" ), hasMore } };
    if( hasMore )
    {
      page.insert( QStringLiteral( "next_index" ), next );
      page.insert( QStringLiteral( "next_cursor" ),
                   encodeWellClusterCursor( WellClusterReadCursor{ operationId, scopeHash, modelSha256,
                                                                   QStringLiteral( "model" ), next, requestedCount } ) );
    }
    QJsonArray features;
    for( const ClusterModel::Feature &feature : model.features )
      features.append( QJsonObject{ { QStringLiteral( "slot" ), feature.slot },
                                    { QStringLiteral( "curve_name" ), feature.curveName },
                                    { QStringLiteral( "unit" ), feature.unit } } );
    QJsonObject operation = compact ? QJsonObject{ { QStringLiteral( "execution" ), operationJson.value( QStringLiteral( "execution" ) ) },
                                            { QStringLiteral( "commitState" ), operationJson.value( QStringLiteral( "commitState" ) ) } }
                                    : operationJson;
    QJsonObject obj{ { QStringLiteral( "ok" ), true },
                     { QStringLiteral( "code" ), QStringLiteral( "ok" ) },
                     { QStringLiteral( "contract" ), QString::fromLatin1( kReadContract ) },
                     { QStringLiteral( "view" ), QStringLiteral( "model" ) },
                     { QStringLiteral( "operation" ), operation },
                     { QStringLiteral( "method" ), model.method },
                     { QStringLiteral( "k_effective" ), model.k },
                     { QStringLiteral( "dimensions" ), model.dimensions },
                     { QStringLiteral( "confidence_semantics" ),
                       model.isGmm() ? QString::fromLatin1( kConfidenceGmm ) : QString::fromLatin1( kConfidenceKMeans ) },
                     { QStringLiteral( "label_semantics" ), QStringLiteral( "raw_0_based_center_index_no_geological_meaning" ) },
                     { QStringLiteral( "distance_semantics" ), QStringLiteral( "squared_euclidean_in_training_standardized_space" ) },
                     { QStringLiteral( "features" ), features },
                     { QStringLiteral( "normalization" ),
                       QJsonObject{ { QStringLiteral( "kind" ), QString::fromLatin1( kTransformKind ) },
                                    { QStringLiteral( "mean" ), doubleArray( model.mean ) },
                                    { QStringLiteral( "sd" ), doubleArray( model.sd ) },
                                    { QStringLiteral( "population_n" ), double( model.populationN ) } } },
                     { QStringLiteral( "model_ref" ), modelRef },
                     { QStringLiteral( "model_sha256" ), modelSha256 },
                     { QStringLiteral( "page" ), page },
                     { QStringLiteral( "rows" ), rows } };
    if( !compact )
    {
      obj.insert( QStringLiteral( "training" ),
                  QJsonObject{ { QStringLiteral( "operation_id" ), model.trainingOperationId },
                               { QStringLiteral( "rows_requested" ), model.rowsRequested },
                               { QStringLiteral( "rows_valid" ), model.rowsValid },
                               { QStringLiteral( "k_requested" ), model.kRequested },
                               { QStringLiteral( "seed" ), model.seed },
                               { QStringLiteral( "max_iterations" ), model.maxIterations },
                               { QStringLiteral( "iterations" ), model.iterations },
                               { QStringLiteral( "convergence" ), QStringLiteral( "unknown" ) },
                               { QStringLiteral( "chunked_em" ), model.chunkedEm },
                               { QStringLiteral( "likelihood_decreased" ), model.likelihoodDecreased },
                               { QStringLiteral( "processed" ), model.processed } } );
      obj.insert( QStringLiteral( "objective_history" ), doubleArray( model.objectiveHistory ) );
      if( model.hasBic )
        obj.insert( QStringLiteral( "bic" ), model.bic );
    }
    return obj;
  };
  for( const bool compact : { false, true } )
  {
    if( paleo::chat::resultEnvelopeBytes( makePayload( actual, compact ), true, envelope ) <= envelope )
      return makePayload( actual, compact );
    int lo = 1, hi = actual - 1, best = 0;
    QJsonObject bestObj;
    while( lo <= hi )
    {
      const int mid = lo + ( hi - lo ) / 2;
      const QJsonObject cand = makePayload( mid, compact );
      if( paleo::chat::resultEnvelopeBytes( cand, true, envelope ) <= envelope )
      {
        best = mid;
        bestObj = cand;
        lo = mid + 1;
      }
      else
        hi = mid - 1;
    }
    if( best >= 1 )
      return bestObj;
  }
  return fail( QStringLiteral( "page_budget_too_small" ) );
}

QJsonObject buildWellClusterSamplesPage( const QJsonObject &summaryJson, QByteArrayView rowsBytes, int totalRows, int firstIndex,
                                         int requestedCount, const QString &operationId, const QString &computedBy,
                                         const QString &scopeHash, const QString &rowsSha256, const QJsonObject &operationJson,
                                         int maxEnvelopeBytes, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return QJsonObject{};
  };
  const int envelope = effectiveEnvelope( maxEnvelopeBytes );
  if( envelope < paleo::chat::kMinimumEnvelopeBytes )
    return fail( QStringLiteral( "page_budget_too_small" ) );
  const qint64 total = totalRows;
  if( totalRows < 1 || totalRows > kMaxWindowRows || rowsBytes.size() % kRowRecordBytes != 0 || firstIndex < 0 ||
      qint64( firstIndex ) >= total || requestedCount < 1 || rowsBytes.size() != qMin<qint64>( requestedCount, total - firstIndex ) * kRowRecordBytes )
    return fail( QStringLiteral( "cluster_read_out_of_range" ) );
  const int actual = int( rowsBytes.size() / kRowRecordBytes );
  const auto makePayload = [&]( int count, bool compact ) {
    QJsonArray rows;
    for( int i = 0; i < count; ++i )
    {
      QJsonObject row;
      const QString err = decodeRowRecord( rowsBytes, i, &row, firstIndex + i );
      if( !err.isEmpty() )
      {
        if( code )
          *code = err;
        return QJsonObject{};
      }
      if( compact )
      {
        row.remove( QStringLiteral( "dist2" ) );
        row.remove( QStringLiteral( "valid" ) );
      }
      rows.append( row );
    }
    const int next = firstIndex + count;
    const bool hasMore = next < total;
    QJsonObject page{ { QStringLiteral( "first_index" ), firstIndex },
                      { QStringLiteral( "requested_count" ), requestedCount },
                      { QStringLiteral( "returned_count" ), count },
                      { QStringLiteral( "total_rows" ), double( total ) },
                      { QStringLiteral( "has_more" ), hasMore } };
    if( hasMore )
      page.insert( QStringLiteral( "next_cursor" ),
                   encodeWellClusterCursor( WellClusterReadCursor{ operationId, scopeHash, rowsSha256,
                                                                   QStringLiteral( "samples" ), next, requestedCount } ) );
    QJsonObject operation = compact ? QJsonObject{ { QStringLiteral( "execution" ), operationJson.value( QStringLiteral( "execution" ) ) },
                                            { QStringLiteral( "commitState" ), operationJson.value( QStringLiteral( "commitState" ) ) } }
                                    : operationJson;
    QJsonObject obj{ { QStringLiteral( "ok" ), true },
                     { QStringLiteral( "code" ), QStringLiteral( "ok" ) },
                     { QStringLiteral( "contract" ), QString::fromLatin1( kReadContract ) },
                     { QStringLiteral( "view" ), QStringLiteral( "samples" ) },
                     { QStringLiteral( "operation" ), operation },
                     { QStringLiteral( "computed_by_operation_id" ), computedBy },
                     { QStringLiteral( "mode" ), summaryJson.value( QStringLiteral( "mode" ) ) },
                     { QStringLiteral( "confidence_semantics" ), summaryJson.value( QStringLiteral( "confidence_semantics" ) ) },
                     { QStringLiteral( "label_semantics" ), QStringLiteral( "raw_0_based_center_index_no_geological_meaning" ) },
                     { QStringLiteral( "rows_sha256" ), rowsSha256 },
                     { QStringLiteral( "page" ), page },
                     { QStringLiteral( "rows" ), rows } };
    if( !compact )
    {
      obj.insert( QStringLiteral( "model_ref" ), summaryJson.value( QStringLiteral( "model_ref" ) ) );
      obj.insert( QStringLiteral( "valid_rows" ), summaryJson.value( QStringLiteral( "valid_rows" ) ) );
      obj.insert( QStringLiteral( "features" ), summaryJson.value( QStringLiteral( "features" ) ) );
      if( summaryJson.contains( QStringLiteral( "source_fit_operation_id" ) ) )
        obj.insert( QStringLiteral( "source_fit_operation_id" ), summaryJson.value( QStringLiteral( "source_fit_operation_id" ) ) );
    }
    return obj;
  };
  for( const bool compact : { false, true } )
  {
    if( paleo::chat::resultEnvelopeBytes( makePayload( actual, compact ), true, envelope ) <= envelope )
      return makePayload( actual, compact );
    int lo = 1, hi = actual - 1, best = 0;
    QJsonObject bestObj;
    while( lo <= hi )
    {
      const int mid = lo + ( hi - lo ) / 2;
      const QJsonObject cand = makePayload( mid, compact );
      if( paleo::chat::resultEnvelopeBytes( cand, true, envelope ) <= envelope )
      {
        best = mid;
        bestObj = cand;
        lo = mid + 1;
      }
      else
        hi = mid - 1;
    }
    if( best >= 1 )
      return bestObj;
  }
  return fail( QStringLiteral( "page_budget_too_small" ) );
}

} // namespace paleo::well_cluster
