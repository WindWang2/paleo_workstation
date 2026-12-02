// 层：测试壳
// tst_k2_well_display_pi — K2 真实 Pi 进程连续链验收：随构建交付的锁定 Pi/Node
// 运行时（可用 PALEO_TEST_PI_NATIVE_ROOT / PALEO_TEST_PI_NATIVE_SHA256 指向显式
// 验收运行时）+ 回环受控模型端点，驱动生产工具表/Controller/Runner/Host 到真实
// 原生井曲线视图（任务书 5.5、W12）。
//
// 脚本模型只按宿主回灌的工具结果决定下一步：井、资产、版本取自生产
// paleo.query_project 回包，view_ref/track_ref/curve_ref/state_token 取自 K2 工具
// 回包——没有任何测试注入的 id、引用或路径。四个用户轮（同一会话；生产 Controller
// 对每轮限 5 次工具往返，场景按真实用法拆分）：
//   1. 公开查询井 → 井关联明细 → open_curve_view → get → 终答；
//   2. get → 改轨道宽度 → 改曲线量程 → 改测深视窗 → get 回读 → 终答；
//   3.（用户在原生界面手改同一道宽度后）get → clear_overrides → get → 终答；
//   4.（用户关闭目标页后）用旧 view_ref get → list → 终答。
#include "k2_well_display_hostfixture.h"

#include "qgis/qgisruntime.h"
#include "services/piruntime.h"
#include "ui/wellcomposite/wellcompositestore.h"

using WellComposite::WellCompositeStore;
#include "workflow/pichatbridge.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QUuid>
#include <QVBoxLayout>

#include <cmath>
#include <memory>

using namespace k2_fixture;
using namespace paleo;

namespace {

const QString kQuery = QStringLiteral("paleo.query_project");
const QString kListTool = QString::fromLatin1(wd::kViewListTool);
const QString kGetTool = QString::fromLatin1(wd::kViewGetTool);
const QString kOpenTool = QString::fromLatin1(wd::kOpenCurveViewTool);
const QString kSetTracksTool = QString::fromLatin1(wd::kSetTracksTool);
const QString kSetCurveTool = QString::fromLatin1(wd::kSetCurveDisplayTool);
const QString kSetDepthTool = QString::fromLatin1(wd::kSetDepthViewTool);
const QString kClearTool = QString::fromLatin1(wd::kClearOverridesTool);

QString string(const QJsonObject &object, const QString &name) {
  return object.value(name).toString();
}

struct ToolCall
{
  QString id, name, arguments;
};

// 模型请求里一条已送达的工具结果，连同发起它的调用（按 tool_call_id 对账）。
struct Delivered
{
  QString name;
  QJsonObject arguments;
  QJsonObject envelope; // 线上的 paleo.tool-result.v1 envelope
  QJsonObject payload;  // 内联时为 data，否则为 envelope 本身
  bool ok() const { return payload.value(QStringLiteral("ok")).toBool(); }
  QString code() const {
    for (const QString &field : {QStringLiteral("code"), QStringLiteral("error")})
      if (payload.contains(field))
        return payload.value(field).toString();
    return {};
  }
};

ToolCall call(const QString &id, const QString &name, const QJsonObject &arguments) {
  return {id, name, QString::fromUtf8(QJsonDocument(arguments).toJson(QJsonDocument::Compact))};
}

// 回环受控模型端点：OpenAI 兼容的非流式 chat completions；每个请求体留存供断言。
class ScriptedModel : public QObject
{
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

  // 本轮（最后一条 user 之后）已送达的工具结果；调用按 tool_call_id 对账。
  static QVector<Delivered> turnResults(const QJsonObject &body) {
    const QJsonArray messages = body.value(QStringLiteral("messages")).toArray();
    int lastUser = -1;
    for (int i = 0; i < messages.size(); ++i)
      if (string(messages.at(i).toObject(), QStringLiteral("role")) == QLatin1String("user"))
        lastUser = i;
    QHash<QString, QJsonObject> calls;
    QVector<Delivered> results;
    for (int i = lastUser + 1; i < messages.size(); ++i) {
      const QJsonObject message = messages.at(i).toObject();
      const QString role = string(message, QStringLiteral("role"));
      if (role == QLatin1String("assistant")) {
        for (const QJsonValue value : message.value(QStringLiteral("tool_calls")).toArray()) {
          const QJsonObject entry = value.toObject();
          calls.insert(string(entry, QStringLiteral("id")), entry.value(QStringLiteral("function")).toObject());
        }
        continue;
      }
      if (role != QLatin1String("tool"))
        continue;
      const QJsonObject function = calls.value(string(message, QStringLiteral("tool_call_id")));
      const QJsonObject envelope =
          QJsonDocument::fromJson(message.value(QStringLiteral("content")).toString().toUtf8()).object();
      Delivered delivered;
      delivered.name = string(function, QStringLiteral("name"));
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
    count += int(string(value.toObject().value(QStringLiteral("function")).toObject(),
                        QStringLiteral("name")) == name);
  return count;
}

// 脚本模型从回包里取到的事实（测试随后逐项核对原生界面）。
struct Seen
{
  QString wellId, assetId, versionId, viewRef, trackRef, curveRef;
  QJsonObject opened, firstGet, lastGet, cleared;
  QString problem;
};

std::shared_ptr<WellComposite::CurveTrack> grTrack(WellComposite::WellCompositePanel *panel) {
  if (!panel)
    return nullptr;
  for (const auto &track : panel->canvas()->tracks())
    if (const auto curveTrack = std::dynamic_pointer_cast<WellComposite::CurveTrack>(track))
      if (!curveTrack->curves().isEmpty() && curveTrack->curves().first().name == QLatin1String("GR"))
        return curveTrack;
  return nullptr;
}

} // namespace

class TestK2WellDisplayPi : public QObject
{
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

  void realPiDrivesTheCurveViewAtomsEndToEnd();
};

void TestK2WellDisplayPi::realPiDrivesTheCurveViewAtomsEndToEnd()
{
  const paleo::pi::RuntimeConfig pi = runtime();
  if (pi.root.isEmpty() || !QFileInfo::exists(pi.root + QStringLiteral("/pi-manifest.json"))) {
    // 必需环境缺失是阻塞，不是通过：这里不用 QSKIP 把生产验收写成通过。
    QFAIL(qPrintable(QStringLiteral("Pi runtime unavailable at '%1' (set PALEO_TEST_PI_NATIVE_ROOT/SHA256)")
                         .arg(pi.root)));
  }
  // 真实窗口模式下的顶层窗口：先于夹具声明 ⇒ 晚于夹具析构（预览标签重挂进该窗口后
  // 仍由夹具先行销毁，避免父子关系带来的二次删除）。
  std::unique_ptr<QWidget> window;
  HostFixture fixture;
  QVERIFY2(fixture.open(false), qPrintable(fixture.error));
  QString sessionProject, sessionWell; // 面板装载后读出；页面关闭后不再触碰面板指针

  // 真实窗口模式（PALEO_K2_GUI_EVIDENCE_DIR 已设且平台非 offscreen）：原生预览标签放进
  // 顶层窗口并等到真正上屏（真实 windows 平台窗口，不用离屏渲染冒充）；其余流程与
  // 离屏车道逐字相同。
  const QString guiDir = qEnvironmentVariable("PALEO_K2_GUI_EVIDENCE_DIR");
  const bool realWindow =
      !guiDir.isEmpty() && qgetenv("QT_QPA_PLATFORM") != QByteArray("offscreen");
  if (realWindow) {
    QVERIFY(QDir().mkpath(guiDir));
    window = std::make_unique<QWidget>();
    auto *layout = new QVBoxLayout(window.get());
    layout->setContentsMargins(4, 4, 4, 4);
    fixture.stack->preview->setParent(window.get());
    layout->addWidget(fixture.stack->preview.get());
    window->resize(1280, 900);
    window->show();
    QVERIFY(QTest::qWaitForWindowExposed(window.get()));
  }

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
  const auto readbackWidth = [&fixture] {
    const std::shared_ptr<WellComposite::CurveTrack> track = grTrack(fixture.panel());
    return track ? track->width() : -1.0;
  };
  const auto readbackTop = [&fixture] {
    WellComposite::WellCompositePanel *panel = fixture.panel();
    return panel ? panel->canvas()->visibleTopDepth() : -1.0;
  };
  const auto readbackMaxScale = [&fixture] {
    const std::shared_ptr<WellComposite::CurveTrack> track = grTrack(fixture.panel());
    return track && !track->curves().isEmpty() ? double(track->curves().first().maxScale) : -1.0;
  };
  // 模型第一步看到的原生状态：清清除后应回到这里（由测试侧真实 getter 记录）。
  double baseVisibleTop = -1.0;
  double baseMaxScale = -1.0;
  const auto fail = [&seen](QString *text, const QString &why) {
    seen.problem = why;
    *text = QStringLiteral("problem: ") + why;
    return QVector<ToolCall>{};
  };
  // 生产 Controller 对每个用户轮次限 5 次工具往返（超限即停）：场景按真实用法
  // 拆成四个用户轮次，每轮不超过 5 次调用。
  model.script = [&](const QVector<Delivered> &turn, QString *text) -> QVector<ToolCall> {
    const auto selectTools = [&](const QString &id, const QStringList &names) {
      QJsonArray arr;
      for (const QString &name : names)
        arr.append(name);
      return call(id, QStringLiteral("paleo.select_tools"),
                  {{QStringLiteral("mode"), QStringLiteral("add")},
                   {QStringLiteral("tools"), arr}});
    };
    if (turn.isEmpty()) {
      // 每轮第一步（此刻还没有任何工具结果）。
      if (turnIndex == 0)
        return {call(QStringLiteral("q1"), kQuery,
                     {{QStringLiteral("topic"), QStringLiteral("wells")}}),
                selectTools(QStringLiteral("s1"),
                            {kListTool, kGetTool, kOpenTool, kSetTracksTool, kSetCurveTool, kSetDepthTool, kClearTool})};
      if (turnIndex == 1)
        return {selectTools(QStringLiteral("s2"),
                            {kGetTool, kSetTracksTool, kSetCurveTool, kSetDepthTool})};
      if (turnIndex == 2)
        return {selectTools(QStringLiteral("s3"), {kGetTool, kClearTool})};
      return {selectTools(QStringLiteral("s4"), {kGetTool, kListTool})};
    }
    const Delivered &only = turn.last();
    if (!only.ok() && only.name != kGetTool)
      return fail(text, only.name + QStringLiteral(": ") + only.code());
    const auto tokenOf = [&only] { return only.payload.value(QStringLiteral("state_token")); };
    // 终答只复述模型从工具回包里读到的事实（不读测试侧状态）。
    const auto viewFacts = [&only](QString *out) {
      const QJsonObject view = only.payload.value(QStringLiteral("view")).toObject();
      QStringList facts;
      for (const QJsonValue &trackValue : view.value(QStringLiteral("tracks")).toArray()) {
        const QJsonObject track = trackValue.toObject();
        const QJsonArray curves = track.value(QStringLiteral("curves")).toArray();
        if (curves.isEmpty() ||
            curves.first().toObject().value(QStringLiteral("name")).toString() != QLatin1String("GR"))
          continue;
        facts << QStringLiteral("width=%1").arg(track.value(QStringLiteral("width")).toDouble())
              << QStringLiteral("scale_max=%1")
                     .arg(curves.first().toObject().value(QStringLiteral("scale_max")).toDouble());
      }
      facts << QStringLiteral("top=%1")
                   .arg(view.value(QStringLiteral("depth")).toObject()
                            .value(QStringLiteral("visible_top")).toDouble())
            << QStringLiteral("overrides=%1")
                   .arg(view.value(QStringLiteral("overrides")).toObject()
                            .value(QStringLiteral("count")).toInt());
      *out = facts.join(QLatin1Char(' '));
    };
    if (turnIndex == 0) {
      // 轮 1：公开查询（井+按需选集 → 井详情）→ 打开 → get → 终答（5 次调用，4 工具轮）。
      switch (turn.size()) {
      case 2: {
        // 公开查询：按井名取稳定业务 ID（不猜路径/不取首项）。
        for (const QJsonValue &value : turn.first().payload.value(QStringLiteral("wells")).toArray()) {
          const QJsonObject well = value.toObject();
          if (well.value(QStringLiteral("name")).toString() == QLatin1String("K2-MODEL"))
            seen.wellId = well.value(QStringLiteral("id")).toString();
        }
        if (seen.wellId.isEmpty())
          return fail(text, QStringLiteral("well not found in query_project/wells"));
        return {call(QStringLiteral("q2"), kQuery,
                     {{QStringLiteral("topic"), QStringLiteral("well_details")},
                      {QStringLiteral("well_id"), seen.wellId}})};
      }
      case 3: {
        for (const QJsonValue &value : only.payload.value(QStringLiteral("links")).toArray()) {
          const QJsonObject link = value.toObject();
          if (link.value(QStringLiteral("role")).toString() == QLatin1String("well_log") &&
              !link.value(QStringLiteral("version_id")).toString().isEmpty()) {
            if (!seen.assetId.isEmpty())
              return fail(text, QStringLiteral("ambiguous well_log links"));
            seen.assetId = link.value(QStringLiteral("asset_id")).toString();
            seen.versionId = link.value(QStringLiteral("version_id")).toString();
          }
        }
        if (seen.assetId.isEmpty())
          return fail(text, QStringLiteral("no well_log link with version"));
        return {call(QStringLiteral("o1"), kOpenTool,
                     {{QStringLiteral("well_id"), seen.wellId},
                      {QStringLiteral("asset_id"), seen.assetId},
                      {QStringLiteral("version_id"), seen.versionId}})};
      }
      case 4: {
        seen.opened = only.payload;
        if (only.payload.value(QStringLiteral("status")).toString() != QLatin1String("ready"))
          return fail(text, QStringLiteral("open status=") +
                               only.payload.value(QStringLiteral("status")).toString());
        seen.viewRef = only.payload.value(QStringLiteral("view_ref")).toString();
        return {call(QStringLiteral("g2"), kGetTool, {{QStringLiteral("view_ref"), seen.viewRef}})};
      }
      default: {
        // 首次 get 已送达、尚未做任何修改：记下此刻真实原生状态（测试侧 getter），
        // 清除后应回到这里；并从回包取本视图的轨道/曲线临时句柄。
        seen.firstGet = only.envelope;
        baseVisibleTop = readbackTop();
        baseMaxScale = readbackMaxScale();
        for (const QJsonValue &trackValue :
             only.payload.value(QStringLiteral("view")).toObject().value(QStringLiteral("tracks")).toArray()) {
          const QJsonObject track = trackValue.toObject();
          if (!track.value(QStringLiteral("configurable")).toBool())
            continue;
          const QJsonArray curves = track.value(QStringLiteral("curves")).toArray();
          if (curves.isEmpty() ||
              curves.first().toObject().value(QStringLiteral("name")).toString() != QLatin1String("GR"))
            continue;
          seen.trackRef = track.value(QStringLiteral("track_ref")).toString();
          seen.curveRef = curves.first().toObject().value(QStringLiteral("curve_ref")).toString();
        }
        if (seen.trackRef.isEmpty() || seen.curveRef.isEmpty())
          return fail(text, QStringLiteral("GR curve track not offered"));
        viewFacts(text);
        return {};
      }
      }
    }
    if (turnIndex == 1) {
      // 轮 2：select_tools → 轨道宽度 → 曲线量程 → 测深视窗 → get → 终答（5 工具轮，上限内）。
      switch (turn.size()) {
      case 1:
        return {call(QStringLiteral("t1"), kSetTracksTool,
                     {{QStringLiteral("view_ref"), seen.viewRef},
                      {QStringLiteral("state_token"),
                       seen.firstGet.value(QStringLiteral("data")).toObject().value(QStringLiteral("state_token"))},
                      {QStringLiteral("tracks"), QJsonArray{QJsonObject{
                        {QStringLiteral("track_ref"), seen.trackRef},
                        {QStringLiteral("width"), 222.0}}}}})};
      case 2:
        if (only.payload.value(QStringLiteral("status")).toString() != QLatin1String("applied"))
          return fail(text, QStringLiteral("set_tracks status"));
        return {call(QStringLiteral("c1"), kSetCurveTool,
                     {{QStringLiteral("view_ref"), seen.viewRef},
                      {QStringLiteral("track_ref"), seen.trackRef},
                      {QStringLiteral("curve_ref"), seen.curveRef},
                      {QStringLiteral("state_token"), tokenOf()},
                      {QStringLiteral("scale_min"), 10.0},
                      {QStringLiteral("scale_max"), 150.0}})};
      case 3:
        if (only.payload.value(QStringLiteral("status")).toString() != QLatin1String("applied"))
          return fail(text, QStringLiteral("set_curve_display status"));
        return {call(QStringLiteral("d1"), kSetDepthTool,
                     {{QStringLiteral("view_ref"), seen.viewRef},
                      {QStringLiteral("state_token"), tokenOf()},
                      {QStringLiteral("mode"), QStringLiteral("window")},
                      {QStringLiteral("top"), 1050.0},
                      {QStringLiteral("bottom"), 1150.0}})};
      case 4:
        if (only.payload.value(QStringLiteral("clamped")).toBool())
          return fail(text, QStringLiteral("depth window clamped"));
        return {call(QStringLiteral("g3"), kGetTool, {{QStringLiteral("view_ref"), seen.viewRef}})};
      default:
        seen.lastGet = only.envelope;
        viewFacts(text);
        return {};
      }
    }
    if (turnIndex == 2) {
      // 轮 3（用户在原生界面手改同一道宽度后）：select_tools → get → clear_overrides → get → 终答。
      if (turn.size() == 1)
        return {call(QStringLiteral("g2_r"), kGetTool, {{QStringLiteral("view_ref"), seen.viewRef}})};
      if (turn.size() == 2)
        return {call(QStringLiteral("x1"), kClearTool,
                     {{QStringLiteral("view_ref"), seen.viewRef},
                      {QStringLiteral("state_token"), tokenOf()}})};
      if (turn.size() == 3) {
        seen.cleared = only.payload;
        return {call(QStringLiteral("g4"), kGetTool, {{QStringLiteral("view_ref"), seen.viewRef}})};
      }
      viewFacts(text);
      return {};
    }
    // 轮 4（用户关闭目标页后）：select_tools → 用旧 view_ref get → list → 终答。
    if (turn.size() == 1)
      return {call(QStringLiteral("g5"), kGetTool, {{QStringLiteral("view_ref"), seen.viewRef}})};
    if (turn.size() == 2) {
      if (only.ok())
        return fail(text, QStringLiteral("stale view_ref still answered"));
      return {call(QStringLiteral("l1"), kListTool, {})};
    }
    *text = QStringLiteral("stale=%1 listed=%2")
                .arg(turn.at(1).code())
                .arg(only.payload.value(QStringLiteral("views")).toArray().size());
    return {};
  };

  // 证据采集（可选，不改断言）：PALEO_K2_GUI_EVIDENCE_DIR（真实窗口）或
  // PALEO_K2_EVIDENCE_DIR（离屏）设置时落盘本轮新增的模型请求与此刻原生界面的
  // 截图，供实施记录引用。都未设置时测试行为完全相同。
  const QString evidenceDir = realWindow ? guiDir : qEnvironmentVariable("PALEO_K2_EVIDENCE_DIR");
  int writtenRequests = 0;
  const auto captureEvidence = [&] {
    if (evidenceDir.isEmpty())
      return;
    QDir().mkpath(evidenceDir);
    for (int i = writtenRequests; i < model.bodies.size(); ++i) {
      QFile file(QStringLiteral("%1/turn-%2-request-%3.json").arg(evidenceDir).arg(turnIndex).arg(i + 1));
      if (file.open(QIODevice::WriteOnly))
        file.write(QJsonDocument(model.bodies.at(i)).toJson(QJsonDocument::Indented));
    }
    writtenRequests = model.bodies.size();
    (window ? window.get() : fixture.preview())
        ->grab()
        .save(QStringLiteral("%1/turn-%2-preview.png").arg(evidenceDir).arg(turnIndex));
  };
  const auto runTurn = [&](const QString &text) {
    chat.sendUserText(text);
    QTRY_VERIFY_WITH_TIMEOUT(!chat.streaming(), 300000);
    QVERIFY2(errors.isEmpty(),
             errors.isEmpty() ? "" : qPrintable(errors.first().first().toString()));
    captureEvidence();
    ++turnIndex;
  };
  const auto finalText = [&chat] { return chat.messages().last().content; };

  // ---- 轮 1：公开查询+选择 → 详情 → 打开 → get → 终答。
  runTurn(QStringLiteral("open the K2-MODEL curve view and describe its current display"));
  QVERIFY2(seen.problem.isEmpty(), qPrintable(finalText()));
  QVERIFY(!seen.wellId.isEmpty() && !seen.assetId.isEmpty() && !seen.versionId.isEmpty());
  QCOMPARE(seen.wellId, fixture.well);
  QCOMPARE(seen.assetId, fixture.asset);
  QCOMPARE(seen.opened.value(QStringLiteral("page_focused")).toBool(), true);
  QCOMPARE(rounds.size(), 5); // 4 工具轮 + 终答
  QCOMPARE(requested.size(), 5);
  QCOMPARE(results.size(), 5);
  QVERIFY(baseVisibleTop >= 1000.0 && baseMaxScale > 0.0); // 脚本第一步看到的是真实原生状态
  QVERIFY2(finalText().contains(QStringLiteral("overrides=0")), qPrintable(finalText()));

  // ---- 轮 2：select_tools → 轨道宽度 → 曲线量程 → 测深视窗 → get → 终答。
  runTurn(QStringLiteral("narrow the GR track, set its scale to 10-150 and show 1050-1150 m"));
  QVERIFY2(seen.problem.isEmpty(), qPrintable(finalText()));
  QCOMPARE(rounds.size(), 5 + 6);
  QCOMPARE(requested.size(), 5 + 5);
  QCOMPARE(results.size(), 5 + 5);
  for (const QList<QVariant> &result : results)
    QVERIFY2(result.at(1).toBool(), qPrintable(result.at(2).toString()));
  // 真实原生界面（getter 回读）与模型看到的一致。
  WellComposite::WellCompositePanel *panel = fixture.panel();
  QVERIFY(panel);
  sessionProject = panel->projectName();
  sessionWell = panel->wellName();
  QCOMPARE(readbackWidth(), 222.0);
  QVERIFY(std::abs(readbackTop() - 1050.0) < 1e-6);
  QCOMPARE(readbackMaxScale(), 150.0);
  QVERIFY2(finalText().contains(QStringLiteral("width=222")), qPrintable(finalText()));
  QVERIFY2(finalText().contains(QStringLiteral("scale_max=150")), qPrintable(finalText()));
  // 四个仍归助手所有的字段：width / scale_min / scale_max / depth 视窗
  QVERIFY2(finalText().contains(QStringLiteral("overrides=4")), qPrintable(finalText()));

  // ---- 轮 3：用户在原生界面手改同一道宽度后清除——用户值保留。
  {
    const std::shared_ptr<WellComposite::CurveTrack> track = grTrack(panel);
    const int index = [&panel, &track] {
      const auto tracks = panel->canvas()->tracks();
      for (int i = 0; i < tracks.size(); ++i)
        if (tracks.at(i) == track)
          return i;
      return -1;
    }();
    QVERIFY(index >= 0);
    track->setWidth(250.0);
    emit panel->canvas()->trackWidthChanged(index);
  }
  runTurn(QStringLiteral("the user resized a track; clear your display overrides"));
  QVERIFY2(seen.problem.isEmpty(), qPrintable(finalText()));
  QCOMPARE(rounds.size(), 5 + 6 + 5);
  QCOMPARE(requested.size(), 5 + 5 + 4);
  QCOMPARE(seen.cleared.value(QStringLiteral("taken_over")).toInt(), 1);
  QCOMPARE(readbackWidth(), 250.0); // 用户值保留
  QCOMPARE(readbackMaxScale(), baseMaxScale); // 助手量程撤除
  QVERIFY(std::abs(readbackTop() - baseVisibleTop) < 1e-6); // 助手视窗撤除
  QVERIFY2(finalText().contains(QStringLiteral("width=250")), qPrintable(finalText()));
  QVERIFY2(finalText().contains(QStringLiteral("overrides=0")), qPrintable(finalText()));
  // 持久基底：用户值入会话道配置，助手临时值不入。
  double persistedWidth = -1.0;
  for (const WellComposite::TrackSpec &spec :
       WellCompositeStore::loadSessionTracks(sessionProject, sessionWell))
    if (spec.curveNames().contains(QStringLiteral("GR")))
      persistedWidth = spec.width;
  QCOMPARE(persistedWidth, 250.0);

  // ---- 轮 4：用户关闭目标页后用旧句柄——如实 stale，list 不重开。
  QVERIFY(fixture.preview()->closeAssetTab(fixture.asset));
  runTurn(QStringLiteral("read that view again"));
  QVERIFY2(seen.problem.isEmpty(), qPrintable(finalText()));
  QVERIFY2(finalText().contains(QStringLiteral("stale=stale_view_ref")), qPrintable(finalText()));
  QVERIFY2(finalText().contains(QStringLiteral("listed=0")), qPrintable(finalText()));
  QCOMPARE(rounds.size(), 5 + 6 + 5 + 4);
  QCOMPARE(fixture.preview()->tabCount(), 0);
  WellCompositeStore::clearSessionTracks(sessionProject, sessionWell);
  panel = nullptr; // 页面已关：此后不再触碰面板

  // ---- 线上口径（M3）：K2 七工具按需激活后进入模型工具表，每只最多 1 份；私有事实不进模型请求。
  QHash<QString, int> declaredCounts;
  for (const QJsonObject &body : model.bodies) {
    const QJsonArray tools = body.value(QStringLiteral("tools")).toArray();
    for (const QString &name :
         {kListTool, kGetTool, kOpenTool, kSetTracksTool, kSetCurveTool, kSetDepthTool, kClearTool}) {
      const int c = countName(tools, name);
      QVERIFY(c <= 1);
      declaredCounts[name] += c;
    }
    QCOMPARE(body.value(QStringLiteral("tool_choice")).toString(), QStringLiteral("auto"));
    const QString text = QString::fromUtf8(QJsonDocument(body).toJson(QJsonDocument::Compact));
    QVERIFY(!text.contains(QLatin1String("host_tool_bindings")));
    QVERIFY(!text.contains(QLatin1String("host_turn_id")));
    QVERIFY(!text.contains(QLatin1String("data.sqlite")));
  }
  for (const QString &name :
       {kListTool, kGetTool, kOpenTool, kSetTracksTool, kSetCurveTool, kSetDepthTool, kClearTool})
    QVERIFY2(declaredCounts.value(name) >= 1, qPrintable(name));
  QCOMPARE(model.bodies.size(), rounds.size());
  QCOMPARE(requested.size(), 5 + 5 + 4 + 3);
}

int main(int argc, char *argv[])
{
  if (!QgisRuntime::initialize()) {
    qFatal("QgisRuntime::initialize failed");
    return 1;
  }
  TestK2WellDisplayPi test;
  const int rc = QTest::qExec(&test, argc, argv);
  QgisRuntime::shutdown();
  return rc;
}

#include "tst_k2_well_display_pi.moc"
