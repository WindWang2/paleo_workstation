// 层：测试壳
// tests/tst_m4_curveexpression_inputs.cpp — M4 SDK 有界读窗、严格同轴归一化与冻结快照测试。
#include "../m4_curveexpression_fixture.h"
#include "services/curveexpressionsnapshot.h"

#include <QFile>
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

using namespace m4_fixture;
using namespace paleo::curve_expr_atom;

class TestM4CurveExpressionInputs : public QObject
{
  Q_OBJECT

private slots:
  void materializesMixedUnitsAndDeduplicatesChannels()
  {
    ModelFixture f;
    LogSource metric = standardSource( QStringLiteral( "metric.las" ) );
    LogSource feet;
    feet.fileName = QStringLiteral( "feet.las" );
    feet.wellName = QStringLiteral( "M4-WELL" );
    feet.depthUnit = QStringLiteral( "FT" );
    feet.depthReference = QStringLiteral( "KB" );
    for( double dM : metric.depths )
      feet.depths.append( dM / 0.3048 );
    feet.curves = { { QStringLiteral( "C_FT" ), QStringLiteral( "OHM.M" ), QStringLiteral( "feet aligned" ),
                      { 1.0, 2.0, 3.0, 4.0, 5.0, 6.0 } } };
    QVERIFY2( f.open( { metric, feet } ), qPrintable( f.error ) );

    // Two aliases bound to the exact same channel (A) + cross-unit co-axial alias (C_FT).
    const QJsonObject args = prepareArgs(
        f.well, windowObj( f.ref( QStringLiteral( "A" ) ), 0, 6 ),
        QJsonArray{ varObj( QStringLiteral( "A" ), f.ref( QStringLiteral( "A" ) ), 0, 6 ),
                    varObj( QStringLiteral( "A_COPY" ), f.ref( QStringLiteral( "A" ) ), 0, 6 ),
                    varObj( QStringLiteral( "C" ), f.ref( QStringLiteral( "C_FT" ) ), 0, 6 ) },
        QStringLiteral( "A + A_COPY + C" ), QStringLiteral( "MIX" ) );

    CurveExpressionRequest req;
    QCOMPARE( decodeCurveExpressionRequest( args, &req ), QString() );
    CurveExpressionPlan plan;
    QCOMPARE( finalizeCurveExpressionPlan( req, &plan ), QString() );
    plan.wellName = QStringLiteral( "M4-WELL" );

    const QString err = materializeCurveExpressionPlan( f.modelDirectory, f.project, &plan );
    QVERIFY2( err.isEmpty(), qPrintable( err ) );
    QVERIFY( plan.axis.axisResolved );
    QCOMPARE( plan.axis.mdFirstM, 100.0 );
    QCOMPARE( plan.axis.mdLastM, 105.0 );
    QCOMPARE( plan.readMetrics.value( QStringLiteral( "windows" ) ).toLongLong(), qint64( 2 ) ); // A (deduped) + C_FT
    QCOMPARE( plan.readMetrics.value( QStringLiteral( "legacy_bytes" ) ).toLongLong(), qint64( 0 ) );
    QVERIFY( plan.readMetrics.value( QStringLiteral( "payload_bytes" ) ).toLongLong() > 0 );

    FrozenExpressionSnapshot snap;
    QCOMPARE( readCurveExpressionSnapshot( f.project, plan, &snap ), QString() );
    QCOMPARE( snap.mdM.size(), 6 );
    QCOMPARE( snap.variables.size(), 3 );
    // A index 4 is LAS NULL (-999.25) → SourceNull
    QCOMPARE( snap.variables.at( 0 ).valueClass.at( 4 ), quint8( SourceValueClass::SourceNull ) );
    QVERIFY( std::isnan( snap.variables.at( 0 ).normalizedValues.at( 4 ) ) );

    // Verify snapshot tamper detection.
    const QString snapPath = f.project + QLatin1Char( '/' ) + plan.snapshotPath;
    QFile file( snapPath );
    QVERIFY( file.open( QIODevice::ReadWrite ) );
    file.seek( file.size() - 8 );
    file.write( QByteArray( 8, '\x7f' ) );
    file.close();
    QVERIFY( !verifyCurveExpressionSnapshot( f.project, plan ).isEmpty() );
  }

  void rejectsCoaxialMismatchAndBudgetExhaustion()
  {
    ModelFixture f;
    LogSource base = standardSource( QStringLiteral( "base.las" ) );
    LogSource drift = base;
    drift.fileName = QStringLiteral( "drift.las" );
    drift.depths[2] += 0.05; // 5 cm MD mismatch
    drift.curves = { { QStringLiteral( "BAD_MD" ), QStringLiteral( "API" ), QStringLiteral( "drift" ),
                       { 1, 2, 3, 4, 5, 6 } } };

    LogSource diffRef = base;
    diffRef.fileName = QStringLiteral( "diffref.las" );
    diffRef.depthReference = QStringLiteral( "GL" );
    diffRef.curves = { { QStringLiteral( "DIFF_REF" ), QStringLiteral( "API" ), QStringLiteral( "gl ref" ),
                         { 1, 2, 3, 4, 5, 6 } } };

    QVERIFY2( f.open( { base, drift, diffRef } ), qPrintable( f.error ) );

    {
      CurveExpressionRequest req;
      QCOMPARE( decodeCurveExpressionRequest(
                    prepareArgs( f.well, windowObj( f.ref( QStringLiteral( "A" ) ), 0, 6 ),
                                 QJsonArray{ varObj( QStringLiteral( "X" ), f.ref( QStringLiteral( "BAD_MD" ) ), 0, 6 ) },
                                 QStringLiteral( "X + 1" ), QStringLiteral( "OUT" ) ),
                    &req ),
                QString() );
      CurveExpressionPlan plan;
      QCOMPARE( finalizeCurveExpressionPlan( req, &plan ), QString() );
      QCOMPARE( materializeCurveExpressionPlan( f.modelDirectory, f.project, &plan, {}, {} ),
                QStringLiteral( "curve_expression_axis_mismatch" ) );
    }

    {
      CurveExpressionRequest req;
      QCOMPARE( decodeCurveExpressionRequest(
                    prepareArgs( f.well, windowObj( f.ref( QStringLiteral( "A" ) ), 0, 6 ),
                                 QJsonArray{ varObj( QStringLiteral( "X" ), f.ref( QStringLiteral( "DIFF_REF" ) ), 0, 6 ) },
                                 QStringLiteral( "X + 1" ), QStringLiteral( "OUT" ) ),
                    &req ),
                QStringLiteral( "curve_expression_depth_reference_mismatch" ) );
    }

    // Memory budget exhaustion triggers rejection and releases on scope exit.
    {
      CurveExpressionRequest req;
      QCOMPARE( decodeCurveExpressionRequest(
                    prepareArgs( f.well, windowObj( f.ref( QStringLiteral( "A" ) ), 0, 6 ),
                                 QJsonArray{ varObj( QStringLiteral( "A" ), f.ref( QStringLiteral( "A" ) ), 0, 6 ) },
                                 QStringLiteral( "A + 1" ), QStringLiteral( "OUT" ) ),
                    &req ),
                QString() );
      CurveExpressionPlan plan;
      QCOMPARE( finalizeCurveExpressionPlan( req, &plan ), QString() );
      qint64 reserved = 0;
      BudgetCallbacks tight;
      tight.limit = [] { return qint64( 16 ); };
      tight.tryReserve = [&reserved]( qint64 b ) {
        if( reserved + b > 16 )
          return false;
        reserved += b;
        return true;
      };
      tight.release = [&reserved]( qint64 b ) { reserved -= b; };
      QCOMPARE( materializeCurveExpressionPlan( f.modelDirectory, f.project, &plan, tight, {} ),
                QStringLiteral( "curve_expression_work_budget_exceeded" ) );
      QCOMPARE( reserved, qint64( 0 ) );
    }

    // Channel deduplication must not bypass per-variable input_ref metadata checks.
    {
      QJsonObject spoofedRef = f.ref( QStringLiteral( "A" ) );
      spoofedRef.insert( QStringLiteral( "unit" ), QStringLiteral( "SPOOF" ) );
      CurveExpressionRequest req;
      QCOMPARE( decodeCurveExpressionRequest(
                    prepareArgs( f.well, windowObj( f.ref( QStringLiteral( "A" ) ), 0, 6 ),
                                 QJsonArray{ varObj( QStringLiteral( "A" ), spoofedRef, 0, 6 ) },
                                 QStringLiteral( "A + 1" ), QStringLiteral( "OUT" ) ),
                    &req ),
                QString() );
      CurveExpressionPlan plan;
      QCOMPARE( finalizeCurveExpressionPlan( req, &plan ), QString() );
      QCOMPARE( materializeCurveExpressionPlan( f.modelDirectory, f.project, &plan, {}, {} ),
                QStringLiteral( "curve_expression_semantics_changed" ) );
    }
  }
};

PALEO_QTEST_GUILESS_MAIN( TestM4CurveExpressionInputs )
#include "tst_m4_curveexpression_inputs.moc"
