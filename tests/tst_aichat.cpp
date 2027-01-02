#include <QtTest>
#include <QCoreApplication>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>

#include "../src/ai/chat/chatmessage.h"
#include "../src/ai/chat/chatsession.h"
#include "../src/ai/chat/domaintools.h"
#include "../src/ai/chat/llmclient.h"
#include "../src/domain/wellfaciesrequest.h"
#include "../src/services/pythonnumerictable.h"
#include "../src/services/toolresultprotocol.h"
#include "../src/services/pythonseismictrace.h"
#include "../src/services/pythontableoutputspec.h"
#include "../src/services/pythongeneratedoutputspec.h"

// 方向51：对话域模型 + 会话持久化 + SSE 解析 + 配置校验 + 领域工具表。
// 全部纯逻辑/本地磁盘（会话落在用户目录），不发网络请求。
class TestAiChat : public QObject {
  Q_OBJECT
private slots:
  void initTestCase();
  void messageRoundTripKeepsRoleAndToolFrames();
  void unknownRoleDegradesToUserNotAssistant();
  void sessionRoundTripAndStoreLivesOutsideProject();
  // #588 B.15：会话 id 路径逃逸加固的回归网。
  void sessionIdRejectsPathTraversal();
  void streamParserReassemblesSplitChunksAndDone();
  void streamParserAccumulatesToolCallArguments();
  // #278：首帧 arguments:"" 是「分片未齐」不是「无参」——不得提前派发。
  void streamParserDefersEmptyArgumentsUntilFlush();
  void streamParserEmitsArglessCallAtFlush();
  void streamParserReportsMalformedEvent();
  void toolCallFromJsonRejectsMalformedArgumentsTypes();
  void configRejectsEmptyEndpointModelAndPlainHttp();
  void configBuildsCompletionsUrl();
  void domainToolsEnumerateWithValidSchemas();
  void pythonWindowToolsKeepSchemasAndEffects();
  void nativeCapabilityIntentsMatchSupportedExecutionPhases();
  void geostatPublishMayOmitParameters();
  void strippedToolPayloadIsNotDelivered();
  void toolDispatchIsHonestAboutWiring();

private:
  QString m_projectDir;
};

void TestAiChat::initTestCase() {
  QTemporaryDir dir;
  m_projectDir = dir.path();
}

void TestAiChat::messageRoundTripKeepsRoleAndToolFrames() {
  ChatMessage system;
  system.role = ChatRole::System;
  system.content = QStringLiteral("你是助手");
  QVERIFY(chatRoleFromKey(QStringLiteral("system"), nullptr));
  QCOMPARE(chatRoleKey(system.role), QStringLiteral("system"));

  ChatMessage assistant;
  assistant.role = ChatRole::Assistant;
  ChatToolCall call;
  call.id = QStringLiteral("call_1");
  call.name = QStringLiteral("paleo.tile_classification");
  call.argumentsJson = QStringLiteral("{\"model\":\"seg3\",\"grid_columns\":8}");
  assistant.toolCalls.append(call);

  const QJsonObject json = assistant.toJson();
  const ChatMessage back = ChatMessage::fromJson(json);
  QCOMPARE(back.role, ChatRole::Assistant);
  QCOMPARE(back.toolCalls.size(), 1);
  QCOMPARE(back.toolCalls.first(), call);
  QVERIFY(back.toolCalls.first().hasValidArguments());

  ChatMessage reply; // role=tool 回指调用
  reply.role = ChatRole::Tool;
  reply.toolCallId = call.id;
  reply.content = QStringLiteral("{\"cells\":[0,1]}");
  const ChatMessage replyBack = ChatMessage::fromJson(reply.toJson());
  QCOMPARE(replyBack.toolCallId, call.id);
  QCOMPARE(replyBack.role, ChatRole::Tool);

  // 请求体形态：timestamp 是本机元数据，协议里没有——混进去会被严格服务端拒收。
  ChatMessage user;
  user.role = ChatRole::User;
  user.content = QStringLiteral("hi");
  user.timestamp = QDateTime::currentDateTime();
  QVERIFY(user.toJson().contains(QStringLiteral("timestamp")));
  QVERIFY(!user.toProtocolJson().contains(QStringLiteral("timestamp")));
  QCOMPARE(user.toProtocolJson().value(QStringLiteral("role")).toString(),
           QStringLiteral("user"));
  QCOMPARE(user.toProtocolJson().value(QStringLiteral("content")).toString(),
           QStringLiteral("hi"));
}

void TestAiChat::unknownRoleDegradesToUserNotAssistant() {
  ChatRole role = ChatRole::Assistant;
  QVERIFY(!chatRoleFromKey(QStringLiteral("model"), &role));
  QCOMPARE(role, ChatRole::Assistant); // 不改写输出参数
  QJsonObject object;
  object.insert(QStringLiteral("role"), QStringLiteral("model"));
  const ChatMessage message = ChatMessage::fromJson(object);
  QCOMPARE(message.role, ChatRole::User); // 未知角色降级为用户，不冒充助手
}

void TestAiChat::sessionRoundTripAndStoreLivesOutsideProject() {
  // 硬纪律：会话文件不得落在工程目录里（对话不是解释成果）。
  const QString dir = ChatSessionStore::directory();
  QVERIFY2(!dir.isEmpty(), "会话目录必须可解析");
  QVERIFY2(!dir.startsWith(m_projectDir),
           qPrintable(QStringLiteral("会话目录落在工程里：%1").arg(dir)));

  ChatSession session;
  session.id = QStringLiteral("tst-aichat-session");
  session.model = QStringLiteral("test-model");
  ChatMessage user;
  user.role = ChatRole::User;
  user.content = QStringLiteral("这口井的层位怎么定？");
  session.messages.append(user);
  QString error;
  QVERIFY2(ChatSessionStore::save(session, &error), qPrintable(error));

  ChatSession loaded;
  QVERIFY2(ChatSessionStore::load(session.id, &loaded, &error),
           qPrintable(error));
  QCOMPARE(loaded.id, session.id);
  QCOMPARE(loaded.model, session.model);
  QCOMPARE(loaded.messages.size(), 1);
  QCOMPARE(loaded.messages.first().content, user.content);
  QCOMPARE(loaded.displayTitle(), user.content);
  QVERIFY(ChatSessionStore::listIds().contains(session.id));
  QVERIFY2(ChatSessionStore::remove(session.id, &error), qPrintable(error));
  QVERIFY(!ChatSessionStore::listIds().contains(session.id));

  // 空 id 必须被拒（不写无名文件）。
  ChatSession anonymous;
  QVERIFY(!ChatSessionStore::save(anonymous, &error));
  QVERIFY(!error.isEmpty());
}

// #588 B.15：会话 id 直接进文件名——pathFor 必须校验单段安全名，否则
// load/remove/save 会顺着拼接路径逃出 sessions 目录（remove 会删掉指向的
// 任意文件）。现网调用方传入的 id 均来自 listIds() 的文件名（暂不可达），
// 这里是加固缺口的回归网。
void TestAiChat::sessionIdRejectsPathTraversal() {
  const QString root = ChatSessionStore::directory();
  QVERIFY(!root.isEmpty());

  // 合法 id：路径仍解析在 sessions 目录内。
  QVERIFY(!ChatSessionStore::pathFor(QStringLiteral("abc-123")).isEmpty());
  QVERIFY(ChatSessionStore::isSafeSessionId(QStringLiteral("abc-123")));

  // 逃逸形状一律拒绝：空、.、..、反斜杠（Windows 分隔符）、冒号（驱动器）、
  // NUL、带目录段的绝对/相对路径。
  const QStringList hostile = {
    QString(), QStringLiteral("."), QStringLiteral(".."),
    QStringLiteral("../paleo"),
    QStringLiteral("../../etc/passwd"),
    QStringLiteral("/etc/passwd"),
    QStringLiteral("sessions/../../evil"),
    QStringLiteral("..\\..\\evil"),
    QStringLiteral("C:\\evil"),
    QStringLiteral("a\0b"),
  };
  for (const QString &id : hostile) {
    QVERIFY2(!ChatSessionStore::isSafeSessionId(id),
             qPrintable(QStringLiteral("必须拒绝的会话 id：%1").arg(id)));
    QVERIFY2(ChatSessionStore::pathFor(id).isEmpty(),
             qPrintable(QStringLiteral("pathFor 不得为非法 id 产出路径：%1").arg(id)));
    ChatSession session;
    session.id = id;
    QString error;
    QVERIFY2(!ChatSessionStore::save(session, &error),
             qPrintable(QStringLiteral("save 必须拒绝非法 id：%1").arg(id)));
    QVERIFY(!error.isEmpty());
    QVERIFY2(!ChatSessionStore::load(id, nullptr, &error),
             qPrintable(QStringLiteral("load 必须拒绝非法 id：%1").arg(id)));
    QVERIFY2(!ChatSessionStore::remove(id, &error),
             qPrintable(QStringLiteral("remove 必须拒绝非法 id：%1").arg(id)));
  }

  // remove 对非法 id 不得真删文件：在 sessions 目录旁放一个哨兵文件，用
  // 逃逸 id 指向它，删调用必须失败且哨兵仍在。
  const QString sentinel = root + QStringLiteral("/../sentinel-do-not-delete.txt");
  {
    QFile out(sentinel);
    QVERIFY(out.open(QIODevice::WriteOnly));
    out.write("keep");
    out.close();
  }
  QString error;
  QVERIFY(!ChatSessionStore::remove(QStringLiteral("../sentinel-do-not-delete"), &error));
  QVERIFY(QFileInfo::exists(sentinel));
  QVERIFY(QFile::remove(sentinel));
}

void TestAiChat::streamParserReassemblesSplitChunksAndDone() {
  LlmStreamParser parser;
  const QByteArray event =
    "data: {\"choices\":[{\"delta\":{\"content\":\"地\"}}]}\n\n"
    "data: {\"choices\":[{\"delta\":{\"content\":\"层\"}}]}\n\n";
  // 逐字节喂：SSE 边界可能在任意位置被 TCP 切开。
  QStringList deltas;
  bool done = false;
  QString error;
  QString text;
  for (char byte : event) {
    parser.feed(QByteArray(1, byte), &deltas, &done, &error);
    // feed() 每次只给「本块新完成的事件」，跨调用要自己拼接。
    for (const QString &part : deltas)
      text += part;
  }
  QVERIFY2(error.isEmpty(), qPrintable(error));
  QVERIFY(!done);
  QCOMPARE(text, QStringLiteral("地层")); // 拼接语义：增量之和 = 完整文本

  parser.feed(QByteArrayLiteral("data: [DONE]\n\n"), &deltas, &done, &error);
  QVERIFY(done);
  QVERIFY(deltas.isEmpty());
}

void TestAiChat::streamParserAccumulatesToolCallArguments() {
  LlmStreamParser parser;
  QStringList deltas;
  bool done = false;
  QString error;
  // 首段带 id/name，后段只补 arguments（真实服务就是这个下发形状）。
  parser.feed(QByteArrayLiteral(
                "data: {\"choices\":[{\"delta\":{\"tool_calls\":["
                "{\"index\":0,\"id\":\"c1\",\"type\":\"function\",\"function\":"
                "{\"name\":\"paleo.tile_classification\",\"arguments\":\"{\\\"model\\\"\"}}]}}]}\n\n"),
              &deltas, &done, &error);
  QVERIFY2(error.isEmpty(), qPrintable(error));
  QVERIFY(parser.takeCompleteCalls().isEmpty()); // 半截 JSON 不算完成
  parser.feed(QByteArrayLiteral(
                "data: {\"choices\":[{\"delta\":{\"tool_calls\":["
                "{\"index\":0,\"function\":{\"arguments\":\":\\\"seg3\\\"}\"}}]}}]}\n\n"),
              &deltas, &done, &error);
  const QVector<ChatToolCall> calls = parser.takeCompleteCalls();
  QCOMPARE(calls.size(), 1);
  QCOMPARE(calls.first().name, QStringLiteral("paleo.tile_classification"));
  QCOMPARE(calls.first().id, QStringLiteral("c1"));
  QCOMPARE(calls.first().argumentsJson, QStringLiteral("{\"model\":\"seg3\"}"));
  QVERIFY(calls.first().hasValidArguments());
  // 取过即不再取（防重复 emit）。
  QVERIFY(parser.takeCompleteCalls().isEmpty());
  QVERIFY(parser.flush().isEmpty());
}

// #278 复现（ABA-01）：真实服务流式 tool_calls 首帧固定是
// {id,name,arguments:""}，实参后续分片补齐。旧实现把空串当「无参调用」
// 立即派发并擦除草稿，后续分片落进无 name 新草稿被静默丢弃——整个工具
// 以空实参执行。断言：首帧不产出，分片拼齐后恰产出一次且实参完整。
void TestAiChat::streamParserDefersEmptyArgumentsUntilFlush() {
  LlmStreamParser parser;
  QStringList deltas;
  bool done = false;
  QString error;
  parser.feed(QByteArrayLiteral(
                "data: {\"choices\":[{\"delta\":{\"tool_calls\":["
                "{\"index\":0,\"id\":\"c1\",\"type\":\"function\",\"function\":"
                "{\"name\":\"paleo.tile_classification\",\"arguments\":\"\"}}]}}]}\n\n"),
              &deltas, &done, &error);
  QVERIFY2(error.isEmpty(), qPrintable(error));
  // 空实参 = 分片未齐，绝不能当无参调用派发（#278 根因断言）。
  QVERIFY(parser.takeCompleteCalls().isEmpty());

  parser.feed(QByteArrayLiteral(
                "data: {\"choices\":[{\"delta\":{\"tool_calls\":["
                "{\"index\":0,\"function\":{\"arguments\":\"{\\\"model\\\"\"}}]}}]}\n\n"),
              &deltas, &done, &error);
  QVERIFY(parser.takeCompleteCalls().isEmpty()); // 仍没拼完
  parser.feed(QByteArrayLiteral(
                "data: {\"choices\":[{\"delta\":{\"tool_calls\":["
                "{\"index\":0,\"function\":{\"arguments\":\":\\\"seg3\\\"}\"}}]}}]}\n\n"),
              &deltas, &done, &error);
  const QVector<ChatToolCall> calls = parser.takeCompleteCalls();
  QCOMPARE(calls.size(), 1); // 全过程只产出这一个调用
  QCOMPARE(calls.first().id, QStringLiteral("c1"));
  QCOMPARE(calls.first().argumentsJson, QStringLiteral("{\"model\":\"seg3\"}"));
  parser.feed(QByteArrayLiteral("data: [DONE]\n\n"), &deltas, &done, &error);
  QVERIFY(done);
  QVERIFY(parser.flush().isEmpty()); // 不得再冒出第二个（空实参）调用
}

// 真无参工具（arguments 全程缺席/空串）：流中途不产出，flush() 兜底一次。
void TestAiChat::streamParserEmitsArglessCallAtFlush() {
  LlmStreamParser parser;
  QStringList deltas;
  bool done = false;
  QString error;
  parser.feed(QByteArrayLiteral(
                "data: {\"choices\":[{\"delta\":{\"tool_calls\":["
                "{\"index\":0,\"id\":\"c2\",\"type\":\"function\",\"function\":"
                "{\"name\":\"paleo.horizon_tracking_suggestion\",\"arguments\":\"\"}}]}}]}\n\n"),
              &deltas, &done, &error);
  QVERIFY2(error.isEmpty(), qPrintable(error));
  QVERIFY(parser.takeCompleteCalls().isEmpty());
  parser.feed(QByteArrayLiteral("data: [DONE]\n\n"), &deltas, &done, &error);
  QVERIFY(done);
  const QVector<ChatToolCall> flushed = parser.flush();
  QCOMPARE(flushed.size(), 1); // 无参调用不丢：流结束兜底产出
  QCOMPARE(flushed.first().id, QStringLiteral("c2"));
  QCOMPARE(flushed.first().name,
           QStringLiteral("paleo.horizon_tracking_suggestion"));
  QVERIFY(flushed.first().hasValidArguments()); // 空实参合法（无参）
}

void TestAiChat::streamParserReportsMalformedEvent() {
  LlmStreamParser parser;
  QStringList deltas;
  bool done = false;
  QString error;
  parser.feed(QByteArrayLiteral("data: {not json}\n\n"), &deltas, &done,
              &error);
  QVERIFY2(!error.isEmpty(), "非法事件必须如实报错");
  QVERIFY(deltas.isEmpty());
}

// F9-7：fromJson 只接受 string/object（省略 = 无参）；null/数字/数组/bool
// 必须标记畸形，不得改写成 "{}" 伪装成合法无参调用。
void TestAiChat::toolCallFromJsonRejectsMalformedArgumentsTypes() {
  auto make = [](const QJsonValue &arguments) {
    QJsonObject function{
        {QStringLiteral("name"), QStringLiteral("paleo.clear_well_selection")}};
    if (!arguments.isUndefined())
      function.insert(QStringLiteral("arguments"), arguments);
    const QJsonObject raw{
        {QStringLiteral("id"), QStringLiteral("c1")},
        {QStringLiteral("type"), QStringLiteral("function")},
        {QStringLiteral("function"), function}};
    return ChatToolCall::fromJson(raw);
  };
  for (const QJsonValue &bad : {QJsonValue(QJsonValue::Null), QJsonValue(7.0),
                                QJsonValue(QJsonArray{1, 2}), QJsonValue(true)}) {
    const ChatToolCall call = make(bad);
    QVERIFY2(call.argumentsMalformed, "非 string/object 必须标记畸形");
    QVERIFY(!call.hasValidArguments());
    QVERIFY(call.argumentsJson != QStringLiteral("{}"));
  }
  const ChatToolCall fromString = make(QStringLiteral("{\"a\":1}"));
  QVERIFY(!fromString.argumentsMalformed);
  QVERIFY(fromString.hasValidArguments());
  QCOMPARE(fromString.argumentsJson, QStringLiteral("{\"a\":1}"));
  const ChatToolCall fromObject =
      make(QJsonValue(QJsonObject{{QStringLiteral("a"), 1}}));
  QVERIFY(!fromObject.argumentsMalformed);
  QVERIFY(fromObject.hasValidArguments());
  QCOMPARE(fromObject.argumentsJson, QStringLiteral("{\"a\":1}"));
  const ChatToolCall omitted = make(QJsonValue(QJsonValue::Undefined));
  QVERIFY(!omitted.argumentsMalformed);
  QVERIFY(omitted.hasValidArguments());
  QVERIFY(omitted.argumentsJson.isEmpty());
}

void TestAiChat::configRejectsEmptyEndpointModelAndPlainHttp() {
  LlmConfig empty;
  QVERIFY(!empty.enabled());
  QVERIFY(empty.validate().contains(QStringLiteral("尚未配置")));

  LlmConfig config = LlmConfig::fromParts(
    QUrl(QStringLiteral("http://example.com/v1")),
    QStringLiteral("test-model"), QByteArrayLiteral("sk-test"));
  QVERIFY(!config.enabled());
  QVERIFY(config.validate().contains(QStringLiteral("https://"))); // http 非 loopback 须 https

  // loopback 明文放行（测试/本机假端点）；缺模型仍禁用。
  LlmConfig loopback = LlmConfig::fromParts(
    QUrl(QStringLiteral("http://127.0.0.1:8000/v1")), QString(),
    QByteArrayLiteral("sk-test"));
  QVERIFY(!loopback.enabled());
  QVERIFY(loopback.validate().contains(QStringLiteral("模型")));
  loopback.model = QStringLiteral("test-model");
  QVERIFY(loopback.enabled());
  loopback.apiKey.clear();
  QVERIFY(!loopback.enabled()); // 无密钥 = 禁用态（不冒充可用）
  QVERIFY(loopback.validate().contains(QStringLiteral("密钥")));
}

void TestAiChat::configBuildsCompletionsUrl() {
  LlmConfig config = LlmConfig::fromParts(
    QUrl(QStringLiteral("https://api.example.com/v1")),
    QStringLiteral("test-model"));
  QCOMPARE(config.completionsUrl().toString(),
           QStringLiteral("https://api.example.com/v1/chat/completions"));
  config.endpoint = QUrl(QStringLiteral("https://api.example.com/v1/"));
  QCOMPARE(config.completionsUrl().toString(),
           QStringLiteral("https://api.example.com/v1/chat/completions"));
}

void TestAiChat::domainToolsEnumerateWithValidSchemas() {
  const QVector<AiToolSpec> tools = builtinAiToolSpecs();
  QCOMPARE(tools.size(), 88); // I3(+5) + J2(+4) + I5(+1) + I4(+6) + I2(+1) + I1(+2) + J1(+2) + K2(+7) + K1(+3) + L1(+3) + L2(+7) + M3(+1) + M4(+2) + M5(+8) + M2(+8) + M1(+2)
  QStringList names;
  for (const AiToolSpec &spec : tools) {
    QVERIFY2(!spec.name.isEmpty(), "工具必须有稳定 key");
    QVERIFY2(!spec.description.isEmpty(), "工具必须有描述");
    QVERIFY2(!spec.title.isEmpty(), "工具必须有显示名");
    const auto inputSchema=spec.toJsonSchema();
    const auto properties=inputSchema.value("properties").toObject();
    const auto required=inputSchema.value("required").toArray();
    if(spec.name==QLatin1String("paleo.python_environment")||
       spec.name==QLatin1String("paleo.navigation_state")) {
      // 无参状态查询（I4 navigation_state 与 python_environment 同口径）。
      QVERIFY(properties.isEmpty());QVERIFY(required.isEmpty());
    } else {
      QVERIFY2(!properties.isEmpty(), "工具必须有真实输入 schema");
      // H4：operation_list 是不要求任何必填实参的有参工具（发现不以已知
      // operation_id 为起点）；I3 的 map_layers、I4 的 clear_well_selection
      // 同样无需必填实参；K2 的 well_view_list 是只读列举（分页参数可选）；
      // L2 的 seismic_view_list 同为只读列举；其余工具仍须至少一个必填项。
      QVERIFY2(!required.isEmpty() || spec.name==QLatin1String("paleo.operation_list") ||
               spec.name==QLatin1String("paleo.map_layers") ||
               spec.name==QLatin1String("paleo.clear_well_selection") ||
               spec.name==QLatin1String("paleo.well_view_list") ||
               spec.name==QLatin1String("paleo.seismic_view_list") ||
               spec.name==QLatin1String("paleo.seismic3d_view_list") ||
               spec.name==QLatin1String("paleo.section_view_list"),"工具必须有必填参数");
    }
    for(const auto &key:required)QVERIFY(properties.contains(key.toString()));
    QCOMPARE(inputSchema.value("additionalProperties"),QJsonValue(false));
    names.append(spec.name);
    // 入参 schema 与 function 描述都要是可解析的 JSON object。
    QVERIFY(spec.toJsonSchema().value(QStringLiteral("type")).toString() ==
            QStringLiteral("object"));
    QVERIFY(spec.toChatFunction().value(QStringLiteral("name")).toString() ==
            spec.name);
    QJsonParseError parseError;
    QJsonDocument::fromJson(spec.resultSchemaJson.toUtf8(), &parseError);
    QVERIFY2(parseError.error == QJsonParseError::NoError,
             qPrintable(parseError.errorString()));
    // 必填项缺失必须被拒，且拒绝理由带参数名。
    QJsonObject blank;
    QCOMPARE(spec.validateParameters(blank).isEmpty(),required.isEmpty());
  }
  QStringList expected{
    "paleo.workflow_plan_preview",
    "paleo.tile_classification", "paleo.horizon_tracking_suggestion", "paleo.well_facies_prediction",
    "paleo.query_project", "paleo.asset_lineage", "paleo.depth_convert_batch",
    "paleo.seismic_attribute_group", "paleo.constraint_idw", "paleo.read_result",
    "paleo.tile_classification_v2", "paleo.operation_get", "paleo.operation_events",
    "paleo.operation_resume", "paleo.operation_cancel", "paleo.operation_results", "paleo.operation_read",
    "paleo.python_environment", "paleo.well_curve_quality", "paleo.attribute_correlation",
    "paleo.python_compute", "paleo.python_compute_table", "paleo.python_compute_trace", "paleo.python_table_outputs", "paleo.python_outputs",
    "paleo.operation_list", "paleo.capability_inspect",
    "paleo.map_layers", "paleo.map_layer_get", "paleo.map_layer_set_visibility",
    "paleo.map_layer_set_opacity", "paleo.map_layer_apply_style",
    // I4：语义导航原子（精确六名）。
    "paleo.navigation_state", "paleo.select_wells", "paleo.clear_well_selection",
    "paleo.map_locate", "paleo.open_well_view", "paleo.open_seismic_line",
    "paleo.map_observation_schema", "paleo.map_identify_features",
    "paleo.map_feature_get", "paleo.map_sample_raster",
    "paleo.unit_onnx_predict", // I2：地层单元 ONNX 原子
    "paleo.petrophysics_curve", "paleo.petrophysics_curve_read", // J1：原生测井岩石物理原子 + typed 读取
    // K2：原生单井曲线视图与显示原子（精确七名）。
    "paleo.well_view_list", "paleo.well_view_get", "paleo.open_curve_view",
    "paleo.well_view_set_tracks", "paleo.well_view_set_curve_display",
    "paleo.well_view_set_depth_view", "paleo.well_view_clear_overrides",
    "paleo.trace_inversion_inputs", "paleo.trace_relative_inversion", "paleo.trace_inversion_read", // K1：受管单道相对阻抗反演原子
    "paleo.synthetic_inputs", "paleo.synthetic_trace", "paleo.synthetic_trace_read", // L1：受管井曲线合成地震记录原子
    "paleo.curve_expression", "paleo.curve_expression_read", // M4：受管测井曲线受限表达式计算原子
    // L2：原生地震剖面导航与显示原子（精确七名）。
    "paleo.seismic_view_list", "paleo.seismic_view_get", "paleo.seismic_view_select_slice",
    "paleo.seismic_view_set_render", "paleo.seismic_view_set_gain", "paleo.seismic_view_set_viewport",
    "paleo.seismic_view_clear_overrides",
    // M5：已加载主三维场景显示与缓存检查原子（精确八名）。
    "paleo.seismic3d_view_list", "paleo.seismic3d_view_get", "paleo.seismic3d_view_inspect",
    "paleo.seismic3d_view_set_camera", "paleo.seismic3d_view_set_render",
    "paleo.seismic3d_view_set_transfer", "paleo.seismic3d_view_set_overlays",
    "paleo.seismic3d_view_clear_overrides",
    // M2：已加载连井图件显示与结构化检查原子（精确八名）。
    "paleo.section_view_list", "paleo.section_view_get", "paleo.section_view_inspect",
    "paleo.section_view_set_layout", "paleo.section_view_set_tracks", "paleo.section_view_set_datum",
    "paleo.section_view_set_window", "paleo.section_view_clear_overrides",
    "paleo.well_cluster", "paleo.well_cluster_read", // M1：受管多曲线原生聚类模型原子（精确两名）
    // I1：地统计原子工具。
    "paleo.geostat_kriging", "paleo.geostat_sgs",
    // M3：有预算按需声明选择工具。
    "paleo.select_tools"};
  names.sort();expected.sort();
  QCOMPARE(names,expected); // Also rejects duplicate or unintended registrations.
  ChatToolCall oversized;
  oversized.name = QStringLiteral("paleo.read_result");
  oversized.argumentsJson = QString(ChatToolCall::kMaxArgumentBytes + 1, QLatin1Char('x'));
  QVERIFY(!oversized.argumentsWithinBudget());
  const auto spec = aiToolSpec(QStringLiteral("paleo.query_project"));
  const auto nativeSchema = QJsonDocument::fromJson(spec.resultSchemaJson.toUtf8()).object();
  QCOMPARE(spec.modelResultSchema().value("properties").toObject().value("data").toObject(), nativeSchema);
  const auto facies=aiToolSpec(QStringLiteral("paleo.well_facies_prediction"));
  QCOMPARE(facies.toJsonSchema(),paleo::wellfacies::requestJsonSchema());
  QCOMPARE(facies.validateParameters({{"model","f1"},{"well_name","W-1"}}),QString("unknown_well_request_field"));
  QVERIFY(aiToolSpec(QStringLiteral("paleo.nonexistent")).name.isEmpty());

  // PW-060："integer" 参数不接受任意文本/小数/越界值。
  const AiToolSpec tile = aiToolSpec(QStringLiteral("paleo.tile_classification"));
  const auto withRows = [](const QJsonValue &rows) {
    QJsonObject a;
    a.insert(QStringLiteral("model"), QStringLiteral("m"));
    a.insert(QStringLiteral("grid_rows"), rows);
    a.insert(QStringLiteral("grid_columns"), 8);
    return a;
  };
  QVERIFY(tile.validateParameters(withRows(16)).isEmpty());
  QVERIFY(tile.validateParameters(withRows(QStringLiteral("16"))).isEmpty());
  QVERIFY(!tile.validateParameters(withRows(QStringLiteral("abc"))).isEmpty());
  QVERIFY(!tile.validateParameters(withRows(1.5)).isEmpty());
  QVERIFY(!tile.validateParameters(withRows(1e300)).isEmpty());
}

void TestAiChat::pythonWindowToolsKeepSchemasAndEffects() {
  QCOMPARE(aiToolSpec("paleo.python_compute_table").toJsonSchema(),
           paleo::python::numericTableToolRequestSchema());
  QCOMPARE(aiToolSpec("paleo.python_compute_trace").toJsonSchema(),
           paleo::python::seismicTraceToolRequestSchema());
  QCOMPARE(aiToolSpec("paleo.python_table_outputs").toJsonSchema(),
           paleo::python::tableOutputsToolRequestSchema());
  QCOMPARE(aiToolSpec("paleo.python_outputs").toJsonSchema(),
           paleo::python::generatedOutputsToolRequestSchema());
  const unsigned compute=paleo::host::Read|paleo::host::PrivateStage|paleo::host::LocalExecute;
  const unsigned publish=compute|paleo::host::CatalogPublish|paleo::host::Presentation;
  for(const QString &name:QStringList{"paleo.python_compute_table","paleo.python_compute_trace","paleo.python_table_outputs","paleo.python_outputs"}) {
    const auto spec=aiToolSpec(name);
    QCOMPARE(spec.effects,compute);
    QCOMPARE(spec.effectsForIntent("prepare"),compute);
    QCOMPARE(spec.effectsForIntent("compute-only"),compute);
    QCOMPARE(spec.effectsForIntent("publish"),publish);
    QCOMPARE(spec.effectsForIntent("unknown"),0u);
    QJsonObject arguments{{"client_request_id","inventory"},{"binding_mode","pinned-value"},
      {"publish_intent","publish"},{"inputs",QJsonObject{{"source_operation_id","computed"}}},
      {"parameters",QJsonObject{}}};
    QVERIFY2(spec.validateParameters(arguments).isEmpty(),qPrintable(name));
    QCOMPARE(spec.effectsForArguments(arguments),publish);
    arguments["parameters"]=QJsonObject{{"code","print('cannot replace frozen source')"}};
    QVERIFY(!spec.validateParameters(arguments).isEmpty());
  }
}

void TestAiChat::nativeCapabilityIntentsMatchSupportedExecutionPhases() {
  for(const auto &name:{QString("paleo.depth_convert_batch"),QString("paleo.seismic_attribute_group"),QString("paleo.constraint_idw")}) {
    const auto spec=aiToolSpec(name);QJsonArray expected{"compute-only","publish"};
    if(name=="paleo.constraint_idw")expected.prepend("prepare");
    QCOMPARE(spec.toJsonSchema().value("properties").toObject().value("publish_intent").toObject().value("enum").toArray(),expected);
    QJsonObject args{{"client_request_id","schema-phase"},{"binding_mode","pinned-value"},{"parameters",QJsonObject{}},{"inputs",QJsonObject{}}};
    for(const auto &phase:expected){args["publish_intent"]=phase;QVERIFY(spec.validateParameters(args).isEmpty());QCOMPARE(dispatchAiTool(name,args).status,AiToolDispatchStatus::Routed);}
    args["publish_intent"]="unknown";QVERIFY(!spec.validateParameters(args).isEmpty());
  }
}

void TestAiChat::geostatPublishMayOmitParameters() {
  for (const QString &name : {QStringLiteral("paleo.geostat_kriging"),
                              QStringLiteral("paleo.geostat_sgs")}) {
    const AiToolSpec spec = aiToolSpec(name);
    QJsonObject publish{{QStringLiteral("client_request_id"), QStringLiteral("pub-1")},
                        {QStringLiteral("binding_mode"), QStringLiteral("pinned-value")},
                        {QStringLiteral("publish_intent"), QStringLiteral("publish")},
                        {QStringLiteral("inputs"),
                         QJsonObject{{QStringLiteral("source_operation_id"), QStringLiteral("op-1")}}}};
    QVERIFY2(spec.validateParameters(publish).isEmpty(),
             qPrintable(name + ": " + spec.validateParameters(publish)));
    publish.insert(QStringLiteral("parameters"), QJsonObject{});
    QVERIFY2(spec.validateParameters(publish).isEmpty(), qPrintable(name));
    QJsonObject prepare = publish;
    prepare.insert(QStringLiteral("publish_intent"), QStringLiteral("prepare"));
    prepare.remove(QStringLiteral("parameters"));
    const QString missing = spec.validateParameters(prepare);
    QVERIFY2(missing.contains(QStringLiteral("parameters")), qPrintable(name + ": " + missing));
  }
}

void TestAiChat::strippedToolPayloadIsNotDelivered() {
  const QJsonObject small{{QStringLiteral("status"), QStringLiteral("succeeded")},
                          {QStringLiteral("data"), QJsonObject{{QStringLiteral("rows"), 1}}},
                          {QStringLiteral("transport"),
                           QJsonObject{{QStringLiteral("code"), QStringLiteral("ok")}}}};
  QVERIFY(paleo::chat::toolResultPayloadDelivered(small));
  const QJsonObject referenced{
      {QStringLiteral("status"), QStringLiteral("succeeded")},
      {QStringLiteral("resultRefs"),
       QJsonArray{QJsonObject{{QStringLiteral("kind"), QStringLiteral("chat-result-v1")},
                              {QStringLiteral("ref"), QStringLiteral("chat-result-v1:scope:id")}}}},
      {QStringLiteral("transport"),
       QJsonObject{{QStringLiteral("code"), QStringLiteral("result_referenced")}}}};
  QVERIFY(paleo::chat::toolResultPayloadDelivered(referenced));
  for (const char *code : {"result_too_large", "result_cache_full", "tool_reply_budget_changed",
                           "result_cache_disabled", "page_budget_exceeded"}) {
    const QJsonObject stripped{
        {QStringLiteral("status"), QStringLiteral("succeeded")},
        {QStringLiteral("code"), QStringLiteral("ok")},
        {QStringLiteral("transport"),
         QJsonObject{{QStringLiteral("status"), QStringLiteral("incomplete")},
                     {QStringLiteral("code"), QString::fromLatin1(code)}}}};
    QVERIFY2(!paleo::chat::toolResultPayloadDelivered(stripped), code);
  }
}

void TestAiChat::toolDispatchIsHonestAboutWiring() {
  // 未登记 → NotFound，且不给 target。
  const AiToolDispatch unknown =
    dispatchAiTool(QStringLiteral("paleo.nonexistent"), {});
  QCOMPARE(unknown.status, AiToolDispatchStatus::NotFound);
  QVERIFY(unknown.target.isEmpty());

  // 已登记、参数齐全 → 必须写出「入口在哪」；状态按构建如实（方向61 后
  // ORT 构建里 tile/层位 Routed 已接线，无 ORT 构建 Disabled——两种都诚实，
  // 冒充「已执行」或静默 NotFound 才不合格）。
  QJsonObject arguments;
  arguments.insert(QStringLiteral("model"), QStringLiteral("seg3"));
  arguments.insert(QStringLiteral("grid_columns"), 8);
  arguments.insert(QStringLiteral("grid_rows"), 8);
  const AiToolDispatch tiled =
    dispatchAiTool(QStringLiteral("paleo.tile_classification"), arguments);
#if PALEO_HAVE_ORT
  QCOMPARE(tiled.status, AiToolDispatchStatus::Routed);
  QVERIFY2(tiled.note.contains(QStringLiteral("已接线")),
           qPrintable(tiled.note));
#else
  QCOMPARE(tiled.status, AiToolDispatchStatus::Disabled);
  QVERIFY2(tiled.note.contains(QStringLiteral("ONNX")),
           qPrintable(tiled.note));
#endif
  QVERIFY2(!tiled.target.isEmpty(), "分发必须给出目标入口");
  QVERIFY2(!tiled.note.isEmpty(), "分发必须说清执行前提");

  // 参数不合法 → Disabled + 原因（不假装已受理）。
  QJsonObject bad;
  bad.insert(QStringLiteral("grid_columns"), QStringLiteral("八"));
  const AiToolDispatch rejected = dispatchAiTool(
    QStringLiteral("paleo.tile_classification"), bad);
  QCOMPARE(rejected.status, AiToolDispatchStatus::Disabled);
  QVERIFY(!rejected.note.isEmpty());
}

int main(int argc, char *argv[]) {
  QCoreApplication app(argc, argv);
  TestAiChat tc;
  return QTest::qExec(&tc, argc, argv);
}

#include "tst_aichat.moc"
