// 层：数据
// services/curveexpressioncontract.cpp — M4 请求解码与纯值标识/单位/窗口校验。
#include "curveexpressioncontract.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <cmath>
#include <limits>

namespace paleo::curve_expr_atom
{
namespace
{

bool strictNativeInteger( const QJsonValue &value, double minimum, double maximum, int *out = nullptr )
{
  if( !value.isDouble() )
    return false;
  const double d = value.toDouble();
  if( !std::isfinite( d ) || std::floor( d ) != d || d < minimum || d > maximum )
    return false;
  if( out )
    *out = static_cast<int>( d );
  return true;
}

bool unknownUnitWord( const QString &text )
{
  static const QSet<QString> words{ QStringLiteral( "unknown" ),     QStringLiteral( "unspecified" ),
                                    QStringLiteral( "undefined" ),   QStringLiteral( "?" ),
                                    QStringLiteral( "n/a" ),         QStringLiteral( "na" ) };
  const QString norm = paleo::petrophys_atom::normalizeUnit( text ).toCaseFolded();
  return norm.isEmpty() || words.contains( norm );
}

QString decodeCurveWindow( const QJsonObject &obj, const document::WellRef &well, bool requireAlias,
                           QString *aliasOut, CurveWindowSpec *out, QString *fieldPrefix )
{
  const auto fail = []( const QString &code ) { return code; };
  const QSet<QString> allowed =
      requireAlias ? QSet<QString>{ QStringLiteral( "alias" ), QStringLiteral( "input_ref" ),
                                    QStringLiteral( "first_sample" ), QStringLiteral( "sample_count" ) }
                   : QSet<QString>{ QStringLiteral( "input_ref" ), QStringLiteral( "first_sample" ),
                                    QStringLiteral( "sample_count" ) };
  for( auto it = obj.constBegin(); it != obj.constEnd(); ++it )
  {
    if( !allowed.contains( it.key() ) )
    {
      if( fieldPrefix )
        *fieldPrefix += QLatin1Char( '.' ) + it.key();
      return fail( QStringLiteral( "curve_expression_invalid_window" ) );
    }
  }
  for( const QString &req : allowed )
  {
    if( !obj.contains( req ) )
    {
      if( fieldPrefix )
        *fieldPrefix += QLatin1Char( '.' ) + req;
      return fail( QStringLiteral( "curve_expression_required_inputs" ) );
    }
  }
  if( requireAlias )
  {
    const QJsonValue aliasVal = obj.value( QStringLiteral( "alias" ) );
    QString aliasCode;
    if( !aliasVal.isString() || !isValidAlias( aliasVal.toString(), &aliasCode ) )
    {
      if( fieldPrefix )
        *fieldPrefix += QStringLiteral( ".alias" );
      return fail( aliasCode.isEmpty() ? QStringLiteral( "curve_expression_alias_invalid" ) : aliasCode );
    }
    *aliasOut = aliasVal.toString();
  }

  const QJsonValue refVal = obj.value( QStringLiteral( "input_ref" ) );
  QString refCode;
  if( !refVal.isObject() ||
      !paleo::petrophys_atom::parseInputRef( refVal.toObject(), well, &out->ref, &refCode ) )
  {
    if( fieldPrefix )
      *fieldPrefix += QStringLiteral( ".input_ref" );
    if( refCode == QLatin1String( "petrophysics_well_mismatch" ) )
      return fail( QStringLiteral( "curve_expression_well_mismatch" ) );
    return fail( QStringLiteral( "curve_expression_input_ref_invalid" ) );
  }

  const QJsonValue firstVal = obj.value( QStringLiteral( "first_sample" ) );
  if( !firstVal.isString() || !paleo::petrophys_atom::isDecimalId( firstVal.toString(), &out->firstSample, true ) )
  {
    if( fieldPrefix )
      *fieldPrefix += QStringLiteral( ".first_sample" );
    return fail( QStringLiteral( "curve_expression_invalid_first_sample" ) );
  }

  if( !strictNativeInteger( obj.value( QStringLiteral( "sample_count" ) ), 1.0, double( kMaxSamples ),
                            &out->sampleCount ) )
  {
    if( fieldPrefix )
      *fieldPrefix += QStringLiteral( ".sample_count" );
    return fail( QStringLiteral( "curve_expression_invalid_sample_count" ) );
  }

  // 防溢出：先判断 firstSample <= totalSamples，再以差值比较 sampleCount。
  if( out->firstSample < 0 || out->firstSample > out->ref.totalSamples ||
      qint64( out->sampleCount ) > out->ref.totalSamples - out->firstSample )
  {
    if( fieldPrefix )
      *fieldPrefix += QStringLiteral( ".sample_count" );
    return fail( QStringLiteral( "curve_expression_window_out_of_range" ) );
  }

  // 公开 input_ref 必须具备充分的声明语义（值单位、MD 类型、m/ft 单位、MD 起算面）。
  if( !isDeclaredNonUnknownText( out->ref.unit, kMaxUnitAnnotationLength ) )
    return fail( QStringLiteral( "curve_expression_semantics_required" ) );
  if( out->ref.depthType != QLatin1String( "MD" ) )
    return fail( QStringLiteral( "curve_expression_depth_unsupported" ) );
  const auto depthUnit = paleo::petrophys_atom::resolveDepthUnit( out->ref.depthUnit );
  if( depthUnit.family != paleo::petrophys_atom::UnitFamily::DepthMetre &&
      depthUnit.family != paleo::petrophys_atom::UnitFamily::DepthFoot )
    return fail( QStringLiteral( "curve_expression_depth_unit_unsupported" ) );
  if( !isDeclaredNonUnknownText( out->ref.depthReference, kMaxUnitAnnotationLength ) )
    return fail( QStringLiteral( "curve_expression_depth_reference_required" ) );

  return {};
}

} // namespace

bool hasAuthorityOverrideKey( const QJsonObject &arguments )
{
  for( const char *key : { "actor", "approved", "caller_scope", "authorization",
                           "path", "file_path", "output_path", "handler" } )
    if( arguments.contains( QLatin1String( key ) ) )
      return true;
  return false;
}

bool isValidOutputMnemonic( const QString &mnemonic )
{
  if( mnemonic.isEmpty() || mnemonic.size() > kMaxMnemonicLength )
    return false;
  const QChar first = mnemonic.at( 0 );
  if( !( ( first >= 'A' && first <= 'Z' ) || ( first >= 'a' && first <= 'z' ) ) )
    return false;
  for( const QChar c : mnemonic )
    if( !( ( c >= 'A' && c <= 'Z' ) || ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) ||
           c == QLatin1Char( '_' ) ) )
      return false;
  if( mnemonic.compare( QLatin1String( "DEPT" ), Qt::CaseInsensitive ) == 0 ||
      mnemonic.compare( QLatin1String( "VALID" ), Qt::CaseInsensitive ) == 0 )
    return false;
  return true;
}

bool isSingleLineBoundedText( const QString &text, int maximum, bool allowEmpty )
{
  if( text.isEmpty() )
    return allowEmpty;
  if( text.toUtf8().size() > maximum || text.trimmed() != text )
    return false;
  for( const QChar c : text )
    if( c.unicode() < 0x20 || c.unicode() == 0x7f )
      return false;
  return true;
}

bool isDeclaredNonUnknownText( const QString &text, int maximum )
{
  return isSingleLineBoundedText( text, maximum, false ) && !unknownUnitWord( text );
}

QString decodeCurveExpressionRequest( const QJsonObject &arguments, CurveExpressionRequest *request,
                                      CompileFailure *compileFailure, QString *field )
{
  if( request )
    *request = CurveExpressionRequest{};
  if( compileFailure )
    *compileFailure = CompileFailure{};
  if( field )
    field->clear();

  const auto fail = [field]( const QString &code, const QString &fld = {} ) {
    if( field && !fld.isEmpty() )
      *field = fld;
    return code;
  };

  if( hasAuthorityOverrideKey( arguments ) )
    return fail( QStringLiteral( "untrusted_authority" ) );

  static const QSet<QString> allowedTop{ QStringLiteral( "client_request_id" ),
                                         QStringLiteral( "publish_intent" ),
                                         QStringLiteral( "inputs" ),
                                         QStringLiteral( "parameters" ),
                                         QStringLiteral( "contract_version" ),
                                         QStringLiteral( "binding_mode" ) };
  for( auto it = arguments.constBegin(); it != arguments.constEnd(); ++it )
    if( !allowedTop.contains( it.key() ) )
      return fail( QStringLiteral( "unsupported_argument" ), it.key() );

  if( arguments.contains( QStringLiteral( "client_request_id" ) ) )
  {
    const QJsonValue reqId = arguments.value( QStringLiteral( "client_request_id" ) );
    if( !reqId.isString() || !isSingleLineBoundedText( reqId.toString(), kMaxTextLength, false ) )
      return fail( QStringLiteral( "invalid_client_request_id" ), QStringLiteral( "client_request_id" ) );
  }

  if( arguments.contains( QStringLiteral( "contract_version" ) ) )
  {
    int ver = 0;
    if( !strictNativeInteger( arguments.value( QStringLiteral( "contract_version" ) ), 1.0,
                              double( std::numeric_limits<int>::max() ), &ver ) )
      return fail( QStringLiteral( "contract_version_invalid" ), QStringLiteral( "contract_version" ) );
    if( ver != kContractVersion )
      return fail( QStringLiteral( "unsupported_version" ), QStringLiteral( "contract_version" ) );
  }

  if( arguments.contains( QStringLiteral( "binding_mode" ) ) )
  {
    const QJsonValue mode = arguments.value( QStringLiteral( "binding_mode" ) );
    if( !mode.isString() || mode.toString() != QLatin1String( "pinned-value" ) )
      return fail( QStringLiteral( "binding_mode_unsupported_in_v1" ), QStringLiteral( "binding_mode" ) );
  }

  const QJsonValue intentVal = arguments.value( QStringLiteral( "publish_intent" ) );
  if( !intentVal.isString() )
    return fail( QStringLiteral( "curve_expression_phase_invalid" ), QStringLiteral( "publish_intent" ) );
  const QString phase = intentVal.toString();
  if( phase != QLatin1String( "prepare" ) && phase != QLatin1String( "compute-only" ) &&
      phase != QLatin1String( "publish" ) )
    return fail( QStringLiteral( "curve_expression_phase_invalid" ), QStringLiteral( "publish_intent" ) );

  const QJsonValue inputsVal = arguments.value( QStringLiteral( "inputs" ) );
  if( !inputsVal.isObject() )
    return fail( QStringLiteral( "curve_expression_required_inputs" ), QStringLiteral( "inputs" ) );
  const QJsonObject inputs = inputsVal.toObject();
  const QJsonValue paramsVal = arguments.value( QStringLiteral( "parameters" ) );

  CurveExpressionRequest out;
  out.phase = phase;

  if( phase != QLatin1String( "prepare" ) )
  {
    if( inputs.size() != 1 || !inputs.contains( QStringLiteral( "source_operation_id" ) ) )
      return fail( QStringLiteral( "curve_expression_source_operation_required" ),
                   QStringLiteral( "inputs.source_operation_id" ) );
    const QJsonValue src = inputs.value( QStringLiteral( "source_operation_id" ) );
    if( !src.isString() || !paleo::petrophys_atom::isOpaqueId( src.toString() ) )
      return fail( QStringLiteral( "curve_expression_source_operation_required" ),
                   QStringLiteral( "inputs.source_operation_id" ) );
    if( !paramsVal.isUndefined() && ( !paramsVal.isObject() || !paramsVal.toObject().isEmpty() ) )
      return fail( QStringLiteral( "curve_expression_parameters_not_inheritable" ),
                   QStringLiteral( "parameters" ) );
    out.sourceOperationId = src.toString();
    if( request )
      *request = std::move( out );
    return {};
  }

  // ---- prepare 阶段：严格闭合输入与参数 ----
  static const QSet<QString> allowedPrepareInputs{ QStringLiteral( "well_ref" ),
                                                   QStringLiteral( "axis" ),
                                                   QStringLiteral( "variables" ),
                                                   QStringLiteral( "processed" ) };
  for( auto it = inputs.constBegin(); it != inputs.constEnd(); ++it )
    if( !allowedPrepareInputs.contains( it.key() ) )
      return fail( QStringLiteral( "curve_expression_invalid_inputs" ), QStringLiteral( "inputs." ) + it.key() );

  if( !inputs.value( QStringLiteral( "well_ref" ) ).isObject() )
    return fail( QStringLiteral( "curve_expression_well_ref_invalid" ), QStringLiteral( "inputs.well_ref" ) );
  const QJsonObject wellObj = inputs.value( QStringLiteral( "well_ref" ) ).toObject();
  if( !document::wellRefFromJson( wellObj, out.well ) || document::wellRefJson( out.well ) != wellObj ||
      !out.well.modelAvailable )
    return fail( QStringLiteral( "curve_expression_well_ref_invalid" ), QStringLiteral( "inputs.well_ref" ) );

  if( !inputs.value( QStringLiteral( "processed" ) ).isBool() )
    return fail( QStringLiteral( "curve_expression_required_inputs" ), QStringLiteral( "inputs.processed" ) );
  out.processed = inputs.value( QStringLiteral( "processed" ) ).toBool();

  if( !inputs.value( QStringLiteral( "axis" ) ).isObject() )
    return fail( QStringLiteral( "curve_expression_required_inputs" ), QStringLiteral( "inputs.axis" ) );
  QString axisField = QStringLiteral( "inputs.axis" );
  const QString axisErr =
      decodeCurveWindow( inputs.value( QStringLiteral( "axis" ) ).toObject(), out.well, false,
                         nullptr, &out.axis, &axisField );
  if( !axisErr.isEmpty() )
    return fail( axisErr, axisField );

  QSet<QString> seenAliases;
  QStringList declaredAliases;
  if( inputs.contains( QStringLiteral( "variables" ) ) )
  {
    const QJsonValue varsVal = inputs.value( QStringLiteral( "variables" ) );
    if( !varsVal.isArray() )
      return fail( QStringLiteral( "curve_expression_invalid_variables" ), QStringLiteral( "inputs.variables" ) );
    const QJsonArray varsArr = varsVal.toArray();
    if( varsArr.size() > kMaxVariables )
      return fail( QStringLiteral( "curve_expression_too_many_variables" ), QStringLiteral( "inputs.variables" ) );
    for( qsizetype i = 0; i < varsArr.size(); ++i )
    {
      QString varField = QStringLiteral( "inputs.variables[%1]" ).arg( i );
      if( !varsArr.at( i ).isObject() )
        return fail( QStringLiteral( "curve_expression_invalid_variables" ), varField );
      VariableBindingSpec binding;
      const QString varErr = decodeCurveWindow( varsArr.at( i ).toObject(), out.well, true,
                                                &binding.alias, &binding.window, &varField );
      if( !varErr.isEmpty() )
        return fail( varErr, varField );
      if( seenAliases.contains( binding.alias ) )
        return fail( QStringLiteral( "curve_expression_duplicate_alias" ), varField );
      if( binding.window.sampleCount != out.axis.sampleCount )
        return fail( QStringLiteral( "curve_expression_window_length_mismatch" ), varField );
      if( paleo::petrophys_atom::normalizeUnit( binding.window.ref.depthReference ) !=
          paleo::petrophys_atom::normalizeUnit( out.axis.ref.depthReference ) )
        return fail( QStringLiteral( "curve_expression_depth_reference_mismatch" ), varField );
      seenAliases.insert( binding.alias );
      declaredAliases.append( binding.alias );
      out.variables.append( binding );
    }
  }

  // 井支一致性：axis 与所有变量要么全为 well-level（wellbore_key 全空），要么全属同一 wellbore_key。
  QSet<QString> bores;
  bool allKeyed = !out.axis.ref.wellboreKey.isEmpty();
  if( allKeyed )
    bores.insert( out.axis.ref.wellboreKey );
  for( const VariableBindingSpec &v : out.variables )
  {
    allKeyed = allKeyed && !v.window.ref.wellboreKey.isEmpty();
    if( !v.window.ref.wellboreKey.isEmpty() )
      bores.insert( v.window.ref.wellboreKey );
  }
  if( bores.size() > 1 || ( !bores.isEmpty() && !allKeyed ) )
    return fail( QStringLiteral( "curve_expression_wellbore_mismatch" ), QStringLiteral( "inputs.variables" ) );

  // ---- parameters 校验 ----
  if( !paramsVal.isObject() )
    return fail( QStringLiteral( "curve_expression_required_parameters" ), QStringLiteral( "parameters" ) );
  const QJsonObject params = paramsVal.toObject();
  static const QSet<QString> allowedParams{ QString::fromLatin1( key::kExpression ),
                                            QString::fromLatin1( key::kOutputMnemonic ),
                                            QString::fromLatin1( key::kOutputDescription ),
                                            QString::fromLatin1( key::kOutputUnitAnnotation ) };
  for( auto it = params.constBegin(); it != params.constEnd(); ++it )
    if( !allowedParams.contains( it.key() ) )
      return fail( QStringLiteral( "curve_expression_param_invalid" ), QStringLiteral( "parameters." ) + it.key() );

  const QJsonValue exprVal = params.value( QString::fromLatin1( key::kExpression ) );
  if( !exprVal.isString() )
    return fail( QStringLiteral( "curve_expression_param_invalid" ), QStringLiteral( "parameters.EXPRESSION" ) );
  out.expression = exprVal.toString();

  const QJsonValue mnemVal = params.value( QString::fromLatin1( key::kOutputMnemonic ) );
  if( !mnemVal.isString() || !isValidOutputMnemonic( mnemVal.toString() ) )
    return fail( QStringLiteral( "curve_expression_invalid_mnemonic" ),
                 QStringLiteral( "parameters.OUTPUT_MNEMONIC" ) );
  out.outputMnemonic = mnemVal.toString();

  if( params.contains( QString::fromLatin1( key::kOutputDescription ) ) )
  {
    const QJsonValue descVal = params.value( QString::fromLatin1( key::kOutputDescription ) );
    if( !descVal.isString() || !isSingleLineBoundedText( descVal.toString(), kMaxTextLength, false ) )
      return fail( QStringLiteral( "curve_expression_param_invalid" ),
                   QStringLiteral( "parameters.OUTPUT_DESCRIPTION" ) );
    out.outputDescription = descVal.toString();
  }

  if( params.contains( QString::fromLatin1( key::kOutputUnitAnnotation ) ) )
  {
    const QJsonValue unitVal = params.value( QString::fromLatin1( key::kOutputUnitAnnotation ) );
    if( !unitVal.isString() ||
        !isDeclaredNonUnknownText( unitVal.toString(), kMaxUnitAnnotationLength ) )
      return fail( QStringLiteral( "curve_expression_param_invalid" ),
                   QStringLiteral( "parameters.OUTPUT_UNIT_ANNOTATION" ) );
    out.outputUnitAnnotation = unitVal.toString();
  }

  // 在任何 Catalog/SDK I/O 之前执行受限编译 + 绑定完整性 + 工作量预检。
  CompiledProgram compiled;
  CompileFailure localDiag;
  if( !compileCurveExpression( out.expression, declaredAliases, QString::fromLatin1( kCompilerVersion ),
                               &compiled, &localDiag ) )
  {
    if( compileFailure )
      *compileFailure = localDiag;
    return fail( localDiag.code, QStringLiteral( "parameters.EXPRESSION" ) );
  }

  QSet<QString> uniqueKeys;
  uniqueKeys.insert( QString::number( out.axis.ref.curveId ) + QLatin1Char( ':' ) +
                     QString::number( out.axis.firstSample ) );
  for( const VariableBindingSpec &v : out.variables )
    uniqueKeys.insert( QString::number( v.window.ref.curveId ) + QLatin1Char( ':' ) +
                       QString::number( v.window.firstSample ) );
  bool budgetOk = false;
  estimateCurveExpressionResources( int( uniqueKeys.size() ), out.axis.sampleCount,
                                    compiled.nodeCount, compiled.usedVariables.size(), &budgetOk );
  if( !budgetOk )
    return fail( QStringLiteral( "curve_expression_work_budget_exceeded" ), QStringLiteral( "parameters.EXPRESSION" ) );

  if( request )
    *request = std::move( out );
  return {};
}

QString decodeCurveExpressionReadRequest( const QJsonObject &arguments,
                                          CurveExpressionReadRequest *request, QString *field )
{
  if( request )
    *request = CurveExpressionReadRequest{};
  if( field )
    field->clear();

  const auto fail = [field]( const QString &code, const QString &fld = {} ) {
    if( field && !fld.isEmpty() )
      *field = fld;
    return code;
  };

  if( hasAuthorityOverrideKey( arguments ) )
    return fail( QStringLiteral( "untrusted_authority" ) );

  static const QSet<QString> allowed{ QStringLiteral( "operation_id" ), QStringLiteral( "view" ),
                                      QStringLiteral( "first_row" ),    QStringLiteral( "row_count" ),
                                      QStringLiteral( "cursor" ) };
  for( auto it = arguments.constBegin(); it != arguments.constEnd(); ++it )
    if( !allowed.contains( it.key() ) )
      return fail( QStringLiteral( "curve_expression_read_invalid_argument" ), it.key() );

  const QJsonValue opVal = arguments.value( QStringLiteral( "operation_id" ) );
  if( !opVal.isString() || !paleo::petrophys_atom::isOpaqueId( opVal.toString() ) )
    return fail( QStringLiteral( "invalid_operation_id" ), QStringLiteral( "operation_id" ) );

  CurveExpressionReadRequest out;
  out.operationId = opVal.toString();

  if( arguments.contains( QStringLiteral( "view" ) ) )
  {
    const QJsonValue viewVal = arguments.value( QStringLiteral( "view" ) );
    if( !viewVal.isString() )
      return fail( QStringLiteral( "curve_expression_read_invalid_argument" ), QStringLiteral( "view" ) );
    const QString v = viewVal.toString();
    if( v != QLatin1String( "summary" ) && v != QLatin1String( "recipe" ) &&
        v != QLatin1String( "samples" ) )
      return fail( QStringLiteral( "curve_expression_read_invalid_argument" ), QStringLiteral( "view" ) );
    out.view = v;
  }

  if( arguments.contains( QStringLiteral( "cursor" ) ) )
  {
    if( out.view == QLatin1String( "summary" ) )
      return fail( QStringLiteral( "curve_expression_read_invalid_argument" ), QStringLiteral( "cursor" ) );
    const QJsonValue curVal = arguments.value( QStringLiteral( "cursor" ) );
    if( !curVal.isString() || !isSingleLineBoundedText( curVal.toString(), 2048, false ) )
      return fail( QStringLiteral( "invalid_cursor" ), QStringLiteral( "cursor" ) );
    if( arguments.contains( QStringLiteral( "first_row" ) ) )
      return fail( QStringLiteral( "curve_expression_read_invalid_argument" ), QStringLiteral( "first_row" ) );
    out.cursor = curVal.toString();
  }
  else if( arguments.contains( QStringLiteral( "first_row" ) ) )
  {
    if( out.view != QLatin1String( "samples" ) )
      return fail( QStringLiteral( "curve_expression_read_invalid_argument" ), QStringLiteral( "first_row" ) );
    if( !strictNativeInteger( arguments.value( QStringLiteral( "first_row" ) ), 0.0,
                              double( kMaxSamples - 1 ), &out.firstRow ) )
      return fail( QStringLiteral( "curve_expression_read_invalid_argument" ), QStringLiteral( "first_row" ) );
  }

  if( arguments.contains( QStringLiteral( "row_count" ) ) )
  {
    if( out.view != QLatin1String( "samples" ) )
      return fail( QStringLiteral( "curve_expression_read_invalid_argument" ), QStringLiteral( "row_count" ) );
    if( !strictNativeInteger( arguments.value( QStringLiteral( "row_count" ) ), 1.0,
                              double( kMaxReadRows ), &out.rowCount ) )
      return fail( QStringLiteral( "curve_expression_read_invalid_argument" ), QStringLiteral( "row_count" ) );
    out.hasRowCount = true;
  }

  if( request )
    *request = std::move( out );
  return {};
}

} // namespace paleo::curve_expr_atom
