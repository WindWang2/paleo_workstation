// 层：测试壳
#include "../support/paleo_qtest_batch.h"
#include "ai/chat/domaintools.h"
#include "ai/chat/traceinversiontools.h"
#include "services/algorithmcontract.h"
#include "services/capabilityspec.h"
#include "services/commandspec.h"
#include "services/traceinversioncapabilityspec.h"
#include "services/traceinversioncontract.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtTest>

#include <limits>

using namespace paleo::trace_inversion_atom;
using namespace paleo::trace_inversion_tools;

namespace
{

QJsonObject validInputRef( int sampleCount = 64, double dt = 2.0, const QString &timeUnit = QStringLiteral( "ms" ),
                           const QString &timeType = QStringLiteral( "TWT" ) )
{
  return { { QStringLiteral( "contract_version" ), 1 },
           { QStringLiteral( "asset_id" ), QStringLiteral( "ast-1" ) },
           { QStringLiteral( "version_id" ), QStringLiteral( "ver-1" ) },
           { QStringLiteral( "survey_entity_id" ), QStringLiteral( "survey-1" ) },
           { QStringLiteral( "model_generation" ), QStringLiteral( "gen-1" ) },
           { QStringLiteral( "volume" ),
             QJsonObject{ { QStringLiteral( "kind" ), QStringLiteral( "volumes" ) },
                          { QStringLiteral( "id" ), QStringLiteral( "1" ) },
                          { QStringLiteral( "revision" ), QStringLiteral( "rev-1" ) },
                          { QStringLiteral( "source" ),
                            QJsonObject{ { QStringLiteral( "documentId" ), QStringLiteral( "doc-1" ) },
                                         { QStringLiteral( "modelStoreId" ), QStringLiteral( "area-model" ) },
                                         { QStringLiteral( "sourceId" ), QStringLiteral( "1" ) },
                                         { QStringLiteral( "fileRevisionId" ),
                                           QStringLiteral( "segy-quick-v1:abc" ) } } } } },
           { QStringLiteral( "sampling" ),
             QJsonObject{ { QStringLiteral( "sample_count" ), sampleCount },
                          { QStringLiteral( "first_time" ), -10.0 },
                          { QStringLiteral( "sample_interval" ), dt },
                          { QStringLiteral( "time_unit" ), timeUnit },
                          { QStringLiteral( "time_type" ), timeType },
                          { QStringLiteral( "time_reference" ), QStringLiteral( "MSL" ) } } },
           { QStringLiteral( "trace_count" ), QStringLiteral( "4" ) },
           { QStringLiteral( "amplitude_unit" ), QStringLiteral( "arbitrary" ) } };
}

QJsonObject validBandlimitedParams()
{
  return { { QStringLiteral( "METHOD" ), QStringLiteral( "bandlimited" ) },
           { QStringLiteral( "WAVELET_TYPE" ), QStringLiteral( "ricker" ) },
           { QStringLiteral( "WAVELET_FREQ_HZ" ), 30.0 },
           { QStringLiteral( "WAVELET_LENGTH_MS" ), 40.0 },
           { QStringLiteral( "AMPLITUDE_SCALE" ), 100.0 } };
}

QJsonObject validSparseParams( const QString &mode = QStringLiteral( "auto_existing" ), double lambda = 0.0 )
{
  QJsonObject obj{ { QStringLiteral( "METHOD" ), QStringLiteral( "sparse_spike" ) },
                   { QStringLiteral( "WAVELET_TYPE" ), QStringLiteral( "ricker" ) },
                   { QStringLiteral( "WAVELET_FREQ_HZ" ), 30.0 },
                   { QStringLiteral( "WAVELET_LENGTH_MS" ), 40.0 },
                   { QStringLiteral( "AMPLITUDE_SCALE" ), 100.0 },
                   { QStringLiteral( "LAMBDA_MODE" ), mode } };
  if( mode == QLatin1String( "fixed" ) )
    obj.insert( QStringLiteral( "LAMBDA" ), lambda > 0.0 ? lambda : 0.05 );
  return obj;
}

QJsonObject prepareReq( const QJsonObject &params, const QJsonObject &ref = validInputRef(), int traceIndex = 1 )
{
  return { { QStringLiteral( "client_request_id" ), QStringLiteral( "req-1" ) },
           { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
           { QStringLiteral( "inputs" ),
             QJsonObject{ { QStringLiteral( "input_ref" ), ref }, { QStringLiteral( "trace_index" ), traceIndex } } },
           { QStringLiteral( "parameters" ), params } };
}

} // namespace

class TestK1TraceInversionContract : public QObject
{
  Q_OBJECT

private slots:
  void registryAndSchemaSingleSource()
  {
    const CapabilitySpec cap = CapabilityRegistry::spec( QLatin1String( kCapabilityId ), kContractVersion );
    QCOMPARE( cap.capabilityId, QLatin1String( kCapabilityId ) );
    QCOMPARE( cap.exposure, CapabilityExposure::Callable );
    QCOMPARE( cap.algorithmId, QLatin1String( kAlgorithmId ) );
    QVERIFY( CapabilityRegistry::spec( QLatin1String( kCapabilityId ), 2 ).capabilityId.isEmpty() );

    const AlgorithmSpec algo = AlgorithmSpecRegistry::specAtVersion( QLatin1String( kAlgorithmId ), 1 );
    QVERIFY( algo.complete );
    QCOMPARE( algo.executionShape, AlgorithmExecutionShape::WholeTrace );
    QCOMPARE( algo.outputs.size(), 4 );

    bool hasCommand = false;
    for( const paleo::command::CommandSpec &cmd : paleo::command::CommandRegistry::all() )
    {
      if( cmd.commandId == QLatin1String( kCapabilityId ) )
      {
        hasCommand = true;
        QVERIFY( cmd.surfaces & paleo::command::SurfaceAgent );
        QVERIFY( !( cmd.surfaces & paleo::command::SurfaceRibbon ) );
      }
    }
    QVERIFY( hasCommand );

    const AiToolSpec spec = aiToolSpec( QLatin1String( kComputeTool ) );
    const QJsonObject schema = spec.toJsonSchema();
    QCOMPARE( schema.value( QStringLiteral( "additionalProperties" ) ), QJsonValue( false ) );
    const QJsonObject paramProps = schema.value( QStringLiteral( "properties" ) )
                                       .toObject()
                                       .value( QStringLiteral( "parameters" ) )
                                       .toObject()
                                       .value( QStringLiteral( "properties" ) )
                                       .toObject();
    QVERIFY( !paramProps.contains( QStringLiteral( "LOW_CUT_HZ" ) ) );
    QCOMPARE( paramProps.value( QStringLiteral( "AMPLITUDE_SCALE" ) ).toObject().value( QStringLiteral( "exclusiveMinimum" ) ).toDouble(), 0.0 );
    QVERIFY( !paramProps.value( QStringLiteral( "AMPLITUDE_SCALE" ) ).toObject().contains( QStringLiteral( "default" ) ) );
    QCOMPARE( paramProps.value( QStringLiteral( "WAVELET_FREQ_HZ" ) ).toObject().value( QStringLiteral( "exclusiveMinimum" ) ).toDouble(), 0.0 );
  }

  void strictDecoderRejectsBadInputsAndAuthority()
  {
    InversionRequest req;
    // Untrusted authority keys
    for( const char *badKey : { "approved", "scope", "caller", "path", "sql", "handler", "epoch" } )
    {
      QJsonObject obj = prepareReq( validBandlimitedParams() );
      obj.insert( QLatin1String( badKey ), true );
      QCOMPARE( decodeInversionRequest( obj, &req ), QStringLiteral( "untrusted_authority" ) );
    }
    // LOW_CUT_HZ is not exposed on bandlimited
    {
      QJsonObject p = validBandlimitedParams();
      p.insert( QStringLiteral( "LOW_CUT_HZ" ), 12.0 );
      QCOMPARE( decodeInversionRequest( prepareReq( p ), &req ), QStringLiteral( "trace_inversion_param_unknown" ) );
    }
    // Sparse params forbidden on bandlimited
    {
      QJsonObject p = validBandlimitedParams();
      p.insert( QStringLiteral( "LAMBDA_MODE" ), QStringLiteral( "auto_existing" ) );
      QCOMPARE( decodeInversionRequest( prepareReq( p ), &req ), QStringLiteral( "trace_inversion_param_unknown" ) );
    }
    // LAMBDA forbidden when LAMBDA_MODE == auto_existing
    {
      QJsonObject p = validSparseParams( QStringLiteral( "auto_existing" ) );
      p.insert( QStringLiteral( "LAMBDA" ), 0.1 );
      QCOMPARE( decodeInversionRequest( prepareReq( p ), &req ), QStringLiteral( "trace_inversion_param_conflict" ) );
    }
    // AMPLITUDE_SCALE missing or <= 0
    {
      QJsonObject p = validBandlimitedParams();
      p.remove( QStringLiteral( "AMPLITUDE_SCALE" ) );
      QCOMPARE( decodeInversionRequest( prepareReq( p ), &req ), QStringLiteral( "trace_inversion_param_missing" ) );
      p.insert( QStringLiteral( "AMPLITUDE_SCALE" ), 0.0 );
      QCOMPARE( decodeInversionRequest( prepareReq( p ), &req ), QStringLiteral( "trace_inversion_param_invalid" ) );
    }
    // OWT & unknown timeType rejected
    QCOMPARE( decodeInversionRequest( prepareReq( validBandlimitedParams(), validInputRef( 64, 2.0, QStringLiteral( "ms" ), QStringLiteral( "OWT" ) ) ), &req ),
              QStringLiteral( "owt_unsupported" ) );
    QCOMPARE( decodeInversionRequest( prepareReq( validBandlimitedParams(), validInputRef( 64, 2.0, QStringLiteral( "us" ), QStringLiteral( "TWT" ) ) ), &req ),
              QStringLiteral( "time_unit_unsupported" ) );
    // Trace index out of range
    QCOMPARE( decodeInversionRequest( prepareReq( validBandlimitedParams(), validInputRef(), 4 ), &req ),
              QStringLiteral( "seismic_trace_out_of_range" ) );
    // Mixed source_operation_id + input_ref rejected
    {
      QJsonObject obj = prepareReq( validBandlimitedParams() );
      obj.insert( QStringLiteral( "publish_intent" ), QStringLiteral( "compute-only" ) );
      QJsonObject inputs = obj.value( QStringLiteral( "inputs" ) ).toObject();
      inputs.insert( QStringLiteral( "source_operation_id" ), QStringLiteral( "op-1" ) );
      obj.insert( QStringLiteral( "inputs" ), inputs );
      QCOMPARE( decodeInversionRequest( obj, &req ), QStringLiteral( "mixed_source_operation_inputs" ) );
    }
    // Unknown version rejected
    {
      QJsonObject obj = prepareReq( validBandlimitedParams() );
      obj.insert( QStringLiteral( "contract_version" ), 2 );
      QCOMPARE( decodeInversionRequest( obj, &req ), QStringLiteral( "contract_version_invalid" ) );
    }
    // Nyquist & wavelet > trace rejected
    {
      QJsonObject p = validBandlimitedParams();
      p.insert( QStringLiteral( "WAVELET_FREQ_HZ" ), 260.0 ); // Nyquist at 2 ms = 250 Hz
      QCOMPARE( decodeInversionRequest( prepareReq( p ), &req ), QStringLiteral( "wavelet_frequency_exceeds_nyquist" ) );
    }
    {
      QJsonObject p = validBandlimitedParams();
      p.insert( QStringLiteral( "WAVELET_LENGTH_MS" ), 200.0 ); // 101 samples > 64 trace samples
      QCOMPARE( decodeInversionRequest( prepareReq( p ), &req ), QStringLiteral( "wavelet_longer_than_trace" ) );
    }
  }

  void resourceWorkBudgetAllowsProductionTraceAndRejectsExcessive()
  {
    // Production-sized trace: 4096 samples, 2 ms dt, 30 Hz Ricker 128 ms (65 samples), 200 iters -> ~123M ops <= 250M
    const ResourceEstimate ok = estimateTraceInversionResources( Method::SparseSpike, 4096, 2.0, 30.0, 128.0, 200 );
    QVERIFY2( ok.ok, qPrintable( ok.code ) );
    QVERIFY( ok.workOps > 0 && ok.workOps <= kMaxSparseWorkOps );

    // Excessive: 65536 samples * 513 wavelet * 2000 iters >> 250M ops -> rejected pre-allocation!
    const ResourceEstimate tooBig = estimateTraceInversionResources( Method::SparseSpike, 65536, 2.0, 30.0, 1024.0, 2000 );
    QVERIFY( !tooBig.ok );
    QCOMPARE( tooBig.code, QStringLiteral( "work_budget_exceeded" ) );
  }

  void planRoundTripAndDigestSensitivity()
  {
    TraceInversionPlan p1, p2;
    QCOMPARE( finalizeInversionPlan( prepareReq( validBandlimitedParams() ), &p1 ), QString() );
    QJsonObject pMod = validBandlimitedParams();
    pMod.insert( QStringLiteral( "AMPLITUDE_SCALE" ), 200.0 );
    QCOMPARE( finalizeInversionPlan( prepareReq( pMod ), &p2 ), QString() );
    QVERIFY( traceInversionPlanDigest( p1 ) != traceInversionPlanDigest( p2 ) );

    p1.materialized = true;
    p1.waveletSampleCount = 21;
    p1.waveletT0Ms = -20.0;
    p1.waveletActualLengthMs = 40.0;
    p1.waveletDominantFreqHz = 30.0;
    p1.waveletSha256 = QString( 64, QLatin1Char( 'a' ) );
    p1.traceSha256 = QString( 64, QLatin1Char( 'b' ) );
    p1.snapshotSha256 = QString( 64, QLatin1Char( 'c' ) );
    p1.snapshotPath = traceInversionSnapshotRelativePath( p1.snapshotSha256 );
    p1.snapshotBytes = 1024;
    const QJsonObject json = p1.toJson();
    TraceInversionPlan restored;
    QString code;
    QVERIFY2( TraceInversionPlan::fromJson( json, &restored, &code ), qPrintable( code ) );
    QCOMPARE( restored.snapshotSha256, p1.snapshotSha256 );

    QJsonObject tampered = json;
    tampered.insert( QStringLiteral( "relative_semantics" ), QStringLiteral( "seed_one_recursive_ratio" ) );
    QVERIFY( !TraceInversionPlan::fromJson( tampered, &restored, &code ) );
  }

  void readinessPhases()
  {
    QCOMPARE( traceInversionReadinessCode( nullptr, {}, false, false, true, true, QString::fromLatin1( kReadTool ), {}, false ),
              QString() );
    QCOMPARE( traceInversionReadinessCode( nullptr, {}, false, false, true, true, QString::fromLatin1( kComputeTool ),
                                           QJsonObject{ { QStringLiteral( "publish_intent" ), QStringLiteral( "publish" ) },
                                                        { QStringLiteral( "inputs" ),
                                                          QJsonObject{ { QStringLiteral( "source_operation_id" ),
                                                                         QStringLiteral( "op-1" ) } } } },
                                           false ),
              QString() );
    QCOMPARE( traceInversionReadinessCode( nullptr, {}, false, false, true, true, QString::fromLatin1( kComputeTool ),
                                           QJsonObject{ { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) } },
                                           false ),
              QStringLiteral( "catalog_unavailable" ) );
  }
};

PALEO_QTEST_MAIN( TestK1TraceInversionContract )
#include "tst_k1_trace_inversion_contract.moc"
