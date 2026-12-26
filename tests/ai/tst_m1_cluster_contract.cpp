// 层：测试壳
// M1 合同测试：工具表登记/精确路由、两工具严格解码、冻结计划往返与摘要、意图规范化、资源估算边界。
#include "../support/paleo_qtest_batch.h"
#include "ai/chat/domaintools.h"
#include "ai/chat/wellclustertools.h"
#include "services/algorithmcontract.h"
#include "services/algorithmspec.h"
#include "services/capabilityspec.h"
#include "services/commandspec.h"
#include "services/wellclustercapabilityspec.h"
#include "services/wellclustercontract.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCryptographicHash>
#include <QSet>
#include <QtTest>

#include <cmath>
#include <limits>

using namespace paleo::well_cluster;
using namespace paleo::well_cluster_tools;

namespace
{

QJsonObject sourceRef( const QString &documentId = QStringLiteral( "doc-1" ) )
{
  // 与 document::sourceRefJson 规范形状一致（camelCase 键，sourceId 十进制字符串）。
  return { { QStringLiteral( "documentId" ), documentId }, { QStringLiteral( "modelStoreId" ), QStringLiteral( "area-model" ) },
           { QStringLiteral( "sourceId" ), QStringLiteral( "101" ) }, { QStringLiteral( "fileRevisionId" ), QString( 64, 'a' ) } };
}

QJsonObject curveRef( const QString &name, qlonglong curveId, const QString &unit = QStringLiteral( "GAPI" ),
                      const QString &depthUnit = QStringLiteral( "M" ), const QString &depthRef = QStringLiteral( "KB" ),
                      int total = 40, qlonglong wellId = 7 )
{
  Q_UNUSED( name )
  return { { QStringLiteral( "source_ref" ), sourceRef() }, { QStringLiteral( "source_version_id" ), QStringLiteral( "ver-1" ) },
           { QStringLiteral( "well_id" ), QString::number( wellId ) }, { QStringLiteral( "log_set_id" ), QStringLiteral( "30" ) },
           { QStringLiteral( "curve_id" ), QString::number( curveId ) }, { QStringLiteral( "unit" ), unit },
           { QStringLiteral( "depth_type" ), QStringLiteral( "MD" ) }, { QStringLiteral( "depth_unit" ), depthUnit },
           { QStringLiteral( "depth_reference" ), depthRef }, { QStringLiteral( "total_samples" ), QString::number( total ) } };
}

QJsonObject wellRef()
{
  // 与 document::wellRefJson 规范形状一致（contract_version=1、model_head 为十进制字符串）。
  return { { QStringLiteral( "contract_version" ), 1 }, { QStringLiteral( "document_id" ), QStringLiteral( "doc-1" ) },
           { QStringLiteral( "catalog_entity_id" ), QStringLiteral( "ent-w1" ) },
           { QStringLiteral( "model_store_id" ), QStringLiteral( "area-model" ) },
           { QStringLiteral( "model_store_identity" ), QStringLiteral( "area-model:abc" ) },
           { QStringLiteral( "model_generation" ), QStringLiteral( "gen-1" ) },
           { QStringLiteral( "model_well_id" ), QStringLiteral( "7" ) },
           { QStringLiteral( "model_head" ), QStringLiteral( "3" ) },
           { QStringLiteral( "model_available" ), true } };
}

QJsonArray twoFeatures( int first = 0, int count = 20 )
{
  return { QJsonObject{ { QStringLiteral( "slot" ), 0 },
                        { QStringLiteral( "curve_name" ), QStringLiteral( "GR" ) },
                        { QStringLiteral( "window" ), QJsonObject{ { QStringLiteral( "input_ref" ), curveRef( "GR", 501 ) },
                                                                 { QStringLiteral( "first_sample" ), first },
                                                                 { QStringLiteral( "sample_count" ), count } } } },
           QJsonObject{ { QStringLiteral( "slot" ), 1 },
                        { QStringLiteral( "curve_name" ), QStringLiteral( "RHOB" ) },
                        { QStringLiteral( "window" ), QJsonObject{ { QStringLiteral( "input_ref" ), curveRef( "RHOB", 502, "G/CC" ) },
                                                                 { QStringLiteral( "first_sample" ), first },
                                                                 { QStringLiteral( "sample_count" ), count } } } } };
}

QJsonObject fitPrepare( const QString &reqId = QStringLiteral( "r1" ) )
{
  return { { QStringLiteral( "client_request_id" ), reqId },
           { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
           { QStringLiteral( "inputs" ),
             QJsonObject{ { QStringLiteral( "mode" ), QStringLiteral( "fit" ) }, { QStringLiteral( "well_ref" ), wellRef() },
                          { QStringLiteral( "features" ), twoFeatures() }, { QStringLiteral( "processed" ), true } } } };
}

QJsonObject modelRef( const QString &op = QStringLiteral( "op-fit" ), const QString &sha = QString( 64, 'b' ),
                      const QString &size = QStringLiteral( "2048" ) )
{
  return { { QStringLiteral( "contract_version" ), 1 }, { QStringLiteral( "implementation_version" ), QStringLiteral( "1" ) },
           { QStringLiteral( "operation_id" ), op }, { QStringLiteral( "port_id" ), QStringLiteral( "MODEL" ) },
           { QStringLiteral( "sha256" ), sha }, { QStringLiteral( "byte_size" ), size } };
}

QJsonObject applyPrepare( const QString &reqId = QStringLiteral( "a1" ) )
{
  QJsonObject args = fitPrepare( reqId );
  QJsonObject inputs = args.value( QStringLiteral( "inputs" ) ).toObject();
  inputs.insert( QStringLiteral( "mode" ), QStringLiteral( "apply" ) );
  inputs.insert( QStringLiteral( "model_ref" ), modelRef() );
  args.insert( QStringLiteral( "inputs" ), inputs );
  return args;
}

QString decode( const QJsonObject &args )
{
  WellClusterRequest req;
  return decodeWellClusterRequest( args, &req );
}

QString digestOf( const QJsonObject &object )
{
  return QString::fromLatin1( QCryptographicHash::hash( QJsonDocument( object ).toJson( QJsonDocument::Compact ),
                                                        QCryptographicHash::Sha256 ).toHex() );
}

} // namespace

class TestM1ClusterContract : public QObject
{
  Q_OBJECT

private slots:
  void toolTableRegistersExactlyTwoToolsWithExactRouting()
  {
    const QVector<AiToolSpec> tools = builtinAiToolSpecs();
    int compute = 0, read = 0;
    for( const AiToolSpec &spec : tools )
    {
      if( spec.name == QLatin1String( kComputeTool ) )
        ++compute;
      if( spec.name == QLatin1String( kReadTool ) )
        ++read;
    }
    QCOMPARE( compute, 1 );
    QCOMPARE( read, 1 );
    QVERIFY( isWellClusterTool( QStringLiteral( "paleo.well_cluster" ) ) );
    QVERIFY( isWellClusterTool( QStringLiteral( "paleo.well_cluster_read" ) ) );
    QVERIFY( isWellClusterComputeTool( QStringLiteral( "paleo.well_cluster" ) ) );
    QVERIFY( !isWellClusterComputeTool( QStringLiteral( "paleo.well_cluster_read" ) ) );
    // 精确名称集合：不用前缀抢占同族/邻族名字。
    for( const QString &name : { QStringLiteral( "paleo.well_cluster_x" ), QStringLiteral( "paleo.well_cluster_model" ),
                                 QStringLiteral( "paleo.well_curves" ), QStringLiteral( "paleo.well_view_list" ),
                                 QStringLiteral( "paleo.well_cluster_read_page" ), QStringLiteral( "Well_Cluster" ), QString() } )
      QVERIFY2( !isWellClusterTool( name ), qPrintable( name ) );
    QVERIFY( isAiCapabilityTool( QStringLiteral( "paleo.well_cluster" ) ) );
    QVERIFY( !isAiCapabilityTool( QStringLiteral( "paleo.well_cluster_read" ) ) );
    // 静态路由存在（实参不合格时为 Disabled，与其它宿主工具同口径）。
    QCOMPARE( dispatchAiTool( QStringLiteral( "paleo.well_cluster" ), fitPrepare() ).status, AiToolDispatchStatus::Routed );
    QCOMPARE( dispatchAiTool( QStringLiteral( "paleo.well_cluster_read" ),
                              QJsonObject{ { QStringLiteral( "operation_id" ), QStringLiteral( "op-1" ) } } ).status,
              AiToolDispatchStatus::Routed );
    QCOMPARE( dispatchAiTool( QStringLiteral( "paleo.well_cluster" ), QJsonObject{} ).status, AiToolDispatchStatus::Disabled );
    QCOMPARE( dispatchAiTool( QStringLiteral( "paleo.well_cluster_x" ), QJsonObject{} ).status, AiToolDispatchStatus::NotFound );

    // compute 工具是带持久效果的总入口：效果位取 publish 上限，由宿主按阶段收口；read 为纯 Read。
    const AiToolSpec computeSpec = aiToolSpec( QStringLiteral( "paleo.well_cluster" ) );
    QCOMPARE( computeSpec.effects, paleo::host::computeEffects( QStringLiteral( "publish" ) ) );
    const AiToolSpec readSpec = aiToolSpec( QStringLiteral( "paleo.well_cluster_read" ) );
    QCOMPARE( readSpec.effects, unsigned( paleo::host::Read ) );
    for( const AiToolSpec *spec : { &computeSpec, &readSpec } )
    {
      const QJsonObject schema = spec->toJsonSchema();
      QCOMPARE( schema.value( QStringLiteral( "type" ) ).toString(), QStringLiteral( "object" ) );
      QCOMPARE( schema.value( QStringLiteral( "additionalProperties" ) ), QJsonValue( false ) );
      const QJsonObject props = schema.value( QStringLiteral( "properties" ) ).toObject();
      for( const QJsonValue &r : schema.value( QStringLiteral( "required" ) ).toArray() )
        QVERIFY( props.contains( r.toString() ) );
      QVERIFY( !schema.value( QStringLiteral( "required" ) ).toArray().isEmpty() );
      QJsonParseError err;
      QJsonDocument::fromJson( spec->resultSchemaJson.toUtf8(), &err );
      QCOMPARE( err.error, QJsonParseError::NoError );
    }
    const QJsonObject computeSchema = computeSpec.toJsonSchema();
    const QJsonObject inputs = computeSchema.value( QStringLiteral( "properties" ) ).toObject().value( QStringLiteral( "inputs" ) ).toObject();
    QCOMPARE( inputs.value( QStringLiteral( "additionalProperties" ) ), QJsonValue( false ) );
    const QJsonObject inputProps = inputs.value( QStringLiteral( "properties" ) ).toObject();
    for( const QString &key : { QStringLiteral( "mode" ), QStringLiteral( "well_ref" ), QStringLiteral( "features" ),
                                QStringLiteral( "processed" ), QStringLiteral( "model_ref" ), QStringLiteral( "source_operation_id" ) } )
      QVERIFY2( inputProps.contains( key ), qPrintable( key ) );
    QCOMPARE( inputProps.value( QStringLiteral( "features" ) ).toObject().value( QStringLiteral( "minItems" ) ), QJsonValue( kMinFeatures ) );
    QCOMPARE( inputProps.value( QStringLiteral( "features" ) ).toObject().value( QStringLiteral( "maxItems" ) ), QJsonValue( kMaxFeatures ) );
    const QJsonObject params = computeSchema.value( QStringLiteral( "properties" ) ).toObject().value( QStringLiteral( "parameters" ) ).toObject();
    QCOMPARE( params.value( QStringLiteral( "additionalProperties" ) ), QJsonValue( false ) );
    QCOMPARE( params.value( QStringLiteral( "properties" ) ).toObject().size(), 4 );
    QCOMPARE( params.value( QStringLiteral( "properties" ) ).toObject().value( QStringLiteral( "seed" ) ).toObject().value( QStringLiteral( "type" ) ).toString(),
              QStringLiteral( "string" ) );
  }

  void capabilityAlgorithmAndCommandRegistered()
  {
    const CapabilitySpec cap = CapabilityRegistry::spec( QLatin1String( kCapabilityId ), 1 );
    QCOMPARE( cap.capabilityId, QString::fromLatin1( kCapabilityId ) );
    QCOMPARE( cap.contractVersion, 1 );
    QCOMPARE( cap.kind, CapabilityKind::Compute );
    QCOMPARE( cap.exposure, CapabilityExposure::Callable );
    QCOMPARE( cap.algorithmId, QString::fromLatin1( kAlgorithmId ) );
    QCOMPARE( cap.publishEffect, QStringLiteral( "optional" ) );
    QVERIFY( cap.cancelSupported );
    QVERIFY( !cap.resumeSupported );
    QVERIFY( CapabilityRegistry::callableIds().contains( QLatin1String( kCapabilityId ) ) );
    QVERIFY( CapabilityRegistry::resolveAlias( QLatin1String( kComputeTool ), nullptr ) == QLatin1String( kCapabilityId ) );
    // 未知版本明确拒绝，不回落最新。
    QVERIFY( CapabilityRegistry::spec( QLatin1String( kCapabilityId ), 2 ).capabilityId.isEmpty() );
    const AlgorithmSpec algo = AlgorithmSpecRegistry::specAtVersion( QLatin1String( kAlgorithmId ), 1 );
    QVERIFY( algo.complete );
    QCOMPARE( algo.engine, QStringLiteral( "native_cpp" ) );
    QCOMPARE( algo.implementationVersion, QString::fromLatin1( kImplementationVersion ) );
    QCOMPARE( algo.reproducibility, AlgorithmReproducibility::Deterministic );
    QVERIFY( algo.cancelSupported );
    QCOMPARE( algo.outputs.size(), 4 );
    QSet<QString> ports;
    for( const AlgoPort &port : algo.outputs )
    {
      QVERIFY( port.required );
      ports.insert( port.id );
      QCOMPARE( port.constraints.value( QStringLiteral( "resultType" ) ).toString(),
                 QStringLiteral( "agent_result/" ) + port.constraints.value( QStringLiteral( "fileExtension" ) ).toString() );
    }
    QCOMPARE( ports, ( QSet<QString>{ "MODEL", "LABELS", "ROWS", "QC" } ) ); // 括号保护：宏实参内的逗号
    QCOMPARE( algo.params.size(), 4 );
    // 默认值由 AlgorithmSpec 单一真源填充并等于冻结的原核缺省。
    const ValidatedParams defaults = validateAndFillParams( QLatin1String( kAlgorithmId ), 1, {} );
    QVERIFY2( defaults.ok, qPrintable( defaults.code ) );
    QCOMPARE( defaults.effective.value( QStringLiteral( "method" ) ).toString(), QStringLiteral( "kmeans" ) );
    QCOMPARE( defaults.effective.value( QStringLiteral( "k" ) ).toInt(), 2 );
    QCOMPARE( defaults.effective.value( QStringLiteral( "seed" ) ).toString(), QStringLiteral( "42" ) );
    QCOMPARE( defaults.effective.value( QStringLiteral( "max_iterations" ) ).toInt(), 100 );
    QCOMPARE( defaults.effective.value( QStringLiteral( "tolerance" ) ).toDouble(), 0.0 ); // 容差不开放为参数
    QVERIFY( paleo::command::CommandRegistry::validate().isEmpty() );
    bool found = false;
    for( const auto &row : paleo::command::CommandRegistry::all() )
      if( row.commandId == QLatin1String( kCapabilityId ) )
        found = true;
    QVERIFY( found );
  }

  void fitPrepareDecodesWithFrozenDefaultsAndUint64Seed()
  {
    QJsonObject args = fitPrepare();
    WellClusterRequest req;
    QCOMPARE( decodeWellClusterRequest( args, &req ), QString() );
    QVERIFY( req.hasPrepareInputs );
    QCOMPARE( req.phase, QStringLiteral( "prepare" ) );
    QCOMPARE( req.mode, QStringLiteral( "fit" ) );
    QCOMPARE( req.features.size(), 2 );
    QCOMPARE( req.features.at( 1 ).curveName, QStringLiteral( "RHOB" ) );
    QCOMPARE( req.fit.method, QStringLiteral( "kmeans" ) );
    QCOMPARE( req.fit.kRequested, 2 );
    QCOMPARE( req.fit.seed, quint64( 42 ) );
    QCOMPARE( req.fit.maxIterations, 100 );

    // seed 是 uint64 十进制字符串：不经 JSON double，最大值精确，溢出/前导零/数字类型拒绝。
    args.insert( QStringLiteral( "parameters" ),
                 QJsonObject{ { QStringLiteral( "seed" ), QStringLiteral( "18446744073709551615" ) }, { QStringLiteral( "k" ), 32 },
                              { QStringLiteral( "max_iterations" ), 200 }, { QStringLiteral( "method" ), QStringLiteral( "diag_gmm" ) } } );
    QCOMPARE( decodeWellClusterRequest( args, &req ), QString() );
    QCOMPARE( req.fit.seed, std::numeric_limits<quint64>::max() );
    QCOMPARE( req.fit.kRequested, 32 );
    QCOMPARE( req.fit.maxIterations, 200 );
    QVERIFY( req.fit.isGmm() );
    QCOMPARE( req.fit.effective.value( QStringLiteral( "seed" ) ).toString(), QStringLiteral( "18446744073709551615" ) );
    for( const QJsonValue &bad : { QJsonValue( QStringLiteral( "18446744073709551616" ) ), QJsonValue( QStringLiteral( "042" ) ),
                                   QJsonValue( QStringLiteral( "-1" ) ), QJsonValue( 42.0 ), QJsonValue( QStringLiteral( "0x2a" ) ),
                                   QJsonValue( QStringLiteral( "" ) ) } )
    {
      QJsonObject p = args.value( QStringLiteral( "parameters" ) ).toObject();
      p.insert( QStringLiteral( "seed" ), bad );
      args.insert( QStringLiteral( "parameters" ), p );
      QCOMPARE( decodeWellClusterRequest( args, &req ), QStringLiteral( "cluster_seed_invalid" ) );
    }
  }

  void requestRejectionsAreExplicit()
  {
    const auto rejected = []( QJsonObject args, const QString &expected, const char *what ) {
      const QString code = decode( args );
      QVERIFY2( code == expected, QString( "%1: got %2 expected %3" ).arg( what, code, expected ).toUtf8().constData() );
    };
    QJsonObject base = fitPrepare();
    rejected( base, QString(), "baseline" );
    // 未知/越权键
    QJsonObject a = base;
    a.insert( QStringLiteral( "approved" ), true );
    rejected( a, QStringLiteral( "untrusted_authority" ), "approved" );
    a = base;
    a.insert( QStringLiteral( "path" ), QStringLiteral( "/tmp/x" ) );
    rejected( a, QStringLiteral( "untrusted_authority" ), "path" );
    a = base;
    a.insert( QStringLiteral( "extra" ), 1 );
    rejected( a, QStringLiteral( "invalid_request_shape" ), "unknown top key" );
    a = base;
    a.insert( QStringLiteral( "contract_version" ), 2 );
    rejected( a, QStringLiteral( "unsupported_version" ), "version 2" );
    a = base;
    a.insert( QStringLiteral( "contract_version" ), QStringLiteral( "1" ) );
    rejected( a, QStringLiteral( "unsupported_version" ), "version as string" );
    a = base;
    a.insert( QStringLiteral( "binding_mode" ), QStringLiteral( "follow-selection" ) );
    rejected( a, QStringLiteral( "unsupported_binding_mode" ), "binding mode" );
    a = base;
    a.insert( QStringLiteral( "publish_intent" ), QStringLiteral( "execute" ) );
    rejected( a, QStringLiteral( "unsupported_intent" ), "intent" );
    a = base;
    a.insert( QStringLiteral( "client_request_id" ), QString() );
    rejected( a, QStringLiteral( "client_request_id_required" ), "request id" );
    // 模式与结构
    a = base;
    a.insert( QStringLiteral( "inputs" ), QJsonArray{} );
    rejected( a, QStringLiteral( "invalid_request_shape" ), "inputs array" );
    a = base;
    {
      QJsonObject in = base.value( QStringLiteral( "inputs" ) ).toObject();
      in.insert( QStringLiteral( "mode" ), QStringLiteral( "predict" ) );
      a.insert( QStringLiteral( "inputs" ), in );
    }
    rejected( a, QStringLiteral( "unsupported_mode" ), "mode" );
    a = base;
    {
      QJsonObject in = base.value( QStringLiteral( "inputs" ) ).toObject();
      in.insert( QStringLiteral( "extra_input" ), QJsonArray{} );
      a.insert( QStringLiteral( "inputs" ), in );
    }
    rejected( a, QStringLiteral( "invalid_request_shape" ), "inputs unknown key" );
    a = base;
    {
      QJsonObject in = base.value( QStringLiteral( "inputs" ) ).toObject();
      in.insert( QStringLiteral( "centers" ), QJsonArray{} );
      a.insert( QStringLiteral( "inputs" ), in );
    }
    rejected( a, QStringLiteral( "untrusted_authority" ), "inputs with model payload key" );
    a = base;
    {
      QJsonObject in = base.value( QStringLiteral( "inputs" ) ).toObject();
      in.insert( QStringLiteral( "approved" ), true );
      a.insert( QStringLiteral( "inputs" ), in );
    }
    rejected( a, QStringLiteral( "untrusted_authority" ), "inputs approved" );
    a = base;
    {
      QJsonObject in = base.value( QStringLiteral( "inputs" ) ).toObject();
      in.remove( QStringLiteral( "processed" ) );
      a.insert( QStringLiteral( "inputs" ), in );
    }
    rejected( a, QStringLiteral( "invalid_request_shape" ), "processed missing" );
    a = base;
    {
      QJsonObject in = base.value( QStringLiteral( "inputs" ) ).toObject();
      in.insert( QStringLiteral( "processed" ), 1 );
      a.insert( QStringLiteral( "inputs" ), in );
    }
    rejected( a, QStringLiteral( "invalid_request_shape" ), "processed int" );
    a = base;
    {
      QJsonObject in = base.value( QStringLiteral( "inputs" ) ).toObject();
      in.insert( QStringLiteral( "source_operation_id" ), QStringLiteral( "op-1" ) );
      a.insert( QStringLiteral( "inputs" ), in );
    }
    rejected( a, QStringLiteral( "mixed_source_operation_inputs" ), "mixed source" );
    // 特征合同
    const auto withFeatures = [&]( const QJsonArray &features ) {
      QJsonObject args = base;
      QJsonObject in = args.value( QStringLiteral( "inputs" ) ).toObject();
      in.insert( QStringLiteral( "features" ), features );
      args.insert( QStringLiteral( "inputs" ), in );
      return args;
    };
    rejected( withFeatures( QJsonArray{ twoFeatures().at( 0 ) } ), QStringLiteral( "cluster_feature_count_out_of_range" ), "1 feature" );
    {
      QJsonArray nine;
      for( int i = 0; i < 9; ++i )
      {
        QJsonObject f = twoFeatures().at( 0 ).toObject();
        f.insert( QStringLiteral( "slot" ), i );
        QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
        w.insert( QStringLiteral( "input_ref" ), curveRef( "C%1", 600 + i ) );
        f.insert( QStringLiteral( "window" ), w );
        f.insert( QStringLiteral( "curve_name" ), QStringLiteral( "C%1" ).arg( i ) );
        nine.append( f );
      }
      rejected( withFeatures( nine ), QStringLiteral( "cluster_feature_count_out_of_range" ), "9 features" );
    }
    {
      QJsonArray swapped{ twoFeatures().at( 1 ), twoFeatures().at( 0 ) };
      rejected( withFeatures( swapped ), QStringLiteral( "cluster_slot_invalid" ), "swapped slots" );
    }
    {
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      f.insert( QStringLiteral( "curve_name" ), QStringLiteral( "GR" ) );
      feats.replace( 1, f );
      rejected( withFeatures( feats ), QStringLiteral( "cluster_duplicate_curve" ), "duplicate curve name" );
    }
    {
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
      w.insert( QStringLiteral( "input_ref" ), curveRef( "RHOB", 501, "G/CC" ) );
      f.insert( QStringLiteral( "window" ), w );
      feats.replace( 1, f );
      rejected( withFeatures( feats ), QStringLiteral( "cluster_duplicate_curve" ), "duplicate curve id" );
    }
    {
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
      w.insert( QStringLiteral( "sample_count" ), 19 );
      f.insert( QStringLiteral( "window" ), w );
      feats.replace( 1, f );
      rejected( withFeatures( feats ), QStringLiteral( "cluster_window_mismatch" ), "window mismatch" );
    }
    {
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
      w.insert( QStringLiteral( "first_sample" ), 1 );
      f.insert( QStringLiteral( "window" ), w );
      feats.replace( 1, f );
      rejected( withFeatures( feats ), QStringLiteral( "cluster_window_mismatch" ), "first sample mismatch" );
    }
    {
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
      w.insert( QStringLiteral( "sample_count" ), 41 );
      f.insert( QStringLiteral( "window" ), w );
      feats.replace( 1, f );
      rejected( withFeatures( feats ), QStringLiteral( "cluster_window_out_of_range" ), "window beyond total" );
    }
    {
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
      w.insert( QStringLiteral( "sample_count" ), 1 );
      f.insert( QStringLiteral( "window" ), w );
      feats.replace( 1, f );
      rejected( withFeatures( feats ), QStringLiteral( "cluster_window_out_of_range" ), "window too short" );
    }
    {
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
      w.insert( QStringLiteral( "input_ref" ), curveRef( "RHOB", 502, "G/CC", "M", "KB", 40, 8 ) );
      f.insert( QStringLiteral( "window" ), w );
      feats.replace( 1, f );
      rejected( withFeatures( feats ), QStringLiteral( "cluster_well_mismatch" ), "other well" );
    }
    {
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
      w.insert( QStringLiteral( "input_ref" ), curveRef( "RHOB", 502, "G/CC", "M", "GL" ) );
      f.insert( QStringLiteral( "window" ), w );
      feats.replace( 1, f );
      rejected( withFeatures( feats ), QStringLiteral( "cluster_depth_reference_mismatch" ), "depth reference mismatch" );
    }
    {
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      f.insert( QStringLiteral( "curve_name" ), QStringLiteral( "RHO B" ) );
      feats.replace( 1, f );
      rejected( withFeatures( feats ), QStringLiteral( "cluster_curve_name_invalid" ), "curve name with space" );
    }
    {
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
      w.insert( QStringLiteral( "input_ref" ), curveRef( "RHOB", 502, "unknown" ) );
      f.insert( QStringLiteral( "window" ), w );
      feats.replace( 1, f );
      rejected( withFeatures( feats ), QStringLiteral( "cluster_unit_required" ), "unit unknown" );
    }
    {
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
      w.insert( QStringLiteral( "input_ref" ), curveRef( "RHOB", 502, "G/CC", "FATHOM" ) );
      f.insert( QStringLiteral( "window" ), w );
      feats.replace( 1, f );
      rejected( withFeatures( feats ), QStringLiteral( "cluster_depth_unit_unsupported" ), "depth unit" );
    }
    {
      QJsonObject ref = curveRef( "RHOB", 502, "G/CC" );
      ref.insert( QStringLiteral( "depth_type" ), QStringLiteral( "TVD" ) );
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
      w.insert( QStringLiteral( "input_ref" ), ref );
      f.insert( QStringLiteral( "window" ), w );
      feats.replace( 1, f );
      rejected( withFeatures( feats ), QStringLiteral( "cluster_depth_unsupported" ), "depth type TVD" );
    }
    {
      QJsonObject ref = curveRef( "RHOB", 502, "G/CC" );
      ref.insert( QStringLiteral( "depth_reference" ), QStringLiteral( "?" ) );
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
      w.insert( QStringLiteral( "input_ref" ), ref );
      f.insert( QStringLiteral( "window" ), w );
      feats.replace( 1, f );
      rejected( withFeatures( feats ), QStringLiteral( "cluster_depth_reference_required" ), "depth reference unknown" );
    }
    {
      QJsonObject ref = curveRef( "RHOB", 502, "G/CC" );
      ref.insert( QStringLiteral( "wellbore_key" ), QStringLiteral( "bore;injected" ) );
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
      w.insert( QStringLiteral( "input_ref" ), ref );
      f.insert( QStringLiteral( "window" ), w );
      feats.replace( 1, f );
      // 该键在 domain::validWellboreKey 语法上合法，但与 slot 0 的空键不同 → 井支不一致（不自动补全）。
    rejected( withFeatures( feats ), QStringLiteral( "cluster_wellbore_mismatch" ), "wellbore key" );
    }
    {
      QJsonObject ref = curveRef( "RHOB", 502, "G/CC" );
      ref.insert( QStringLiteral( "path" ), QStringLiteral( "x.las" ) );
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
      w.insert( QStringLiteral( "input_ref" ), ref );
      f.insert( QStringLiteral( "window" ), w );
      feats.replace( 1, f );
      rejected( withFeatures( feats ), QStringLiteral( "untrusted_authority" ), "path inside input_ref" );
    // 嵌套 source_ref 同样严格：越权键与额外键均拒绝（document::sourceRefFromJson 本身忽略未知键）。
    const auto withSourceRef = [&]( const QJsonObject &sourceRef ) {
      QJsonObject args = base;
      QJsonArray feats = twoFeatures();
      QJsonObject f = feats.at( 1 ).toObject();
      QJsonObject w = f.value( QStringLiteral( "window" ) ).toObject();
      QJsonObject ref = w.value( QStringLiteral( "input_ref" ) ).toObject();
      ref.insert( QStringLiteral( "source_ref" ), sourceRef );
      w.insert( QStringLiteral( "input_ref" ), ref );
      f.insert( QStringLiteral( "window" ), w );
      feats.replace( 1, f );
      QJsonObject in = args.value( QStringLiteral( "inputs" ) ).toObject();
      in.insert( QStringLiteral( "features" ), feats );
      args.insert( QStringLiteral( "inputs" ), in );
      return args;
    };
    QJsonObject nested = sourceRef();
    nested.insert( QStringLiteral( "approved" ), true );
    rejected( withSourceRef( nested ), QStringLiteral( "untrusted_authority" ), "approved inside source_ref" );
    nested = sourceRef();
    nested.insert( QStringLiteral( "path" ), QStringLiteral( "/x.las" ) );
    rejected( withSourceRef( nested ), QStringLiteral( "untrusted_authority" ), "path inside source_ref" );
    nested = sourceRef();
    nested.insert( QStringLiteral( "extra" ), 1 );
    rejected( withSourceRef( nested ), QStringLiteral( "invalid_curve_input" ), "extra key inside source_ref" );
    nested = sourceRef();
    nested.remove( QStringLiteral( "fileRevisionId" ) );
    rejected( withSourceRef( nested ), QStringLiteral( "invalid_curve_input" ), "source_ref missing key" );
    rejected( withSourceRef( QJsonObject{} ), QStringLiteral( "invalid_curve_input" ), "empty source_ref" );
    }
    // FIT 参数
    const auto withParams = [&]( const QJsonObject &params ) {
      QJsonObject args = base;
      args.insert( QStringLiteral( "parameters" ), params );
      return args;
    };
    rejected( withParams( QJsonObject{ { QStringLiteral( "k" ), 0 } } ), QStringLiteral( "cluster_k_out_of_range" ), "k=0" );
    rejected( withParams( QJsonObject{ { QStringLiteral( "k" ), 33 } } ), QStringLiteral( "cluster_k_out_of_range" ), "k=33" );
    rejected( withParams( QJsonObject{ { QStringLiteral( "k" ), 2.5 } } ), QStringLiteral( "cluster_param_invalid" ), "k=2.5" );
    rejected( withParams( QJsonObject{ { QStringLiteral( "k" ), QStringLiteral( "3" ) } } ), QStringLiteral( "cluster_param_invalid" ), "k string" );
    rejected( withParams( QJsonObject{ { QStringLiteral( "max_iterations" ), 0 } } ), QStringLiteral( "cluster_iterations_out_of_range" ), "it=0" );
    rejected( withParams( QJsonObject{ { QStringLiteral( "max_iterations" ), 201 } } ), QStringLiteral( "cluster_iterations_out_of_range" ), "it=201" );
    rejected( withParams( QJsonObject{ { QStringLiteral( "method" ), QStringLiteral( "som" ) } } ), QStringLiteral( "cluster_method_unsupported" ), "method som" );
    rejected( withParams( QJsonObject{ { QStringLiteral( "tolerance" ), 0.1 } } ), QStringLiteral( "cluster_param_unknown" ), "tolerance" );
    rejected( withParams( QJsonObject{ { QStringLiteral( "variance_floor" ), 1e-3 } } ), QStringLiteral( "cluster_param_unknown" ), "variance_floor" );
    rejected( withParams( QJsonObject{ { QStringLiteral( "mean" ), QJsonArray{} } } ), QStringLiteral( "untrusted_authority" ), "mean" );
    rejected( withParams( QJsonObject{ { QStringLiteral( "weights" ), QJsonArray{} } } ), QStringLiteral( "untrusted_authority" ), "weights" );
    // fit 不接受 model_ref；apply 必须给 model_ref 且不接受参数
    a = base;
    {
      QJsonObject in = base.value( QStringLiteral( "inputs" ) ).toObject();
      in.insert( QStringLiteral( "model_ref" ), modelRef() );
      a.insert( QStringLiteral( "inputs" ), in );
    }
    rejected( a, QStringLiteral( "cluster_model_ref_unexpected" ), "fit with model_ref" );
    a = base;
    {
      QJsonObject in = base.value( QStringLiteral( "inputs" ) ).toObject();
      in.insert( QStringLiteral( "mode" ), QStringLiteral( "apply" ) );
      a.insert( QStringLiteral( "inputs" ), in );
    }
    rejected( a, QStringLiteral( "cluster_model_ref_required" ), "apply without model_ref" );
    a = applyPrepare();
    a.insert( QStringLiteral( "parameters" ), QJsonObject{ { QStringLiteral( "k" ), 3 } } );
    rejected( a, QStringLiteral( "cluster_fit_params_not_allowed" ), "apply with params" );
    a = applyPrepare();
    a.insert( QStringLiteral( "parameters" ), QJsonObject{ { QStringLiteral( "method" ), QStringLiteral( "diag_gmm" ) } } );
    rejected( a, QStringLiteral( "cluster_fit_params_not_allowed" ), "apply with method override" );
    // model_ref 形状
    const auto withModelRef = [&]( const QJsonObject &ref ) {
      QJsonObject args = base;
      QJsonObject in = args.value( QStringLiteral( "inputs" ) ).toObject();
      in.insert( QStringLiteral( "mode" ), QStringLiteral( "apply" ) );
      in.insert( QStringLiteral( "model_ref" ), ref );
      args.insert( QStringLiteral( "inputs" ), in );
      return args;
    };
    rejected( withModelRef( modelRef() ), QString(), "apply baseline" );
    QJsonObject ref = modelRef();
    ref.insert( QStringLiteral( "centers" ), QJsonArray{} );
    rejected( withModelRef( ref ), QStringLiteral( "untrusted_authority" ), "model_ref with centers" );
    ref = modelRef();
    ref.insert( QStringLiteral( "model_json" ), QStringLiteral( "{}" ) );
    rejected( withModelRef( ref ), QStringLiteral( "untrusted_authority" ), "model_ref with model_json" );
    ref = modelRef();
    ref.insert( QStringLiteral( "model_path" ), QStringLiteral( "/x/model.json" ) );
    rejected( withModelRef( ref ), QStringLiteral( "untrusted_authority" ), "model_ref with model_path" );
    ref = modelRef();
    ref.insert( QStringLiteral( "extra" ), 1 );
    rejected( withModelRef( ref ), QStringLiteral( "invalid_model_ref" ), "model_ref extra key" );
    ref = modelRef();
    ref.remove( QStringLiteral( "sha256" ) );
    rejected( withModelRef( ref ), QStringLiteral( "invalid_model_ref" ), "model_ref missing sha" );
    ref = modelRef();
    ref.insert( QStringLiteral( "contract_version" ), 2 );
    rejected( withModelRef( ref ), QStringLiteral( "unsupported_version" ), "model_ref version 2" );
    ref = modelRef();
    ref.insert( QStringLiteral( "implementation_version" ), QStringLiteral( "2" ) );
    rejected( withModelRef( ref ), QStringLiteral( "unsupported_version" ), "model_ref impl 2" );
    ref = modelRef();
    ref.insert( QStringLiteral( "port_id" ), QStringLiteral( "LABELS" ) );
    rejected( withModelRef( ref ), QStringLiteral( "invalid_model_ref" ), "model_ref port LABELS" );
    ref = modelRef();
    ref.insert( QStringLiteral( "sha256" ), QString( 63, 'b' ) );
    rejected( withModelRef( ref ), QStringLiteral( "invalid_model_ref" ), "model_ref short sha" );
    ref = modelRef();
    ref.insert( QStringLiteral( "sha256" ), QString( 64, 'B' ) );
    rejected( withModelRef( ref ), QStringLiteral( "invalid_model_ref" ), "model_ref uppercase sha" );
    ref = modelRef();
    ref.insert( QStringLiteral( "byte_size" ), 2048 );
    rejected( withModelRef( ref ), QStringLiteral( "invalid_model_ref" ), "model_ref byte_size number" );
    ref = modelRef( "op-fit", QString( 64, 'b' ), QString::number( kMaxModelBytes + 1 ) );
    rejected( withModelRef( ref ), QStringLiteral( "invalid_model_ref" ), "model_ref byte_size over cap" );
    ref = modelRef( "op fit" );
    rejected( withModelRef( ref ), QStringLiteral( "invalid_model_ref" ), "model_ref op with space" );
    // 继承阶段：只接受 source_operation_id
    a = inheritLike( QStringLiteral( "compute-only" ), QStringLiteral( "op-1" ) );
    QCOMPARE( decode( a ), QString() );
    a = inheritLike( QStringLiteral( "publish" ), QStringLiteral( "op-1" ) );
    QCOMPARE( decode( a ), QString() );
    a = inheritLike( QStringLiteral( "compute-only" ), QStringLiteral( "op-1" ) );
    a.insert( QStringLiteral( "parameters" ), QJsonObject{ { QStringLiteral( "k" ), 3 } } );
    rejected( a, QStringLiteral( "mixed_source_operation_inputs" ), "inherit with params" );
    a = inheritLike( QStringLiteral( "compute-only" ), QStringLiteral( "op-1" ) );
    a.insert( QStringLiteral( "parameters" ), QJsonObject{} );
    QCOMPARE( decode( a ), QString() );
    a = inheritLike( QStringLiteral( "compute-only" ), QStringLiteral( "op-1" ) );
    {
      QJsonObject in = a.value( QStringLiteral( "inputs" ) ).toObject();
      in.insert( QStringLiteral( "k" ), 3 );
      a.insert( QStringLiteral( "inputs" ), in );
    }
    rejected( a, QStringLiteral( "mixed_source_operation_inputs" ), "inherit with k" );
    a = inheritLike( QStringLiteral( "compute-only" ), QStringLiteral( "../op" ) );
    rejected( a, QStringLiteral( "source_operation_mismatch" ), "inherit path-like id" );
  }

  void applyPrepareDecodesAndInheritsNothing()
  {
    QJsonObject args = applyPrepare();
    WellClusterRequest req;
    QCOMPARE( decodeWellClusterRequest( args, &req ), QString() );
    QCOMPARE( req.mode, QStringLiteral( "apply" ) );
    QVERIFY( req.hasPrepareInputs );
    QCOMPARE( req.modelRef.operationId, QStringLiteral( "op-fit" ) );
    QCOMPARE( req.modelRef.byteSize, qint64( 2048 ) );
    QVERIFY( req.sourceOperationId.isEmpty() );
    QVERIFY( req.fit.effective.isEmpty() );
  }

  void readRequestDecodesViewsPagesAndCursors()
  {
    WellClusterReadRequest req;
    QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), QStringLiteral( "op-1" ) } }, &req ), QString() );
    QCOMPARE( req.view, ReadView::Summary );
    QCOMPARE( readViewName( req.view ), QStringLiteral( "summary" ) );
    for( const QString &bad : { QStringLiteral( "../x" ), QStringLiteral( "a b" ), QStringLiteral( "op/" ), QString() } )
      QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), bad } }, &req ), QStringLiteral( "operation_not_found" ) );
    QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), 5 } }, &req ), QStringLiteral( "operation_not_found" ) );
    QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), QStringLiteral( "op-1" ) },
                                              { QStringLiteral( "view" ), QStringLiteral( "raw" ) } }, &req ),
              QStringLiteral( "invalid_view" ) );
    QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), QStringLiteral( "op-1" ) },
                                              { QStringLiteral( "view" ), 5 } }, &req ),
              QStringLiteral( "invalid_request_shape" ) );
    QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), QStringLiteral( "op-1" ) },
                                              { QStringLiteral( "view" ), QJsonObject{} } }, &req ),
              QStringLiteral( "invalid_request_shape" ) );
    QVERIFY( wellClusterToolSchema( QStringLiteral( "paleo.well_cluster_read" ) ).isEmpty() ); // 只对 compute 工具给 schema
    QVERIFY( !wellClusterToolSchema( QStringLiteral( "paleo.well_cluster" ) ).isEmpty() );
    QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), QStringLiteral( "op-1" ) }, { QStringLiteral( "path" ), QStringLiteral( "x" ) } }, &req ),
              QStringLiteral( "untrusted_authority" ) );
    QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), QStringLiteral( "op-1" ) }, { QStringLiteral( "file" ), QStringLiteral( "x" ) } }, &req ),
              QStringLiteral( "invalid_request_shape" ) );
    QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), QStringLiteral( "op-1" ) }, { QStringLiteral( "first_index" ), 0 } }, &req ),
              QStringLiteral( "invalid_request_shape" ) );
    QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), QStringLiteral( "op-1" ) },
                                              { QStringLiteral( "view" ), QStringLiteral( "samples" ) },
                                              { QStringLiteral( "first_index" ), 0 }, { QStringLiteral( "count" ), 512 } }, &req ),
              QString() );
    QCOMPARE( req.view, ReadView::Samples );
    QCOMPARE( req.count, 512 );
    QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), QStringLiteral( "op-1" ) },
                                              { QStringLiteral( "view" ), QStringLiteral( "samples" ) }, { QStringLiteral( "count" ), 513 } }, &req ),
              QStringLiteral( "invalid_page_budget" ) );
    QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), QStringLiteral( "op-1" ) },
                                              { QStringLiteral( "view" ), QStringLiteral( "model" ) }, { QStringLiteral( "first_index" ), 32 } }, &req ),
              QStringLiteral( "cluster_read_out_of_range" ) );
    QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), QStringLiteral( "op-1" ) },
                                              { QStringLiteral( "view" ), QStringLiteral( "model" ) }, { QStringLiteral( "first_index" ), 31 } }, &req ),
              QString() );
    QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), QStringLiteral( "op-1" ) },
                                              { QStringLiteral( "view" ), QStringLiteral( "samples" ) },
                                              { QStringLiteral( "cursor" ), QStringLiteral( "c" ) }, { QStringLiteral( "first_index" ), 3 } }, &req ),
              QStringLiteral( "cursor_conflicts_with_first_index" ) );
    QCOMPARE( decodeWellClusterReadRequest( { { QStringLiteral( "operation_id" ), QStringLiteral( "op-1" ) },
                                              { QStringLiteral( "cursor" ), QStringLiteral( "bad\ncursor" ) } }, &req ),
              QStringLiteral( "invalid_cursor" ) );
    QCOMPARE( validateWellClusterToolArguments( QStringLiteral( "paleo.well_cluster" ), fitPrepare() ), QString() );
    QCOMPARE( validateWellClusterToolArguments( QStringLiteral( "paleo.other" ), {} ), QStringLiteral( "tool_not_found" ) );
    QCOMPARE( wellClusterReadinessCode( nullptr, QString(), false, false, false, QStringLiteral( "paleo.other" ), {}, false ),
              QStringLiteral( "tool_not_found" ) );
    QCOMPARE( wellClusterReadinessCode( nullptr, QString(), false, true, true, QStringLiteral( "paleo.well_cluster_read" ), {}, false ), QString() );
    QCOMPARE( wellClusterReadinessCode( nullptr, QString(), false, true, false, QStringLiteral( "paleo.well_cluster_read" ), {}, false ),
              QStringLiteral( "host_unavailable" ) );
    QCOMPARE( wellClusterReadinessCode( nullptr, QString(), false, false, false, QStringLiteral( "paleo.well_cluster" ), {}, false ),
              QStringLiteral( "task_service_unavailable" ) );
    // 冻结 compute / publish 不套“当前训练源在线”门；prepare 需要 catalog + sourceResolver + 模型目录。
    QCOMPARE( wellClusterReadinessCode( nullptr, QString(), false, true, true, QStringLiteral( "paleo.well_cluster" ),
                                        { { QStringLiteral( "publish_intent" ), QStringLiteral( "compute-only" ) } }, false ),
              QString() );
    QCOMPARE( wellClusterReadinessCode( nullptr, QString(), false, true, true, QStringLiteral( "paleo.well_cluster" ),
                                        { { QStringLiteral( "publish_intent" ), QStringLiteral( "publish" ) } }, false ),
              QString() );
    QCOMPARE( wellClusterReadinessCode( nullptr, QString(), false, true, false, QStringLiteral( "paleo.well_cluster" ),
                                        { { QStringLiteral( "publish_intent" ), QStringLiteral( "publish" ) } }, false ),
              QStringLiteral( "host_unavailable" ) );
  }

  void planRoundtripDigestAndIntentNormalization()
  {
    WellClusterRequest req;
    QCOMPARE( decodeWellClusterRequest( fitPrepare( QStringLiteral( "p-fit" ) ), &req ), QString() );
    WellClusterPlan plan;
    QCOMPARE( finalizeWellClusterPlan( req, &plan ), QString() );
    QCOMPARE( plan.mode, QStringLiteral( "fit" ) );
    QCOMPARE( plan.wellboreScope, QStringLiteral( "well" ) );
    QCOMPARE( plan.mdReference, QStringLiteral( "KB" ) );
    QCOMPARE( plan.parentVersionIds(), QStringList{ QStringLiteral( "ver-1" ) } );
    const QJsonObject json = plan.toJson();
    WellClusterPlan back;
    QString code;
    QVERIFY2( WellClusterPlan::fromJson( json, &back, &code ), qPrintable( code ) );
    QCOMPARE( wellClusterPlanDigest( back ), wellClusterPlanDigest( plan ) );
    QCOMPARE( back.features.size(), 2 );
    QCOMPARE( back.features.at( 1 ).depthScaleToM, 1.0 );
    // 计划损坏/被改即拒绝
    QJsonObject bad = json;
    bad.insert( QStringLiteral( "implementation_version" ), QStringLiteral( "2" ) );
    QVERIFY( !WellClusterPlan::fromJson( bad, &back, &code ) );
    QCOMPARE( code, QStringLiteral( "cluster_invalid_plan" ) );
    bad = json;
    bad.insert( QStringLiteral( "materialized" ), true );
    QVERIFY( !WellClusterPlan::fromJson( bad, &back, &code ) );
    bad = json;
    {
      QJsonArray feats = bad.value( QStringLiteral( "features" ) ).toArray();
      QJsonObject f = feats.at( 1 ).toObject();
      f.insert( QStringLiteral( "slot" ), 0 );
      feats.replace( 1, f );
      bad.insert( QStringLiteral( "features" ), feats );
    }
    QVERIFY( !WellClusterPlan::fromJson( bad, &back, &code ) );
    bad = json;
    bad.insert( QStringLiteral( "model_ref" ), modelRef() );
    QVERIFY( !WellClusterPlan::fromJson( bad, &back, &code ) );

    // APPLY 计划：model_ref/来源模型进计划，父版本只含曲线来源（未发布 FIT 不冒充 Catalog version）。
    QCOMPARE( decodeWellClusterRequest( applyPrepare( QStringLiteral( "p-apply" ) ), &req ), QString() );
    WellClusterPlan apply;
    QCOMPARE( finalizeWellClusterPlan( req, &apply ), QString() );
    QCOMPARE( apply.mode, QStringLiteral( "apply" ) );
    QCOMPARE( apply.sourceModel.fitOperationId, QStringLiteral( "op-fit" ) );
    QVERIFY( apply.sourceModel.publishedModelVersionId.isEmpty() );
    QCOMPARE( apply.parentVersionIds(), QStringList{ QStringLiteral( "ver-1" ) } );
    QVERIFY2( WellClusterPlan::fromJson( apply.toJson(), &back, &code ), qPrintable( code ) );
    QCOMPARE( back.modelRef.sha256, QString( 64, 'b' ) );
    apply.sourceModel.publishedModelVersionId = QStringLiteral( "ver-model" );
    QCOMPARE( apply.parentVersionIds(), ( QStringList{ QStringLiteral( "ver-1" ), QStringLiteral( "ver-model" ) } ) );

    // 意图规范化：省略参数 == 显式默认（同摘要）；seed/窗口/slot/模型变化必改变摘要。
    const QJsonObject baseIntent{ { QStringLiteral( "capability" ), QString::fromLatin1( kCapabilityId ) }, { QStringLiteral( "version" ), 1 },
                                  { QStringLiteral( "intent" ), QStringLiteral( "prepare" ) } };
    const QVariantMap inputs = fitPrepare().value( QStringLiteral( "inputs" ) ).toObject().toVariantMap();
    const QJsonObject omitted = normalizedWellClusterIntent( baseIntent, inputs, {}, {} );
    const QJsonObject explicitDefaults = normalizedWellClusterIntent(
        baseIntent, inputs, QVariantMap{ { QStringLiteral( "method" ), QStringLiteral( "kmeans" ) }, { QStringLiteral( "k" ), 2 },
                                         { QStringLiteral( "seed" ), QStringLiteral( "42" ) }, { QStringLiteral( "max_iterations" ), 100 } },
        {} );
    QCOMPARE( digestOf( omitted ), digestOf( explicitDefaults ) );
    QCOMPARE( omitted.value( QStringLiteral( "parameters" ) ).toObject().value( QStringLiteral( "seed" ) ).toString(), QStringLiteral( "42" ) );
    const QJsonObject otherSeed = normalizedWellClusterIntent(
        baseIntent, inputs, QVariantMap{ { QStringLiteral( "seed" ), QStringLiteral( "7" ) } }, {} );
    QVERIFY( digestOf( otherSeed ) != digestOf( omitted ) );
    QVariantMap swapped = inputs;
    {
      QJsonArray feats = twoFeatures();
      const QJsonValue first = feats.at( 0 );
      feats.replace( 0, feats.at( 1 ) );
      feats.replace( 1, first );
      swapped.insert( QStringLiteral( "features" ), feats.toVariantList() );
    }
    QVERIFY( digestOf( normalizedWellClusterIntent( baseIntent, swapped, {}, {} ) ) !=
             digestOf( omitted ) );
    QJsonObject applyArgs = applyPrepare();
    const QJsonObject applyIntent = normalizedWellClusterIntent( baseIntent, applyArgs.value( QStringLiteral( "inputs" ) ).toObject().toVariantMap(), {}, {} );
    QVERIFY( applyIntent.value( QStringLiteral( "parameters" ) ).toObject().isEmpty() );
    QVERIFY( applyIntent.value( QStringLiteral( "inputs" ) ).toObject().contains( QStringLiteral( "model_ref" ) ) );
    const QJsonObject inheritIntent =
        normalizedWellClusterIntent( baseIntent, QVariantMap{ { QStringLiteral( "source_operation_id" ), QStringLiteral( "op-1" ) } }, {}, {} );
    QCOMPARE( inheritIntent.value( QStringLiteral( "inputs" ) ).toObject().size(), 1 );
    QVERIFY( inheritIntent.value( QStringLiteral( "parameters" ) ).toObject().isEmpty() );
  }

  void resourceEstimatesHaveCheckedBoundaries()
  {
    QVERIFY( estimatePrepareResources( kMaxWindowRows, kMaxFeatures, true ).ok );
    QVERIFY( estimatePrepareResources( kMaxWindowRows + 1, 2, false ).code == QLatin1String( "cluster_window_out_of_range" ) );
    QVERIFY( estimatePrepareResources( 2, kMaxFeatures + 1, false ).code == QLatin1String( "cluster_window_out_of_range" ) );
    QVERIFY( estimatePrepareResources( 1, 2, false ).code == QLatin1String( "cluster_window_out_of_range" ) );
    // 乘积越界预拒：最大窗 × 最大 K × 最大维 × 最大迭代超出工作量上限。
    const ResourceEstimate worst = estimateComputeResources( kMaxWindowRows, kMaxWindowRows, kMaxFeatures, kMaxK, kMaxIterations, true, false );
    QVERIFY( !worst.ok );
    QCOMPARE( worst.code, QStringLiteral( "work_budget_exceeded" ) );
    const ResourceEstimate big = estimateComputeResources( kMaxWindowRows, kMaxWindowRows, 2, 2, 100, false, false );
    QVERIFY2( big.ok, qPrintable( big.code ) );
    QVERIFY( big.workOps <= kMaxWorkOps );
    // GMM 责任度缓冲永不无界：至少容纳一行 k 个 double，且不超过上限。
    const ResourceEstimate gmm = estimateComputeResources( 65536, 65536, 4, 32, 50, true, false );
    QVERIFY2( gmm.ok, qPrintable( gmm.code ) );
    QVERIFY( gmm.emBufferBytes >= qint64( 32 ) * 8 );
    QVERIFY( gmm.emBufferBytes <= kMaxEmBufferBytes );
    QCOMPARE( gmm.emBufferBytes, qint64( 65536 ) * 32 * 8 );
    const ResourceEstimate chunked = estimateComputeResources( kMaxWindowRows, kMaxWindowRows, 2, 32, 20, true, false );
    QVERIFY2( chunked.ok, qPrintable( chunked.code ) );
    QCOMPARE( chunked.emBufferBytes, qint64( 65536 ) * 32 * 8 ); // n×k×8 = 16 MiB < 64 MiB 上限 → 全量路径额度
    const ResourceEstimate kmeans = estimateComputeResources( 100, 100, 2, 2, 10, false, false );
    QCOMPARE( kmeans.emBufferBytes, 0 );
    const ResourceEstimate apply = estimateComputeResources( kMaxWindowRows, kMaxWindowRows, kMaxFeatures, kMaxK, 0, true, true );
    QVERIFY2( apply.ok, qPrintable( apply.code ) ); // APPLY 单遍 predict 不受迭代乘积限制
    QCOMPARE( apply.emBufferBytes, 0 );
    QVERIFY( !estimateComputeResources( 100, 0, 2, 2, 10, false, false ).ok );
    QVERIFY( !estimateComputeResources( 100, 101, 2, 2, 10, false, false ).ok );
    QVERIFY( !estimateComputeResources( 100, 100, 2, 33, 10, false, false ).ok );
    QVERIFY( !estimateComputeResources( 100, 100, 2, 2, 201, false, false ).ok );
    QVERIFY( !estimateComputeResources( 100, 100, 2, 2, 0, false, false ).ok );
    QVERIFY( estimateComputeResources( 100, 100, 2, 2, 0, true, true ).ok );
    QCOMPARE( estimateComputeResources( 100, 100, 2, 2, 0, true, true ).emBufferBytes, qint64( 0 ) );
    QVERIFY( kMaxRowsPortBytes == qint64( kMaxWindowRows ) * 40 );
    QCOMPARE( kMaxSnapshotBytes, qint64( kMaxWindowRows ) * ( 9 + kMaxFeatures * 9 ) + 8192 + kMaxModelBytes );
    // 预检快照字节项须与 kMaxSnapshotBytes 同口径计入 1B 有效位掩码：N×(9+9d)。
    const ResourceEstimate prepFull = estimatePrepareResources( kMaxWindowRows, kMaxFeatures, true );
    QCOMPARE( prepFull.prepareReserveBytes,
              qint64( kMaxWindowRows ) * ( qint64( kMaxFeatures ) * 25 + 2 * ( 9 + qint64( kMaxFeatures ) * 9 ) ) +
                  kMaxModelBytes + 8192 + 64LL * 1024 );
    QVERIFY( kMaxModelBytes == 64LL * 1024 && kMaxQcJsonBytes == 128LL * 1024 && kMaxSdKReadBytes == 64LL * 1024 * 1024 );
  }

private:
  static QJsonObject inheritLike( const QString &intent, const QString &source )
  {
    return { { QStringLiteral( "client_request_id" ), QStringLiteral( "i1" ) }, { QStringLiteral( "publish_intent" ), intent },
             { QStringLiteral( "inputs" ), QJsonObject{ { QStringLiteral( "source_operation_id" ), source } } } };
  }
};

PALEO_QTEST_MAIN( TestM1ClusterContract )
#include "tst_m1_cluster_contract.moc"
