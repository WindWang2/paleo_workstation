// 层：测试壳
#include "k1_trace_inversion_fixture.h"

#include "app/capabilityhostwiring.h"
#include "qgis/qgisruntime.h"
#include "services/piconversation.h"

#include <QFileInfo>
#include <QHash>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>

#include <cmath>
#include <limits>
#include <memory>

using namespace k1_fixture;
using namespace paleo::trace_inversion_atom;
using namespace paleo::trace_inversion_tools;

namespace
{

constexpr int kSamples = 64;
constexpr double kDtMs = 2.0;
constexpr double kT0Ms = -20.0;
constexpr double kAmpScale = 2.0;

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

QJsonObject prepareArgs( const QJsonObject &inputRef, const QString &reqId )
{
  return { { QStringLiteral( "client_request_id" ), reqId },
           { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
           { QStringLiteral( "contract_version" ), 1 },
           { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) },
           { QStringLiteral( "inputs" ),
             QJsonObject{ { QStringLiteral( "input_ref" ), inputRef }, { QStringLiteral( "trace_index" ), 0 } } },
           { QStringLiteral( "parameters" ),
             QJsonObject{ { QStringLiteral( "METHOD" ), QStringLiteral( "bandlimited" ) },
                          { QStringLiteral( "WAVELET_TYPE" ), QStringLiteral( "ricker" ) },
                          { QStringLiteral( "WAVELET_FREQ_HZ" ), 30.0 },
                          { QStringLiteral( "WAVELET_LENGTH_MS" ), 40.0 },
                          { QStringLiteral( "WAVELET_PHASE_DEG" ), 0.0 },
                          { QStringLiteral( "AMPLITUDE_SCALE" ), kAmpScale },
                          { QStringLiteral( "AMPLITUDE_SCALE_BASIS" ), QStringLiteral( "caller_supplied_scale" ) },
                          { QStringLiteral( "MAX_CLAMPED_FRACTION" ), 0.05 } } } };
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
    QObject::connect( &server, &QTcpServer::newConnection, &server, [this] {
      while( QTcpSocket *socket = server.nextPendingConnection() )
      {
        auto bytes = std::make_shared<QByteArray>();
        auto served = std::make_shared<bool>( false );
        QObject::connect( socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater );
        QObject::connect( socket, &QTcpSocket::readyRead, socket, [this, socket, bytes, served] {
          if( *served )
            return;
          bytes->append( socket->read( 4 * 1024 * 1024 ) );
          const int header = bytes->indexOf( "\r\n\r\n" );
          if( header < 0 )
            return;
          const int length = QString::fromUtf8( bytes->left( header ) )
                                 .section( QStringLiteral( "Content-Length:" ), 1, 1,
                                           QString::SectionCaseInsensitiveSeps )
                                 .section( QLatin1Char( '\r' ), 0, 0 )
                                 .trimmed()
                                 .toInt();
          if( length <= 0 || bytes->size() < header + 4 + length )
            return;
          *served = true;
          bodies.append( QJsonDocument::fromJson( bytes->mid( header + 4, length ) ).object() );
          const QByteArray payload = buildReply( bodies.last() );
          socket->write( "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                         QByteArray::number( payload.size() ) + "\r\nConnection: close\r\n\r\n" + payload );
          socket->disconnectFromHost();
        } );
      }
    } );
    return server.listen( QHostAddress::LocalHost, 0 );
  }

  QUrl endpoint() const
  {
    return QUrl( QStringLiteral( "http://127.0.0.1:%1/v1" ).arg( server.serverPort() ) );
  }

  static QVector<Delivered> turnResults( const QJsonObject &body )
  {
    const QJsonArray messages = body.value( QStringLiteral( "messages" ) ).toArray();
    int lastUser = -1;
    for( int i = 0; i < messages.size(); ++i )
      if( messages.at( i ).toObject().value( QStringLiteral( "role" ) ).toString() == QLatin1String( "user" ) )
        lastUser = i;
    QHash<QString, QJsonObject> calls;
    QVector<Delivered> results;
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
  QJsonObject inputRef;
  QJsonObject prepare;
  QJsonObject compute;
  QJsonObject read;
  QJsonObject readPage;
  QJsonObject publish;
  QVector<QJsonObject> pages;
  QJsonArray rows;
  QHash<QString, Delivered> rejected;
  QString assetId, versionId, prepareId, computeId, publishId, readRef;
  bool readReferenced = false;
  QString problem;
};

} // namespace

class TestK1TraceInversionPi : public QObject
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

  void realPiDrivesTraceRelativeInversionEndToEnd()
  {
    const paleo::pi::RuntimeConfig pi = piRuntime();
    QVERIFY2( !pi.root.isEmpty() && QFileInfo::exists( pi.root + QStringLiteral( "/pi-manifest.json" ) ),
              qPrintable( QStringLiteral( "Pi runtime required (non-skipping contract) missing at '%1'" ).arg( pi.root ) ) );

    SeismicProjectFixture fix;
    QVERIFY2( fix.init(), qPrintable( fix.error ) );
    const auto wav = paleo::inversion::makeRicker( 30.0, kDtMs, 41 );
    std::vector<float> refl( kSamples, 0.0f );
    refl[30] = 0.12f;
    refl[75] = -0.10f;
    refl[120] = 0.09f;
    std::vector<float> trace = convolveSame( refl, wav );
    for( float &v : trace )
      v *= float( kAmpScale );
    trace[7] = std::numeric_limits<float>::quiet_NaN();

    QVERIFY2( fix.importSegy( QStringLiteral( "pi_synth.sgy" ), makeSegy( kSamples, kDtMs, kT0Ms, { trace } ),
                              QStringLiteral( "TWT" ), QStringLiteral( "ms" ), QStringLiteral( "SRD" ),
                              QStringLiteral( "arbitrary" ), true ),
              qPrintable( fix.error ) );
    QVERIFY2( fix.bindHost(), qPrintable( fix.error ) );
    configureCapabilityCallers( fix.host.get() );

    const int versionsBefore = int( fix.catalog.versions().size() );
    resetTraceInversionKernelCallCount();

    ScriptedModel model;
    QVERIFY( model.open() );
    AiChatController &chat = *fix.controller;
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
          return { selectTools( "s2", { QString::fromLatin1( kReadToolName ) } ) };
        if( turnIndex == 2 )
          return { selectTools( "s3", { QString::fromLatin1( kComputeToolName ) } ) };
        if( turnIndex == 3 )
          return { selectTools( "s4", { QString::fromLatin1( kComputeToolName ) } ) };
        return { makeCall( "c1", QStringLiteral( "paleo.query_project" ),
                           QJsonObject{ { QStringLiteral( "topic" ), QStringLiteral( "assets" ) } } ),
                 selectTools( "s1", { QString::fromLatin1( kInputsToolName ), QString::fromLatin1( kComputeToolName ),
                                      QString::fromLatin1( kReadToolName ) } ) };
      }

      const Delivered &only = turn.last();
      if( turnIndex == 0 )
      {
        switch( turn.size() )
        {
        case 2:
        {
          const QJsonObject firstAsset = turn.first().payload.value( QStringLiteral( "assets" ) ).toArray().first().toObject();
          seen.assetId = firstAsset.value( QStringLiteral( "id" ) ).toString();
          seen.versionId = firstAsset.value( QStringLiteral( "version_id" ) ).toString();
          return { makeCall( "c2", QString::fromLatin1( kInputsToolName ),
                             QJsonObject{ { QStringLiteral( "asset_id" ), seen.assetId },
                                          { QStringLiteral( "version_id" ), seen.versionId } } ) };
        }
        case 3:
          seen.inputRef =
              only.payload.value( QStringLiteral( "candidates" ) ).toArray().first().toObject().value( QStringLiteral( "input_ref" ) ).toObject();
          return { makeCall( "c3", QString::fromLatin1( kComputeToolName ),
                             prepareArgs( seen.inputRef, QStringLiteral( "pi-prep-1" ) ) ) };
        case 4:
          seen.prepare = only.envelope;
          seen.prepareId = seen.prepare.value( QStringLiteral( "operationId" ) ).toString();
          return { makeCall( "c4", QString::fromLatin1( kComputeToolName ),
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
          return { makeCall( "c5", QString::fromLatin1( kReadToolName ),
                             QJsonObject{ { QStringLiteral( "operation_id" ), seen.computeId },
                                          { QStringLiteral( "sample_count" ), kSamples } } ) };
        if( seen.read.isEmpty() )
        {
          seen.read = only.envelope;
          const QJsonArray refs = seen.read.value( QStringLiteral( "resultRefs" ) ).toArray();
          if( seen.read.value( QStringLiteral( "data" ) ).isObject() )
          {
            seen.readPage = seen.read.value( QStringLiteral( "data" ) ).toObject();
            seen.rows = seen.readPage.value( QStringLiteral( "rows" ) ).toArray();
          }
          else if( !refs.isEmpty() )
          {
            seen.readReferenced = true;
            seen.readRef = refs.first().toObject().value( QStringLiteral( "ref" ) ).toString();
            return { makeCall( "p1", QStringLiteral( "paleo.read_result" ),
                               QJsonObject{ { QStringLiteral( "result_ref" ), seen.readRef },
                                            { QStringLiteral( "selector" ), QStringLiteral( "/rows" ) },
                                            { QStringLiteral( "page_size" ), 64 },
                                            { QStringLiteral( "max_bytes" ), 8192 } } ) };
          }
          else
            seen.problem = QStringLiteral( "read neither inlined nor referenced" );
        }
        else if( seen.readReferenced )
        {
          const QJsonObject page = only.payload;
          if( page.value( QStringLiteral( "code" ) ).toString() != QLatin1String( "ok" ) )
            seen.problem = QStringLiteral( "read_result failed: " ) + compactJson( only.envelope );
          else
          {
            seen.pages.append( page );
            for( const QJsonValue &entry : page.value( QStringLiteral( "entries" ) ).toArray() )
              seen.rows.append( entry.toObject().value( QStringLiteral( "value" ) ) );
            const QString next = page.value( QStringLiteral( "nextCursor" ) ).toString();
            if( page.value( QStringLiteral( "hasMore" ) ).toBool() && !next.isEmpty() && seen.pages.size() < 4 )
              return { makeCall( "pN", QStringLiteral( "paleo.read_result" ),
                                 QJsonObject{ { QStringLiteral( "result_ref" ), seen.readRef },
                                              { QStringLiteral( "selector" ), QStringLiteral( "/rows" ) },
                                              { QStringLiteral( "page_size" ), 64 },
                                              { QStringLiteral( "max_bytes" ), 8192 },
                                              { QStringLiteral( "cursor" ), next } } ) };
          }
        }
        int valid = 0;
        for( const QJsonValue &v : seen.rows )
          valid += int( !v.toObject().value( QStringLiteral( "reflectivity" ) ).isNull() );
        *text = seen.problem.isEmpty() ? QStringLiteral( "trace rows=%1 valid=%2" ).arg( seen.rows.size() ).arg( valid )
                                       : seen.problem;
        return {};
      }

      if( turnIndex == 2 )
      {
        if( turn.size() == 1 )
          return { makeCall( "c6", QString::fromLatin1( kComputeToolName ),
                             inheritArgs( QStringLiteral( "pi-pub-1" ), QStringLiteral( "publish" ), seen.computeId ) ) };
        seen.publish = only.envelope;
        seen.publishId = seen.publish.value( QStringLiteral( "operationId" ) ).toString();
        *text = QStringLiteral( "publish=%1" ).arg( seen.publish.value( QStringLiteral( "commitState" ) ).toString() );
        return {};
      }

      if( turn.size() == 1 )
      {
        QJsonObject withLowCut = prepareArgs( seen.inputRef, QStringLiteral( "pi-lowcut" ) );
        QJsonObject params = withLowCut.value( QStringLiteral( "parameters" ) ).toObject();
        params.insert( QStringLiteral( "LOW_CUT_HZ" ), 10.0 );
        withLowCut.insert( QStringLiteral( "parameters" ), params );

        QJsonObject withApproved = prepareArgs( seen.inputRef, QStringLiteral( "pi-approved" ) );
        withApproved.insert( QStringLiteral( "approved" ), true );

        return { makeCall( "r1", QString::fromLatin1( kComputeToolName ), withLowCut ),
                 makeCall( "r2", QString::fromLatin1( kComputeToolName ), withApproved ),
                 makeCall( "r3", QString::fromLatin1( kComputeToolName ),
                           inheritArgs( QStringLiteral( "pi-forged-src" ), QStringLiteral( "compute-only" ),
                                        QStringLiteral( "op-5f0d3c1e-0000-0000-0000-000000000000" ) ) ) };
      }

      QStringList codes;
      for( const Delivered &result : turn )
      {
        if( result.name != QLatin1String( kComputeToolName ) )
          continue;
        const char *key = result.intent() == QLatin1String( "compute-only" ) ? "pi-forged-src"
                          : result.arguments.contains( QStringLiteral( "approved" ) ) ? "pi-approved"
                                                                                      : "pi-lowcut";
        codes.append( result.code() );
        seen.rejected.insert( QLatin1String( key ), result );
      }
      *text = QStringLiteral( "rejected: " ) + codes.join( QStringLiteral( ", " ) );
      return {};
    };

    int computeCalls = 0;
    const auto runTurn = [&]( const QString &prompt ) {
      chat.sendUserText( prompt );
      QTRY_VERIFY_WITH_TIMEOUT( !chat.streaming(), 300000 );
      QVERIFY2( errors.isEmpty(), errors.isEmpty() ? "" : qPrintable( errors.first().first().toString() ) );
      int lastUser = -1;
      const QJsonArray msgs = model.bodies.last().value( QStringLiteral( "messages" ) ).toArray();
      for( int i = 0; i < msgs.size(); ++i )
        if( msgs.at( i ).toObject().value( QStringLiteral( "role" ) ).toString() == QLatin1String( "user" ) )
          lastUser = i;
      QVERIFY( lastUser >= 0 );
      for( int i = lastUser + 1; i < msgs.size(); ++i )
      {
        const QJsonObject msg = msgs.at( i ).toObject();
        if( msg.value( QStringLiteral( "role" ) ).toString() != QLatin1String( "assistant" ) )
          continue;
        for( const QJsonValue &callVal : msg.value( QStringLiteral( "tool_calls" ) ).toArray() )
        {
          const QJsonObject fn = callVal.toObject().value( QStringLiteral( "function" ) ).toObject();
          if( fn.value( QStringLiteral( "name" ) ).toString() != QLatin1String( kComputeToolName ) )
            continue;
          ++computeCalls;
          const QJsonObject a =
              QJsonDocument::fromJson( fn.value( QStringLiteral( "arguments" ) ).toString().toUtf8() ).object();
          const QString key = a.value( QStringLiteral( "client_request_id" ) ).toString();
          QVERIFY2( key.startsWith( QLatin1String( "pi-" ) ) && key.size() == 3 + 64, qPrintable( key ) );
        }
      }
    };

    // Turn 1: query_project + select_tools -> inputs -> prepare -> compute-only
    runTurn( QStringLiteral( "Run bandlimited trace relative inversion on trace 0" ) );
    QCOMPARE( rounds.size(), 5 );
    QCOMPARE( requested.size(), 5 );
    QCOMPARE( results.size(), 5 );
    for( const QList<QVariant> &r : results )
      QVERIFY2( r.at( 1 ).toBool(), qPrintable( r.at( 2 ).toString() ) );
    QVERIFY( !seen.prepareId.isEmpty() && !seen.computeId.isEmpty() && seen.prepareId != seen.computeId );
    QCOMPARE( seen.prepare.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "prepared" ) );
    QCOMPARE( seen.compute.value( QStringLiteral( "execution" ) ).toString(), QStringLiteral( "succeeded" ) );
    QCOMPARE( seen.compute.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "not_requested" ) );
    QCOMPARE( traceInversionKernelCallCount(), 1 );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore );
    const QString prepText = compactJson( seen.prepare );
    QVERIFY( prepText.contains( QLatin1String( "\"log_relative_demeaned\"" ) ) );
    QVERIFY( !prepText.contains( QLatin1String( ".paleo/" ) ) && !prepText.contains( QLatin1String( "data.sqlite" ) ) );

    // Turn 2: typed read (inline or H7 reference + read_result)
    ++turnIndex;
    runTurn( QStringLiteral( "Read all inverted trace samples" ) );
    QVERIFY2( seen.problem.isEmpty(), qPrintable( seen.problem ) );
    QCOMPARE( seen.read.value( QStringLiteral( "payloadContract" ) ).toString(), QLatin1String( kReadContract ) );
    QCOMPARE( seen.read.value( QStringLiteral( "code" ) ).toString(), QStringLiteral( "ok" ) );
    QCOMPARE( seen.rows.size(), kSamples );
    QVERIFY( seen.rows.at( 7 ).toObject().value( QStringLiteral( "reflectivity" ) ).isNull() );
    QCOMPARE( seen.rows.at( 7 ).toObject().value( QStringLiteral( "status" ) ).toString(), QStringLiteral( "missing" ) );
    QCOMPARE( traceInversionKernelCallCount(), 1 );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore );

    // Turn 3: publish -> 4 agent_result versions without re-computing
    ++turnIndex;
    runTurn( QStringLiteral( "Publish the computed trace inversion artifacts" ) );
    QCOMPARE( seen.publish.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    QVERIFY( !seen.publish.value( QStringLiteral( "commitReceiptRef" ) ).toString().isEmpty() );
    QCOMPARE( traceInversionKernelCallCount(), 1 );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore + 4 );

    // Persisted ChatSessionStore roundtrip
    ChatSession stored;
    QString err;
    QVERIFY2( ChatSessionStore::load( chat.session().id, &stored, &err ), qPrintable( err ) );
    int storedToolMsgs = 0;
    for( const ChatMessage &m : stored.messages )
      storedToolMsgs += int( m.role == ChatRole::Tool );
    QCOMPARE( storedToolMsgs, results.size() );

    // Turn 4: 3 illegal requests rejected with zero new versions
    ++turnIndex;
    const int versionsAfterPub = int( fix.catalog.versions().size() );
    runTurn( QStringLiteral( "Try invalid parameters and authority overrides" ) );
    QCOMPARE( seen.rejected.size(), 3 );
    QVERIFY2( seen.rejected.value( QStringLiteral( "pi-lowcut" ) )
                  .code()
                  .contains( QLatin1String( "trace_inversion_param_unknown" ) ),
              qPrintable( seen.rejected.value( QStringLiteral( "pi-lowcut" ) ).code() ) );
    QVERIFY2( seen.rejected.value( QStringLiteral( "pi-approved" ) )
                  .code()
                  .contains( QLatin1String( "untrusted_authority" ) ),
              qPrintable( seen.rejected.value( QStringLiteral( "pi-approved" ) ).code() ) );
    QVERIFY( !seen.rejected.value( QStringLiteral( "pi-forged-src" ) ).code().isEmpty() );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsAfterPub );
    QVERIFY( chat.messages().last().content.startsWith( QStringLiteral( "rejected: " ) ) );

    // Wire hygiene across every model request body (M3: declared after select_tools)
    int inputsDeclared = 0;
    int computeDeclared = 0;
    int readDeclared = 0;
    for( const QJsonObject &body : model.bodies )
    {
      const QJsonArray tools = body.value( QStringLiteral( "tools" ) ).toArray();
      const int cInputs = countTool( tools, QString::fromLatin1( kInputsToolName ) );
      const int cCompute = countTool( tools, QString::fromLatin1( kComputeToolName ) );
      const int cRead = countTool( tools, QString::fromLatin1( kReadToolName ) );
      QVERIFY( cInputs <= 1 );
      QVERIFY( cCompute <= 1 );
      QVERIFY( cRead <= 1 );
      inputsDeclared += cInputs;
      computeDeclared += cCompute;
      readDeclared += cRead;
      QCOMPARE( body.value( QStringLiteral( "tool_choice" ) ).toString(), QStringLiteral( "auto" ) );
      const QString wire = compactJson( body );
      QVERIFY( !wire.contains( QLatin1String( "host_tool_bindings" ) ) );
      QVERIFY( !wire.contains( QLatin1String( "host_turn_id" ) ) );
      QVERIFY( !wire.contains( QLatin1String( ".paleo/capability-ops" ) ) );
      QVERIFY( !wire.contains( QLatin1String( "data.sqlite" ) ) );
    }
    QVERIFY( inputsDeclared >= 1 );
    QVERIFY( computeDeclared >= 1 );
    QVERIFY( readDeclared >= 1 );
    QCOMPARE( computeCalls, 6 );
    QCOMPARE( model.bodies.size(), rounds.size() );
  }
};

int main( int argc, char **argv )
{
  TestK1TraceInversionPi test;
  return k1_fixture::runHostTest( &test, argc, argv );
}

#include "tst_k1_trace_inversion_pi.moc"
