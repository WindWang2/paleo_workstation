// 层：数据
// services/curveexpressionresult.cpp — M4 的三端口生成与 roundtrip 校验实现。
#include "curveexpressionresult.h"
#include "domain/wellnumeric.h"
#include "io/lasdoc.h"
#include "io/lasparser.h"
#include "io/laswriter.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>

namespace paleo::curve_expr_atom
{
namespace
{

constexpr quint64 kCanonicalQuietNanBits = 0x7ff8000000000000ULL;

double round6( double value )
{
  return std::isnan( value ) ? std::numeric_limits<double>::quiet_NaN()
                             : QString::number( value, 'f', kLasValuePrecision ).toDouble();
}

QJsonValue jsonFiniteOrNull( double value )
{
  return std::isfinite( value ) ? QJsonValue( value ) : QJsonValue( QJsonValue::Null );
}

QString sha256Hex( QByteArrayView bytes )
{
  return QString::fromLatin1( QCryptographicHash::hash( bytes, QCryptographicHash::Sha256 ).toHex() );
}

void appendU16( QByteArray *out, quint16 v )
{
  const quint16 le = qToLittleEndian( v );
  out->append( reinterpret_cast<const char *>( &le ), 2 );
}

void appendU32( QByteArray *out, quint32 v )
{
  const quint32 le = qToLittleEndian( v );
  out->append( reinterpret_cast<const char *>( &le ), 4 );
}

void appendU64( QByteArray *out, quint64 v )
{
  const quint64 le = qToLittleEndian( v );
  out->append( reinterpret_cast<const char *>( &le ), 8 );
}

void appendF64Raw( QByteArray *out, double v, NumericStatus status )
{
  quint64 bits = 0;
  if( status == NumericStatus::NaN )
    bits = kCanonicalQuietNanBits;
  else
    std::memcpy( &bits, &v, sizeof( bits ) );
  const quint64 le = qToLittleEndian<quint64>( bits );
  out->append( reinterpret_cast<const char *>( &le ), 8 );
}

bool writeBinaryChecked( const QString &path, const QByteArray &bytes, QString *shaOut, qint64 *lenOut )
{
  QSaveFile file( path );
  if( !file.open( QIODevice::WriteOnly ) || file.write( bytes ) != bytes.size() || !file.commit() )
    return false;
  QFile readBack( path );
  if( !readBack.open( QIODevice::ReadOnly ) )
    return false;
  const QByteArray actual = readBack.readAll();
  if( actual != bytes )
    return false;
  *shaOut = sha256Hex( actual );
  *lenOut = actual.size();
  return true;
}

QString verifyWrittenLas( const QString &lasPath, const CurveExpressionPlan &plan,
                          const QVector<double> &roundedMdM, const QVector<double> &results,
                          const QVector<NumericStatus> &statuses, const QVector<double> &validFlags,
                          double *maxRoundtripAbsError )
{
  const auto invalid = [] { return QStringLiteral( "curve_expression_output_invalid" ); };
  QStringList names;
  QList<LasCurve> curves;
  QString err;
  if( !LasParser::parse( lasPath, names, curves, &err ) )
    return invalid();
  if( names.size() != 3 || curves.size() != 3 || names.at( 0 ) != QLatin1String( "DEPT" ) ||
      names.at( 1 ).compare( plan.outputMnemonic, Qt::CaseInsensitive ) != 0 ||
      names.at( 2 ) != QLatin1String( "VALID" ) )
    return invalid();
  const LasCurve &depth = curves.at( 0 );
  const LasCurve &val = curves.at( 1 );
  const LasCurve &valid = curves.at( 2 );
  if( depth.unit != QLatin1String( "M" ) || !val.unit.isEmpty() || !valid.unit.isEmpty() )
    return invalid();
  const int n = plan.sampleCount;
  if( depth.values.size() != n || val.values.size() != n || valid.values.size() != n )
    return invalid();

  double maxDiff = 0.0;
  for( int i = 0; i < n; ++i )
  {
    if( !( depth.values.at( i ) == roundedMdM.at( i ) ) )
      return invalid();
    if( !( valid.values.at( i ) == validFlags.at( i ) ) )
      return invalid();
    if( statuses.at( i ) == NumericStatus::Finite )
    {
      const double expected = round6( results.at( i ) );
      if( !( val.values.at( i ) == expected ) )
        return invalid();
      maxDiff = std::max( maxDiff, std::abs( val.values.at( i ) - results.at( i ) ) );
    }
    else
    {
      if( !std::isnan( val.values.at( i ) ) || valid.values.at( i ) != 0.0 )
        return invalid();
    }
  }
  *maxRoundtripAbsError = maxDiff;
  return {};
}

} // namespace

QString computeCurveExpression( const CurveExpressionPlan &plan,
                                const FrozenExpressionSnapshot &snapshot,
                                const QString &privateDir, const QString &operationId,
                                const BudgetCallbacks &budget,
                                const std::function<bool()> &cancelled, ComputeResult *out )
{
  *out = ComputeResult{};
  const auto fail = [out]( const QString &code ) {
    out->ok = false;
    out->code = code;
    return code;
  };
  const auto stopped = [&] { return cancelled && cancelled(); };

  if( privateDir.isEmpty() || !paleo::petrophys_atom::isOpaqueId( operationId ) )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  const QString planErr = validateCurveExpressionPlan( plan, true );
  if( !planErr.isEmpty() )
    return fail( planErr );

  const int n = plan.sampleCount;
  const int varCount = plan.variables.size();
  if( snapshot.mdM.size() != n || snapshot.variables.size() != varCount )
    return fail( QStringLiteral( "curve_expression_snapshot_unavailable" ) );
  for( const FrozenVariableData &var : snapshot.variables )
  {
    if( var.normalizedValues.size() != n || var.quality.size() != n || var.valueClass.size() != n )
      return fail( QStringLiteral( "curve_expression_snapshot_unavailable" ) );
  }
  if( stopped() )
    return fail( QStringLiteral( "cancelled" ) );

  const qint64 workingReserve =
      qint64( plan.estimate.value( QStringLiteral( "estimated_working_memory_bytes" ) ).toDouble() );
  BudgetGuard memGuard( budget );
  if( !memGuard.reserve( workingReserve > 0 ? workingReserve : 1024 * 1024, kMaxWorkingMemoryBytes ) )
    return fail( QStringLiteral( "curve_expression_work_budget_exceeded" ) );

  // 严格重编译并核对规范程序摘要（不信任未验证字节码，不按新版本静默重解释旧计划）。
  CompiledProgram program;
  CompileFailure compileFail;
  if( !compileCurveExpression( plan.expression, plan.variableAliases(), plan.compilerVersion,
                               &program, &compileFail ) )
    return fail( compileFail.code.isEmpty() ? QStringLiteral( "curve_expression_invalid_plan" )
                                            : compileFail.code );
  if( program.nodeCount != plan.astNodeCount || program.maxTreeDepth != plan.astMaxTreeDepth ||
      program.usedVariables != plan.variableAliases() || program.programDigest != plan.programDigest )
    return fail( QStringLiteral( "curve_expression_result_mismatch" ) );

  QVector<const double *> slotArrays;
  slotArrays.reserve( varCount );
  for( const FrozenVariableData &var : snapshot.variables )
    slotArrays.append( var.normalizedValues.constData() );

  QVector<double> evalResults;
  ChunkEvalReport evalReport;
  const QString evalErr =
      evaluateCurveExpressionChunked( program, n, slotArrays, kMaxTotalNodeVisits, cancelled,
                                      &evalResults, &evalReport );
  if( !evalErr.isEmpty() )
    return fail( evalErr );

  // 统计输出分类 + 输入缺测位图 + 有限统计量（无专家阈值，±0.0 归 finite）。
  QVector<NumericStatus> statuses( n );
  QVector<quint16> masks( n );
  QVector<double> validFlags( n );
  int finiteCnt = 0;
  int nanCnt = 0;
  int posInfCnt = 0;
  int negInfCnt = 0;
  int rowsWithInputMissing = 0;
  int rowsInputMissingFiniteOut = 0;
  double minV = 0.0;
  double maxV = 0.0;
  double meanV = 0.0;
  double m2 = 0.0;

  for( int i = 0; i < n; ++i )
  {
    quint16 mask = 0;
    for( int s = 0; s < varCount; ++s )
      if( snapshot.variables.at( s ).valueClass.at( i ) != quint8( SourceValueClass::Finite ) )
        mask |= quint16( 1U << s );
    masks[i] = mask;
    if( mask != 0 )
      ++rowsWithInputMissing;

    const double v = evalResults.at( i );
    if( std::isnan( v ) )
    {
      statuses[i] = NumericStatus::NaN;
      validFlags[i] = 0.0;
      ++nanCnt;
    }
    else if( std::isinf( v ) )
    {
      if( v > 0.0 )
      {
        statuses[i] = NumericStatus::PosInf;
        ++posInfCnt;
      }
      else
      {
        statuses[i] = NumericStatus::NegInf;
        ++negInfCnt;
      }
      validFlags[i] = 0.0;
    }
    else
    {
      statuses[i] = NumericStatus::Finite;
      validFlags[i] = 1.0;
      ++finiteCnt;
      if( mask != 0 )
        ++rowsInputMissingFiniteOut;
      if( finiteCnt == 1 )
      {
        minV = v;
        maxV = v;
        meanV = v;
      }
      else
      {
        minV = std::min( minV, v );
        maxV = std::max( maxV, v );
        const double delta = v - meanV;
        meanV += delta / double( finiteCnt );
        m2 += delta * ( v - meanV );
      }
    }
  }

  if( finiteCnt == 0 )
    return fail( QStringLiteral( "expression_no_finite_output" ) );

  const double stddevV = finiteCnt >= 2 ? std::sqrt( m2 / double( finiteCnt - 1 ) )
                                        : std::numeric_limits<double>::quiet_NaN();

  // 写出前先检查 LAS 精度边界与 NULL token 碰撞，绝不悄悄吞掉有效值或折叠 MD。
  QVector<double> roundedMdM( n );
  const double lasNull = paleo::wellnumeric::kLasDefaultNull;
  for( int i = 0; i < n; ++i )
  {
    roundedMdM[i] = round6( snapshot.mdM.at( i ) );
    if( !std::isfinite( roundedMdM[i] ) || ( i > 0 && !( roundedMdM[i] > roundedMdM[i - 1] ) ) )
      return fail( QStringLiteral( "curve_expression_las_md_precision_loss" ) );
    if( statuses.at( i ) == NumericStatus::Finite && round6( evalResults.at( i ) ) == lasNull )
      return fail( QStringLiteral( "curve_expression_las_null_collision" ) );
  }

  const QDir dir( privateDir );
  if( !dir.exists() && !QDir().mkpath( privateDir ) )
    return fail( QStringLiteral( "curve_expression_output_write_failed" ) );

  const QString lasPath = dir.filePath( QLatin1String( kOutputFileName ) );
  const QString rowsPath = dir.filePath( QLatin1String( kRowsFileName ) );
  const QString qcPath = dir.filePath( QLatin1String( kQcFileName ) );
  const auto cleanup = [&] {
    QFile::remove( lasPath );
    QFile::remove( rowsPath );
    QFile::remove( qcPath );
  };

  if( stopped() )
    return fail( QStringLiteral( "cancelled" ) );

  // 1) 写 ROWS（32B LE header + N*32B LE rows）
  const qint64 rowsBytesCount = kRowsHeaderBytes + qint64( n ) * kRowsRecordBytes;
  if( rowsBytesCount > kMaxCombinedOutputBytes )
    return fail( QStringLiteral( "curve_expression_output_budget_exceeded" ) );

  QByteArray rowsRaw;
  rowsRaw.reserve( qsizetype( rowsBytesCount ) );
  rowsRaw.append( kRowsMagic, 8 );
  appendU32( &rowsRaw, kRowsFormatVersion );
  appendU32( &rowsRaw, quint32( kRowsRecordBytes ) );
  appendU64( &rowsRaw, quint64( n ) );
  appendU32( &rowsRaw, quint32( varCount ) );
  appendU32( &rowsRaw, 0 );
  for( int i = 0; i < n; ++i )
  {
    appendU64( &rowsRaw, quint64( i ) );
    appendF64Raw( &rowsRaw, snapshot.mdM.at( i ), NumericStatus::Finite );
    appendF64Raw( &rowsRaw, evalResults.at( i ), statuses.at( i ) );
    appendU32( &rowsRaw, quint32( statuses.at( i ) ) );
    appendU16( &rowsRaw, masks.at( i ) );
    appendU16( &rowsRaw, 0 );
  }
  QString rowsSha;
  qint64 rowsBytesWritten = 0;
  if( !writeBinaryChecked( rowsPath, rowsRaw, &rowsSha, &rowsBytesWritten ) ||
      rowsBytesWritten != rowsBytesCount )
  {
    cleanup();
    return fail( QStringLiteral( "curve_expression_output_write_failed" ) );
  }

  if( stopped() )
  {
    cleanup();
    return fail( QStringLiteral( "cancelled" ) );
  }

  // 2) 写 OUTPUT（expression.las：DEPT(m) + 结果道(unit="") + VALID）并反读复核
  QString lasDescr = plan.outputDescription.isEmpty() ? plan.expression.left( 128 ) : plan.outputDescription;
  if( plan.unitStatus == QLatin1String( kUnitStatusCallerDeclaredUnverified ) )
    lasDescr += QStringLiteral( " [caller_declared_unverified: %1; dimensional_validation=not_performed]" )
                    .arg( plan.outputUnitAnnotation );
  lasDescr.replace( QLatin1Char( '\r' ), QLatin1Char( ' ' ) );
  lasDescr.replace( QLatin1Char( '\n' ), QLatin1Char( ' ' ) );

  QString wellLabel = plan.wellName;
  wellLabel.replace( QLatin1Char( '\r' ), QLatin1Char( ' ' ) );
  wellLabel.replace( QLatin1Char( '\n' ), QLatin1Char( ' ' ) );

  const QList<LasCurve> lasCurves{
      { QStringLiteral( "DEPT" ), QStringLiteral( "M" ),
        QStringLiteral( "Measured depth (MD); reference: %1" ).arg( plan.axis.window.ref.depthReference ),
        roundedMdM },
      { plan.outputMnemonic, QString(), lasDescr, evalResults },
      { QStringLiteral( "VALID" ), QString(),
        QStringLiteral( "1=finite result, 0=non-finite (NaN/+Inf/-Inf)" ), validFlags } };
  LasWriteOptions lasOpt;
  lasOpt.wellName = wellLabel;
  lasOpt.valuePrecision = kLasValuePrecision;
  lasOpt.nullToken = lasNull;

  QString lasErr;
  if( !LasWriter::writeLasFile( lasPath, lasCurves, lasOpt, &lasErr ) )
  {
    cleanup();
    return fail( QStringLiteral( "curve_expression_output_write_failed" ) );
  }

  double maxRoundtripAbsError = 0.0;
  const QString roundtripErr = verifyWrittenLas( lasPath, plan, roundedMdM, evalResults, statuses,
                                                 validFlags, &maxRoundtripAbsError );
  if( !roundtripErr.isEmpty() )
  {
    cleanup();
    return fail( roundtripErr );
  }

  QFile lasFile( lasPath );
  if( !lasFile.open( QIODevice::ReadOnly ) )
  {
    cleanup();
    return fail( QStringLiteral( "curve_expression_output_write_failed" ) );
  }
  const QByteArray lasBytes = lasFile.read( kMaxCombinedOutputBytes + 1 );
  if( lasBytes.isEmpty() || lasBytes.size() + rowsBytesWritten > kMaxCombinedOutputBytes )
  {
    cleanup();
    return fail( QStringLiteral( "curve_expression_output_budget_exceeded" ) );
  }
  const QString outputSha = sha256Hex( lasBytes );

  if( stopped() )
  {
    cleanup();
    return fail( QStringLiteral( "cancelled" ) );
  }

  // 3) 写 QC.json（完整配方、统计、LAS 往返差及 OUTPUT/ROWS 长度摘要；不自哈希 QC）
  QJsonArray varsQc;
  for( const FrozenVariablePlan &v : plan.variables )
  {
    varsQc.append( QJsonObject{
        { QStringLiteral( "alias" ), v.alias },
        { QStringLiteral( "slot" ), v.slot },
        { QStringLiteral( "curve_name" ), v.curveName },
        { QStringLiteral( "declared_unit" ), v.window.ref.unit },
        { QStringLiteral( "source_id" ), QString::number( v.window.ref.source.sourceId ) },
        { QStringLiteral( "source_version_id" ), v.window.ref.sourceVersionId },
        { QStringLiteral( "log_set_id" ), QString::number( v.window.ref.logSetId ) },
        { QStringLiteral( "curve_id" ), QString::number( v.window.ref.curveId ) },
        { QStringLiteral( "first_sample" ), QString::number( v.window.firstSample ) },
        { QStringLiteral( "sample_count" ), v.window.sampleCount },
        { QStringLiteral( "declared_depth_unit" ), v.window.ref.depthUnit },
        { QStringLiteral( "depth_reference" ), v.window.ref.depthReference },
        { QStringLiteral( "reused_axis_read" ), v.reusedAxisRead },
        { QStringLiteral( "samples" ), double( v.samples ) },
        { QStringLiteral( "finite_count" ), double( v.finiteCount ) },
        { QStringLiteral( "missing_count" ), double( v.missingCount ) },
        { QStringLiteral( "source_null_count" ), double( v.sourceNullCount ) },
        { QStringLiteral( "source_nan_count" ), double( v.sourceNanCount ) },
        { QStringLiteral( "source_pos_inf_count" ), double( v.sourcePosInfCount ) },
        { QStringLiteral( "source_neg_inf_count" ), double( v.sourceNegInfCount ) },
        { QStringLiteral( "threshold_anomaly_count" ), double( v.thresholdAnomalyCount ) },
        { QStringLiteral( "edited_count" ), double( v.editedCount ) },
        { QStringLiteral( "finite_threshold_anomaly_count" ), double( v.finiteThresholdAnomalyCount ) },
        { QStringLiteral( "finite_edited_count" ), double( v.finiteEditedCount ) } } );
  }

  const QJsonObject qcObj{
      { QStringLiteral( "schema" ), QString::fromLatin1( kQcSchema ) },
      { QStringLiteral( "capability_id" ), QString::fromLatin1( kCapabilityId ) },
      { QStringLiteral( "contract_version" ), plan.contractVersion },
      { QStringLiteral( "implementation_version" ), plan.implementationVersion },
      { QStringLiteral( "compiler_version" ), plan.compilerVersion },
      { QStringLiteral( "input_normalization_version" ), plan.inputNormalizationVersion },
      { QStringLiteral( "operation_id" ), operationId },
      { QStringLiteral( "program_digest" ), plan.programDigest },
      { QStringLiteral( "plan_digest" ), curveExpressionPlanDigest( plan ) },
      { QStringLiteral( "snapshot_sha256" ), plan.snapshotSha256 },
      { QStringLiteral( "expression" ), plan.expression },
      { QStringLiteral( "ast_node_count" ), plan.astNodeCount },
      { QStringLiteral( "ast_max_tree_depth" ), plan.astMaxTreeDepth },
      { QStringLiteral( "well" ),
        QJsonObject{ { QStringLiteral( "catalog_entity_id" ), plan.well.catalogEntityId },
                     { QStringLiteral( "model_well_id" ), QString::number( plan.well.modelWellId ) },
                     { QStringLiteral( "name" ), plan.wellName },
                     { QStringLiteral( "model_store_identity" ), plan.well.modelStoreIdentity },
                     { QStringLiteral( "model_generation" ), plan.well.modelGeneration },
                     { QStringLiteral( "model_head" ), QString::number( plan.well.queryHead ) } } },
      { QStringLiteral( "wellbore" ),
        QJsonObject{ { QStringLiteral( "status" ), plan.wellboreStatus },
                     { QStringLiteral( "key" ), plan.wellboreKey } } },
      { QStringLiteral( "axis" ),
        QJsonObject{ { QStringLiteral( "curve_name" ), plan.axis.curveName },
                     { QStringLiteral( "curve_id" ), QString::number( plan.axis.window.ref.curveId ) },
                     { QStringLiteral( "log_set_id" ), QString::number( plan.axis.window.ref.logSetId ) },
                     { QStringLiteral( "source_id" ), QString::number( plan.axis.window.ref.source.sourceId ) },
                     { QStringLiteral( "source_version_id" ), plan.axis.window.ref.sourceVersionId },
                     { QStringLiteral( "first_sample" ), QString::number( plan.axis.window.firstSample ) },
                     { QStringLiteral( "sample_count" ), plan.axis.window.sampleCount },
                     { QStringLiteral( "processed" ), plan.processed },
                     { QStringLiteral( "depth_type" ), QStringLiteral( "MD" ) },
                     { QStringLiteral( "declared_depth_unit" ), plan.axis.window.ref.depthUnit },
                     { QStringLiteral( "depth_reference" ), plan.axis.window.ref.depthReference },
                     { QStringLiteral( "canonical_depth_unit" ), plan.axis.canonicalDepthUnit },
                     { QStringLiteral( "md_first_m" ), plan.axis.mdFirstM },
                     { QStringLiteral( "md_last_m" ), plan.axis.mdLastM },
                     { QStringLiteral( "unit_scope" ),
                       QStringLiteral( "declared_md_window_not_stratigraphic_unit" ) } } },
      { QStringLiteral( "variables" ), varsQc },
      { QStringLiteral( "evaluation_semantics" ),
        QJsonObject{ { QStringLiteral( "eager_all_ast_branches" ), true },
                     { QStringLiteral( "where_selects_return_value_unselected_branch_still_evaluated" ), true },
                     { QStringLiteral( "three_valued_logic_non_short_circuiting" ), true },
                     { QStringLiteral( "unit_conversion_performed" ), false },
                     { QStringLiteral( "resampling_or_interpolation_performed" ), false } } },
      { QStringLiteral( "unit_honesty" ),
        QJsonObject{ { QStringLiteral( "output_mnemonic" ), plan.outputMnemonic },
                     { QStringLiteral( "unit_status" ), plan.unitStatus },
                     { QStringLiteral( "unit_annotation" ), plan.outputUnitAnnotation },
                     { QStringLiteral( "dimensional_validation" ),
                       QString::fromLatin1( kDimensionalValidationNotPerformed ) },
                     { QStringLiteral( "las_authoritative_unit" ), QString() } } },
      { QStringLiteral( "output" ),
        QJsonObject{ { QStringLiteral( "samples" ), n },
                     { QStringLiteral( "finite" ), finiteCnt },
                     { QStringLiteral( "nan" ), nanCnt },
                     { QStringLiteral( "pos_inf" ), posInfCnt },
                     { QStringLiteral( "neg_inf" ), negInfCnt },
                     { QStringLiteral( "non_finite" ), nanCnt + posInfCnt + negInfCnt },
                     { QStringLiteral( "rows_with_input_missing" ), rowsWithInputMissing },
                     { QStringLiteral( "rows_with_input_missing_and_finite_output" ), rowsInputMissingFiniteOut },
                     { QStringLiteral( "min" ), minV },
                     { QStringLiteral( "max" ), maxV },
                     { QStringLiteral( "mean" ), jsonFiniteOrNull( meanV ) },
                     { QStringLiteral( "stddev" ), jsonFiniteOrNull( stddevV ) },
                     { QStringLiteral( "input_missing_mask_note" ),
                       QStringLiteral( "Bit b indicates bound variable slot b was source-missing/non-finite; "
                                       "it does not diagnose causal origin of non-finite output." ) } } },
      { QStringLiteral( "las_encoding" ),
        QJsonObject{ { QStringLiteral( "value_precision" ), kLasValuePrecision },
                     { QStringLiteral( "null_token" ), lasNull },
                     { QStringLiteral( "step_header_is_nominal_only" ), true },
                     { QStringLiteral( "max_roundtrip_abs_error" ), maxRoundtripAbsError },
                     { QStringLiteral( "precision_note" ),
                       QStringLiteral( "LAS text values are quantized to 6 decimal places and map NaN/+Inf/-Inf "
                                       "to NULL with VALID=0; rows.bin preserves IEEE-754 f64 categories." ) } } },
      { QStringLiteral( "budget_and_cancellation" ),
        QJsonObject{ { QStringLiteral( "chunks_completed" ), evalReport.chunksCompleted },
                     { QStringLiteral( "chunk_rows" ), kChunkRows },
                     { QStringLiteral( "node_visits_executed" ), double( evalReport.nodeVisitsExecuted ) },
                     { QStringLiteral( "max_total_node_visits" ), double( kMaxTotalNodeVisits ) },
                     { QStringLiteral( "cancellation_granularity" ),
                       QStringLiteral( "chunk_boundary_cooperative_not_hard_preemption" ) } } },
      { QStringLiteral( "ports" ),
        QJsonArray{ QJsonObject{ { QStringLiteral( "port_id" ), QString::fromLatin1( kOutputPort ) },
                                 { QStringLiteral( "byte_size" ), QString::number( lasBytes.size() ) },
                                 { QStringLiteral( "sha256" ), outputSha } },
                    QJsonObject{ { QStringLiteral( "port_id" ), QString::fromLatin1( kRowsPort ) },
                                 { QStringLiteral( "byte_size" ), QString::number( rowsBytesWritten ) },
                                 { QStringLiteral( "sha256" ), rowsSha } } } } };

  const QByteArray qcBytes = QJsonDocument( qcObj ).toJson( QJsonDocument::Compact );
  if( qcBytes.isEmpty() || qcBytes.size() > kMaxQcBytes )
  {
    cleanup();
    return fail( QStringLiteral( "curve_expression_qc_budget_exceeded" ) );
  }
  if( lasBytes.size() + rowsBytesWritten + qcBytes.size() > kMaxCombinedOutputBytes )
  {
    cleanup();
    return fail( QStringLiteral( "curve_expression_output_budget_exceeded" ) );
  }

  QString qcSha;
  qint64 qcBytesWritten = 0;
  if( !writeBinaryChecked( qcPath, qcBytes, &qcSha, &qcBytesWritten ) )
  {
    cleanup();
    return fail( QStringLiteral( "curve_expression_output_write_failed" ) );
  }

  out->ok = true;
  out->code = QStringLiteral( "ok" );
  out->lasPath = lasPath;
  out->rowsPath = rowsPath;
  out->qcPath = qcPath;
  out->outputSha256 = outputSha;
  out->rowsSha256 = rowsSha;
  out->qcSha256 = qcSha;
  out->outputBytes = lasBytes.size();
  out->rowsBytes = rowsBytesWritten;
  out->qcBytes = qcBytesWritten;
  out->finiteCount = finiteCnt;
  out->nanCount = nanCnt;
  out->posInfCount = posInfCnt;
  out->negInfCount = negInfCnt;
  out->summary = {
      { QStringLiteral( "output_mnemonic" ), plan.outputMnemonic },
      { QStringLiteral( "unit_status" ), plan.unitStatus },
      { QStringLiteral( "dimensional_validation" ), QString::fromLatin1( kDimensionalValidationNotPerformed ) },
      { QStringLiteral( "samples" ), n },
      { QStringLiteral( "finite" ), finiteCnt },
      { QStringLiteral( "nan" ), nanCnt },
      { QStringLiteral( "pos_inf" ), posInfCnt },
      { QStringLiteral( "neg_inf" ), negInfCnt },
      { QStringLiteral( "rows_with_input_missing_and_finite_output" ), rowsInputMissingFiniteOut },
      { QStringLiteral( "md_first_m" ), plan.axis.mdFirstM },
      { QStringLiteral( "md_last_m" ), plan.axis.mdLastM },
      { QStringLiteral( "program_digest" ), plan.programDigest },
      { QStringLiteral( "chunks_completed" ), evalReport.chunksCompleted },
      { QStringLiteral( "node_visits_executed" ), double( evalReport.nodeVisitsExecuted ) },
      { QStringLiteral( "max_las_roundtrip_abs_error" ), maxRoundtripAbsError } };
  return {};
}

QVariantMap curveExpressionPortExtra( const CurveExpressionPlan &plan, const ComputeResult &result,
                                      const QString &portId )
{
  const QString kind = portId == QLatin1String( kOutputPort )
                           ? QStringLiteral( "agent_result_curve_expression_las" )
                           : ( portId == QLatin1String( kRowsPort )
                                   ? QStringLiteral( "agent_result_curve_expression_rows" )
                                   : QStringLiteral( "agent_result_curve_expression_qc" ) );
  QVariantMap extra{
      { QStringLiteral( "kind" ), kind },
      { QStringLiteral( "capability_id" ), QString::fromLatin1( kCapabilityId ) },
      { QStringLiteral( "contract_version" ), kContractVersion },
      { QStringLiteral( "port_id" ), portId },
      { QStringLiteral( "well_entity_id" ), plan.well.catalogEntityId },
      { QStringLiteral( "wellbore_status" ), plan.wellboreStatus },
      { QStringLiteral( "output_mnemonic" ), plan.outputMnemonic },
      { QStringLiteral( "unit_status" ), plan.unitStatus },
      { QStringLiteral( "dimensional_validation" ), QString::fromLatin1( kDimensionalValidationNotPerformed ) },
      { QStringLiteral( "program_digest" ), plan.programDigest },
      { QStringLiteral( "samples" ), plan.sampleCount },
      { QStringLiteral( "finite" ), result.finiteCount },
      { QStringLiteral( "md_first_m" ), plan.axis.mdFirstM },
      { QStringLiteral( "md_last_m" ), plan.axis.mdLastM } };
  if( !plan.wellboreKey.isEmpty() )
    extra.insert( QStringLiteral( "wellbore_key" ), plan.wellboreKey );
  if( !plan.outputUnitAnnotation.isEmpty() )
    extra.insert( QStringLiteral( "unit_annotation" ), plan.outputUnitAnnotation );
  return extra;
}

} // namespace paleo::curve_expr_atom
