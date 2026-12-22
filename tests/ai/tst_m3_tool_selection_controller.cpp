// 层：测试壳
#include "../../src/ai/chat/capabilityinspectiontool.h"
#include "../../src/ai/chat/domaintools.h"
#include "../../src/ai/chat/toolselectiontools.h"
#include "../../src/catalog/datacatalog.h"
#include "../fixtures/chatsessionstoragebreaker.h"
#include "../pichattestcontroller.h"
#include "../../src/services/paleotaskservice.h"
#include "../../src/ui/ai/aicontextbar.h"
#include "../../src/ui/ai/aitoolselectionstatus.h"
#include "../../src/workflow/capabilityhost.h"
#include "../../src/workflow/chatresultstore.h"

#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

using namespace paleo::chat;

namespace {

QByteArray jsonReply(const QString &content, const QJsonArray &calls = {}) {
  QJsonObject message{{"role", "assistant"}, {"content", content}};
  if (!calls.isEmpty())
    message.insert("tool_calls", calls);
  return QJsonDocument(QJsonObject{{"choices", QJsonArray{QJsonObject{
      {"message", message}, {"finish_reason", calls.isEmpty() ? "stop" : "tool_calls"}}}}})
      .toJson(QJsonDocument::Compact);
}

class ScriptedHttpModel : public QObject {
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
          const QByteArray payload = responder ? responder(idx, body) : jsonReply(QStringLiteral("ok"));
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
                                QStringLiteral("m3-model"), QByteArrayLiteral("m3-key"), false);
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
    tasks.setMaxWorkerThreads(3);
    capability.setTaskService(&tasks);
    capability.setCallerScope(paleo::host::Caller::Agent, QStringLiteral("agent:m3-test"));
    capability.setBindingProvider([this] {
      paleo::capability::HostBinding b;
      b.catalog = &catalog;
      b.projectDir = project.path();
      b.context.documentId = QStringLiteral("m3-doc");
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
    ctx.documentId = QStringLiteral("m3-doc");
    ctx.documentEpoch = 1;
    ctx.capabilityHost = &capability;
    ctx.requireCapabilityHost = true;
    controller.toolRunner()->setContext(ctx);
    return true;
  }
};

QStringList declaredNamesFromRequest(const QJsonObject &body) {
  QStringList out;
  for (const QJsonValue &v : body.value("tools").toArray())
    out.append(v.toObject().value("function").toObject().value("name").toString());
  return out;
}

} // namespace

class TestM3ToolSelectionController : public QObject {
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

  void intraRoundImmutabilityAndMultipleSelectionsRejected() {
    // Part A (W4.2): select_tools can coexist with an already-declared read-only core tool in the same round.
    // Both execute under rev=1, and the staged snapshot activates only at the turn boundary before round 2.
    {
      HostFixture host;
      ScriptedHttpModel model;
      QVERIFY(model.open());
      model.responder = [](int idx, const QJsonObject &) {
        if (idx == 0) {
          return jsonReply(QString(), QJsonArray{
              QJsonObject{{"id", "s1"}, {"type", "function"}, {"function", QJsonObject{
                  {"name", "paleo.select_tools"},
                  {"arguments", "{\"mode\":\"add\",\"tools\":[\"paleo.asset_lineage\"]}"}}}},
              QJsonObject{{"id", "q1"}, {"type", "function"}, {"function", QJsonObject{
                  {"name", "paleo.capability_inspect"},
                  {"arguments", "{\"mode\":\"list\",\"filter\":\"tools\",\"page_size\":2}"}}}},
          });
        }
        return jsonReply(QStringLiteral("done"));
      };

      AiChatController controller;
      QVERIFY(host.bind(controller));
      m_sessions.append(controller.session().id);
      controller.setConfig(model.config());
      QSignalSpy statusSpy(&controller, &AiChatController::toolSelectionChanged);
      QSignalSpy results(&controller, &AiChatController::toolResultReady);

      controller.sendUserText(QStringLiteral("test intra-round immutability and coexistence"));
      QTRY_VERIFY_WITH_TIMEOUT(!controller.streaming(), 15000);

      QCOMPARE(model.bodies.size(), 2);
      QCOMPARE(results.size(), 2);
      QVERIFY(results.at(0).at(1).toBool());
      QVERIFY(results.at(1).at(1).toBool());
      const QStringList r1Tools = declaredNamesFromRequest(model.bodies[0]);
      QCOMPARE(r1Tools, QStringList({QStringLiteral("paleo.capability_inspect"), QStringLiteral("paleo.read_result"),
                                     QStringLiteral("paleo.select_tools"), QStringLiteral("paleo.query_project")}));
      const QStringList r2Tools = declaredNamesFromRequest(model.bodies[1]);
      QVERIFY(r2Tools.contains(QStringLiteral("paleo.asset_lineage")));
      QCOMPARE(controller.activeToolSnapshot().revision, quint64(2));
      QVERIFY(!statusSpy.isEmpty());
    }

    // Part B (W4.1): multiple select_tools calls in the same assistant response reject the WHOLE frame pre-dispatch.
    {
      HostFixture host;
      ScriptedHttpModel model;
      QVERIFY(model.open());
      model.responder = [](int, const QJsonObject &) {
        return jsonReply(QString(), QJsonArray{
            QJsonObject{{"id", "s1"}, {"type", "function"}, {"function", QJsonObject{
                {"name", "paleo.select_tools"},
                {"arguments", "{\"mode\":\"add\",\"tools\":[\"paleo.asset_lineage\"]}"}}}},
            QJsonObject{{"id", "s2"}, {"type", "function"}, {"function", QJsonObject{
                {"name", "paleo.select_tools"},
                {"arguments", "{\"mode\":\"add\",\"tools\":[\"paleo.python_environment\"]}"}}}},
        });
      };

      AiChatController controller;
      QVERIFY(host.bind(controller));
      m_sessions.append(controller.session().id);
      controller.setConfig(model.config());
      QSignalSpy started(&controller, &AiChatController::toolExecutionStarted);
      QSignalSpy errors(&controller, &AiChatController::errorOccurred);

      controller.sendUserText(QStringLiteral("reject multiple select_tools in same response"));
      QTRY_VERIFY_WITH_TIMEOUT(!controller.streaming(), 15000);

      QCOMPARE(model.bodies.size(), 1);
      QCOMPARE(started.size(), 0);
      QCOMPARE(controller.activeToolSnapshot().revision, quint64(1));
      QVERIFY(!errors.isEmpty());
      QVERIFY(errors.first().first().toString().contains(QLatin1String("multiple_selections_in_tool_group")));
    }

    // Part C (W4.1): calling an undeclared tool in the same assistant response as select_tools
    // rejects the whole frame pre-dispatch (tool_not_declared), with zero execution or activation.
    {
      HostFixture host;
      ScriptedHttpModel model;
      QVERIFY(model.open());
      model.responder = [](int, const QJsonObject &) {
        return jsonReply(QString(), QJsonArray{
            QJsonObject{{"id", "s1"}, {"type", "function"}, {"function", QJsonObject{
                {"name", "paleo.select_tools"},
                {"arguments", "{\"mode\":\"add\",\"tools\":[\"paleo.asset_lineage\"]}"}}}},
            QJsonObject{{"id", "c3"}, {"type", "function"}, {"function", QJsonObject{
                {"name", "paleo.asset_lineage"},
                {"arguments", "{\"asset\":\"nonexistent\"}"}}}},
        });
      };

      AiChatController controller;
      QVERIFY(host.bind(controller));
      m_sessions.append(controller.session().id);
      controller.setConfig(model.config());
      QSignalSpy started(&controller, &AiChatController::toolExecutionStarted);
      QSignalSpy errors(&controller, &AiChatController::errorOccurred);

      controller.sendUserText(QStringLiteral("reject undeclared tool in same response"));
      QTRY_VERIFY_WITH_TIMEOUT(!controller.streaming(), 15000);

      QCOMPARE(model.bodies.size(), 1);
      QCOMPARE(started.size(), 0);
      QCOMPARE(controller.activeToolSnapshot().revision, quint64(1));
      QVERIFY(!errors.isEmpty());
      QVERIFY(errors.first().first().toString().contains(QLatin1String("tool_not_declared")));
    }
  }

  void revokedReadinessAtCommitTimeFallsBackWithoutActivation() {
    HostFixture host;
    ScriptedHttpModel model;
    QVERIFY(model.open());
    bool allowLineage = true;
    AiChatController controller;
    QVERIFY(host.bind(controller));
    AiChatToolContext ctx;
    ctx.catalog = &host.catalog;
    ctx.projectDir = host.project.path();
    ctx.documentId = QStringLiteral("m3-doc");
    ctx.documentEpoch = 1;
    ctx.capabilityHost = &host.capability;
    ctx.requireCapabilityHost = true;
    ctx.runtimeReadiness = [&allowLineage](const QString &toolName, const QJsonObject &, bool) -> QString {
      if (!allowLineage && toolName == QLatin1String("paleo.asset_lineage"))
        return QStringLiteral("runtime_revoked");
      return {};
    };
    controller.toolRunner()->setContext(ctx);
    m_sessions.append(controller.session().id);
    controller.setConfig(model.config());

    connect(&controller, &AiChatController::toolResultReady, &controller,
            [&](const ChatToolCall &call, bool ok, const QString &) {
              if (ok && call.name == QLatin1String("paleo.select_tools"))
                allowLineage = false;
            });

    model.responder = [](int idx, const QJsonObject &) {
      if (idx == 0) {
        return jsonReply(QString(), QJsonArray{QJsonObject{
            {"id", "s1"}, {"type", "function"}, {"function", QJsonObject{
                {"name", "paleo.select_tools"},
                {"arguments", "{\"mode\":\"add\",\"tools\":[\"paleo.asset_lineage\"]}"}}}}});
      }
      return jsonReply(QStringLiteral("fallback ok"));
    };

    controller.sendUserText(QStringLiteral("test commit-time readiness check"));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.streaming(), 15000);
    QCOMPARE(model.bodies.size(), 2);
    const QStringList r2Tools = declaredNamesFromRequest(model.bodies[1]);
    // Because runtimeReadiness revoked paleo.asset_lineage before turn boundary, commit-time verification rejected it!
    QVERIFY(!r2Tools.contains(QStringLiteral("paleo.asset_lineage")));
    QCOMPARE(controller.toolSelectionStatus().lastCode, QStringLiteral("tool_became_unavailable"));
  }

  void selectToolsDoesNotBypassHostPermissionsAndUiFormatterIsPure() {
    AiChatToolRunner unhosted;
    AiChatToolContext c;
    c.requireCapabilityHost = true;
    unhosted.setContext(c);
    QCOMPARE(unhosted.readiness(QStringLiteral("paleo.asset_lineage"), {}, false).code,
             QStringLiteral("host_unavailable"));

    ToolSelectionStatus idle;
    idle.availableCount = 12;
    idle.lastCode = QStringLiteral("ok");
    QVERIFY(AiToolSelectionStatus::formatSummary(idle).isEmpty());

    ToolSelectionStatus st;
    st.revision = 2;
    st.activeCount = 5;
    st.availableCount = 12;
    st.declarationBytes = 10240;
    st.declarationLimit = 131072;
    st.switching = false;
    st.lastCode = QStringLiteral("ok");
    const QString text = AiToolSelectionStatus::formatSummary(st);
    QVERIFY(text.contains(QStringLiteral("r2")));
    QVERIFY(text.contains(QStringLiteral("5/12")));

    AiContextBar bar;
    bar.setToolSelectionNote(text);
  }

  void saveFailureAfterSelectToolsPreventsActivation() {
    ChatSessionStorageBreaker breaker;
    HostFixture host;
    ScriptedHttpModel model;
    QVERIFY(model.open());
    model.responder = [](int idx, const QJsonObject &) {
      if (idx == 0) {
        return jsonReply(QString(), QJsonArray{QJsonObject{
            {"id", "s1"}, {"type", "function"}, {"function", QJsonObject{
                {"name", "paleo.select_tools"},
                {"arguments", "{\"mode\":\"add\",\"tools\":[\"paleo.asset_lineage\"]}"}}}}});
      }
      return jsonReply(QStringLiteral("unexpected continuation"));
    };

    AiChatController controller;
    QVERIFY(host.bind(controller));
    m_sessions.append(controller.session().id);
    controller.setConfig(model.config());
    bool engaged = false;
    connect(&controller, &AiChatController::toolExecutionStarted, this, [&](const ChatToolCall &call) {
      if (!engaged && call.name == QLatin1String("paleo.select_tools")) {
        engaged = true;
        QVERIFY(breaker.engage(controller.session().id));
      }
    });
    const auto restore = qScopeGuard([&] { breaker.restore(); });
    Q_UNUSED(restore)
    QSignalSpy errors(&controller, &AiChatController::errorOccurred);

    controller.sendUserText(QStringLiteral("select tools then fail session save"));
    QTRY_VERIFY_WITH_TIMEOUT(!controller.streaming(), 15000);

    QVERIFY(engaged);
    QCOMPARE(model.bodies.size(), 1);
    QCOMPARE(controller.activeToolSnapshot().revision, quint64(1));
    QCOMPARE(controller.toolSelectionStatus().lastCode, QStringLiteral("session_save_failed"));
    QVERIFY(!errors.isEmpty());
    QVERIFY(breaker.restore());
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_MAIN(TestM3ToolSelectionController)
#include "tst_m3_tool_selection_controller.moc"
