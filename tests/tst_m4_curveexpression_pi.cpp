// 层：测试壳
// tests/tst_m4_curveexpression_pi.cpp — M4 真实 Pi/Node 回环端到端验收。
#include "m4_curveexpression_fixture.h"

#include "services/piconversation.h"
#include "services/piruntime.h"
#include "workflow/pichatbridge.h"

#include <QApplication>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>

using namespace m4_fixture;
using namespace paleo;
using namespace paleo::curve_expr_atom;

namespace
{

struct ToolCall
{
  QString id, name, arguments;
};

struct Delivered
{
  QString name;
  QJsonObject arguments, envelope, payload;
  QString intent() const { return arguments.value( QStringLiteral( "publish_intent" ) ).toString(); }
  QString code() const
  {
    const QString err = payload.value( QStringLiteral( "error" ) ).toString();
    if( !err.isEmpty() )
      return err;
    const QString c = payload.value( QStringLiteral( "code" ) ).toString();
    return !c.isEmpty() ? c : envelope.value( QStringLiteral( "code" ) ).toString();
  }
};

QString compactJson( const QJsonObject &obj )
{
  return QString::fromUtf8( QJsonDocument( obj ).toJson( QJsonDocument::Compact ) );
}

ToolCall makeCall( const char *id, const QString &name, const QJsonObject &args )
{
  return { QString::fromLatin1( id ), name, compactJson( args ) };
}

int countTool( const QJsonArray &tools, const QString &name )
{
  int n = 0;
  for( const QJsonValue &v : tools )
    n += int( v.toObject().value( QStringLiteral( "function" ) ).toObject().value( QStringLiteral( "name" ) ).toString() == name );
  return n;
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
            if( line.toLower().startsWith( "content-length:" ) )
              len = line.mid( 15 ).trimmed().toInt();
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

  QString endpoint() const { return QStringLiteral( "http://127.0.0.1:%1/v1" ).arg( server.serverPort() ); }

private:
  QVector<Delivered> turnResults( const QJsonObject &body ) const
  {
    QVector<Delivered> results;
    QHash<QString, QJsonObject> calls;
    const QJsonArray messages = body.value( QStringLiteral( "messages" ) ).toArray();
    int lastUser = -1;
    for( int i = messages.size() - 1; i >= 0; --i )
      if( messages.at( i ).toObject().value( QStringLiteral( "role" ) ).toString() == QLatin1String( "user" ) )
      {
        lastUser = i;
        break;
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
      const QJsonObject env = QJsonDocument::fromJson( message.value( QStringLiteral( "content" ) ).toString().toUtf8() ).object();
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
        arr.append( QJsonObject{
            { QStringLiteral( "id" ), item.id },
            { QStringLiteral( "type" ), QStringLiteral( "function" ) },
            { QStringLiteral( "function" ),
              QJsonObject{ { QStringLiteral( "name" ), item.name }, { QStringLiteral( "arguments" ), item.arguments } } } } );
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

struct SeenState
{
  QJsonObject wellRef, refA, refB, pub1, read1, constPub, constRead;
  QString prep1Id, comp1Id, constPrepId, constCompId;
  QHash<QString, Delivered> rejected;
  int step1 = 0;
};

} // namespace

class TestM4CurveExpressionPi : public QObject
{
  Q_OBJECT
  QStringList m_sessions;

  static paleo::pi::RuntimeConfig piRuntime()
  {
    paleo::pi::RuntimeConfig cfg = paleo::pi::bundledRuntime();
    const QString root = qEnvironmentVariable( "PALEO_TEST_PI_NATIVE_ROOT" );
    const QString sha = qEnvironmentVariable( "PALEO_TEST_PI_NATIVE_SHA256" );
    if( !root.isEmpty() && !sha.isEmpty() )
      cfg = paleo::pi::RuntimeConfig{ true, root, sha };
    return cfg;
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

  void realPiDrivesCurveExpressionEndToEnd()
  {
    const paleo::pi::RuntimeConfig pi = piRuntime();
    QVERIFY2( !pi.root.isEmpty() && QFileInfo::exists( pi.root + QStringLiteral( "/pi-manifest.json" ) ),
              qPrintable( QStringLiteral( "Pi runtime missing at '%1'" ).arg( pi.root ) ) );

    HostFixture f;
    QVERIFY2( f.openHost( { standardSource() } ), qPrintable( f.error ) );
    const int versionsBefore = int( f.catalog.versions().size() );

    ScriptedModel model;
    QVERIFY( model.open() );
    AiChatController &chat = f.chat;
    m_sessions.append( chat.session().id );
    LlmConfig cfg = LlmConfig::fromParts( model.endpoint(), QStringLiteral( "controlled-fixture" ),
                                          QByteArrayLiteral( "cpp-fixture-only-key" ), false );
    cfg.timeoutMs = 120000;
    chat.setConfig( cfg );
    chat.setPiRuntime( pi );

    QSignalSpy errors( &chat, &AiChatController::errorOccurred );
    SeenState seen;
    int turnIndex = 0;
    bool m4Declared = false;
    QVector<int> m4DeclarationExpectation;
    const auto selectM4 = [&] {
      return makeCall( "s0", QLatin1String( "paleo.select_tools" ),
                       { { QStringLiteral( "mode" ), QStringLiteral( "add" ) },
                         { QStringLiteral( "tools" ), QJsonArray{ QString::fromLatin1( kToolName ),
                                                                 QString::fromLatin1( kReadToolName ) } } } );
    };

    model.script = [&]( const QVector<Delivered> &turn, QString *text ) -> QVector<ToolCall> {
      if( turn.isEmpty() )
        m4Declared = false;
      for( const Delivered &d : turn )
        if( d.name == QLatin1String( "paleo.select_tools" ) )
          m4Declared = true;
      m4DeclarationExpectation.append( m4Declared ? 1 : 0 );

      if( turn.isEmpty() )
      {
        if( turnIndex == 0 )
          return { selectM4(),
                   makeCall( "q1", QStringLiteral( "paleo.query_project" ),
                             { { QStringLiteral( "topic" ), QStringLiteral( "well_details" ) },
                               { QStringLiteral( "well_name" ), QStringLiteral( "M4-WELL" ) } } ) };
        return { selectM4() };
      }

      if( turnIndex == 0 )
      {
        const Delivered &last = turn.last();
        if( last.name == QLatin1String( "paleo.query_project" ) && seen.step1 == 0 )
        {
          seen.wellRef = last.payload.value( QStringLiteral( "well_ref" ) ).toObject();
          ++seen.step1;
          return { makeCall( "q2", QStringLiteral( "paleo.query_project" ),
                             { { QStringLiteral( "topic" ), QStringLiteral( "well_curves" ) },
                               { QStringLiteral( "well_ref" ), seen.wellRef } } ) };
        }
        if( last.name == QLatin1String( "paleo.query_project" ) && seen.step1 == 1 )
        {
          for( const QJsonValue &v : last.payload.value( QStringLiteral( "curves" ) ).toArray() )
          {
            const QJsonObject c = v.toObject();
            if( c.value( QStringLiteral( "name" ) ).toString() == QLatin1String( "A" ) )
              seen.refA = c.value( QStringLiteral( "input_ref" ) ).toObject();
            if( c.value( QStringLiteral( "name" ) ).toString() == QLatin1String( "B" ) )
              seen.refB = c.value( QStringLiteral( "input_ref" ) ).toObject();
          }
          ++seen.step1;
          return { makeCall( "p1", QLatin1String( kToolName ),
                             prepareArgs( seen.wellRef, windowObj( seen.refA, 0, 6 ),
                                          QJsonArray{ varObj( QStringLiteral( "A" ), seen.refA, 0, 6 ),
                                                      varObj( QStringLiteral( "B" ), seen.refB, 0, 6 ) },
                                          QStringLiteral( "where(A != 0, B / A, 0)" ), QStringLiteral( "RATIO" ),
                                          true, QStringLiteral( "pi-ratio-p" ) ) ) };
        }
        if( last.intent() == QLatin1String( "prepare" ) )
        {
          seen.prep1Id = last.payload.value( QStringLiteral( "operationId" ) ).toString();
          return { makeCall( "c1", QLatin1String( kToolName ),
                             inheritArgs( QStringLiteral( "pi-ratio-c" ), QStringLiteral( "compute-only" ), seen.prep1Id ) ) };
        }
        if( last.intent() == QLatin1String( "compute-only" ) )
        {
          seen.comp1Id = last.payload.value( QStringLiteral( "operationId" ) ).toString();
          return { makeCall( "pub1", QLatin1String( kToolName ),
                             inheritArgs( QStringLiteral( "pi-ratio-pub" ), QStringLiteral( "publish" ), seen.comp1Id ) ) };
        }
        seen.pub1 = last.payload;
        *text = QStringLiteral( "published " ) + seen.pub1.value( QStringLiteral( "operationId" ) ).toString();
        return {};
      }

      if( turnIndex == 1 )
      {
        if( turn.last().name == QLatin1String( "paleo.select_tools" ) )
          return { makeCall( "r1", QLatin1String( kReadToolName ),
                             { { QStringLiteral( "operation_id" ), seen.pub1.value( QStringLiteral( "operationId" ) ).toString() },
                               { QStringLiteral( "view" ), QStringLiteral( "samples" ) },
                               { QStringLiteral( "first_row" ), 0 },
                               { QStringLiteral( "row_count" ), 6 } } ) };
        seen.read1 = turn.last().payload;
        *text = QStringLiteral( "read ok" );
        return {};
      }

      if( turnIndex == 2 )
      {
        const Delivered &last = turn.last();
        if( last.name == QLatin1String( "paleo.select_tools" ) )
          return { makeCall( "c_prep", QLatin1String( kToolName ),
                             prepareArgs( seen.wellRef, windowObj( seen.refA, 0, 6 ), QJsonArray{},
                                          QStringLiteral( "2" ), QStringLiteral( "CONST2" ), true,
                                          QStringLiteral( "pi-const-p" ) ) ) };
        if( last.intent() == QLatin1String( "prepare" ) )
        {
          seen.constPrepId = last.payload.value( QStringLiteral( "operationId" ) ).toString();
          return { makeCall( "cc1", QLatin1String( kToolName ),
                             inheritArgs( QStringLiteral( "pi-const-c" ), QStringLiteral( "compute-only" ), seen.constPrepId ) ) };
        }
        if( last.intent() == QLatin1String( "compute-only" ) )
        {
          seen.constCompId = last.payload.value( QStringLiteral( "operationId" ) ).toString();
          return { makeCall( "cr1", QLatin1String( kReadToolName ),
                             { { QStringLiteral( "operation_id" ), seen.constCompId },
                               { QStringLiteral( "view" ), QStringLiteral( "samples" ) } } ) };
        }
        seen.constRead = last.payload;
        *text = QStringLiteral( "const ok" );
        return {};
      }

      if( turn.last().name == QLatin1String( "paleo.select_tools" ) )
      {
        QJsonObject badAuth = prepareArgs( seen.wellRef, windowObj( seen.refA, 0, 6 ), QJsonArray{},
                                           QStringLiteral( "2" ), QStringLiteral( "C2B" ), true,
                                           QStringLiteral( "pi-bad-auth" ) );
        badAuth.insert( QStringLiteral( "approved" ), true );
        QJsonObject badSyntax = prepareArgs( seen.wellRef, windowObj( seen.refA, 0, 6 ), QJsonArray{},
                                             QStringLiteral( "unknownfn(1)" ), QStringLiteral( "BAD" ), true,
                                             QStringLiteral( "pi-bad-syn" ) );
        return { makeCall( "x1", QLatin1String( kToolName ), badAuth ),
                 makeCall( "x2", QLatin1String( kToolName ), badSyntax ) };
      }

      for( const Delivered &d : turn )
      {
        const QString key = d.arguments.contains( QStringLiteral( "approved" ) )
                                ? QStringLiteral( "pi-bad-auth" )
                                : QStringLiteral( "pi-bad-syn" );
        seen.rejected.insert( key, d );
      }
      *text = QStringLiteral( "rejected" );
      return {};
    };

    const auto runTurn = [&]( const QString &prompt ) {
      chat.sendUserText( prompt );
      QTRY_VERIFY_WITH_TIMEOUT( !chat.streaming(), 300000 );
      QVERIFY2( errors.isEmpty(), errors.isEmpty() ? "" : qPrintable( errors.first().first().toString() ) );
    };

    runTurn( QStringLiteral( "Compute where(A!=0,B/A,0) and publish" ) );
    QCOMPARE( seen.pub1.value( QStringLiteral( "commitState" ) ).toString(), QStringLiteral( "committed" ) );
    QCOMPARE( int( f.catalog.versions().size() ), versionsBefore + 3 );

    // Simulate host restart (fresh CapabilityHost bound to same session/document & operation log).
    auto restarted = std::make_unique<paleo::capability::CapabilityHost>();
    configureCapabilityCallers( restarted.get() );
    restarted->setTaskService( &f.tasks );
    restarted->setBindingProvider( [&] {
      return captureCapabilityBinding( &f.session, &f.catalog, &f.lock, &f.selection, chat.toolRunner() );
    } );
    f.session.setHostContextProvider( [&] { return restarted->context(); } );
    bindChatToolRunner( &chat, &f.assist, &f.layers, &f.catalog, f.project, f.session.documentId(),
                        restarted.get(), &f.session );
    chat.toolRunner()->setResultSession( QString::fromLatin1( kChatSession ) );
    turnIndex = 1;
    runTurn( QStringLiteral( "Read ratio result" ) );
    QVERIFY2( seen.read1.value( QStringLiteral( "rows" ) ).toArray().size() == 6,
              qPrintable( compactJson( seen.read1 ) ) );
    QCOMPARE( seen.read1.value( QStringLiteral( "rows" ) ).toArray().at( 1 ).toObject().value( QStringLiteral( "value" ) ).toDouble(),
              4.0 );
    QCOMPARE( seen.read1.value( QStringLiteral( "unit_honesty" ) ).toObject().value( QStringLiteral( "unit_status" ) ).toString(),
              QStringLiteral( "unknown" ) );

    turnIndex = 2;
    runTurn( QStringLiteral( "Compute constant 2" ) );
    QCOMPARE( seen.constRead.value( QStringLiteral( "rows" ) ).toArray().size(), 6 );
    QCOMPARE( seen.constRead.value( QStringLiteral( "rows" ) ).toArray().at( 0 ).toObject().value( QStringLiteral( "value" ) ).toDouble(),
              2.0 );

    turnIndex = 3;
    const int versionsAfter = int( f.catalog.versions().size() );
    runTurn( QStringLiteral( "Reject illegal calls" ) );
    QCOMPARE( seen.rejected.value( QStringLiteral( "pi-bad-auth" ) ).code(), QStringLiteral( "untrusted_authority" ) );
    QCOMPARE( seen.rejected.value( QStringLiteral( "pi-bad-syn" ) ).code(),
              QStringLiteral( "curve_expression_unknown_function" ) );
    QVERIFY( !seen.rejected.value( QStringLiteral( "pi-bad-syn" ) )
                  .payload.value( QStringLiteral( "diagnostic" ) )
                  .toObject()
                  .isEmpty() );
    QCOMPARE( int( f.catalog.versions().size() ), versionsAfter );

    QCOMPARE( model.bodies.size(), m4DeclarationExpectation.size() );
    for( int bodyIndex = 0; bodyIndex < model.bodies.size(); ++bodyIndex )
    {
      const QJsonObject &body = model.bodies[bodyIndex];
      const QJsonArray tools = body.value( QStringLiteral( "tools" ) ).toArray();
      QCOMPARE( countTool( tools, QLatin1String( kToolName ) ), m4DeclarationExpectation[bodyIndex] );
      QCOMPARE( countTool( tools, QLatin1String( kReadToolName ) ), m4DeclarationExpectation[bodyIndex] );
      const QString wire = compactJson( body );
      QVERIFY( !wire.contains( QLatin1String( "host_tool_bindings" ) ) );
      QVERIFY( !wire.contains( QLatin1String( ".paleo/capability-ops" ) ) );
      QVERIFY( !wire.contains( QLatin1String( "data.sqlite" ) ) );
    }
  }
};

int main( int argc, char **argv )
{
  TestM4CurveExpressionPi tc;
  return runHostTest( &tc, argc, argv );
}
#include "tst_m4_curveexpression_pi.moc"
