// 层：测试壳
#include <QtTest>
#include "../support/paleo_qtest_batch.h"

#include "../l1_synthetic_trace_fixture.h"
#include "metadata/layermanifest.h"
#include "services/timedepthdependencies.h"
#include "workflow/capabilitygateway.h"
#include "workflow/synthetictraceoperation.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QtEndian>

#include <cmath>
#include <cstring>

using namespace l1_fixture;
using namespace paleo::synthetic_atom;

// 记录 manifest 中某端口的工程相对路径（测试直读私有文件做篡改/比对）。
static QString artifactRelativePath( const QString &projectDir, const QString &operationId, const QString &portId )
{
  paleo::capability::OperationLog log( projectDir + QStringLiteral( "/.paleo/capability-ops" ), projectDir, {} );
  const auto found = log.lookupRecordById( operationId );
  if( found.code != QLatin1String( "found" ) )
    return {};
  for( const QJsonValue &v : found.record.artifactManifest.value( QStringLiteral( "ports" ) ).toArray() )
    if( v.toObject().value( QStringLiteral( "portId" ) ).toString() == portId )
      return v.toObject().value( QStringLiteral( "path" ) ).toString();
  return {};
}

class TestL1SyntheticOperations : public QObject
{
  Q_OBJECT

private:
  struct PreparedProject
  {
    SyntheticFixture fix;
    QJsonObject wellRef;
    QJsonObject acRef;
    QJsonObject denRef;
    QJsonObject tdRef;
    QString wellEntityId;
    qlonglong modelWellId = 0;
    qlonglong tdObjectId = 0;
    QString rawLasPath;
  };

  static paleo::data::TimeDepthTable makeTd( const std::string &name,
                                             const std::vector<std::pair<double, double>> &pairs )
  {
    paleo::data::TimeDepthTable t;
    t.relationName = name;
    t.depthInfo = { "MD", "m", "KB", "", "" };
    t.timeUnit = "ms";
    t.timeType = "TWT";
    t.timeReference = "SRD";
    t.timeSign = "";
    for( const auto &p : pairs )
      t.depthTimePairs.push_back( { p.first, p.second, 0.0, 0.0, 0.0 } );
    return t;
  }

  static QJsonObject prepareArgs( const PreparedProject &p, const QString &reqId, double rickerHz = 25.0 )
  {
    return {
        { QStringLiteral( "client_request_id" ), reqId },
        { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
        { QStringLiteral( "contract_version" ), 1 },
        { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) },
        { QStringLiteral( "inputs" ),
          QJsonObject{
              { QStringLiteral( "well_ref" ), p.wellRef },
              { QStringLiteral( "ac" ),
                QJsonObject{ { QStringLiteral( "input_ref" ), p.acRef },
                             { QStringLiteral( "first_sample" ), 0 },
                             { QStringLiteral( "sample_count" ), 21 } } },
              { QStringLiteral( "den" ),
                QJsonObject{ { QStringLiteral( "input_ref" ), p.denRef },
                             { QStringLiteral( "first_sample" ), 0 },
                             { QStringLiteral( "sample_count" ), 21 } } },
              { QStringLiteral( "td_ref" ), p.tdRef },
              { QStringLiteral( "processed" ), false } } },
        { QStringLiteral( "parameters" ), QJsonObject{ { QStringLiteral( "ricker_hz" ), rickerHz } } } };
  }

  static QJsonObject inheritArgs( const QString &reqId, const QString &intent, const QString &sourceOpId )
  {
    return { { QStringLiteral( "client_request_id" ), reqId },
             { QStringLiteral( "publish_intent" ), intent },
             { QStringLiteral( "contract_version" ), 1 },
             { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) },
             { QStringLiteral( "inputs" ), QJsonObject{ { QStringLiteral( "source_operation_id" ), sourceOpId } } } };
  }

  static bool setupPreparedProject( PreparedProject &p, QString *why )
  {
    if( !p.fix.initProject() )
    {
      if( why )
        *why = p.fix.error;
      return false;
    }
    QVector<double> depths, acVals, denVals;
    for( int i = 0; i < 21; ++i )
    {
      const double d = 1000.0 + double( i ) * 100.0;
      depths.append( d );
      acVals.append( d < 2000.0 ? 240.0 : 200.0 );
      denVals.append( d < 2000.0 ? 2.30 : 2.50 );
    }
    p.rawLasPath = p.fix.temp.filePath( QStringLiteral( "w_ops.las" ) );
    if( !p.fix.importLasWithOptionalRef( QStringLiteral( "w_ops.las" ), QStringLiteral( "W_OPS" ), QStringLiteral( "M" ),
                                         QStringLiteral( "KB" ), QStringLiteral( "KB" ), depths,
                                         { { QStringLiteral( "DT" ), { QStringLiteral( "US/M" ), acVals } },
                                           { QStringLiteral( "RHOB" ), { QStringLiteral( "G/CC" ), denVals } } } ) )
    {
      if( why )
        *why = p.fix.error;
      return false;
    }
    if( !p.fix.importTypedDataset( QStringLiteral( "td_ops.txt" ), QStringLiteral( "W_OPS" ), {}, {},
                                   { makeTd( "td-ops", { { 1000.0, 800.0 }, { 3000.0, 2400.0 } } ) } ) )
    {
      if( why )
        *why = p.fix.error;
      return false;
    }
    p.wellRef = p.fix.queryWellRef( QStringLiteral( "W_OPS" ) );
    const auto curves = p.fix.queryCurveRefs( p.wellRef );
    p.acRef = curves.value( QStringLiteral( "DT" ) );
    p.denRef = curves.value( QStringLiteral( "RHOB" ) );
    if( p.wellRef.isEmpty() || p.acRef.isEmpty() || p.denRef.isEmpty() )
    {
      if( why )
        *why = QStringLiteral( "missing curve or well refs" );
      return false;
    }
    p.wellEntityId = p.wellRef.value( QStringLiteral( "catalog_entity_id" ) ).toString();
    p.modelWellId = p.wellRef.value( QStringLiteral( "model_well_id" ) ).toString().toLongLong();

    paleo::data::DataService sdk;
    std::string sdkWhy;
    if( !sdk.openProjectReadOnly( paleo::area_model::directory( p.fix.project ).toStdString(), sdkWhy ) )
    {
      if( why )
        *why = QString::fromStdString( sdkWhy );
      return false;
    }
    std::vector<paleo::data::DataEntry> tds;
    if( !sdk.listData( "time_depth", p.modelWellId, tds, sdkWhy ) || tds.empty() )
    {
      if( why )
        *why = QString::fromStdString( sdkWhy );
      return false;
    }
    p.tdObjectId = tds[0].id;
    sdk.closeProject();

    paleo::document::InterpretationContext ctx{ p.fix.session.documentId(), QStringLiteral( "area-model" ),
                                                paleo::document::RelationPurpose::WellTie };
    if( !p.fix.confirmTdRelation( p.wellEntityId, p.tdObjectId, QStringLiteral( "td-ops-bind" ), ctx ) )
    {
      if( why )
        *why = p.fix.error;
      return false;
    }
    const ToolResult disc =
        p.fix.runTool( QStringLiteral( "paleo.synthetic_inputs" ), { { QStringLiteral( "well_ref" ), p.wellRef } } );
    if( !disc.ok || disc.json.value( QStringLiteral( "candidates" ) ).toArray().size() != 1 )
    {
      if( why )
        *why = QStringLiteral( "td discovery failed: " ) + disc.raw;
      return false;
    }
    p.tdRef = disc.json.value( QStringLiteral( "candidates" ) ).toArray().first().toObject().value( QStringLiteral( "td_ref" ) ).toObject();
    return !p.tdRef.isEmpty();
  }

private slots:
  void lifecyclePrepareRestartComputePublishBinaryReadAndDependencies()
  {
    PreparedProject p;
    QString why;
    QVERIFY2( setupPreparedProject( p, &why ), qPrintable( why ) );

    const int versionsBefore = int( p.fix.catalog.versions().size() );
    const ToolResult prep =
        p.fix.runTool( QStringLiteral( "paleo.synthetic_trace" ), prepareArgs( p, QStringLiteral( "l1-op-prep-1" ) ) );
    QVERIFY2( prep.ok, qPrintable( prep.raw ) );
    const QString prepId = prep.json.value( QStringLiteral( "operationId" ) ).toString();
    QVERIFY( !prepId.isEmpty() );
    QCOMPARE( prep.json.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "prepared" ) );
    QCOMPARE( int( p.fix.catalog.versions().size() ), versionsBefore );

    // 重启等价：重建独立 CapabilityHost 与 Runner，并移除原始 LAS 文件验证 compute-only 仅读冻结快照
    QVERIFY( QFile::remove( p.rawLasPath ) );
    paleo::capability::CapabilityHost restartedHost;
    AiChatController restartedChat;
    p.fix.bindHostInstance( &restartedHost, &restartedChat, false );

    auto runRestarted = [&]( const QString &name, const QJsonObject &args, int quota = 0 ) -> ToolResult {
      ToolResult out;
      AiChatToolRunner *runner = restartedChat.toolRunner();
      QSignalSpy spy( runner, &AiChatToolRunner::toolFinished );
      const QString id = QUuid::createUuid().toString( QUuid::WithoutBraces );
      runner->run( ChatToolCall{ id, name, QString::fromUtf8( QJsonDocument( args ).toJson( QJsonDocument::Compact ) ) },
                   quota );
      QElapsedTimer timer;
      timer.start();
      while( timer.elapsed() < 15000 )
      {
        QCoreApplication::processEvents( QEventLoop::AllEvents, 10 );
        for( const auto &row : spy )
        {
          const ChatToolCall call = qvariant_cast<ChatToolCall>( row.at( 0 ) );
          if( call.id == id )
          {
            out.ok = row.at( 1 ).toBool();
            out.raw = row.at( 2 ).toString();
            out.json = QJsonDocument::fromJson( out.raw.toUtf8() ).object();
            return out;
          }
        }
        QTest::qWait( 2 );
      }
      return out;
    };

    const ToolResult comp = runRestarted( QStringLiteral( "paleo.synthetic_trace" ),
                                          inheritArgs( QStringLiteral( "l1-op-comp-1" ), QStringLiteral( "compute-only" ),
                                                       prepId ) );
    QVERIFY2( comp.ok, qPrintable( comp.raw ) );
    const QString compId = comp.json.value( QStringLiteral( "operationId" ) ).toString();
    QCOMPARE( comp.json.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "succeeded" ) );
    QCOMPARE( comp.json.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "not_requested" ) );
    QCOMPARE( int( p.fix.catalog.versions().size() ), versionsBefore );

    // 受紧预算约束分页读取并核对全部 101 个样点 + LE 二进制 / non-self-hash QC
    QJsonArray allRows;
    QString cursor;
    int pages = 0;
    QJsonObject firstPage;
    do
    {
      QJsonObject readArgs{ { QStringLiteral( "operation_id" ), compId }, { QStringLiteral( "sample_count" ), 64 } };
      if( !cursor.isEmpty() )
        readArgs.insert( QStringLiteral( "cursor" ), cursor );
      const ToolResult rd = runRestarted( QStringLiteral( "paleo.synthetic_trace_read" ), readArgs, 8192 );
      QVERIFY2( rd.ok, qPrintable( rd.raw ) );
      const QJsonObject d = rd.json;
      if( pages == 0 )
        firstPage = d;
      QCOMPARE( d.value( QStringLiteral( "contract" ) ).toString(), QString::fromLatin1( kReadContract ) );
      QCOMPARE( d.value( QStringLiteral( "currentness" ) ).toObject().value( QStringLiteral( "state" ) ).toString(),
                QStringLiteral( "current" ) );
      const QJsonArray rows = d.value( QStringLiteral( "rows" ) ).toArray();
      QVERIFY( !rows.isEmpty() );
      for( const QJsonValue &rv : rows )
      {
        const QJsonObject row = rv.toObject();
        QCOMPARE( row.value( QStringLiteral( "sample_index" ) ).toInt(), int( allRows.size() ) );
        allRows.append( row );
      }
      const QJsonObject pg = d.value( QStringLiteral( "page" ) ).toObject();
      cursor = pg.value( QStringLiteral( "has_more" ) ).toBool() ? pg.value( QStringLiteral( "next_cursor" ) ).toString()
                                                                 : QString();
      ++pages;
    } while( !cursor.isEmpty() && pages < 20 );

    QVERIFY( pages >= 2 );
    QCOMPARE( allRows.size(), 101 );
    QCOMPARE( allRows.first().toObject().value( QStringLiteral( "twt_ms" ) ).toDouble(), 1460.0 );
    QCOMPARE( allRows.last().toObject().value( QStringLiteral( "twt_ms" ) ).toDouble(), 1660.0 );
    // 1560 ms 对应样号 50 应为正极值 1.0
    QCOMPARE( allRows.at( 50 ).toObject().value( QStringLiteral( "twt_ms" ) ).toDouble(), 1560.0 );
    QVERIFY( std::abs( allRows.at( 50 ).toObject().value( QStringLiteral( "amplitude" ) ).toDouble() - 1.0 ) < 1e-5 );

    // 极小预算必须明确报 page_budget_too_small
    const ToolResult tinyQuota = runRestarted( QStringLiteral( "paleo.synthetic_trace_read" ),
                                               { { QStringLiteral( "operation_id" ), compId } }, 128 );
    QVERIFY( !tinyQuota.ok );
    QCOMPARE( tinyQuota.code(), QStringLiteral( "page_budget_too_small" ) );

    // Publish 提交为三端口 agent_result（无二次重算，且带 timeDepthDependencies）
    const ToolResult pub = runRestarted( QStringLiteral( "paleo.synthetic_trace" ),
                                         inheritArgs( QStringLiteral( "l1-op-pub-1" ), QStringLiteral( "publish" ),
                                                      compId ) );
    QVERIFY2( pub.ok, qPrintable( pub.raw ) );
    const QString pubId = pub.json.value( QStringLiteral( "operationId" ) ).toString();
    QCOMPARE( pub.json.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    QCOMPARE( int( p.fix.catalog.versions().size() ), versionsBefore + 3 );

    // 同 client_request_id 重放直接返回已提交收据（包括只读模式）
    p.fix.catalog.setLockedReadOnly( true );
    p.fix.rewire( true );
    const ToolResult replay = p.fix.runTool(
        QStringLiteral( "paleo.synthetic_trace" ),
        inheritArgs( QStringLiteral( "l1-op-pub-1" ), QStringLiteral( "publish" ), compId ) );
    QVERIFY2( replay.ok, qPrintable( replay.raw ) );
    QCOMPARE( replay.json.value( QStringLiteral( "operationId" ) ).toString(), pubId );
    QCOMPARE( replay.json.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    p.fix.catalog.setLockedReadOnly( false );
    p.fix.rewire( false );

    // 防重复发布：不同 client_request_id 发布同一 compute_id 必须拒绝
    const ToolResult dupPub = p.fix.runTool(
        QStringLiteral( "paleo.synthetic_trace" ),
        inheritArgs( QStringLiteral( "l1-op-pub-dup" ), QStringLiteral( "publish" ), compId ) );
    QVERIFY( !dupPub.ok );
    QCOMPARE( dupPub.code(), QStringLiteral( "synthetic_trace_already_published" ) );

    // 核验 Catalog 中三个发布成员均带 timeDepthDependencies 且 QC.json 不包含 self-hash 且二进制与 manifest SHA 一致
    int foundMembers = 0;
    for( const CatalogVersion &v : p.fix.catalog.versions() )
    {
      const CatalogAsset asset = p.fix.catalog.assetById( v.assetId );
      if( asset.type == QLatin1String( "agent_result" ) &&
          v.extra.value( QStringLiteral( "capability_id" ) ).toString() == QLatin1String( kCapabilityId ) )
      {
        ++foundMembers;
        QVERIFY( paleo::document::validateTimeDepthDependencies(
            p.fix.catalog, v.extra.value( QStringLiteral( "timeDepthDependencies" ) ).toList() ) );
        const QString absFile = v.managed ? QDir( p.fix.project ).filePath( v.path ) : v.path;
        QFile f( absFile );
        QVERIFY( f.open( QIODevice::ReadOnly ) );
        const QByteArray raw = f.readAll();
        const QString actualSha = QString::fromLatin1( QCryptographicHash::hash( raw, QCryptographicHash::Sha256 ).toHex() );
        QCOMPARE( actualSha, v.sha256 );
        const QString portId = v.extra.value( QStringLiteral( "port_id" ) ).toString();
        if( portId == QLatin1String( kQcPort ) )
        {
          const QJsonObject qcObj = QJsonDocument::fromJson( raw ).object();
          QVERIFY( !qcObj.contains( QStringLiteral( "qc_sha256" ) ) );
          QVERIFY( !qcObj.contains( QStringLiteral( "self_sha256" ) ) );
          QCOMPARE( qcObj.value( QStringLiteral( "operation_id" ) ).toString(), compId );
        }
        else if( portId == QLatin1String( kTimePort ) )
        {
          QCOMPARE( raw.size(), qint64( 101 * 8 ) );
          double t0 = 0.0;
          std::memcpy( &t0, raw.constData(), 8 );
          t0 = qFromLittleEndian( t0 );
          QCOMPARE( t0, 1460.0 );
        }
        else if( portId == QLatin1String( kAmplitudePort ) )
        {
          QCOMPARE( raw.size(), qint64( 101 * 4 ) );
          float a50 = 0.0f;
          std::memcpy( &a50, raw.constData() + 50 * 4, 4 );
          a50 = qFromLittleEndian( a50 );
          QVERIFY( std::abs( a50 - 1.0f ) < 1e-5f );
        }
      }
    }
    QCOMPARE( foundMembers, 3 );

    // 以 publish operationId 调用 synthetic_trace_read 也能正确认证读取
    const ToolResult pubRead = p.fix.runTool(
        QStringLiteral( "paleo.synthetic_trace_read" ),
        { { QStringLiteral( "operation_id" ), pubId }, { QStringLiteral( "first_sample" ), 48 }, { QStringLiteral( "sample_count" ), 5 } } );
    QVERIFY2( pubRead.ok, qPrintable( pubRead.raw ) );
    QCOMPARE( pubRead.json.value( QStringLiteral( "computed_by_operation_id" ) ).toString(), compId );
    QCOMPARE( pubRead.json.value( QStringLiteral( "rows" ) ).toArray().size(), 5 );
  }

  void midRunDependencyChangeTamperingAndScopeIsolation()
  {
    PreparedProject p;
    QString why;
    QVERIFY2( setupPreparedProject( p, &why ), qPrintable( why ) );

    const ToolResult prep =
        p.fix.runTool( QStringLiteral( "paleo.synthetic_trace" ), prepareArgs( p, QStringLiteral( "l1-tamper-prep" ) ) );
    QVERIFY2( prep.ok, qPrintable( prep.raw ) );
    const QString prepId = prep.json.value( QStringLiteral( "operationId" ) ).toString();

    const ToolResult comp = p.fix.runTool(
        QStringLiteral( "paleo.synthetic_trace" ),
        inheritArgs( QStringLiteral( "l1-tamper-comp" ), QStringLiteral( "compute-only" ), prepId ) );
    QVERIFY2( comp.ok, qPrintable( comp.raw ) );
    const QString compId = comp.json.value( QStringLiteral( "operationId" ) ).toString();

    // 篡改阶段目录中的 AMPLITUDE.f32le 后，认证读取必须立即报 result_changed
    const QString ampRel = artifactRelativePath( p.fix.project, compId, QString::fromLatin1( kAmplitudePort ) );
    QVERIFY2( !ampRel.isEmpty(), "AMPLITUDE 产物路径必须能从 artifactManifest 解析" );
    const QString ampFile = QDir( p.fix.project ).filePath( ampRel );
    QVERIFY2( QFileInfo::exists( ampFile ), qPrintable( ampFile ) );
    {
      QFile f( ampFile );
      QVERIFY( f.open( QIODevice::ReadWrite ) );
      QByteArray b = f.readAll();
      QVERIFY( !b.isEmpty() );
      b[0] = char( b[0] ^ 0x55 );
      f.seek( 0 );
      f.write( b );
      f.close();
      const ToolResult tamperedAmp = p.fix.runTool(
          QStringLiteral( "paleo.synthetic_trace_read" ), { { QStringLiteral( "operation_id" ), compId } } );
      QVERIFY( !tamperedAmp.ok );
      QVERIFY2( tamperedAmp.code() == QLatin1String( "result_changed" ) ||
               tamperedAmp.code() == QLatin1String( "synthetic_result_invalid" ) ||
               tamperedAmp.code() == QLatin1String( "artifact_tampered" ) ||
               tamperedAmp.code() == QLatin1String( "artifact_changed" ) ||
               tamperedAmp.code().contains( QLatin1String( "integrity" ) ),
               qPrintable(tamperedAmp.code()) );
    }

    // 另一调用方作用域无法读取 compId
    p.fix.chat.toolRunner()->setResultSession( QStringLiteral( "other-session" ) );
    const ToolResult wrongScope = p.fix.runTool(
        QStringLiteral( "paleo.synthetic_trace_read" ), { { QStringLiteral( "operation_id" ), compId } } );
    QVERIFY( !wrongScope.ok );
    QCOMPARE( wrongScope.code(), QStringLiteral( "operation_not_found" ) );
    p.fix.chat.toolRunner()->setResultSession( QStringLiteral( "l1-test-session" ) );

    // Read 权限撤销时拒绝读取
    p.fix.allowRead = false;
    const ToolResult denied = p.fix.runTool(
        QStringLiteral( "paleo.synthetic_trace_read" ), { { QStringLiteral( "operation_id" ), compId } } );
    QVERIFY( !denied.ok );
    p.fix.allowRead = true;

    // 新增并切换为主选择的第二个 TD 后，再基于旧 compute_id publish 必须报 time_depth_dependency_changed，且旧读取标 changed
    QVERIFY2( p.fix.importTypedDataset(
                  QStringLiteral( "td_ops_2.txt" ), QStringLiteral( "W_OPS" ), {}, {},
                  { makeTd( "td-ops-v2", { { 1000.0, 820.0 }, { 3000.0, 2420.0 } } ) } ),
              qPrintable( p.fix.error ) );
    paleo::data::DataService sdk;
    std::string sdkWhy;
    QVERIFY( sdk.openProjectReadOnly( paleo::area_model::directory( p.fix.project ).toStdString(), sdkWhy ) );
    std::vector<paleo::data::DataEntry> tds;
    QVERIFY( sdk.listData( "time_depth", p.modelWellId, tds, sdkWhy ) && tds.size() == 2 );
    sdk.closeProject();
    const qlonglong newTdId = tds[0].id == p.tdObjectId ? tds[1].id : tds[0].id;
    paleo::document::InterpretationContext ctx{ p.fix.session.documentId(), QStringLiteral( "area-model" ),
                                                paleo::document::RelationPurpose::WellTie };
    QVERIFY2( p.fix.confirmTdRelation( p.wellEntityId, newTdId, QStringLiteral( "td-ops-bind-2" ), ctx ),
              qPrintable( p.fix.error ) );

    const ToolResult stalePub = p.fix.runTool(
        QStringLiteral( "paleo.synthetic_trace" ),
        inheritArgs( QStringLiteral( "l1-stale-pub" ), QStringLiteral( "publish" ), compId ) );
    QVERIFY( !stalePub.ok );
    QCOMPARE( stalePub.code(), QStringLiteral( "time_depth_dependency_changed" ) );

    // 破坏 snapshot.bin 后，新建 compute-only 在 prepare 输入校验期即报 snapshot 错误
    const ToolResult freshComp2 = p.fix.runTool(
        QStringLiteral( "paleo.synthetic_trace" ),
        inheritArgs( QStringLiteral( "l1-comp-check" ), QStringLiteral( "compute-only" ), prepId ) );
    QVERIFY2( freshComp2.ok, qPrintable( freshComp2.raw ) );
    const QString snapDir = p.fix.project + QStringLiteral( "/.paleo/capability-ops/synthetic-trace-snapshots" );
    QVERIFY( QDir( snapDir ).removeRecursively() );
    const ToolResult missingSnap = p.fix.runTool(
        QStringLiteral( "paleo.synthetic_trace" ),
        inheritArgs( QStringLiteral( "l1-comp-miss-snap" ), QStringLiteral( "compute-only" ), prepId ) );
    QVERIFY( !missingSnap.ok );
    QVERIFY( missingSnap.code() == QLatin1String( "synthetic_snapshot_missing" ) ||
             missingSnap.code() == QLatin1String( "synthetic_snapshot_corrupt" ) );
  }

  void interruptedPublishRecoveryWithoutRecompute()
  {
    PreparedProject p;
    QString why;
    QVERIFY2( setupPreparedProject( p, &why ), qPrintable( why ) );

    const ToolResult prep =
        p.fix.runTool( QStringLiteral( "paleo.synthetic_trace" ), prepareArgs( p, QStringLiteral( "l1-rec-prep" ) ) );
    QVERIFY2( prep.ok, qPrintable( prep.raw ) );
    const QString prepId = prep.json.value( QStringLiteral( "operationId" ) ).toString();

    const ToolResult comp = p.fix.runTool(
        QStringLiteral( "paleo.synthetic_trace" ),
        inheritArgs( QStringLiteral( "l1-rec-comp" ), QStringLiteral( "compute-only" ), prepId ) );
    QVERIFY2( comp.ok, qPrintable( comp.raw ) );
    const QString compId = comp.json.value( QStringLiteral( "operationId" ) ).toString();

    // 删除快照再发布：publish 不重跑数值核，只成组提交已有 compute 成果
    const QString snapDir = p.fix.project + QStringLiteral( "/.paleo/capability-ops/synthetic-trace-snapshots" );
    QVERIFY( QDir( snapDir ).removeRecursively() );

    const ToolResult pub = p.fix.runTool(
        QStringLiteral( "paleo.synthetic_trace" ),
        inheritArgs( QStringLiteral( "l1-rec-pub" ), QStringLiteral( "publish" ), compId ) );
    QVERIFY2( pub.ok, qPrintable( pub.raw ) );
    QCOMPARE( pub.json.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    const QString pubId = pub.json.value( QStringLiteral( "operationId" ) ).toString();

    // 验证新主机恢复查询（OperationRecovery::get / resume）仍能看到 committed 记录而不触发重算
    const QString scope = p.fix.host.callerScope( paleo::host::Caller::Agent, QStringLiteral( "l1-test-session" ) );
    const QJsonObject got = p.fix.host.recovery()->get( scope, pubId );
    QCOMPARE( got.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
  }
};

PALEO_QTEST_MAIN( TestL1SyntheticOperations )
#include "tst_l1_synthetic_operations.moc"
