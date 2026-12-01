// 层：数据
// services/curveexpressionplan.cpp — M4 冻结计划的建立、JSON 往返、摘要、校验与资源估算。
#include "curveexpressioncontract.h"
#include "petrophysatom_internal.h"

#include <QCryptographicHash>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <cmath>
#include <limits>

namespace paleo::curve_expr_atom
{
namespace
{

bool exactInteger( const QJsonValue &value, int minimum, int maximum, int *out )
{
  if( !value.isDouble() )
    return false;
  const double d = value.toDouble();
  if( !std::isfinite( d ) || std::floor( d ) != d || d < double( minimum ) || d > double( maximum ) )
    return false;
  *out = int( d );
  return true;
}

bool exactInt64( const QJsonValue &value, qint64 minimum, qint64 maximum, qint64 *out )
{
  if( !value.isDouble() )
    return false;
  const double d = value.toDouble();
  if( !std::isfinite( d ) || std::floor( d ) != d || d < double( minimum ) || d > double( maximum ) ||
      d > 9007199254740991.0 )
    return false;
  *out = qint64( d );
  return true;
}

QJsonObject windowJson( const CurveWindowSpec &w )
{
  return { { QStringLiteral( "input_ref" ), paleo::petrophys_atom::inputRefJson( w.ref ) },
           { QStringLiteral( "first_sample" ), QString::number( w.firstSample ) },
           { QStringLiteral( "sample_count" ), w.sampleCount } };
}

bool windowFromJson( const QJsonObject &json, const document::WellRef &well, CurveWindowSpec *out )
{
  static const QSet<QString> keys{ QStringLiteral( "input_ref" ), QStringLiteral( "first_sample" ),
                                   QStringLiteral( "sample_count" ) };
  if( json.size() != keys.size() )
    return false;
  for( const QString &k : keys )
    if( !json.contains( k ) )
      return false;
  if( !json.value( QStringLiteral( "input_ref" ) ).isObject() ||
      !paleo::petrophys_atom::parseInputRef( json.value( QStringLiteral( "input_ref" ) ).toObject(),
                                             well, &out->ref, nullptr ) )
    return false;
  if( !json.value( QStringLiteral( "first_sample" ) ).isString() ||
      !paleo::petrophys_atom::isDecimalId( json.value( QStringLiteral( "first_sample" ) ).toString(),
                                           &out->firstSample, true ) )
    return false;
  if( !exactInteger( json.value( QStringLiteral( "sample_count" ) ), 1, kMaxSamples, &out->sampleCount ) )
    return false;
  return out->firstSample >= 0 && out->firstSample <= out->ref.totalSamples &&
         qint64( out->sampleCount ) <= out->ref.totalSamples - out->firstSample;
}

bool checkedMul( qint64 a, qint64 b, qint64 *out )
{
  if( a < 0 || b < 0 )
    return false;
  if( a == 0 || b == 0 )
  {
    *out = 0;
    return true;
  }
  if( a > std::numeric_limits<qint64>::max() / b )
    return false;
  *out = a * b;
  return true;
}

bool checkedAdd( qint64 a, qint64 b, qint64 *out )
{
  if( a < 0 || b < 0 || a > std::numeric_limits<qint64>::max() - b )
    return false;
  *out = a + b;
  return true;
}

} // namespace

QStringList CurveExpressionPlan::variableAliases() const
{
  QStringList out;
  out.reserve( variables.size() );
  for( const FrozenVariablePlan &v : variables )
    out.append( v.alias );
  return out;
}

QString curveExpressionSnapshotRelativePath( const QString &sha256 )
{
  return QStringLiteral( ".paleo/capability-ops/curveexpr-snapshots/" ) + sha256 +
         QStringLiteral( "/snapshot.bin" );
}

QVariantMap estimateCurveExpressionResources( int uniqueChannelCount, int sampleCount,
                                              int astNodeCount, int usedVarCount, bool *ok )
{
  if( ok )
    *ok = false;
  if( uniqueChannelCount < 1 || uniqueChannelCount > kMaxVariables + 1 ||
      sampleCount < 1 || sampleCount > kMaxSamples ||
      astNodeCount < 1 || astNodeCount > kMaxAstNodes ||
      usedVarCount < 0 || usedVarCount > kMaxVariables )
    return {};

  qint64 nodeVisits = 0;
  if( !checkedMul( sampleCount, astNodeCount, &nodeVisits ) || nodeVisits > kMaxTotalNodeVisits )
    return {};

  // 每个唯一读取通道含 depths(8B) + values(8B) + raw/quality(<=16B) ≈ 32B/样点 + 元数据开销
  qint64 sdkPerChannel = 0;
  qint64 estimatedSdkBytes = 0;
  if( !checkedMul( sampleCount, 32, &sdkPerChannel ) ||
      !checkedMul( sdkPerChannel, uniqueChannelCount, &estimatedSdkBytes ) ||
      !checkedAdd( estimatedSdkBytes, qint64( uniqueChannelCount ) * 16384LL, &estimatedSdkBytes ) ||
      estimatedSdkBytes > kReadByteBudget )
    return {};

  // 快照：header(<=8 KiB) + mdM(8B) + usedVar * (values 8B + quality 1B + class 1B = 10B)
  qint64 perRowSnap = 8 + qint64( usedVarCount ) * 10;
  qint64 estimatedSnapshotBytes = 0;
  if( !checkedMul( sampleCount, perRowSnap, &estimatedSnapshotBytes ) ||
      !checkedAdd( estimatedSnapshotBytes, 8192, &estimatedSnapshotBytes ) ||
      estimatedSnapshotBytes > kMaxSnapshotBytes )
    return {};

  // 三端口：rows.bin (32 + 32*N) + expression.las (~64B/row + 1024B header) + qc.json (<=128 KiB)
  const qint64 estimatedRowsBytes = kRowsHeaderBytes + qint64( sampleCount ) * kRowsRecordBytes;
  const qint64 estimatedLasBytes = 1024 + qint64( sampleCount ) * 64;
  const qint64 estimatedOutputsBytes = estimatedRowsBytes + estimatedLasBytes + kMaxQcBytes;
  if( estimatedOutputsBytes > kMaxCombinedOutputBytes )
    return {};

  // 工作内存（快照缓冲 + 规范数组 + 结果数组 + LAS 文本 + 编码复制保守乘数 2×）
  qint64 workingMemoryBytes = 0;
  if( !checkedAdd( estimatedSdkBytes, estimatedSnapshotBytes, &workingMemoryBytes ) ||
      !checkedAdd( workingMemoryBytes, estimatedOutputsBytes, &workingMemoryBytes ) ||
      !checkedMul( workingMemoryBytes, 2, &workingMemoryBytes ) ||
      workingMemoryBytes > kMaxWorkingMemoryBytes )
    return {};

  if( ok )
    *ok = true;
  return { { QStringLiteral( "unique_channels" ), uniqueChannelCount },
           { QStringLiteral( "sample_count" ), sampleCount },
           { QStringLiteral( "ast_node_count" ), astNodeCount },
           { QStringLiteral( "estimated_node_visits" ), double( nodeVisits ) },
           { QStringLiteral( "max_total_node_visits" ), double( kMaxTotalNodeVisits ) },
           { QStringLiteral( "estimated_sdk_bytes" ), double( estimatedSdkBytes ) },
           { QStringLiteral( "read_byte_budget" ), double( kReadByteBudget ) },
           { QStringLiteral( "estimated_snapshot_bytes" ), double( estimatedSnapshotBytes ) },
           { QStringLiteral( "max_snapshot_bytes" ), double( kMaxSnapshotBytes ) },
           { QStringLiteral( "estimated_outputs_bytes" ), double( estimatedOutputsBytes ) },
           { QStringLiteral( "max_combined_output_bytes" ), double( kMaxCombinedOutputBytes ) },
           { QStringLiteral( "estimated_working_memory_bytes" ), double( workingMemoryBytes ) },
           { QStringLiteral( "max_working_memory_bytes" ), double( kMaxWorkingMemoryBytes ) },
           { QStringLiteral( "scope" ), QStringLiteral( "structural_checked_upper_bound_not_rss" ) } };
}

QString finalizeCurveExpressionPlan( const CurveExpressionRequest &request,
                                     CurveExpressionPlan *plan, CompileFailure *compileFailure )
{
  if( plan )
    *plan = CurveExpressionPlan{};
  if( request.phase != QLatin1String( "prepare" ) )
    return QStringLiteral( "curve_expression_phase_invalid" );

  QStringList declaredAliases;
  QHash<QString, CurveWindowSpec> byAlias;
  for( const VariableBindingSpec &v : request.variables )
  {
    declaredAliases.append( v.alias );
    byAlias.insert( v.alias, v.window );
  }

  CompiledProgram compiled;
  if( !compileCurveExpression( request.expression, declaredAliases, QString::fromLatin1( kCompilerVersion ),
                               &compiled, compileFailure ) )
    return compileFailure && !compileFailure->code.isEmpty()
               ? compileFailure->code
               : QStringLiteral( "curve_expression_syntax_error" );

  QSet<QString> uniqueKeys;
  const QString axisKey = QString::number( request.axis.ref.curveId ) + QLatin1Char( ':' ) +
                          QString::number( request.axis.firstSample );
  uniqueKeys.insert( axisKey );

  CurveExpressionPlan out;
  out.contractVersion = kContractVersion;
  out.implementationVersion = QString::fromLatin1( kImplementationVersion );
  out.compilerVersion = QString::fromLatin1( kCompilerVersion );
  out.inputNormalizationVersion = QString::fromLatin1( kInputNormalizationVersion );
  out.well = request.well;
  out.wellboreKey = request.axis.ref.wellboreKey;
  out.wellboreStatus = out.wellboreKey.isEmpty() ? QStringLiteral( "well_level" )
                                                 : QStringLiteral( "confirmed" );
  out.processed = request.processed;
  out.sampleCount = request.axis.sampleCount;
  out.expression = request.expression;
  out.astNodeCount = compiled.nodeCount;
  out.astMaxTreeDepth = compiled.maxTreeDepth;
  out.programDigest = compiled.programDigest;

  const auto axisUnit = paleo::petrophys_atom::resolveDepthUnit( request.axis.ref.depthUnit );
  out.axis.window = request.axis;
  out.axis.canonicalDepthUnit = QStringLiteral( "M" );
  out.axis.depthScaleToMetres = axisUnit.scale;

  // 按 compiler.usedVariables 首现序冻结变量槽位（0..7）。
  for( int slot = 0; slot < compiled.usedVariables.size(); ++slot )
  {
    const QString &alias = compiled.usedVariables.at( slot );
    const CurveWindowSpec w = byAlias.value( alias );
    const QString varKey = QString::number( w.ref.curveId ) + QLatin1Char( ':' ) +
                           QString::number( w.firstSample );
    uniqueKeys.insert( varKey );

    FrozenVariablePlan vp;
    vp.alias = alias;
    vp.slot = slot;
    vp.window = w;
    vp.canonicalDepthUnit = QStringLiteral( "M" );
    vp.depthScaleToMetres = paleo::petrophys_atom::resolveDepthUnit( w.ref.depthUnit ).scale;
    vp.reusedAxisRead = ( varKey == axisKey );
    out.variables.append( vp );
  }

  out.outputMnemonic = request.outputMnemonic;
  out.outputDescription = request.outputDescription;
  if( !request.outputUnitAnnotation.isEmpty() )
  {
    out.unitStatus = QString::fromLatin1( kUnitStatusCallerDeclaredUnverified );
    out.outputUnitAnnotation = request.outputUnitAnnotation;
  }
  else
  {
    out.unitStatus = QString::fromLatin1( kUnitStatusUnknown );
    out.outputUnitAnnotation.clear();
  }

  bool budgetOk = false;
  out.estimate = estimateCurveExpressionResources( int( uniqueKeys.size() ), out.sampleCount,
                                                   out.astNodeCount, out.variables.size(), &budgetOk );
  if( !budgetOk )
    return QStringLiteral( "curve_expression_work_budget_exceeded" );

  const QString err = validateCurveExpressionPlan( out, false );
  if( !err.isEmpty() )
    return err;
  if( plan )
    *plan = std::move( out );
  return {};
}

QString finalizeCurveExpressionPlan( const QJsonObject &arguments,
                                     CurveExpressionPlan *plan,
                                     CompileFailure *compileFailure, QString *field )
{
  CurveExpressionRequest request;
  const QString err = decodeCurveExpressionRequest( arguments, &request, compileFailure, field );
  if( !err.isEmpty() )
    return err;
  return finalizeCurveExpressionPlan( request, plan, compileFailure );
}

QJsonObject CurveExpressionPlan::toJson() const
{
  const bool materialized = !snapshotSha256.isEmpty();
  QJsonArray varsArr;
  for( const FrozenVariablePlan &v : variables )
  {
    QJsonObject obj{ { QStringLiteral( "alias" ), v.alias },
                     { QStringLiteral( "slot" ), v.slot },
                     { QStringLiteral( "window" ), windowJson( v.window ) },
                     { QStringLiteral( "curve_name" ), v.curveName },
                     { QStringLiteral( "canonical_depth_unit" ), v.canonicalDepthUnit },
                     { QStringLiteral( "depth_scale_to_metres" ), v.depthScaleToMetres },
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
                     { QStringLiteral( "finite_edited_count" ), double( v.finiteEditedCount ) } };
    varsArr.append( obj );
  }

  QJsonObject axisJson{ { QStringLiteral( "window" ), windowJson( axis.window ) },
                        { QStringLiteral( "curve_name" ), axis.curveName },
                        { QStringLiteral( "canonical_depth_unit" ), axis.canonicalDepthUnit },
                        { QStringLiteral( "depth_scale_to_metres" ), axis.depthScaleToMetres },
                        { QStringLiteral( "md_first_m" ), axis.mdFirstM },
                        { QStringLiteral( "md_last_m" ), axis.mdLastM },
                        { QStringLiteral( "axis_resolved" ), axis.axisResolved } };

  QJsonObject out{
      { QStringLiteral( "schema" ), QString::fromLatin1( kPlanSchema ) },
      { QStringLiteral( "contract_version" ), contractVersion },
      { QStringLiteral( "implementation_version" ), implementationVersion },
      { QStringLiteral( "compiler_version" ), compilerVersion },
      { QStringLiteral( "input_normalization_version" ), inputNormalizationVersion },
      { QStringLiteral( "well" ), document::wellRefJson( well ) },
      { QStringLiteral( "well_name" ), wellName },
      { QStringLiteral( "wellbore" ),
        QJsonObject{ { QStringLiteral( "status" ), wellboreStatus },
                     { QStringLiteral( "key" ), wellboreKey } } },
      { QStringLiteral( "processed" ), processed },
      { QStringLiteral( "sample_count" ), sampleCount },
      { QStringLiteral( "expression" ), expression },
      { QStringLiteral( "ast_node_count" ), astNodeCount },
      { QStringLiteral( "ast_max_tree_depth" ), astMaxTreeDepth },
      { QStringLiteral( "program_digest" ), programDigest },
      { QStringLiteral( "axis" ), axisJson },
      { QStringLiteral( "variables" ), varsArr },
      { QStringLiteral( "output" ),
        QJsonObject{ { QStringLiteral( "mnemonic" ), outputMnemonic },
                     { QStringLiteral( "description" ), outputDescription },
                     { QStringLiteral( "unit_status" ), unitStatus },
                     { QStringLiteral( "unit_annotation" ), outputUnitAnnotation },
                     { QStringLiteral( "dimensional_validation" ),
                       QString::fromLatin1( kDimensionalValidationNotPerformed ) } } },
      { QStringLiteral( "read_metrics" ), paleo::petrophys_atom::detail::scalarMapJson( readMetrics ) },
      { QStringLiteral( "estimate" ), paleo::petrophys_atom::detail::scalarMapJson( estimate ) } };

  if( materialized )
  {
    out.insert( QStringLiteral( "snapshot" ),
                QJsonObject{ { QStringLiteral( "path" ), snapshotPath },
                             { QStringLiteral( "sha256" ), snapshotSha256 },
                             { QStringLiteral( "bytes" ), double( snapshotBytes ) } } );
    out.insert( QStringLiteral( "sourceVerification" ),
                QJsonObject{ { QStringLiteral( "path" ), snapshotPath },
                             { QStringLiteral( "versionId" ), axis.window.ref.sourceVersionId } } );
  }
  return out;
}

bool CurveExpressionPlan::fromJson( const QJsonObject &json, CurveExpressionPlan *plan, QString *code )
{
  const auto fail = [plan, code]( const QString &value ) {
    if( plan )
      *plan = CurveExpressionPlan{};
    if( code )
      *code = value;
    return false;
  };
  *plan = CurveExpressionPlan{};
  if( code )
    code->clear();

  static const QSet<QString> required{
      QStringLiteral( "schema" ),
      QStringLiteral( "contract_version" ),
      QStringLiteral( "implementation_version" ),
      QStringLiteral( "compiler_version" ),
      QStringLiteral( "input_normalization_version" ),
      QStringLiteral( "well" ),
      QStringLiteral( "well_name" ),
      QStringLiteral( "wellbore" ),
      QStringLiteral( "processed" ),
      QStringLiteral( "sample_count" ),
      QStringLiteral( "expression" ),
      QStringLiteral( "ast_node_count" ),
      QStringLiteral( "ast_max_tree_depth" ),
      QStringLiteral( "program_digest" ),
      QStringLiteral( "axis" ),
      QStringLiteral( "variables" ),
      QStringLiteral( "output" ),
      QStringLiteral( "read_metrics" ),
      QStringLiteral( "estimate" ) };
  for( const QString &req : required )
    if( !json.contains( req ) )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  const bool materialized = json.contains( QStringLiteral( "snapshot" ) );
  if( materialized != json.contains( QStringLiteral( "sourceVerification" ) ) )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  for( auto it = json.constBegin(); it != json.constEnd(); ++it )
    if( !required.contains( it.key() ) && it.key() != QLatin1String( "snapshot" ) &&
        it.key() != QLatin1String( "sourceVerification" ) )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );

  if( json.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kPlanSchema ) ||
      !exactInteger( json.value( QStringLiteral( "contract_version" ) ), kContractVersion, kContractVersion,
                     &plan->contractVersion ) ||
      json.value( QStringLiteral( "implementation_version" ) ).toString() != QLatin1String( kImplementationVersion ) ||
      json.value( QStringLiteral( "compiler_version" ) ).toString() != QLatin1String( kCompilerVersion ) ||
      json.value( QStringLiteral( "input_normalization_version" ) ).toString() !=
          QLatin1String( kInputNormalizationVersion ) )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );

  const QJsonObject wellObj = json.value( QStringLiteral( "well" ) ).toObject();
  if( !json.value( QStringLiteral( "well" ) ).isObject() || !document::wellRefFromJson( wellObj, plan->well ) ||
      document::wellRefJson( plan->well ) != wellObj || !plan->well.modelAvailable )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );

  const QJsonValue wellNameVal = json.value( QStringLiteral( "well_name" ) );
  if( !wellNameVal.isString() )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  plan->wellName = wellNameVal.toString();

  const QJsonObject bore = json.value( QStringLiteral( "wellbore" ) ).toObject();
  if( !json.value( QStringLiteral( "wellbore" ) ).isObject() || bore.size() != 2 )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  plan->wellboreStatus = bore.value( QStringLiteral( "status" ) ).toString();
  plan->wellboreKey = bore.value( QStringLiteral( "key" ) ).toString();

  if( !json.value( QStringLiteral( "processed" ) ).isBool() ||
      !exactInteger( json.value( QStringLiteral( "sample_count" ) ), 1, kMaxSamples, &plan->sampleCount ) ||
      !json.value( QStringLiteral( "expression" ) ).isString() ||
      !exactInteger( json.value( QStringLiteral( "ast_node_count" ) ), 1, kMaxAstNodes, &plan->astNodeCount ) ||
      !exactInteger( json.value( QStringLiteral( "ast_max_tree_depth" ) ), 1, kMaxEvalTreeDepth,
                     &plan->astMaxTreeDepth ) )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  plan->processed = json.value( QStringLiteral( "processed" ) ).toBool();
  plan->expression = json.value( QStringLiteral( "expression" ) ).toString();
  plan->programDigest = json.value( QStringLiteral( "program_digest" ) ).toString();
  if( !paleo::petrophys_atom::detail::isHex64( plan->programDigest ) )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );

  const QJsonObject axisJson = json.value( QStringLiteral( "axis" ) ).toObject();
  if( !json.value( QStringLiteral( "axis" ) ).isObject() || axisJson.size() != 7 ||
      !axisJson.value( QStringLiteral( "window" ) ).isObject() ||
      !windowFromJson( axisJson.value( QStringLiteral( "window" ) ).toObject(), plan->well, &plan->axis.window ) ||
      !axisJson.value( QStringLiteral( "curve_name" ) ).isString() ||
      axisJson.value( QStringLiteral( "canonical_depth_unit" ) ).toString() != QLatin1String( "M" ) ||
      !axisJson.value( QStringLiteral( "depth_scale_to_metres" ) ).isDouble() ||
      !axisJson.value( QStringLiteral( "md_first_m" ) ).isDouble() ||
      !axisJson.value( QStringLiteral( "md_last_m" ) ).isDouble() ||
      !axisJson.value( QStringLiteral( "axis_resolved" ) ).isBool() )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  plan->axis.curveName = axisJson.value( QStringLiteral( "curve_name" ) ).toString();
  plan->axis.depthScaleToMetres = axisJson.value( QStringLiteral( "depth_scale_to_metres" ) ).toDouble();
  plan->axis.mdFirstM = axisJson.value( QStringLiteral( "md_first_m" ) ).toDouble();
  plan->axis.mdLastM = axisJson.value( QStringLiteral( "md_last_m" ) ).toDouble();
  plan->axis.axisResolved = axisJson.value( QStringLiteral( "axis_resolved" ) ).toBool();

  if( !json.value( QStringLiteral( "variables" ) ).isArray() )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  const QJsonArray varsArr = json.value( QStringLiteral( "variables" ) ).toArray();
  if( varsArr.size() > kMaxVariables )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  for( qsizetype i = 0; i < varsArr.size(); ++i )
  {
    if( !varsArr.at( i ).isObject() )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
    const QJsonObject obj = varsArr.at( i ).toObject();
    if( obj.size() != 18 || !obj.value( QStringLiteral( "alias" ) ).isString() ||
        !obj.value( QStringLiteral( "window" ) ).isObject() ||
        !obj.value( QStringLiteral( "curve_name" ) ).isString() ||
        obj.value( QStringLiteral( "canonical_depth_unit" ) ).toString() != QLatin1String( "M" ) ||
        !obj.value( QStringLiteral( "depth_scale_to_metres" ) ).isDouble() ||
        !obj.value( QStringLiteral( "reused_axis_read" ) ).isBool() )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
    FrozenVariablePlan vp;
    vp.alias = obj.value( QStringLiteral( "alias" ) ).toString();
    if( !exactInteger( obj.value( QStringLiteral( "slot" ) ), int( i ), int( i ), &vp.slot ) ||
        !windowFromJson( obj.value( QStringLiteral( "window" ) ).toObject(), plan->well, &vp.window ) )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
    vp.curveName = obj.value( QStringLiteral( "curve_name" ) ).toString();
    vp.depthScaleToMetres = obj.value( QStringLiteral( "depth_scale_to_metres" ) ).toDouble();
    vp.reusedAxisRead = obj.value( QStringLiteral( "reused_axis_read" ) ).toBool();
    if( !exactInt64( obj.value( QStringLiteral( "samples" ) ), 0, kMaxSamples, &vp.samples ) ||
        !exactInt64( obj.value( QStringLiteral( "finite_count" ) ), 0, kMaxSamples, &vp.finiteCount ) ||
        !exactInt64( obj.value( QStringLiteral( "missing_count" ) ), 0, kMaxSamples, &vp.missingCount ) ||
        !exactInt64( obj.value( QStringLiteral( "source_null_count" ) ), 0, kMaxSamples, &vp.sourceNullCount ) ||
        !exactInt64( obj.value( QStringLiteral( "source_nan_count" ) ), 0, kMaxSamples, &vp.sourceNanCount ) ||
        !exactInt64( obj.value( QStringLiteral( "source_pos_inf_count" ) ), 0, kMaxSamples, &vp.sourcePosInfCount ) ||
        !exactInt64( obj.value( QStringLiteral( "source_neg_inf_count" ) ), 0, kMaxSamples, &vp.sourceNegInfCount ) ||
        !exactInt64( obj.value( QStringLiteral( "threshold_anomaly_count" ) ), 0, kMaxSamples, &vp.thresholdAnomalyCount ) ||
        !exactInt64( obj.value( QStringLiteral( "edited_count" ) ), 0, kMaxSamples, &vp.editedCount ) ||
        !exactInt64( obj.value( QStringLiteral( "finite_threshold_anomaly_count" ) ), 0, kMaxSamples,
                     &vp.finiteThresholdAnomalyCount ) ||
        !exactInt64( obj.value( QStringLiteral( "finite_edited_count" ) ), 0, kMaxSamples, &vp.finiteEditedCount ) )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
    plan->variables.append( vp );
  }

  const QJsonObject outJson = json.value( QStringLiteral( "output" ) ).toObject();
  if( !json.value( QStringLiteral( "output" ) ).isObject() || outJson.size() != 5 ||
      !outJson.value( QStringLiteral( "mnemonic" ) ).isString() ||
      !outJson.value( QStringLiteral( "description" ) ).isString() ||
      !outJson.value( QStringLiteral( "unit_status" ) ).isString() ||
      !outJson.value( QStringLiteral( "unit_annotation" ) ).isString() ||
      outJson.value( QStringLiteral( "dimensional_validation" ) ).toString() !=
          QLatin1String( kDimensionalValidationNotPerformed ) )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  plan->outputMnemonic = outJson.value( QStringLiteral( "mnemonic" ) ).toString();
  plan->outputDescription = outJson.value( QStringLiteral( "description" ) ).toString();
  plan->unitStatus = outJson.value( QStringLiteral( "unit_status" ) ).toString();
  plan->outputUnitAnnotation = outJson.value( QStringLiteral( "unit_annotation" ) ).toString();

  if( !paleo::petrophys_atom::detail::scalarMap( json.value( QStringLiteral( "read_metrics" ) ), &plan->readMetrics ) ||
      !paleo::petrophys_atom::detail::scalarMap( json.value( QStringLiteral( "estimate" ) ), &plan->estimate ) )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );

  if( materialized )
  {
    const QJsonObject snap = json.value( QStringLiteral( "snapshot" ) ).toObject();
    const QJsonObject ver = json.value( QStringLiteral( "sourceVerification" ) ).toObject();
    if( !json.value( QStringLiteral( "snapshot" ) ).isObject() || snap.size() != 3 ||
        !json.value( QStringLiteral( "sourceVerification" ) ).isObject() || ver.size() != 2 )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
    plan->snapshotPath = snap.value( QStringLiteral( "path" ) ).toString();
    plan->snapshotSha256 = snap.value( QStringLiteral( "sha256" ) ).toString();
    if( !exactInt64( snap.value( QStringLiteral( "bytes" ) ), 1, kMaxSnapshotBytes, &plan->snapshotBytes ) )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
    if( ver.value( QStringLiteral( "path" ) ).toString() != plan->snapshotPath ||
        ver.value( QStringLiteral( "versionId" ) ).toString() != plan->axis.window.ref.sourceVersionId )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  }

  const QString err = validateCurveExpressionPlan( *plan, materialized );
  if( !err.isEmpty() )
    return fail( err );
  return true;
}

QString validateCurveExpressionPlan( const CurveExpressionPlan &plan, bool materialized )
{
  const auto fail = []( const QString &c ) { return c; };
  if( plan.contractVersion != kContractVersion ||
      plan.implementationVersion != QLatin1String( kImplementationVersion ) ||
      plan.compilerVersion != QLatin1String( kCompilerVersion ) ||
      plan.inputNormalizationVersion != QLatin1String( kInputNormalizationVersion ) ||
      !plan.well.modelAvailable || plan.sampleCount < 1 || plan.sampleCount > kMaxSamples ||
      plan.axis.window.sampleCount != plan.sampleCount )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );

  if( plan.wellboreStatus == QLatin1String( "well_level" ) )
  {
    if( !plan.wellboreKey.isEmpty() || !plan.axis.window.ref.wellboreKey.isEmpty() )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  }
  else if( plan.wellboreStatus == QLatin1String( "confirmed" ) )
  {
    if( !document::validWellboreKey( plan.wellboreKey ) ||
        plan.axis.window.ref.wellboreKey != plan.wellboreKey )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  }
  else
  {
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  }

  if( !isValidOutputMnemonic( plan.outputMnemonic ) ||
      !isSingleLineBoundedText( plan.outputDescription, kMaxTextLength, true ) )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  if( plan.unitStatus == QLatin1String( kUnitStatusUnknown ) )
  {
    if( !plan.outputUnitAnnotation.isEmpty() )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  }
  else if( plan.unitStatus == QLatin1String( kUnitStatusCallerDeclaredUnverified ) )
  {
    if( !isDeclaredNonUnknownText( plan.outputUnitAnnotation, kMaxUnitAnnotationLength ) )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  }
  else
  {
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
  }

  if( plan.variables.size() > kMaxVariables )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );

  QStringList aliases;
  for( int i = 0; i < plan.variables.size(); ++i )
  {
    const FrozenVariablePlan &v = plan.variables.at( i );
    if( v.slot != i || v.window.sampleCount != plan.sampleCount ||
        v.window.ref.wellboreKey != plan.wellboreKey ||
        paleo::petrophys_atom::normalizeUnit( v.window.ref.depthReference ) !=
            paleo::petrophys_atom::normalizeUnit( plan.axis.window.ref.depthReference ) )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
    aliases.append( v.alias );
  }

  CompiledProgram compiled;
  CompileFailure diag;
  if( !compileCurveExpression( plan.expression, aliases, plan.compilerVersion, &compiled, &diag ) ||
      compiled.nodeCount != plan.astNodeCount || compiled.maxTreeDepth != plan.astMaxTreeDepth ||
      compiled.usedVariables != aliases || compiled.programDigest != plan.programDigest )
    return fail( QStringLiteral( "curve_expression_invalid_plan" ) );

  if( qint64( plan.sampleCount ) * qint64( plan.astNodeCount ) > kMaxTotalNodeVisits )
    return fail( QStringLiteral( "curve_expression_work_budget_exceeded" ) );

  if( materialized )
  {
    if( !paleo::petrophys_atom::detail::plainText( plan.wellName, kMaxTextLength ) ||
        !paleo::petrophys_atom::detail::plainText( plan.axis.curveName, kMaxTextLength ) ||
        !plan.axis.axisResolved || !std::isfinite( plan.axis.mdFirstM ) ||
        !std::isfinite( plan.axis.mdLastM ) ||
        ( plan.sampleCount > 1 && !( plan.axis.mdLastM > plan.axis.mdFirstM ) ) ||
        !paleo::petrophys_atom::detail::isHex64( plan.snapshotSha256 ) ||
        plan.snapshotPath != curveExpressionSnapshotRelativePath( plan.snapshotSha256 ) ||
        plan.snapshotBytes <= 0 || plan.snapshotBytes > kMaxSnapshotBytes )
      return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
    for( const FrozenVariablePlan &v : plan.variables )
    {
      if( !paleo::petrophys_atom::detail::plainText( v.curveName, kMaxTextLength ) ||
          v.samples != plan.sampleCount ||
          v.finiteCount + v.missingCount != v.samples ||
          v.sourceNullCount + v.sourceNanCount + v.sourcePosInfCount + v.sourceNegInfCount !=
              v.missingCount )
        return fail( QStringLiteral( "curve_expression_invalid_plan" ) );
    }
  }
  return {};
}

QString curveExpressionPlanDigest( const CurveExpressionPlan &plan )
{
  QJsonObject json = plan.toJson();
  json.remove( QStringLiteral( "snapshot" ) );
  json.remove( QStringLiteral( "sourceVerification" ) );
  return QString::fromLatin1(
      QCryptographicHash::hash( QJsonDocument( json ).toJson( QJsonDocument::Compact ),
                                QCryptographicHash::Sha256 )
          .toHex() );
}

QJsonObject curveExpressionPlanFacts( const CurveExpressionPlan &plan )
{
  QJsonArray vars;
  for( const FrozenVariablePlan &v : plan.variables )
  {
    vars.append( QJsonObject{
        { QStringLiteral( "alias" ), v.alias },
        { QStringLiteral( "slot" ), v.slot },
        { QStringLiteral( "curve_name" ), v.curveName },
        { QStringLiteral( "curve_id" ), QString::number( v.window.ref.curveId ) },
        { QStringLiteral( "log_set_id" ), QString::number( v.window.ref.logSetId ) },
        { QStringLiteral( "source_id" ), QString::number( v.window.ref.source.sourceId ) },
        { QStringLiteral( "source_version_id" ), v.window.ref.sourceVersionId },
        { QStringLiteral( "first_sample" ), QString::number( v.window.firstSample ) },
        { QStringLiteral( "sample_count" ), v.window.sampleCount },
        { QStringLiteral( "declared_unit" ), v.window.ref.unit },
        { QStringLiteral( "declared_depth_unit" ), v.window.ref.depthUnit },
        { QStringLiteral( "depth_reference" ), v.window.ref.depthReference },
        { QStringLiteral( "reused_axis_read" ), v.reusedAxisRead },
        { QStringLiteral( "finite_count" ), double( v.finiteCount ) },
        { QStringLiteral( "missing_count" ), double( v.missingCount ) },
        { QStringLiteral( "source_null_count" ), double( v.sourceNullCount ) },
        { QStringLiteral( "source_nan_count" ), double( v.sourceNanCount ) },
        { QStringLiteral( "source_pos_inf_count" ), double( v.sourcePosInfCount ) },
        { QStringLiteral( "source_neg_inf_count" ), double( v.sourceNegInfCount ) } } );
  }

  return {
      { QStringLiteral( "schema" ), QString::fromLatin1( kPlanFactsSchema ) },
      { QStringLiteral( "contract_version" ), plan.contractVersion },
      { QStringLiteral( "compiler_version" ), plan.compilerVersion },
      { QStringLiteral( "input_normalization_version" ), plan.inputNormalizationVersion },
      { QStringLiteral( "materialized" ), !plan.snapshotSha256.isEmpty() },
      { QStringLiteral( "well_name" ), plan.wellName },
      { QStringLiteral( "wellbore" ),
        QJsonObject{ { QStringLiteral( "status" ), plan.wellboreStatus },
                     { QStringLiteral( "key" ), plan.wellboreKey } } },
      { QStringLiteral( "processed" ), plan.processed },
      { QStringLiteral( "sample_count" ), plan.sampleCount },
      { QStringLiteral( "expression" ), plan.expression },
      { QStringLiteral( "ast_node_count" ), plan.astNodeCount },
      { QStringLiteral( "ast_max_tree_depth" ), plan.astMaxTreeDepth },
      { QStringLiteral( "program_digest" ), plan.programDigest },
      { QStringLiteral( "axis" ),
        QJsonObject{ { QStringLiteral( "curve_name" ), plan.axis.curveName },
                     { QStringLiteral( "curve_id" ), QString::number( plan.axis.window.ref.curveId ) },
                     { QStringLiteral( "source_version_id" ), plan.axis.window.ref.sourceVersionId },
                     { QStringLiteral( "first_sample" ), QString::number( plan.axis.window.firstSample ) },
                     { QStringLiteral( "sample_count" ), plan.axis.window.sampleCount },
                     { QStringLiteral( "declared_depth_unit" ), plan.axis.window.ref.depthUnit },
                     { QStringLiteral( "depth_reference" ), plan.axis.window.ref.depthReference },
                     { QStringLiteral( "canonical_depth_unit" ), plan.axis.canonicalDepthUnit },
                     { QStringLiteral( "md_first_m" ), plan.axis.mdFirstM },
                     { QStringLiteral( "md_last_m" ), plan.axis.mdLastM } } },
      { QStringLiteral( "variables" ), vars },
      { QStringLiteral( "output" ),
        QJsonObject{ { QStringLiteral( "mnemonic" ), plan.outputMnemonic },
                     { QStringLiteral( "description" ), plan.outputDescription },
                     { QStringLiteral( "unit_status" ), plan.unitStatus },
                     { QStringLiteral( "unit_annotation" ), plan.outputUnitAnnotation },
                     { QStringLiteral( "dimensional_validation" ),
                       QString::fromLatin1( kDimensionalValidationNotPerformed ) },
                     { QStringLiteral( "las_unit" ), QString() } } },
      { QStringLiteral( "evaluation_semantics" ),
        QJsonObject{ { QStringLiteral( "eager_all_ast_branches" ), true },
                     { QStringLiteral( "where_selects_return_value_unselected_branch_still_evaluated" ), true },
                     { QStringLiteral( "three_valued_logic_non_short_circuiting" ), true },
                     { QStringLiteral( "unit_conversion_performed" ), false },
                     { QStringLiteral( "resampling_or_interpolation_performed" ), false } } },
      { QStringLiteral( "read_metrics" ), paleo::petrophys_atom::detail::scalarMapJson( plan.readMetrics ) },
      { QStringLiteral( "estimate" ), paleo::petrophys_atom::detail::scalarMapJson( plan.estimate ) } };
}

} // namespace paleo::curve_expr_atom
