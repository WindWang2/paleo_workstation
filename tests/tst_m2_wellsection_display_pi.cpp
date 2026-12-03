// 层：测试壳
// tst_m2_wellsection_display_pi — M2 真实 Pi 进程连续链验收：随构建交付的锁定 Pi/Node
// 运行时（PALEO_TEST_PI_NATIVE_ROOT / SHA256）+ 回环受控模型端点，驱动生产工具表 /
// Controller / Runner / Host 到真实原生 WellSectionPanel。
//
// 五个用户轮（同一会话；生产 Controller 对每轮限 5 次工具往返）：
//   1. list → get → inspect(effective_tops) → 终答；
//   2. get → set_datum(flatten D61) → get → 终答；
//   3. get → set_tracks → set_layout → set_window → 终答；
//   4.（用户点击原生主题动作接管 theme 后）get → clear_overrides → get → 终答；
//   5.（用户关闭重开图件后）用旧 view_ref get → list → 终答。
#include "k2_well_display_hostfixture.h"
#include "m2_wellsection_display_fixture.h"

#include "app/agentwellsectiondisplaywiring.h"
#include "qgis/qgisruntime.h"
#include "services/piruntime.h"
#include "workflow/pichatbridge.h"

#include <QAction>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QVBoxLayout>
#include <cmath>
#include <memory>

using k2_fixture::HostFixture;
using namespace m2_fixture;
using namespace paleo;

namespace ws = paleo::agent::wellsectiondisplay;

namespace {

const QString kListTool = QString::fromLatin1(ws::kViewListTool);
const QString kGetTool = QString::fromLatin1(ws::kViewGetTool);
const QString kInspectTool = QString::fromLatin1(ws::kViewInspectTool);
const QString kSetLayoutTool = QString::fromLatin1(ws::kSetLayoutTool);
const QString kSetTracksTool = QString::fromLatin1(ws::kSetTracksTool);
const QString kSetDatumTool = QString::fromLatin1(ws::kSetDatumTool);
const QString kSetWindowTool = QString::fromLatin1(ws::kSetWindowTool);
const QString kClearTool = QString::fromLatin1(ws::kClearOverridesTool);

QString jstr(const QJsonObject &obj, const QString &key) {
  return obj.value(key).toString();
}

struct ToolCall {
  QString id, name, arguments;
};

struct Delivered {
  QString name;
  QJsonObject arguments;
  QJsonObject envelope;
  QJsonObject payload;
  bool ok() const { return payload.value(QStringLiteral("ok")).toBool(); }
  QString code() const {
    for (const QString &f : {QStringLiteral("code"), QStringLiteral("error")})
      if (payload.contains(f))
        return payload.value(f).toString();
    return {};
  }
  QJsonObject view() const { return payload.value(QStringLiteral("view")).toObject(); }
};

ToolCall call(const QString &id, const QString &name, const QJsonObject &arguments) {
  return {id, name, QString::fromUtf8(QJsonDocument(arguments).toJson(QJsonDocument::Compact))};
}

QJsonObject handles(const QJsonObject &payload, const QJsonObject &view,
                    QJsonObject fields = QJsonObject()) {
  fields.insert(QStringLiteral("view_ref"), view.value(QStringLiteral("view_ref")));
  fields.insert(QStringLiteral("content_ref"), view.value(QStringLiteral("content_ref")));
  fields.insert(QStringLiteral("state_token"), payload.value(QStringLiteral("state_token")));
  return fields;
}

class ScriptedModel : public QObject {
public:
  QTcpServer server;
  QVector<QJsonObject> bodies;
  std::function<QVector<ToolCall>(const QVector<Delivered> &results, QString *text)> script;

  bool open() {
    connect(&server, &QTcpServer::newConnection, this, [this] {
      while (QTcpSocket *socket = server.nextPendingConnection()) {
        auto bytes = std::make_shared<QByteArray>();
        auto served = std::make_shared<bool>(false);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, socket, [this, socket, bytes, served] {
          if (*served)
            return;
          bytes->append(socket->read(4 * 1024 * 1024));
          const auto header = bytes->indexOf("\r\n\r\n");
          if (header < 0)
            return;
          const auto length = QString::fromUtf8(bytes->left(header))
                                  .section("Content-Length:", 1, 1, QString::SectionCaseInsensitiveSeps)
                                  .section('\r', 0, 0)
                                  .trimmed()
                                  .toInt();
          if (length <= 0 || bytes->size() < header + 4 + length)
            return;
          *served = true;
          bodies.append(QJsonDocument::fromJson(bytes->mid(header + 4, length)).object());
          const QByteArray payload = reply(bodies.last());
          socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                        QByteArray::number(payload.size()) + "\r\nConnection: close\r\n\r\n" + payload);
          socket->disconnectFromHost();
        });
      }
    });
    return server.listen(QHostAddress::LocalHost, 0);
  }

  QUrl endpoint() const {
    return QUrl(QStringLiteral("http://127.0.0.1:%1/v1").arg(server.serverPort()));
  }

  static QVector<Delivered> turnResults(const QJsonObject &body) {
    const QJsonArray messages = body.value(QStringLiteral("messages")).toArray();
    int lastUser = -1;
    for (int i = 0; i < messages.size(); ++i)
      if (jstr(messages.at(i).toObject(), QStringLiteral("role")) == QLatin1String("user"))
        lastUser = i;
    QHash<QString, QJsonObject> calls;
    QVector<Delivered> results;
    for (int i = lastUser + 1; i < messages.size(); ++i) {
      const QJsonObject message = messages.at(i).toObject();
      const QString role = jstr(message, QStringLiteral("role"));
      if (role == QLatin1String("assistant")) {
        for (const QJsonValue value : message.value(QStringLiteral("tool_calls")).toArray()) {
          const QJsonObject entry = value.toObject();
          calls.insert(jstr(entry, QStringLiteral("id")), entry.value(QStringLiteral("function")).toObject());
        }
        continue;
      }
      if (role != QLatin1String("tool"))
        continue;
      const QJsonObject function = calls.value(jstr(message, QStringLiteral("tool_call_id")));
      const QJsonObject envelope =
          QJsonDocument::fromJson(message.value(QStringLiteral("content")).toString().toUtf8()).object();
      Delivered delivered;
      delivered.name = jstr(function, QStringLiteral("name"));
      delivered.arguments =
          QJsonDocument::fromJson(function.value(QStringLiteral("arguments")).toString().toUtf8()).object();
      delivered.envelope = envelope;
      delivered.payload = envelope.value(QStringLiteral("data")).isObject()
                              ? envelope.value(QStringLiteral("data")).toObject()
                              : envelope;
      results.append(delivered);
    }
    return results;
  }

  QByteArray reply(const QJsonObject &body) {
    QString text;
    const QVector<ToolCall> toolCalls = script ? script(turnResults(body), &text) : QVector<ToolCall>{};
    QJsonObject message{{QStringLiteral("role"), QStringLiteral("assistant")},
                        {QStringLiteral("content"), toolCalls.isEmpty() ? text : QString()}};
    if (!toolCalls.isEmpty()) {
      QJsonArray toolCallsJson;
      for (const ToolCall &item : toolCalls) {
        QJsonObject function;
        function.insert(QStringLiteral("name"), item.name);
        function.insert(QStringLiteral("arguments"), item.arguments);
        QJsonObject entry;
        entry.insert(QStringLiteral("id"), item.id);
        entry.insert(QStringLiteral("type"), QStringLiteral("function"));
        entry.insert(QStringLiteral("function"), function);
        toolCallsJson.append(entry);
      }
      message.insert(QStringLiteral("tool_calls"), toolCallsJson);
    }
    QJsonObject choice;
    choice.insert(QStringLiteral("message"), message);
    choice.insert(QStringLiteral("finish_reason"),
                  toolCalls.isEmpty() ? QStringLiteral("stop") : QStringLiteral("tool_calls"));
    QJsonObject replyBody;
    replyBody.insert(QStringLiteral("choices"), QJsonArray{choice});
    return QJsonDocument(replyBody).toJson(QJsonDocument::Compact);
  }
};

int countName(const QJsonArray &tools, const QString &name) {
  int count = 0;
  for (const QJsonValue value : tools)
    count += int(jstr(value.toObject().value(QStringLiteral("function")).toObject(),
                      QStringLiteral("name")) == name);
  return count;
}

struct Seen {
  QString viewRef, contentRef, frameRef;
  QString zoneTrackRef, grTrackRef, grCurveRef, d61DatumRef;
  QJsonObject cleared;
  QString problem;
};

} // namespace

class TestM2WellSectionDisplayPi : public QObject {
  Q_OBJECT

  static paleo::pi::RuntimeConfig runtime() {
    paleo::pi::RuntimeConfig config = paleo::pi::bundledRuntime();
    const QString root = qEnvironmentVariable("PALEO_TEST_PI_NATIVE_ROOT");
    const QString sha = qEnvironmentVariable("PALEO_TEST_PI_NATIVE_SHA256");
    if (!root.isEmpty() && !sha.isEmpty())
      config = paleo::pi::RuntimeConfig{true, root, sha};
    return config;
  }

  static LlmConfig config(const ScriptedModel &model) {
    LlmConfig out = LlmConfig::fromParts(model.endpoint(), QStringLiteral("controlled-fixture"),
                                         QByteArrayLiteral("cpp-fixture-only-key"), false);
    out.timeoutMs = 120000;
    return out;
  }

private slots:
  void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
  void realPiDrivesTheWellSectionDisplayAtomsEndToEnd();
};

void TestM2WellSectionDisplayPi::realPiDrivesTheWellSectionDisplayAtomsEndToEnd() {
  const paleo::pi::RuntimeConfig pi = runtime();
  if (pi.root.isEmpty() || !QFileInfo::exists(pi.root + QStringLiteral("/pi-manifest.json"))) {
    QFAIL(qPrintable(QStringLiteral("Pi runtime unavailable at '%1' (set PALEO_TEST_PI_NATIVE_ROOT/SHA256)")
                         .arg(pi.root)));
  }

  SettingsGuard sg;
  HostFixture fixture;
  QVERIFY2(fixture.open(false), qPrintable(fixture.error));

  // 真实主 WellSectionPanel（由顶层宿主窗口承载，供真实窗口上屏验证）
  auto hostWindow = std::make_unique<QWidget>();
  hostWindow->setWindowTitle(QStringLiteral("Well Section (M2 acceptance)"));
  auto *layout = new QVBoxLayout(hostWindow.get());
  layout->setContentsMargins(4, 4, 4, 4);
  WellSectionPanel panel(&fixture.selection, hostWindow.get());
  layout->addWidget(&panel);
  hostWindow->resize(1100, 720);
  hostWindow->show();
  QVERIFY(QTest::qWaitForWindowExposed(hostWindow.get()));
  panel.setSection(alignmentReadyWells());
  panel.fitToView();

  auto adapter = std::make_unique<::AgentWellSectionDisplayAdapter>(hostWindow.get(), &panel);
  ws::AgentWellSectionDisplay *orchestrator =
      installAgentWellSectionDisplayAccess(fixture.runner(), &fixture.chat, adapter.get());
  QVERIFY(orchestrator != nullptr);

  QSignalSpy dataSpy(&panel, &WellSectionPanel::dataRequested);
  const QString csvBefore = panel.topsCsv();
  const QImage imgBefore = panel.renderImage(1.0);

  const QString guiDir = qEnvironmentVariable("PALEO_M2_GUI_EVIDENCE_DIR");
  const bool captureGui = !guiDir.isEmpty();

  ScriptedModel model;
  QVERIFY(model.open());
  AiChatController &chat = fixture.chat;
  chat.setConfig(config(model));
  chat.setPiRuntime(pi);
  QSignalSpy results(&chat, &AiChatController::toolResultReady);
  QSignalSpy errors(&chat, &AiChatController::errorOccurred);
  QSignalSpy rounds(chat.piBridge(), &PiChatBridge::modelRequested);
  QSignalSpy requested(chat.piBridge(), &PiChatBridge::toolRequested);

  Seen seen;
  int turnIndex = 0;
  bool m2Declared = false;
  QVector<int> m2DeclarationExpectation;
  const auto fail = [&seen](QString *text, const QString &reason) {
    seen.problem = reason;
    *text = QStringLiteral("problem: ") + reason;
    return QVector<ToolCall>{};
  };
  const auto selectM2 = [&] {
    QJsonArray tools;
    for (const QString &name : {kListTool, kGetTool, kInspectTool, kSetLayoutTool,
                                kSetTracksTool, kSetDatumTool, kSetWindowTool, kClearTool})
      tools.append(name);
    return call(QStringLiteral("select"), QStringLiteral("paleo.select_tools"),
                {{QStringLiteral("mode"), QStringLiteral("add")},
                 {QStringLiteral("tools"), tools}});
  };

  model.script = [&](const QVector<Delivered> &turn, QString *text) -> QVector<ToolCall> {
    if (turn.isEmpty())
      m2Declared = false;
    for (const Delivered &d : turn)
      if (d.name == QLatin1String("paleo.select_tools"))
        m2Declared = true;
    m2DeclarationExpectation.append(m2Declared ? 1 : 0);

    if (turn.isEmpty())
      return {selectM2()};
    if (turn.size() == 1 && turn.last().name == QLatin1String("paleo.select_tools")) {
      if (!turn.last().ok())
        return fail(text, turn.last().code());
      switch (turnIndex) {
      case 0:
        return {call(QStringLiteral("l1"), kListTool, {})};
      default:
        return {call(QStringLiteral("g%1").arg(turnIndex), kGetTool,
                     {{QStringLiteral("view_ref"), seen.viewRef}})};
      }
    }
    QVector<Delivered> toolTurn;
    for (const Delivered &d : turn)
      if (d.name != QLatin1String("paleo.select_tools"))
        toolTurn.append(d);
    const Delivered &only = toolTurn.last();
    const bool expectedStale = turnIndex == 4 && toolTurn.size() == 1 && only.name == kGetTool &&
                               only.code() == QLatin1String("invalid_view_ref");
    if (!only.ok() && !expectedStale)
      return fail(text, only.name + QStringLiteral(": ") + only.code());

    switch (turnIndex) {
    case 0:
      // 轮 1：list → get → inspect(effective_tops) → 终答（3 次调用）。
      if (toolTurn.size() == 1) {
        const QJsonArray views = only.payload.value(QStringLiteral("views")).toArray();
        if (views.size() != 1)
          return fail(text, QStringLiteral("expected 1 view, got ") + QString::number(views.size()));
        seen.viewRef = jstr(views.first().toObject(), QStringLiteral("view_ref"));
        return {call(QStringLiteral("g0"), kGetTool, {{QStringLiteral("view_ref"), seen.viewRef}})};
      }
      if (toolTurn.size() == 2) {
        const QJsonObject view = only.view();
        seen.contentRef = jstr(view, QStringLiteral("content_ref"));
        seen.frameRef = jstr(view, QStringLiteral("frame_ref"));
        const QJsonArray tracks =
            view.value(QStringLiteral("tracks_page")).toObject().value(QStringLiteral("items")).toArray();
        if (tracks.size() >= 2) {
          seen.zoneTrackRef = jstr(tracks.at(0).toObject(), QStringLiteral("track_ref"));
          seen.grTrackRef = jstr(tracks.at(1).toObject(), QStringLiteral("track_ref"));
          seen.grCurveRef =
              jstr(tracks.at(1).toObject().value(QStringLiteral("curves")).toArray().first().toObject(),
                   QStringLiteral("curve_ref"));
        }
        for (const QJsonValue &dc :
             view.value(QStringLiteral("datum_candidates_page")).toObject().value(QStringLiteral("items")).toArray()) {
          if (jstr(dc.toObject(), QStringLiteral("name")) == QLatin1String("D61"))
            seen.d61DatumRef = jstr(dc.toObject(), QStringLiteral("datum_ref"));
        }
        if (seen.d61DatumRef.isEmpty() || seen.grCurveRef.isEmpty())
          return fail(text, QStringLiteral("missing handles from get"));
        return {call(QStringLiteral("i0"), kInspectTool,
                     handles(only.payload, view,
                             {{QStringLiteral("kind"), QStringLiteral("effective_tops")},
                              {QStringLiteral("include_loaded_tops"), true}}))};
      }
      *text = QStringLiteral("inspected=%1").arg(only.payload.value(QStringLiteral("items")).toArray().size());
      return {};

    case 1:
      // 轮 2：get → set_datum(flatten D61) → get → 终答。
      if (toolTurn.size() == 1) {
        return {call(QStringLiteral("d1"), kSetDatumTool,
                     handles(only.payload, only.view(),
                             {{QStringLiteral("mode"), QStringLiteral("flatten")},
                              {QStringLiteral("datum_ref"), seen.d61DatumRef}}))};
      }
      if (toolTurn.size() == 2) {
        seen.frameRef = jstr(only.payload, QStringLiteral("frame_ref"));
        return {call(QStringLiteral("g1b"), kGetTool, {{QStringLiteral("view_ref"), seen.viewRef}})};
      }
      *text = QStringLiteral("datum=%1 top=%2")
                  .arg(jstr(only.view().value(QStringLiteral("display")).toObject()
                                .value(QStringLiteral("datum")).toObject(),
                            QStringLiteral("mode")),
                       jstr(only.view().value(QStringLiteral("display")).toObject()
                                .value(QStringLiteral("datum")).toObject(),
                            QStringLiteral("flatten_top")));
      return {};

    case 2:
      // 轮 3：get → set_tracks → set_layout → set_window → 终答。
      if (toolTurn.size() == 1) {
        return {call(QStringLiteral("t1"), kSetTracksTool,
                     handles(only.payload, only.view(),
                             {{QStringLiteral("tracks"),
                               QJsonArray{QJsonObject{{QStringLiteral("track_ref"), seen.zoneTrackRef},
                                                      {QStringLiteral("visible"), false}},
                                          QJsonObject{{QStringLiteral("track_ref"), seen.grTrackRef},
                                                      {QStringLiteral("width_px"), 120},
                                                      {QStringLiteral("curves"),
                                                       QJsonArray{QJsonObject{
                                                           {QStringLiteral("curve_ref"), seen.grCurveRef},
                                                           {QStringLiteral("color"), QStringLiteral("#B33A3A")}}}}}}}}))};
      }
      if (toolTurn.size() == 2) {
        return {call(QStringLiteral("la1"), kSetLayoutTool,
                     {{QStringLiteral("view_ref"), seen.viewRef},
                      {QStringLiteral("content_ref"), seen.contentRef},
                      {QStringLiteral("state_token"), only.payload.value(QStringLiteral("state_token"))},
                      {QStringLiteral("theme_id"), QStringLiteral("colored")},
                      {QStringLiteral("spacing_mode"), QStringLiteral("proportional")}})};
      }
      if (toolTurn.size() == 3) {
        return {call(QStringLiteral("w1"), kSetWindowTool,
                     {{QStringLiteral("view_ref"), seen.viewRef},
                      {QStringLiteral("content_ref"), seen.contentRef},
                      {QStringLiteral("state_token"), only.payload.value(QStringLiteral("state_token"))},
                      {QStringLiteral("mode"), QStringLiteral("window")},
                      {QStringLiteral("frame_ref"), seen.frameRef},
                      {QStringLiteral("display_top"), -120.0},
                      {QStringLiteral("display_bottom"), 220.0}})};
      }
      *text = QStringLiteral("window_ok=%1")
                  .arg(only.payload.value(QStringLiteral("actual")).toObject()
                           .value(QStringLiteral("visible_well_refs")).toArray().size());
      return {};

    case 3:
      // 轮 4（用户点原生主题菜单接管后）：get → clear_overrides → get → 终答。
      if (toolTurn.size() == 1)
        return {call(QStringLiteral("c1"), kClearTool, handles(only.payload, only.view()))};
      if (toolTurn.size() == 2) {
        seen.cleared = only.payload;
        return {call(QStringLiteral("g3b"), kGetTool, {{QStringLiteral("view_ref"), seen.viewRef}})};
      }
      *text = QStringLiteral("theme=%1 datum=%2")
                  .arg(jstr(only.view().value(QStringLiteral("display")).toObject(), QStringLiteral("theme_id")),
                       jstr(only.view().value(QStringLiteral("display")).toObject()
                                .value(QStringLiteral("datum")).toObject(),
                            QStringLiteral("mode")));
      return {};

    default:
      // 轮 5（关闭重开后用旧句柄）：get → list → 终答。
      if (toolTurn.size() == 1)
        return {call(QStringLiteral("l2"), kListTool, {})};
      *text = QStringLiteral("stale=%1 listed=%2")
                  .arg(toolTurn.first().code())
                  .arg(only.payload.value(QStringLiteral("views")).toArray().size());
      return {};
    }
  };

  const auto runTurn = [&](const QString &prompt) {
    chat.sendUserText(prompt);
    QTRY_VERIFY_WITH_TIMEOUT(!chat.streaming(), 300000);
    QVERIFY2(errors.isEmpty(), errors.isEmpty() ? "" : qPrintable(errors.first().first().toString()));
    if (captureGui) {
      QDir().mkpath(guiDir);
      hostWindow->grab().save(QStringLiteral("%1/m2-turn-%2.png").arg(guiDir).arg(turnIndex));
    }
    ++turnIndex;
  };
  const auto finalText = [&chat] { return chat.messages().last().content; };

  if (captureGui) {
    QDir().mkpath(guiDir);
    hostWindow->grab().save(QStringLiteral("%1/m2-initial.png").arg(guiDir));
  }

  // ---- 轮 1：发现与检查
  int expectedTops = 0;
  for (const auto &w : panel.renderState().wells)
    expectedTops += w.tops.size();
  QVERIFY(expectedTops > 0);
  runTurn(QStringLiteral("inspect the well section view and loaded tops"));
  QVERIFY2(seen.problem.isEmpty(), qPrintable(finalText()));
  QVERIFY(!seen.viewRef.isEmpty());
  QVERIFY2(finalText().contains(QStringLiteral("inspected=%1").arg(expectedTops)),
           qPrintable(finalText()));

  // ---- 轮 2：按 D61 拉平并校验不变量
  runTurn(QStringLiteral("flatten on horizon D61"));
  QVERIFY2(seen.problem.isEmpty(), qPrintable(finalText()));
  QCOMPARE(panel.datum().mode, wellsection::DatumMode::Flatten);
  const double y1 = panel.topLineY(QStringLiteral("EW1"), QStringLiteral("D61"));
  const double y2 = panel.topLineY(QStringLiteral("EW2"), QStringLiteral("D61"));
  const double y3 = panel.topLineY(QStringLiteral("EW3"), QStringLiteral("D61"));
  QVERIFY(std::abs(y1 - y2) <= 0.5 && std::abs(y2 - y3) <= 0.5);
  const QStringList rowsBefore = csvBefore.split(QLatin1Char('\n'));
  const QStringList rowsAfter = panel.topsCsv().split(QLatin1Char('\n'));
  QCOMPARE(rowsAfter.size(), rowsBefore.size());
  for (int i = 1; i < rowsBefore.size(); ++i)
    QCOMPARE(rowsAfter.at(i), rowsBefore.at(i));

  // ---- 轮 3：轨道投影 + 主题/比例间距 + 语义视窗
  runTurn(QStringLiteral("hide zone track, widen GR, switch colored proportional spacing, and zoom to [-120, 220]"));
  QVERIFY2(seen.problem.isEmpty(), qPrintable(finalText()));
  QVERIFY(dataSpy.isEmpty());
  QCOMPARE(panel.themeId(), QStringLiteral("colored"));
  QCOMPARE(panel.spacingMode(), wellsection::SpacingMode::Proportional);
  QCOMPARE(panel.persistentSpacingMode(), wellsection::SpacingMode::Equal);
  QVERIFY(panel.renderImage(1.0) != imgBefore);

  // ---- 轮 4：用户点击主题菜单接管 theme，再清除其余助手覆盖
  auto *printAct = panel.findChild<QAction *>(QStringLiteral("wellSectionTheme_print"));
  QVERIFY(printAct);
  printAct->trigger();
  runTurn(QStringLiteral("the user picked print theme; clear the remaining temporary overrides"));
  QVERIFY2(seen.problem.isEmpty(), qPrintable(finalText()));
  QCOMPARE(seen.cleared.value(QStringLiteral("status")).toString(), QStringLiteral("cleared"));
  QCOMPARE(seen.cleared.value(QStringLiteral("taken_over")).toArray(),
           (QJsonArray{QStringLiteral("theme")}));
  QCOMPARE(panel.themeId(), QStringLiteral("print"));
  QCOMPARE(panel.datum().mode, wellsection::DatumMode::Depth);
  QCOMPARE(panel.spacingMode(), wellsection::SpacingMode::Equal);

  // ---- 轮 5：关闭并重开宿主窗口，用旧 view_ref 如实失败、list 不重开
  const QString staleRef = seen.viewRef;
  hostWindow->close();
  QVERIFY(!panel.isVisible());
  hostWindow->show();
  QVERIFY(QTest::qWaitForWindowExposed(hostWindow.get()));
  runTurn(QStringLiteral("read that section view again"));
  QVERIFY2(seen.problem.isEmpty(), qPrintable(finalText()));
  QVERIFY2(finalText().contains(QStringLiteral("stale=invalid_view_ref")), qPrintable(finalText()));
  QVERIFY2(finalText().contains(QStringLiteral("listed=1")), qPrintable(finalText()));
  const Outcome freshList = runDisplay(*orchestrator, kListTool, {});
  QVERIFY(freshList.ok());
  QVERIFY(jstr(freshList.payload().value(QStringLiteral("views")).toArray().first().toObject(),
               QStringLiteral("view_ref")) != staleRef);

  // ---- 线上契约核验：8 个工具均恰一次进入模型工具表，H1 字节预算充裕
  QVERIFY(!model.bodies.isEmpty());
  QCOMPARE(model.bodies.size(), m2DeclarationExpectation.size());
  for (int bodyIndex = 0; bodyIndex < model.bodies.size(); ++bodyIndex) {
    const QJsonObject &body = model.bodies[bodyIndex];
    const QJsonArray tools = body.value(QStringLiteral("tools")).toArray();
    for (const QString &name : {kListTool, kGetTool, kInspectTool, kSetLayoutTool,
                                kSetTracksTool, kSetDatumTool, kSetWindowTool, kClearTool})
      QCOMPARE(countName(tools, name), m2DeclarationExpectation[bodyIndex]);
    const QByteArray declBytes = QJsonDocument(tools).toJson(QJsonDocument::Compact);
    QVERIFY(declBytes.size() <= 128 * 1024);
  }
  QCOMPARE(requested.size(), 3 + 3 + 4 + 3 + 2 + 5);
  QCOMPARE(results.size(), requested.size());
  Q_UNUSED(rounds);
}

int main(int argc, char *argv[]) {
  if (!QgisRuntime::initialize()) {
    qFatal("QgisRuntime::initialize failed");
    return 1;
  }
  TestM2WellSectionDisplayPi test;
  const int rc = QTest::qExec(&test, argc, argv);
  QgisRuntime::shutdown();
  return rc;
}

#include "tst_m2_wellsection_display_pi.moc"
