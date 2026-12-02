// 层：数据
// services/curveexpressionread.cpp — M4 认证三端口校验、ROWS 二进制解码与 H7 自适应分页。
#include "curveexpressionresult.h"
#include "toolresultprotocol.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QtEndian>

#include <cmath>
#include <cstring>
#include <limits>

namespace paleo::curve_expr_atom
{
namespace
{

constexpr quint64 kCanonicalQuietNanBits = 0x7ff8000000000000ULL;

QString numericStatusName( NumericStatus s )
{
  switch( s )
  {
  case NumericStatus::Finite:
    return QStringLiteral( "finite" );
  case NumericStatus::NaN:
    return QStringLiteral( "nan" );
  case NumericStatus::PosInf:
    return QStringLiteral( "pos_inf" );
  case NumericStatus::NegInf:
    return QStringLiteral( "neg_inf" );
  }
  return QStringLiteral( "nan" );
}

quint16 readU16Le( const char *p )
{
  quint16 v = 0;
  std::memcpy( &v, p, 2 );
  return qFromLittleEndian( v );
}

quint32 readU32Le( const char *p )
{
  quint32 v = 0;
  std::memcpy( &v, p, 4 );
  return qFromLittleEndian( v );
}

quint64 readU64Le( const char *p )
{
  quint64 v = 0;
  std::memcpy( &v, p, 8 );
  return qFromLittleEndian( v );
}

double readF64Le( const char *p )
{
  quint64 bits = readU64Le( p );
  double d = 0.0;
  std::memcpy( &d, &bits, 8 );
  return d;
}

QString encodeReadCursor( const ReadCursorState &state )
{
  const QJsonObject obj{ { QStringLiteral( "schema" ), QString::fromLatin1( kReadCursorSchema ) },
                         { QStringLiteral( "op" ), state.operationId },
                         { QStringLiteral( "scope" ), state.scopeHash },
                         { QStringLiteral( "view" ), state.view },
                         { QStringLiteral( "ver" ), kContractVersion },
                         { QStringLiteral( "out" ), state.outputSha256 },
                         { QStringLiteral( "rows" ), state.rowsSha256 },
                         { QStringLiteral( "qc" ), state.qcSha256 },
                         { QStringLiteral( "next" ), state.nextIndex },
                         { QStringLiteral( "count" ), state.rowCount } };
  return QString::fromLatin1(
      QJsonDocument( obj ).toJson( QJsonDocument::Compact ).toBase64( QByteArray::Base64UrlEncoding ) );
}

int effectiveBudgetBytes( int maxEnvelopeBytes )
{
  return maxEnvelopeBytes > 0 ? qMin( maxEnvelopeBytes, paleo::chat::kResultHardBytes )
                              : paleo::chat::kResultHardBytes;
}

} // namespace

QString parseCurveExpressionQc( const QByteArray &qcBytes, const QString &expectedOperationId,
                                const QString &expectedComputedBy, const CurveExpressionPlan &plan,
                                const ManifestPortDigest &outputManifest,
                                const ManifestPortDigest &rowsManifest, ParsedExpressionQc *out )
{
  const auto invalid = [] { return QStringLiteral( "curve_expression_result_invalid" ); };
  if( qcBytes.isEmpty() || qcBytes.size() > kMaxQcBytes )
    return invalid();
  const QJsonDocument doc = QJsonDocument::fromJson( qcBytes );
  if( !doc.isObject() )
    return invalid();
  const QJsonObject qc = doc.object();

  if( qc.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kQcSchema ) ||
      qc.value( QStringLiteral( "capability_id" ) ).toString() != QLatin1String( kCapabilityId ) ||
      qc.value( QStringLiteral( "contract_version" ) ).toInt( -1 ) != kContractVersion ||
      qc.value( QStringLiteral( "implementation_version" ) ).toString() != QLatin1String( kImplementationVersion ) ||
      qc.value( QStringLiteral( "compiler_version" ) ).toString() != plan.compilerVersion ||
      qc.value( QStringLiteral( "input_normalization_version" ) ).toString() != plan.inputNormalizationVersion )
    return invalid();

  const QString expectedBy = expectedComputedBy.isEmpty() ? expectedOperationId : expectedComputedBy;
  if( qc.value( QStringLiteral( "operation_id" ) ).toString() != expectedBy ||
      qc.value( QStringLiteral( "program_digest" ) ).toString() != plan.programDigest ||
      qc.value( QStringLiteral( "plan_digest" ) ).toString() != curveExpressionPlanDigest( plan ) ||
      qc.value( QStringLiteral( "snapshot_sha256" ) ).toString() != plan.snapshotSha256 ||
      qc.value( QStringLiteral( "expression" ) ).toString() != plan.expression )
    return invalid();

  const QJsonObject axis = qc.value( QStringLiteral( "axis" ) ).toObject();
  if( axis.value( QStringLiteral( "sample_count" ) ).toInt( -1 ) != plan.sampleCount )
    return invalid();

  const QJsonObject outObj = qc.value( QStringLiteral( "output" ) ).toObject();
  if( outObj.value( QStringLiteral( "samples" ) ).toInt( -1 ) != plan.sampleCount ||
      outObj.value( QStringLiteral( "finite" ) ).toInt( 0 ) <= 0 )
    return invalid();

  const QJsonArray ports = qc.value( QStringLiteral( "ports" ) ).toArray();
  if( ports.size() != 2 )
    return invalid();
  bool seenOut = false;
  bool seenRows = false;
  for( const QJsonValue &val : ports )
  {
    const QJsonObject p = val.toObject();
    const QString id = p.value( QStringLiteral( "port_id" ) ).toString();
    bool ok = false;
    const qint64 sz = p.value( QStringLiteral( "byte_size" ) ).toString().toLongLong( &ok );
    const QString sha = p.value( QStringLiteral( "sha256" ) ).toString();
    if( !ok || sz <= 0 || sha.size() != 64 )
      return invalid();
    if( id == QLatin1String( kOutputPort ) )
    {
      if( sz != outputManifest.byteSize || sha != outputManifest.sha256 )
        return invalid();
      seenOut = true;
    }
    else if( id == QLatin1String( kRowsPort ) )
    {
      if( sz != rowsManifest.byteSize || sha != rowsManifest.sha256 )
        return invalid();
      seenRows = true;
    }
    else
    {
      return invalid();
    }
  }
  if( !seenOut || !seenRows )
    return invalid();

  const QJsonArray vars = qc.value( QStringLiteral( "variables" ) ).toArray();
  if( vars.size() != plan.variables.size() )
    return invalid();

  if( out )
  {
    out->operationId = expectedOperationId;
    out->computedByOperationId = expectedBy;
    out->sampleCount = plan.sampleCount;
    out->usedVariableCount = plan.variables.size();
    out->aliases = plan.variableAliases();
    out->outputSha256 = outputManifest.sha256;
    out->rowsSha256 = rowsManifest.sha256;
    out->rawQc = qc;
  }
  return {};
}

QString parseCurveExpressionRowsHeader( const QByteArray &headerBytes, int expectedSampleCount,
                                        int expectedUsedVars, qint64 expectedFileBytes )
{
  const auto invalid = [] { return QStringLiteral( "curve_expression_result_invalid" ); };
  if( headerBytes.size() != kRowsHeaderBytes )
    return invalid();
  const char *p = headerBytes.constData();
  if( std::memcmp( p, kRowsMagic, 8 ) != 0 )
    return invalid();
  const quint32 version = readU32Le( p + 8 );
  const quint32 rowBytes = readU32Le( p + 12 );
  const quint64 n = readU64Le( p + 16 );
  const quint32 usedVars = readU32Le( p + 24 );
  const quint32 reserved = readU32Le( p + 28 );
  if( version != kRowsFormatVersion || rowBytes != quint32( kRowsRecordBytes ) ||
      n != quint64( expectedSampleCount ) || usedVars != quint32( expectedUsedVars ) ||
      reserved != 0 )
    return invalid();
  if( expectedFileBytes != kRowsHeaderBytes + qint64( n ) * kRowsRecordBytes )
    return invalid();
  return {};
}

bool decodeCurveExpressionReadCursor( const QString &cursor, const QString &expectedOperationId,
                                      const QString &expectedScopeHash, const QString &expectedView,
                                      const QString &expectedOutputSha, const QString &expectedRowsSha,
                                      const QString &expectedQcSha, ReadCursorState *out,
                                      QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return false;
  };
  const auto strictCursorInt = []( const QJsonValue &val, int *outVal ) {
    if( !val.isDouble() )
      return false;
    const double d = val.toDouble();
    if( !std::isfinite( d ) || std::floor( d ) != d ||
        d < double( std::numeric_limits<int>::min() ) ||
        d > double( std::numeric_limits<int>::max() ) )
      return false;
    *outVal = int( d );
    return true;
  };
  if( cursor.isEmpty() || cursor.size() > 2048 )
    return fail( QStringLiteral( "invalid_cursor" ) );
  for( const QChar ch : cursor )
  {
    const ushort u = ch.unicode();
    const bool okB64Url = ( u >= 'A' && u <= 'Z' ) || ( u >= 'a' && u <= 'z' ) ||
                          ( u >= '0' && u <= '9' ) || u == '-' || u == '_' || u == '=';
    if( !okB64Url )
      return fail( QStringLiteral( "invalid_cursor" ) );
  }
  const auto decoded = QByteArray::fromBase64Encoding(
      cursor.toLatin1(), QByteArray::Base64UrlEncoding | QByteArray::AbortOnBase64DecodingErrors );
  if( decoded.decodingStatus != QByteArray::Base64DecodingStatus::Ok )
    return fail( QStringLiteral( "invalid_cursor" ) );
  const QJsonDocument doc = QJsonDocument::fromJson( decoded.decoded );
  if( !doc.isObject() )
    return fail( QStringLiteral( "invalid_cursor" ) );
  const QJsonObject obj = doc.object();
  int ver = -1;
  if( obj.value( QStringLiteral( "schema" ) ).toString() != QLatin1String( kReadCursorSchema ) ||
      !strictCursorInt( obj.value( QStringLiteral( "ver" ) ), &ver ) || ver != kContractVersion )
    return fail( QStringLiteral( "invalid_cursor" ) );
  if( obj.value( QStringLiteral( "op" ) ).toString() != expectedOperationId ||
      obj.value( QStringLiteral( "scope" ) ).toString() != expectedScopeHash )
    return fail( QStringLiteral( "cursor_scope_mismatch" ) );
  if( obj.value( QStringLiteral( "view" ) ).toString() != expectedView )
    return fail( QStringLiteral( "cursor_view_mismatch" ) );
  if( obj.value( QStringLiteral( "out" ) ).toString() != expectedOutputSha ||
      obj.value( QStringLiteral( "rows" ) ).toString() != expectedRowsSha ||
      obj.value( QStringLiteral( "qc" ) ).toString() != expectedQcSha )
    return fail( QStringLiteral( "result_changed" ) );
  int nextIdx = -1;
  int count = -1;
  if( !strictCursorInt( obj.value( QStringLiteral( "next" ) ), &nextIdx ) ||
      !strictCursorInt( obj.value( QStringLiteral( "count" ) ), &count ) ||
      nextIdx < 0 || count < 1 || count > kMaxReadRows )
    return fail( QStringLiteral( "invalid_cursor" ) );
  out->operationId = expectedOperationId;
  out->scopeHash = expectedScopeHash;
  out->view = expectedView;
  out->outputSha256 = expectedOutputSha;
  out->rowsSha256 = expectedRowsSha;
  out->qcSha256 = expectedQcSha;
  out->nextIndex = nextIdx;
  out->rowCount = count;
  return true;
}

QJsonObject buildCurveExpressionSummaryPage( const CurveExpressionPlan &plan,
                                            const ParsedExpressionQc &qc,
                                            const QString &operationId,
                                            const QString &qcSha256,
                                            const QJsonObject &operationJson,
                                            int maxEnvelopeBytes, QString *code )
{
  const int budget = effectiveBudgetBytes( maxEnvelopeBytes );
  if( budget < paleo::chat::kMinimumEnvelopeBytes )
  {
    if( code )
      *code = QStringLiteral( "page_budget_too_small" );
    return {};
  }
  const auto make = [&]( bool compact ) {
    const bool truncateExpr = compact && plan.expression.toUtf8().size() > 256;
    QJsonObject obj{
        { QStringLiteral( "ok" ), true },
        { QStringLiteral( "code" ), QStringLiteral( "ok" ) },
        { QStringLiteral( "contract" ), QString::fromLatin1( kReadContract ) },
        { QStringLiteral( "view" ), QStringLiteral( "summary" ) },
        { QStringLiteral( "operation_id" ), operationId },
        { QStringLiteral( "computed_by_operation_id" ), qc.computedByOperationId },
        { QStringLiteral( "operation" ), operationJson },
        { QStringLiteral( "expression" ), truncateExpr ? plan.expression.left( 256 ) : plan.expression },
        { QStringLiteral( "expression_truncated" ), truncateExpr },
        { QStringLiteral( "program_digest" ), plan.programDigest },
        { QStringLiteral( "compiler_version" ), plan.compilerVersion },
        { QStringLiteral( "unit_honesty" ), qc.rawQc.value( QStringLiteral( "unit_honesty" ) ).toObject() },
        { QStringLiteral( "output" ), qc.rawQc.value( QStringLiteral( "output" ) ).toObject() },
        { QStringLiteral( "axis" ),
          QJsonObject{ { QStringLiteral( "curve_name" ), plan.axis.curveName },
                       { QStringLiteral( "first_sample" ), QString::number( plan.axis.window.firstSample ) },
                       { QStringLiteral( "sample_count" ), plan.sampleCount },
                       { QStringLiteral( "md_first_m" ), plan.axis.mdFirstM },
                       { QStringLiteral( "md_last_m" ), plan.axis.mdLastM },
                       { QStringLiteral( "depth_reference" ), plan.axis.window.ref.depthReference } } } };
    if( !compact )
    {
      obj.insert( QStringLiteral( "evaluation_semantics" ),
                  qc.rawQc.value( QStringLiteral( "evaluation_semantics" ) ).toObject() );
      obj.insert( QStringLiteral( "budget_and_cancellation" ),
                  qc.rawQc.value( QStringLiteral( "budget_and_cancellation" ) ).toObject() );
      obj.insert( QStringLiteral( "las_encoding" ),
                  qc.rawQc.value( QStringLiteral( "las_encoding" ) ).toObject() );
      obj.insert( QStringLiteral( "artifact" ),
                  QJsonObject{ { QStringLiteral( "output_sha256" ), qc.outputSha256 },
                               { QStringLiteral( "rows_sha256" ), qc.rowsSha256 },
                               { QStringLiteral( "qc_sha256" ), qcSha256 } } );
    }
    return obj;
  };
  for( const bool compact : { false, true } )
  {
    QJsonObject cand = make( compact );
    if( paleo::chat::resultEnvelopeBytes( cand, true, budget ) <= budget )
      return cand;
  }
  if( code )
    *code = QStringLiteral( "page_budget_too_small" );
  return {};
}

QJsonObject buildCurveExpressionRecipePage( const CurveExpressionPlan &plan,
                                           const ParsedExpressionQc &qc,
                                           int firstVarIndex, const QString &operationId,
                                           const QString &scopeHash, const QString &qcSha256,
                                           const QJsonObject &operationJson,
                                           int maxEnvelopeBytes, QString *code )
{
  const int budget = effectiveBudgetBytes( maxEnvelopeBytes );
  if( budget < paleo::chat::kMinimumEnvelopeBytes )
  {
    if( code )
      *code = QStringLiteral( "page_budget_too_small" );
    return {};
  }
  const QJsonArray allVars = qc.rawQc.value( QStringLiteral( "variables" ) ).toArray();
  const int totalVars = int( allVars.size() );
  if( firstVarIndex < 0 || ( totalVars > 0 && firstVarIndex >= totalVars ) ||
      ( totalVars == 0 && firstVarIndex != 0 ) )
  {
    if( code )
      *code = QStringLiteral( "curve_expression_window_out_of_range" );
    return {};
  }

  const auto make = [&]( int count, bool compact ) {
    QJsonArray slice;
    for( int i = 0; i < count; ++i )
      slice.append( allVars.at( firstVarIndex + i ) );
    const int nextVar = firstVarIndex + count;
    const bool hasMore = nextVar < totalVars;
    QJsonObject page{ { QStringLiteral( "first_variable" ), firstVarIndex },
                      { QStringLiteral( "returned_count" ), count },
                      { QStringLiteral( "total_variables" ), totalVars },
                      { QStringLiteral( "has_more" ), hasMore } };
    if( hasMore )
      page.insert( QStringLiteral( "next_cursor" ),
                   encodeReadCursor( ReadCursorState{ operationId, scopeHash, QStringLiteral( "recipe" ),
                                                      qc.outputSha256, qc.rowsSha256, qcSha256,
                                                      nextVar, kDefaultReadRows } ) );
    const bool truncateExpr = compact && plan.expression.toUtf8().size() > 256;
    QJsonObject obj{
        { QStringLiteral( "ok" ), true },
        { QStringLiteral( "code" ), QStringLiteral( "ok" ) },
        { QStringLiteral( "contract" ), QString::fromLatin1( kReadContract ) },
        { QStringLiteral( "view" ), QStringLiteral( "recipe" ) },
        { QStringLiteral( "operation_id" ), operationId },
        { QStringLiteral( "computed_by_operation_id" ), qc.computedByOperationId },
        { QStringLiteral( "operation" ), operationJson },
        { QStringLiteral( "expression" ), truncateExpr ? plan.expression.left( 256 ) : plan.expression },
        { QStringLiteral( "expression_truncated" ), truncateExpr },
        { QStringLiteral( "compiler_version" ), plan.compilerVersion },
        { QStringLiteral( "input_normalization_version" ), plan.inputNormalizationVersion },
        { QStringLiteral( "program_digest" ), plan.programDigest },
        { QStringLiteral( "ast_node_count" ), plan.astNodeCount },
        { QStringLiteral( "ast_max_tree_depth" ), plan.astMaxTreeDepth },
        { QStringLiteral( "axis" ), qc.rawQc.value( QStringLiteral( "axis" ) ).toObject() },
        { QStringLiteral( "variables" ), slice },
        { QStringLiteral( "unit_honesty" ), qc.rawQc.value( QStringLiteral( "unit_honesty" ) ).toObject() },
        { QStringLiteral( "page" ), page } };
    if( !compact )
    {
      obj.insert( QStringLiteral( "well" ), qc.rawQc.value( QStringLiteral( "well" ) ).toObject() );
      obj.insert( QStringLiteral( "wellbore" ), qc.rawQc.value( QStringLiteral( "wellbore" ) ).toObject() );
      obj.insert( QStringLiteral( "evaluation_semantics" ),
                  qc.rawQc.value( QStringLiteral( "evaluation_semantics" ) ).toObject() );
    }
    return obj;
  };

  if( totalVars == 0 )
  {
    for( const bool compact : { false, true } )
    {
      QJsonObject cand = make( 0, compact );
      if( paleo::chat::resultEnvelopeBytes( cand, true, budget ) <= budget )
        return cand;
    }
    if( code )
      *code = QStringLiteral( "page_budget_too_small" );
    return {};
  }

  const int remaining = totalVars - firstVarIndex;
  for( const bool compact : { false, true } )
  {
    for( int count = remaining; count >= 1; --count )
    {
      QJsonObject cand = make( count, compact );
      if( paleo::chat::resultEnvelopeBytes( cand, true, budget ) <= budget )
        return cand;
    }
  }
  if( code )
    *code = QStringLiteral( "page_budget_too_small" );
  return {};
}

QJsonObject buildCurveExpressionSamplesPage( const CurveExpressionPlan &plan,
                                            const ParsedExpressionQc &qc,
                                            const QByteArray &rowsSliceBytes, int firstRow,
                                            int requestedCount, const QString &operationId,
                                            const QString &scopeHash, const QString &qcSha256,
                                            const QJsonObject &operationJson,
                                            int maxEnvelopeBytes, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return QJsonObject{};
  };
  if( firstRow < 0 || requestedCount < 1 || requestedCount > kMaxReadRows ||
      firstRow + requestedCount > qc.sampleCount )
    return fail( QStringLiteral( "curve_expression_window_out_of_range" ) );
  if( rowsSliceBytes.size() != qsizetype( requestedCount ) * kRowsRecordBytes )
    return fail( QStringLiteral( "result_changed" ) );

  const int budget = effectiveBudgetBytes( maxEnvelopeBytes );
  if( budget < paleo::chat::kMinimumEnvelopeBytes )
    return fail( QStringLiteral( "page_budget_too_small" ) );

  const quint16 validMaskBits =
      qc.usedVariableCount >= 16 ? quint16( 0xFFFFU ) : quint16( ( 1U << qc.usedVariableCount ) - 1U );

  QVector<QJsonObject> allRows;
  allRows.reserve( requestedCount );
  const char *ptr = rowsSliceBytes.constData();
  double prevMd = 0.0;
  for( int i = 0; i < requestedCount; ++i )
  {
    const char *rec = ptr + qsizetype( i ) * kRowsRecordBytes;
    const quint64 relRow = readU64Le( rec );
    const double mdM = readF64Le( rec + 8 );
    const double val = readF64Le( rec + 16 );
    const quint32 rawStatus = readU32Le( rec + 24 );
    const quint16 mask = readU16Le( rec + 28 );
    const quint16 reserved = readU16Le( rec + 30 );
    if( relRow != quint64( firstRow + i ) || !std::isfinite( mdM ) ||
        ( i > 0 && !( mdM > prevMd ) ) || rawStatus > quint32( NumericStatus::NegInf ) ||
        reserved != 0 || ( mask & ~validMaskBits ) != 0 )
      return fail( QStringLiteral( "curve_expression_result_invalid" ) );
    prevMd = mdM;

    const NumericStatus st = static_cast<NumericStatus>( rawStatus );
    quint64 valBits = 0;
    std::memcpy( &valBits, &val, sizeof( valBits ) );
    const bool statusMatchesBits =
        ( st == NumericStatus::Finite && std::isfinite( val ) ) ||
        ( st == NumericStatus::NaN && std::isnan( val ) && valBits == kCanonicalQuietNanBits ) ||
        ( st == NumericStatus::PosInf && std::isinf( val ) && val > 0.0 ) ||
        ( st == NumericStatus::NegInf && std::isinf( val ) && val < 0.0 );
    if( !statusMatchesBits )
      return fail( QStringLiteral( "curve_expression_result_invalid" ) );

    QJsonArray missingAliases;
    for( int b = 0; b < qc.aliases.size(); ++b )
      if( ( mask & quint16( 1U << b ) ) != 0 )
        missingAliases.append( qc.aliases.at( b ) );

    allRows.append( QJsonObject{
        { QStringLiteral( "relative_row" ), qint64( relRow ) },
        { QStringLiteral( "axis_ordinal" ), QString::number( plan.axis.window.firstSample + qint64( relRow ) ) },
        { QStringLiteral( "md_m" ), mdM },
        { QStringLiteral( "value" ), st == NumericStatus::Finite ? QJsonValue( val ) : QJsonValue( QJsonValue::Null ) },
        { QStringLiteral( "numeric_status" ), numericStatusName( st ) },
        { QStringLiteral( "input_missing_mask" ), int( mask ) },
        { QStringLiteral( "missing_aliases" ), missingAliases } } );
  }

  const auto make = [&]( int count, bool compact ) {
    QJsonArray rows;
    for( int i = 0; i < count; ++i )
      rows.append( allRows.at( i ) );
    const int nextRow = firstRow + count;
    const bool hasMore = nextRow < qc.sampleCount;
    QJsonObject page{ { QStringLiteral( "first_row" ), firstRow },
                      { QStringLiteral( "requested_count" ), requestedCount },
                      { QStringLiteral( "returned_count" ), count },
                      { QStringLiteral( "total_samples" ), qc.sampleCount },
                      { QStringLiteral( "has_more" ), hasMore } };
    if( hasMore )
    {
      page.insert( QStringLiteral( "next_row" ), nextRow );
      page.insert( QStringLiteral( "next_cursor" ),
                   encodeReadCursor( ReadCursorState{ operationId, scopeHash, QStringLiteral( "samples" ),
                                                      qc.outputSha256, qc.rowsSha256, qcSha256,
                                                      nextRow, requestedCount } ) );
    }
    const QJsonObject opSummary =
        compact ? QJsonObject{ { QStringLiteral( "execution" ), operationJson.value( QStringLiteral( "execution" ) ) },
                               { QStringLiteral( "commitState" ), operationJson.value( QStringLiteral( "commitState" ) ) } }
                : operationJson;
    QJsonObject obj{
        { QStringLiteral( "ok" ), true },
        { QStringLiteral( "code" ), QStringLiteral( "ok" ) },
        { QStringLiteral( "contract" ), QString::fromLatin1( kReadContract ) },
        { QStringLiteral( "view" ), QStringLiteral( "samples" ) },
        { QStringLiteral( "operation_id" ), operationId },
        { QStringLiteral( "computed_by_operation_id" ), qc.computedByOperationId },
        { QStringLiteral( "operation" ), opSummary },
        { QStringLiteral( "output_mnemonic" ), plan.outputMnemonic },
        { QStringLiteral( "unit_honesty" ), qc.rawQc.value( QStringLiteral( "unit_honesty" ) ).toObject() },
        { QStringLiteral( "page" ), page },
        { QStringLiteral( "rows" ), rows } };
    if( !compact )
    {
      obj.insert( QStringLiteral( "expression" ), plan.expression );
      obj.insert( QStringLiteral( "used_variables" ), QJsonArray::fromStringList( qc.aliases ) );
      obj.insert( QStringLiteral( "input_missing_mask_note" ),
                  qc.rawQc.value( QStringLiteral( "output" ) )
                      .toObject()
                      .value( QStringLiteral( "input_missing_mask_note" ) ) );
      obj.insert( QStringLiteral( "artifact" ),
                  QJsonObject{ { QStringLiteral( "output_sha256" ), qc.outputSha256 },
                               { QStringLiteral( "rows_sha256" ), qc.rowsSha256 },
                               { QStringLiteral( "qc_sha256" ), qcSha256 } } );
    }
    return obj;
  };

  for( const bool compact : { false, true } )
  {
    if( paleo::chat::resultEnvelopeBytes( make( requestedCount, compact ), true, budget ) <= budget )
      return make( requestedCount, compact );
    int lo = 1;
    int hi = requestedCount - 1;
    int best = 0;
    QJsonObject bestObj;
    while( lo <= hi )
    {
      const int mid = lo + ( hi - lo ) / 2;
      QJsonObject cand = make( mid, compact );
      if( paleo::chat::resultEnvelopeBytes( cand, true, budget ) <= budget )
      {
        best = mid;
        bestObj = std::move( cand );
        lo = mid + 1;
      }
      else
      {
        hi = mid - 1;
      }
    }
    if( best >= 1 )
      return bestObj;
  }
  return fail( QStringLiteral( "page_budget_too_small" ) );
}

} // namespace paleo::curve_expr_atom
