// 层：功能
#include "aichatcontroller.h"
#include "chatinvocationbinding.h"
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QPointer>
#include <QSignalBlocker>
#include <QUuid>

AiChatController::~AiChatController() {
  // Disconnect before member destruction: cancellation can synchronously emit,
  // while transcript/session members must still be alive for normal callbacks.
  const QSignalBlocker notifications(this);
  stopCurrentRound(false);
  flushImportReceipts();
  disconnect(&m_client, nullptr, this, nullptr); disconnect(&m_runner, nullptr, this, nullptr);
  disconnect(&m_piBridge, nullptr, this, nullptr);
  m_piBridge.abort(false); m_client.cancel(); m_runner.interrupt();
}
void AiChatController::setPiRuntime(const paleo::pi::RuntimeConfig &configuration) {
  if (configuration.enabled == m_piConfiguration.enabled && configuration.root == m_piConfiguration.root &&
      configuration.manifestSha256 == m_piConfiguration.manifestSha256) return;
  const QPointer<AiChatController> guard(this);
  if (m_streaming) interrupt();
  if (guard) m_piConfiguration = configuration;
}
ChatToolCall AiChatController::hostAdmittedCall(const ChatToolCall &source) const {
  auto call = source;
  const auto ordinal = !m_session.messages.isEmpty() && m_session.messages.last().role == ChatRole::Assistant ?
      m_session.messages.last().toolCalls.size() + 1 : 1;
  // Provider IDs are freshly generated on a model retry. Durable identity is
  // host-owned position; changed content at that position conflicts before run.
  const QJsonObject identity{{"session", m_session.id}, {"turn", m_hostTurn}, {"round", QString::number(m_modelRound)},
    {"admittedOrdinal", QString::number(ordinal)}};
  call.id = "host_" + QString::fromLatin1(QCryptographicHash::hash(
      QJsonDocument(identity).toJson(QJsonDocument::Compact), QCryptographicHash::Sha256).toHex().left(40));
  return call;
}
void AiChatController::startEngineTurn(const QJsonObject &context) {
  const QPointer<AiChatController> guard(this);
  const auto sequence = m_turnSequence;
  m_modelRound = 0;
  m_roundRejected = false;
  m_toolRound = 0;
  m_turnCalls = 0;
  m_pendingToolResults = 0;
  m_unansweredCalls.clear();
  m_groupStagedSelection.reset();
  m_inFlightBoundarySelection.reset();
  m_hostTurn.clear();
  m_turnContext = context;
  // M3：一轮开始先构造受控 rev=1 核心快照（capability_inspect/read_result/
  // select_tools + 开局可用时带 query_project），同一快照驱动首轮声明/系统提示/Pi。
  const auto config = m_config;
  const auto brief = m_projectBrief;
  const auto available = tools();
  if (!guard || sequence != m_turnSequence) return;
  paleo::chat::ContextProjectionLimits limits;
  limits.maxHistoryTurns = kMaxHistoryTurns;
  limits.historyTokenBudget = kHistoryTokenBudget;
  const auto promptBuilder = [this, brief](const QVector<AiToolSpec> &nextTools) {
    return buildSystemPrompt(nextTools, brief);
  };
  const auto initPlan = paleo::chat::buildInitialSnapshot(available, m_session, config, promptBuilder, limits);
  if (!guard || sequence != m_turnSequence) return;
  m_turnConfig = config;
  if (initPlan.ok) {
    m_activeSnapshot = initPlan.snapshot;
    m_selectionLedger = {};
    m_selectionLedger.turnConfigBytesUsed = m_activeSnapshot.wireBytes;
    m_turnTools = m_activeSnapshot.specs();
  } else {
    m_activeSnapshot = {};
    m_selectionLedger = {};
    m_turnTools.clear();
  }
  m_turnPrompt = buildSystemPrompt(m_turnTools, brief);
  m_toolTokens = estimateTokens(m_turnPrompt) + qMin(config.maxTokens, kHistoryTokenBudget / 2);
  m_toolTokens += paleo::chat::toolSchemaTokens(m_turnTools);
  m_turnFrozen = true;
  const auto code = paleo::chat::validateInvocationBindings(m_session);
  for (qsizetype index = m_session.messages.size(); index > 0; --index) {
    auto &message = m_session.messages[index - 1];
    if (message.role != ChatRole::User) continue;
    if (message.hostTurnId.isEmpty()) message.hostTurnId = QUuid::createUuid().toString(QUuid::Id128);
    m_hostTurn = message.hostTurnId;
    m_toolTokens += estimateTokens(message.content);
    break;
  }
  // Synchronous UI observers must see the same ownership as the engine.
  setStreaming(true);
  if (!guard || sequence != m_turnSequence || !ensureTurnContext()) return;
  if (!initPlan.ok) {
    refreshToolSelectionStatus(initPlan.code, false);
    if (initPlan.code == QLatin1String("current_turn_exceeds_history_budget") ||
        initPlan.code == QLatin1String("current_turn_protocol_violation") ||
        initPlan.code == QLatin1String("declaration_budget_exceeded") ||
        initPlan.code == QLatin1String("request_body_budget_exceeded") ||
        initPlan.code == QLatin1String("tool_declarations_exceed_budget")) {
      failTurn(tr("本轮上下文超出请求预算（%1%2），已停止本轮，未发送模型请求")
                   .arg(initPlan.code, QString()));
    } else {
      failTurn(initPlan.code);
    }
    return;
  }
  if (!code.isEmpty()) { failTurn(code); return; }
  const auto sessionId = m_session.id, turn = m_hostTurn;
  QString error;
  // Reuse the existing atomic private ChatSessionStore; this is not a second
  // operation journal. A missing durable host identity must precede no effects.
  if (!saveCurrentSession(&error)) { if (guard) failTurn("pi_session_save_failed"); return; }
  if (!guard || sequence != m_turnSequence || !ensureTurnContext()) return;
  refreshToolSelectionStatus(QStringLiteral("ok"), false);
  const auto turnContext = m_turnContext;
  const auto started = m_piBridge.startWithSnapshot(m_piConfiguration, m_runner.taskService(), sessionId, turn, m_activeSnapshot,
    [guard, turnContext, sequence] {
      return guard && guard->m_turnSequence == sequence && guard->m_runner.hostContextIdentity() == turnContext;
    });
  if (guard && sequence == m_turnSequence && !started.isEmpty()) failTurn(started);
}
bool AiChatController::ensureTurnContext() {
  if (!m_streaming) return false;
  if (m_runner.hostContextIdentity() == m_turnContext) return true;
  failTurn(QStringLiteral("interrupted"));
  return false;
}

void AiChatController::failTurn(const QString &code) {
  if (!m_streaming) return;
  const QPointer<AiChatController> guard(this);
  const auto sequence = m_turnSequence + 1;
  stopCurrentRound(false);
  if (guard && sequence == m_turnSequence) emit errorOccurred(code);
}

QString AiChatController::selectionExecutionGate() const {
  if (!m_streaming || !m_activeSnapshot.isValid())
    return QStringLiteral("not_in_active_turn");
  if (m_runner.hostContextIdentity() != m_turnContext)
    return QStringLiteral("stale_session");
  return {};
}

bool AiChatController::handleSelectToolsCall(const ChatToolCall &call, const QJsonObject &args,
                                             QJsonObject *payload, QString *error) {
  if (!m_streaming || !m_activeSnapshot.isValid()) {
    if (error) *error = QStringLiteral("not_in_active_turn");
    return false;
  }
  if (!m_unansweredCalls.contains(call)) {
    if (error) *error = QStringLiteral("call_not_admitted");
    return false;
  }
  if (m_runner.hostContextIdentity() != m_turnContext) {
    if (error) *error = QStringLiteral("stale_session");
    return false;
  }
  if (m_groupStagedSelection.has_value()) {
    ++m_selectionLedger.switchesRejected;
    refreshToolSelectionStatus(QStringLiteral("multiple_selections_in_tool_group"), false);
    if (payload) {
      paleo::chat::ToolSelectionPlanResult dup;
      dup.ok = false;
      dup.changed = false;
      dup.code = QStringLiteral("multiple_selections_in_tool_group");
      dup.snapshot = m_activeSnapshot;
      dup.pinnedCore = paleo::chat::pinnedCoreToolNames();
      *payload = dup.toToolPayload();
    }
    return false;
  }
  paleo::chat::ContextProjectionLimits limits;
  limits.maxHistoryTurns = kMaxHistoryTurns;
  limits.historyTokenBudget = kHistoryTokenBudget;
  const QString brief = m_projectBrief;
  const auto promptBuilder = [this, brief](const QVector<AiToolSpec> &nextTools) {
    return buildSystemPrompt(nextTools, brief);
  };
  const auto readinessLookup = [this](const QString &toolName) {
    return m_runner.readiness(toolName, {}, true).code;
  };
  const auto plan = paleo::chat::planToolSelection(
      m_activeSnapshot, m_selectionLedger, m_runner.availableTools(), args, m_session,
      m_turnConfig, promptBuilder, readinessLookup, limits);
  if (payload)
    *payload = plan.toToolPayload();
  if (!plan.ok) {
    ++m_selectionLedger.switchesRejected;
    refreshToolSelectionStatus(plan.code, false);
    if (error) *error = plan.code;
    return false;
  }
  if (plan.changed) {
    paleo::chat::StagedToolSelection staged;
    staged.callId = call.id;
    staged.mode = plan.mode;
    staged.requestedTools = args.value(QStringLiteral("tools")).toVariant().toStringList();
    staged.addedTools = plan.addedTools;
    staged.removedTools = plan.removedTools;
    staged.snapshot = plan.snapshot;
    staged.deltaHistoryBytes = plan.deltaHistoryBytes;
    m_groupStagedSelection = std::move(staged);
    refreshToolSelectionStatus(QStringLiteral("staged"), false);
  } else {
    refreshToolSelectionStatus(plan.code, false);
  }
  return true;
}

void AiChatController::onTurnBoundaryReached(int nextRound, quint64 activeRevision,
                                             const QString &activeDigest) {
  Q_UNUSED(nextRound)
  const QPointer<AiChatController> guard(this);
  if (!m_streaming || !ensureTurnContext() || !guard)
    return;
  if (activeRevision != m_activeSnapshot.revision || activeDigest != m_activeSnapshot.digest) {
    m_groupStagedSelection.reset();
    failTurn(QStringLiteral("pi_snapshot_mismatch"));
    return;
  }
  if (m_saveArrears) {
    m_groupStagedSelection.reset();
    failTurnForSaveArrears(m_saveArrearsError);
    return;
  }
  if (!m_groupStagedSelection.has_value()) {
    m_piBridge.reuseActiveSnapshot();
    return;
  }
  const paleo::chat::StagedToolSelection staged = *m_groupStagedSelection;
  m_groupStagedSelection.reset();
  paleo::chat::ContextProjectionLimits limits;
  limits.maxHistoryTurns = kMaxHistoryTurns;
  limits.historyTokenBudget = kHistoryTokenBudget;
  const QString brief = m_projectBrief;
  const auto promptBuilder = [this, brief](const QVector<AiToolSpec> &nextTools) {
    return buildSystemPrompt(nextTools, brief);
  };
  const auto readinessLookup = [this](const QString &toolName) {
    return m_runner.readiness(toolName, {}, true).code;
  };
  const auto verified = paleo::chat::commitTimeVerifySelection(
      staged, m_activeSnapshot, m_selectionLedger, m_runner.availableTools(), m_session,
      m_turnConfig, promptBuilder, readinessLookup, limits);
  if (!guard || !m_streaming)
    return;
  if (!verified.ok) {
    ++m_selectionLedger.switchesRejected;
    refreshToolSelectionStatus(verified.code, false);
    m_piBridge.reuseActiveSnapshot();
    return;
  }
  m_inFlightBoundarySelection = staged;
  refreshToolSelectionStatus(QStringLiteral("switching"), true);
  emit statusChanged(statusText());
  if (!guard || !m_streaming)
    return;
  if (!m_piBridge.stageSnapshot(staged.snapshot)) {
    m_inFlightBoundarySelection.reset();
    if (guard && m_streaming)
      refreshToolSelectionStatus(QStringLiteral("pi_stage_rejected"), false);
  }
}

void AiChatController::onSnapshotActivated(quint64 revision, const QString &digest) {
  if (!m_streaming)
    return;
  if (!m_inFlightBoundarySelection.has_value() ||
      m_inFlightBoundarySelection->snapshot.revision != revision ||
      m_inFlightBoundarySelection->snapshot.digest != digest) {
    m_inFlightBoundarySelection.reset();
    failTurn(QStringLiteral("pi_snapshot_mismatch"));
    return;
  }
  const paleo::chat::StagedToolSelection staged = *m_inFlightBoundarySelection;
  m_inFlightBoundarySelection.reset();
  const int previousSchemaTokens = paleo::chat::toolSchemaTokens(m_turnTools);
  m_activeSnapshot = staged.snapshot;
  m_turnTools = m_activeSnapshot.specs();
  const QString newPrompt = buildSystemPrompt(m_turnTools, m_projectBrief);
  const int deltaPromptTokens = qMax(0, estimateTokens(newPrompt) - estimateTokens(m_turnPrompt));
  const int schemaDelta = paleo::chat::toolSchemaTokens(m_turnTools) - previousSchemaTokens;
  m_toolTokens = qMax(0, m_toolTokens + deltaPromptTokens + schemaDelta);
  m_turnPrompt = newPrompt;
  m_selectionLedger.turnConfigBytesUsed += m_activeSnapshot.wireBytes;
  m_selectionLedger.piRetainedHistoryBytes += staged.deltaHistoryBytes;
  ++m_selectionLedger.switchesApplied;
  refreshToolSelectionStatus(QStringLiteral("ok"), false);
  emit statusChanged(statusText());
}

void AiChatController::refreshToolSelectionStatus(const QString &code, bool switching) {
  paleo::chat::ToolSelectionStatus next;
  next.revision = m_activeSnapshot.revision;
  next.activeCount = static_cast<int>(m_activeSnapshot.entries.size());
  next.availableCount = static_cast<int>(m_runner.availableTools().size());
  next.declarationBytes = m_activeSnapshot.declarationBytes;
  next.declarationLimit = paleo::chat::ContextProjectionLimits{}.maxToolDeclarationsBytes;
  next.turnConfigBytesUsed = m_selectionLedger.turnConfigBytesUsed;
  next.turnConfigLimit = paleo::chat::kPiMaxConfigBytes;
  next.switching = switching;
  next.lastCode = code;
  if (m_selectionStatus == next)
    return;
  m_selectionStatus = next;
  emit toolSelectionChanged(m_selectionStatus);
}
