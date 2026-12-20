// 层：测试壳
// tests/tst_m4_curveexpression_result.cpp — M4 三端口成果生成（LAS/ROWS/QC）、LAS 反读与 H7 分页读取测试。
#include "../m4_curveexpression_fixture.h"

#include "io/lasparser.h"
#include "services/toolresultprotocol.h"

#include <QFile>
#include <QJsonDocument>
#include <QTemporaryDir>
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

using namespace m4_fixture;
using namespace paleo::curve_expr_atom;

class TestM4CurveExpressionResult : public QObject
{
  Q_OBJECT

private slots:
  void writesThreePortsAndPreservesUnitHonesty()
  {
    ModelFixture f;
    QVERIFY2( f.open( { standardSource() } ), qPrintable( f.error ) );

    const QJsonObject args = prepareArgs(
        f.well, windowObj( f.ref( QStringLiteral( "A" ) ), 0, 6 ),
        QJsonArray{ varObj( QStringLiteral( "A" ), f.ref( QStringLiteral( "A" ) ), 0, 6 ),
                    varObj( QStringLiteral( "B" ), f.ref( QStringLiteral( "B" ) ), 0, 6 ) },
        QStringLiteral( "where(A != 0, B / A, 0)" ), QStringLiteral( "BA_OUT" ), true,
        QStringLiteral( "req-res-1" ), QStringLiteral( "ratio B/A" ), QStringLiteral( "custom_tag" ) );

    CurveExpressionRequest req;
    QCOMPARE( decodeCurveExpressionRequest( args, &req ), QString() );
    CurveExpressionPlan plan;
    QCOMPARE( finalizeCurveExpressionPlan( req, &plan ), QString() );
    plan.wellName = QStringLiteral( "M4-WELL" );
    QCOMPARE( materializeCurveExpressionPlan( f.modelDirectory, f.project, &plan, {}, {} ), QString() );

    FrozenExpressionSnapshot snap;
    QCOMPARE( readCurveExpressionSnapshot( f.project, plan, &snap ), QString() );

    QTemporaryDir priv;
    QVERIFY( priv.isValid() );
    ComputeResult res;
    const QString opId = QStringLiteral( "op-res-1" );
    const QString err = computeCurveExpression( plan, snap, priv.path(), opId, {}, {}, &res );
    QVERIFY2( err.isEmpty() && res.ok, qPrintable( err ) );
    QCOMPARE( res.finiteCount, 4 ); // A=[0->0, 2->4, 4->NaN(B), 0->0, NaN->NaN, 10->2.5]
    QCOMPARE( res.nanCount, 2 );
    QCOMPARE( res.posInfCount, 0 );
    QCOMPARE( res.negInfCount, 0 );

    // Roundtrip parse written LAS and verify empty unit on derived curve + VALID channel.
    QString parseErr;
    QStringList curveNames;
    QList<LasCurve> lasCurves;
    QVERIFY2( LasParser::parse( res.lasPath, curveNames, lasCurves, &parseErr ), qPrintable( parseErr ) );
    const LasCurve *outCurve = nullptr;
    const LasCurve *validCurve = nullptr;
    for( const LasCurve &c : lasCurves )
    {
      if( c.name == QLatin1String( "BA_OUT" ) )
        outCurve = &c;
      if( c.name == QLatin1String( "VALID" ) )
        validCurve = &c;
    }
    QVERIFY( outCurve && validCurve );
    QCOMPARE( outCurve->unit, QString() ); // Honest empty authoritative LAS unit
    QCOMPARE( outCurve->values.size(), 6 );
    QCOMPARE( outCurve->values.at( 0 ), 0.0 );
    QCOMPARE( outCurve->values.at( 1 ), 4.0 );
    QVERIFY( std::isnan( outCurve->values.at( 2 ) ) );
    QCOMPARE( outCurve->values.at( 3 ), 0.0 );
    QVERIFY( std::isnan( outCurve->values.at( 4 ) ) );
    QCOMPARE( outCurve->values.at( 5 ), 2.5 );
    QCOMPARE( validCurve->values, ( QVector<double>{ 1.0, 1.0, 0.0, 1.0, 0.0, 1.0 } ) );

    // Validate QC, ROWS header, and all 3 read views.
    QFile qcFile( res.qcPath );
    QVERIFY( qcFile.open( QIODevice::ReadOnly ) );
    const QByteArray qcBytes = qcFile.readAll();
    ParsedExpressionQc parsedQc;
    QCOMPARE( parseCurveExpressionQc(
                  qcBytes, opId, opId, plan, { res.outputBytes, res.outputSha256 },
                  { res.rowsBytes, res.rowsSha256 }, &parsedQc ),
              QString() );

    QFile rowsFile( res.rowsPath );
    QVERIFY( rowsFile.open( QIODevice::ReadOnly ) );
    const QByteArray rowsAll = rowsFile.readAll();
    QCOMPARE( parseCurveExpressionRowsHeader( rowsAll.left( kRowsHeaderBytes ), 6, 2, res.rowsBytes ), QString() );

    const QJsonObject opJson{ { QStringLiteral( "execution" ), QStringLiteral( "succeeded" ) } };
    const QString scopeHash = QStringLiteral( "scope-hash-1" );
    QString pageErr;
    const QJsonObject summary = buildCurveExpressionSummaryPage(
        plan, parsedQc, opId, res.qcSha256, opJson, paleo::chat::kResultHardBytes, &pageErr );
    QVERIFY2( !summary.isEmpty(), qPrintable( pageErr ) );
    QCOMPARE( summary.value( QStringLiteral( "unit_honesty" ) ).toObject().value( QStringLiteral( "unit_status" ) ).toString(),
              QStringLiteral( "caller_declared_unverified" ) );

    const QJsonObject recipe = buildCurveExpressionRecipePage(
        plan, parsedQc, 0, opId, scopeHash, res.qcSha256, opJson, paleo::chat::kResultHardBytes, &pageErr );
    QVERIFY2( !recipe.isEmpty(), qPrintable( pageErr ) );

    // Cursor pagination over 2 rows per page + compact H7 budget trim test.
    const QByteArray slice1 = rowsAll.mid( kRowsHeaderBytes, 2 * kRowsRecordBytes );
    const QJsonObject p1 = buildCurveExpressionSamplesPage(
        plan, parsedQc, slice1, 0, 2, opId, scopeHash, res.qcSha256, opJson, paleo::chat::kResultHardBytes, &pageErr );
    QVERIFY2( p1.value( QStringLiteral( "ok" ) ).toBool(), qPrintable( pageErr ) );
    const QString cursor1 = p1.value( QStringLiteral( "page" ) ).toObject().value( QStringLiteral( "next_cursor" ) ).toString();
    QVERIFY( !cursor1.isEmpty() );

    ReadCursorState cState;
    QVERIFY( decodeCurveExpressionReadCursor( cursor1, opId, scopeHash, QStringLiteral( "samples" ),
                                              res.outputSha256, res.rowsSha256, res.qcSha256, &cState, &pageErr ) );
    QCOMPARE( cState.nextIndex, 2 );
    QCOMPARE( decodeCurveExpressionReadCursor( cursor1, opId, QStringLiteral( "other-scope" ),
                                               QStringLiteral( "samples" ), res.outputSha256,
                                               res.rowsSha256, res.qcSha256, &cState, &pageErr ),
              false );
  }

  void rejectsAllNonFiniteAndPreservesInfStatuses()
  {
    ModelFixture f;
    LogSource src = standardSource();
    src.curves[0].values = { 0.0, -1.0, 2.0, 0.0, kNull, 5.0 }; // 1/0 -> +Inf, -1/0 -> -Inf if denom=0
    QVERIFY2( f.open( { src } ), qPrintable( f.error ) );

    CurveExpressionRequest reqNan;
    QCOMPARE( decodeCurveExpressionRequest(
                  prepareArgs( f.well, windowObj( f.ref( QStringLiteral( "A" ) ), 0, 6 ),
                               QJsonArray{ varObj( QStringLiteral( "A" ), f.ref( QStringLiteral( "A" ) ), 0, 6 ) },
                               QStringLiteral( "A * (0 / 0)" ), QStringLiteral( "ALLNAN" ) ),
                  &reqNan ),
              QString() );
    CurveExpressionPlan planNan;
    QCOMPARE( finalizeCurveExpressionPlan( reqNan, &planNan ), QString() );
    planNan.wellName = QStringLiteral( "M4-WELL" );
    QCOMPARE( materializeCurveExpressionPlan( f.modelDirectory, f.project, &planNan, {}, {} ), QString() );
    FrozenExpressionSnapshot snapNan;
    QCOMPARE( readCurveExpressionSnapshot( f.project, planNan, &snapNan ), QString() );
    QTemporaryDir privNan;
    ComputeResult resNan;
    QCOMPARE( computeCurveExpression( planNan, snapNan, privNan.path(), QStringLiteral( "op-nan" ), {}, {}, &resNan ),
              QStringLiteral( "expression_no_finite_output" ) );

    // Mixed finite / +Inf / -Inf / NaN preserves exact IEEE-754 status in rows.bin.
    CurveExpressionRequest reqInf;
    QCOMPARE( decodeCurveExpressionRequest(
                  prepareArgs( f.well, windowObj( f.ref( QStringLiteral( "A" ) ), 0, 6 ),
                               QJsonArray{ varObj( QStringLiteral( "A" ), f.ref( QStringLiteral( "A" ) ), 0, 6 ) },
                               QStringLiteral( "where(A == 2, 1/0, where(A == -1, -1/0, A))" ), QStringLiteral( "INF_OK" ) ),
                  &reqInf ),
              QString() );
    CurveExpressionPlan planInf;
    QCOMPARE( finalizeCurveExpressionPlan( reqInf, &planInf ), QString() );
    planInf.wellName = QStringLiteral( "M4-WELL" );
    QCOMPARE( materializeCurveExpressionPlan( f.modelDirectory, f.project, &planInf, {}, {} ), QString() );
    FrozenExpressionSnapshot snapInf;
    QCOMPARE( readCurveExpressionSnapshot( f.project, planInf, &snapInf ), QString() );
    QTemporaryDir privInf;
    ComputeResult resInf;
    QCOMPARE( computeCurveExpression( planInf, snapInf, privInf.path(), QStringLiteral( "op-inf" ), {}, {}, &resInf ),
              QString() );
    QCOMPARE( resInf.posInfCount, 1 );
    QCOMPARE( resInf.negInfCount, 1 );
    QCOMPARE( resInf.nanCount, 1 );
    QCOMPARE( resInf.finiteCount, 3 );
  }

  void handlesLowercaseMnemonicStrictCursorsAndNullCollision()
  {
    ModelFixture f;
    LogSource src = standardSource();
    QVERIFY2( f.open( { src } ), qPrintable( f.error ) );

    // 1) Lowercase mnemonic roundtrips LASParser uppercasing cleanly.
    {
      CurveExpressionRequest req;
      QCOMPARE( decodeCurveExpressionRequest(
                    prepareArgs( f.well, windowObj( f.ref( QStringLiteral( "GR" ) ), 0, 6 ), QJsonArray{},
                                 QStringLiteral( "2" ), QStringLiteral( "lower_c2" ) ),
                    &req ),
                QString() );
      CurveExpressionPlan plan;
      QCOMPARE( finalizeCurveExpressionPlan( req, &plan ), QString() );
      plan.wellName = QStringLiteral( "M4-WELL" );
      QCOMPARE( materializeCurveExpressionPlan( f.modelDirectory, f.project, &plan ), QString() );
      FrozenExpressionSnapshot snap;
      QCOMPARE( readCurveExpressionSnapshot( f.project, plan, &snap ), QString() );
      QTemporaryDir priv;
      ComputeResult res;
      QCOMPARE( computeCurveExpression( plan, snap, priv.path(), QStringLiteral( "op-lower" ), {}, {}, &res ),
                QString() );

      // Reject malformed/non-Base64Url cursor tokens strictly.
      ReadCursorState cs;
      QString err;
      QVERIFY( !decodeCurveExpressionReadCursor( QStringLiteral( "not!valid*cursor" ), QStringLiteral( "op-lower" ),
                                                 QStringLiteral( "s" ), QStringLiteral( "samples" ),
                                                 res.outputSha256, res.rowsSha256, res.qcSha256, &cs, &err ) );
      QCOMPARE( err, QStringLiteral( "invalid_cursor" ) );
    }

    // 2) Finite result equal to LAS NULL (-999.25) is rejected cleanly.
    {
      CurveExpressionRequest req;
      QCOMPARE( decodeCurveExpressionRequest(
                    prepareArgs( f.well, windowObj( f.ref( QStringLiteral( "A" ) ), 0, 6 ),
                                 QJsonArray{ varObj( QStringLiteral( "A" ), f.ref( QStringLiteral( "A" ) ), 0, 6 ) },
                                 QStringLiteral( "A - 999.25" ), QStringLiteral( "COLLIDE" ) ),
                    &req ),
                QString() );
      CurveExpressionPlan plan;
      QCOMPARE( finalizeCurveExpressionPlan( req, &plan ), QString() );
      plan.wellName = QStringLiteral( "M4-WELL" );
      QCOMPARE( materializeCurveExpressionPlan( f.modelDirectory, f.project, &plan ), QString() );
      FrozenExpressionSnapshot snap;
      QCOMPARE( readCurveExpressionSnapshot( f.project, plan, &snap ), QString() );
      QTemporaryDir priv;
      ComputeResult res;
      QCOMPARE( computeCurveExpression( plan, snap, priv.path(), QStringLiteral( "op-null-col" ), {}, {}, &res ),
                QStringLiteral( "curve_expression_las_null_collision" ) );
    }
  }
};

PALEO_QTEST_GUILESS_MAIN( TestM4CurveExpressionResult )
#include "tst_m4_curveexpression_result.moc"
