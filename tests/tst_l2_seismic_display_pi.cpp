// 层：测试壳
// tst_l2_seismic_display_pi — L2 真实 Pi 进程连续链验收：随构建交付的锁定 Pi/Node
// 运行时（可用 PALEO_TEST_PI_NATIVE_ROOT / PALEO_TEST_PI_NATIVE_SHA256 指向显式验收
// 运行时）+ 回环受控模型端点，驱动生产工具表/Controller/Runner/Host 到真实原生
// 地震主剖面（任务书 5.5、W12）。
//
// 脚本模型只按宿主回灌的工具结果决定下一步：view_ref/content_ref/state_token 取
// 自 L2 工具回包、真实线号取自 seismic_view_get 的 axis 候选页——没有任何测试注入
// 的 id、引用或路径。五个用户轮（同一会话；生产 Controller 对每轮限 5 次工具往返）：
//   1. list → get → 终答；
//   2. get(axis) → select_slice → get → 终答；
//   3. get → set_render → set_gain → set_viewport → get → 终答；
//   4.（用户在原生界面手改增益后）get → clear_overrides → get → 终答；
//   5.（用户关闭再打开主剖面后）用旧 view_ref get → list → 终答。
#include "k2_well_display_hostfixture.h"
#include "l2_seismic_display_fixture.h"

#include "app/agentseismicdisplaywiring.h"
#include "qgis/qgisruntime.h"
#include "services/piruntime.h"
#include "workflow/pichatbridge.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QSettings>
#include <QSlider>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QUuid>
#include <QVBoxLayout>

#include <cmath>
#include <memory>

using k2_fixture::HostFixture;
using namespace l2_fixture;
using namespace paleo;

namespace sd = paleo::agent::seismicdisplay;
using seismic::SgyVolume;
using seismic::SeismicTaskService;

namespace {

const QString kListTool = tool(sd::kViewListTool);
const QString kGetTool = tool(sd::kViewGetTool);
const QString kSelectTool = tool(sd::kSelectSliceTool);
const QString kSetRenderTool = tool(sd::kSetRenderTool);
const QString kSetGainTool = tool(sd::kSetGainTool);
const QString kSetViewportTool = tool(sd::kSetViewportTool);
const QString kClearTool = tool(sd::kClearOverridesTool);

QString string(const QJsonObject &object, const QString &name)
{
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
    QJsonObject view() const { return payload.value(QStringLiteral("view")).toObject(); }
};

ToolCall call(const QString &id, const QString &name, const QJsonObject &arguments)
{
    return {id, name, QString::fromUtf8(QJsonDocument(arguments).toJson(QJsonDocument::Compact))};
}

QJsonObject handles(const QJsonObject &payload, const QJsonObject &view,
                    QJsonObject fields = QJsonObject())
{
    fields.insert(QStringLiteral("view_ref"), view.value(QStringLiteral("view_ref")));
    fields.insert(QStringLiteral("content_ref"), view.value(QStringLiteral("content_ref")));
    fields.insert(QStringLiteral("state_token"), payload.value(QStringLiteral("state_token")));
    return fields;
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

int countName(const QJsonArray &tools, const QString &name)
{
    int count = 0;
    for (const QJsonValue value : tools)
        count += int(string(value.toObject().value(QStringLiteral("function")).toObject(),
                            QStringLiteral("name")) == name);
    return count;
}

// 脚本模型从回包里取到的事实（测试随后逐项核对原生界面）。
struct Seen
{
    QString viewRef, contentRef;
    QString firstLine, selectedLine;
    QJsonObject firstGet, lastGet, cleared;
    QString problem;
};

QSlider *gainSlider(seismic::SeismicSectionDockWidget &dock)
{
    for (QSlider *slider : dock.findChildren<QSlider *>())
        if (slider->minimum() == 10 && slider->maximum() == 500)
            return slider;
    return nullptr;
}

} // namespace

class TestL2SeismicDisplayPi : public QObject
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

    void realPiDrivesTheSeismicSectionAtomsEndToEnd();
};

void TestL2SeismicDisplayPi::realPiDrivesTheSeismicSectionAtomsEndToEnd()
{
    const paleo::pi::RuntimeConfig pi = runtime();
    if (pi.root.isEmpty() || !QFileInfo::exists(pi.root + QStringLiteral("/pi-manifest.json"))) {
        // 必需环境缺失是阻塞，不是通过：这里不用 QSKIP 把生产验收写成通过。
        QFAIL(qPrintable(QStringLiteral("Pi runtime unavailable at '%1' (set PALEO_TEST_PI_NATIVE_ROOT/SHA256)")
                             .arg(pi.root)));
    }
    std::unique_ptr<QWidget> window;
    HostFixture fixture;
    QVERIFY2(fixture.open(false), qPrintable(fixture.error));

    // 真实地震主剖面：真实 SEG-Y（非连续线号/非零首样/零道/NaN）+ 真实任务服务 +
    // 生产 dock；适配器经与产品相同的安装函数进入 runner（owner 守卫寿命）。
    QTemporaryDir seismicTmp;
    const QString segy = seismicTmp.filePath(QStringLiteral("l2.sgy"));
    QVERIFY(writeSegy(segy));
    SgyVolume volume;
    std::string why;
    QVERIFY2(volume.Load(segy.toStdString(), why), why.c_str());
    PaleoTaskService seismicTasks;
    SeismicTaskService seismicSvc(&seismicTasks, SeismicTaskService::kMaxConcurrentTasks);
    seismic::SeismicSectionDockWidget dock;
    dock.setFloating(true);
    dock.setWindowTitle(QStringLiteral("Seismic Section (L2 acceptance)"));
    QSignalSpy extracted(&dock, &seismic::SeismicSectionDockWidget::sectionExtractionFinished);
    dock.resize(900, 650);
    dock.show();
    QVERIFY(QTest::qWaitForWindowExposed(&dock));
    dock.setTaskService(&seismicSvc);
    dock.setVolume(std::make_shared<SgyVolume>(std::move(volume)));
    QVERIFY(waitFor([&] { return !extracted.isEmpty(); }));
    dock.agentDisplay()->bindSource(QStringLiteral("ast-l2-seismic"), QStringLiteral("ver-l2-seismic-raw"));
    auto adapter = std::make_unique<::AgentSeismicDisplayAdapter>(&dock);
    sd::AgentSeismicDisplay *orchestrator =
        installAgentSeismicDisplayAccess(fixture.runner(), &fixture.chat, adapter.get());
    QVERIFY(orchestrator != nullptr);

    // 真实窗口取证（可选）：PALEO_L2_GUI_EVIDENCE_DIR 已设且平台非 offscreen 时把
    // 主剖面放进顶层窗口并等到真正上屏；其余流程与离屏车道逐字相同。
    const QString guiDir = qEnvironmentVariable("PALEO_L2_GUI_EVIDENCE_DIR");
    const bool realWindow =
        !guiDir.isEmpty() && qgetenv("QT_QPA_PLATFORM") != QByteArray("offscreen");
    if (realWindow) {
        QVERIFY(QDir().mkpath(guiDir));
        window = std::make_unique<QWidget>();
        auto *layout = new QVBoxLayout(window.get());
        layout->setContentsMargins(4, 4, 4, 4);
        dock.setFloating(false);
        dock.setParent(window.get());
        layout->addWidget(&dock);
        window->resize(1000, 760);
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
    const auto fail = [&seen](QString *text, const QString &reason) {
        seen.problem = reason;
        *text = QStringLiteral("problem: ") + reason;
        return QVector<ToolCall>{};
    };
    // 终答只复述模型从工具回包里读到的事实（不读测试侧状态）。
    const auto viewFacts = [](const Delivered &only, QString *out) {
        const QJsonObject view = only.view();
        QStringList facts;
        facts << QStringLiteral("state=%1").arg(string(view, QStringLiteral("state")));
        if (view.value(QStringLiteral("displayed")).toObject().contains(QStringLiteral("line_number")))
            facts << QStringLiteral("line=%1")
                         .arg(view.value(QStringLiteral("displayed")).toObject()
                                  .value(QStringLiteral("line_number")).toInt());
        const QJsonObject display = view.value(QStringLiteral("display")).toObject();
        facts << QStringLiteral("cm=%1").arg(string(display, QStringLiteral("color_map")))
              << QStringLiteral("gain=%1").arg(display.value(QStringLiteral("gain")).toDouble())
              << QStringLiteral("overrides=%1")
                     .arg(view.value(QStringLiteral("agent_overrides")).toObject()
                              .value(QStringLiteral("count")).toInt());
        *out = facts.join(QLatin1Char(' '));
    };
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
            // 每轮第一步（M3 先声明当前轮所需工具）。
            switch (turnIndex) {
            case 0:
                return {selectTools(QStringLiteral("sel1"),
                                    {kListTool, kGetTool, kSelectTool, kSetRenderTool, kSetGainTool, kSetViewportTool,
                                     kClearTool})};
            case 1:
                return {selectTools(QStringLiteral("sel2"), {kGetTool, kSelectTool})};
            case 2:
                return {selectTools(QStringLiteral("sel3"),
                                    {kGetTool, kSetRenderTool, kSetGainTool, kSetViewportTool})};
            case 3:
                return {selectTools(QStringLiteral("sel4"), {kGetTool, kClearTool})};
            default:
                return {selectTools(QStringLiteral("sel5"), {kGetTool, kListTool})};
            }
        }
        const Delivered &only = turn.last();
        // 轮 5 第二步的 get 用旧 view_ref：预期失败（invalid_view_ref），不是问题。
        const bool expectedStale = turnIndex == 4 && turn.size() == 2 && only.name == kGetTool &&
                                   only.code() == QLatin1String("invalid_view_ref");
        if (!only.ok() && !expectedStale)
            return fail(text, only.name + QStringLiteral(": ") + only.code());
        switch (turnIndex) {
        case 0:
            // 轮 1：select_tools → list → get → 终答。
            if (turn.size() == 1)
                return {call(QStringLiteral("l1"), kListTool, {})};
            if (turn.size() == 2) {
                const QJsonArray views = only.payload.value(QStringLiteral("views")).toArray();
                if (views.size() != 1)
                    return fail(text, QStringLiteral("expected one seismic view, listed=") +
                                         QString::number(views.size()));
                seen.viewRef = string(views.first().toObject(), QStringLiteral("view_ref"));
                if (string(views.first().toObject(), QStringLiteral("state")) != QLatin1String("ready"))
                    return fail(text, QStringLiteral("view not ready"));
                return {call(QStringLiteral("g1"), kGetTool, {{QStringLiteral("view_ref"), seen.viewRef}})};
            }
            seen.firstGet = only.payload;
            seen.firstLine = QString::number(only.view().value(QStringLiteral("displayed")).toObject()
                                                .value(QStringLiteral("line_number")).toInt());
            viewFacts(only, text);
            return {};
        case 1:
            // 轮 2：select_tools → get(axis) → select_slice → get → 终答。
            if (turn.size() == 1)
                return {call(QStringLiteral("g2"), kGetTool,
                             {{QStringLiteral("view_ref"), seen.viewRef},
                              {QStringLiteral("axis"), QStringLiteral("inline")}})};
            if (turn.size() == 2) {
                const QJsonArray values =
                    only.view().value(QStringLiteral("axis_candidates")).toObject()
                        .value(QStringLiteral("values")).toArray();
                if (values.size() < 4)
                    return fail(text, QStringLiteral("axis candidates missing"));
                const int line = values.at(3).toInt();
                return {call(QStringLiteral("s1"), kSelectTool,
                             {{QStringLiteral("view_ref"), seen.viewRef},
                              {QStringLiteral("state_token"), only.payload.value(QStringLiteral("state_token"))},
                              {QStringLiteral("axis"), QStringLiteral("inline")},
                              {QStringLiteral("line_number"), line}})};
            }
            if (turn.size() == 3) {
                if (string(only.payload, QStringLiteral("status")) != QLatin1String("ready"))
                    return fail(text, QStringLiteral("select status=") +
                                         string(only.payload, QStringLiteral("status")));
                seen.selectedLine = QString::number(only.payload.value(QStringLiteral("displayed")).toObject()
                                                   .value(QStringLiteral("line_number")).toInt());
                return {call(QStringLiteral("g3"), kGetTool, {{QStringLiteral("view_ref"), seen.viewRef}})};
            }
            if (string(only.view(), QStringLiteral("content_ref")).isEmpty())
                return fail(text, QStringLiteral("content_ref missing after select"));
            seen.lastGet = only.envelope;
            viewFacts(only, text);
            return {};
        case 2:
            // 轮 3：select_tools → set_render → set_gain → set_viewport → get → 终答（5 工具轮，上限内）。
            if (turn.size() == 1) {
                const QJsonObject lastData = seen.lastGet.value(QStringLiteral("data")).toObject();
                const QJsonObject lastView = lastData.value(QStringLiteral("view")).toObject();
                seen.contentRef = string(lastView, QStringLiteral("content_ref"));
                return {call(QStringLiteral("r1"), kSetRenderTool,
                             handles(lastData, lastView,
                                     {{QStringLiteral("color_map"), QStringLiteral("grayscale")},
                                      {QStringLiteral("contrast"), 1.5}}))};
            }
            if (turn.size() == 2) {
                if (string(only.payload, QStringLiteral("status")) != QLatin1String("applied"))
                    return fail(text, QStringLiteral("set_render status=") +
                                         string(only.payload, QStringLiteral("status")));
                return {call(QStringLiteral("n1"), kSetGainTool,
                            QJsonObject{{QStringLiteral("view_ref"), seen.viewRef},
                                        {QStringLiteral("content_ref"), seen.contentRef},
                                        {QStringLiteral("state_token"), only.payload.value(QStringLiteral("state_token"))},
                                        {QStringLiteral("gain"), 2.0},
                                        {QStringLiteral("polarity"), true}})};
            }
            if (turn.size() == 3) {
                if (string(only.payload, QStringLiteral("status")) != QLatin1String("applied"))
                    return fail(text, QStringLiteral("set_gain status=") +
                                         string(only.payload, QStringLiteral("status")));
                return {call(QStringLiteral("v1"), kSetViewportTool,
                            QJsonObject{{QStringLiteral("view_ref"), seen.viewRef},
                                        {QStringLiteral("content_ref"), seen.contentRef},
                                        {QStringLiteral("state_token"), only.payload.value(QStringLiteral("state_token"))},
                                        {QStringLiteral("mode"), QStringLiteral("fit")},
                                        {QStringLiteral("vertical_exaggeration"), 2.0}})};
            }
            if (turn.size() == 4) {
                if (string(only.payload, QStringLiteral("status")) != QLatin1String("applied"))
                    return fail(text, QStringLiteral("set_viewport status=") +
                                         string(only.payload, QStringLiteral("status")));
                return {call(QStringLiteral("g4"), kGetTool, {{QStringLiteral("view_ref"), seen.viewRef}})};
            }
            viewFacts(only, text);
            return {};
        case 3:
            // 轮 4（用户在原生界面手改增益后）：select_tools → get → clear_overrides → get → 终答。
            if (turn.size() == 1)
                return {call(QStringLiteral("g6"), kGetTool, {{QStringLiteral("view_ref"), seen.viewRef}})};
            if (turn.size() == 2)
                return {call(QStringLiteral("c1"), kClearTool, handles(only.payload, only.view()))};
            if (turn.size() == 3) {
                seen.cleared = only.payload;
                return {call(QStringLiteral("g5"), kGetTool, {{QStringLiteral("view_ref"), seen.viewRef}})};
            }
            viewFacts(only, text);
            return {};
        default:
            // 轮 5（用户关闭再打开主剖面后）：select_tools → 用旧 view_ref get → list → 终答。
            if (turn.size() == 1)
                return {call(QStringLiteral("g7"), kGetTool, {{QStringLiteral("view_ref"), seen.viewRef}})};
            if (turn.size() == 2) {
                if (only.ok())
                    return fail(text, QStringLiteral("stale view_ref still answered"));
                return {call(QStringLiteral("l2"), kListTool, {})};
            }
            *text = QStringLiteral("stale=%1 listed=%2")
                        .arg(turn.at(1).code())
                        .arg(only.payload.value(QStringLiteral("views")).toArray().size());
            return {};
        }
    };

    // 证据采集（可选，不改断言）：落盘本轮新增的模型请求与此刻原生界面截图。
    const QString evidenceDir = realWindow ? guiDir : qEnvironmentVariable("PALEO_L2_EVIDENCE_DIR");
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
        (window ? window.get() : static_cast<QWidget *>(&dock))->grab()
            .save(QStringLiteral("%1/turn-%2-section.png").arg(evidenceDir).arg(turnIndex));
    };
    const auto runTurn = [&](const QString &text) {
        chat.sendUserText(text);
        QTRY_VERIFY_WITH_TIMEOUT(!chat.streaming(), 300000);
        QVERIFY2(errors.isEmpty(), errors.isEmpty() ? "" : qPrintable(errors.first().first().toString()));
        captureEvidence();
        ++turnIndex;
    };
    const auto finalText = [&chat] { return chat.messages().last().content; };

    // ---- 轮 1：select_tools → list → get → 终答。
    runTurn(QStringLiteral("find my seismic section view and describe what it shows"));
    QVERIFY2(seen.problem.isEmpty(), qPrintable(finalText()));
    QVERIFY(!seen.viewRef.isEmpty());
    QCOMPARE(seen.firstLine, QStringLiteral("1007")); // 真实中线（模型从回包读到）
    QCOMPARE(rounds.size(), 4);
    QCOMPARE(requested.size(), 3);
    QCOMPARE(results.size(), 3);
    QVERIFY2(finalText().contains(QStringLiteral("state=ready")), qPrintable(finalText()));
    QVERIFY2(finalText().contains(QStringLiteral("overrides=0")), qPrintable(finalText()));

    // ---- 轮 2：select_tools → get(axis) → select_slice → get → 终答。
    runTurn(QStringLiteral("show inline 1012 from the candidate list"));
    QVERIFY2(seen.problem.isEmpty(), qPrintable(finalText()));
    QCOMPARE(seen.selectedLine, QStringLiteral("1012"));
    QCOMPARE(dock.canvas()->sectionRef().index, 1012); // 真实原生界面与模型看到的一致
    QCOMPARE(rounds.size(), 4 + 5);
    QCOMPARE(requested.size(), 3 + 4);
    QVERIFY2(finalText().contains(QStringLiteral("line=1012")), qPrintable(finalText()));

    // ---- 轮 3：select_tools → set_render → set_gain → set_viewport → get → 终答。
    runTurn(QStringLiteral("grayscale at contrast 1.5, gain 2 with reversed polarity, fit at 2x vertical"));
    QVERIFY2(seen.problem.isEmpty(), qPrintable(finalText()));
    QCOMPARE(rounds.size(), 4 + 5 + 6);
    QCOMPARE(requested.size(), 3 + 4 + 5);
    QCOMPARE(results.size(), 3 + 4 + 5);
    for (const QList<QVariant> &result : results)
        QVERIFY2(result.at(1).toBool(), qPrintable(result.at(2).toString()));
    QCOMPARE(int(dock.canvas()->colorMap()), 1);
    QVERIFY(std::abs(dock.canvas()->contrast() - 1.5f) < 1e-6f);
    QVERIFY(std::abs(dock.canvas()->gain() - 2.0f) < 1e-6f);
    QVERIFY(dock.canvas()->polarityInverted());
    QVERIFY(std::abs(dock.canvas()->verticalExaggeration() - 2.0) < 1e-9);
    QCOMPARE(dock.agentDisplay()->ownedFields(),
             quint64(AgentDisplay::FColorMap | AgentDisplay::FContrast | AgentDisplay::FGain |
                      AgentDisplay::FPolarity | AgentDisplay::FViewport));
    QVERIFY2(finalText().contains(QStringLiteral("cm=grayscale")), qPrintable(finalText()));
    QVERIFY2(finalText().contains(QStringLiteral("gain=2")), qPrintable(finalText()));
    QVERIFY2(finalText().contains(QStringLiteral("overrides=5")), qPrintable(finalText()));

    // ---- 轮 4：用户在原生界面手改增益后清除——用户值保留，其余归还。
    {
        QSlider *slider = gainSlider(dock);
        QVERIFY(slider);
        slider->setValue(250);
    }
    runTurn(QStringLiteral("the user changed the gain; clear your display overrides"));
    QVERIFY2(seen.problem.isEmpty(), qPrintable(finalText()));
    QCOMPARE(rounds.size(), 4 + 5 + 6 + 5);
    QCOMPARE(requested.size(), 3 + 4 + 5 + 4);
    QCOMPARE(seen.cleared.value(QStringLiteral("status")).toString(), QStringLiteral("cleared"));
    QCOMPARE(seen.cleared.value(QStringLiteral("taken_over")).toArray(),
             (QJsonArray{QStringLiteral("gain")}));
    QCOMPARE(seen.cleared.value(QStringLiteral("restored")).toArray().size(), 4);
    QVERIFY(std::abs(dock.canvas()->gain() - 2.5) < 1e-4); // 用户值保留
    QCOMPARE(int(dock.canvas()->colorMap()), 0);            // 助手色标撤除
    QVERIFY(!dock.canvas()->polarityInverted());
    QVERIFY(std::abs(dock.canvas()->verticalExaggeration() - 1.0) < 1e-9);
    QVERIFY2(finalText().contains(QStringLiteral("gain=2.5")), qPrintable(finalText()));
    QVERIFY2(finalText().contains(QStringLiteral("overrides=0")), qPrintable(finalText()));

    // ---- 轮 5：用户关闭再打开主剖面后用旧句柄——如实失效，list 不重开。
    const QString staleRef = seen.viewRef;
    dock.close();
    QVERIFY(!dock.isVisible());
    dock.show();
    QVERIFY(QTest::qWaitForWindowExposed(window ? window.get() : static_cast<QWidget *>(&dock)));
    runTurn(QStringLiteral("read that view again"));
    QVERIFY2(seen.problem.isEmpty(), qPrintable(finalText()));
    QVERIFY2(finalText().contains(QStringLiteral("stale=invalid_view_ref")), qPrintable(finalText()));
    QVERIFY2(finalText().contains(QStringLiteral("listed=1")), qPrintable(finalText()));
    {
        // 新句柄：list 回报的 view_ref 与旧句柄不同。
        const Outcome listed = runDisplay(*orchestrator, kListTool, {});
        QVERIFY(listed.ok());
        QVERIFY(string(listed.payload().value(QStringLiteral("views")).toArray().first().toObject(),
                       QStringLiteral("view_ref")) != staleRef);
    }

    // ---- 线上口径（M3）：L2 七工具按需激活后进入模型工具表，每只最多 1 份；私有事实不进模型请求。
    QHash<QString, int> declaredCounts;
    for (const QJsonObject &body : model.bodies) {
        const QJsonArray tools = body.value(QStringLiteral("tools")).toArray();
        for (const QString &name : {kListTool, kGetTool, kSelectTool, kSetRenderTool, kSetGainTool,
                                    kSetViewportTool, kClearTool}) {
            const int c = countName(tools, name);
            QVERIFY(c <= 1);
            declaredCounts[name] += c;
        }
        QCOMPARE(body.value(QStringLiteral("tool_choice")).toString(), QStringLiteral("auto"));
        const QString text = QString::fromUtf8(QJsonDocument(body).toJson(QJsonDocument::Compact));
        QVERIFY(!text.contains(QLatin1String("host_tool_bindings")));
        QVERIFY(!text.contains(QLatin1String("host_turn_id")));
        QVERIFY(!text.contains(QLatin1String("data.sqlite")));
        QVERIFY(!text.contains(seismicTmp.path()));
    }
    for (const QString &name : {kListTool, kGetTool, kSelectTool, kSetRenderTool, kSetGainTool,
                                kSetViewportTool, kClearTool})
        QVERIFY2(declaredCounts.value(name) >= 1, qPrintable(name));
    QCOMPARE(model.bodies.size(), rounds.size());
    QCOMPARE(requested.size(), 3 + 4 + 5 + 4 + 3);
}

int main(int argc, char *argv[])
{
    if (!QgisRuntime::initialize()) {
        qFatal("QgisRuntime::initialize failed");
        return 1;
    }
    TestL2SeismicDisplayPi test;
    const int rc = QTest::qExec(&test, argc, argv);
    QgisRuntime::shutdown();
    return rc;
}

#include "tst_l2_seismic_display_pi.moc"
