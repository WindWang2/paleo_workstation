// 层：功能
#include "pichatbridge.h"
#include "services/paleotaskservice.h"
#include <QCoreApplication>
#include <QJsonDocument>
#include <QSet>
#include <QUuid>
#include <atomic>
#include <limits>

namespace {
bool keys(const QJsonObject &value, QStringList expected) { expected.sort(); return value.keys() == expected; }
qsizetype escapedTextBytes(const QString &text) {
  static const auto wrapperBytes = QJsonDocument(QJsonObject{{"text", QString()}}).toJson(QJsonDocument::Compact).size();
  // The pending text is coalesced before framing. Count its escaped payload,
  // reserving JSON/frame overhead once through the existing 16-KiB allowance.
  return QJsonDocument(QJsonObject{{"text", text}}).toJson(QJsonDocument::Compact).size() - wrapperBytes;
}
struct Result { paleo::pi::ConversationResult value; std::atomic_bool ready{false}; };
} // namespace

PiChatBridge::PiChatBridge(QObject *parent) : QObject(parent), m_timer(this) {
  m_timer.setInterval(25); connect(&m_timer, &QTimer::timeout, this, &PiChatBridge::controlTick);
}
PiChatBridge::~PiChatBridge() {
  if (!m_active) return;
  m_active = false;
  if (m_channel) m_channel->requestStop(false);
  if (m_task) m_task->requestInterruption();
}

QString PiChatBridge::start(const paleo::pi::RuntimeConfig &configuration, PaleoTaskService *service,
    const QString &session, const QString &turn, const QVector<AiToolSpec> &tools, std::function<bool()> contextCurrent) {
  if (tools.size() > paleo::chat::kPiMaxToolCount || !contextCurrent) return "pi_conversation_request_invalid";
  paleo::chat::ToolDeclarationSnapshot snapshot;
  snapshot.revision = 1;
  QSet<QString> names;
  qsizetype bytes = 0;
  for (const auto &tool : tools) {
    paleo::chat::ToolWireEntry entry;
    QString err;
    if (!paleo::chat::wireEntryFromSpec(tool, &entry, &err))
      return "pi_configuration_budget";
    if (names.contains(entry.name) || entry.parametersJson.size() > paleo::chat::kPiMaxSingleSchemaBytes ||
        !paleo::chat::checkedAdd(bytes, entry.wireBytes, &bytes) || bytes > paleo::chat::kPiMaxConfigBytes)
      return "pi_configuration_budget";
    names.insert(entry.name);
    snapshot.entries.append(std::move(entry));
  }
  snapshot.wireBytes = bytes;
  snapshot.declarationBytes = paleo::chat::toolDeclarationBytes(tools);
  snapshot.digest = paleo::chat::computeToolSnapshotDigest(snapshot.revision, snapshot.entries);
  return startWithSnapshot(configuration, service, session, turn, snapshot, std::move(contextCurrent));
}

QString PiChatBridge::startWithSnapshot(const paleo::pi::RuntimeConfig &configuration, PaleoTaskService *service,
    const QString &session, const QString &turn, const paleo::chat::ToolDeclarationSnapshot &snapshot,
    std::function<bool()> contextCurrent) {
  if (m_active) return "pi_engine_busy";
  if (!configuration.enabled) return "pi_disabled";
  if (service && service->shutdownRequested()) return "pi_task_unavailable";
  if (!service || service->maxWorkerThreads() < 2) return "pi_worker_capacity_unavailable";
  if (m_generation == std::numeric_limits<quint64>::max()) return "pi_generation_budget";
  paleo::pi::ConversationIdentity identity{session, QString::number(++m_generation), turn, QUuid::createUuid().toString(QUuid::Id128)};
  if (!identity.valid() || snapshot.entries.size() > paleo::chat::kPiMaxToolCount || snapshot.revision != 1 ||
      snapshot.digest.size() != 64 || !contextCurrent) return "pi_conversation_request_invalid";
  qsizetype bytes = 0; QSet<QString> names;
  for (const auto &entry : snapshot.entries) {
    if (entry.name.isEmpty() || names.contains(entry.name) ||
        entry.parametersJson.size() > paleo::chat::kPiMaxSingleSchemaBytes ||
        !paleo::chat::checkedAdd(bytes, entry.wireBytes, &bytes) ||
        bytes > paleo::chat::kPiMaxConfigBytes)
      return "pi_configuration_budget";
    names.insert(entry.name);
  }
  m_channel = std::make_shared<paleo::pi::ConversationChannel>(identity);
  m_activeSnapshot = snapshot;
  m_pendingSnapshot = snapshot;
  m_turnConfigBytesUsed = 0;
  m_calls.clear(); m_completed.clear(); m_contextCurrent = std::move(contextCurrent);
  m_failure.clear(); m_round = 0; m_nextCall = 0; m_definition = 0; m_phase = Phase::Opening;
  m_pendingText.clear(); m_pendingTextBytes = 0; m_modelEnding = false; m_sentCalls = 0;
  m_active = true; m_service = service; m_controlAge.invalidate();
  const QPointer<PiChatBridge> guard(this);
  if (!send("open", {{"toolSelection", "snapshot-v1"}})) { if (guard) m_active = false; return "pi_outgoing_budget"; }
  const auto state = std::make_shared<Result>(); const auto channel = m_channel;
  const auto generation = m_generation;
  auto *application = QCoreApplication::instance();
  auto *task = service->start(tr("Pi 对话编排"), [configuration, channel, state, guard, generation, application, driver = m_workerDriver](PaleoTask *task) {
    if (application) QMetaObject::invokeMethod(application, [guard, generation] {
      if (guard && guard->m_active && guard->m_generation == generation && !guard->m_controlAge.isValid())
        guard->m_controlAge.start();
    }, Qt::QueuedConnection);
    if (driver) {
      const auto notify = [guard, application] {
        if (application) QMetaObject::invokeMethod(application, [guard] { if (guard) guard->drain(); }, Qt::QueuedConnection);
      };
      const auto driven = driver(task, channel, notify);
      state->value.code = driven.isEmpty() ? QStringLiteral("ok") : driven;
    } else {
      const auto stopped = [task, channel] { return task->cancelRequested() || channel->stopReason() != 0; };
      const auto inspection = paleo::pi::inspectRuntime(configuration, stopped);
      if (!inspection.ok()) state->value.code = inspection.code;
      else {
        paleo::pi::ConversationRequest request; request.enabled = configuration.enabled; request.runtime = inspection.runtime;
        request.channel = channel; request.cancelled = [task] { return task->cancelRequested(); };
        request.incoming = [guard, application] {
          if (application) QMetaObject::invokeMethod(application, [guard] { if (guard) guard->drain(); }, Qt::QueuedConnection);
        };
        state->value = paleo::pi::runConversation(request);
      }
    }
    state->ready.store(true, std::memory_order_release);
    return state->value.ok() ? QString() : state->value.code;
  }, QString(), PaleoTask::Priority::High, true);
  if (!guard || generation != m_generation) {
    channel->requestStop(false);
    if (task) task->requestInterruption();
    return "interrupted";
  }
  if (!task) { m_active = false; return "pi_task_unavailable"; }
  m_task = task; m_timer.start();
  const auto stopFromTask = [this, generation] {
    if (m_active && m_generation == generation && m_task && m_task->explicitCancelRequested()) {
      m_channel->requestStop(true);
      if (m_failure.isEmpty()) emit userCancelRequested();
    }
  };
  connect(task, &PaleoTask::cancelAsked, this, stopFromTask);
  connect(task, &PaleoTask::finished, this, [this, guard, generation, state, channel] {
    if (!guard || !m_active || generation != m_generation) return;
    if (m_task && m_task->cancelRequested()) channel->requestStop(m_task->explicitCancelRequested());
    drain();
    if (!guard || !m_active || generation != m_generation) return;
    const auto workerCode = state->ready.load(std::memory_order_acquire) ? state->value.code : QStringLiteral("interrupted");
    QString code = workerCode;
    if (!m_failure.isEmpty()) code = m_failure;
    else if (channel->stopReason()) code = channel->stopReason() == 1 ? "cancelled" : "interrupted";
    else if (code == "ok" && m_phase != Phase::Closed) code = "pi_conversation_incomplete";
    if (workerCode != code && workerCode != QLatin1String("ok") &&
        workerCode != QLatin1String("interrupted") && !workerCode.isEmpty()) {
      emit cleanupNotice(workerCode);
      if (!guard || !m_active || generation != m_generation) return;
    }
    m_timer.stop(); m_task.clear(); m_active = false; emit finished(code);
  }, Qt::SingleShotConnection);
  if (task->cancelRequested()) stopFromTask();
  else if (channel->stopReason()) abort(channel->stopReason() == 1);
  return {};
}
bool PiChatBridge::send(const QString &type, const QJsonObject &payload) {
  if (m_channel && m_channel->send(type, payload)) return true;
  fail("pi_outgoing_budget"); return false;
}
void PiChatBridge::fail(const QString &code) {
  const bool first = m_failure.isEmpty() && !(m_channel && m_channel->stopReason());
  if (first) m_failure = code;
  if (m_channel) m_channel->requestStop(false);
  m_pendingText.clear(); m_pendingTextBytes = 0; m_modelEnding = false;
  if (first) emit failed(code);
}
void PiChatBridge::abort(bool explicitUser) {
  m_pendingText.clear(); m_pendingTextBytes = 0; m_modelEnding = false;
  if (!m_active || !m_channel) return;
  m_channel->requestStop(explicitUser);
  if (m_task) {
    if (explicitUser) m_task->requestCancel();
    else m_task->requestInterruption();
  }
}
void PiChatBridge::controlTick() {
  if (!m_active) return;
  const QPointer<PiChatBridge> guard(this);
  const auto generation = m_generation;
  const auto currentGeneration = [guard, generation] {
    return guard && guard->m_active && generation == guard->m_generation;
  };
  if (!m_service || !m_task) {
    fail("pi_task_unavailable"); if (!currentGeneration()) return;
    const QString stopped = m_channel->stopReason() == 1 ? QStringLiteral("cancelled") : QStringLiteral("interrupted");
    m_timer.stop(); m_task.clear(); m_active = false;
    emit finished(m_failure.isEmpty() ? stopped : m_failure); return;
  }
  const bool current = m_contextCurrent && m_contextCurrent();
  if (!currentGeneration()) return;
  if (!current) fail("interrupted");
  if (!currentGeneration()) return;
  if (!m_channel->stopReason() && (m_phase != Phase::Model || m_modelEnding) && m_phase != Phase::Tool && m_phase != Phase::Closed && m_controlAge.isValid() && m_controlAge.hasExpired(15000))
    fail("pi_control_timeout");
  if (!currentGeneration()) return;
  flushModel();
  if (!currentGeneration()) return;
  drain();
}
bool PiChatBridge::sendSnapshotBegin() {
  m_controlAge.restart();
  m_definition = 0;
  return send("snapshot_begin", {{"revision", QString::number(m_pendingSnapshot.revision)},
                                 {"count", static_cast<int>(m_pendingSnapshot.entries.size())},
                                 {"digest", m_pendingSnapshot.digest}});
}
void PiChatBridge::configureNext() {
  m_controlAge.restart();
  if (m_definition == m_pendingSnapshot.entries.size()) {
    m_phase = (m_phase == Phase::BoundaryConfiguring) ? Phase::BoundarySnapshotCommit : Phase::SnapshotCommit;
    send("snapshot_commit", {{"revision", QString::number(m_pendingSnapshot.revision)},
                             {"count", static_cast<int>(m_pendingSnapshot.entries.size())},
                             {"digest", m_pendingSnapshot.digest}});
    return;
  }
  const auto &entry = m_pendingSnapshot.entries[m_definition];
  send("tool_definition", {{"revision", QString::number(m_pendingSnapshot.revision)},
                           {"index", m_definition},
                           {"name", entry.name},
                           {"description", entry.description},
                           {"parametersJson", QString::fromUtf8(entry.parametersJson)}});
}
bool PiChatBridge::reuseActiveSnapshot() {
  if (!m_active || m_phase != Phase::AwaitBoundary || (m_channel && m_channel->stopReason())) return false;
  m_phase = Phase::AwaitModel; m_controlAge.restart();
  return send("snapshot_reuse", {{"revision", QString::number(m_activeSnapshot.revision)},
                                 {"digest", m_activeSnapshot.digest}});
}
bool PiChatBridge::stageSnapshot(const paleo::chat::ToolDeclarationSnapshot &nextSnapshot) {
  if (!m_active || m_phase != Phase::AwaitBoundary || (m_channel && m_channel->stopReason())) return false;
  qsizetype nextTotal = 0;
  if (nextSnapshot.revision != m_activeSnapshot.revision + 1 || nextSnapshot.digest.size() != 64 ||
      nextSnapshot.entries.isEmpty() || nextSnapshot.entries.size() > paleo::chat::kPiMaxToolCount ||
      !paleo::chat::checkedAdd(m_turnConfigBytesUsed, nextSnapshot.wireBytes, &nextTotal) ||
      nextTotal > paleo::chat::kPiMaxConfigBytes) {
    fail("pi_configuration_budget");
    return false;
  }
  m_pendingSnapshot = nextSnapshot;
  m_phase = Phase::BoundarySnapshotBegin;
  return sendSnapshotBegin();
}
void PiChatBridge::drain() {
  if (!m_channel) return;
  QVector<QJsonObject> frames;
  if (!m_channel->takePeer(frames)) {
    if (!m_drainScheduled) { m_drainScheduled = true; QTimer::singleShot(0, this, [this] { m_drainScheduled = false; drain(); }); }
    return;
  }
  const QPointer<PiChatBridge> guard(this);
  const auto generation = m_generation;
  for (const auto &value : frames) {
    frame(value);
    if (!guard || !m_active || generation != m_generation) return;
  }
}
void PiChatBridge::frame(const QJsonObject &value) {
  if (!m_active) return;
  const auto type = value.value("type").toString(); const auto payload = value.value("payload").toObject();
  if (m_channel->stopReason() && type != "idle" && type != "closed") return;
  if (!m_channel->stopReason()) {
    const QPointer<PiChatBridge> guard(this); const bool current = m_contextCurrent && m_contextCurrent();
    if (!guard) return;
    if (!current) { fail("interrupted"); return; }
  }
  if (type == "opened" && m_phase == Phase::Opening) {
    if (!keys(payload, {"upstreamCommit", "coreVersion", "nodeVersion", "toolExecution", "modelTransport", "sandboxed", "toolSelection"}) ||
        payload.value("toolExecution") != "sequential" || payload.value("modelTransport") != "host-only" ||
        payload.value("sandboxed") != false || payload.value("toolSelection") != "snapshot-v1") {
      fail("pi_conversation_identity"); return;
    }
    m_phase = Phase::SnapshotBegin; sendSnapshotBegin(); return;
  }
  if (type == "snapshot_ready" && (m_phase == Phase::SnapshotBegin || m_phase == Phase::BoundarySnapshotBegin)) {
    if (!keys(payload, {"revision"}) || payload.value("revision").toString() != QString::number(m_pendingSnapshot.revision)) {
      fail("pi_snapshot_state"); return;
    }
    m_phase = (m_phase == Phase::BoundarySnapshotBegin) ? Phase::BoundaryConfiguring : Phase::Configuring;
    m_definition = 0; configureNext(); return;
  }
  if (type == "configured" && (m_phase == Phase::Configuring || m_phase == Phase::BoundaryConfiguring) &&
      m_definition < m_pendingSnapshot.entries.size() && keys(payload, {"revision", "index", "name"}) &&
      payload.value("revision").toString() == QString::number(m_pendingSnapshot.revision) &&
      payload.value("index").isDouble() && payload.value("index").toInt(-1) == m_definition &&
      payload.value("name") == m_pendingSnapshot.entries[m_definition].name) {
    ++m_definition; configureNext(); return;
  }
  if (type == "snapshot_ack" && (m_phase == Phase::SnapshotCommit || m_phase == Phase::BoundarySnapshotCommit)) {
    if (!keys(payload, {"revision", "digest"}) ||
        payload.value("revision").toString() != QString::number(m_pendingSnapshot.revision) ||
        payload.value("digest").toString() != m_pendingSnapshot.digest) {
      fail("pi_snapshot_mismatch"); return;
    }
    const bool boundary = (m_phase == Phase::BoundarySnapshotCommit);
    m_activeSnapshot = m_pendingSnapshot;
    m_turnConfigBytesUsed += m_activeSnapshot.wireBytes;
    m_pendingSnapshot = {};
    m_phase = Phase::AwaitModel;
    m_controlAge.restart();
    if (!boundary) {
      send("start", {{"revision", QString::number(m_activeSnapshot.revision)},
                     {"digest", m_activeSnapshot.digest}});
    } else {
      emit snapshotActivated(m_activeSnapshot.revision, m_activeSnapshot.digest);
    }
    return;
  }
  if (type == "snapshot_reject" &&
      (m_phase == Phase::SnapshotBegin || m_phase == Phase::Configuring || m_phase == Phase::SnapshotCommit ||
       m_phase == Phase::BoundarySnapshotBegin || m_phase == Phase::BoundaryConfiguring || m_phase == Phase::BoundarySnapshotCommit)) {
    if (!keys(payload, {"revision", "code"})) { fail("pi_snapshot_state"); return; }
    const QString code = payload.value("code").toString();
    fail(code.isEmpty() ? QStringLiteral("pi_snapshot_rejected") : code);
    return;
  }
  if (type == "turn_boundary" && m_phase == Phase::AwaitBoundary) {
    if (!keys(payload, {"round", "activeRevision", "activeDigest"}) ||
        payload.value("round").toString() != QString::number(m_round + 1) ||
        payload.value("activeRevision").toString() != QString::number(m_activeSnapshot.revision) ||
        payload.value("activeDigest").toString() != m_activeSnapshot.digest) {
      fail("pi_snapshot_mismatch"); return;
    }
    m_controlAge.restart();
    emit turnBoundaryReached(static_cast<int>(m_round + 1), m_activeSnapshot.revision, m_activeSnapshot.digest);
    return;
  }
  if (type == "model_request" && m_phase == Phase::AwaitModel && keys(payload, {"round", "revision", "digest"}) &&
      payload.value("round").toString() == QString::number(m_round + 1) && m_round < 6) {
    if (payload.value("revision").toString() != QString::number(m_activeSnapshot.revision) ||
        payload.value("digest").toString() != m_activeSnapshot.digest) {
      fail("pi_snapshot_mismatch"); return;
    }
    ++m_round; m_calls.clear(); m_nextCall = 0; m_phase = Phase::Model; m_controlAge.restart(); emit modelRequested(); return;
  }
  if (type == "tool_request" && keys(payload, {"round", "callId"})) {
    const auto id = payload.value("callId").toString();
    if (m_completed.contains(id)) { if (payload.value("round") == m_completed[id].value("round")) send("tool_result", m_completed[id]); else fail("pi_tool_state"); return; }
    if (m_nextCall < m_calls.size() && payload.value("round").toString() == QString::number(m_round) && id == m_calls[m_nextCall].id) {
      if (m_phase == Phase::Tool) return;
      if (m_phase == Phase::AwaitTool) { m_phase = Phase::Tool; m_controlAge.restart(); emit toolRequested(m_calls[m_nextCall]); return; }
    }
    fail("pi_tool_state"); return;
  }
  if (type == "idle" && keys(payload, {"code"}) &&
      (m_channel->stopReason() || m_phase == Phase::AwaitIdle || m_phase == Phase::AwaitBoundary ||
       (m_phase == Phase::AwaitModel && m_nextCall == m_calls.size()))) {
    const auto code = payload.value("code").toString();
    if (!QStringList{"ok", "error", "cancelled", "interrupted"}.contains(code)) { fail("pi_idle_state"); return; }
    if (!m_channel->stopReason() && code != "ok" && m_failure.isEmpty()) m_failure = "pi_agent_failed";
    m_phase = Phase::Closing; m_controlAge.restart(); send("close"); return;
  }
  if (type == "closed" && m_phase == Phase::Closing && payload.isEmpty()) { m_phase = Phase::Closed; return; }
  fail("pi_conversation_state");
}
bool PiChatBridge::modelDelta(const QString &text) {
  if (!m_active || m_phase != Phase::Model || m_channel->stopReason() || m_modelEnding) return false;
  if (text.isEmpty()) return true;
  const auto bytes = escapedTextBytes(text);
  if (m_pendingText.size() + text.size() > 16 * 4096 ||
      bytes > paleo::pi::ConversationOutgoingBytes - 16 * 1024 - m_pendingTextBytes) { fail("pi_outgoing_budget"); return false; }
  m_pendingText += text; m_pendingTextBytes += bytes;
  return true;
}
bool PiChatBridge::modelFinished(const QVector<ChatToolCall> &calls, const QString &reason) {
  if (!m_active || m_phase != Phase::Model || m_channel->stopReason() || calls.size() > 8 || m_modelEnding) return false;
  m_calls = calls; m_nextCall = 0; m_sentCalls = 0; m_modelReason = reason; m_modelEnding = true; m_controlAge.restart();
  const QPointer<PiChatBridge> guard(this); flushModel(); return guard && m_failure.isEmpty();
}
void PiChatBridge::flushModel() {
  if (!m_active || m_phase != Phase::Model || m_channel->stopReason()) return;
  const auto queue = [&](const QString &type, const QJsonObject &payload) {
    if (m_channel->trySend(type, payload)) return true;
    const auto code = m_channel->error();
    if (!code.isEmpty() && code != "pi_conversation_busy") fail(code);
    return false;
  };
  while (!m_pendingText.isEmpty()) {
    qsizetype count = qMin<qsizetype>(4096, m_pendingText.size());
    if (count < m_pendingText.size() && m_pendingText[count - 1].isHighSurrogate() && m_pendingText[count].isLowSurrogate()) --count;
    const auto text = m_pendingText.left(count);
    if (!queue("model_delta", {{"round", QString::number(m_round)}, {"text", text}})) return;
    m_pendingText.remove(0, count); m_pendingTextBytes = qMax<qsizetype>(0, m_pendingTextBytes - escapedTextBytes(text));
  }
  m_pendingTextBytes = 0;
  if (!m_modelEnding) return;
  while (m_sentCalls < m_calls.size()) {
    const auto &call = m_calls[m_sentCalls];
    if (!queue("model_call", {{"round", QString::number(m_round)}, {"callId", call.id}, {"name", call.name}, {"argumentsJson", call.argumentsJson}})) return;
    ++m_sentCalls;
  }
  if (!queue("model_end", {{"round", QString::number(m_round)}, {"reason", m_modelReason}})) return;
  m_modelEnding = false; m_phase = m_calls.isEmpty() ? Phase::AwaitIdle : Phase::AwaitTool; m_controlAge.restart();
}
void PiChatBridge::modelFailed(const QString &code) {
  if (!m_active || m_channel->stopReason()) return;
  if (m_phase != Phase::Model) { fail(code); return; }
  if (m_failure.isEmpty()) m_failure = code; m_phase = Phase::AwaitIdle; m_controlAge.restart();
  m_pendingText.clear(); m_pendingTextBytes = 0; m_modelEnding = false;
  send("model_error", {{"round", QString::number(m_round)}, {"code", code}});
}
bool PiChatBridge::toolFinished(const ChatToolCall &call, bool ok, const QString &content) {
  if (!m_active || m_phase != Phase::Tool || m_channel->stopReason() || m_nextCall >= m_calls.size() || call != m_calls[m_nextCall]) return false;
  const QJsonObject result{{"round", QString::number(m_round)}, {"callId", call.id}, {"ok", ok}, {"content", content}};
  m_completed.insert(call.id, result); ++m_nextCall;
  m_phase = m_nextCall < m_calls.size() ? Phase::AwaitTool : Phase::AwaitBoundary; m_controlAge.restart();
  return send("tool_result", result);
}
