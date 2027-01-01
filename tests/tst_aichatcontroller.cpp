#include <QtTest>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <functional>
#include <QEventLoop>
#include <QHostAddress>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QStandardPaths>
#include <QTimer>
#include <QTemporaryDir>

#include "../src/ai/chat/llmclient.h"
#include "pichattestcontroller.h"
#include "workflow/pythonenvironmentcontroller.h"
#include "services/pythonenvironmentregistry.h"

// 方向51：AI 对话助手编排（workflow 层）——流式拼接、错误分类、取消语义、
// 会话落盘、禁用态。端点一律走 127.0.0.1 假服务器（无外网、无第三方 SDK）。
//
// 断言纪律：只断言语义（拼接结果/分类标签/状态迁移），不断言墙钟时长。
namespace {
// SSE 分块文本（真实流式服务把回答切成多个 delta 下发）。
const char kChunkA[] = "data: {\"choices\":[{\"delta\":{\"content\":\"砂岩\"}}]}\n\n";
const char kChunkB[] = "data: {\"choices\":[{\"delta\":{\"content\":\"为主\"}}]}\n\n";
const char kDone[] = "data: {\"choices\":[{\"delta\":{}}],\"usage\":{\"prompt_tokens\":11,\"completion_tokens\":2}}\n\n"
                     "data: [DONE]\n\n";
const char kSelectFaciesChunk[] =
  "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"c0\",\"type\":\"function\","
  "\"function\":{\"name\":\"paleo.select_tools\",\"arguments\":\"{\\\"mode\\\":\\\"add\\\","
  "\\\"tools\\\":[\\\"paleo.well_facies_prediction\\\"]}\"}}]}}]}\n\n"
  "data: [DONE]\n\n";
const char kCoreToolChunk[] =
  "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"c-core\",\"type\":\"function\","
  "\"function\":{\"name\":\"paleo.capability_inspect\",\"arguments\":\"{\\\"kind\\\":\\\"tool\\\","
  "\\\"limit\\\":1}\"}}]}}]}\n\n"
  "data: [DONE]\n\n";
const char kToolChunk[] =
  "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"c1\",\"type\":\"function\","
  "\"function\":{\"name\":\"paleo.well_facies_prediction\",\"arguments\":\"{\\\"model\\\":\\\"f1\\\","
  "\\\"well_name\\\":\\\"A\\\"}\"}}]}}]}\n\n"
  "data: [DONE]\n\n";
// 两个相异调用均不带 id（非 OpenAI 官方端常见形态：流式帧省略 tool_call id，
// 解析边界 hasIdentity 只查 index+name）。两个空 id 不能被按 id 去重误判成
// 重复——第二个调用必须照常分发执行（full-audit-20261028 F-02）。
const char kToolChunkEmptyIds[] =
  "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"type\":\"function\","
  "\"function\":{\"name\":\"paleo.capability_inspect\",\"arguments\":\"{\\\"kind\\\":\\\"tool\\\","
  "\\\"query\\\":\\\"query\\\"}\"}}]}}]}\n\n"
  "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":1,\"type\":\"function\","
  "\"function\":{\"name\":\"paleo.capability_inspect\",\"arguments\":\"{\\\"kind\\\":\\\"tool\\\","
  "\\\"query\\\":\\\"lineage\\\"}\"}}]}}]}\n\n"
  "data: [DONE]\n\n";
} // namespace

class FakeLlmServer : public QObject {
  Q_OBJECT
public:
  enum class Mode { Stream, CoreToolCall, ToolCalls, ToolCallsEmptyIds, ToolCallsHang, Unauthorized, Slow, PlainJson,
                    MalformedArguments, TooManyCalls, HugeArguments, FourCalls };

  bool start(Mode mode) {
    m_mode = mode;
    connect(&m_server, &QTcpServer::newConnection, this, [this] {
      serve(m_server.nextPendingConnection());
    });
    return m_server.listen(QHostAddress::LocalHost, 0);
  }
  QUrl endpoint() const {
    return QUrl(QStringLiteral("http://127.0.0.1:%1/v1")
                  .arg(m_server.serverPort()));
  }
  int requestCount() const { return m_requests; }
  // C-1（full-audit-20261021）：捕获完整请求（头+体），供请求体内容断言。
  QVector<QByteArray> requestBodies() const { return m_bodies; }

private:
  void serve(QTcpSocket *sock) {
    if (!sock)
      return;
    connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
    auto buf = std::make_shared<QByteArray>();
    connect(sock, &QTcpSocket::readyRead, sock, [this, sock, buf] {
      buf->append(sock->readAll());
      const int headerEnd = buf->indexOf("\r\n\r\n");
      if (headerEnd < 0)
        return;
      const QString header = QString::fromUtf8(buf->left(headerEnd));
      const int contentLength =
        header.section("Content-Length:", 1, 1, QString::SectionCaseInsensitiveSeps)
          .section("\r", 0, 0).trimmed().toInt();
      if (buf->mid(headerEnd + 4).size() < contentLength)
        return;
      m_bodies.append(QByteArray(buf->constData(), headerEnd + 4 + contentLength));
      *buf = buf->mid(headerEnd + 4 + contentLength);
      respond(sock);
    });
  }
  void respond(QTcpSocket *sock) {
    ++m_requests;
    if (m_mode == Mode::Slow)
      return; // 挂起不答：逼客户端空闲超时
    if (m_mode == Mode::ToolCallsHang) {
      // 工具帧完整送达但流不收尾（无 [DONE]）：客户端收到 tool_calls 后
      // 空闲超时——「错误前帧已到」的协议边界场景。
      sock->write("HTTP/1.1 200 OK\r\nConnection: close\r\n"
                  "Content-Type: text/event-stream\r\n\r\n");
      const QByteArray frame =
        "data: {\"choices\":[{\"delta\":{\"tool_calls\":[{\"index\":0,\"id\":\"c1\","
        "\"type\":\"function\",\"function\":{\"name\":\"paleo.well_facies_prediction\","
        "\"arguments\":\"{\\\"model\\\":\\\"f1\\\",\\\"well_name\\\":\\\"A\\\"}\"}}]}}]}\n\n";
      QTimer::singleShot(20, sock, [sock, frame] { sock->write(frame); });
      return;
    }
    if (m_mode == Mode::Unauthorized) {
      const QByteArray body = "{\"error\":{\"message\":\"bad key\"}}";
      sock->write("HTTP/1.1 401 Unauthorized\r\nConnection: close\r\n"
                  "Content-Type: application/json\r\nContent-Length: " +
                  QByteArray::number(body.size()) + "\r\n\r\n" + body);
      return;
    }
    if (m_mode == Mode::TooManyCalls || m_mode == Mode::HugeArguments || m_mode == Mode::FourCalls) {
      QJsonArray calls;
      const int count = m_mode == Mode::TooManyCalls ? 9 : m_mode == Mode::FourCalls ? 4 : 1;
      for (int i = 0; i < count; ++i) {
        if (m_mode == Mode::FourCalls) {
          const QJsonObject args{{"kind", "tool"}, {"limit", i + 1}};
          calls.append(QJsonObject{{"index", i}, {"id", QStringLiteral("c%1-%2").arg(m_requests).arg(i)},
              {"type", "function"}, {"function", QJsonObject{{"name", "paleo.capability_inspect"},
                {"arguments", QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact))}}}});
        } else {
          const QJsonObject args{{"model", "f1"}, {"well_name", m_mode == Mode::HugeArguments ? QString(20000, 'x') : "A"}};
          calls.append(QJsonObject{{"index", i}, {"id", QStringLiteral("c%1-%2").arg(m_requests).arg(i)},
              {"type", "function"}, {"function", QJsonObject{{"name", "paleo.well_facies_prediction"},
                {"arguments", QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact))}}}});
        }
      }
      const QJsonObject delta{{"tool_calls", calls}};
      const QJsonObject choice{{"delta", delta}};
      const QJsonObject event{{"choices", QJsonArray{choice}}};
      const auto body = QJsonDocument(event).toJson(QJsonDocument::Compact);
      sock->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: text/event-stream\r\n\r\n");
      sock->write("data: " + body + "\n\ndata: [DONE]\n\n");
      sock->disconnectFromHost();
      return;
    }
    if (m_mode == Mode::PlainJson) {
      // 服务端无视请求体里的 "stream": true，直接回普通 chat completions
      // JSON（Content-Type 也不是 event-stream）——#588：客户端必须按非
      // 流式解析出内容，不许把「零增量 + finishUp(stop)」当成功收尾。
      const QByteArray body =
        "{\"choices\":[{\"index\":0,\"finish_reason\":\"stop\",\"message\":"
        "{\"role\":\"assistant\",\"content\":\"石灰岩\"}}],"
        "\"usage\":{\"prompt_tokens\":7,\"completion_tokens\":3}}";
      sock->write("HTTP/1.1 200 OK\r\nConnection: close\r\n"
                  "Content-Type: application/json\r\nContent-Length: " +
                  QByteArray::number(body.size()) + "\r\n\r\n" + body);
      return;
    }
    if (m_mode == Mode::MalformedArguments) {
      // F9-7：非流式应答里 arguments 为非 string/object（null）——必须如实
      // 拒绝为 malformed_arguments，不得降级成 "{}" 无参调用执行。
      const QByteArray body =
        "{\"choices\":[{\"index\":0,\"finish_reason\":\"tool_calls\",\"message\":"
        "{\"role\":\"assistant\",\"content\":\"\",\"tool_calls\":[{\"id\":\"bad-1\","
        "\"type\":\"function\",\"function\":{\"name\":\"paleo.clear_well_selection\","
        "\"arguments\":null}}]}}],\"usage\":{\"prompt_tokens\":3,\"completion_tokens\":2}}";
      sock->write("HTTP/1.1 200 OK\r\nConnection: close\r\n"
                  "Content-Type: application/json\r\nContent-Length: " +
                  QByteArray::number(body.size()) + "\r\n\r\n" + body);
      return;
    }
    // 流式：不写 Content-Length（分块写、写完关连接），让 readyRead 多次触发。
    sock->write("HTTP/1.1 200 OK\r\nConnection: close\r\n"
                "Content-Type: text/event-stream\r\n\r\n");
    const QByteArray tail =
      m_mode == Mode::CoreToolCall ? QByteArray(kCoreToolChunk)
                                   : m_mode == Mode::ToolCalls
                                         ? (m_requests == 1 ? QByteArray(kSelectFaciesChunk) : QByteArray(kToolChunk))
                                         : m_mode == Mode::ToolCallsEmptyIds
                                               ? QByteArray(kToolChunkEmptyIds)
                                               : QByteArray(kDone);
    QTimer::singleShot(20, sock, [sock] { sock->write(kChunkA); });
    QTimer::singleShot(45, sock, [sock] { sock->write(kChunkB); });
    QTimer::singleShot(70, sock, [sock, tail] {
      sock->write(tail);
      sock->disconnectFromHost();
    });
  }

  Mode m_mode = Mode::Stream;
  QTcpServer m_server;
  int m_requests = 0;
  QVector<QByteArray> m_bodies;
};

class TestAiChatController : public QObject {
  Q_OBJECT
private slots:
  void initTestCase();
  void init();
  void cleanup();
  void streamingAssemblesAnswerAndSavesSession();
  void toolCallFramesReachThePanelWithHonestStatus();
  void emptyIdToolCallsAreNotDeduplicated();
  void toolBudgetRejectsWholeFrameBeforeExecution_data();
  void toolBudgetRejectsWholeFrameBeforeExecution();
  void cumulativeToolBudgetStopsWithCompletePairs();
  void legacyBrokenResultsAreOnlyAdaptedForTransmission();
  void synchronousCancelOnResultKeepsSingleAnswerAndStops();
  void unauthorizedResponseIsClassifiedAsAuthError();
  // #588 B.14：stream=true 而服务端回普通 JSON——必须解析出内容，不许把
  // 零增量当成功收尾（空答复冒充成功）。
  void plainJsonReplyUnderStreamFlagIsParsedNotSwallowed();
  void malformedNonStreamArgumentsRejectedBeforeExecution();
  void idleTimeoutIsClassifiedAsTimeout();
  void cancelDropsEmptyAssistantPlaceholder();
  void cancelDuringStreamingAfterToolFramesKeepsProtocol();
  void errorAfterToolFramesKeepsProtocolIntegrity();
  void disabledConfigReportsAndSendsNothing();
  void localImportSurvivesSessionSwitchAndReachesNextRequest();
  void localImportDuringStreamingKeepsAnswerAndReceipt();
  // 方向62
  void switchingSessionsFlushesUnsavedContentToDisk();
  void retryLastResendsWithoutDuplicatingUserMessage();
  void renameSessionPersistsTitleAndRejectsEmpty();
  void exportCurrentSessionWritesMarkdownMatchingSession();
  void applyConfigPersistsFileAndKeepsHonestDisabledState();
  void applyConfigRejectsStructuralProblemsWithoutSaving();
  void environmentSettingsShareRunnerAuthority();

private:
  static bool spinUntil(const std::function<bool()> &done, int timeoutMs = 15000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < timeoutMs)
      QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    return done();
  }
  LlmConfig baseConfig(const QUrl &endpoint, int timeoutMs = 5000) const;
  void dropSession(const QString &id);

  QStringList m_createdSessions;
};

LlmConfig TestAiChatController::baseConfig(const QUrl &endpoint,
                                           int timeoutMs) const {
  LlmConfig config;
  config.endpoint = endpoint;
  config.model = QStringLiteral("test-model");
  config.stream = true;
  config.timeoutMs = timeoutMs;
  config.apiKey = "sk-test-fixture"; // 只在内存里流转（不落 JSON）
  return config;
}

void TestAiChatController::dropSession(const QString &id) {
  if (id.isEmpty())
    return;
  QString error;
  ChatSessionStore::remove(id, &error);
}

void TestAiChatController::init() { m_createdSessions.clear(); }

// 会话存储重定向 .qttest 沙箱：Windows 上 XDG env 不改写 QStandardPaths，
// 不重定向会读写本机真实 %LOCALAPPDATA% 会话目录（方向62 起会话面变宽，
// 落盘断言/文件计数都需要封闭环境）。
void TestAiChatController::initTestCase() {
  QStandardPaths::setTestModeEnabled(true);
  QDir(ChatSessionStore::directory()).removeRecursively(); // 上轮残留清零
}

void TestAiChatController::cleanup() {
  for (const QString &id : m_createdSessions)
    dropSession(id);
  m_createdSessions.clear();
}

void TestAiChatController::streamingAssemblesAnswerAndSavesSession() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::Stream));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  QVERIFY(controller.enabled());
  QVERIFY(controller.statusText().contains(QStringLiteral("test-model")));

  QStringList deltas;
  connect(&controller, &AiChatController::assistantDelta, this,
          [&deltas](const QString &text) { deltas.append(text); });
  QSignalSpy piModelRequests(controller.piBridge(), &PiChatBridge::modelRequested);
  QSignalSpy finished(&controller, &AiChatController::streamingChanged);
  const QString id = controller.session().id;
  m_createdSessions.append(id);

  controller.sendUserText(QStringLiteral("这段是什么岩性？"));
  QVERIFY2(spinUntil([&controller] { return !controller.streaming(); }),
           "流式的结束信号必须到达（或超时报错）");
  QVERIFY(!finished.isEmpty());

  QCOMPARE(piModelRequests.size(), 1);
  // 拼接结果 = 完整回答（增量顺序不乱）。
  const QVector<ChatMessage> messages = controller.messages();
  QCOMPARE(messages.size(), 2); // user + assistant
  QCOMPARE(messages.last().role, ChatRole::Assistant);
  QCOMPARE(messages.last().content, QStringLiteral("砂岩为主"));
  QVERIFY2(deltas.size() >= 2, "增量必须分多次到达（流式而非一次性）");

  // 落盘：会话在用户目录里，重新可读。
  ChatSession stored;
  QString error;
  QVERIFY2(ChatSessionStore::load(id, &stored, &error), qPrintable(error));
  QCOMPARE(stored.messages.size(), 2);
  QCOMPARE(stored.messages.last().content, QStringLiteral("砂岩为主"));
}

void TestAiChatController::toolCallFramesReachThePanelWithHonestStatus() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::ToolCalls));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  m_createdSessions.append(controller.session().id);
  QSignalSpy dispatched(&controller, &AiChatController::toolCallDispatched);
  QSignalSpy results(&controller, &AiChatController::toolResultReady);
  controller.sendUserText(QStringLiteral("帮我跑一下测井相"));
  QVERIFY2(spinUntil([&dispatched] { return dispatched.size() >= 2; }),
           "工具调用帧必须被分发（含路由结论）");
  const QString status = dispatched.at(1).at(1).toString();
  // Old well-name payloads are rejected by the same typed parser as the schema.
  QVERIFY2(status.contains(QStringLiteral("不可用")), qPrintable(status));
  QVERIFY2(status.contains(QStringLiteral("unknown_well_request_field")),qPrintable(status));
  // The old backend emits a legacy well-name payload. The production v2 route
  // rejects it honestly; a route label must never imply successful prediction.
  QVERIFY2(spinUntil([&controller] { return !controller.streaming(); }, 20000),
           "诚实失败轮必须收敛（错误回灌→终答或上限停轮）");
  QVERIFY2(results.size() >= 2, "必须给出执行终态（失败也是终态）");
  QVERIFY(!results.at(1).at(1).toBool());
  const auto call=results.at(1).at(0).value<ChatToolCall>();
  QVERIFY(call.id.startsWith("host_"));
  QCOMPARE(call.id,dispatched.at(1).at(0).value<ChatToolCall>().id);
  QCOMPARE(call.name,QStringLiteral("paleo.well_facies_prediction"));
  const auto rejected=QJsonDocument::fromJson(results.at(1).at(2).toString().toUtf8()).object();
  QCOMPARE(rejected.value("code").toString(),QStringLiteral("unknown_well_request_field"));
}

// F-02（full-audit-20261028）：后端同帧下发两个相异工具调用且均省略 id——
// 去重只应作用于非空 id；空 id 参与去重会把第二个调用静默丢弃（少一次工具
// 执行，且会话里「2 条 calls + 1 条应答」恰好复现「每 call 恰好一答」400）。
void TestAiChatController::emptyIdToolCallsAreNotDeduplicated() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::ToolCallsEmptyIds));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  m_createdSessions.append(controller.session().id);
  QSignalSpy dispatched(&controller, &AiChatController::toolCallDispatched);
  QSignalSpy results(&controller, &AiChatController::toolResultReady);
  controller.sendUserText(QStringLiteral("两口井都跑一下测井相"));
  QVERIFY2(spinUntil([&controller] { return !controller.streaming(); }, 20000),
           "工具往返必须收敛（失败回灌→终答或上限停轮）");
  // 第一轮就把两个调用都分发执行——被去重丢掉第二个时第一轮只有 1 次。
  QVERIFY2(dispatched.size() >= 2,
           qPrintable(QStringLiteral("两个空 id 调用都应分发，实际 %1 次")
                        .arg(dispatched.size())));
  QVERIFY2(results.size() >= 2,
           qPrintable(QStringLiteral("两个调用都要有执行终态，实际 %1 个")
                        .arg(results.size())));
}

void TestAiChatController::toolBudgetRejectsWholeFrameBeforeExecution_data() {
  QTest::addColumn<int>("mode");
  QTest::newRow("too-many-calls") << int(FakeLlmServer::Mode::TooManyCalls);
  QTest::newRow("oversized-arguments") << int(FakeLlmServer::Mode::HugeArguments);
}

void TestAiChatController::toolBudgetRejectsWholeFrameBeforeExecution() {
  QFETCH(int, mode);
  FakeLlmServer server;
  QVERIFY(server.start(static_cast<FakeLlmServer::Mode>(mode)));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  m_createdSessions.append(controller.session().id);
  QSignalSpy results(&controller, &AiChatController::toolResultReady);
  QSignalSpy errors(&controller, &AiChatController::errorOccurred);
  QSignalSpy started(controller.toolRunner(), &AiChatToolRunner::toolStarted);
  controller.sendUserText(QStringLiteral("拒绝超限模型帧"));
  QVERIFY(spinUntil([&] { return !controller.streaming(); }));
  QCOMPARE(results.size(), 0);
  QCOMPARE(started.size(), 0);
  QCOMPARE(server.requestCount(), 1);
  QVERIFY(!errors.isEmpty());
  for (const auto &message : controller.messages()) {
    QVERIFY(message.toolCalls.isEmpty());
    QVERIFY(message.role != ChatRole::Tool);
  }
}

void TestAiChatController::cumulativeToolBudgetStopsWithCompletePairs() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::FourCalls));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  m_createdSessions.append(controller.session().id);
  QSignalSpy results(&controller, &AiChatController::toolResultReady);
  controller.sendUserText(QStringLiteral("多轮查询"));
  QVERIFY(spinUntil([&] { return !controller.streaming(); }));
  QVERIFY(results.size() >= 4);
  QVERIFY(results.size() <= AiChatController::kMaxCallsPerTurn);
  QSet<QString> calls, answers;
  for (const auto &message : controller.messages()) {
    for (const auto &call : message.toolCalls) calls.insert(call.id);
    if (message.role == ChatRole::Tool) {
      QVERIFY(!answers.contains(message.toolCallId));
      answers.insert(message.toolCallId);
      const auto value = QJsonDocument::fromJson(message.content.toUtf8()).object();
      QCOMPARE(value.value("contractVersion"), QJsonValue("paleo.tool-result.v1"));
    }
  }
  QCOMPARE(answers, calls);
}

void TestAiChatController::legacyBrokenResultsAreOnlyAdaptedForTransmission() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::Stream));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  auto stored = controller.session();
  m_createdSessions.append(stored.id);
  ChatMessage user; user.role = ChatRole::User; user.content = "old question";
  ChatMessage assistant; assistant.role = ChatRole::Assistant;
  assistant.toolCalls.append({"old-call", "paleo.query_project", "{\"topic\":\"wells\"}"});
  ChatMessage tool; tool.role = ChatRole::Tool; tool.toolCallId = "old-call";
  tool.content = QStringLiteral("{\"wells\":[…[结果超长已截断]");
  stored.messages = {user, assistant, tool};
  QString storageError;
  QVERIFY2(ChatSessionStore::save(stored, &storageError), qPrintable(storageError));
  QVERIFY(controller.loadSession(stored.id));
  controller.sendUserText(QStringLiteral("继续"));
  QVERIFY(spinUntil([&] { return !controller.streaming(); }));
  const auto wire = server.requestBodies().first();
  const auto body = QJsonDocument::fromJson(wire.mid(wire.indexOf("\r\n\r\n") + 4)).object();
  bool saw = false;
  for (const auto &entry : body.value("messages").toArray()) {
    const auto message = entry.toObject();
    if (message.value("tool_call_id") != QJsonValue("old-call")) continue;
    const auto payload = QJsonDocument::fromJson(message.value("content").toString().toUtf8()).object();
    QCOMPARE(payload.value("code"), QJsonValue("legacy_result_unavailable"));
    saw = true;
  }
  QVERIFY(saw);
  QCOMPARE(controller.messages()[2].content, tool.content);
}

void TestAiChatController::synchronousCancelOnResultKeepsSingleAnswerAndStops() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::CoreToolCall));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  m_createdSessions.append(controller.session().id);
  connect(&controller, &AiChatController::messageAppended, &controller,
          [&controller](const ChatMessage &message) {
    if (message.role == ChatRole::Tool) controller.cancel();
  });
  controller.sendUserText(QStringLiteral("结果到达时取消"));
  QVERIFY(spinUntil([&] { return !controller.streaming(); }));
  QCOMPARE(server.requestCount(), 1);
  int answers = 0;
  for (const auto &message : controller.messages())
    if (message.role == ChatRole::Tool) ++answers;
  QCOMPARE(answers, 1);
}

void TestAiChatController::unauthorizedResponseIsClassifiedAsAuthError() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::Unauthorized));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  m_createdSessions.append(controller.session().id);
  QSignalSpy errors(&controller, &AiChatController::errorOccurred);
  controller.sendUserText(QStringLiteral("hi"));
  QVERIFY2(spinUntil([&errors] { return errors.size() >= 1; }),
           "401 必须报错（不许静默）");
  const QString message = errors.at(0).at(0).toString();
  QVERIFY2(message.contains(llmErrorLabel(LlmErrorKind::Unauthorized)),
           qPrintable(message));
  QVERIFY(!controller.streaming());
}

// #588 B.14：stream=true 而服务端回普通 chat completions JSON（无视 stream
// 参数）——必须解析出内容；旧实现只认 SSE，零增量 + finishUp(stop) 把空答复
// 当成功收尾、不报错。
void TestAiChatController::plainJsonReplyUnderStreamFlagIsParsedNotSwallowed() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::PlainJson));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  QVERIFY(controller.config().stream); // 前提：客户端确实请求了流式
  m_createdSessions.append(controller.session().id);
  QSignalSpy errors(&controller, &AiChatController::errorOccurred);
  QStringList deltas;
  connect(&controller, &AiChatController::assistantDelta, this,
          [&deltas](const QString &text) { deltas.append(text); });

  controller.sendUserText(QStringLiteral("这段是什么岩性？"));
  QVERIFY2(spinUntil([&controller] { return !controller.streaming(); }),
           "普通 JSON 应答必须收尾（或超时报错）");

  // 内容被解析出来（不是空答复被当成功）。
  const QVector<ChatMessage> messages = controller.messages();
  QCOMPARE(messages.size(), 2); // user + assistant
  QCOMPARE(messages.last().role, ChatRole::Assistant);
  QCOMPARE(messages.last().content, QStringLiteral("石灰岩"));
  QCOMPARE(deltas.join(QString()), QStringLiteral("石灰岩"));
  QVERIFY2(errors.isEmpty(),
           "合法应答不得报错（空答复冒充成功与误报都不允许）");
}

// F9-7：非流式应答的 arguments 类型非法（null）不得被 fromJson 改写成 "{}"
// 当成无参工具执行；整轮如实拒绝为 malformed_arguments。
void TestAiChatController::malformedNonStreamArgumentsRejectedBeforeExecution() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::MalformedArguments));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  m_createdSessions.append(controller.session().id);
  QSignalSpy errors(&controller, &AiChatController::errorOccurred);
  QSignalSpy started(&controller, &AiChatController::toolExecutionStarted);
  controller.sendUserText(QStringLiteral("清空选择"));
  QVERIFY2(spinUntil([&controller] { return !controller.streaming(); }),
           "畸形实参应答必须收尾");
  QVERIFY2(errors.size() >= 1, "畸形 arguments 必须如实报错");
  QCOMPARE(errors.at(0).at(0).toString(), QStringLiteral("malformed_arguments"));
  QCOMPARE(started.size(), 0); // 不得进入工具执行相
  const QVector<ChatMessage> messages = controller.messages();
  QVERIFY(!messages.isEmpty());
  QCOMPARE(messages.last().role, ChatRole::Assistant);
  QVERIFY(messages.last().toolCalls.isEmpty());
  QVERIFY(messages.last().content.contains(
      QStringLiteral("[malformed_arguments]")));
}

void TestAiChatController::idleTimeoutIsClassifiedAsTimeout() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::Slow));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint(), 300));
  m_createdSessions.append(controller.session().id);
  QSignalSpy errors(&controller, &AiChatController::errorOccurred);
  controller.sendUserText(QStringLiteral("hi"));
  QVERIFY2(spinUntil([&errors] { return errors.size() >= 1; }),
           "空闲超时必须报错（不许挂死）");
  const QString message = errors.at(0).at(0).toString();
  QVERIFY2(message.contains(llmErrorLabel(LlmErrorKind::Timeout)),
           qPrintable(message));
  QVERIFY(!controller.streaming());
}

void TestAiChatController::cancelDropsEmptyAssistantPlaceholder() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::Slow));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint(), 5000));
  m_createdSessions.append(controller.session().id);
  controller.sendUserText(QStringLiteral("hi"));
  QVERIFY(controller.streaming());
  QVERIFY2(spinUntil([&server] { return server.requestCount() == 1; }),
           "等待 Pi 请求模型并创建助手占位后再取消");
  controller.cancel();
  QVERIFY(!controller.streaming());
  QSignalSpy refreshed(&controller, &AiChatController::statusChanged);
  QVERIFY(spinUntil([&] { return !refreshed.isEmpty() && controller.canRetry(); }));
  const QVector<ChatMessage> messages = controller.messages();
  QCOMPARE(messages.size(), 1); // 只剩用户那条：空白的助手占位被摘掉
  QCOMPARE(messages.first().role, ChatRole::User);
}

// 错误路径协议完整性：工具帧完整到达后请求出错（空闲超时）——历史上
// assistant 已带 tool_calls，若不补 role=tool 应答，下轮请求原样上送即
// 违反 OpenAI 协议（400，会话每轮复现）。cancel 路径早有同款补帧
//（cancel 合成「已取消」），错误路径修前是裸 clear。修前红：断言
// 每个 callId 都有应答、尾部不再挂未应答帧。
void TestAiChatController::errorAfterToolFramesKeepsProtocolIntegrity() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::ToolCallsHang));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint(), 700));
  m_createdSessions.append(controller.session().id);
  QSignalSpy dispatched(&controller, &AiChatController::toolCallDispatched);
  QSignalSpy errors(&controller, &AiChatController::errorOccurred);
  controller.sendUserText(QStringLiteral("帮我跑一下测井相"));
  QVERIFY2(spinUntil([&dispatched] { return dispatched.size() >= 1; }),
           "工具帧必须先完整到达");
  QVERIFY2(spinUntil([&errors] { return errors.size() >= 1; }, 10000),
           "挂起的流必须以错误收尾（空闲超时）");
  QVERIFY(!controller.streaming());

  const QVector<ChatMessage> messages = controller.messages();
  QSet<QString> callIds, answered;
  for (const ChatMessage &m : messages) {
    if (m.role == ChatRole::Assistant)
      for (const ChatToolCall &c : m.toolCalls)
        callIds.insert(c.id);
    if (m.role == ChatRole::Tool && !m.toolCallId.isEmpty())
      answered.insert(m.toolCallId);
  }
  QVERIFY(!callIds.isEmpty());          // 场景自检：帧确实在历史里
  for (const QString &id : callIds)
    QVERIFY2(answered.contains(id),
             qPrintable(QStringLiteral("call %1 缺 role=tool 应答").arg(id)));
}

// 流式中途取消的同款协议洞（S5 review P2-2 钉子）：工具帧已完整到达、
// 轮未 finish 时取消——m_unansweredCalls 未填充，cancel 若只靠它会留下
// 未应答帧。每个 callId 必须有 role=tool 应答。
void TestAiChatController::cancelDuringStreamingAfterToolFramesKeepsProtocol()
{
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::ToolCallsHang));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint(), 20000)); // 长超时：由 cancel 收
  m_createdSessions.append(controller.session().id);
  QSignalSpy dispatched(&controller, &AiChatController::toolCallDispatched);
  controller.sendUserText(QStringLiteral("帮我跑一下测井相"));
  QVERIFY2(spinUntil([&dispatched] { return dispatched.size() >= 1; }),
           "工具帧必须先完整到达");
  QVERIFY(controller.streaming());
  controller.cancel();
  QVERIFY(!controller.streaming());

  const QVector<ChatMessage> messages = controller.messages();
  QSet<QString> callIds, answered;
  for (const ChatMessage &m : messages) {
    if (m.role == ChatRole::Assistant)
      for (const ChatToolCall &c : m.toolCalls)
        callIds.insert(c.id);
    if (m.role == ChatRole::Tool && !m.toolCallId.isEmpty())
      answered.insert(m.toolCallId);
  }
  QVERIFY(!callIds.isEmpty());
  for (const QString &id : callIds)
    QVERIFY2(answered.contains(id),
             qPrintable(QStringLiteral("call %1 缺 role=tool 应答").arg(id)));
}

void TestAiChatController::localImportSurvivesSessionSwitchAndReachesNextRequest() {
  PiTestChatController controller;
  const auto origin = controller.session().id;
  m_createdSessions << origin;
  QString error;
  QVERIFY2(controller.recordImportReceipt(origin, "Selected 1 file", &error), qPrintable(error));
  controller.newSession();
  m_createdSessions << controller.session().id;
  QVERIFY2(controller.recordImportReceipt(origin, "W1.las | WellLog | asset-42", &error),
           qPrintable(error));
  QVERIFY(controller.messages().isEmpty());
  QVERIFY2(controller.loadSession(origin, &error), qPrintable(error));
  QCOMPARE(controller.messages().size(), 2);
  QVERIFY(controller.messages().last().content.contains("asset-42"));
  QVERIFY(controller.messages().last().localImportReceipt);
  QVERIFY(!controller.canRetry());

  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::Stream));
  controller.setConfig(baseConfig(server.endpoint()));
  controller.sendUserText("Which log did I import?");
  QVERIFY(spinUntil([&] { return !controller.streaming(); }));
  QCOMPARE(server.requestCount(), 1);
  QVERIFY(server.requestBodies().constFirst().contains("asset-42"));
  QVERIFY(!server.requestBodies().constFirst().contains("local_import_receipt"));
  QVERIFY(controller.removeSession(origin, &error));
  QVERIFY(!controller.recordImportReceipt(origin, "late receipt", &error));
  QVERIFY(!QFile::exists(ChatSessionStore::pathFor(origin)));
}

void TestAiChatController::localImportDuringStreamingKeepsAnswerAndReceipt() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::Stream));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  const auto origin = controller.session().id;
  m_createdSessions << origin;
  controller.sendUserText("What is here?");
  QVERIFY(controller.streaming());
  QVERIFY(controller.recordImportReceipt(origin, "map.geojson | asset-7"));
  QVERIFY(spinUntil([&] { return !controller.streaming(); }));
  ChatSession saved;
  QString error;
  QVERIFY2(ChatSessionStore::load(origin, &saved, &error), qPrintable(error));
  QCOMPARE(saved.messages.size(), 3);
  QCOMPARE(saved.messages[1].content, QStringLiteral("砂岩为主"));
  QVERIFY(saved.messages[2].content.contains("asset-7"));
  QCOMPARE(server.requestCount(), 1);
}

void TestAiChatController::disabledConfigReportsAndSendsNothing() {
  AiChatController controller; // 无端点/模型/密钥
  QVERIFY(!controller.enabled());
  QVERIFY(!controller.statusText().isEmpty());
  QSignalSpy errors(&controller, &AiChatController::errorOccurred);
  QSignalSpy appended(&controller, &AiChatController::messageAppended);
  controller.sendUserText(QStringLiteral("hi"));
  QCOMPARE(errors.size(), 1);           // 禁用态如实报错
  QCOMPARE(appended.size(), 0);         // 且不写历史（没有"假装回答"）
  QVERIFY(errors.at(0).at(0).toString().contains(QStringLiteral("尚未配置")));
}

// 方向62：切换会话语义钉死——切换把「当时的内存态历史」原样落盘
// （本轮因取消没等到 finished 落盘，也不许丢）。
void TestAiChatController::switchingSessionsFlushesUnsavedContentToDisk() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::Slow)); // 挂起：逼出未保存态
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  const QString idA = controller.session().id;
  m_createdSessions.append(idA);
  controller.sendUserText(QStringLiteral("这轮回答不会到"));
  controller.cancel(); // 只剩 user 消息；finished 没发生 → 未落盘
  QCOMPARE(controller.messages().size(), 1);
  const QVector<ChatMessage> snapshotA = controller.messages(); // 切换前快照
  QString error;
  // 方向61 起 cancel 即落盘（作废帧一并记账）——A 此刻可能已在盘上；
  // 本测试钉的是「切换不丢/不改写」，不再要求未落盘前提。

  // 另一个会话 B（直接造文件），切过去。
  ChatSession sessionB;
  sessionB.id = ChatSessionStore::newSessionId();
  sessionB.title = QStringLiteral("B");
  sessionB.createdAt = sessionB.updatedAt = QDateTime::currentDateTime();
  ChatMessage seeded;
  seeded.role = ChatRole::User;
  seeded.content = QStringLiteral("存量问题");
  sessionB.messages.append(seeded);
  QVERIFY2(ChatSessionStore::save(sessionB, &error), qPrintable(error));
  m_createdSessions.append(sessionB.id);

  QVERIFY(controller.loadSession(sessionB.id));
  // 切换把 A 落了盘：内容与切换前的内存快照一致（消息级相等）。
  ChatSession storedA;
  QVERIFY2(ChatSessionStore::load(idA, &storedA, &error), qPrintable(error));
  QCOMPARE(storedA.messages.size(), snapshotA.size());
  for (int i = 0; i < snapshotA.size(); ++i) {
    QCOMPARE(storedA.messages.at(i).role, snapshotA.at(i).role);
    QCOMPARE(storedA.messages.at(i).content, snapshotA.at(i).content);
  }
  // 切回 A：历史完整回来。
  QVERIFY(controller.loadSession(idA));
  QCOMPARE(controller.messages().size(), snapshotA.size());
}

void TestAiChatController::retryLastResendsWithoutDuplicatingUserMessage() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::Stream));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  m_createdSessions.append(controller.session().id);
  controller.sendUserText(QStringLiteral("这段是什么岩性？"));
  QVERIFY2(spinUntil([&controller] { return !controller.streaming(); }),
           "第一轮必须结束");
  QCOMPARE(server.requestCount(), 1);

  QVERIFY(controller.canRetry());
  controller.retryLast();
  QVERIFY2(spinUntil([&controller] { return !controller.streaming(); }),
           "重发的一轮必须结束");
  QCOMPARE(server.requestCount(), 2);
  // C-1（full-audit-20261021）：重试轮请求必须与首轮同口径携带领域工具——
  // 此前 retryLast 手工复制上送序列时漏了 tools()，重试轮静默失去工具调用。
  const QVector<QByteArray> bodies = server.requestBodies();
  QCOMPARE(bodies.size(), 2);
  QVERIFY2(bodies.first().contains("\"tools\""),
           "首轮请求应携带 tools");
  QVERIFY2(bodies.at(1).contains("\"tools\""),
           "重试轮请求必须携带 tools（C-1 回归）");
  QVERIFY2(bodies.at(1).contains("paleo."),
           "重试轮 tools 应含领域工具定义");
  const QVector<ChatMessage> messages = controller.messages();
  QCOMPARE(messages.size(), 2); // user + assistant，无重复 user
  QCOMPARE(messages.first().role, ChatRole::User);
  QCOMPARE(messages.last().role, ChatRole::Assistant);
  QCOMPARE(messages.last().content, QStringLiteral("砂岩为主"));
}

void TestAiChatController::renameSessionPersistsTitleAndRejectsEmpty() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::Stream));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  const QString id = controller.session().id;
  m_createdSessions.append(id);
  controller.sendUserText(QStringLiteral("hi"));
  QVERIFY2(spinUntil([&controller] { return !controller.streaming(); }),
           "一轮必须结束（空会话不落盘，重命名无处写）");

  QString error;
  QVERIFY(!controller.renameSession(id, QStringLiteral("  "), &error));
  QVERIFY(!error.isEmpty()); // 空标题如实拒绝

  QVERIFY(controller.renameSession(id, QStringLiteral("新标题"), &error));
  ChatSession stored;
  QVERIFY2(ChatSessionStore::load(id, &stored, &error), qPrintable(error));
  QCOMPARE(stored.title, QStringLiteral("新标题"));
  // 当前会话重命名后内存态标题同步（下拉显示用 displayTitle）。
  QCOMPARE(controller.session().title, QStringLiteral("新标题"));
}

void TestAiChatController::exportCurrentSessionWritesMarkdownMatchingSession() {
  FakeLlmServer server;
  QVERIFY(server.start(FakeLlmServer::Mode::Stream));
  PiTestChatController controller;
  controller.setConfig(baseConfig(server.endpoint()));
  m_createdSessions.append(controller.session().id);
  controller.sendUserText(QStringLiteral("这段是什么岩性？"));
  QVERIFY2(spinUntil([&controller] { return !controller.streaming(); }),
           "一轮必须结束");

  // 导出落会话沙箱目录（.qttest）——本机 QTemporaryDir 有宿主级问题
  // （tst_las 同症状红），不引入同类依赖。
  const QString path =
    ChatSessionStore::directory() + QStringLiteral("/export-test.md");
  QString error;
  QVERIFY2(controller.exportCurrentSession(path, &error), qPrintable(error));
  QFile file(path);
  QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(file.errorString()));
  const QString markdown = QString::fromUtf8(file.readAll());
  file.close();
  QVERIFY(markdown.contains(QStringLiteral("## 你")));
  QVERIFY(markdown.contains(QStringLiteral("这段是什么岩性？")));
  QVERIFY(markdown.contains(QStringLiteral("砂岩为主")));
  QCOMPARE(markdown, controller.session().toMarkdown()); // 导出口径单一来源
  QVERIFY(!controller.exportCurrentSession(QString(), &error)); // 空路径拒绝
  QFile::remove(path);
}

// 方向62：图形化配置的应用编排（对话框只发意图，落盘在这里）。
void TestAiChatController::applyConfigPersistsFileAndKeepsHonestDisabledState() {
  QFile::remove(LlmConfig::path());
  AiChatController controller; // 未配置态
  qunsetenv("PALEO_LLM_ENDPOINT");
  qunsetenv("PALEO_LLM_MODEL");
  qunsetenv("PALEO_LLM_API_KEY");
  QSignalSpy statusChanges(&controller, &AiChatController::statusChanged);

  LlmConfig form;
  form.endpoint = QUrl(QStringLiteral("https://llm.example.com/v1"));
  form.model = QStringLiteral("geo-model-7b");
  form.maxTokens = 2048;
  form.timeoutMs = 45000;
  form.stream = false;

  bool doneOk = false;
  QString doneError = QStringLiteral("unset");
  controller.applyConfig(form, QByteArray(), false, &controller,
                         [&](bool ok, const QString &error) {
                           doneOk = ok;
                           doneError = error;
                         });
  QVERIFY2(doneOk, qPrintable(doneError));
  QVERIFY(QFile::exists(LlmConfig::path()));
  // 文件读回 round-trip：表单值即磁盘值（密钥除外——不在 JSON 面）。
  const LlmConfig loaded = LlmConfig::load();
  QCOMPARE(loaded.endpoint.toString(),
           QStringLiteral("https://llm.example.com/v1"));
  QCOMPARE(loaded.model, QStringLiteral("geo-model-7b"));
  QCOMPARE(loaded.maxTokens, 2048);
  QCOMPARE(loaded.timeoutMs, 45000);
  QCOMPARE(loaded.stream, false);
  // 诚实面：未提供密钥 → 应用成功但助手仍禁用，状态行说明原因。
  QVERIFY(!controller.enabled());
  QVERIFY(controller.statusText().contains(QStringLiteral("密钥")));
  QVERIFY(!statusChanges.isEmpty()); // 应用即生效（状态行已刷新）
  QCOMPARE(controller.config().model, QStringLiteral("geo-model-7b"));
  QFile::remove(LlmConfig::path());
}

void TestAiChatController::applyConfigRejectsStructuralProblemsWithoutSaving() {
  QFile::remove(LlmConfig::path());
  AiChatController controller;
  LlmConfig form;
  form.endpoint = QUrl(QStringLiteral("not-a-url"));
  form.model = QStringLiteral("m");
  bool doneOk = true;
  QString doneError;
  controller.applyConfig(form, QByteArray(), false, &controller,
                         [&](bool ok, const QString &error) {
                           doneOk = ok;
                           doneError = error;
                         });
  QVERIFY(!doneOk);                 // 结构非法：如实拒绝
  QVERIFY(!doneError.isEmpty());    // 且给出原因
  QVERIFY(!QFile::exists(LlmConfig::path())); // 不落盘
}

void TestAiChatController::environmentSettingsShareRunnerAuthority() {
  QTemporaryDir directory; QVERIFY(directory.isValid());
  auto registry = std::make_shared<paleo::python::PythonEnvironmentRegistry>(directory.filePath("agent-python.json"));
  AiChatController host; host.toolRunner()->setPythonEnvironments(registry);
  QObject settingsOwner;
  auto *first = host.createPythonEnvironmentController(&settingsOwner);
  auto *second = host.createPythonEnvironmentController(&settingsOwner);
  QVERIFY(!second->redactedDiagnostics().value("status").toObject().value("emergencyDenied").toBool());
  first->disable();
  QVERIFY(second->redactedDiagnostics().value("status").toObject().value("emergencyDenied").toBool());
  QVERIFY(!QFile::exists(directory.filePath("agent-python.json")));
}

int main(int argc, char *argv[]) {
  QCoreApplication app(argc, argv);
  TestAiChatController tc;
  return QTest::qExec(&tc, argc, argv);
}

#include "tst_aichatcontroller.moc"
