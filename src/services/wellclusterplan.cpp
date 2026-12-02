// 层：数据
// services/wellclusterplan.cpp — M1 冻结计划序列化、资源估算、一致性校验与摘要。
#include "wellclustercontract.h"
#include "domain/wellnumeric.h"
#include "wellcluster_internal.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <optional>

namespace paleo::well_cluster
{
namespace
{

using detail::addChecked;
using detail::mulChecked;

QString sha256Hex( const QJsonObject &object )
{
  return QString::fromLatin1(
      QCryptographicHash::hash( QJsonDocument( object ).toJson( QJsonDocument::Compact ), QCryptographicHash::Sha256 )
          .toHex() );
}

bool finiteDouble( const QJsonObject &obj, const QString &name, double *out )
{
  return detail::finiteNumber( obj.value( name ), out );
}

bool intInRange( const QJsonObject &obj, const QString &name, int lo, int hi, int *out )
{
  return detail::strictInt( obj.value( name ), lo, hi, out );
}

bool nonNegCount( const QJsonObject &obj, const QString &name, qint64 maxVal, qint64 *out )
{
  const QJsonValue v = obj.value( name );
  if( !v.isDouble() )
    return false;
  const double d = v.toDouble();
  if( !std::isfinite( d ) || d != std::floor( d ) || d < 0.0 || d > double( maxVal ) )
    return false;
  if( out )
    *out = qint64( d );
  return true;
}

QJsonObject windowSelectionJson( const CurveWindowSelection &sel )
{
  return { { QStringLiteral( "input_ref" ), curveInputRefJson( sel.ref ) },
           { QStringLiteral( "first_sample" ), sel.firstSample },
           { QStringLiteral( "sample_count" ), sel.sampleCount } };
}

bool parseWindowSelection( const QJsonObject &obj, CurveWindowSelection *out, QString *code )
{
  if( !obj.value( QStringLiteral( "input_ref" ) ).isObject() )
  {
    if( code )
      *code = QStringLiteral( "cluster_invalid_plan" );
    return false;
  }
  CurveWindowSelection sel;
  if( !parseCurveInputRef( obj.value( QStringLiteral( "input_ref" ) ).toObject(), &sel.ref, code ) )
    return false;
  if( !intInRange( obj, QStringLiteral( "first_sample" ), 0, std::numeric_limits<int>::max(), &sel.firstSample ) ||
      !intInRange( obj, QStringLiteral( "sample_count" ), kMinWindowRows, kMaxWindowRows, &sel.sampleCount ) ||
      qint64( sel.firstSample ) > sel.ref.totalSamples - qint64( sel.sampleCount ) )
  {
    if( code )
      *code = QStringLiteral( "cluster_invalid_plan" );
    return false;
  }
  *out = sel;
  return true;
}

// 计划摘要（plan_digest）的组成：特征计数始终参与，与物化状态无关——prepare 在 materialized=false
// 时以真实计数写快照头，compute 以 materialized=true 的记录重算摘要；两者必须逐字段相同。
QJsonObject featureJson( const FeaturePlan &feature )
{
  QJsonObject out{ { QStringLiteral( "slot" ), feature.slot },
                   { QStringLiteral( "curve_name" ), feature.curveName },
                   { QStringLiteral( "unit" ), feature.unit },
                   { QStringLiteral( "window" ), windowSelectionJson( feature.window ) },
                   { QStringLiteral( "depth_unit" ), feature.depthScaleSourceUnit },
                   { QStringLiteral( "depth_scale_to_m" ), feature.depthScaleToM } };
  out.insert( QStringLiteral( "missing_count" ), double( feature.missingCount ) );
  out.insert( QStringLiteral( "non_finite_count" ), double( feature.nonFiniteCount ) );
  out.insert( QStringLiteral( "null_count" ), double( feature.nullCount ) );
  out.insert( QStringLiteral( "out_of_range_count" ), double( feature.outOfRangeCount ) );
  out.insert( QStringLiteral( "edited_count" ), double( feature.editedCount ) );
  return out;
}

QJsonObject fitParametersJson( const FitParameters &fit )
{
  return { { QString::fromLatin1( key::kMethod ), fit.method },
           { QString::fromLatin1( key::kK ), fit.kRequested },
           { QString::fromLatin1( key::kSeed ), detail::uint64Decimal( fit.seed ) },
           { QString::fromLatin1( key::kMaxIterations ), fit.maxIterations },
           { QStringLiteral( "effective_parameters" ), detail::scalarMapJson( fit.effective ) } };
}

bool parseFitParameters( const QJsonObject &obj, FitParameters *fit )
{
  FitParameters out;
  out.method = obj.value( QString::fromLatin1( key::kMethod ) ).toString();
  const QString seed = obj.value( QString::fromLatin1( key::kSeed ) ).toString();
  if( !obj.value( QString::fromLatin1( key::kSeed ) ).isString() || !detail::parseUint64Decimal( seed, &out.seed ) )
    return false;
  if( !intInRange( obj, QString::fromLatin1( key::kK ), kMinK, kMaxK, &out.kRequested ) ||
      !intInRange( obj, QString::fromLatin1( key::kMaxIterations ), kMinIterations, kMaxIterations, &out.maxIterations ) ||
      !detail::scalarMap( obj.value( QStringLiteral( "effective_parameters" ) ), &out.effective ) )
    return false;
  *fit = out;
  return true;
}

QJsonObject sourceModelJson( const SourceModelPlan &source )
{
  return { { QStringLiteral( "fit_operation_id" ), source.fitOperationId },
           { QStringLiteral( "record_operation_id" ), source.recordOperationId },
           { QStringLiteral( "sha256" ), source.sha256 },
           { QStringLiteral( "byte_size" ), QString::number( source.byteSize ) },
           { QStringLiteral( "published_model_version_id" ), source.publishedModelVersionId } };
}

bool parseSourceModel( const QJsonObject &obj, SourceModelPlan *source )
{
  SourceModelPlan out;
  out.fitOperationId = obj.value( QStringLiteral( "fit_operation_id" ) ).toString();
  out.recordOperationId = obj.value( QStringLiteral( "record_operation_id" ) ).toString();
  out.sha256 = obj.value( QStringLiteral( "sha256" ) ).toString();
  out.publishedModelVersionId = obj.value( QStringLiteral( "published_model_version_id" ) ).toString();
  if( !isDecimalId( obj.value( QStringLiteral( "byte_size" ) ).toString(), &out.byteSize ) )
    return false;
  *source = out;
  return true;
}

QJsonObject planBodyJson( const WellClusterPlan &plan )
{
  QJsonArray features;
  // 见 featureJson：计数始终序列化，摘要与物化状态无关（改动此处会使全部 compute-only 报
  // cluster_snapshot_mismatch）。
  for( const FeaturePlan &feature : plan.features )
    features.append( featureJson( feature ) );
  QJsonObject out{
      { QStringLiteral( "schema" ), QString::fromLatin1( kPlanSchema ) },
      { QStringLiteral( "contract_version" ), plan.contractVersion },
      { QStringLiteral( "implementation_version" ), plan.implementationVersion },
      { QStringLiteral( "mode" ), plan.mode },
      { QStringLiteral( "well_ref" ), document::wellRefJson( plan.well ) },
      { QStringLiteral( "processed" ), plan.processed },
      { QStringLiteral( "features" ), features },
      { QStringLiteral( "wellbore_scope" ), plan.wellboreScope },
      { QStringLiteral( "wellbore_key" ), plan.wellboreKey },
      { QStringLiteral( "md_reference" ), plan.mdReference } };
  if( plan.mode == QLatin1String( kModeFit ) )
    out.insert( QStringLiteral( "fit" ), fitParametersJson( plan.fit ) );
  else
  {
    out.insert( QStringLiteral( "model_ref" ), modelRefJson( plan.modelRef ) );
    out.insert( QStringLiteral( "source_model" ), sourceModelJson( plan.sourceModel ) );
  }
  return out;
}

QString validateModelRefShape( const ModelRef &ref )
{
  if( ref.contractVersion != kContractVersion || ref.implementationVersion != QLatin1String( kImplementationVersion ) ||
      ref.portId != QLatin1String( kModelPort ) || !isOpaqueId( ref.operationId ) || !detail::isHex64( ref.sha256 ) ||
      ref.byteSize < 1 || ref.byteSize > kMaxModelBytes )
    return QStringLiteral( "invalid_model_ref" );
  return {};
}

} // namespace

QVariantMap ResourceEstimate::toVariantMap() const
{
  return { { QStringLiteral( "work_ops" ), qlonglong( workOps ) },
           { QStringLiteral( "prepare_reserve_bytes" ), qlonglong( prepareReserveBytes ) },
           { QStringLiteral( "compute_memory_bytes" ), qlonglong( computeMemoryBytes ) },
           { QStringLiteral( "max_output_bytes" ), qlonglong( maxOutputBytes ) },
           { QStringLiteral( "em_buffer_bytes" ), qlonglong( emBufferBytes ) } };
}

ResourceEstimate estimatePrepareResources( int rows, int features, bool withModel )
{
  ResourceEstimate est;
  if( rows < kMinWindowRows || rows > kMaxWindowRows || features < kMinFeatures || features > kMaxFeatures )
  {
    est.code = QStringLiteral( "cluster_window_out_of_range" );
    return est;
  }
  // SDK 解码窗（每特征 depths f64 + values f64 + rawValues f64 + quality u8）+ 行表（MD + 值 + 质量 + 掩码）
  // + 快照编码缓冲（同布局）+ 头部/模型/余量。
  qint64 decoded = 0, table = 0, snapshot = 0, total = 0;
  const qint64 modelBytes = withModel ? kMaxModelBytes : 0;
  if( !mulChecked( rows, qint64( features ) * 25, &decoded ) || !mulChecked( rows, 9 + qint64( features ) * 9, &table ) ||
      !mulChecked( rows, 8 + qint64( features ) * 9, &snapshot ) ||
      !addChecked( decoded, table, &total ) || !addChecked( total, snapshot, &total ) ||
      !addChecked( total, modelBytes + 8192 + 64LL * 1024, &total ) || total > kMaxComputeMemoryBytes )
  {
    est.code = QStringLiteral( "budget_exceeded" );
    return est;
  }
  est.ok = true;
  est.code = QStringLiteral( "ok" );
  est.prepareReserveBytes = total;
  return est;
}

ResourceEstimate estimateComputeResources( int rows, int validRows, int features, int k, int maxIterations, bool gmm,
                                           bool predictOnly )
{
  ResourceEstimate est;
  if( rows < kMinWindowRows || rows > kMaxWindowRows || features < kMinFeatures || features > kMaxFeatures ||
      validRows < 1 || validRows > rows || k < kMinK || k > kMaxK )
  {
    est.code = QStringLiteral( "cluster_window_out_of_range" );
    return est;
  }
  if( !predictOnly && ( maxIterations < kMinIterations || maxIterations > kMaxIterations ) )
  {
    est.code = QStringLiteral( "cluster_iterations_out_of_range" );
    return est;
  }
  // 工作量口径：每行每簇每维一次距离/后验 ≈ 1 op。KMeans = 初始化 + Lloyd + 终 predict；
  // GMM = KMeans 初始化 + 每轮两遍 EM + 终 predict；APPLY = 单遍 predict。
  const qint64 passes = predictOnly ? 1 : ( gmm ? 3 * qint64( maxIterations ) + 3 : qint64( maxIterations ) + 2 );
  qint64 work = 0;
  if( !mulChecked( validRows, qint64( k ) * qint64( features ), &work ) || !mulChecked( work, passes, &work ) ||
      work > kMaxWorkOps )
  {
    est.code = QStringLiteral( "work_budget_exceeded" );
    return est;
  }
  // 责任度缓冲：全量路径 n×k×8；超过上限则交给核的分块 EM。永不传 0（无界），
  // 且实际额度至少容纳一行 k 个 double，避免核的 max(1,chunkRows) 穿透预算。
  qint64 fullBuffer = 0, emBuffer = 0;
  if( gmm && !predictOnly )
  {
    if( !mulChecked( validRows, qint64( k ) * 8, &fullBuffer ) )
    {
      est.code = QStringLiteral( "budget_exceeded" );
      return est;
    }
    emBuffer = qMin( fullBuffer, kMaxEmBufferBytes );
    // 防御性复核：按上面的推导 fullBuffer ≥ k×8 且 k ≤ 32 < 64 MiB/8，此分支正常不可达；
    // 保留以使「额度至少容纳一行」的合同在常量被改动时仍成立。
    if( emBuffer < qint64( k ) * 8 )
    {
      est.code = QStringLiteral( "budget_exceeded" );
      return est;
    }
  }
  qint64 snapshot = 0, table = 0, matrix = 0, kernel = 0, total = 0, outputs = 0;
  const qint64 perRowKernel = 8 /*nearest*/ + 4 /*labels*/ + 8 /*bestDistance*/ + 8 /*confidence*/ + 8 /*dist2*/;
  const qint64 history = predictOnly ? 1 : qint64( maxIterations + 1 );
  const qint64 modelBytes = qint64( k ) * qint64( features ) * 8 * 6 + qint64( k ) * 8 * 2 + history * 8 + 256;
  if( !mulChecked( rows, 8 + qint64( features ) * 9, &snapshot ) ||
      !mulChecked( rows, 9 + qint64( features ) * 9, &table ) ||
      !mulChecked( validRows, qint64( features ) * 8 * 2, &matrix ) ||
      !mulChecked( rows, perRowKernel, &kernel ) || !addChecked( kernel, modelBytes, &kernel ) ||
      !addChecked( snapshot, table, &total ) || !addChecked( total, matrix, &total ) ||
      !addChecked( total, kernel, &total ) || !addChecked( total, emBuffer, &total ) ||
      !addChecked( total, kMaxModelBytes + kMaxQcJsonBytes + 1024LL * 1024, &total ) ||
      total > kMaxComputeMemoryBytes )
  {
    est.code = QStringLiteral( "budget_exceeded" );
    return est;
  }
  if( !addChecked( kMaxModelBytes, kMaxQcJsonBytes, &outputs ) ||
      !addChecked( outputs, qint64( rows ) * kRowRecordBytes, &outputs ) ||
      !addChecked( outputs, qint64( rows ) * 130 + 4096, &outputs ) )
  {
    est.code = QStringLiteral( "budget_exceeded" );
    return est;
  }
  est.ok = true;
  est.code = QStringLiteral( "ok" );
  est.workOps = work;
  est.prepareReserveBytes = estimatePrepareResources( rows, features, false ).prepareReserveBytes;
  est.computeMemoryBytes = total;
  est.maxOutputBytes = outputs;
  est.emBufferBytes = emBuffer;
  return est;
}

QJsonObject WellClusterPlan::toJson() const
{
  QJsonObject obj = planBodyJson( *this );
  obj.insert( QStringLiteral( "materialized" ), materialized );
  if( !materialized )
    return obj;
  obj.insert( QStringLiteral( "rows" ), rows );
  obj.insert( QStringLiteral( "valid_rows" ), validRows );
  obj.insert( QStringLiteral( "first_md_m" ), firstMdM );
  obj.insert( QStringLiteral( "last_md_m" ), lastMdM );
  obj.insert( QStringLiteral( "min_step_m" ), minStepM );
  obj.insert( QStringLiteral( "max_step_m" ), maxStepM );
  obj.insert( QStringLiteral( "sample_matrix_sha256" ), sampleMatrixSha256 );
  obj.insert( QStringLiteral( "mask_sha256" ), maskSha256 );
  obj.insert( QStringLiteral( "snapshot_path" ), snapshotPath );
  obj.insert( QStringLiteral( "snapshot_sha256" ), snapshotSha256 );
  obj.insert( QStringLiteral( "snapshot_bytes" ), double( snapshotBytes ) );
  obj.insert( QStringLiteral( "read_metrics" ), detail::scalarMapJson( readMetrics ) );
  obj.insert( QStringLiteral( "estimate" ), detail::scalarMapJson( estimate ) );
  return obj;
}

bool WellClusterPlan::fromJson( const QJsonObject &json, WellClusterPlan *plan, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return false;
  };
  if( json.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kPlanSchema ) )
    return fail( QStringLiteral( "cluster_invalid_plan" ) );

  WellClusterPlan out;
  if( !intInRange( json, QStringLiteral( "contract_version" ), kContractVersion, kContractVersion, &out.contractVersion ) )
    return fail( QStringLiteral( "cluster_invalid_plan" ) );
  out.implementationVersion = json.value( QStringLiteral( "implementation_version" ) ).toString();
  out.mode = json.value( QStringLiteral( "mode" ) ).toString();
  if( !json.value( QStringLiteral( "well_ref" ) ).isObject() ||
      !document::wellRefFromJson( json.value( QStringLiteral( "well_ref" ) ).toObject(), out.well ) ||
      !out.well.modelAvailable )
    return fail( QStringLiteral( "cluster_invalid_plan" ) );
  if( !json.value( QStringLiteral( "processed" ) ).isBool() )
    return fail( QStringLiteral( "cluster_invalid_plan" ) );
  out.processed = json.value( QStringLiteral( "processed" ) ).toBool();
  if( !json.value( QStringLiteral( "features" ) ).isArray() )
    return fail( QStringLiteral( "cluster_invalid_plan" ) );
  const QJsonArray features = json.value( QStringLiteral( "features" ) ).toArray();
  if( features.size() < kMinFeatures || features.size() > kMaxFeatures )
    return fail( QStringLiteral( "cluster_invalid_plan" ) );
  const bool materialized = json.value( QStringLiteral( "materialized" ) ).isBool() && json.value( QStringLiteral( "materialized" ) ).toBool();
  for( int index = 0; index < features.size(); ++index )
  {
    if( !features.at( index ).isObject() )
      return fail( QStringLiteral( "cluster_invalid_plan" ) );
    const QJsonObject obj = features.at( index ).toObject();
    FeaturePlan feature;
    if( !intInRange( obj, QStringLiteral( "slot" ), 0, kMaxFeatures - 1, &feature.slot ) || feature.slot != index )
      return fail( QStringLiteral( "cluster_invalid_plan" ) );
    feature.curveName = obj.value( QStringLiteral( "curve_name" ) ).toString();
    feature.unit = obj.value( QStringLiteral( "unit" ) ).toString();
    feature.depthScaleSourceUnit = obj.value( QStringLiteral( "depth_unit" ) ).toString();
    if( !obj.value( QStringLiteral( "window" ) ).isObject() ||
        !parseWindowSelection( obj.value( QStringLiteral( "window" ) ).toObject(), &feature.window, code ) ||
        !finiteDouble( obj, QStringLiteral( "depth_scale_to_m" ), &feature.depthScaleToM ) )
      return fail( QStringLiteral( "cluster_invalid_plan" ) );
    if( materialized &&
        ( !nonNegCount( obj, QStringLiteral( "missing_count" ), feature.window.sampleCount, &feature.missingCount ) ||
          !nonNegCount( obj, QStringLiteral( "non_finite_count" ), feature.window.sampleCount, &feature.nonFiniteCount ) ||
          !nonNegCount( obj, QStringLiteral( "null_count" ), feature.window.sampleCount, &feature.nullCount ) ||
          !nonNegCount( obj, QStringLiteral( "out_of_range_count" ), feature.window.sampleCount, &feature.outOfRangeCount ) ||
          !nonNegCount( obj, QStringLiteral( "edited_count" ), feature.window.sampleCount, &feature.editedCount ) ) )
      return fail( QStringLiteral( "cluster_invalid_plan" ) );
    out.features.append( feature );
  }
  out.wellboreScope = json.value( QStringLiteral( "wellbore_scope" ) ).toString();
  out.wellboreKey = json.value( QStringLiteral( "wellbore_key" ) ).toString();
  out.mdReference = json.value( QStringLiteral( "md_reference" ) ).toString();

  if( out.mode == QLatin1String( kModeFit ) )
  {
    if( json.contains( QStringLiteral( "model_ref" ) ) || json.contains( QStringLiteral( "source_model" ) ) ||
        !json.value( QStringLiteral( "fit" ) ).isObject() ||
        !parseFitParameters( json.value( QStringLiteral( "fit" ) ).toObject(), &out.fit ) )
      return fail( QStringLiteral( "cluster_invalid_plan" ) );
  }
  else if( out.mode == QLatin1String( kModeApply ) )
  {
    if( json.contains( QStringLiteral( "fit" ) ) )
      return fail( QStringLiteral( "cluster_invalid_plan" ) );
    if( !json.value( QStringLiteral( "model_ref" ) ).isObject() )
      return fail( QStringLiteral( "invalid_model_ref" ) );
    if( !parseModelRef( json.value( QStringLiteral( "model_ref" ) ).toObject(), &out.modelRef, code ) )
      return false;
    if( !json.value( QStringLiteral( "source_model" ) ).isObject() ||
        !parseSourceModel( json.value( QStringLiteral( "source_model" ) ).toObject(), &out.sourceModel ) )
      return fail( QStringLiteral( "cluster_invalid_plan" ) );
  }
  else
    return fail( QStringLiteral( "cluster_invalid_plan" ) );

  if( json.value( QStringLiteral( "materialized" ) ).isBool() && json.value( QStringLiteral( "materialized" ) ).toBool() )
  {
    out.materialized = true;
    if( !intInRange( json, QStringLiteral( "rows" ), kMinWindowRows, kMaxWindowRows, &out.rows ) ||
        !intInRange( json, QStringLiteral( "valid_rows" ), 1, kMaxWindowRows, &out.validRows ) ||
        !finiteDouble( json, QStringLiteral( "first_md_m" ), &out.firstMdM ) ||
        !finiteDouble( json, QStringLiteral( "last_md_m" ), &out.lastMdM ) ||
        !finiteDouble( json, QStringLiteral( "min_step_m" ), &out.minStepM ) ||
        !finiteDouble( json, QStringLiteral( "max_step_m" ), &out.maxStepM ) ||
        !nonNegCount( json, QStringLiteral( "snapshot_bytes" ), kMaxSnapshotBytes, &out.snapshotBytes ) ||
        !detail::scalarMap( json.value( QStringLiteral( "read_metrics" ) ), &out.readMetrics ) ||
        !detail::scalarMap( json.value( QStringLiteral( "estimate" ) ), &out.estimate ) )
      return fail( QStringLiteral( "cluster_invalid_plan" ) );
    out.sampleMatrixSha256 = json.value( QStringLiteral( "sample_matrix_sha256" ) ).toString();
    out.maskSha256 = json.value( QStringLiteral( "mask_sha256" ) ).toString();
    out.snapshotPath = json.value( QStringLiteral( "snapshot_path" ) ).toString();
    out.snapshotSha256 = json.value( QStringLiteral( "snapshot_sha256" ) ).toString();
  }

  const QString validErr = validateWellClusterPlan( out, out.materialized );
  if( !validErr.isEmpty() )
    return fail( validErr );
  *plan = out;
  return true;
}

QStringList WellClusterPlan::parentVersionIds() const
{
  QStringList ids;
  for( const FeaturePlan &feature : features )
    ids.append( feature.window.ref.sourceVersionId );
  if( mode == QLatin1String( kModeApply ) && !sourceModel.publishedModelVersionId.isEmpty() )
    ids.append( sourceModel.publishedModelVersionId );
  ids.removeAll( QString() );
  ids.sort();
  ids.removeDuplicates();
  return ids;
}

QString validateWellClusterPlan( const WellClusterPlan &plan, bool materialized )
{
  if( plan.contractVersion != kContractVersion || plan.implementationVersion != QLatin1String( kImplementationVersion ) ||
      !plan.well.modelAvailable || !plan.well.valid() )
    return QStringLiteral( "cluster_invalid_plan" );
  if( plan.mode != QLatin1String( kModeFit ) && plan.mode != QLatin1String( kModeApply ) )
    return QStringLiteral( "cluster_invalid_plan" );
  const int count = plan.features.size();
  if( count < kMinFeatures || count > kMaxFeatures )
    return QStringLiteral( "cluster_invalid_plan" );
  QSet<qlonglong> curveIds;
  QSet<QString> names;
  const FeaturePlan &first = plan.features.first();
  for( int index = 0; index < count; ++index )
  {
    const FeaturePlan &feature = plan.features.at( index );
    const CurveInputRef &ref = feature.window.ref;
    if( feature.slot != index || !isBoundedText( feature.curveName, 64 ) || feature.curveName.contains( QChar( 0x20 ) ) ||
        !isBoundedText( feature.unit, 32 ) || ref.source.documentId != plan.well.documentId ||
        ref.wellId != plan.well.modelWellId || ref.depthType != QLatin1String( "MD" ) ||
        !isBoundedText( ref.depthReference, kMaxTextLength ) || curveIds.contains( ref.curveId ) ||
        names.contains( feature.curveName ) || feature.window.firstSample != first.window.firstSample ||
        feature.window.sampleCount != first.window.sampleCount ||
        ref.depthReference != first.window.ref.depthReference || ref.wellboreKey != first.window.ref.wellboreKey )
      return QStringLiteral( "cluster_invalid_plan" );
    const std::optional<double> scale = wellnumeric::depthScaleToMetres( ref.depthUnit );
    if( !scale || !std::isfinite( *scale ) || !( *scale > 0.0 ) || feature.depthScaleToM != *scale ||
        feature.depthScaleSourceUnit != ref.depthUnit )
      return QStringLiteral( "cluster_invalid_plan" );
    curveIds.insert( ref.curveId );
    names.insert( feature.curveName );
  }
  if( plan.wellboreScope != QLatin1String( "well" ) && plan.wellboreScope != QLatin1String( "wellbore" ) )
    return QStringLiteral( "cluster_invalid_plan" );
  if( plan.wellboreScope == QLatin1String( "wellbore" ) )
  {
    if( !document::validWellboreKey( plan.wellboreKey ) || plan.wellboreKey != first.window.ref.wellboreKey )
      return QStringLiteral( "cluster_invalid_plan" );
  }
  else if( !plan.wellboreKey.isEmpty() || !first.window.ref.wellboreKey.isEmpty() )
    return QStringLiteral( "cluster_invalid_plan" );
  if( plan.mdReference != first.window.ref.depthReference )
    return QStringLiteral( "cluster_invalid_plan" );

  if( plan.mode == QLatin1String( kModeFit ) )
  {
    if( ( plan.fit.method != QLatin1String( kMethodKMeans ) && plan.fit.method != QLatin1String( kMethodDiagGmm ) ) ||
        plan.fit.kRequested < kMinK || plan.fit.kRequested > kMaxK || plan.fit.maxIterations < kMinIterations ||
        plan.fit.maxIterations > kMaxIterations || plan.fit.effective.isEmpty() )
      return QStringLiteral( "cluster_invalid_plan" );
  }
  else
  {
    const QString refErr = validateModelRefShape( plan.modelRef );
    if( !refErr.isEmpty() )
      return refErr;
    if( !isOpaqueId( plan.sourceModel.fitOperationId ) || !isOpaqueId( plan.sourceModel.recordOperationId ) ||
        plan.sourceModel.sha256 != plan.modelRef.sha256 || plan.sourceModel.byteSize != plan.modelRef.byteSize ||
        ( !plan.sourceModel.publishedModelVersionId.isEmpty() &&
          !isOpaqueId( plan.sourceModel.publishedModelVersionId ) ) )
      return QStringLiteral( "cluster_invalid_plan" );
  }

  if( !materialized )
    return {};

  if( plan.rows != first.window.sampleCount || plan.validRows < 1 || plan.validRows > plan.rows ||
      !detail::isHex64( plan.sampleMatrixSha256 ) || !detail::isHex64( plan.maskSha256 ) ||
      !detail::isHex64( plan.snapshotSha256 ) || plan.snapshotPath != wellClusterSnapshotRelativePath( plan.snapshotSha256 ) ||
      plan.snapshotBytes < 1 || plan.snapshotBytes > kMaxSnapshotBytes || !( plan.lastMdM > plan.firstMdM ) ||
      !( plan.minStepM > 0.0 ) || plan.maxStepM < plan.minStepM )
    return QStringLiteral( "cluster_invalid_plan" );
  const ResourceEstimate est = estimatePrepareResources( plan.rows, count, plan.mode == QLatin1String( kModeApply ) );
  if( !est.ok )
    return est.code;
  return {};
}

QString wellClusterPlanDigest( const WellClusterPlan &plan )
{
  return sha256Hex( planBodyJson( plan ) );
}

QString finalizeWellClusterPlan( const WellClusterRequest &request, WellClusterPlan *plan )
{
  if( !request.hasPrepareInputs || !plan )
    return QStringLiteral( "cluster_invalid_plan" );
  WellClusterPlan out;
  out.contractVersion = kContractVersion;
  out.implementationVersion = QString::fromLatin1( kImplementationVersion );
  out.mode = request.mode;
  out.well = request.well;
  out.processed = request.processed;
  out.wellboreKey = request.features.first().window.ref.wellboreKey;
  out.wellboreScope = out.wellboreKey.isEmpty() ? QStringLiteral( "well" ) : QStringLiteral( "wellbore" );
  out.mdReference = request.features.first().window.ref.depthReference;
  if( request.mode == QLatin1String( kModeFit ) )
  {
    out.fit = request.fit;
  }
  else
  {
    out.modelRef = request.modelRef;
    out.sourceModel.fitOperationId = request.modelRef.operationId;
    out.sourceModel.recordOperationId = request.modelRef.operationId;
    out.sourceModel.sha256 = request.modelRef.sha256;
    out.sourceModel.byteSize = request.modelRef.byteSize;
  }
  for( const FeatureSelection &feature : request.features )
  {
    FeaturePlan entry;
    entry.slot = feature.slot;
    entry.curveName = feature.curveName;
    entry.unit = feature.window.ref.unit;
    entry.window = feature.window;
    entry.depthScaleSourceUnit = feature.window.ref.depthUnit;
    const std::optional<double> scale = wellnumeric::depthScaleToMetres( feature.window.ref.depthUnit );
    if( !scale || !std::isfinite( *scale ) || !( *scale > 0.0 ) )
      return QStringLiteral( "cluster_depth_unit_unsupported" );
    entry.depthScaleToM = *scale;
    out.features.append( entry );
  }
  const QString err = validateWellClusterPlan( out, false );
  if( !err.isEmpty() )
    return err;
  *plan = out;
  return {};
}

QJsonObject wellClusterPlanFacts( const WellClusterPlan &plan )
{
  QJsonArray features;
  for( const FeaturePlan &feature : plan.features )
    features.append( QJsonObject{ { QStringLiteral( "slot" ), feature.slot },
                                  { QStringLiteral( "curve_name" ), feature.curveName },
                                  { QStringLiteral( "unit" ), feature.unit },
                                  { QStringLiteral( "first_sample" ), feature.window.firstSample },
                                  { QStringLiteral( "sample_count" ), feature.window.sampleCount },
                                  { QStringLiteral( "curve_id" ), QString::number( feature.window.ref.curveId ) } } );
  QJsonObject obj{ { QStringLiteral( "capability_id" ), QString::fromLatin1( kCapabilityId ) },
                   { QStringLiteral( "contract_version" ), plan.contractVersion },
                   { QStringLiteral( "implementation_version" ), plan.implementationVersion },
                   { QStringLiteral( "mode" ), plan.mode },
                   { QStringLiteral( "well_entity_id" ), plan.well.catalogEntityId },
                   { QStringLiteral( "model_well_id" ), QString::number( plan.well.modelWellId ) },
                   { QStringLiteral( "wellbore_scope" ), plan.wellboreScope },
                   { QStringLiteral( "md_reference" ), plan.mdReference },
                   { QStringLiteral( "processed" ), plan.processed },
                   { QStringLiteral( "features" ), features },
                   { QStringLiteral( "rows" ), plan.rows },
                   { QStringLiteral( "valid_rows" ), plan.validRows },
                   { QStringLiteral( "snapshot_sha256" ), plan.snapshotSha256 } };
  if( !plan.wellboreKey.isEmpty() )
    obj.insert( QStringLiteral( "wellbore_key" ), plan.wellboreKey );
  if( plan.mode == QLatin1String( kModeFit ) )
  {
    obj.insert( QStringLiteral( "method" ), plan.fit.method );
    obj.insert( QStringLiteral( "k_requested" ), plan.fit.kRequested );
    obj.insert( QStringLiteral( "seed" ), detail::uint64Decimal( plan.fit.seed ) );
    obj.insert( QStringLiteral( "max_iterations" ), plan.fit.maxIterations );
  }
  else
    obj.insert( QStringLiteral( "model_ref" ), modelRefJson( plan.modelRef ) );
  return obj;
}

QString wellClusterSnapshotRelativePath( const QString &sha256 )
{
  return QStringLiteral( ".paleo/capability-ops/well-cluster-snapshots/" ) + sha256 + QStringLiteral( "/snapshot.bin" );
}

QJsonObject normalizedWellClusterIntent( const QJsonObject &baseIntent, const QVariantMap &inputs,
                                         const QVariantMap &parameters, const QString &bindingMode )
{
  QJsonObject out = baseIntent;
  out.insert( QStringLiteral( "bindingMode" ), bindingMode.isEmpty() ? QStringLiteral( "pinned-value" ) : bindingMode );
  if( inputs.contains( QStringLiteral( "source_operation_id" ) ) )
  {
    out.insert( QStringLiteral( "inputs" ),
                QJsonObject{ { QStringLiteral( "source_operation_id" ),
                               inputs.value( QStringLiteral( "source_operation_id" ) ).toString() } } );
    out.insert( QStringLiteral( "parameters" ), QJsonObject{} );
    return out;
  }
  const QJsonObject rawInputs = QJsonObject::fromVariantMap( inputs );
  QJsonArray features;
  const QJsonArray rawFeatures = rawInputs.value( QStringLiteral( "features" ) ).toArray();
  for( const QJsonValue &value : rawFeatures )
  {
    const QJsonObject feature = value.toObject();
    features.append( QJsonObject{ { QStringLiteral( "slot" ), feature.value( QStringLiteral( "slot" ) ) },
                                  { QStringLiteral( "curve_name" ), feature.value( QStringLiteral( "curve_name" ) ) },
                                  { QStringLiteral( "window" ), feature.value( QStringLiteral( "window" ) ).toObject() } } );
  }
  QJsonObject canonicalInputs{ { QStringLiteral( "mode" ), rawInputs.value( QStringLiteral( "mode" ) ) },
                               { QStringLiteral( "well_ref" ), rawInputs.value( QStringLiteral( "well_ref" ) ) },
                               { QStringLiteral( "processed" ), rawInputs.value( QStringLiteral( "processed" ) ) },
                               { QStringLiteral( "features" ), features } };
  if( rawInputs.contains( QStringLiteral( "model_ref" ) ) )
    canonicalInputs.insert( QStringLiteral( "model_ref" ), rawInputs.value( QStringLiteral( "model_ref" ) ) );
  out.insert( QStringLiteral( "inputs" ), canonicalInputs );
  const QJsonObject rawParams = QJsonObject::fromVariantMap( parameters );
  if( rawInputs.value( QStringLiteral( "mode" ) ).toString() == QLatin1String( kModeFit ) )
  {
    // 意图摘要的规范化：缺省参数补冻结默认值，使「省略」与「显式等于默认」同摘要。
    // 这里只做宽松读取；严格校验在 decodeWellClusterRequest，非法请求在 capture 被拒。
    QString method = rawParams.value( QString::fromLatin1( key::kMethod ) ).toString( QString::fromLatin1( kMethodKMeans ) );
    if( method != QLatin1String( kMethodKMeans ) && method != QLatin1String( kMethodDiagGmm ) )
      method = QString::fromLatin1( kMethodKMeans );
    int k = kDefaultK, iterations = kDefaultIterations;
    if( rawParams.contains( QString::fromLatin1( key::kK ) ) )
      detail::strictInt( rawParams.value( QString::fromLatin1( key::kK ) ), 0, std::numeric_limits<int>::max(), &k );
    if( rawParams.contains( QString::fromLatin1( key::kMaxIterations ) ) )
      detail::strictInt( rawParams.value( QString::fromLatin1( key::kMaxIterations ) ), 0, std::numeric_limits<int>::max(),
                         &iterations );
    QString seed = QString::fromLatin1( kDefaultSeed );
    if( rawParams.value( QString::fromLatin1( key::kSeed ) ).isString() )
      seed = rawParams.value( QString::fromLatin1( key::kSeed ) ).toString();
    quint64 seedValue = 42;
    if( !detail::parseUint64Decimal( seed, &seedValue ) )
      seedValue = 42;
    out.insert( QStringLiteral( "parameters" ),
                QJsonObject{ { QString::fromLatin1( key::kMethod ), method },
                             { QString::fromLatin1( key::kK ), k },
                             { QString::fromLatin1( key::kSeed ), detail::uint64Decimal( seedValue ) },
                             { QString::fromLatin1( key::kMaxIterations ), iterations } } );
  }
  else
    out.insert( QStringLiteral( "parameters" ), QJsonObject{} );
  return out;
}

} // namespace paleo::well_cluster
