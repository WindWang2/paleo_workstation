// 层：测试壳
// tests/tst_m4_curveexpression_contract.cpp — M4 能力/命令/算法/工具合同与计划持久化契约测试。
#include "../m4_curveexpression_fixture.h"

#include "../../src/ai/chat/curveexpressiontools.h"
#include "../../src/ai/chat/domaintools.h"
#include "../../src/services/algorithmspec.h"
#include "../../src/services/capabilityspec.h"
#include "../../src/services/commandspec.h"
#include "../../src/services/curveexpressioncapabilityspec.h"
#include "../../src/services/curveexpressioncontract.h"

#include <QJsonDocument>
#include <QtTest>

using namespace m4_fixture;
using namespace paleo;
using namespace paleo::curve_expr_atom;
using namespace paleo::curve_expr_tools;

class TestM4CurveExpressionContract : public QObject
{
  Q_OBJECT

private slots:
  void registryAndToolWiringContracts()
  {
    const CapabilitySpec cap = CapabilityRegistry::spec( QLatin1String( kCapabilityId ), kContractVersion );
    QCOMPARE( cap.capabilityId, QLatin1String( kCapabilityId ) );
    QCOMPARE( cap.kind, CapabilityKind::Compute );
    QCOMPARE( cap.algorithmId, QLatin1String( kAlgorithmId ) );
    QCOMPARE( cap.exposure, CapabilityExposure::Callable );
    QVERIFY( cap.aliases.contains( QLatin1String( kToolName ) ) );

    const AlgorithmSpec alg = AlgorithmSpecRegistry::specAtVersion( QLatin1String( kAlgorithmId ),
                                                                    kAlgorithmContractVersion );
    QVERIFY( alg.complete );
    QCOMPARE( alg.params.size(), 4 );
    QCOMPARE( alg.outputs.size(), 3 );

    const paleo::command::CommandSpec cmd =
        paleo::command::CommandRegistry::spec( QLatin1String( kCapabilityId ), kContractVersion );
    QCOMPARE( cmd.commandId, QLatin1String( kCapabilityId ) );
    QVERIFY( cmd.hasSurface( paleo::command::SurfaceAgent ) );
    QVERIFY( cmd.title && *cmd.title != '\0' );

    const QVector<AiToolSpec> tools = builtinAiToolSpecs();
    int computeCount = 0;
    int readCount = 0;
    for( const AiToolSpec &t : tools )
    {
      if( t.name == QLatin1String( kToolName ) )
        ++computeCount;
      if( t.name == QLatin1String( kReadToolName ) )
        ++readCount;
    }
    QCOMPARE( computeCount, 1 );
    QCOMPARE( readCount, 1 );

    QVERIFY( isAiCapabilityTool( QLatin1String( kToolName ) ) );
    QVERIFY( !isAiCapabilityTool( QLatin1String( kReadToolName ) ) );

    const QJsonObject validComp = prepareArgs(
        syntheticWellRef( 7 ), windowObj( syntheticInputRef( 11, 100 ), 0, 4 ), QJsonArray{},
        QStringLiteral( "2" ), QStringLiteral( "CONST_2" ) );
    const AiToolDispatch compDispatch = dispatchAiTool( QLatin1String( kToolName ), validComp );
    QCOMPARE( compDispatch.status, AiToolDispatchStatus::Routed );
    const QJsonObject validRead{ { QStringLiteral( "operation_id" ), QStringLiteral( "op_123" ) },
                                 { QStringLiteral( "view" ), QStringLiteral( "summary" ) } };
    const AiToolDispatch readDispatch = dispatchAiTool( QLatin1String( kReadToolName ), validRead );
    QCOMPARE( readDispatch.status, AiToolDispatchStatus::Routed );
    QVERIFY( readDispatch.target.contains( QLatin1String( "runCurveExpressionRead" ) ) );

    const QJsonObject compSchema = aiToolSpec( QLatin1String( kToolName ) ).toJsonSchema();
    QVERIFY( compSchema.value( QStringLiteral( "properties" ) ).toObject().contains( QStringLiteral( "inputs" ) ) );
    QCOMPARE( compSchema.value( QStringLiteral( "additionalProperties" ) ).toBool( true ), false );
  }

  void validRequestsDecodeAndRoundtripPlan()
  {
    const QJsonObject w = syntheticWellRef( 7 );
    const QJsonObject rA = syntheticInputRef( 11, 100 );
    const QJsonObject rB = syntheticInputRef( 12, 100, QStringLiteral( "G/CC" ) );

    const QJsonObject reqJson = prepareArgs(
        w, windowObj( rA, 0, 8 ), QJsonArray{ varObj( QStringLiteral( "A" ), rA, 0, 8 ),
                                              varObj( QStringLiteral( "B" ), rB, 0, 8 ) },
        QStringLiteral( "where(A != 0, B / A, 0)" ), QStringLiteral( "BA_RATIO" ), true,
        QStringLiteral( "req-ok" ), QStringLiteral( "ratio curve" ), QStringLiteral( "ratio_unverified" ) );
    QCOMPARE( validateCurveExpressionToolArguments( QLatin1String( kToolName ), reqJson ), QString() );

    CurveExpressionRequest decoded;
    CompileFailure diag;
    QCOMPARE( decodeCurveExpressionRequest( reqJson, &decoded, &diag ), QString() );
    QCOMPARE( decoded.variables.size(), 2 );
    QCOMPARE( decoded.outputMnemonic, QStringLiteral( "BA_RATIO" ) );

    CurveExpressionPlan plan;
    QCOMPARE( finalizeCurveExpressionPlan( decoded, &plan, &diag ), QString() );
    plan.wellName = QStringLiteral( "WELL-7" );
    QCOMPARE( validateCurveExpressionPlan( plan, false ), QString() );

    const QJsonObject planJson = plan.toJson();
    CurveExpressionPlan roundtripped;
    QString err;
    QVERIFY2( CurveExpressionPlan::fromJson( planJson, &roundtripped, &err ), qPrintable( err ) );
    QCOMPARE( curveExpressionPlanDigest( roundtripped ), curveExpressionPlanDigest( plan ) );
    QCOMPARE( roundtripped.unitStatus, QStringLiteral( "caller_declared_unverified" ) );

    // Constant expression with empty/omitted variables.
    const QJsonObject constReq = prepareArgs( w, windowObj( rA, 0, 4 ), QJsonArray{}, QStringLiteral( "2" ),
                                              QStringLiteral( "CONST_2" ) );
    QCOMPARE( validateCurveExpressionToolArguments( QLatin1String( kToolName ), constReq ), QString() );
  }

  void rejectsAuthorityAndContractViolations()
  {
    const QJsonObject w = syntheticWellRef( 7 );
    const QJsonObject rA = syntheticInputRef( 11, 100 );
    QJsonObject base = prepareArgs( w, windowObj( rA, 0, 4 ), QJsonArray{ varObj( QStringLiteral( "A" ), rA, 0, 4 ) },
                                    QStringLiteral( "A * 2" ), QStringLiteral( "A2" ) );

    for( const char *badKey : { "actor", "approved", "caller_scope", "authorization",
                                "path", "file_path", "output_path", "handler" } )
    {
      QJsonObject tampered = base;
      tampered.insert( QLatin1String( badKey ), true );
      QCOMPARE( aiToolSpec( QLatin1String( kToolName ) ).validateExternalArguments( tampered ),
                QStringLiteral( "untrusted_authority" ) );
    }
    {
      QJsonObject extra = base;
      extra.insert( QStringLiteral( "extra_flag" ), true );
      QCOMPARE( aiToolSpec( QLatin1String( kToolName ) ).validateExternalArguments( extra ),
                QStringLiteral( "unsupported_argument" ) );
    }

    {
      QJsonObject badVer = base;
      badVer.insert( QStringLiteral( "contract_version" ), 2 );
      QCOMPARE( validateCurveExpressionToolArguments( QLatin1String( kToolName ), badVer ),
                QStringLiteral( "unsupported_version" ) );
    }
    {
      QJsonObject badMode = base;
      badMode.insert( QStringLiteral( "binding_mode" ), QStringLiteral( "latest" ) );
      QCOMPARE( validateCurveExpressionToolArguments( QLatin1String( kToolName ), badMode ),
                QStringLiteral( "binding_mode_unsupported_in_v1" ) );
    }
    {
      QJsonObject badAlias = prepareArgs(
          w, windowObj( rA, 0, 4 ), QJsonArray{ varObj( QStringLiteral( "where" ), rA, 0, 4 ) },
          QStringLiteral( "where * 2" ), QStringLiteral( "A2" ) );
      QCOMPARE( validateCurveExpressionToolArguments( QLatin1String( kToolName ), badAlias ),
                QStringLiteral( "curve_expression_alias_reserved" ) );
    }
    {
      QJsonObject unusedVar = prepareArgs(
          w, windowObj( rA, 0, 4 ), QJsonArray{ varObj( QStringLiteral( "A" ), rA, 0, 4 ) },
          QStringLiteral( "2 + 3" ), QStringLiteral( "A2" ) );
      QCOMPARE( validateCurveExpressionToolArguments( QLatin1String( kToolName ), unusedVar ),
                QStringLiteral( "curve_expression_unused_binding" ) );
    }
    {
      QJsonObject reservedMnem = base;
      QJsonObject p = reservedMnem.value( QStringLiteral( "parameters" ) ).toObject();
      p.insert( QStringLiteral( "OUTPUT_MNEMONIC" ), QStringLiteral( "DEPT" ) );
      reservedMnem.insert( QStringLiteral( "parameters" ), p );
      QCOMPARE( validateCurveExpressionToolArguments( QLatin1String( kToolName ), reservedMnem ),
                QStringLiteral( "curve_expression_invalid_mnemonic" ) );
    }
    {
      QJsonArray tooMany;
      QStringList exprParts;
      for( int i = 0; i < 9; ++i )
      {
        const QString alias = QStringLiteral( "V%1" ).arg( i );
        tooMany.append( varObj( alias, rA, 0, 4 ) );
        exprParts.append( alias );
      }
      QJsonObject overVars = prepareArgs( w, windowObj( rA, 0, 4 ), tooMany, exprParts.join( QStringLiteral( " + " ) ),
                                          QStringLiteral( "SUM9" ) );
      QCOMPARE( validateCurveExpressionToolArguments( QLatin1String( kToolName ), overVars ),
                QStringLiteral( "curve_expression_too_many_variables" ) );
    }
    {
      QJsonObject readBadCursor{ { QStringLiteral( "operation_id" ), QStringLiteral( "op_123" ) },
                                 { QStringLiteral( "view" ), QStringLiteral( "summary" ) },
                                 { QStringLiteral( "first_row" ), 1 } };
      QCOMPARE( validateCurveExpressionToolArguments( QLatin1String( kReadToolName ), readBadCursor ),
                QStringLiteral( "curve_expression_read_invalid_argument" ) );
    }
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_GUILESS_MAIN( TestM4CurveExpressionContract )
#include "tst_m4_curveexpression_contract.moc"
