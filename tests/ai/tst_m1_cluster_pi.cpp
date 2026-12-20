// 层：测试壳
// M1 真实 Pi 进程验收：受控模型端点驱动生产 Controller/Runner/Host/服务，多轮完成
// 查询训练井 → FIT prepare/compute → model/samples 读 → 查询另一井 → APPLY prepare/compute → 显式 publish，
// 并验证非法请求（越权键、APPLY 携带拟合参数、seed 非字符串）被拒绝且不产生新版本。
#include "../support/paleo_qtest_batch.h"
#include "../m1_cluster_fixture.h"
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

using namespace m1_fixture;
using namespace paleo::well_cluster;
using namespace paleo::well_cluster_tools;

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
};

QString compactJson( const QJsonObject &obj )
{
  return QString::fromUtf8( QJsonDocument( obj ).toJson( QJsonDocument::Compact ) );
}

ToolCall makeCall( const char *id, const QString &name, const QJsonObject &args )
{
  return { QString::fromLatin1( id ), name, compactJson( args ) };
}

QJsonObject featuresOf( const QHash<QString, QJsonObject> &curves, const QStringList &names, int first, int count )
{
  QJsonArray features;
  int slot = 0;
  for( const QString &name : names )
    features.append( QJsonObject{ { QStringLiteral( "slot" ), slot++ }, { QStringLiteral( "curve_name" ), name },
                                  { QStringLiteral( "window" ), QJsonObject{ { QStringLiteral( "input_ref" ), curves.value( name ) },
                                                                           { QStringLiteral( "first_sample" ), first },
                                                                           { QStringLiteral( "sample_count" ), count } } } } );
  return { { QStringLiteral( "features" ), features } };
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
          calls.insert( entry.value( QStringLiteral( "id" ) ).toString(), entry.value( QStringLiteral( "function" ) ).toObject() );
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
      {
        arr.append( QJsonObject{ { QStringLiteral( "id" ), item.id },
                                 { QStringLiteral( "type" ), QStringLiteral( "function" ) },
                                 { QStringLiteral( "function" ),
                                   QJsonObject{ { QStringLiteral( "name" ), item.name }, { QStringLiteral( "arguments" ), item.arguments } } } } );
      }
      message.insert( QStringLiteral( "tool_calls" ), arr );
    }
    return QJsonDocument( QJsonObject{ { QStringLiteral( "choices" ),
                                        QJsonArray{ QJsonObject{ { QStringLiteral( "message" ), message },
                                                                 { QStringLiteral( "finish_reason" ),
                                                                   calls.isEmpty() ? QStringLiteral( "stop" ) : QStringLiteral( "tool_calls" ) } } } } } )
               .toJson( QJsonDocument::Compact );
  }
};

int countTool( const QJsonArray &tools, const QString &name )
{
  int n = 0;
  for( const QJsonValue &v : tools )
    n += int( v.toObject().value( QStringLiteral( "function" ) ).toObject().value( QStringLiteral( "name" ) ).toString() == name );
  return n;
}

struct Seen
{
  QJsonObject wellA, wellB;
  QHash<QString, QJsonObject> curvesA, curvesB;
  QJsonObject modelRef;
  QString fitId, applyId, pubId;
  QJsonArray centers, rows;
  int samplePages = 0;
  QHash<QString, Delivered> rejected;
  QString problem;
};

} // namespace

class TestM1ClusterPi : public QObject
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

  void realPiDrivesClusterFitReadApplyPublish()
  {
    const paleo::pi::RuntimeConfig pi = piRuntime();
    QVERIFY2( !pi.root.isEmpty() && QFileInfo::exists( pi.root + QStringLiteral( "/pi-manifest.json" ) ),
              qPrintable( QStringLiteral( "Pi runtime required (non-skipping contract) missing at '%1'" ).arg( pi.root ) ) );

    ClusterFixture fix;
    QVERIFY2( fix.initProject( false ), qPrintable( fix.error ) );
    QVector<double> depthsA, grA, rhobA;
    twoClusterCurves( 24, &depthsA, &grA, &rhobA );
    rhobA[7] = std::numeric_limits<double>::quiet_NaN();
    QVERIFY2( fix.importLasWithOptionalRef( QStringLiteral( "pi_a.las" ), QStringLiteral( "WPI_A" ), QStringLiteral( "M" ), QStringLiteral( "KB" ), QStringLiteral( "KB" ), depthsA,
                                            { { QStringLiteral( "GR" ), { QStringLiteral( "GAPI" ), grA } }, { QStringLiteral( "RHOB" ), { QStringLiteral( "G/CC" ), rhobA } } } ),
              qPrintable( fix.error ) );
    QVector<double> depthsB, grB, rhobB;
    twoClusterCurves( 30, &depthsB, &grB, &rhobB );
    for( double &d : depthsB )
      d += 400.0;
    QVERIFY2( fix.importLasWithOptionalRef( QStringLiteral( "pi_b.las" ), QStringLiteral( "WPI_B" ), QStringLiteral( "M" ), QStringLiteral( "KB" ), QStringLiteral( "KB" ), depthsB,
                                            { { QStringLiteral( "GR" ), { QStringLiteral( "GAPI" ), grB } }, { QStringLiteral( "RHOB" ), { QStringLiteral( "G/CC" ), rhobB } } } ),
              qPrintable( fix.error ) );

    const int versionsBefore = int( fix.catalog.versions().size() );
    ScriptedModel model;
    QVERIFY( model.open() );
    AiChatController &chat = fix.chat;
    m_sessions.append( chat.session().id );
    LlmConfig cfg = LlmConfig::fromParts( model.endpoint(), QStringLiteral( "controlled-fixture" ), QByteArrayLiteral( "cpp-fixture-only-key" ), false );
    cfg.timeoutMs = 120000;
    chat.setConfig( cfg );
    chat.setPiRuntime( pi );

    QSignalSpy results( &chat, &AiChatController::toolResultReady );
    QSignalSpy errors( &chat, &AiChatController::errorOccurred );
    QSignalSpy rounds( chat.piBridge(), &PiChatBridge::modelRequested );
    QSignalSpy requested( chat.piBridge(), &PiChatBridge::toolRequested );

    Seen seen;
    int turnIndex = 0;
    bool m1Declared = false;
    QVector<int> m1DeclarationExpectation;
    const auto selectM1 = [&] {
      const QJsonArray tools{ QString::fromLatin1( kComputeTool ), QString::fromLatin1( kReadTool ) };
      return makeCall( "select", QLatin1String( "paleo.select_tools" ),
                       QJsonObject{ { QStringLiteral( "mode" ), QStringLiteral( "add" ) },
                                    { QStringLiteral( "tools" ), tools } } );
    };
    const auto base = [&]( const QString &reqId, const QString &intent ) {
      return QJsonObject{ { QStringLiteral( "client_request_id" ), reqId }, { QStringLiteral( "publish_intent" ), intent },
                          { QStringLiteral( "contract_version" ), 1 }, { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) } };
    };
    const auto fitPrepare = [&]() {
      QJsonObject args = base( QStringLiteral( "pi-fit-prep" ), QStringLiteral( "prepare" ) );
      QJsonObject inputs = featuresOf( seen.curvesA, { "GR", "RHOB" }, 0, 24 );
      inputs.insert( QStringLiteral( "mode" ), QStringLiteral( "fit" ) );
      inputs.insert( QStringLiteral( "well_ref" ), seen.wellA );
      inputs.insert( QStringLiteral( "processed" ), false );
      args.insert( QStringLiteral( "inputs" ), inputs );
      args.insert( QStringLiteral( "parameters" ), QJsonObject{ { QStringLiteral( "k" ), 2 }, { QStringLiteral( "seed" ), QStringLiteral( "42" ) } } );
      return args;
    };
    const auto applyPrepare = [&]() {
      QJsonObject args = base( QStringLiteral( "pi-apply-prep" ), QStringLiteral( "prepare" ) );
      QJsonObject inputs = featuresOf( seen.curvesB, { "GR", "RHOB" }, 0, 30 );
      inputs.insert( QStringLiteral( "mode" ), QStringLiteral( "apply" ) );
      inputs.insert( QStringLiteral( "well_ref" ), seen.wellB );
      inputs.insert( QStringLiteral( "processed" ), false );
      inputs.insert( QStringLiteral( "model_ref" ), seen.modelRef );
      args.insert( QStringLiteral( "inputs" ), inputs );
      return args;
    };
    model.script = [&]( const QVector<Delivered> &turn, QString *text ) -> QVector<ToolCall> {
      if( turn.isEmpty() )
        m1Declared = false;
      for( const Delivered &d : turn )
        if( d.name == QLatin1String( "paleo.select_tools" ) )
          m1Declared = true;
      m1DeclarationExpectation.append( m1Declared ? 1 : 0 );

      if( turn.isEmpty() )
      {
        if( turnIndex == 0 || turnIndex == 2 )
          return { selectM1(), makeCall( turnIndex == 0 ? "c1" : "c7",
                                         QStringLiteral( "paleo.query_project" ),
                                         QJsonObject{ { QStringLiteral( "topic" ), QStringLiteral( "wells" ) } } ) };
        return { selectM1() };
      }
      if( turn.size() == 1 && turn.last().name == QLatin1String( "paleo.select_tools" ) )
      {
        switch( turnIndex )
        {
        case 1:
          return { makeCall( "c5", QString::fromLatin1( kReadTool ),
                             QJsonObject{ { QStringLiteral( "operation_id" ), seen.fitId }, { QStringLiteral( "view" ), QStringLiteral( "model" ) }, { QStringLiteral( "count" ), 2 } } ) };
        case 3:
          return { makeCall( "c11", QString::fromLatin1( kComputeTool ),
                             [ & ]() {
                               QJsonObject args = base( QStringLiteral( "pi-apply-pub" ), QStringLiteral( "publish" ) );
                               args.insert( QStringLiteral( "inputs" ), QJsonObject{ { QStringLiteral( "source_operation_id" ), seen.applyId } } );
                               return args;
                             }() ) };
        case 4:
        {
          QJsonObject withApproved = fitPrepare();
          withApproved.insert( QStringLiteral( "approved" ), true );
          QJsonObject applyWithParams = applyPrepare();
          applyWithParams.insert( QStringLiteral( "parameters" ), QJsonObject{ { QStringLiteral( "k" ), 3 } } );
          QJsonObject numericSeed = fitPrepare();
          numericSeed.insert( QStringLiteral( "client_request_id" ), QStringLiteral( "pi-fit-seed" ) );
          numericSeed.insert( QStringLiteral( "parameters" ), QJsonObject{ { QStringLiteral( "seed" ), 42 } } );
          return { makeCall( "r1", QString::fromLatin1( kComputeTool ), withApproved ), makeCall( "r2", QString::fromLatin1( kComputeTool ), applyWithParams ),
                   makeCall( "r3", QString::fromLatin1( kComputeTool ), numericSeed ) };
        }
        default:
          seen.problem = QStringLiteral( "unexpected tool-selection round" );
          *text = seen.problem;
          return {};
        }
      }
      QVector<Delivered> toolTurn;
      for( const Delivered &d : turn )
        if( d.name != QLatin1String( "paleo.select_tools" ) )
          toolTurn.append( d );
      const Delivered &only = toolTurn.last();
      const auto collectWell = [&]( const QString &name, QJsonObject *wellRef ) {
        for( const QJsonValue &v : only.payload.value( QStringLiteral( "wells" ) ).toArray() )
          if( v.toObject().value( QStringLiteral( "name" ) ).toString() == name )
            *wellRef = v.toObject().value( QStringLiteral( "well_ref" ) ).toObject();
      };
      const auto collectCurves = [&]( QHash<QString, QJsonObject> *curves ) {
        for( const QJsonValue &cv : only.payload.value( QStringLiteral( "curves" ) ).toArray() )
        {
          const QJsonObject obj = cv.toObject();
          if( obj.value( QStringLiteral( "metadataReady" ) ).toBool() && obj.value( QStringLiteral( "name" ) ).toString() != QLatin1String( "DEPT" ) )
            curves->insert( obj.value( QStringLiteral( "name" ) ).toString(), obj.value( QStringLiteral( "input_ref" ) ).toObject() );
        }
      };
      switch( turnIndex )
      {
      case 0:
        switch( toolTurn.size() )
        {
        case 1:
          collectWell( QStringLiteral( "WPI_A" ), &seen.wellA );
          if( seen.wellA.isEmpty() )
          {
            seen.problem = QStringLiteral( "well WPI_A not found" );
            *text = seen.problem;
            return {};
          }
          return { makeCall( "c2", QStringLiteral( "paleo.query_project" ),
                             QJsonObject{ { QStringLiteral( "topic" ), QStringLiteral( "well_curves" ) }, { QStringLiteral( "well_ref" ), seen.wellA } } ) };
        case 2:
          collectCurves( &seen.curvesA );
          return { makeCall( "c3", QString::fromLatin1( kComputeTool ), fitPrepare() ) };
        case 3:
        {
          const QString prepId = only.envelope.value( QStringLiteral( "operationId" ) ).toString();
          QJsonObject args = base( QStringLiteral( "pi-fit-comp" ), QStringLiteral( "compute-only" ) );
          args.insert( QStringLiteral( "inputs" ), QJsonObject{ { QStringLiteral( "source_operation_id" ), prepId } } );
          return { makeCall( "c4", QString::fromLatin1( kComputeTool ), args ) };
        }
        default:
          seen.fitId = only.envelope.value( QStringLiteral( "operationId" ) ).toString();
          seen.modelRef = only.payload.value( QStringLiteral( "model_ref" ) ).toObject(); // 非控制字段在 envelope.data
          *text = QStringLiteral( "fit %1" ).arg( seen.fitId );
          return {};
        }
      case 1:
      {
        if( toolTurn.size() == 1 )
        {
          if( only.payload.value( QStringLiteral( "code" ) ).toString() != QLatin1String( "ok" ) )
          {
            seen.problem = QStringLiteral( "model read failed: " ) + compactJson( only.envelope );
            *text = seen.problem;
            return {};
          }
          seen.centers = only.payload.value( QStringLiteral( "rows" ) ).toArray();
          return { makeCall( "c6", QString::fromLatin1( kReadTool ),
                             QJsonObject{ { QStringLiteral( "operation_id" ), seen.fitId }, { QStringLiteral( "view" ), QStringLiteral( "samples" ) },
                                          { QStringLiteral( "count" ), 12 } } ) };
        }
        if( only.payload.value( QStringLiteral( "code" ) ).toString() != QLatin1String( "ok" ) )
        {
          seen.problem = QStringLiteral( "samples read failed: " ) + compactJson( only.envelope );
          *text = seen.problem;
          return {};
        }
        ++seen.samplePages;
        for( const QJsonValue &rv : only.payload.value( QStringLiteral( "rows" ) ).toArray() )
          seen.rows.append( rv );
        const QJsonObject pg = only.payload.value( QStringLiteral( "page" ) ).toObject();
        const QString next = pg.value( QStringLiteral( "next_cursor" ) ).toString();
        if( pg.value( QStringLiteral( "has_more" ) ).toBool() && !next.isEmpty() && seen.samplePages < 6 )
          return { makeCall( "c6b", QString::fromLatin1( kReadTool ),
                             QJsonObject{ { QStringLiteral( "operation_id" ), seen.fitId }, { QStringLiteral( "view" ), QStringLiteral( "samples" ) },
                                          { QStringLiteral( "cursor" ), next }, { QStringLiteral( "count" ), 12 } } ) };
        *text = QStringLiteral( "rows=%1" ).arg( seen.rows.size() );
        return {};
      }
      case 2:
        switch( toolTurn.size() )
        {
        case 1:
          collectWell( QStringLiteral( "WPI_B" ), &seen.wellB );
          if( seen.wellB.isEmpty() )
          {
            seen.problem = QStringLiteral( "well WPI_B not found" );
            *text = seen.problem;
            return {};
          }
          return { makeCall( "c8", QStringLiteral( "paleo.query_project" ),
                             QJsonObject{ { QStringLiteral( "topic" ), QStringLiteral( "well_curves" ) }, { QStringLiteral( "well_ref" ), seen.wellB } } ) };
        case 2:
          collectCurves( &seen.curvesB );
          return { makeCall( "c9", QString::fromLatin1( kComputeTool ), applyPrepare() ) };
        case 3:
        {
          const QString prepId = only.envelope.value( QStringLiteral( "operationId" ) ).toString();
          QJsonObject args = base( QStringLiteral( "pi-apply-comp" ), QStringLiteral( "compute-only" ) );
          args.insert( QStringLiteral( "inputs" ), QJsonObject{ { QStringLiteral( "source_operation_id" ), prepId } } );
          return { makeCall( "c10", QString::fromLatin1( kComputeTool ), args ) };
        }
        default:
          seen.applyId = only.envelope.value( QStringLiteral( "operationId" ) ).toString();
          *text = QStringLiteral( "apply %1" ).arg( seen.applyId );
          return {};
        }
      case 3:
        seen.pubId = only.envelope.value( QStringLiteral( "operationId" ) ).toString();
        *text = QStringLiteral( "publish=%1" ).arg( only.envelope.value( QStringLiteral( "commitState" ) ).toString() );
        return {};
      default:
        for( const Delivered &result : toolTurn )
        {
          if( result.name != QLatin1String( kComputeTool ) )
            continue;
          const bool approved = result.arguments.contains( QStringLiteral( "approved" ) );
          const bool apply = result.arguments.value( QStringLiteral( "inputs" ) ).toObject().value( QStringLiteral( "mode" ) ).toString() == QLatin1String( "apply" );
          const char *key = approved ? "approved" : ( apply ? "apply-params" : "numeric-seed" );
          seen.rejected.insert( QLatin1String( key ), result );
        }
        *text = QStringLiteral( "rejected %1" ).arg( seen.rejected.size() );
        return {};
      }
    };

    const auto runTurnOn = [&]( AiChatController &target, const QSignalSpy &targetErrors, const QString &prompt ) {
      target.sendUserText( prompt );
      QTRY_VERIFY_WITH_TIMEOUT( !target.streaming(), 300000 );
      QVERIFY2( targetErrors.isEmpty(), targetErrors.isEmpty() ? "" : qPrintable( targetErrors.first().first().toString() ) );
    };
    const auto runTurn = [&]( const QString &prompt ) { runTurnOn( chat, errors, prompt ); };

    // Turn 1: wells → well_curves → FIT prepare → compute-only
    runTurn( QStringLiteral( "Fit a 2-cluster model on WPI_A GR/RHOB" ) );
    QCOMPARE( rounds.size(), 5 );
    QCOMPARE( requested.size(), 5 );
    QCOMPARE( results.size(), 5 );
    for( const QList<QVariant> &r : results )
      QVERIFY2( r.at( 1 ).toBool(), qPrintable( r.at( 2 ).toString() ) );
    QVERIFY( !seen.fitId.isEmpty() );
    QCOMPARE( seen.modelRef.value( QStringLiteral( "operation_id" ) ).toString(), seen.fitId );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore );

    // Turn 2: model + paged samples read
    ++turnIndex;
    runTurn( QStringLiteral( "Read the fitted model and samples" ) );
    QVERIFY2( seen.problem.isEmpty(), qPrintable( seen.problem ) );
    QCOMPARE( seen.centers.size(), 2 );
    QCOMPARE( seen.rows.size(), 24 );
    QVERIFY( seen.samplePages >= 2 );

    // Turn 3: other well → APPLY prepare → compute-only (same model_ref)
    ++turnIndex;
    runTurn( QStringLiteral( "Apply the model to WPI_B" ) );
    QVERIFY2( seen.problem.isEmpty(), qPrintable( seen.problem ) );
    QVERIFY( !seen.applyId.isEmpty() );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore );

    // 重启等价：新的 CapabilityHost/Runner/Controller（新会话、新 resultSession 作用域哈希不同但 caller
    // 基作用域相同）继续原持久 operation——publish 只提交已算成果，不重拟合、不重新 apply。
    paleo::capability::CapabilityHost restartedHost;
    AiChatController restartedChat;
    fix.bindHostInstance( &restartedHost, &restartedChat, false );
    m_sessions.append( restartedChat.session().id );
    restartedChat.setConfig( cfg );
    restartedChat.setPiRuntime( pi );
    QSignalSpy restartedResults( &restartedChat, &AiChatController::toolResultReady );
    QSignalSpy restartedErrors( &restartedChat, &AiChatController::errorOccurred );
    QCOMPARE( restartedHost.recovery()->get( restartedHost.callerScope( paleo::host::Caller::Agent, QStringLiteral( "m1-test-session" ) ),
                                            seen.applyId )
                  .value( QStringLiteral( "execution" ) )
                  .toString(),
              QStringLiteral( "succeeded" ) );

    // Turn 4 (after restart): explicit publish → 4 agent_result versions
    ++turnIndex;
    runTurnOn( restartedChat, restartedErrors, QStringLiteral( "Publish the applied clusters" ) );
    QVERIFY( !seen.pubId.isEmpty() );
    QCOMPARE( restartedResults.size(), 2 );
    QVERIFY2( restartedResults.first().at( 1 ).toBool(), qPrintable( restartedResults.first().at( 2 ).toString() ) );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore + 4 );

    // Turn 5 (after restart): illegal requests rejected with zero new versions
    ++turnIndex;
    runTurnOn( restartedChat, restartedErrors, QStringLiteral( "Try authority override, apply with fit params, numeric seed" ) );
    QCOMPARE( seen.rejected.size(), 3 );
    QVERIFY( seen.rejected.value( QStringLiteral( "approved" ) ).code().contains( QLatin1String( "untrusted_authority" ) ) );
    QVERIFY( seen.rejected.value( QStringLiteral( "apply-params" ) ).code().contains( QLatin1String( "cluster_fit_params_not_allowed" ) ) );
    QVERIFY( seen.rejected.value( QStringLiteral( "numeric-seed" ) ).code().contains( QLatin1String( "cluster_seed_invalid" ) ) );
    QCOMPARE( int( fix.catalog.versions().size() ), versionsBefore + 4 );

    QCOMPARE( model.bodies.size(), m1DeclarationExpectation.size() );
    for( int bodyIndex = 0; bodyIndex < model.bodies.size(); ++bodyIndex )
    {
      const QJsonObject &body = model.bodies[bodyIndex];
      const QJsonArray tools = body.value( QStringLiteral( "tools" ) ).toArray();
      QCOMPARE( countTool( tools, QString::fromLatin1( kComputeTool ) ), m1DeclarationExpectation[bodyIndex] );
      QCOMPARE( countTool( tools, QString::fromLatin1( kReadTool ) ), m1DeclarationExpectation[bodyIndex] );
      const QString wire = compactJson( body );
      QVERIFY( !wire.contains( QLatin1String( "host_tool_bindings" ) ) );
      QVERIFY( !wire.contains( QLatin1String( "host_turn_id" ) ) );
      QVERIFY( !wire.contains( QLatin1String( ".paleo/capability-ops" ) ) );
      QVERIFY( !wire.contains( QLatin1String( "data.sqlite" ) ) );
    }
  }
};

PALEO_QTEST_MAIN( TestM1ClusterPi )
#include "tst_m1_cluster_pi.moc"
