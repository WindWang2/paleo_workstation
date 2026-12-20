// 层：测试壳
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

#include "ai/chat/domaintools.h"
#include "ai/chat/synthetictools.h"
#include "../l1_synthetic_trace_fixture.h"
#include "services/algorithmspec.h"
#include "services/capabilityspec.h"
#include "services/commandspec.h"

#include <limits>

using namespace l1_fixture;
using namespace paleo::synthetic_atom;
using namespace paleo::synthetic_tools;

class TestL1SyntheticRunner : public QObject
{
  Q_OBJECT

private:
  static QJsonObject sampleWellRef()
  {
    return paleo::document::wellRefJson( paleo::document::WellRef{
        QStringLiteral( "doc-1" ), QStringLiteral( "well-1" ), QStringLiteral( "area-model" ),
        QStringLiteral( "store-1" ), QStringLiteral( "gen-1" ), 10, 1, true } );
  }

  static QJsonObject sampleCurveWindow( bool isAc )
  {
    const paleo::document::SourceRef src{ QStringLiteral( "doc-1" ), QStringLiteral( "area-model" ), 1,
                                          QString( 64, QLatin1Char( 'a' ) ) };
    const CurveInputRef ref{ src,
                             QStringLiteral( "ver-1" ),
                             10,
                             20,
                             isAc ? 30 : 31,
                             isAc ? QStringLiteral( "us/m" ) : QStringLiteral( "g/cm3" ),
                             QStringLiteral( "MD" ),
                             QStringLiteral( "m" ),
                             QStringLiteral( "KB" ),
                             100,
                             {} };
    return { { QStringLiteral( "input_ref" ), curveInputRefJson( ref ) },
             { QStringLiteral( "first_sample" ), 0 },
             { QStringLiteral( "sample_count" ), 21 } };
  }

  static QJsonObject sampleTdRef()
  {
    const paleo::document::SourceRef src{ QStringLiteral( "doc-1" ), QStringLiteral( "area-model" ), 2,
                                          QString( 64, QLatin1Char( 'b' ) ) };
    const paleo::document::InterpretationContext ctx{ QStringLiteral( "doc-1" ), QStringLiteral( "area-model" ),
                                                      paleo::document::RelationPurpose::WellTie };
    const paleo::document::RelationUseSpec use{ ctx, QStringLiteral( "well-1" ), 10,
                                                paleo::document::RelationKind::TimeDepth };
    const paleo::document::ModelObjectRef obj{ src, paleo::document::ObjectKind::TimeDepth, 40,
                                               QString( 64, QLatin1Char( 'c' ) ) };
    return tdSelectionRefJson( TdSelectionRef{ 1, QStringLiteral( "bind-1" ), use, obj } );
  }

  static QJsonObject validPrepareArgs()
  {
    return {
        { QStringLiteral( "client_request_id" ), QStringLiteral( "req-valid-1" ) },
        { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
        { QStringLiteral( "contract_version" ), 1 },
        { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) },
        { QStringLiteral( "inputs" ),
          QJsonObject{ { QStringLiteral( "well_ref" ), sampleWellRef() },
                       { QStringLiteral( "ac" ), sampleCurveWindow( true ) },
                       { QStringLiteral( "den" ), sampleCurveWindow( false ) },
                       { QStringLiteral( "td_ref" ), sampleTdRef() },
                       { QStringLiteral( "processed" ), false } } },
        { QStringLiteral( "parameters" ), QJsonObject{ { QStringLiteral( "ricker_hz" ), 25.0 } } } };
  }

private slots:
  void specAndRegistryParityAndExactRouting()
  {
    const CapabilitySpec cap = CapabilityRegistry::spec( QString::fromLatin1( kCapabilityId ), kContractVersion );
    QCOMPARE( cap.capabilityId, QString::fromLatin1( kCapabilityId ) );
    QCOMPARE( cap.contractVersion, kContractVersion );
    QCOMPARE( cap.exposure, CapabilityExposure::Callable );

    const AlgorithmSpec alg = AlgorithmSpecRegistry::specAtVersion( QString::fromLatin1( kAlgorithmId ), 1 );
    QVERIFY( alg.complete );
    QCOMPARE( alg.outputs.size(), 3 );
    auto hasPort = [&alg]( const QString &id ) {
      for( const AlgoPort &p : alg.outputs )
        if( p.id == id )
          return true;
      return false;
    };
    QVERIFY( hasPort( QString::fromLatin1( kTimePort ) ) );
    QVERIFY( hasPort( QString::fromLatin1( kAmplitudePort ) ) );
    QVERIFY( hasPort( QString::fromLatin1( kQcPort ) ) );

    const auto cmd = paleo::command::CommandRegistry::spec( QStringLiteral( "well.synthetic_trace" ) );
    QCOMPARE( cmd.commandId, QStringLiteral( "well.synthetic_trace" ) );
    QVERIFY( cmd.hasSurface( paleo::command::SurfaceAgent ) );

    // 精确集合路由：不以宽前缀抢占 K1 / J1 / K2 / I4
    QVERIFY( isSyntheticTool( QString::fromLatin1( kInputsTool ) ) );
    QVERIFY( isSyntheticTool( QString::fromLatin1( kComputeTool ) ) );
    QVERIFY( isSyntheticTool( QString::fromLatin1( kReadTool ) ) );
    QVERIFY( !isSyntheticTool( QStringLiteral( "paleo.synthetic_other" ) ) );
    QVERIFY( !isSyntheticTool( QStringLiteral( "paleo.well_show_curve" ) ) );
    QVERIFY( !isSyntheticTool( QStringLiteral( "paleo.trace_inversion" ) ) );
    QVERIFY( !isSyntheticTool( QStringLiteral( "paleo.petrophys_curves" ) ) );
    QVERIFY( !isSyntheticTool( QStringLiteral( "paleo.open_well_view" ) ) );
  }

  void strictArgumentValidation()
  {
    for( const char *key : { "approved", "caller", "document_id", "path", "filePath", "snapshot_path", "host" } )
    {
      QJsonObject bad = validPrepareArgs();
      bad.insert( QLatin1String( key ), true );
      QCOMPARE( validateSyntheticToolArguments( QString::fromLatin1( kComputeTool ), bad ),
                QStringLiteral( "untrusted_authority" ) );
    }

    {
      QJsonObject bad = validPrepareArgs();
      bad.insert( QStringLiteral( "contract_version" ), 2 );
      QCOMPARE( validateSyntheticToolArguments( QString::fromLatin1( kComputeTool ), bad ),
                QStringLiteral( "unsupported_version" ) );
    }
    {
      QJsonObject bad = validPrepareArgs();
      bad.insert( QStringLiteral( "binding_mode" ), QStringLiteral( "live-ref" ) );
      QCOMPARE( validateSyntheticToolArguments( QString::fromLatin1( kComputeTool ), bad ),
                QStringLiteral( "unsupported_binding_mode" ) );
    }
    {
      QJsonObject bad = validPrepareArgs();
      bad.insert( QStringLiteral( "parameters" ), QJsonObject{ { QStringLiteral( "ricker_hz" ), 0.0 } } );
      QCOMPARE( validateSyntheticToolArguments( QString::fromLatin1( kComputeTool ), bad ),
                QStringLiteral( "synthetic_frequency_out_of_range" ) );
    }
    {
      QJsonObject bad = validPrepareArgs();
      bad.insert( QStringLiteral( "parameters" ), QJsonObject{ { QStringLiteral( "ricker_hz" ), 250.0 } } );
      QCOMPARE( validateSyntheticToolArguments( QString::fromLatin1( kComputeTool ), bad ),
                QStringLiteral( "synthetic_frequency_out_of_range" ) );
    }
    {
      QJsonObject bad = validPrepareArgs();
      bad.insert( QStringLiteral( "parameters" ), QJsonObject{ { QStringLiteral( "top_md" ), 1000.0 } } );
      QCOMPARE( validateSyntheticToolArguments( QString::fromLatin1( kComputeTool ), bad ),
                QStringLiteral( "synthetic_param_unknown" ) );
    }
    {
      QJsonObject bad = validPrepareArgs();
      bad.insert( QStringLiteral( "publish_intent" ), QStringLiteral( "compute-only" ) );
      QJsonObject inputs = bad.value( QStringLiteral( "inputs" ) ).toObject();
      inputs.insert( QStringLiteral( "source_operation_id" ),
                     QStringLiteral( "op-5f0d3c1e-0000-0000-0000-000000000000" ) );
      bad.insert( QStringLiteral( "inputs" ), inputs );
      QCOMPARE( validateSyntheticToolArguments( QString::fromLatin1( kComputeTool ), bad ),
                QStringLiteral( "mixed_source_operation_inputs" ) );
    }
    {
      const QJsonObject badRead{ { QStringLiteral( "operation_id" ),
                                   QStringLiteral( "op-5f0d3c1e-0000-0000-0000-000000000000" ) },
                                 { QStringLiteral( "cursor" ), QStringLiteral( "abc" ) },
                                 { QStringLiteral( "first_sample" ), 5 } };
      QCOMPARE( validateSyntheticToolArguments( QString::fromLatin1( kReadTool ), badRead ),
                QStringLiteral( "cursor_conflicts_with_first_sample" ) );
    }
  }

  void readinessPerPhaseAndReadOnlyGate()
  {
    SyntheticFixture fix;
    QVERIFY2( fix.initProject( false ), qPrintable( fix.error ) );
    QVERIFY2( fix.importLasWithOptionalRef( QStringLiteral( "ro.las" ), QStringLiteral( "W_RO" ), QStringLiteral( "M" ),
                                            QStringLiteral( "KB" ), QStringLiteral( "KB" ), { 1000.0, 2000.0, 3000.0 },
                                            { { QStringLiteral( "DT" ), { QStringLiteral( "US/M" ), { 240.0, 220.0, 200.0 } } },
                                              { QStringLiteral( "RHOB" ), { QStringLiteral( "G/CC" ), { 2.3, 2.4, 2.5 } } } } ),
              qPrintable( fix.error ) );
    fix.catalog.setLockedReadOnly( true );
    fix.rewire( true ); // 只读工程（已含 area-model）

    const auto availableNames = [&fix]() {
      QStringList out;
      for( const AiToolSpec &s : fix.chat.toolRunner()->availableTools() )
        out.append( s.name );
      return out;
    };

    const QStringList roTools = availableNames();
    QVERIFY( roTools.contains( QString::fromLatin1( kInputsTool ) ) );
    QVERIFY( roTools.contains( QString::fromLatin1( kReadTool ) ) );
    // compute 工具包含非只读阶段，只读工程中不得广播为可执行写工具
    QVERIFY( !roTools.contains( QString::fromLatin1( kComputeTool ) ) );

    const QJsonObject wellRef = fix.queryWellRef( QStringLiteral( "W_RO" ) );
    QVERIFY( !wellRef.isEmpty() );

    // 清空 syntheticTdCandidates 时，inputs 必须报 td_provider_unavailable 且不在 availableTools 中
    AiChatToolRunner::Context ctx;
    ctx.catalog = &fix.catalog;
    ctx.projectDir = fix.project;
    ctx.documentId = fix.session.documentId();
    ctx.documentEpoch = fix.session.epoch();
    ctx.capabilityHost = &fix.host;
    ctx.requireCapabilityHost = true;
    ctx.sourceResolver = [&fix]( const paleo::document::SourceRef &ref ) { return fix.session.source( ref ); };
    fix.chat.toolRunner()->setContext( ctx );
    QVERIFY( !availableNames().contains( QString::fromLatin1( kInputsTool ) ) );
    const ToolResult noProvider =
        fix.runTool( QString::fromLatin1( kInputsTool ), { { QStringLiteral( "well_ref" ), wellRef } } );
    QVERIFY( !noProvider.ok );
    QCOMPARE( noProvider.code(), QStringLiteral( "td_provider_unavailable" ) );
  }

  void cancellationAndContextIsolation()
  {
    SyntheticFixture fix;
    QVERIFY2( fix.initProject( false ), qPrintable( fix.error ) );

    QVector<double> depths{ 1000.0, 2000.0, 3000.0 };
    QVector<double> ac{ 240.0, 220.0, 200.0 };
    QVector<double> den{ 2.3, 2.4, 2.5 };
    QVERIFY2( fix.importLasWithOptionalRef( QStringLiteral( "c.las" ), QStringLiteral( "W_CAN" ), QStringLiteral( "M" ),
                                            QStringLiteral( "KB" ), QStringLiteral( "KB" ), depths,
                                            { { QStringLiteral( "DT" ), { QStringLiteral( "US/M" ), ac } },
                                              { QStringLiteral( "RHOB" ), { QStringLiteral( "G/CC" ), den } } } ),
              qPrintable( fix.error ) );

    // 未关闭/重置 runner 取消活跃调用不崩且可接续后续调用
    AiChatToolRunner *runner = fix.chat.toolRunner();
    QSignalSpy spy( runner, &AiChatToolRunner::toolFinished );
    const QJsonObject wellRef = fix.queryWellRef( QStringLiteral( "W_CAN" ) );
    QVERIFY( !wellRef.isEmpty() );

    runner->run( ChatToolCall{ QStringLiteral( "cancel-1" ), QString::fromLatin1( kInputsTool ),
                               QString::fromUtf8( QJsonDocument( QJsonObject{ { QStringLiteral( "well_ref" ), wellRef } } )
                                                      .toJson( QJsonDocument::Compact ) ) },
                 0 );
    runner->cancel();
    QCoreApplication::processEvents( QEventLoop::AllEvents, 20 );

    const ToolResult followUp =
        fix.runTool( QString::fromLatin1( kInputsTool ), { { QStringLiteral( "well_ref" ), wellRef } } );
    QVERIFY2( followUp.ok, qPrintable( followUp.raw ) );
  }
};

PALEO_QTEST_MAIN( TestL1SyntheticRunner )
#include "tst_l1_synthetic_runner.moc"
