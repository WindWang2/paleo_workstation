// 层：测试壳
// J1 真实 Pi 进程验收：随构建交付的锁定 Pi/Node 运行时（可用 PALEO_TEST_PI_NATIVE_ROOT /
// PALEO_TEST_PI_NATIVE_SHA256 指向显式验收运行时）+ 回环受控模型端点。
//
// 脚本模型只按宿主回灌的工具结果决定下一步：井引用与曲线 input_ref 取自生产
// paleo.query_project 回包，operationId 与结果引用取自 paleo.petrophysics_curve /
// paleo.petrophysics_curve_read 回包——没有任何测试注入的 id、引用或路径。
// 宿主既有口径在这里如实体现，不被测试绕开：
//   · 幂等键由宿主派生（chatinvocationbinding：pi-<sha256(session,turn,call,document)>），
//     模型给的 client_request_id 不直达日志；
//   · 超出内联预算的工具结果按 H7 结果引用（chat-result-v1）送达，模型用
//     paleo.read_result 按游标分页读取。
// 四个用户轮（同一会话）：
//   1. well_details → well_curves → prepare（256 样本窗口）→ compute-only → 终答；
//   2. typed 读取（160 行一页，超出内联预算）→ paleo.read_result(/rows) 逐页 → 终答；
//   3. publish → 终答；
//   4. 遗留"空单位=标准"、参数自带 approved、伪造 source_operation_id 被拒且无副作用。
#include "j1_petrophys_fixture.h"

#include "services/piruntime.h"
#include "workflow/pichatbridge.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QtTest>

#include <cmath>
#include <memory>

using namespace j1_fixture;
using namespace paleo;

namespace
{

const QString kQuery = QStringLiteral( "paleo.query_project" );
const QString kReadResult = QStringLiteral( "paleo.read_result" );
constexpr int kSamples = 256; // 读取页 > 8 KiB 内联预算 → 必走 H7 结果引用 + read_result 分页
constexpr double kStep = 8.0 / kSamples;
// typed 读取一次取这么多行：超出内联预算（走 H7 引用 + read_result 分页），又能在一个用户轮里读完
//（宿主每轮回复预算有限：实测一轮读到约 174 行后即拒后续分页）。
constexpr int kReadRows = 160;

QString string( const QJsonObject &object, const QString &name )
{
  return object.value( name ).toString();
}

// 256 样本 GR：20→100 API 线性（VSH = i/(N-1)），深度 100 m 起、步长 kStep，第 7 行缺测。
LogSource chainSource()
{
  LogSource source;
  source.fileName = QStringLiteral( "chain.las" );
  source.depths = ramp( kSamples, 100.0, kStep );
  QVector<double> gr;
  for( int i = 0; i < kSamples; ++i )
    gr.append( i == 7 ? kNull : 20.0 + 80.0 * i / ( kSamples - 1 ) );
  source.curves = { { QStringLiteral( "GR" ), QStringLiteral( "API" ), QStringLiteral( "gamma ray" ), gr } };
  return source;
}

struct ToolCall
{
  QString id, name, arguments;
};

// 模型请求里一条已送达的工具结果，连同发起它的调用（按 tool_call_id 对账，
// 不假设结果顺序与发起顺序一致）。
struct Delivered
{
  QString name;
  QJsonObject arguments;
  QJsonObject envelope; // 线上的 paleo.tool-result.v1 envelope
  QJsonObject payload;  // 内联时为 data，否则为 envelope 本身
  QString intent() const { return arguments.value( QStringLiteral( "publish_intent" ) ).toString(); }
  QString code() const
  {
    for( const QString &field : { QStringLiteral( "code" ), QStringLiteral( "error" ) } )
      if( payload.contains( field ) )
        return payload.value( field ).toString();
    return {};
  }
};

ToolCall call( const QString &id, const QString &name, const QJsonObject &arguments )
{
  return { id, name, QString::fromUtf8( QJsonDocument( arguments ).toJson( QJsonDocument::Compact ) ) };
}

ToolCall wellDetails( const QString &id )
{
  return call( id, kQuery, QJsonObject{ { QStringLiteral( "topic" ), QStringLiteral( "well_details" ) },
                                        { QStringLiteral( "well_name" ), QStringLiteral( "J1-WELL" ) } } );
}

ToolCall wellCurves( const QString &id, const QJsonObject &wellRef )
{
  return call( id, kQuery, QJsonObject{ { QStringLiteral( "topic" ), QStringLiteral( "well_curves" ) },
                                        { QStringLiteral( "well_ref" ), wellRef } } );
}

QJsonObject prepareArguments( const QJsonObject &well, const QJsonObject &grRef, const QString &key )
{
  return { { QStringLiteral( "client_request_id" ), key },
           { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
           { QStringLiteral( "inputs" ),
             QJsonObject{ { QStringLiteral( "well_ref" ), well },
                          { QStringLiteral( "roles" ), QJsonObject{ { QStringLiteral( "GR" ), grRef } } },
                          { QStringLiteral( "window" ),
                            QJsonObject{ { QStringLiteral( "first_sample" ), 0 },
                                          { QStringLiteral( "sample_count" ), kSamples } } },
                          { QStringLiteral( "processed" ), true } } },
           { QStringLiteral( "parameters" ),
             QJsonObject{ { QStringLiteral( "FORMULA" ), QStringLiteral( "vsh_linear" ) },
                          { QStringLiteral( "OUTPUT_MNEMONIC" ), QStringLiteral( "VSH" ) },
                          { QStringLiteral( "GR_BASELINE_MODE" ), QStringLiteral( "fixed" ) },
                          { QStringLiteral( "GR_MIN" ), 20 }, { QStringLiteral( "GR_MAX" ), 100 },
                          { QStringLiteral( "GR_BASELINE_UNIT" ), QStringLiteral( "API" ) } } } };
}

QJsonObject inheritArguments( const QString &key, const QString &intent, const QString &sourceOperationId )
{
  return { { QStringLiteral( "client_request_id" ), key },
           { QStringLiteral( "publish_intent" ), intent },
           { QStringLiteral( "inputs" ), QJsonObject{ { QStringLiteral( "source_operation_id" ), sourceOperationId } } } };
}

QJsonObject readResultArguments( const QString &reference, const QString &cursor )
{
  QJsonObject out{ { QStringLiteral( "result_ref" ), reference },
                   { QStringLiteral( "selector" ), QStringLiteral( "/rows" ) },
                   { QStringLiteral( "page_size" ), 128 },
                   { QStringLiteral( "max_bytes" ), 8192 } };
  if( !cursor.isEmpty() )
    out.insert( QStringLiteral( "cursor" ), cursor );
  return out;
}

// 回环受控模型端点：OpenAI 兼容的非流式 chat completions；每个请求体留存供断言。
// 下一步只由 script 依据"本轮已送达的工具结果"给出。
class ScriptedModel : public QObject
{
public:
  QTcpServer server;
  QVector<QJsonObject> bodies;
  std::function<QVector<ToolCall>( const QVector<Delivered> &results, QString *text )> script;

  bool open()
  {
    connect( &server, &QTcpServer::newConnection, this, [this] {
      while( QTcpSocket *socket = server.nextPendingConnection() )
      {
        auto bytes = std::make_shared<QByteArray>();
        auto served = std::make_shared<bool>( false );
        connect( socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater );
        connect( socket, &QTcpSocket::readyRead, socket, [this, socket, bytes, served] {
          if( *served )
            return;
          bytes->append( socket->read( 4 * 1024 * 1024 ) );
          const auto header = bytes->indexOf( "\r\n\r\n" );
          if( header < 0 )
            return;
          const auto length = QString::fromUtf8( bytes->left( header ) )
                                  .section( "Content-Length:", 1, 1, QString::SectionCaseInsensitiveSeps )
                                  .section( '\r', 0, 0 )
                                  .trimmed()
                                  .toInt();
          if( length <= 0 || bytes->size() < header + 4 + length )
            return;
          *served = true;
          bodies.append( QJsonDocument::fromJson( bytes->mid( header + 4, length ) ).object() );
          if( const QString dump = qEnvironmentVariable( "PALEO_TEST_PI_DUMP_DIR" );
              !dump.isEmpty() && QDir().mkpath( dump ) )
          {
            // 诊断：把模型实际收到的请求体落盘（仅当测试者显式给出目录）。
            QFile file( dump + QStringLiteral( "/body-%1.json" ).arg( bodies.size(), 3, 10, QLatin1Char( '0' ) ) );
            if( file.open( QIODevice::WriteOnly ) )
              file.write( QJsonDocument( bodies.last() ).toJson( QJsonDocument::Indented ) );
          }
          const QByteArray payload = reply( bodies.last() );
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

  // 本轮（最后一条 user 之后）已送达的工具结果；调用按 tool_call_id 对账。
  static QVector<Delivered> turnResults( const QJsonObject &body )
  {
    const QJsonArray messages = body.value( QStringLiteral( "messages" ) ).toArray();
    int lastUser = -1;
    for( int i = 0; i < messages.size(); ++i )
      if( string( messages.at( i ).toObject(), QStringLiteral( "role" ) ) == QLatin1String( "user" ) )
        lastUser = i;
    QHash<QString, QJsonObject> calls;
    QVector<Delivered> results;
    for( int i = lastUser + 1; i < messages.size(); ++i )
    {
      const QJsonObject message = messages.at( i ).toObject();
      const QString role = string( message, QStringLiteral( "role" ) );
      if( role == QLatin1String( "assistant" ) )
      {
        for( const QJsonValue value : message.value( QStringLiteral( "tool_calls" ) ).toArray() )
        {
          const QJsonObject entry = value.toObject();
          calls.insert( string( entry, QStringLiteral( "id" ) ), entry.value( QStringLiteral( "function" ) ).toObject() );
        }
        continue;
      }
      if( role != QLatin1String( "tool" ) )
        continue;
      const QJsonObject function = calls.value( string( message, QStringLiteral( "tool_call_id" ) ) );
      const QJsonObject envelope =
          QJsonDocument::fromJson( message.value( QStringLiteral( "content" ) ).toString().toUtf8() ).object();
      Delivered delivered;
      delivered.name = string( function, QStringLiteral( "name" ) );
      delivered.arguments =
          QJsonDocument::fromJson( function.value( QStringLiteral( "arguments" ) ).toString().toUtf8() ).object();
      delivered.envelope = envelope;
      delivered.payload = envelope.value( QStringLiteral( "data" ) ).isObject()
                              ? envelope.value( QStringLiteral( "data" ) ).toObject()
                              : envelope;
      results.append( delivered );
    }
    return results;
  }

  QByteArray reply( const QJsonObject &body )
  {
    QString text;
    const QVector<ToolCall> toolCalls = script ? script( turnResults( body ), &text ) : QVector<ToolCall>{};
    QJsonObject message{ { QStringLiteral( "role" ), QStringLiteral( "assistant" ) },
                         { QStringLiteral( "content" ), toolCalls.isEmpty() ? text : QString() } };
    if( !toolCalls.isEmpty() )
    {
      QJsonArray toolCallsJson;
      for( const ToolCall &item : toolCalls )
        toolCallsJson.append( QJsonObject{ { QStringLiteral( "id" ), item.id },
                                           { QStringLiteral( "type" ), QStringLiteral( "function" ) },
                                           { QStringLiteral( "function" ),
                                             QJsonObject{ { QStringLiteral( "name" ), item.name },
                                                          { QStringLiteral( "arguments" ), item.arguments } } } } );
      message.insert( QStringLiteral( "tool_calls" ), toolCallsJson );
    }
    return QJsonDocument( QJsonObject{ { QStringLiteral( "choices" ),
                                        QJsonArray{ QJsonObject{ { QStringLiteral( "message" ), message },
                                                                 { QStringLiteral( "finish_reason" ),
                                                                   toolCalls.isEmpty() ? QStringLiteral( "stop" )
                                                                                       : QStringLiteral( "tool_calls" ) } } } } } )
        .toJson( QJsonDocument::Compact );
  }
};

int countName( const QJsonArray &tools, const QString &name )
{
  int count = 0;
  for( const QJsonValue value : tools )
    count += int( string( value.toObject().value( QStringLiteral( "function" ) ).toObject(),
                          QStringLiteral( "name" ) ) == name );
  return count;
}

// 脚本模型从回包里取到的事实（测试随后逐项核对）。
struct Seen
{
  QJsonObject wellRef, prepare, compute, read, publish;
  QJsonObject readPage; // 内联时的读取页
  QVector<QJsonObject> pages; // read_result 的各页
  QJsonArray rows;      // 模型最终"看到"的行（内联或分页拼接）
  QHash<QString, QJsonObject> refs;
  QHash<QString, Delivered> rejected;
  QString prepareId, computeId, publishId, readRef;
  bool readReferenced = false;
  QString problem; // 脚本遇到协议外情形时的说明（非空 → 终答报告，测试判失败）
};

} // namespace

class TestJ1PetrophysPi : public QObject
{
  Q_OBJECT
  QStringList m_sessions;

  // 运行时：显式验收运行时优先；否则随构建交付的锁定 bundledRuntime。
  static paleo::pi::RuntimeConfig runtime()
  {
    paleo::pi::RuntimeConfig config = paleo::pi::bundledRuntime();
    const QString root = qEnvironmentVariable( "PALEO_TEST_PI_NATIVE_ROOT" );
    const QString sha = qEnvironmentVariable( "PALEO_TEST_PI_NATIVE_SHA256" );
    if( !root.isEmpty() && !sha.isEmpty() )
      config = paleo::pi::RuntimeConfig{ true, root, sha };
    return config;
  }

  static LlmConfig config( const ScriptedModel &model )
  {
    LlmConfig out = LlmConfig::fromParts( model.endpoint(), QStringLiteral( "controlled-fixture" ),
                                          QByteArrayLiteral( "cpp-fixture-only-key" ), false );
    out.timeoutMs = 120000;
    return out;
  }

  // typed 读取拿回的前缀行（下标 0..n-1）：MD 100 + kStep·i；VSH = i/(N-1)（LAS 6 位小数），
  // 第 7 行缺测。
  static void checkRows( const QJsonArray &rows )
  {
    QVERIFY( !rows.isEmpty() );
    for( int i = 0; i < rows.size(); ++i )
    {
      const QJsonObject row = rows.at( i ).toObject();
      QVERIFY( std::abs( row.value( QStringLiteral( "md" ) ).toDouble() - ( 100.0 + kStep * i ) ) < 1e-9 );
      if( i == 7 )
      {
        QVERIFY( row.value( QStringLiteral( "value" ) ).isNull() );
        QCOMPARE( string( row, QStringLiteral( "status" ) ), QStringLiteral( "missing" ) );
      }
      else
      {
        QVERIFY2( std::abs( row.value( QStringLiteral( "value" ) ).toDouble() - double( i ) / ( kSamples - 1 ) ) < 1e-6,
                  qPrintable( QStringLiteral( "row %1: %2" ).arg( i ).arg( row.value( QStringLiteral( "value" ) ).toDouble() ) ) );
        QCOMPARE( string( row, QStringLiteral( "status" ) ), QStringLiteral( "ok" ) );
      }
    }
  }

private slots:
  void initTestCase() { QStandardPaths::setTestModeEnabled( true ); }
  void cleanup()
  {
    for( const QString &id : m_sessions )
    {
      QString error;
      ChatSessionStore::remove( id, &error );
    }
    m_sessions.clear();
  }

  void realPiDrivesTheCurveAtomEndToEnd()
  {
    const paleo::pi::RuntimeConfig pi = runtime();
    QVERIFY2( !pi.root.isEmpty() && QFileInfo::exists( pi.root + QStringLiteral( "/pi-manifest.json" ) ),
              qPrintable( QStringLiteral( "Pi runtime required (non-skipping contract) missing at '%1' "
                                          "(set PALEO_TEST_PI_NATIVE_ROOT/SHA256)" )
                              .arg( pi.root ) ) );

    Fixture fixture;
    QVERIFY2( fixture.openHost( { chainSource() } ), qPrintable( fixture.error ) );
    m_sessions.append( fixture.chat.session().id );
    const int curvesBefore = fixture.modelCurveCount();
    QVERIFY( curvesBefore > 0 );
    const int versionsBefore = int( fixture.catalog.versions().size() );

    ScriptedModel model;
    QVERIFY( model.open() );
    AiChatController &chat = fixture.chat;
    chat.setConfig( config( model ) );
    chat.setPiRuntime( pi );
    QSignalSpy results( &chat, &AiChatController::toolResultReady );
    QSignalSpy errors( &chat, &AiChatController::errorOccurred );
    QSignalSpy rounds( chat.piBridge(), &PiChatBridge::modelRequested );
    QSignalSpy requested( chat.piBridge(), &PiChatBridge::toolRequested );

    Seen seen;
    int turnIndex = 0;
    const auto collectCurves = [&seen]( const QJsonObject &page ) {
      for( const QJsonValue value : page.value( QStringLiteral( "curves" ) ).toArray() )
      {
        const QJsonObject row = value.toObject();
        seen.refs.insert( string( row, QStringLiteral( "name" ) ), row.value( QStringLiteral( "input_ref" ) ).toObject() );
      }
    };
    model.script = [&]( const QVector<Delivered> &turn, QString *text ) -> QVector<ToolCall> {
      const auto selectTools = [&]( const QString &id, const QStringList &names ) {
        QJsonArray arr;
        for( const QString &n : names )
          arr.append( n );
        return call( id, QStringLiteral( "paleo.select_tools" ),
                     QJsonObject{ { QStringLiteral( "mode" ), QStringLiteral( "add" ) },
                                  { QStringLiteral( "tools" ), arr } } );
      };
      // 每轮的第一步只看轮次（此时还没有任何工具结果）。
      if( turn.isEmpty() )
      {
        if( turnIndex == 1 )
          return { selectTools( QStringLiteral( "s2" ), { QString::fromLatin1( kReadTool ) } ) };
        if( turnIndex == 2 )
          return { selectTools( QStringLiteral( "s3" ), { QString::fromLatin1( kCurveTool ) } ) };
        if( turnIndex == 0 )
          return { wellDetails( QStringLiteral( "c1" ) ),
                   selectTools( QStringLiteral( "s1" ),
                                { QString::fromLatin1( kCurveTool ), QString::fromLatin1( kReadTool ) } ) };
        return { wellDetails( QStringLiteral( "r1" ) ),
                 selectTools( QStringLiteral( "s4" ), { QString::fromLatin1( kCurveTool ) } ) };
      }
      const Delivered &only = turn.last();
      if( turnIndex == 0 )
      {
        switch( turn.size() )
        {
        case 2:
          seen.wellRef = turn.first().payload.value( QStringLiteral( "well_ref" ) ).toObject();
          return { wellCurves( QStringLiteral( "c2" ), seen.wellRef ) };
        case 3:
          collectCurves( only.payload );
          return { call( QStringLiteral( "c3" ), QString::fromLatin1( kCurveTool ),
                         prepareArguments( seen.wellRef, seen.refs.value( QStringLiteral( "GR" ) ),
                                           QStringLiteral( "pi-prepare-1" ) ) ) };
        case 4:
          seen.prepare = only.envelope;
          seen.prepareId = string( only.payload, QStringLiteral( "operationId" ) );
          return { call( QStringLiteral( "c4" ), QString::fromLatin1( kCurveTool ),
                         inheritArguments( QStringLiteral( "pi-compute-1" ), QStringLiteral( "compute-only" ),
                                           seen.prepareId ) ) };
        default:
          seen.compute = only.envelope;
          seen.computeId = string( only.envelope, QStringLiteral( "operationId" ) );
          *text = QStringLiteral( "computed %1 %2" )
                      .arg( string( only.envelope, QStringLiteral( "execution" ) ), seen.computeId );
          return {};
        }
      }
      if( turnIndex == 1 )
      {
        if( turn.size() == 1 )
          return { call( QStringLiteral( "c5" ), QString::fromLatin1( kReadTool ),
                         QJsonObject{ { QStringLiteral( "operation_id" ), seen.computeId },
                                      { QStringLiteral( "row_count" ), kReadRows } } ) }; // 超出内联预算
        if( seen.read.isEmpty() )
        {
          seen.read = only.envelope; // typed 读取的结果
          const QJsonArray refs = seen.read.value( QStringLiteral( "resultRefs" ) ).toArray();
          if( seen.read.value( QStringLiteral( "data" ) ).isObject() )
          {
            // 内联预算内：data 即读取页。
            seen.readPage = seen.read.value( QStringLiteral( "data" ) ).toObject();
            seen.rows = seen.readPage.value( QStringLiteral( "rows" ) ).toArray();
          }
          else if( !refs.isEmpty() )
          {
            // H7 结果引用：用 paleo.read_result 按游标分页读 /rows。
            seen.readReferenced = true;
            seen.readRef = string( refs.first().toObject(), QStringLiteral( "ref" ) );
            return { call( QStringLiteral( "p1" ), kReadResult, readResultArguments( seen.readRef, QString() ) ) };
          }
          else
            seen.problem = QStringLiteral( "typed read neither inlined nor referenced" );
        }
        else if( seen.readReferenced )
        {
          // read_result 的一页：entries[{index,value}]；有下一页就带着 nextCursor 继续。
          const QJsonObject page = only.payload;
          if( string( page, QStringLiteral( "code" ) ) != QLatin1String( "ok" ) )
          {
            seen.problem = QStringLiteral( "read_result page failed: " ) + string( page, QStringLiteral( "code" ) );
          }
          else
          {
            seen.pages.append( page );
            for( const QJsonValue value : page.value( QStringLiteral( "entries" ) ).toArray() )
              seen.rows.append( value.toObject().value( QStringLiteral( "value" ) ) );
            const QString next = string( page, QStringLiteral( "nextCursor" ) );
            // 单轮最多 5 工具往返：select + read + 至多 3 页 + 终答。
            if( page.value( QStringLiteral( "hasMore" ) ).toBool() && !next.isEmpty() && seen.pages.size() < 4 )
              return { call( QStringLiteral( "p%1" ).arg( seen.pages.size() + 1 ), kReadResult,
                             readResultArguments( seen.readRef, next ) ) };
          }
        }
        int valid = 0;
        for( const QJsonValue value : seen.rows )
          valid += int( !value.toObject().value( QStringLiteral( "value" ) ).isNull() );
        *text = seen.problem.isEmpty()
                    ? QStringLiteral( "VSH vsh_linear rows=%1 valid=%2" ).arg( seen.rows.size() ).arg( valid )
                    : seen.problem;
        return {};
      }
      if( turnIndex == 2 )
      {
        if( turn.size() == 1 )
          return { call( QStringLiteral( "c6" ), QString::fromLatin1( kCurveTool ),
                         inheritArguments( QStringLiteral( "pi-publish-1" ), QStringLiteral( "publish" ),
                                           seen.computeId ) ) };
        // publish 的结果：顶层即带真实提交状态与回执。
        seen.publish = only.envelope;
        seen.publishId = string( only.envelope, QStringLiteral( "operationId" ) );
        *text = QStringLiteral( "publish=%1" ).arg( string( only.envelope, QStringLiteral( "commitState" ) ) );
        return {};
      }
      // 轮 4：两次发现+选择 + 三次非法调用 → 终答如实转述机器码。
      switch( turn.size() )
      {
      case 2:
        seen.wellRef = turn.first().payload.value( QStringLiteral( "well_ref" ) ).toObject();
        return { wellCurves( QStringLiteral( "r2" ), seen.wellRef ) };
      case 3:
      {
        collectCurves( only.payload );
        QJsonObject legacy = seen.refs.value( QStringLiteral( "GR" ) );
        legacy.insert( QStringLiteral( "unit" ), QString() ); // 遗留"空单位 = 标准单位"不得放行
        QJsonObject approved =
            prepareArguments( seen.wellRef, seen.refs.value( QStringLiteral( "GR" ) ), QStringLiteral( "pi-approved" ) );
        approved.insert( QStringLiteral( "approved" ), true ); // 参数不能自授权限
        return { call( QStringLiteral( "r3" ), QString::fromLatin1( kCurveTool ),
                       prepareArguments( seen.wellRef, legacy, QStringLiteral( "pi-legacy-unit" ) ) ),
                 call( QStringLiteral( "r4" ), QString::fromLatin1( kCurveTool ), approved ),
                 call( QStringLiteral( "r5" ), QString::fromLatin1( kCurveTool ),
                       inheritArguments( QStringLiteral( "pi-forged-source" ), QStringLiteral( "compute-only" ),
                                         QStringLiteral( "op-5f0d3c1e-0000-0000-0000-000000000000" ) ) ) };
      }
      default:
        break;
      }
      // 三条都是 paleo.petrophysics_curve：按调用实参区分（线上幂等键已由宿主改写，
      // 不能拿模型给的 client_request_id 对账）。
      QStringList codes;
      for( const Delivered &result : turn )
      {
        if( result.name != QLatin1String( kCurveTool ) || result.intent() == QLatin1String( "publish" ) )
          continue;
        const char *key = result.intent() == QLatin1String( "compute-only" ) ? "pi-forged-source"
                           : result.arguments.contains( QStringLiteral( "approved" ) ) ? "pi-approved"
                                                                                       : "pi-legacy-unit";
        codes.append( result.code() );
        seen.rejected.insert( QLatin1String( key ), result );
      }
      *text = QStringLiteral( "rejected: " ) + codes.join( QLatin1String( ", " ) );
      return {};
    };
    int curveCalls = 0; // 各轮线上 curve 调用数之和（见下方 runTurn）
    const auto runTurn = [&]( const QString &text ) {
      chat.sendUserText( text );
      QTRY_VERIFY_WITH_TIMEOUT( !chat.streaming(), 300000 );
      QVERIFY2( errors.isEmpty(), errors.isEmpty() ? "" : qPrintable( errors.first().first().toString() ) );
      // 本轮最后一次模型请求里，本轮（最后一条 user 之后）的 assistant tool_calls。
      int lastUser = -1;
      const QJsonArray messages = model.bodies.last().value( QStringLiteral( "messages" ) ).toArray();
      for( int i = 0; i < messages.size(); ++i )
        if( string( messages.at( i ).toObject(), QStringLiteral( "role" ) ) == QLatin1String( "user" ) )
          lastUser = i;
      QVERIFY( lastUser >= 0 );
      for( int i = lastUser + 1; i < messages.size(); ++i )
      {
        const QJsonObject message = messages.at( i ).toObject();
        if( string( message, QStringLiteral( "role" ) ) != QLatin1String( "assistant" ) )
          continue;
        for( const QJsonValue callValue : message.value( QStringLiteral( "tool_calls" ) ).toArray() )
        {
          const QJsonObject function = callValue.toObject().value( QStringLiteral( "function" ) ).toObject();
          if( string( function, QStringLiteral( "name" ) ) != QLatin1String( kCurveTool ) )
            continue;
          ++curveCalls;
          const QJsonObject arguments =
              QJsonDocument::fromJson( function.value( QStringLiteral( "arguments" ) ).toString().toUtf8() ).object();
          const QString key = string( arguments, QStringLiteral( "client_request_id" ) );
          QVERIFY2( key.startsWith( QLatin1String( "pi-" ) ) && key.size() == 3 + 64, qPrintable( key ) );
        }
      }
    };

    // ---- 轮 1：查询 → prepare → compute-only。五次模型往返、五次工具调用全部成功。
    runTurn( QStringLiteral( "compute VSH from GR for J1-WELL" ) );
    QCOMPARE( rounds.size(), 5 );
    QCOMPARE( requested.size(), 5 );
    QCOMPARE( results.size(), 5 );
    for( const QList<QVariant> &result : results )
      QVERIFY2( result.at( 1 ).toBool(), qPrintable( result.at( 2 ).toString() ) );
    QCOMPARE( model.bodies.size(), 5 );
    QVERIFY( !seen.prepareId.isEmpty() && !seen.computeId.isEmpty() );
    QVERIFY( seen.prepareId != seen.computeId );
    QCOMPARE( string( seen.prepare, QStringLiteral( "execution" ) ), QStringLiteral( "prepared" ) );
    QCOMPARE( string( seen.prepare, QStringLiteral( "commitState" ) ), QStringLiteral( "not_requested" ) );
    QCOMPARE( string( seen.prepare, QStringLiteral( "code" ) ), QStringLiteral( "prepared" ) );
    QCOMPARE( string( seen.compute, QStringLiteral( "execution" ) ), QStringLiteral( "succeeded" ) );
    QCOMPARE( string( seen.compute, QStringLiteral( "commitState" ) ), QStringLiteral( "not_requested" ) );
    QCOMPARE( string( seen.compute, QStringLiteral( "code" ) ), QStringLiteral( "computed" ) );
    QCOMPARE( string( seen.compute.value( QStringLiteral( "resultRef" ) ).toObject(), QStringLiteral( "operationId" ) ),
              seen.computeId );
    // 模型看到的 prepare 冻结事实（有界、无路径）。
    const QString prepareText = QString::fromUtf8( QJsonDocument( seen.prepare ).toJson( QJsonDocument::Compact ) );
    QVERIFY( prepareText.contains( QLatin1String( "\"formula\":\"vsh_linear\"" ) ) );
    QVERIFY( prepareText.contains( QLatin1String( "\"materialized\":true" ) ) );
    QVERIFY( prepareText.contains( QLatin1String( "\"mnemonic\":\"VSH\"" ) ) );
    QVERIFY( prepareText.contains( QStringLiteral( "\"sample_count\":%1" ).arg( kSamples ) ) );
    QVERIFY( !prepareText.contains( QLatin1String( ".paleo/" ) ) && !prepareText.contains( QLatin1String( ".sqlite" ) ) );
    QCOMPARE( chat.messages().last().content, QStringLiteral( "computed succeeded " ) + seen.computeId );
    QCOMPARE( fixture.get( seen.computeId ).value( QStringLiteral( "computeCount" ) ).toInt(), 1 );
    QCOMPARE( fixture.get( seen.prepareId ).value( QStringLiteral( "computeCount" ) ).toInt(), 0 ); // prepare 不跑核
    QCOMPARE( int( fixture.catalog.versions().size() ), versionsBefore ); // compute-only 不发布
    QCOMPARE( fixture.modelCurveCount(), curvesBefore );

    // ---- 轮 2：typed 读取（整窗一页）→ 超出内联预算按 H7 引用送达 → read_result 逐页 → 终答。
    // 宿主上限：每轮至多 6 次模型往返、5 次工具调用（读取 1 次 + 至多 4 页）。
    ++turnIndex;
    runTurn( QStringLiteral( "read all the result rows" ) );
    QVERIFY2( seen.problem.isEmpty(), qPrintable( chat.messages().last().content ) );
    const int turn2Rounds = 3 + seen.pages.size();
    QCOMPARE( rounds.size(), 5 + turn2Rounds );
    QCOMPARE( requested.size(), 5 + 2 + seen.pages.size() );
    QCOMPARE( results.size(), 5 + 2 + seen.pages.size() );
    for( int i = 5; i < results.size(); ++i )
      QVERIFY2( results.at( i ).at( 1 ).toBool(), qPrintable( results.at( i ).at( 2 ).toString() ) );
    QCOMPARE( string( seen.read, QStringLiteral( "payloadContract" ) ),
              QStringLiteral( "paleo.petrophysics-curve-read.v1" ) );
    QCOMPARE( string( seen.read, QStringLiteral( "code" ) ), QStringLiteral( "ok" ) );
    QCOMPARE( string( seen.read, QStringLiteral( "status" ) ), QStringLiteral( "succeeded" ) );
    if( seen.readReferenced )
    {
      // 160 行读取页超出内联预算：按引用送达，模型分页读取，页间游标连续。
      QCOMPARE( string( seen.read.value( QStringLiteral( "transport" ) ).toObject(), QStringLiteral( "code" ) ),
                QStringLiteral( "result_referenced" ) );
      QVERIFY( seen.readRef.startsWith( QLatin1String( "chat-result-v1:" ) ) );
      QVERIFY2( seen.pages.size() >= 2 && seen.pages.size() <= 4, qPrintable( QString::number( seen.pages.size() ) ) );
      int offset = 0;
      for( const QJsonObject &page : seen.pages )
      {
        QCOMPARE( string( page, QStringLiteral( "code" ) ), QStringLiteral( "ok" ) );
        QCOMPARE( string( page, QStringLiteral( "selector" ) ), QStringLiteral( "/rows" ) );
        QCOMPARE( string( page, QStringLiteral( "kind" ) ), QStringLiteral( "array" ) );
        QCOMPARE( page.value( QStringLiteral( "offset" ) ).toInt(), offset );
        QCOMPARE( page.value( QStringLiteral( "totalCount" ) ).toInt(), kReadRows );
        const QJsonArray entries = page.value( QStringLiteral( "entries" ) ).toArray();
        QCOMPARE( page.value( QStringLiteral( "returnedCount" ) ).toInt(), entries.size() );
        for( int i = 0; i < entries.size(); ++i )
          QCOMPARE( entries.at( i ).toObject().value( QStringLiteral( "index" ) ).toInt(), offset + i );
        offset += entries.size();
        const bool more = page.value( QStringLiteral( "hasMore" ) ).toBool();
        QCOMPARE( more, offset < kReadRows );
        QCOMPARE( string( page, QStringLiteral( "nextCursor" ) ).isEmpty(), !more );
      }
      QCOMPARE( offset, kReadRows ); // 整页读完
      QCOMPARE( offset, seen.rows.size() );
    }
    else
      QCOMPARE( string( seen.readPage, QStringLiteral( "contract" ) ), QStringLiteral( "paleo.petrophysics-curve-read.v1" ) );
    checkRows( seen.rows );
    qInfo( "typed read delivery: %s",
           seen.readReferenced ? qPrintable( QStringLiteral( "chat-result-v1 reference + %1 read_result page(s)" ).arg( seen.pages.size() ) )
                               : "inline data" );
    const int readRows = seen.rows.size();
    const int readValid = readRows - ( readRows > 7 ? 1 : 0 );
    QCOMPARE( chat.messages().last().content,
              QStringLiteral( "VSH vsh_linear rows=%1 valid=%2" ).arg( readRows ).arg( readValid ) );
    QCOMPARE( int( fixture.catalog.versions().size() ), versionsBefore ); // 读取不发布

    // ---- 轮 3：publish（只搬运已计算成果，不重算）。
    ++turnIndex;
    runTurn( QStringLiteral( "publish the computed curve" ) );
    QCOMPARE( rounds.size(), 5 + turn2Rounds + 3 );
    QCOMPARE( requested.size(), 5 + 2 + seen.pages.size() + 2 );
    QVERIFY2( results.last().at( 1 ).toBool(), qPrintable( results.last().at( 2 ).toString() ) );
    QVERIFY( !seen.publishId.isEmpty() && seen.publishId != seen.computeId );
    QCOMPARE( string( seen.publish, QStringLiteral( "commitState" ) ), QStringLiteral( "committed" ) );
    QCOMPARE( string( seen.publish, QStringLiteral( "code" ) ), QStringLiteral( "committed" ) );
    QCOMPARE( string( seen.publish, QStringLiteral( "execution" ) ), QStringLiteral( "succeeded" ) );
    QVERIFY( !string( seen.publish, QStringLiteral( "commitReceiptRef" ) ).isEmpty() );
    QCOMPARE( chat.messages().last().content, QStringLiteral( "publish=committed" ) );
    QCOMPARE( int( fixture.catalog.versions().size() ), versionsBefore + 2 );
    QCOMPARE( fixture.catalog.assetCountsByType().value( QStringLiteral( "agent_result" ) ), 2 );
    const QString grVersion = string( fixture.refs.value( QStringLiteral( "GR" ) ), QStringLiteral( "source_version_id" ) );
    int publishedVersions = 0;
    for( const CatalogVersion &version : fixture.catalog.versions() )
    {
      if( fixture.catalog.assetById( version.assetId ).type != QLatin1String( "agent_result" ) )
        continue;
      ++publishedVersions;
      QCOMPARE( version.parentVersionIds, QStringList{ grVersion } );
    }
    QCOMPARE( publishedVersions, 2 );
    QCOMPARE( fixture.get( seen.computeId ).value( QStringLiteral( "computeCount" ) ).toInt(), 1 ); // publish 不重算
    QCOMPARE( fixture.modelCurveCount(), curvesBefore ); // 成果不写回 Data_service well_log 模型

    // 会话落盘可读回：三轮的工具配对完整。
    ChatSession stored;
    QString error;
    QVERIFY2( ChatSessionStore::load( chat.session().id, &stored, &error ), qPrintable( error ) );
    int storedTools = 0;
    for( const ChatMessage &message : stored.messages )
      storedTools += int( message.role == ChatRole::Tool );
    QCOMPARE( storedTools, results.size() );

    // ---- 轮 4：三次非法调用经同一 Pi 回路被拒，如实转述机器码，且没有任何副作用。
    const int versionsAfterPublish = int( fixture.catalog.versions().size() );
    const int resultsBefore = results.size();
    ++turnIndex;
    runTurn( QStringLiteral( "try the three illegal curve requests" ) );
    QCOMPARE( rounds.size(), 5 + turn2Rounds + 3 + 4 );
    QCOMPARE( requested.size(), resultsBefore + 6 );
    QCOMPARE( results.size(), resultsBefore + 6 );
    QVERIFY( results.at( resultsBefore ).at( 1 ).toBool() && results.at( resultsBefore + 1 ).at( 1 ).toBool() &&
             results.at( resultsBefore + 2 ).at( 1 ).toBool() );
    for( int i = resultsBefore + 3; i < results.size(); ++i )
      QVERIFY2( !results.at( i ).at( 1 ).toBool(), qPrintable( results.at( i ).at( 2 ).toString() ) );
    QCOMPARE( seen.rejected.size(), 3 );
    const auto rejectedCode = [&seen]( const char *key ) {
      return seen.rejected.value( QLatin1String( key ) ).code();
    };
    QVERIFY2( rejectedCode( "pi-legacy-unit" ).contains( QLatin1String( "petrophysics_unit_unsupported" ) ),
              qPrintable( json( seen.rejected.value( QStringLiteral( "pi-legacy-unit" ) ).envelope ) ) );
    QVERIFY2( rejectedCode( "pi-approved" ).contains( QLatin1String( "untrusted_authority" ) ),
              qPrintable( json( seen.rejected.value( QStringLiteral( "pi-approved" ) ).envelope ) ) );
    QVERIFY2( !rejectedCode( "pi-forged-source" ).isEmpty(),
              qPrintable( json( seen.rejected.value( QStringLiteral( "pi-forged-source" ) ).envelope ) ) );
    for( auto it = seen.rejected.cbegin(); it != seen.rejected.cend(); ++it )
      QVERIFY( !it->envelope.contains( QStringLiteral( "operationId" ) ) );
    QCOMPARE( int( fixture.catalog.versions().size() ), versionsAfterPublish );
    QCOMPARE( fixture.modelCurveCount(), curvesBefore );
    QVERIFY2( chat.messages().last().content.startsWith( QStringLiteral( "rejected: " ) ),
              qPrintable( chat.messages().last().content ) );

    // ---- 线上口径（M3 按需激活后各声明恰一次；首轮仅核心工具；私有事实不进模型请求）。
    int curveDeclaredBodies = 0;
    int readDeclaredBodies = 0;
    for( const QJsonObject &body : model.bodies )
    {
      const QJsonArray tools = body.value( QStringLiteral( "tools" ) ).toArray();
      const int cCurve = countName( tools, QString::fromLatin1( kCurveTool ) );
      const int cRead = countName( tools, QString::fromLatin1( kReadTool ) );
      QVERIFY( cCurve <= 1 );
      QVERIFY( cRead <= 1 );
      curveDeclaredBodies += cCurve;
      readDeclaredBodies += cRead;
      QCOMPARE( body.value( QStringLiteral( "tool_choice" ) ).toString(), QStringLiteral( "auto" ) );
      const QString text = QString::fromUtf8( QJsonDocument( body ).toJson( QJsonDocument::Compact ) );
      QVERIFY( !text.contains( QLatin1String( "host_tool_bindings" ) ) );
      QVERIFY( !text.contains( QLatin1String( "host_turn_id" ) ) );
      QVERIFY( !text.contains( QLatin1String( ".paleo/capability-ops" ) ) );
      QVERIFY( !text.contains( QLatin1String( "data.sqlite" ) ) );
    }
    QVERIFY( curveDeclaredBodies >= 1 );
    QVERIFY( readDeclaredBodies >= 1 );
    // 当前轮完整进请求、更早的轮按预算投影：所以按轮核对 curve 调用——每轮最后一次请求
    // 里（最后一条 user 之后）的 curve 调用数与幂等键。模型给的 "pi-prepare-1" 等
    // 不直达日志：线上 client_request_id 全部是宿主按会话/轮/调用/文档派生的键。
    QCOMPARE( curveCalls, 6 ); // 轮 1：prepare + compute；轮 3：publish；轮 4：三次非法调用
    QCOMPARE( model.bodies.size(), rounds.size() );
  }
};

int main( int argc, char **argv )
{
  TestJ1PetrophysPi test;
  return runHostTest( &test, argc, argv );
}
#include "tst_j1_petrophys_pi.moc"
