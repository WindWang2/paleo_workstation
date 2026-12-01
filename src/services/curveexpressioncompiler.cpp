// 层：数据
// services/curveexpressioncompiler.cpp — 见 curveexpressioncompiler.h。
#include "curveexpressioncompiler.h"
#include "algorithms/curveexpr.h"

#include <QCryptographicHash>
#include <QJsonArray>

#include <algorithm>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace paleo::curve_expr_atom
{
namespace
{

constexpr int kMaxSnippetBytes = 64;

QString mapCompileErrorCode( paleo::curveexpr::CompileErrorCode code )
{
  using E = paleo::curveexpr::CompileErrorCode;
  switch( code )
  {
  case E::None:
    return {};
  case E::EmptyExpression:
    return QStringLiteral( "curve_expression_empty" );
  case E::ExpressionTooLong:
    return QStringLiteral( "curve_expression_too_long" );
  case E::EmbeddedNul:
  case E::InvalidUtf8OrControl:
    return QStringLiteral( "curve_expression_invalid_encoding" );
  case E::MalformedNumber:
    return QStringLiteral( "curve_expression_malformed_number" );
  case E::NonFiniteNumberLiteral:
    return QStringLiteral( "curve_expression_nonfinite_literal" );
  case E::UnknownFunction:
  case E::FunctionNeedsParens:
    return QStringLiteral( "curve_expression_unknown_function" );
  case E::WrongArity:
    return QStringLiteral( "curve_expression_wrong_arity" );
  case E::UnknownVariable:
    return QStringLiteral( "curve_expression_unknown_variable" );
  case E::TooManyVariables:
    return QStringLiteral( "curve_expression_too_many_variables" );
  case E::NodeLimitExceeded:
    return QStringLiteral( "curve_expression_node_limit" );
  case E::DepthLimitExceeded:
    return QStringLiteral( "curve_expression_depth_limit" );
  case E::UnexpectedCharacter:
  case E::UnexpectedEnd:
  case E::UnexpectedToken:
  case E::TrailingCharacters:
  case E::MissingClosingParen:
    return QStringLiteral( "curve_expression_syntax_error" );
  }
  return QStringLiteral( "curve_expression_syntax_error" );
}

// 截取错误位置附近的短 ASCII/UTF-8 片段（≤64 字节，控制符折成空格），绝不回灌整式。
QString boundedSnippet( const std::string &utf8, std::size_t offset )
{
  if( utf8.empty() )
    return {};
  const std::size_t center = std::min( offset, utf8.size() );
  const std::size_t start = center > 24 ? center - 24 : 0;
  const std::size_t end = std::min( utf8.size(), start + std::size_t( kMaxSnippetBytes ) );
  QString out;
  for( std::size_t i = start; i < end; ++i )
  {
    const unsigned char c = static_cast<unsigned char>( utf8[i] );
    if( c >= 0x20 && c <= 0x7e )
      out.append( QLatin1Char( static_cast<char>( c ) ) );
    else if( c == '\t' || c == '\r' || c == '\n' )
      out.append( QLatin1Char( ' ' ) );
    else
      out.append( QLatin1Char( '?' ) );
  }
  return out.trimmed();
}

} // namespace

QJsonObject CompileFailure::toJson() const
{
  QJsonObject obj{ { QStringLiteral( "offset" ), qint64( offset ) },
                   { QStringLiteral( "message" ), message },
                   { QStringLiteral( "supported_functions" ), QJsonArray::fromStringList( supportedFunctions() ) },
                   { QStringLiteral( "supported_operators" ), QJsonArray::fromStringList( supportedOperators() ) } };
  if( !snippet.isEmpty() )
    obj.insert( QStringLiteral( "snippet" ), snippet );
  if( !symbol.isEmpty() )
    obj.insert( QStringLiteral( "symbol" ), symbol );
  return obj;
}

QStringList supportedFunctions()
{
  return { QStringLiteral( "where(c,a,b)" ), QStringLiteral( "min(a,b)" ),
           QStringLiteral( "max(a,b)" ),     QStringLiteral( "abs(x)" ),
           QStringLiteral( "ln(x)" ),        QStringLiteral( "log10(x)" ),
           QStringLiteral( "sqrt(x)" ),      QStringLiteral( "exp(x)" ),
           QStringLiteral( "pow(a,b)" ),     QStringLiteral( "clamp(x,lo,hi)" ) };
}

QStringList supportedOperators()
{
  return { QStringLiteral( "+" ),  QStringLiteral( "-" ),  QStringLiteral( "*" ),
           QStringLiteral( "/" ),  QStringLiteral( "^" ),  QStringLiteral( "<" ),
           QStringLiteral( "<=" ), QStringLiteral( ">" ),  QStringLiteral( ">=" ),
           QStringLiteral( "==" ), QStringLiteral( "!=" ), QStringLiteral( "&&" ),
           QStringLiteral( "||" ), QStringLiteral( "!" ) };
}

bool isValidAlias( const QString &alias, QString *code )
{
  const auto fail = [code]( const QString &c ) {
    if( code )
      *code = c;
    return false;
  };
  if( alias.isEmpty() )
    return fail( QStringLiteral( "curve_expression_alias_invalid" ) );
  const QByteArray utf8 = alias.toUtf8();
  if( utf8.size() > kMaxAliasBytes )
    return fail( QStringLiteral( "curve_expression_alias_invalid" ) );
  const auto isHead = []( char c ) {
    return ( c >= 'A' && c <= 'Z' ) || ( c >= 'a' && c <= 'z' ) || c == '_';
  };
  const auto isTail = [&]( char c ) {
    return isHead( c ) || ( c >= '0' && c <= '9' );
  };
  if( !isHead( utf8.at( 0 ) ) )
    return fail( QStringLiteral( "curve_expression_alias_invalid" ) );
  for( int i = 1; i < utf8.size(); ++i )
    if( !isTail( utf8.at( i ) ) )
      return fail( QStringLiteral( "curve_expression_alias_invalid" ) );
  if( paleo::curveexpr::CompiledExpr::isReservedFunctionName( utf8.toStdString() ) )
    return fail( QStringLiteral( "curve_expression_alias_reserved" ) );
  if( code )
    code->clear();
  return true;
}

bool compileCurveExpression( const QString &expression, const QStringList &declaredAliases,
                             const QString &compilerVersion, CompiledProgram *out,
                             CompileFailure *failure )
{
  if( out )
    *out = CompiledProgram{};
  if( failure )
    *failure = CompileFailure{};

  const auto fail = [failure]( const QString &code, qint64 offset, const QString &snippet,
                               const QString &symbol, const QString &message ) {
    if( failure )
    {
      failure->code = code;
      failure->offset = offset;
      failure->snippet = snippet;
      failure->symbol = symbol;
      failure->message = message;
    }
    return false;
  };

  if( compilerVersion != QLatin1String( kCompilerVersion ) )
    return fail( QStringLiteral( "curve_expression_unsupported_compiler_version" ), 0, {},
                 compilerVersion, QStringLiteral( "unsupported curve expression compiler version" ) );

  if( expression.contains( QChar( 0 ) ) )
    return fail( QStringLiteral( "curve_expression_invalid_encoding" ),
                 qint64( expression.indexOf( QChar( 0 ) ) ), {}, {},
                 QStringLiteral( "embedded NUL byte in expression" ) );

  const QByteArray exprUtf8 = expression.toUtf8();
  if( exprUtf8.size() > kMaxExpressionBytes )
    return fail( QStringLiteral( "curve_expression_too_long" ), kMaxExpressionBytes, {}, {},
                 QStringLiteral( "expression exceeds %1 UTF-8 bytes" ).arg( kMaxExpressionBytes ) );

  if( declaredAliases.size() > kMaxVariables )
    return fail( QStringLiteral( "curve_expression_too_many_variables" ), 0, {}, {},
                 QStringLiteral( "variable count exceeds %1" ).arg( kMaxVariables ) );

  std::vector<std::string> varsStd;
  varsStd.reserve( static_cast<std::size_t>( declaredAliases.size() ) );
  for( const QString &alias : declaredAliases )
  {
    QString aliasErr;
    if( !isValidAlias( alias, &aliasErr ) )
      return fail( aliasErr, 0, {}, alias, QStringLiteral( "invalid variable alias" ) );
    const std::string s = alias.toStdString();
    if( std::find( varsStd.begin(), varsStd.end(), s ) != varsStd.end() )
      return fail( QStringLiteral( "curve_expression_duplicate_alias" ), 0, {}, alias,
                   QStringLiteral( "duplicate variable alias" ) );
    varsStd.push_back( s );
  }

  paleo::curveexpr::BoundedCompileOptions opts;
  opts.maxExpressionBytes = kMaxExpressionBytes;
  opts.maxVariables = kMaxVariables;
  opts.maxNodes = kMaxAstNodes;
  opts.maxTreeDepth = kMaxEvalTreeDepth;
  opts.maxParserNesting = kMaxParserNesting;
  opts.strictDecimalNumbers = true;

  const std::string exprStd( exprUtf8.constData(), static_cast<std::size_t>( exprUtf8.size() ) );
  paleo::curveexpr::CompileStats stats;
  paleo::curveexpr::CompileDiagnostic diag;
  paleo::curveexpr::CompiledExpr compiled =
      paleo::curveexpr::CompiledExpr::compileBounded( exprStd, varsStd, opts, &stats, &diag );
  if( !compiled.isValid() )
  {
    const QString mapped = mapCompileErrorCode( diag.code );
    return fail( mapped.isEmpty() ? QStringLiteral( "curve_expression_syntax_error" ) : mapped,
                 qint64( diag.offset ), boundedSnippet( exprStd, diag.offset ),
                 QString::fromStdString( diag.symbol ),
                 QString::fromStdString( diag.message ).left( kMaxTextLength ) );
  }

  QStringList used;
  used.reserve( static_cast<int>( stats.usedVariables.size() ) );
  for( const std::string &name : stats.usedVariables )
    used.append( QString::fromStdString( name ) );

  for( const QString &alias : declaredAliases )
  {
    if( !used.contains( alias ) )
      return fail( QStringLiteral( "curve_expression_unused_binding" ), 0, {}, alias,
                   QStringLiteral( "bound variable alias '%1' is unused in expression" ).arg( alias ) );
  }

  if( out )
  {
    out->expr = std::make_shared<const paleo::curveexpr::CompiledExpr>( std::move( compiled ) );
    out->nodeCount = stats.nodeCount;
    out->maxTreeDepth = stats.maxTreeDepth;
    out->usedVariables = std::move( used );
    out->programDigest = QString::fromLatin1(
        QCryptographicHash::hash(
            QByteArrayView( stats.canonicalProgram.data(), qsizetype( stats.canonicalProgram.size() ) ),
            QCryptographicHash::Sha256 )
            .toHex() );
    out->compilerVersion = QString::fromLatin1( kCompilerVersion );
  }
  return true;
}

bool CompiledProgram::isValid() const
{
  return expr && expr->isValid() && nodeCount > 0 && !programDigest.isEmpty();
}

QString evaluateCurveExpressionChunked( const CompiledProgram &program, int sampleCount,
                                      const QVector<const double *> &slotArrays,
                                      qint64 maxNodeVisits,
                                      const std::function<bool()> &cancelled,
                                      QVector<double> *out, ChunkEvalReport *report )
{
  if( report )
    *report = ChunkEvalReport{};
  if( !program.isValid() || !out )
    return QStringLiteral( "curve_expression_invalid_plan" );
  if( sampleCount < 1 || sampleCount > kMaxSamples )
    return QStringLiteral( "curve_expression_window_out_of_range" );
  if( slotArrays.size() != program.usedVariables.size() )
    return QStringLiteral( "curve_expression_invalid_plan" );
  for( const double *ptr : slotArrays )
    if( !ptr )
      return QStringLiteral( "curve_expression_invalid_plan" );
  if( maxNodeVisits <= 0 || program.nodeCount <= 0 ||
      qint64( program.nodeCount ) > maxNodeVisits / qint64( sampleCount ) )
    return QStringLiteral( "curve_expression_work_budget_exceeded" );

  out->assign( sampleCount, std::numeric_limits<double>::quiet_NaN() );
  std::vector<std::string> varNamesStd;
  varNamesStd.reserve( static_cast<std::size_t>( program.usedVariables.size() ) );
  for( const QString &name : program.usedVariables )
    varNamesStd.push_back( name.toStdString() );

  qint64 visitsDone = 0;
  int chunksDone = 0;
  for( int offset = 0; offset < sampleCount; offset += kChunkRows )
  {
    if( cancelled && cancelled() )
      return QStringLiteral( "cancelled" );
    const int chunk = std::min( kChunkRows, sampleCount - offset );
    const qint64 chunkVisits = qint64( chunk ) * qint64( program.nodeCount );
    if( chunkVisits > maxNodeVisits - visitsDone )
      return QStringLiteral( "curve_expression_work_budget_exceeded" );

    std::vector<std::pair<std::string, const double *>> chunkVars;
    chunkVars.reserve( varNamesStd.size() );
    for( int s = 0; s < slotArrays.size(); ++s )
      chunkVars.emplace_back( varNamesStd[static_cast<std::size_t>( s )], slotArrays.at( s ) + offset );

    std::string err;
    if( !program.expr->evaluate( chunk, chunkVars, out->data() + offset, &err ) )
      return QStringLiteral( "curve_expression_eval_failed" );

    visitsDone += chunkVisits;
    ++chunksDone;
  }

  if( report )
  {
    report->chunksCompleted = chunksDone;
    report->nodeVisitsExecuted = visitsDone;
  }
  return {};
}

} // namespace paleo::curve_expr_atom
