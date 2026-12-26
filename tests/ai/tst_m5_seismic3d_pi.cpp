// 层：测试壳
// M5 真实 Pi 连续链：锁定 Pi/Node 运行时 + 回环受控模型端点 → 生产工具表/
// Controller/Runner/Host → 真实主三维面板。四个用户轮覆盖 8 个工具，并在
// Agent 修改与 clear 之间插入用户原生相机/色标动作。
#include "../support/paleo_qtest_qgis_main.h"
#include "../k2_well_display_hostfixture.h"

#include "app/agentseismic3ddisplaywiring.h"
#include "domain/seismic/sgyvolume.h"
#include "qgis/qgisruntime.h"
#include "domain/fspathutils.h"
#include "services/paleotaskservice.h"
#include "services/piruntime.h"
#include "services/seismictaskservice.h"
#include "ui/agentseismic3ddisplayadapter.h"
#include "ui/seismic3d/seismic3dviewpanel.h"
#include "workflow/pichatbridge.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSettings>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTest>
#include <QUuid>
#include <QVBoxLayout>

#include <memory>

using namespace paleo;
namespace s3d = paleo::agent::seismic3ddisplay;
using k2_fixture::HostFixture;
using seismic::SgyVolume;
using seismic::SeismicTaskService;

namespace {

QString tool(const char *name) { return QString::fromLatin1(name); }
const QString kList = tool(s3d::kViewListTool);
const QString kGet = tool(s3d::kViewGetTool);
const QString kInspect = tool(s3d::kViewInspectTool);
const QString kCamera = tool(s3d::kSetCameraTool);
const QString kRender = tool(s3d::kSetRenderTool);
const QString kTransfer = tool(s3d::kSetTransferTool);
const QString kOverlays = tool(s3d::kSetOverlaysTool);
const QString kClear = tool(s3d::kClearOverridesTool);

struct ToolCall { QString id, name, arguments; };
struct Delivered {
    QString name;
    QJsonObject arguments, envelope, payload;
    bool ok() const { return payload.value(QStringLiteral("ok")).toBool(); }
    QString code() const { return payload.value(QStringLiteral("code")).toString(); }
    QJsonObject view() const { return payload.value(QStringLiteral("view")).toObject(); }
};
ToolCall call(const QString &id, const QString &name, const QJsonObject &args) {
    return {id, name, QString::fromUtf8(QJsonDocument(args).toJson(QJsonDocument::Compact))};
}
QString text(const QJsonObject &object, const QString &key) {
    return object.value(key).toString();
}
int countName(const QJsonArray &tools, const QString &name) {
    int count = 0;
    for (const QJsonValue &value : tools)
        count += int(text(value.toObject().value(QStringLiteral("function")).toObject(),
                          QStringLiteral("name")) == name);
    return count;
}

class ScriptedModel : public QObject {
public:
    QTcpServer server;
    QVector<QJsonObject> bodies;
    std::function<QVector<ToolCall>(const QVector<Delivered> &, QString *)> script;
    bool open() {
        connect(&server, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket *socket = server.nextPendingConnection()) {
                auto bytes = std::make_shared<QByteArray>();
                auto served = std::make_shared<bool>(false);
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket, bytes, served] {
                    if (*served) return;
                    bytes->append(socket->read(4 * 1024 * 1024));
                    const int header = bytes->indexOf("\r\n\r\n");
                    if (header < 0) return;
                    const int length = QString::fromUtf8(bytes->left(header))
                                           .section("Content-Length:", 1, 1,
                                                    QString::SectionCaseInsensitiveSeps)
                                           .section('\r', 0, 0).trimmed().toInt();
                    if (length <= 0 || bytes->size() < header + 4 + length) return;
                    *served = true;
                    bodies.append(QJsonDocument::fromJson(bytes->mid(header + 4, length)).object());
                    const QByteArray response = reply(bodies.last());
                    socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                                  QByteArray::number(response.size()) + "\r\nConnection: close\r\n\r\n" + response);
                    socket->disconnectFromHost();
                });
            }
        });
        return server.listen(QHostAddress::LocalHost, 0);
    }
    QUrl endpoint() const { return QUrl(QStringLiteral("http://127.0.0.1:%1/v1").arg(server.serverPort())); }
    static QVector<Delivered> turnResults(const QJsonObject &body) {
        const QJsonArray messages = body.value(QStringLiteral("messages")).toArray();
        int lastUser = -1;
        for (int i = 0; i < messages.size(); ++i)
            if (text(messages.at(i).toObject(), QStringLiteral("role")) == QLatin1String("user"))
                lastUser = i;
        QHash<QString, QJsonObject> calls;
        QVector<Delivered> results;
        for (int i = lastUser + 1; i < messages.size(); ++i) {
            const QJsonObject message = messages.at(i).toObject();
            const QString role = text(message, QStringLiteral("role"));
            if (role == QLatin1String("assistant")) {
                for (const QJsonValue &value : message.value(QStringLiteral("tool_calls")).toArray()) {
                    const QJsonObject entry = value.toObject();
                    calls.insert(text(entry, QStringLiteral("id")),
                                 entry.value(QStringLiteral("function")).toObject());
                }
                continue;
            }
            if (role != QLatin1String("tool")) continue;
            const QJsonObject function = calls.value(text(message, QStringLiteral("tool_call_id")));
            const QJsonObject envelope = QJsonDocument::fromJson(
                message.value(QStringLiteral("content")).toString().toUtf8()).object();
            Delivered delivered;
            delivered.name = text(function, QStringLiteral("name"));
            delivered.arguments = QJsonDocument::fromJson(
                function.value(QStringLiteral("arguments")).toString().toUtf8()).object();
            delivered.envelope = envelope;
            delivered.payload = envelope.value(QStringLiteral("data")).isObject()
                                    ? envelope.value(QStringLiteral("data")).toObject() : envelope;
            results.append(delivered);
        }
        return results;
    }
    QByteArray reply(const QJsonObject &body) {
        QString finalText;
        const QVector<ToolCall> calls = script ? script(turnResults(body), &finalText) : QVector<ToolCall>{};
        QJsonObject message{{QStringLiteral("role"), QStringLiteral("assistant")},
                            {QStringLiteral("content"), calls.isEmpty() ? finalText : QString()}};
        if (!calls.isEmpty()) {
            QJsonArray array;
            for (const ToolCall &item : calls) {
                array.append(QJsonObject{{QStringLiteral("id"), item.id},
                                         {QStringLiteral("type"), QStringLiteral("function")},
                                         {QStringLiteral("function"),
                                          QJsonObject{{QStringLiteral("name"), item.name},
                                                      {QStringLiteral("arguments"), item.arguments}}}});
            }
            message.insert(QStringLiteral("tool_calls"), array);
        }
        QJsonObject choice{{QStringLiteral("message"), message},
                           {QStringLiteral("finish_reason"),
                            calls.isEmpty() ? QStringLiteral("stop") : QStringLiteral("tool_calls")}};
        return QJsonDocument(QJsonObject{{QStringLiteral("choices"), QJsonArray{choice}}})
            .toJson(QJsonDocument::Compact);
    }
};

struct Seen {
    QString viewRef, contentRef, token;
    QJsonObject firstGet;
    QString inlinePlane, rowRef, presetId, tfPresetId;
    QString problem;
};

} // namespace

class TestM5Seismic3DPi : public QObject {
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
    void offscreenToolWiringAndDisplayContract();
    void realPiDrivesThe3DDisplayAtoms();
};

void TestM5Seismic3DPi::offscreenToolWiringAndDisplayContract() {
    // 无显示/offscreen 车道也要覆盖 M5 工具接线与适配器契约，避免全文件恒 QSKIP。
    HostFixture fixture;
    QVERIFY2(fixture.open(false), qPrintable(fixture.error));
    auto volume = std::make_shared<SgyVolume>();
    std::string why;
    const QString segy = QStringLiteral(PROJECT_FIXTURE_DIR "/mini_seismic.sgy");
    QVERIFY2(volume->Load(paleo::toFsPath(segy), why), why.c_str());
    PaleoTaskService seismicTasks;
    SeismicTaskService seismicService(&seismicTasks);
    seismic::Seismic3DViewPanel panel;
    panel.resize(720, 520);
    panel.setTaskService(&seismicService);
    panel.setVolume(volume);
    seismic::AgentSeismic3DSourceBinding binding;
    binding.documentId = fixture.documentId;
    binding.hostLoadGeneration = 1;
    binding.assetId = QStringLiteral("m5-offscreen-asset");
    binding.versionId = QStringLiteral("m5-offscreen-version");
    binding.volumeIdentity = panel.volume().get();
    panel.agentBridge().bindSource(binding);
    panel.show();
    QVERIFY(QTest::qWaitForWindowExposed(&panel));
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
        const auto state = panel.agentBridge().state();
        return state.planes[0].ready && state.planes[1].ready && state.planes[2].ready;
    })(), 15000);

    AgentSeismic3DDisplayAdapter adapter(&panel);
    QVERIFY(installAgentSeismic3DDisplayAccess(fixture.runner(), &fixture.chat, &adapter));
    QVERIFY(adapter.unavailabilityReason(kList).isEmpty());

    const QJsonObject listed = adapter.list({});
    QVERIFY(listed.value(QStringLiteral("ok")).toBool());
    const QJsonArray views = listed.value(QStringLiteral("views")).toArray();
    QCOMPARE(views.size(), 1);
    const QString viewRef = views.first().toObject().value(QStringLiteral("view_ref")).toString();
    QVERIFY(!viewRef.isEmpty());

    const QJsonObject got = adapter.get(viewRef, {});
    QVERIFY(got.value(QStringLiteral("ok")).toBool());
    QVERIFY(!got.value(QStringLiteral("view")).toObject()
                 .value(QStringLiteral("content_ref")).toString().isEmpty());
    QVERIFY(!got.value(QStringLiteral("state_token")).toString().isEmpty());

    const QString clean = AgentSeismic3DDisplayAdapter::sanitizeText(
        QStringLiteral("C:\\Users\\secret\\data.sqlite"));
    QVERIFY(clean.contains(QStringLiteral("[path]")));
    QVERIFY(!clean.contains(QStringLiteral("data.sqlite")));
}

void TestM5Seismic3DPi::realPiDrivesThe3DDisplayAtoms() {
    const QString platform = QGuiApplication::platformName();
    if (platform == QLatin1String("offscreen") || platform == QLatin1String("minimal"))
        QSKIP("[gl] M5 presentation evidence requires a real Qt-visible GL surface");
    const paleo::pi::RuntimeConfig pi = runtime();
    if (pi.root.isEmpty() || !QFileInfo::exists(pi.root + QStringLiteral("/pi-manifest.json")))
        QFAIL(qPrintable(QStringLiteral("Pi runtime unavailable at '%1'").arg(pi.root)));

    HostFixture fixture;
    QVERIFY2(fixture.open(false), qPrintable(fixture.error));
    std::unique_ptr<SgyVolume> volume = std::make_unique<SgyVolume>();
    std::string why;
    const QString segy = QStringLiteral(PROJECT_FIXTURE_DIR "/mini_seismic.sgy");
    QVERIFY2(volume->Load(paleo::toFsPath(segy), why), why.c_str());
    PaleoTaskService seismicTasks;
    SeismicTaskService seismicService(&seismicTasks);
    seismic::Seismic3DViewPanel panel;
    panel.resize(720, 520);
    panel.setTaskService(&seismicService);
    panel.setVolume(std::shared_ptr<SgyVolume>(volume.release()));
    seismic::AgentSeismic3DSourceBinding binding;
    binding.documentId = fixture.documentId;
    binding.hostLoadGeneration = 1;
    binding.assetId = QStringLiteral("m5-pi-asset");
    binding.versionId = QStringLiteral("m5-pi-version");
    binding.volumeIdentity = panel.volume().get();
    panel.agentBridge().bindSource(binding);
    panel.show();
    QVERIFY(QTest::qWaitForWindowExposed(&panel));
    QTRY_VERIFY_WITH_TIMEOUT(panel.viewport()->isGlReady(), 10000);
    QTRY_VERIFY_WITH_TIMEOUT(([&] {
        const auto state = panel.agentBridge().state();
        return state.planes[0].ready && state.planes[1].ready && state.planes[2].ready;
    })(), 15000);
    seismic::SeismicHorizonGrid grid;
    grid.inlineMin = panel.volume()->InlineMin();
    grid.inlineCount = panel.volume()->InlineCount();
    grid.inlineStep = 1;
    grid.xlineMin = panel.volume()->XlineMin();
    grid.xlineCount = panel.volume()->XlineCount();
    grid.xlineStep = 1;
    grid.twtMs.assign(std::size_t(grid.inlineCount) * std::size_t(grid.xlineCount), 10.0);
    panel.setHorizons({QStringLiteral("重复层位"), QStringLiteral("重复层位")}, {grid, grid});

    auto adapter = std::make_unique<AgentSeismic3DDisplayAdapter>(&panel);
    QVERIFY(installAgentSeismic3DDisplayAccess(fixture.runner(), &fixture.chat, adapter.get()));

    ScriptedModel model;
    QVERIFY(model.open());
    AiChatController &chat = fixture.chat;
    chat.setConfig(config(model));
    chat.setPiRuntime(pi);
    QSignalSpy errors(&chat, &AiChatController::errorOccurred);
    QSignalSpy requested(chat.piBridge(), &PiChatBridge::toolRequested);

    Seen seen;
    int turnIndex = 0;
    bool m5Declared = false;
    QVector<int> m5DeclarationExpectation;
    const auto fail = [&seen](QString *out, const QString &problem) {
        seen.problem = problem;
        *out = QStringLiteral("problem: ") + problem;
        return QVector<ToolCall>{};
    };
    const auto selectM5 = [&] {
        QJsonArray tools;
        for (const QString &name : {kList, kGet, kInspect, kCamera, kRender, kTransfer, kOverlays, kClear})
            tools.append(name);
        return call(QStringLiteral("select"), QStringLiteral("paleo.select_tools"),
                    QJsonObject{{QStringLiteral("mode"), QStringLiteral("add")},
                                {QStringLiteral("tools"), tools}});
    };
    model.script = [&](const QVector<Delivered> &turn, QString *out) -> QVector<ToolCall> {
        if (turn.isEmpty())
            m5Declared = false;
        for (const Delivered &d : turn)
            if (d.name == QLatin1String("paleo.select_tools"))
                m5Declared = true;
        m5DeclarationExpectation.append(m5Declared ? 1 : 0);

        if (turn.isEmpty())
            return {selectM5()};
        if (turn.size() == 1 && turn.last().name == QLatin1String("paleo.select_tools")) {
            if (!turn.last().ok())
                return fail(out, turn.last().code());
            if (turnIndex == 0) return {call(QStringLiteral("l"), kList, {})};
            if (turnIndex == 1)
                return {call(QStringLiteral("r"), kRender,
                             QJsonObject{{QStringLiteral("view_ref"), seen.viewRef},
                                         {QStringLiteral("content_ref"), seen.contentRef},
                                         {QStringLiteral("state_token"), seen.token},
                                         {QStringLiteral("colormap"),
                                          QJsonObject{{QStringLiteral("preset"), QStringLiteral("cmap:0")}}}})};
            return {call(QStringLiteral("g0"), kGet,
                         QJsonObject{{QStringLiteral("view_ref"), seen.viewRef}})};
        }
        QVector<Delivered> toolTurn;
        for (const Delivered &d : turn)
            if (d.name != QLatin1String("paleo.select_tools"))
                toolTurn.append(d);
        const Delivered &last = toolTurn.last();
        if (!last.ok())
            return fail(out, last.name + QStringLiteral(": ") + last.code());
        if (turnIndex == 0) {
            if (toolTurn.size() == 1) {
                const QJsonArray views = last.payload.value(QStringLiteral("views")).toArray();
                if (views.size() != 1) return fail(out, QStringLiteral("expected one view"));
                seen.viewRef = text(views.first().toObject(), QStringLiteral("view_ref"));
                return {call(QStringLiteral("g"), kGet,
                             QJsonObject{{QStringLiteral("view_ref"), seen.viewRef},
                                         {QStringLiteral("sections"),
                                          QJsonArray{QStringLiteral("horizons")}}})};
            }
            if (toolTurn.size() == 2) {
                seen.firstGet = last.payload;
                seen.contentRef = text(last.view(), QStringLiteral("content_ref"));
                seen.token = text(last.payload, QStringLiteral("state_token"));
                for (const QJsonValue &plane : last.view().value(QStringLiteral("planes")).toArray())
                    if (text(plane.toObject(), QStringLiteral("slot")) == QLatin1String("inline"))
                        seen.inlinePlane = text(plane.toObject(), QStringLiteral("plane_ref"));
                const QJsonArray rows = last.payload.value(QStringLiteral("sections")).toObject()
                                            .value(QStringLiteral("horizons")).toObject()
                                            .value(QStringLiteral("items")).toArray();
                if (rows.size() != 2) return fail(out, QStringLiteral("expected two horizon rows"));
                seen.rowRef = text(rows.at(1).toObject(), QStringLiteral("row_ref"));
                seen.presetId = last.view().value(QStringLiteral("render")).toObject()
                                    .value(QStringLiteral("colormap_presets")).toArray()
                                    .first().toObject().value(QStringLiteral("id")).toString();
                seen.tfPresetId = last.view().value(QStringLiteral("render")).toObject()
                                      .value(QStringLiteral("transfer_presets")).toArray()
                                      .first().toObject().value(QStringLiteral("id")).toString();
                if (seen.contentRef.isEmpty() || seen.inlinePlane.isEmpty() ||
                    seen.rowRef.isEmpty() || seen.presetId.isEmpty() || seen.tfPresetId.isEmpty())
                    return fail(out, QStringLiteral("handles missing from get"));
                return {call(QStringLiteral("i"), kInspect,
                             QJsonObject{{QStringLiteral("view_ref"), seen.viewRef},
                                         {QStringLiteral("content_ref"), seen.contentRef},
                                         {QStringLiteral("plane_ref"), seen.inlinePlane},
                                         {QStringLiteral("points"),
                                          QJsonArray{QJsonObject{{QStringLiteral("row"), 0},
                                                                 {QStringLiteral("column"), 0}}}}})};
            }
            if (toolTurn.size() == 3) {
                if (last.payload.value(QStringLiteral("points")).toArray().isEmpty())
                    return fail(out, QStringLiteral("inspect returned no points"));
                *out = QStringLiteral("state=ready inspected=1 plane=%1").arg(seen.inlinePlane);
                return {};
            }
        }
        const auto common = [&] {
            return QJsonObject{{QStringLiteral("view_ref"), seen.viewRef},
                               {QStringLiteral("content_ref"), seen.contentRef},
                               {QStringLiteral("state_token"), seen.token}};
        };
        if (turnIndex == 1) {
            if (toolTurn.size() <= 4)
                seen.token = text(last.payload, QStringLiteral("state_token"));
            if (toolTurn.size() == 1) {
                QJsonObject args = common();
                args.insert(QStringLiteral("preset"), QStringLiteral("top"));
                return {call(QStringLiteral("c"), kCamera, args)};
            }
            if (toolTurn.size() == 2) {
                QJsonObject args = common();
                args.insert(QStringLiteral("action"), QStringLiteral("preset"));
                args.insert(QStringLiteral("preset_id"), seen.tfPresetId);
                return {call(QStringLiteral("t"), kTransfer, args)};
            }
            if (toolTurn.size() == 3) {
                QJsonObject args = common();
                args.insert(QStringLiteral("horizons"),
                            QJsonArray{QJsonObject{{QStringLiteral("row_ref"), seen.rowRef},
                                                   {QStringLiteral("visible"), false}}});
                return {call(QStringLiteral("o"), kOverlays, args)};
            }
            if (toolTurn.size() == 4) {
                *out = QStringLiteral("camera=top tf=1 row_hidden=1");
                return {};
            }
        }
        if (turnIndex == 2) {
            if (toolTurn.size() == 1) {
                seen.token = text(last.payload, QStringLiteral("state_token"));
                *out = QStringLiteral("state confirmed");
                return {};
            }
        }
        if (turnIndex == 3) {
            if (toolTurn.size() == 1) {
                seen.token = text(last.payload, QStringLiteral("state_token"));
                return {call(QStringLiteral("cl"), kClear,
                             QJsonObject{{QStringLiteral("view_ref"), seen.viewRef},
                                         {QStringLiteral("content_ref"), seen.contentRef},
                                         {QStringLiteral("state_token"), seen.token}})}; 
            }
            if (toolTurn.size() == 2) {
                if (text(last.payload, QStringLiteral("status")) != QLatin1String("cleared"))
                    return fail(out, QStringLiteral("clear status"));
                return {call(QStringLiteral("g3"), kGet,
                             QJsonObject{{QStringLiteral("view_ref"), seen.viewRef}})};
            }
            if (toolTurn.size() == 3) {
                *out = QStringLiteral("cleared=1 camera=front tf=0 horizon=1 color=gray");
                return {};
            }
        }
        return fail(out, QStringLiteral("unexpected script turn"));
    };
    const auto runTurn = [&](const QString &message) {
        chat.sendUserText(message);
        QTRY_VERIFY_WITH_TIMEOUT(!chat.streaming(), 300000);
        QVERIFY2(errors.isEmpty(), errors.isEmpty() ? "" :
                 qPrintable(errors.first().first().toString()));
        ++turnIndex;
    };

    runTurn(QStringLiteral("find the loaded 3d seismic scene and inspect one cached pixel"));
    QVERIFY2(seen.problem.isEmpty(), qPrintable(chat.messages().last().content));
    runTurn(QStringLiteral("set a colormap, top camera, transfer preset and hide one existing horizon"));
    QVERIFY2(seen.problem.isEmpty(), qPrintable(chat.messages().last().content));
    QVERIFY(panel.isTransferFunctionEnabled());
    QCOMPARE(panel.viewport()->camera().Pitch(), 89.9f);
    QVERIFY(!panel.viewport()->isHorizonVisible(1));

    runTurn(QStringLiteral("inspect the resulting display state"));
    QVERIFY2(seen.problem.isEmpty(), qPrintable(chat.messages().last().content));

    panel.viewport()->setPresetView(seismic::SeismicCameraController::PresetView::Front);
    panel.setColorMap(seismic::Seismic3DColorMap::preset(QStringLiteral("灰度")));
    runTurn(QStringLiteral("the user took over camera and color; clear only your remaining overrides"));
    QVERIFY2(seen.problem.isEmpty(), qPrintable(chat.messages().last().content));
    QCOMPARE(panel.viewport()->camera().Pitch(), 0.0f);
    QCOMPARE(panel.colorMap().name(), QStringLiteral("灰度"));
    QVERIFY(!panel.isTransferFunctionEnabled());
    QVERIFY(panel.viewport()->isHorizonVisible(1));
    QCOMPARE(requested.size(), 3 + 4 + 1 + 3 + 4);

    QCOMPARE(model.bodies.size(), m5DeclarationExpectation.size());
    for (int bodyIndex = 0; bodyIndex < model.bodies.size(); ++bodyIndex) {
        const QJsonObject &body = model.bodies[bodyIndex];
        const QJsonArray tools = body.value(QStringLiteral("tools")).toArray();
        for (const QString &name : {kList, kGet, kInspect, kCamera, kRender, kTransfer,
                                    kOverlays, kClear})
            QCOMPARE(countName(tools, name), m5DeclarationExpectation[bodyIndex]);
        const QString serialized = QString::fromUtf8(
            QJsonDocument(body).toJson(QJsonDocument::Compact));
        QVERIFY(!serialized.contains(QStringLiteral("host_tool_bindings")));
        QVERIFY(!serialized.contains(QStringLiteral("data.sqlite")));
    }
    const QString evidence = qEnvironmentVariable("PALEO_M5_GUI_EVIDENCE_DIR");
    if (!evidence.isEmpty() && QDir().mkpath(evidence))
        panel.grab().save(QDir(evidence).filePath(QStringLiteral("m5-pi-final.png")));
}

PALEO_QTEST_QGIS_MAIN( TestM5Seismic3DPi )

#include "tst_m5_seismic3d_pi.moc"
