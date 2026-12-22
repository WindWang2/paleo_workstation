// 层：测试壳
// tests/tst_m4_curveexpression_compiler.cpp — M4 受限 curveexpr 编译器边界、兼容与分块求值测试。
#include "../../src/algorithms/curveexpr.h"
#include "../../src/services/curveexpressioncapabilityspec.h"
#include "../../src/services/curveexpressioncompiler.h"

#include <QJsonObject>
#include <QtTest>

#include <cmath>
#include <limits>
#include <vector>

using namespace paleo::curve_expr_atom;
using paleo::curveexpr::BoundedCompileOptions;
using paleo::curveexpr::CompiledExpr;
using paleo::curveexpr::CompileDiagnostic;
using paleo::curveexpr::CompileErrorCode;
using paleo::curveexpr::CompileStats;

class TestM4CurveExpressionCompiler : public QObject
{
  Q_OBJECT

private slots:
  void preservesLegacySemantics()
  {
    std::string err;
    const CompiledExpr p1 = CompiledExpr::compile( "-2^2 + 2^3^2", {}, &err );
    QVERIFY2( p1.isValid(), err.c_str() );
    double out = 0.0;
    QVERIFY( p1.evaluate( 1, {}, &out, &err ) );
    QCOMPARE( out, -4.0 + 512.0 );

    const CompiledExpr pWhere = CompiledExpr::compile( "where(A != 0, B / A, 0)", { "A", "B" }, &err );
    QVERIFY2( pWhere.isValid(), err.c_str() );
    const double a[3]{ 0.0, 2.0, std::numeric_limits<double>::quiet_NaN() };
    const double b[3]{ 10.0, 8.0, 5.0 };
    double y[3]{};
    QVERIFY( pWhere.evaluate( 3, { { "A", a }, { "B", b } }, y, &err ) );
    QCOMPARE( y[0], 0.0 );
    QCOMPARE( y[1], 4.0 );
    QVERIFY( std::isnan( y[2] ) );

    const CompiledExpr pPowNan0 = CompiledExpr::compile( "A ^ 0", { "A" }, &err );
    QVERIFY( pPowNan0.isValid() );
    double yPow = 0.0;
    const double nanVal = std::numeric_limits<double>::quiet_NaN();
    QVERIFY( pPowNan0.evaluate( 1, { { "A", &nanVal } }, &yPow, &err ) );
    QCOMPARE( yPow, 1.0 ); // std::pow(NaN, 0) == 1 preserved
  }

  void enforcesBoundedCompileAndStrictDecimals()
  {
    CompileStats stats;
    CompileDiagnostic diag;
    BoundedCompileOptions opts;

    // Locale-independent strict decimal & scientific notation.
    const CompiledExpr cNum = CompiledExpr::compileBounded( "1.5e-2 + 2E3", {}, opts, &stats, &diag );
    QVERIFY( cNum.isValid() );
    double val = 0.0;
    std::string err;
    QVERIFY( cNum.evaluate( 1, {}, &val, &err ) );
    QCOMPARE( val, 2000.015 );

    // Reject malformed / non-ASCII / hex / NaN literals.
    for( const char *bad : { "0x10", "1.", ".5", "1e", "nan", "inf", "1.2.3", "A + B" } )
    {
      const CompiledExpr badC = CompiledExpr::compileBounded( std::string( bad ), { "A" }, opts, &stats, &diag );
      QVERIFY2( !badC.isValid(), bad );
    }
    QVERIFY( !CompiledExpr::compileBounded( std::string( "1 + 2\0x", 7 ), { "A" }, opts, &stats, &diag ).isValid() );

    // Embedded NUL & >4096 bytes.
    CompiledProgram prog;
    CompileFailure fail;
    QString withNul = QStringLiteral( "1 + 2" );
    withNul[2] = QChar( 0 );
    QVERIFY( !compileCurveExpression( withNul, {}, QLatin1String( kCompilerVersion ), &prog, &fail ) );
    QCOMPARE( fail.code, QStringLiteral( "curve_expression_invalid_encoding" ) );

    const QString hugeExpr = QStringLiteral( "1" ) + QStringLiteral( " + 1" ).repeated( 1500 );
    QVERIFY( hugeExpr.toUtf8().size() > kMaxExpressionBytes );
    QVERIFY( !compileCurveExpression( hugeExpr, {}, QLatin1String( kCompilerVersion ), &prog, &fail ) );
    QCOMPARE( fail.code, QStringLiteral( "curve_expression_too_long" ) );

    // >1024 AST nodes with shallow tree depth (<= 128) hits node limit rather than depth limit.
    const QString group = QLatin1Char( '(' ) + QStringLiteral( "1" ) + QStringLiteral( "+1" ).repeated( 30 ) + QLatin1Char( ')' );
    QStringList groups;
    for( int i = 0; i < 20; ++i ) // 20 * 61 + 19 = 1239 nodes, max depth ~50
      groups.append( group );
    const QString manyNodes = groups.join( QLatin1Char( '+' ) );
    QVERIFY( manyNodes.toUtf8().size() < kMaxExpressionBytes );
    QVERIFY( !compileCurveExpression( manyNodes, {}, QLatin1String( kCompilerVersion ), &prog, &fail ) );
    QCOMPARE( fail.code, QStringLiteral( "curve_expression_node_limit" ) );

    // >128 nesting / tree depth (under 1024 nodes).
    const QString deepTree = QStringLiteral( "(" ).repeated( 140 ) + QStringLiteral( "1+1" ) +
                             QStringLiteral( ")" ).repeated( 140 );
    QVERIFY( !compileCurveExpression( deepTree, {}, QLatin1String( kCompilerVersion ), &prog, &fail ) );
    QCOMPARE( fail.code, QStringLiteral( "curve_expression_depth_limit" ) );
  }

  void canonicalDigestAndChunkedEvaluation()
  {
    CompiledProgram p1, p2;
    CompileFailure fail;
    QVERIFY( compileCurveExpression( QStringLiteral( "A + 2.0" ), { QStringLiteral( "A" ) },
                                     QLatin1String( kCompilerVersion ), &p1, &fail ) );
    QVERIFY( compileCurveExpression( QStringLiteral( "  A+2 " ), { QStringLiteral( "A" ) },
                                     QLatin1String( kCompilerVersion ), &p2, &fail ) );
    QCOMPARE( p1.programDigest, p2.programDigest );
    QCOMPARE( p1.nodeCount, 3 );

    QVector<double> input( 2500 );
    for( int i = 0; i < input.size(); ++i )
      input[i] = double( i );
    QVector<double> output;
    ChunkEvalReport report;
    QCOMPARE( evaluateCurveExpressionChunked( p1, input.size(), { input.constData() },
                                              kMaxTotalNodeVisits, {}, &output, &report ),
              QString() );
    QCOMPARE( output.size(), 2500 );
    QCOMPARE( report.chunksCompleted, 3 ); // 1024 + 1024 + 452
    QCOMPARE( report.nodeVisitsExecuted, qint64( 2500 ) * 3 );
    QCOMPARE( output.at( 0 ), 2.0 );
    QCOMPARE( output.at( 2499 ), 2501.0 );

    // Cancellation stops before chunk completion.
    int calls = 0;
    QCOMPARE( evaluateCurveExpressionChunked( p1, input.size(), { input.constData() },
                                              kMaxTotalNodeVisits, [&calls] { return ++calls >= 2; },
                                              &output, &report ),
              QStringLiteral( "cancelled" ) );

    // Work budget exceeded rejection.
    QCOMPARE( evaluateCurveExpressionChunked( p1, input.size(), { input.constData() }, 1000, {},
                                              &output, &report ),
              QStringLiteral( "curve_expression_work_budget_exceeded" ) );
  }

  void controlCharsInvalidUtf8AndEagerNanLogic()
  {
    CompileStats stats;
    CompileDiagnostic diag;
    BoundedCompileOptions opts;
    QVERIFY( !CompiledExpr::compileBounded( std::string( "1\x01+2" ), {}, opts, &stats, &diag ).isValid() );
    QVERIFY( !CompiledExpr::compileBounded( std::string( "1\x7f+2" ), {}, opts, &stats, &diag ).isValid() );
    QVERIFY( !CompiledExpr::compileBounded( std::string( "\xff\xfe+1" ), {}, opts, &stats, &diag ).isValid() );

    // Eager non-short-circuit && with 3-valued NaN semantics: (0 == 1) && (A > 0) with A=NaN -> NaN (not 0).
    std::string err;
    const CompiledExpr logic = CompiledExpr::compileBounded( "(0 == 1) && (A > 0)", { "A" }, opts, &stats, &diag );
    QVERIFY2( logic.isValid(), diag.message.c_str() );
    const double a[2]{ 1.0, std::numeric_limits<double>::quiet_NaN() };
    double y[2]{};
    QVERIFY( logic.evaluate( 2, { { "A", a } }, y, &err ) );
    QCOMPARE( y[0], 0.0 );
    QVERIFY( std::isnan( y[1] ) );
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_GUILESS_MAIN( TestM4CurveExpressionCompiler )
#include "tst_m4_curveexpression_compiler.moc"
