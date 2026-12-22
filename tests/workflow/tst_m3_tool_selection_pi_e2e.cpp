// 层：测试壳
#include "../../src/ai/chat/capabilityinspectiontool.h"
#include "../../src/ai/chat/chatsessionarchive.h"
#include "../../src/ai/chat/domaintools.h"
#include "../../src/ai/chat/toolselectiontools.h"
#include "../../src/catalog/datacatalog.h"
#include "../../src/services/paleotaskservice.h"
#include "../../src/services/piruntime.h"
#include "../../src/workflow/aichatcontroller.h"
#include "../../src/workflow/capabilityhost.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>
#include <thread>

namespace {

QByteArray jsonReply(const QString &content, const QJsonArray &calls = {}) {
  QJsonObject message{{"role", "assistant"}, {"content", content}};
  if (!calls.isEmpty())
    message.insert("tool_calls", calls);
  return QJsonDocument(QJsonObject{{"choices", QJsonArray{QJsonObject{
      {"message", message}, {"finish_reason", calls.isEmpty() ? "stop" : "tool_calls"}}}}})
      .toJson(QJsonDocument::Compact);
}

class E2eModel : public QObject {
public:
  QTcpServer server;
  QVector<QJsonObject> bodies;
  std::function<QByteArray(int index, const QJsonObject &body)> responder;

  bool open() {
    connect(&server, &QTcpServer::newConnection, this, [this] {
      while (auto *socket = server.nextPendingConnection()) {
        auto buf = std::make_shared<QByteArray>();
        auto done = std::make_shared<bool>(false);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buf, done] {
          if (*done) return;
          buf->append(socket->read(2 * 1024 * 1024));
          const int hdr = buf->indexOf("\r\n\r\n");
          if (hdr < 0) return;
          const int len = QString::fromUtf8(buf->left(hdr))
                              .section("Content-Length:", 1, 1, QString::SectionCaseInsensitiveSeps)
                              .section('\r', 0, 0).trimmed().toInt();
          if (buf->size() < hdr + 4 + len) return;
          *done = true;
          const QJsonObject body = QJsonDocument::fromJson(buf->mid(hdr + 4, len)).object();
          const int idx = int(bodies.size());
          bodies.append(body);
          const QByteArray payload = responder(idx, body);
          socket->write("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: " +
                        QByteArray::number(payload.size()) + "\r\nConnection: close\r\n\r\n" + payload);
          socket->disconnectFromHost();
        });
      }
    });
    return server.listen(QHostAddress::LocalHost, 0);
  }
  LlmConfig config() const {
    return LlmConfig::fromParts(QUrl(QString("http://127.0.0.1:%1/v1").arg(server.serverPort())),
                                QStringLiteral("m3-e2e"), QByteArrayLiteral("m3-key"), false);
  }
};

struct HostFixture {
  QTemporaryDir project;
  DataCatalog catalog;
  PaleoTaskService tasks;
  paleo::capability::CapabilityHost capability{paleo::capability::NativeAdapterFactory{}, nullptr};
  ~HostFixture() { tasks.shutdown(10000, true); }

  bool bind(AiChatController &controller) {
    if (!catalog.open(project.path())) return false;
    CatalogEntity well;
    well.id = QStringLiteral("well-m3");
    well.entityType = QStringLiteral("well");
    well.name = QStringLiteral("W-M3");
    well.td = 2400.0;
    if (!catalog.addEntity(well)) return false;

    CatalogAsset asset;
    asset.id = QStringLiteral("ast-m3");
    asset.type = QStringLiteral("well_log");
    asset.displayName = QStringLiteral("W-M3_RAW.las");
    asset.format = QStringLiteral("las");
    if (!catalog.addAsset(asset)) return false;

    CatalogVersion version;
    version.id = QStringLiteral("ver-m3-raw");
    version.assetId = asset.id;
    version.stage = QStringLiteral("RAW");
    version.versionNumber = 1;
    version.path = QStringLiteral("RAW/ast-m3/ver-m3-raw/W-M3_RAW.las");
    version.fileName = QStringLiteral("W-M3_RAW.las");
    if (!catalog.addVersion(version)) return false;

    tasks.setMaxWorkerThreads(3);
    capability.setTaskService(&tasks);
    capability.setCallerScope(paleo::host::Caller::Agent, QStringLiteral("agent:m3-e2e"));
    capability.setBindingProvider([this] {
      paleo::capability::HostBinding b;
      b.catalog = &catalog;
      b.projectDir = project.path();
      b.context.documentId = QStringLiteral("doc-m3-e2e");
      b.context.epoch = 1;
      b.context.open = true;
      b.context.persistentIdentity = true;
      b.context.readOnly = true;
      b.context.allowedEffects = paleo::host::Read;
      return b;
    });
    controller.toolRunner()->setTaskService(&tasks);
    AiChatToolContext ctx;
    ctx.catalog = &catalog;
    ctx.projectDir = project.path();
    ctx.documentId = QStringLiteral("doc-m3-e2e");
    ctx.documentEpoch = 1;
    ctx.capabilityHost = &capability;
    ctx.requireCapabilityHost = true;
    controller.toolRunner()->setContext(ctx);
    return true;
  }
};

QStringList declaredNames(const QJsonObject &body) {
  QStringList out;
  for (const QJsonValue &v : body.value("tools").toArray())
    out.append(v.toObject().value("function").toObject().value("name").toString());
  return out;
}

bool copyDirRecursive(const QString &src, const QString &dst) {
  QDir d(src);
  if (!d.exists()) return false;
  if (!QDir().mkpath(dst)) return false;
  for (const QFileInfo &info : d.entryInfoList(QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot)) {
    const QString target = dst + QLatin1Char('/') + info.fileName();
    if (info.isDir()) {
      if (!copyDirRecursive(info.absoluteFilePath(), target)) return false;
    } else {
      if (!QFile::copy(info.absoluteFilePath(), target)) return false;
    }
  }
  return true;
}

} // namespace

class TestM3ToolSelectionPiE2e : public QObject {
  Q_OBJECT
  QStringList m_sessions;

private slots:
  void initTestCase() { QStandardPaths::setTestModeEnabled(true); }
  void cleanupTestCase() {
    for (const QString &id : m_sessions) {
      QString err;
      ChatSessionStore::remove(id, &err);
    }
  }

  void singleTurnRealPiDiscoverSelectAndExecuteLineageTool() {
    HostFixture host;
    E2eModel model;
    QVERIFY(model.open());

    // Real 4-round flow in ONE user turn (zero forged user messages):
    //   Round 1: core only -> call paleo.capability_inspect (list tools)
    //   Round 2: core only -> call paleo.select_tools (add paleo.asset_lineage)
    //   Round 3: rev=2 now includes paleo.asset_lineage -> call paleo.asset_lineage
    //   Round 4: final中文回答
    model.responder = [](int idx, const QJsonObject &) {
      if (idx == 0) {
        return jsonReply(QString(), QJsonArray{QJsonObject{
            {"id", "inspect_1"}, {"type", "function"}, {"function", QJsonObject{
                {"name", "paleo.capability_inspect"},
                {"arguments", "{\"mode\":\"list\",\"filter\":\"tools\",\"query\":\"asset_lineage\"}"}}}}});
      }
      if (idx == 1) {
        return jsonReply(QString(), QJsonArray{QJsonObject{
            {"id", "select_2"}, {"type", "function"}, {"function", QJsonObject{
                {"name", "paleo.select_tools"},
                {"arguments", "{\"mode\":\"add\",\"tools\":[\"paleo.asset_lineage\"]}"}}}}});
      }
      if (idx == 2) {
        return jsonReply(QString(), QJsonArray{QJsonObject{
            {"id", "lineage_3"}, {"type", "function"}, {"function", QJsonObject{
                {"name", "paleo.asset_lineage"},
                {"arguments", "{\"asset\":\"ast-m3\"}"}}}}});
      }
      return jsonReply(QStringLiteral("已完成血缘核查：ver-m3-raw（W-M3_RAW.las）。"));
    };

    AiChatController controller;
    const QString envRoot = qEnvironmentVariable("PALEO_TEST_PI_NATIVE_ROOT");
    const QString envSha = qEnvironmentVariable("PALEO_TEST_PI_NATIVE_SHA256");
    if (!envRoot.isEmpty() && !envSha.isEmpty())
      controller.setPiRuntime({true, envRoot, envSha});

    QVERIFY(host.bind(controller));
    m_sessions.append(controller.session().id);
    controller.setConfig(model.config());

    QSignalSpy errors(&controller, &AiChatController::errorOccurred);
    controller.sendUserText(QStringLiteral("请先发现可用工具，按需启用血缘工具后查询 ver-m3-raw 血缘。"));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.streaming(), 30000);
    QVERIFY2(errors.isEmpty(), qPrintable(errors.isEmpty() ? QString() : errors.first().first().toString()));

    QCOMPARE(model.bodies.size(), 4);
    // Round 1 & Round 2: ONLY core tools (capability_inspect, read_result, select_tools, query_project)
    const QStringList coreExpected{QStringLiteral("paleo.capability_inspect"), QStringLiteral("paleo.read_result"),
                                   QStringLiteral("paleo.select_tools"), QStringLiteral("paleo.query_project")};
    QCOMPARE(declaredNames(model.bodies[0]), coreExpected);
    QCOMPARE(declaredNames(model.bodies[1]), coreExpected);

    // Round 3 & Round 4: paleo.asset_lineage declared cleanly after Pi turn_boundary switch!
    const QStringList r3Declared = declaredNames(model.bodies[2]);
    QVERIFY(r3Declared.contains(QStringLiteral("paleo.asset_lineage")));

    // Zero fake user messages injected anywhere in the turn!
    int userCount = 0;
    for (const QJsonValue &msg : model.bodies[3].value("messages").toArray()) {
      if (msg.toObject().value("role").toString() == QLatin1String("user"))
        ++userCount;
    }
    QCOMPARE(userCount, 1);

    // Real snapshot committed rev=2 & final assistant reply delivered
    QCOMPARE(controller.activeToolSnapshot().revision, quint64(2));
    QVERIFY(controller.messages().last().role == ChatRole::Assistant);
    QVERIFY(controller.messages().last().content.contains(QStringLiteral("ver-m3-raw")));

    // Verify tool_result for lineage actually returned ver-m3-raw / W-M3_RAW.las from real DataCatalog
    bool foundLineageResult = false;
    for (const ChatMessage &m : controller.messages()) {
      if (m.role == ChatRole::Tool && m.content.contains(QStringLiteral("W-M3_RAW.las")))
        foundLineageResult = true;
    }
    QVERIFY(foundLineageResult);
  }

  void relocatedPiInstallTreePassesRuntimeInspection() {
    const auto cfg = paleo::pi::bundledRuntime();
    const QString envRoot = qEnvironmentVariable("PALEO_TEST_PI_NATIVE_ROOT");
    const QString envSha = qEnvironmentVariable("PALEO_TEST_PI_NATIVE_SHA256");
    const paleo::pi::RuntimeConfig src = (!envRoot.isEmpty() && !envSha.isEmpty())
        ? paleo::pi::RuntimeConfig{true, envRoot, envSha} : cfg;
    if (!src.enabled || src.root.isEmpty())
      QSKIP("No bundled/native Pi runtime root to relocate");

    QTemporaryDir relocated;
    QVERIFY(relocated.isValid());
    const QString copyRoot = relocated.path() + QStringLiteral("/relocated-pi");
    QVERIFY(copyDirRecursive(src.root, copyRoot));
    paleo::pi::RuntimeInspection verified;
    std::thread worker([&] {
      verified = paleo::pi::inspectRuntime({true, copyRoot, src.manifestSha256});
    });
    worker.join();
    QVERIFY2(verified.ok(), qPrintable(verified.code));
    QCOMPARE(verified.runtime->root(), QFileInfo(copyRoot).canonicalFilePath());
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_GUILESS_MAIN(TestM3ToolSelectionPiE2e)
#include "tst_m3_tool_selection_pi_e2e.moc"
