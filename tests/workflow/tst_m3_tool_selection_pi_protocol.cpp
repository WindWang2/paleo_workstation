// 层：测试壳
#include "../../src/ai/chat/capabilityinspectiontool.h"
#include "../../src/ai/chat/domaintools.h"
#include "../../src/ai/chat/toolselectiontools.h"
#include "../../src/services/paleotaskservice.h"
#include "../../src/services/piconversation.h"
#include "../../src/services/piprotocol.h"
#include "../../src/services/piruntime.h"
#include "../../src/workflow/chattoolselection.h"
#include "../../src/workflow/pichatbridge.h"

#include <QCoreApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QThread>
#include <QUuid>
#include <QtTest>

using namespace paleo::pi;
using namespace paleo::chat;

namespace {

RuntimeConfig nativePiConfig() {
  const QString envRoot = qEnvironmentVariable("PALEO_TEST_PI_NATIVE_ROOT");
  const QString envSha = qEnvironmentVariable("PALEO_TEST_PI_NATIVE_SHA256");
  if (!envRoot.isEmpty() && !envSha.isEmpty())
    return {true, envRoot, envSha};
  return bundledRuntime();
}

QByteArray makeFrame(const QString &protocol, const QString &type, const QString &session,
                     const QString &gen, const QString &turn, const QString &nonce,
                     quint64 seq, const QJsonObject &payload) {
  const QJsonObject obj{{"protocol", protocol}, {"type", type}, {"sessionId", session},
                        {"generation", gen}, {"turnId", turn}, {"nonce", nonce},
                        {"sequence", QString::number(seq)}, {"payload", payload}};
  return encodeFrame(obj);
}

bool readNextFrame(QProcess &proc, QByteArray &buf, QJsonObject *out, int timeoutMs = 6000) {
  QElapsedTimer timer;
  timer.start();
  while (timer.elapsed() < timeoutMs) {
    bool complete = false;
    QString err;
    QJsonObject frame;
    if (!takeFrame(buf, frame, complete, err))
      return false;
    if (complete) {
      if (out) *out = frame;
      return true;
    }
    if (!proc.bytesAvailable()) {
      if (!proc.waitForReadyRead(qMax(50, timeoutMs - int(timer.elapsed())))) {
        if (proc.state() == QProcess::NotRunning && !proc.bytesAvailable())
          return false;
      }
    }
    buf += proc.readAllStandardOutput();
  }
  return false;
}

QVector<AiToolSpec> sampleSpecs(bool extra = false) {
  QVector<AiToolSpec> out;
  for (const AiToolSpec &s : builtinAiToolSpecs()) {
    if (s.name == QLatin1String(kCapabilityInspectTool) ||
        s.name == QLatin1String("paleo.read_result") ||
        s.name == QLatin1String(kSelectToolsTool) ||
        (extra && s.name == QLatin1String("paleo.asset_lineage"))) {
      out.append(s);
    }
  }
  return out;
}

ToolDeclarationSnapshot makeSnapshot(quint64 revision, const QVector<AiToolSpec> &specs) {
  ToolDeclarationSnapshot snap;
  snap.revision = revision;
  qsizetype wire = 0;
  for (const AiToolSpec &s : specs) {
    ToolWireEntry entry;
    if (!wireEntryFromSpec(s, &entry))
      return {};
    wire += entry.wireBytes;
    snap.entries.append(std::move(entry));
  }
  snap.wireBytes = wire;
  snap.declarationBytes = toolDeclarationBytes(specs);
  snap.digest = computeToolSnapshotDigest(revision, snap.entries);
  return snap;
}

} // namespace

class TestM3ToolSelectionPiProtocol : public QObject {
  Q_OBJECT
private slots:
  void v2CrossLanguageSha256ParityAndBoundarySwitch() {
    const auto cfg = nativePiConfig();
    const auto inspected = inspectRuntime(cfg);
    if (!inspected.ok())
      QSKIP("Bundled/native Pi runtime not present");
    const auto &rt = *inspected.runtime;

    QTemporaryDir work;
    QVERIFY(work.isValid());
    QProcess proc;
    proc.setWorkingDirectory(work.path());
    proc.setProcessChannelMode(QProcess::SeparateChannels);
    proc.start(rt.nodeProgram(), {"--no-addons", "--disable-proto=throw", "--no-warnings", rt.entryPoint()});
    QVERIFY2(proc.waitForStarted(3000), qPrintable(proc.errorString()));
    auto cleanup = qScopeGuard([&] {
      if (proc.state() != QProcess::NotRunning) { proc.kill(); proc.waitForFinished(2000); }
    });

    const QString proto = QLatin1String(ConversationProtocolV2);
    const QString sid = QStringLiteral("m3-proto-v2");
    const QString gen = QStringLiteral("1");
    const QString turn = QStringLiteral("t1");
    const QString nonce = QString(32, QLatin1Char('a'));
    quint64 seq = 0;
    QByteArray buf;
    auto sendHost = [&](const QString &type, const QJsonObject &payload) {
      proc.write(makeFrame(proto, type, sid, gen, turn, nonce, ++seq, payload));
      proc.waitForBytesWritten(2000);
    };
    auto recvPeer = [&](QJsonObject &frame) { return readNextFrame(proc, buf, &frame, 8000); };

    sendHost("open", {{"toolSelection", "snapshot-v1"}});
    QJsonObject frame;
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("opened"));
    QCOMPARE(frame.value("payload").toObject().value("toolSelection").toString(), QStringLiteral("snapshot-v1"));

    // Snapshot rev 1 (contains non-ASCII UTF-8 Chinese descriptions — verifies UTF-8 LE preimage match)
    const auto rev1 = makeSnapshot(1, sampleSpecs(false));
    QVERIFY(rev1.isValid());
    sendHost("snapshot_begin", {{"revision", "1"}, {"count", int(rev1.entries.size())}, {"digest", rev1.digest}});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("snapshot_ready"));

    for (int i = 0; i < rev1.entries.size(); ++i) {
      const auto &e = rev1.entries[i];
      sendHost("tool_definition", {{"revision", "1"}, {"index", i}, {"name", e.name},
                                   {"description", e.description},
                                   {"parametersJson", QString::fromUtf8(e.parametersJson)}});
      QVERIFY(recvPeer(frame));
      QCOMPARE(frame.value("type").toString(), QStringLiteral("configured"));
      QCOMPARE(frame.value("payload").toObject().value("name").toString(), e.name);
    }

    sendHost("snapshot_commit", {{"revision", "1"}, {"count", int(rev1.entries.size())}, {"digest", rev1.digest}});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("snapshot_ack"));
    QCOMPARE(frame.value("payload").toObject().value("digest").toString(), rev1.digest);

    // Start conversation -> round 1 model_request carries rev 1 digest
    sendHost("start", {{"revision", "1"}, {"digest", rev1.digest}});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("model_request"));
    QCOMPARE(frame.value("payload").toObject().value("round").toString(), QStringLiteral("1"));
    QCOMPARE(frame.value("payload").toObject().value("revision").toString(), QStringLiteral("1"));
    QCOMPARE(frame.value("payload").toObject().value("digest").toString(), rev1.digest);

    // Round 1 requests select_tools call -> Pi requests tool -> return tool_result -> Pi emits turn_boundary
    sendHost("model_call", {{"round", "1"}, {"callId", "call_1"}, {"name", "paleo.select_tools"},
                            {"argumentsJson", "{\"mode\":\"add\",\"tools\":[\"paleo.asset_lineage\"]}"}});
    sendHost("model_end", {{"round", "1"}, {"reason", "tool_calls"}});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("tool_request"));
    sendHost("tool_result", {{"round", "1"}, {"callId", "call_1"}, {"ok", true}, {"content", "{\"ok\":true}"}});

    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("turn_boundary"));
    QCOMPARE(frame.value("payload").toObject().value("activeRevision").toString(), QStringLiteral("1"));

    // Boundary switch to rev 2
    const auto rev2 = makeSnapshot(2, sampleSpecs(true));
    sendHost("snapshot_begin", {{"revision", "2"}, {"count", int(rev2.entries.size())}, {"digest", rev2.digest}});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("snapshot_ready"));
    for (int i = 0; i < rev2.entries.size(); ++i) {
      const auto &e = rev2.entries[i];
      sendHost("tool_definition", {{"revision", "2"}, {"index", i}, {"name", e.name},
                                   {"description", e.description},
                                   {"parametersJson", QString::fromUtf8(e.parametersJson)}});
      QVERIFY(recvPeer(frame));
      QCOMPARE(frame.value("type").toString(), QStringLiteral("configured"));
    }
    sendHost("snapshot_commit", {{"revision", "2"}, {"count", int(rev2.entries.size())}, {"digest", rev2.digest}});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("snapshot_ack"));

    // Round 2 model_request must now carry rev 2 digest!
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("model_request"));
    QCOMPARE(frame.value("payload").toObject().value("round").toString(), QStringLiteral("2"));
    QCOMPARE(frame.value("payload").toObject().value("revision").toString(), QStringLiteral("2"));
    QCOMPARE(frame.value("payload").toObject().value("digest").toString(), rev2.digest);

    // Finish turn cleanly
    sendHost("model_delta", {{"round", "2"}, {"text", "done"}});
    sendHost("model_end", {{"round", "2"}, {"reason", "stop"}});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("idle"));
    QCOMPARE(frame.value("payload").toObject().value("code").toString(), QStringLiteral("ok"));
    sendHost("close", {});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("closed"));
    QVERIFY(proc.waitForFinished(3000));
    QCOMPARE(proc.exitCode(), 0);
  }

  void corruptedDigestAtBoundaryRejectsAndNeverEmitsModelRequest() {
    const auto cfg = nativePiConfig();
    const auto inspected = inspectRuntime(cfg);
    if (!inspected.ok())
      QSKIP("Bundled/native Pi runtime not present");
    const auto &rt = *inspected.runtime;

    QTemporaryDir work;
    QVERIFY(work.isValid());
    QProcess proc;
    proc.setWorkingDirectory(work.path());
    proc.setProcessChannelMode(QProcess::SeparateChannels);
    proc.start(rt.nodeProgram(), {"--no-addons", "--disable-proto=throw", "--no-warnings", rt.entryPoint()});
    QVERIFY(proc.waitForStarted(3000));
    auto cleanup = qScopeGuard([&] {
      if (proc.state() != QProcess::NotRunning) { proc.kill(); proc.waitForFinished(2000); }
    });

    const QString proto = QLatin1String(ConversationProtocolV2);
    const QString sid = QStringLiteral("m3-proto-reject");
    const QString gen = QStringLiteral("1");
    const QString turn = QStringLiteral("t1");
    const QString nonce = QString(32, QLatin1Char('b'));
    quint64 seq = 0;
    QByteArray buf;
    auto sendHost = [&](const QString &type, const QJsonObject &payload) {
      proc.write(makeFrame(proto, type, sid, gen, turn, nonce, ++seq, payload));
      proc.waitForBytesWritten(2000);
    };
    auto recvPeer = [&](QJsonObject &frame) { return readNextFrame(proc, buf, &frame, 8000); };

    sendHost("open", {{"toolSelection", "snapshot-v1"}});
    QJsonObject frame;
    QVERIFY(recvPeer(frame));

    const auto rev1 = makeSnapshot(1, sampleSpecs(false));
    sendHost("snapshot_begin", {{"revision", "1"}, {"count", int(rev1.entries.size())}, {"digest", rev1.digest}});
    QVERIFY(recvPeer(frame));
    for (int i = 0; i < rev1.entries.size(); ++i) {
      const auto &e = rev1.entries[i];
      sendHost("tool_definition", {{"revision", "1"}, {"index", i}, {"name", e.name},
                                   {"description", e.description},
                                   {"parametersJson", QString::fromUtf8(e.parametersJson)}});
      QVERIFY(recvPeer(frame));
    }
    sendHost("snapshot_commit", {{"revision", "1"}, {"count", int(rev1.entries.size())}, {"digest", rev1.digest}});
    QVERIFY(recvPeer(frame));
    sendHost("start", {{"revision", "1"}, {"digest", rev1.digest}});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("model_request"));

    sendHost("model_call", {{"round", "1"}, {"callId", "c1"}, {"name", "paleo.read_result"},
                            {"argumentsJson", "{\"result_ref\":\"r\"}"}});
    sendHost("model_end", {{"round", "1"}, {"reason", "tool_calls"}});
    QVERIFY(recvPeer(frame));
    sendHost("tool_result", {{"round", "1"}, {"callId", "c1"}, {"ok", true}, {"content", "{}"}});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("turn_boundary"));

    // Send corrupted digest at boundary (commit digest matches header, differs from JS SHA-256)
    const auto rev2 = makeSnapshot(2, sampleSpecs(true));
    const QString bogus = QString(64, QLatin1Char('f'));
    sendHost("snapshot_begin", {{"revision", "2"}, {"count", int(rev2.entries.size())}, {"digest", bogus}});
    QVERIFY(recvPeer(frame));
    for (int i = 0; i < rev2.entries.size(); ++i) {
      const auto &e = rev2.entries[i];
      sendHost("tool_definition", {{"revision", "2"}, {"index", i}, {"name", e.name},
                                   {"description", e.description},
                                   {"parametersJson", QString::fromUtf8(e.parametersJson)}});
      QVERIFY(recvPeer(frame));
    }
    sendHost("snapshot_commit", {{"revision", "2"}, {"count", int(rev2.entries.size())}, {"digest", bogus}});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("snapshot_reject"));
    QCOMPARE(frame.value("payload").toObject().value("code").toString(), QStringLiteral("pi_snapshot_digest_mismatch"));

    // streamFn must guard abort/snapshotFailed so NO model_request is emitted before idle
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("idle"));
    QCOMPARE(frame.value("payload").toObject().value("code").toString(), QStringLiteral("error"));
    sendHost("close", {});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("closed"));
    QVERIFY(proc.waitForFinished(3000));
    QCOMPARE(proc.exitCode(), 0);
  }

  void v1StaticCompatibilityPathRemainsIntact() {
    const auto cfg = nativePiConfig();
    const auto inspected = inspectRuntime(cfg);
    if (!inspected.ok())
      QSKIP("Bundled/native Pi runtime not present");
    const auto &rt = *inspected.runtime;

    QTemporaryDir work;
    QVERIFY(work.isValid());
    QProcess proc;
    proc.setWorkingDirectory(work.path());
    proc.setProcessChannelMode(QProcess::SeparateChannels);
    proc.start(rt.nodeProgram(), {"--no-addons", "--disable-proto=throw", "--no-warnings", rt.entryPoint()});
    QVERIFY(proc.waitForStarted(3000));
    auto cleanup = qScopeGuard([&] {
      if (proc.state() != QProcess::NotRunning) { proc.kill(); proc.waitForFinished(2000); }
    });

    const QString proto = QLatin1String(ConversationProtocolV1);
    const QString sid = QStringLiteral("m3-proto-v1");
    const QString gen = QStringLiteral("1");
    const QString turn = QStringLiteral("t1");
    const QString nonce = QString(32, QLatin1Char('c'));
    quint64 seq = 0;
    QByteArray buf;
    auto sendHost = [&](const QString &type, const QJsonObject &payload) {
      proc.write(makeFrame(proto, type, sid, gen, turn, nonce, ++seq, payload));
      proc.waitForBytesWritten(2000);
    };
    auto recvPeer = [&](QJsonObject &frame) { return readNextFrame(proc, buf, &frame, 8000); };

    sendHost("open", {});
    QJsonObject frame;
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("opened"));
    QVERIFY(!frame.value("payload").toObject().contains(QStringLiteral("toolSelection")));
    sendHost("tool_definition", {{"name", "paleo.read_result"}, {"description", "read"},
                                 {"parametersJson", "{\"type\":\"object\"}"}});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("configured"));
    sendHost("start", {});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("model_request"));
    QCOMPARE(frame.value("payload").toObject().keys(), QStringList{QStringLiteral("round")});
    sendHost("model_delta", {{"round", "1"}, {"text", "v1 ok"}});
    sendHost("model_end", {{"round", "1"}, {"reason", "stop"}});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("idle"));
    QCOMPARE(frame.value("payload").toObject().value("code").toString(), QStringLiteral("ok"));
    sendHost("close", {});
    QVERIFY(recvPeer(frame));
    QCOMPARE(frame.value("type").toString(), QStringLiteral("closed"));
    QVERIFY(proc.waitForFinished(3000));
    QCOMPARE(proc.exitCode(), 0);
  }

  void bridgeRejectsMismatchedModelRequestSnapshotDigest() {
    PaleoTaskService tasks;
    tasks.setMaxWorkerThreads(3);
    PiChatBridge bridge;
    bridge.setWorkerDriver([](PaleoTask *task, const std::shared_ptr<ConversationChannel> &ch,
                              const std::function<void()> &notify) -> QString {
      QByteArray buf;
      quint64 seq = 0;
      auto peer = [&](const QString &type, const QJsonObject &p) {
        bool n = false;
        const bool ok = ch->acceptPeer({{"protocol", QLatin1String(ConversationProtocol)},
                                        {"type", type},
                                        {"sessionId", ch->identity().sessionId},
                                        {"generation", ch->identity().generation},
                                        {"turnId", ch->identity().turnId},
                                        {"nonce", ch->identity().nonce},
                                        {"sequence", QString::number(++seq)},
                                        {"payload", p}},
                                       n);
        if (ok && n && notify) notify();
        return ok;
      };
      bool closed = false;
      QString rev = QStringLiteral("1");
      QString digest;
      while (!closed) {
        if (task->cancelRequested() || ch->stopReason()) {
          peer("idle", {{"code", ch->stopReason() == 1 ? "cancelled" : "interrupted"}});
        }
        buf += ch->takeOutgoing();
        QJsonObject frame;
        bool complete = false;
        QString err;
        while (takeFrame(buf, frame, complete, err)) {
          if (!complete) break;
          const QString t = frame.value("type").toString();
          const QJsonObject pl = frame.value("payload").toObject();
          if (t == "open") {
            peer("opened", {{"upstreamCommit", "u"}, {"coreVersion", "c"}, {"nodeVersion", "n"},
                            {"toolExecution", "sequential"}, {"modelTransport", "host-only"},
                            {"sandboxed", false}, {"toolSelection", "snapshot-v1"}});
          } else if (t == "snapshot_begin") {
            rev = pl.value("revision").toString();
            digest = pl.value("digest").toString();
            peer("snapshot_ready", {{"revision", rev}});
          } else if (t == "tool_definition") {
            peer("configured", {{"revision", rev}, {"index", pl.value("index")}, {"name", pl.value("name")}});
          } else if (t == "snapshot_commit") {
            peer("snapshot_ack", {{"revision", rev}, {"digest", digest}});
          } else if (t == "start") {
            peer("model_request", {{"round", "1"}, {"revision", rev}, {"digest", QString(64, QLatin1Char('0'))}});
          } else if (t == "close") {
            peer("closed", {});
            closed = true;
            break;
          }
        }
        QThread::msleep(2);
      }
      return {};
    });

    QSignalSpy finished(&bridge, &PiChatBridge::finished);
    QSignalSpy modelRequested(&bridge, &PiChatBridge::modelRequested);
    QCOMPARE(bridge.start({true, {}, {}}, &tasks, "m3-s", "m3-t", sampleSpecs(false), [] { return true; }),
             QString());
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 5000);
    QCOMPARE(finished.first().first().toString(), QStringLiteral("pi_snapshot_mismatch"));
    QVERIFY(modelRequested.isEmpty());
  }
};

#include "../support/paleo_qtest_batch.h"
PALEO_QTEST_GUILESS_MAIN(TestM3ToolSelectionPiProtocol)
#include "tst_m3_tool_selection_pi_protocol.moc"
