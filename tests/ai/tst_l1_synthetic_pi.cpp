// 层：测试壳
#include "../support/paleo_qtest_batch.h"
#include "../l1_synthetic_trace_fixture.h"
#include "services/piconversation.h"

#include <QFileInfo>
#include <QHash>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>

#include <cmath>
#include <memory>

using namespace l1_fixture;
using namespace paleo::synthetic_atom;
using namespace paleo::synthetic_tools;

namespace
{

struct ToolCall
{
  QString id;
  QString name;
  QString arguments;
};

struct Delivered
{
  QString name;
  QJsonObject arguments;
  QJsonObject envelope;
  QJsonObject payload;
  QString code() const
  {
    const QString err = payload.value( QStringLiteral( "error" ) ).toString();
    if( !err.isEmpty() )
      return err;
    const QString pCode = payload.value( QStringLiteral( "code" ) ).toString();
    if( !pCode.isEmpty() )
      return pCode;
    return envelope.value( QStringLiteral( "code" ) ).toString();
  }
  QString intent() const { return arguments.value( QStringLiteral( "publish_intent" ) ).toString(); }
};

QString compactJson( const QJsonObject &obj )
{
  return QString::fromUtf8( QJsonDocument( obj ).toJson( QJsonDocument::Compact ) );
}

ToolCall makeCall( const char *id, const QString &name, const QJsonObject &args )
{
  return { QString::fromLatin1( id ), name, compactJson( args ) };
}

QJsonObject prepareArgs( const QJsonObject &wellRef, const QJsonObject &acRef, const QJsonObject &denRef,
                         const QJsonObject &tdRef, const QString &reqId )
{
  return {
      { QStringLiteral( "client_request_id" ), reqId },
      { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
      { QStringLiteral( "contract_version" ), 1 },
      { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) },
      { QStringLiteral( "inputs" ),
        QJsonObject{
            { QStringLiteral( "well_ref" ), wellRef },
            { QStringLiteral( "ac" ),
              QJsonObject{ { QStringLiteral( "input_ref" ), acRef },
                           { QStringLiteral( "first_sample" ), 0 },
                           { QStringLiteral( "sample_count" ), 21 } } },
            { QStringLiteral( "den" ),
              QJsonObject{ { QStringLiteral( "input_ref" ), denRef },
                           { QStringLiteral( "first_sample" ), 0 },
                           { QStringLiteral( "sample_count" ), 21 } } },
            { QStringLiteral( "td_ref" ), tdRef },
            { QStringLiteral( "processed" ), false } } },
      { QStringLiteral( "parameters" ), QJsonObject{ { QStringLiteral( "ricker_hz" ), 25.0 } } } };
}

QJsonObject inheritArgs( const QString &reqId, const QString &intent, const QString &sourceOpId )
{
  return { { QStringLiteral( "client_request_id" ), reqId },
           { QStringLiteral( "publish_intent" ), intent },
           { QStringLiteral( "contract_version" ), 1 },
           { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) },
           { QStringLiteral( "inputs" ), QJsonObject{ { QStringLiteral( "source_operation_id" ), sourceOpId } } } };
}

class ScriptedModel
{
public:
  QTcpServer server;
  QVector<QJsonObject> bodies;
  std::function<QVector<ToolCall>( const QVector<Delivered> &results, QString *text )> script;

  bool open()
  {
    QObject::connect( &server, &QTcpServer::newConnection, [this] {
      while( QTcpSocket *sock = server.nextPendingConnection() )
      {
        auto buf = std::make_shared<QByteArray>();
        QObject::connect( sock, &QTcpSocket::readyRead, [this, sock, buf] {
          buf->append( sock->readAll() );
          const int sep = buf->indexOf( "\r\n\r\n" );
          if( sep < 0 )
            return;
          const QByteArray head = buf->left( sep );
          int len = 0;
          for( const QByteArray &line : head.split( '\n' ) )
          {
            if( line.toLower().startsWith( "content-length:" ) )
              len = line.mid( 15 ).trimmed().toInt();
          }
          if( buf->size() < sep + 4 + len )
            return;
          const QJsonObject body = QJsonDocument::fromJson( buf->mid( sep + 4, len ) ).object();
          bodies.append( body );
          const QByteArray payload = buildReply( body );
          sock->write( QByteArray( "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " ) +
                       QByteArray::number( payload.size() ) + QByteArray( "\r\nConnection: close\r\n\r\n" ) + payload );
          sock->flush();
          sock->disconnectFromHost();
        } );
      }
    } );
    return server.listen( QHostAddress::LocalHost, 0 );
  }

  QString endpoint() const
  {
    return QStringLiteral( "http://127.0.0.1:%1/v1" ).arg( server.serverPort() );
  }

private:
  QVector<Delivered> turnResults( const QJsonObject &body ) const
  {
    QVector<Delivered> results;
    QHash<QString, QJsonObject> calls;
    const QJsonArray messages = body.value( QStringLiteral( "messages" ) ).toArray();
    int lastUser = -1;
    for( int i = messages.size() - 1; i >= 0; --i )
    {
      if( messages.at( i ).toObject().value( QStringLiteral( "role" ) ).toString() == QLatin1String( "user" ) )
      {
        lastUser = i;
        break;
      }
    }
    for( int i = lastUser + 1; i < messages.size(); ++i )
    {
      const QJsonObject message = messages.at( i ).toObject();
      const QString role = message.value( QStringLiteral( "role" ) ).toString();
      if( role == QLatin1String( "assistant" ) )
      {
        for( const QJsonValue &val : message.value( QStringLiteral( "tool_calls" ) ).toArray() )
        {
          const QJsonObject entry = val.toObject();
          calls.insert( entry.value( QStringLiteral( "id" ) ).toString(),
                        entry.value( QStringLiteral( "function" ) ).toObject() );
        }
        continue;
      }
      if( role != QLatin1String( "tool" ) )
        continue;
      const QJsonObject fn = calls.value( message.value( QStringLiteral( "tool_call_id" ) ).toString() );
      const QJsonObject env =
          QJsonDocument::fromJson( message.value( QStringLiteral( "content" ) ).toString().toUtf8() ).object();
      Delivered d;
      d.name = fn.value( QStringLiteral( "name" ) ).toString();
      d.arguments = QJsonDocument::fromJson( fn.value( QStringLiteral( "arguments" ) ).toString().toUtf8() ).object();
      d.envelope = env;
      d.payload = env.value( QStringLiteral( "data" ) ).isObject() ? env.value( QStringLiteral( "data" ) ).toObject() : env;
      results.append( d );
    }
    return results;
  }

  QByteArray buildReply( const QJsonObject &body )
  {
    QString text;
    const QVector<ToolCall> calls = script ? script( turnResults( body ), &text ) : QVector<ToolCall>{};
    QJsonObject message{ { QStringLiteral( "role" ), QStringLiteral( "assistant" ) },
                         { QStringLiteral( "content" ), calls.isEmpty() ? text : QString() } };
    if( !calls.isEmpty() )
    {
      QJsonArray arr;
      for( const ToolCall &item : calls )
      {
        arr.append( QJsonObject{
            { QStringLiteral( "id" ), item.id },
            { QStringLiteral( "type" ), QStringLiteral( "function" ) },
            { QStringLiteral( "function" ),
              QJsonObject{ { QStringLiteral( "name" ), item.name }, { QStringLiteral( "arguments" ), item.arguments } } } } );
      }
      message.insert( QStringLiteral( "tool_calls" ), arr );
    }
    return QJsonDocument(
               QJsonObject{ { QStringLiteral( "choices" ),
                              QJsonArray{ QJsonObject{ { QStringLiteral( "message" ), message },
                                                       { QStringLiteral( "finish_reason" ),
                                                         calls.isEmpty() ? QStringLiteral( "stop" )
                                                                         : QStringLiteral( "tool_calls" ) } } } } } )
        .toJson( QJsonDocument::Compact );
  }
};

int countTool( const QJsonArray &tools, const QString &name )
{
  int n = 0;
  for( const QJsonValue &v : tools )
    n += int( v.toObject().value( QStringLiteral( "function" ) ).toObject().value( QStringLiteral( "name" ) ).toString() ==
              name );
  return n;
}

struct Seen
{
  QJsonObject wellRef;
  QJsonObject acRef;
  QJsonObject denRef;
  QJsonObject tdRef;
  QJsonObject prepare;
  QJsonObject compute;
  QJsonObject publish;
  QJsonArray rows;
  QHash<QString, Delivered> rejected;
  QString prepareId, computeId, publishId, nextCursor;
  int readPages = 0;
  QString problem;
};

} // namespace

class TestL1SyntheticPi : public QObject
{
  Q_OBJECT
  QStringList m_sessions;

  static paleo::pi::RuntimeConfig piRuntime()
  {
    paleo::pi::RuntimeConfig config = paleo::pi::bundledRuntime();
    const QString root = qEnvironmentVariable( "PALEO_TEST_PI_NATIVE_ROOT" );
    const QString sha = qEnvironmentVariable( "PALEO_TEST_PI_NATIVE_SHA256" );
    if( !root.isEmpty() && !sha.isEmpty() )
      config = paleo::pi::RuntimeConfig{ true, root, sha };
    return config;
  }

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

private slots:
  void initTestCase() { QStandardPaths::setTestModeEnabled( true ); }
  void cleanup()
  {
    for( const QString &id : m_sessions )
    {
      QString err;
      ChatSessionStore::remove( id, &err );
    }
    m_sessions.clear();
  }

  void realPiDrivesSyntheticTraceEndToEnd()
  {
    const paleo::pi::RuntimeConfig pi = piRuntime();
    QVERIFY2( !pi.root.isEmpty() && QFileInfo::exists( pi.root + QStringLiteral( "/pi-manifest.json" ) ),
              qPrintable( QStringLiteral( "Pi runtime required (non-skipping contract) missing at '%1'" ).arg( pi.root ) ) );

    SyntheticFixture fix;
    QVERIFY2( fix.initProject( false ), qPrintable( fix.error ) );

    QVector<double> depths, acVals, denVals;
    for( int i = 0; i < 21; ++i )
    {
      const double d = 1000.0 + double( i ) * 100.0;
      depths.append( d );
      acVals.append( d < 2000.0 ? 240.0 : 200.0 );
      denVals.append( d < 2000.0 ? 2.30 : 2.50 );
    }
    QVERIFY2( fix.importLasWithOptionalRef( QStringLiteral( "pi_synth.las" ), QStringLiteral( "W_PI" ), QStringLiteral( "M" ),
                                            QStringLiteral( "KB" ), QStringLiteral( "KB" ), depths,
                                            { { QStringLiteral( "DT" ), { QStringLiteral( "US/M" ), acVals } },
                                              { QStringLiteral( "RHOB" ), { QStringLiteral( "G/CC" ), denVals } } } ),
              qPrintable( fix.error ) );
    QVERIFY2( fix.importTypedDataset( QStringLiteral( "td_pi.txt" ), QStringLiteral( "W_PI" ), {}, {},
                                      { makeTd( "td-pi", { { 1000.0, 800.0 }, { 3000.0, 2400.0 } } ) } ),
              qPrintable( fix.error ) );

    const QJsonObject wellPre = fix.queryWellRef( QStringLiteral( "W_PI" ) );
    QVERIFY( !wellPre.isEmpty() );
    paleo::data::DataService sdk;
    std::string why;
    QVERIFY( sdk.openProjectReadOnly( paleo::area_model::directory( fix.project ).toStdString(), why ) );
    std::vector<paleo::data::DataEntry> tds;
    const qlonglong modelWellId = wellPre.value( QStringLiteral( "model_well_id" ) ).toString().toLongLong();
    QVERIFY( sdk.listData( "time_depth", modelWellId, tds, why ) && tds.size() == 1 );
    sdk.closeProject();
    paleo::document::InterpretationContext ctx{ fix.session.documentId(), QStringLiteral( "area-model" ),
                                                paleo::document::RelationPurpose::WellTie };
    QVERIFY2( fix.confirmTdRelation( wellPre.value( QStringLiteral( "catalog_entity_id" ) ).toString(), tds[0].id,
                                     QStringLiteral( "td-pi-bind" ), ctx ),
              qPrintable( fix.error ) );

    const int versionsBefore = int( fix.catalog.versions().size() );

    ScriptedModel model;
    QVERIFY( model.open() );
    AiChatController &chat = fix.chat;
    m_sessions.append( chat.session().id );
    LlmConfig cfg = LlmConfig::fromParts( model.endpoint(), QStringLiteral( "controlled-fixture" ),
                                          QByteArrayLiteral( "cpp-fixture-only-key" ), false );
    cfg.timeoutMs = 120000;
    chat.setConfig( cfg );
    chat.setPiRuntime( pi );

    QSignalSpy results( &chat, &AiChatController::toolResultReady );
    QSignalSpy errors( &chat, &AiChatController::errorOccurred );
    QSignalSpy rounds( chat.piBridge(), &PiChatBridge::modelRequested );
    QSignalSpy requested( chat.piBridge(), &PiChatBridge::toolRequested );

    Seen seen;
    int turnIndex = 0;
    model.script = [&]( const QVector<Delivered> &turn, QString *text ) -> QVector<ToolCall> {
      const auto selectTools = [&]( const char *id, const QStringList &names ) {
        QJsonArray arr;
        for( const QString &n : names )
          arr.append( n );
        return makeCall( id, QStringLiteral( "paleo.select_tools" ),
                         QJsonObject{ { QStringLiteral( "mode" ), QStringLiteral( "add" ) },
                                      { QStringLiteral( "tools" ), arr } } );
      };
      if( turn.isEmpty() )
      {
        if( turnIndex == 1 )
          return { selectTools( "s2", { QString::fromLatin1( kReadTool ) } ) };
        if( turnIndex == 2 )
          return { selectTools( "s3", { QString::fromLatin1( kComputeTool ) } ) };
        if( turnIndex == 3 )
          return { selectTools( "s4", { QString::fromLatin1( kComputeTool ) } ) };
        return { makeCall( "c1", QStringLiteral( "paleo.query_project" ),
                           QJsonObject{ { QStringLiteral( "topic" ), QStringLiteral( "wells" ) } } ),
                 selectTools( "s1", { QString::fromLatin1( kInputsTool ), QString::fromLatin1( kComputeTool ),
                                      QString::fromLatin1( kReadTool ) } ) };
      }

      const Delivered &only = turn.last();
      if( turnIndex == 0 )
      {
        switch( turn.size() )
        {
        case 2:
          seen.wellRef = turn.first().payload.value( QStringLiteral( "wells" ) ).toArray().first().toObject().value( QStringLiteral( "well_ref" ) ).toObject();
          return { makeCall( "c2", QStringLiteral( "paleo.query_project" ),
                             QJsonObject{ { QStringLiteral( "topic" ), QStringLiteral( "well_curves" ) },
                                          { QStringLiteral( "well_ref" ), seen.wellRef } } ) };
        case 3:
          for( const QJsonValue &cv : only.payload.value( QStringLiteral( "curves" ) ).toArray() )
          {
            const QJsonObject obj = cv.toObject();
            if( obj.value( QStringLiteral( "name" ) ).toString() == QLatin1String( "DT" ) )
              seen.acRef = obj.value( QStringLiteral( "input_ref" ) ).toObject();
            else if( obj.value( QStringLiteral( "name" ) ).toString() == QLatin1String( "RHOB" ) )
              seen.denRef = obj.value( QStringLiteral( "input_ref" ) ).toObject();
          }
          return { makeCall( "c3", QString::fromLatin1( kInputsTool ),
                             QJsonObject{ { QStringLiteral( "well_ref" ), seen.wellRef } } ) };
        case 4:
          seen.tdRef = only.payload.value( QStringLiteral( "candidates" ) ).toArray().first().toObject().value( QStringLiteral( "td_ref" ) ).toObject();
          return { makeCall( "c4", QString::fromLatin1( kComputeTool ),
                             prepareArgs( seen.wellRef, seen.acRef, seen.denRef, seen.tdRef, QStringLiteral( "pi-prep-1" ) ) ) };
        case 5:
          seen.prepare = only.envelope;
          seen.prepareId = seen.prepare.value( QStringLiteral( "operationId" ) ).toString();
          return { makeCall( "c5", QString::fromLatin1( kComputeTool ),
                             inheritArgs( QStringLiteral( "pi-comp-1" ), QStringLiteral( "compute-only" ), seen.prepareId ) ) };
        default:
          seen.compute = only.envelope;
          seen.computeId = seen.compute.value( QStringLiteral( "operationId" ) ).toString();
          *text = QStringLiteral( "computed %1 %2" )
                      .arg( seen.compute.value( QStringLiteral( "execution" ) ).toString(), seen.computeId );
          return {};
        }
      }

      if( turnIndex == 1 )
      {
        if( turn.size() == 1 )
        {
          QJsonObject args{ { QStringLiteral( "operation_id" ), seen.computeId },
                            { QStringLiteral( "sample_count" ), 64 } };
          if( !seen.nextCursor.isEmpty() )
          {
            args.insert( QStringLiteral( "cursor" ), seen.nextCursor );
            seen.nextCursor.clear();
          }
          return { makeCall( "c6", QString::fromLatin1( kReadTool ), args ) };
        }
        const QJsonObject d = only.payload;
        if( d.value( QStringLiteral( "code" ) ).toString() != QLatin1String( "ok" ) )
        {
          seen.problem = QStringLiteral( "read failed: " ) + compactJson( only.envelope );
          *text = seen.problem;
          return {};
        }
        ++seen.readPages;
        for( const QJsonValue &rv : d.value( QStringLiteral( "rows" ) ).toArray() )
          seen.rows.append( rv );
        const QJsonObject pg = d.value( QStringLiteral( "page" ) ).toObject();
        const QString next = pg.value( QStringLiteral( "next_cursor" ) ).toString();
        if( pg.value( QStringLiteral( "has_more" ) ).toBool() && !next.isEmpty() && seen.readPages < 8 )
        {
          if( turn.size() < 3 )
          {
            return { makeCall( "c6b", QString::fromLatin1( kReadTool ),
                               QJsonObject{ { QStringLiteral( "operation_id" ), seen.computeId },
                                            { QStringLiteral( "cursor" ), next },
                                            { QStringLiteral( "sample_count" ), 64 } } ) };
          }
          seen.nextCursor = next;
          *text = QStringLiteral( "read partial rows=%1" ).arg( seen.rows.size() );
          return {};
        }
        *text = QStringLiteral( "read rows=%1" ).arg( seen.rows.size() );
        return {};
      }

      if( turnIndex == 2 )
      {
        if( turn.size() == 1 )
          return { makeCall( "c7", QString::fromLatin1( kComputeTool ),
                             inheritArgs( QStringLiteral( "pi-pub-1" ), QStringLiteral( "publish" ), seen.computeId ) ) };
        seen.publish = only.envelope;
        seen.publishId = seen.publish.value( QStringLiteral( "operationId" ) ).toString();
        *text = QStringLiteral( "publish=%1" ).arg( seen.publish.value( QStringLiteral( "commitState" ) ).toString() );
        return {};
      }

      if( turn.size() == 1 )
      {
        QJsonObject badFreq = prepareArgs( seen.wellRef, seen.acRef, seen.denRef, seen.tdRef, QStringLiteral( "pi-freq" ) );
        badFreq.insert( QStringLiteral( "parameters" ), QJsonObject{ { QStringLiteral( "ricker_hz" ), 300.0 } } );

        QJsonObject withApproved =
            prepareArgs( seen.wellRef, seen.acRef, seen.denRef, seen.tdRef, QStringLiteral( "pi-approved" ) );
        withApproved.insert( QStringLiteral( "approved" ), true );

        return { makeCall( "r1", QString::fromLatin1( kComputeTool ), badFreq ),
                 makeCall( "r2", QString::fromLatin1( kComputeTool ), withApproved ) };
      }

      QStringList codes;
      for( const Delivered &result : turn )
      {
        if( result.name != QLatin1String( kComputeTool ) )
          continue;
        const char *key = result.arguments.contains( QStringLiteral( "approved" ) ) ? "pi-approved" : "pi-freq";
        codes.append( result.code() );
        seen.rejected.insert( QLatin1String( key ), result );
      }
      *text = QStringLiteral( "rejected: " ) + codes.join( QStringLiteral( ", " ) );
      return {};
    };

    const auto runTurn = [&]( const QString &prompt ) {
      chat.sendUserText( prompt );
      QTRY_VERIFY_WITH_TIMEOUT( !chat.streaming(), 300000 );
      QVERIFY2( errors.isEmpty(), errors.isEmpty() ? "" : qPrintable( errors.first().first().toString() ) );
    };

    // Turn 1: query_project(wells)+select_tools -> well_curves -> synthetic_inputs -> prepare -> compute-only
    runTurn( QStringLiteral( "Compute synthetic trace for W_PI" ) );
    QCOMPARE( rounds.size(), 6 );
    QCOMPARE( requested.size(), 6 );
    QCOMPARE( results.size(), 6 );
    for( const QList<QVariant> &r : results )
      QVERIFY2( r.at( 1 ).toBool(), qPrintable( r.at( 2 ).toString() ) );
    QVERIFY( !seen.prepareId.isEmpty() && !seen.computeId.isEmpty() && seen.prepareId != seen.computeId );
    QCOMPARE( seen.prepare.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "prepared" ) );
    QCOMPARE( seen.compute.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "succeeded" ) );
    QCOMPARE( seen.compute.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "not_requested" ) );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore );

    // Turn 2: paged synthetic_trace_read (continue via cursor across turn boundary if needed)
    ++turnIndex;
    runTurn( QStringLiteral( "Read synthetic trace samples" ) );
    if( !seen.nextCursor.isEmpty() )
      runTurn( QStringLiteral( "Continue reading remaining synthetic trace samples" ) );
    QVERIFY2( seen.problem.isEmpty(), qPrintable( seen.problem ) );
    QCOMPARE( seen.rows.size(), 101 );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore );

    // Turn 3: publish -> 3 agent_result versions
    ++turnIndex;
    runTurn( QStringLiteral( "Publish synthetic trace results" ) );
    QCOMPARE( seen.publish.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    QVERIFY( !seen.publish.value( QStringLiteral( "commitReceiptRef" ) ).toString().isEmpty() );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore + 3 );

    // Turn 4: illegal requests rejected with zero new versions
    ++turnIndex;
    const int versionsAfterPub = int( fix.catalog.versions().size() );
    runTurn( QStringLiteral( "Try invalid parameters and authority override" ) );
    QCOMPARE( seen.rejected.size(), 2 );
    QVERIFY( seen.rejected.value( QStringLiteral( "pi-freq" ) ).code().contains( QLatin1String( "synthetic_frequency_out_of_range" ) ) );
    QVERIFY( seen.rejected.value( QStringLiteral( "pi-approved" ) ).code().contains( QLatin1String( "untrusted_authority" ) ) );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsAfterPub );

    int inputsDeclared = 0;
    int computeDeclared = 0;
    int readDeclared = 0;
    for( const QJsonObject &body : model.bodies )
    {
      const QJsonArray tools = body.value( QStringLiteral( "tools" ) ).toArray();
      const int cInputs = countTool( tools, QString::fromLatin1( kInputsTool ) );
      const int cCompute = countTool( tools, QString::fromLatin1( kComputeTool ) );
      const int cRead = countTool( tools, QString::fromLatin1( kReadTool ) );
      QVERIFY( cInputs <= 1 );
      QVERIFY( cCompute <= 1 );
      QVERIFY( cRead <= 1 );
      inputsDeclared += cInputs;
      computeDeclared += cCompute;
      readDeclared += cRead;
      const QString wire = compactJson( body );
      QVERIFY( !wire.contains( QLatin1String( "host_tool_bindings" ) ) );
      QVERIFY( !wire.contains( QLatin1String( "host_turn_id" ) ) );
      QVERIFY( !wire.contains( QLatin1String( ".paleo/capability-ops" ) ) );
      QVERIFY( !wire.contains( QLatin1String( "data.sqlite" ) ) );
    }
    QVERIFY( inputsDeclared >= 1 );
    QVERIFY( computeDeclared >= 1 );
    QVERIFY( readDeclared >= 1 );
  }
};

PALEO_QTEST_MAIN( TestL1SyntheticPi )
#include "tst_l1_synthetic_pi.moc"
