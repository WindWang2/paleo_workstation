// 层：功能
// workflow/chattoolselection.cpp — M3 有预算的工具声明快照、规范摘要与规划器。
#include "chattoolselection.h"

#include "../ai/chat/capabilityinspectiontool.h"
#include "../ai/chat/toolselectiontools.h"
#include "../services/algorithmspec.h"
#include "../services/capabilityspec.h"
#include "../services/commandspec.h"

#include <QCryptographicHash>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QtEndian>

#include <algorithm>
#include <limits>

namespace paleo::chat {
namespace {

constexpr qsizetype kMaxJsonBlobBytes = 16 * 1024 * 1024;
constexpr qsizetype kBoundaryHistoryWrapperBytes = 256;

ChatSession planningSessionWithAnsweredCalls(const ChatSession &session) {
  qsizetype lastUser = -1;
  qsizetype lastAssistant = -1;
  for (qsizetype i = session.messages.size() - 1; i >= 0; --i) {
    if (session.messages[i].role == ChatRole::User) {
      lastUser = i;
      break;
    }
    if (lastAssistant < 0 && session.messages[i].role == ChatRole::Assistant &&
        !session.messages[i].toolCalls.isEmpty()) {
      lastAssistant = i;
    }
  }
  if (lastAssistant < 0 || lastAssistant < lastUser)
    return session;
  QSet<QString> answered;
  for (qsizetype i = lastAssistant + 1; i < session.messages.size(); ++i) {
    if (session.messages[i].role == ChatRole::Tool && !session.messages[i].toolCallId.isEmpty())
      answered.insert(session.messages[i].toolCallId);
  }
  const auto &calls = session.messages[lastAssistant].toolCalls;
  QVector<ChatToolCall> missing;
  for (const ChatToolCall &call : calls)
    if (!call.id.isEmpty() && !answered.contains(call.id))
      missing.append(call);
  if (missing.isEmpty())
    return session;
  ChatSession copy = session;
  for (const ChatToolCall &call : missing) {
    ChatMessage reply;
    reply.role = ChatRole::Tool;
    reply.toolCallId = call.id;
    reply.content = QStringLiteral("{\"ok\":true,\"status\":\"pending_budget_estimate\"}");
    copy.messages.append(reply);
  }
  return copy;
}

void appendUint32LE(QByteArray &out, quint32 v) {
  char buf[4];
  qToLittleEndian(v, buf);
  out.append(buf, 4);
}

void appendUint64LE(QByteArray &out, quint64 v) {
  char buf[8];
  qToLittleEndian(v, buf);
  out.append(buf, 8);
}

QHash<QString, AiToolSpec> indexSpecs(const QVector<AiToolSpec> &specs) {
  QHash<QString, AiToolSpec> map;
  map.reserve(specs.size());
  for (const AiToolSpec &spec : specs)
    if (!spec.name.isEmpty() && !map.contains(spec.name))
      map.insert(spec.name, spec);
  return map;
}

QStringList findSuggestedToolsForCapability(const QString &capabilityId,
                                            const QVector<AiToolSpec> &availableTools) {
  QStringList out;
  for (const AiToolSpec &spec : availableTools) {
    QString err;
    const QString resolved = CapabilityRegistry::resolveAlias(spec.name, &err);
    if (err.isEmpty() && resolved == capabilityId && !out.contains(spec.name))
      out.append(spec.name);
  }
  return out;
}

ToolSelectionRejection classifyNonSelectableId(const QString &id,
                                                 const QHash<QString, AiToolSpec> &builtinByName,
                                                 const QVector<AiToolSpec> &availableTools,
                                                 const ToolReadinessLookup &readinessLookup) {
  ToolSelectionRejection rej;
  rej.id = id;
  if (builtinByName.contains(id)) {
    rej.code = QStringLiteral("tool_unavailable");
    QString readyCode = readinessLookup ? readinessLookup(id) : QString();
    if (readyCode.isEmpty())
      readyCode = QStringLiteral("unavailable_in_current_context");
    rej.detail = readyCode;
    return rej;
  }

  QString capCode;
  const QString resolvedCap = CapabilityRegistry::resolveAlias(id, &capCode);
  if (capCode.isEmpty() && !resolvedCap.isEmpty()) {
    rej.code = QStringLiteral("non_tool_identifier");
    rej.identifierKind = QStringLiteral("capability");
    rej.detail = QStringLiteral("identifier_is_capability:%1").arg(resolvedCap);
    rej.suggestedTools = findSuggestedToolsForCapability(resolvedCap, availableTools);
    return rej;
  }

  for (const CapabilitySpec &cap : CapabilityRegistry::all()) {
    if (cap.capabilityId == id) {
      rej.code = QStringLiteral("non_tool_identifier");
      rej.identifierKind = QStringLiteral("capability");
      rej.detail = QStringLiteral("identifier_is_capability:%1").arg(id);
      rej.suggestedTools = findSuggestedToolsForCapability(id, availableTools);
      return rej;
    }
  }

  if (AlgorithmSpecRegistry::knows(id)) {
    rej.code = QStringLiteral("non_tool_identifier");
    rej.identifierKind = QStringLiteral("algorithm");
    rej.detail = QStringLiteral("identifier_is_algorithm:%1").arg(id);
    return rej;
  }

  if (paleo::command::CommandRegistry::contains(id)) {
    const auto cmd = paleo::command::CommandRegistry::spec(id);
    rej.code = QStringLiteral("non_tool_identifier");
    rej.identifierKind = QStringLiteral("command");
    rej.detail = QStringLiteral("identifier_is_command:%1").arg(id);
    if (!cmd.capabilityId.isEmpty())
      rej.suggestedTools = findSuggestedToolsForCapability(cmd.capabilityId, availableTools);
    return rej;
  }

  rej.code = QStringLiteral("unknown_tool");
  rej.detail = QStringLiteral("not_registered");
  return rej;
}

AiToolSpec intersectQueryTopics(const AiToolSpec &oldSpec, const AiToolSpec &freshSpec, bool *emptyIntersection) {
  if (emptyIntersection)
    *emptyIntersection = false;
  if (freshSpec.name != QLatin1String("paleo.query_project"))
    return freshSpec;
  QStringList oldTopics;
  for (const AiToolParamSpec &p : oldSpec.parameters) {
    if (p.name == QLatin1String("topic")) {
      oldTopics = p.enumValues;
      break;
    }
  }
  if (oldTopics.isEmpty())
    return freshSpec;
  const QSet<QString> oldSet(oldTopics.cbegin(), oldTopics.cend());
  AiToolSpec merged = freshSpec;
  for (AiToolParamSpec &p : merged.parameters) {
    if (p.name == QLatin1String("topic")) {
      QStringList intersected;
      for (const QString &t : p.enumValues)
        if (oldSet.contains(t))
          intersected.append(t);
      if (intersected.isEmpty() && !p.enumValues.isEmpty()) {
        if (emptyIntersection)
          *emptyIntersection = true;
      }
      p.enumValues = intersected;
      break;
    }
  }
  return merged;
}

bool buildSelectedWireEntry(const QString &name,
                            const QHash<QString, ToolWireEntry> &activeByName,
                            const QHash<QString, AiToolSpec> &availableByName,
                            ToolWireEntry *out,
                            QString *errorCode,
                            ToolSelectionRejection *rejection) {
  AiToolSpec spec = availableByName.value(name);
  if (activeByName.contains(name)) {
    bool emptyIntersection = false;
    spec = intersectQueryTopics(activeByName.value(name).spec, spec, &emptyIntersection);
    if (emptyIntersection) {
      if (errorCode)
        *errorCode = QStringLiteral("tool_unavailable");
      if (rejection)
        *rejection = {name, QStringLiteral("tool_unavailable"),
                      QStringLiteral("query_topic_intersection_empty"), {}, {}};
      return false;
    }
  }
  return wireEntryFromSpec(spec, out, errorCode);
}

QVector<ToolWireEntry> sortCanonicalEntries(const QVector<ToolWireEntry> &unsorted) {
  const QStringList &pinned = pinnedCoreToolNames();
  QVector<ToolWireEntry> result;
  result.reserve(unsorted.size());
  QHash<QString, ToolWireEntry> byName;
  for (const ToolWireEntry &entry : unsorted)
    byName.insert(entry.name, entry);
  for (const QString &core : pinned)
    if (byName.contains(core))
      result.append(byName.take(core));
  QStringList remaining = byName.keys();
  std::sort(remaining.begin(), remaining.end());
  for (const QString &name : remaining)
    result.append(byName.value(name));
  return result;
}

qsizetype computeHistoryDeltaBytes(const QVector<ToolWireEntry> &entries,
                                     const QStringList &addedTools,
                                     const QStringList &removedTools) {
  QSet<QString> addedSet(addedTools.cbegin(), addedTools.cend());
  qsizetype total = kBoundaryHistoryWrapperBytes;
  for (const ToolWireEntry &entry : entries) {
    if (addedSet.contains(entry.name)) {
      if (!checkedAdd(total, entry.wireBytes + 32, &total))
        return std::numeric_limits<qsizetype>::max();
    }
  }
  for (const QString &removed : removedTools) {
    if (!checkedAdd(total, removed.toUtf8().size() + 32, &total))
      return std::numeric_limits<qsizetype>::max();
  }
  return total;
}

bool evaluateSnapshotBudgets(const ToolDeclarationSnapshot &snapshot,
                             const ToolSelectionLedger &ledger,
                             qsizetype deltaHistoryBytes,
                             const ChatSession &session,
                             const LlmConfig &turnConfig,
                             const ToolPromptBuilder &promptBuilder,
                             const ContextProjectionLimits &limits,
                             bool chargeConfigLedger,
                             ToolSelectionBudgetReport *budgetOut,
                             QString *errorCode) {
  ToolSelectionBudgetReport report;
  report.declarationLimit = limits.maxToolDeclarationsBytes;
  report.requestBodyLimit = limits.maxRequestBodyBytes;
  report.piToolCount = static_cast<int>(snapshot.entries.size());
  report.nextSnapshotWireBytes = snapshot.wireBytes;
  report.deltaHistoryBytes = deltaHistoryBytes;

  if (snapshot.entries.size() > kPiMaxToolCount) {
    if (budgetOut) *budgetOut = report;
    if (errorCode) *errorCode = QStringLiteral("pi_tool_count_exceeded");
    return false;
  }

  for (const ToolWireEntry &entry : snapshot.entries) {
    if (entry.parametersJson.size() > report.maxSingleSchemaBytes)
      report.maxSingleSchemaBytes = entry.parametersJson.size();
    if (entry.parametersJson.size() > kPiMaxSingleSchemaBytes) {
      if (budgetOut) *budgetOut = report;
      if (errorCode) *errorCode = QStringLiteral("pi_tool_schema_too_large");
      return false;
    }
  }

  const QVector<AiToolSpec> specs = snapshot.specs();
  report.declarationBytes = toolDeclarationBytes(specs);
  if (report.declarationBytes > limits.maxToolDeclarationsBytes) {
    if (budgetOut) *budgetOut = report;
    if (errorCode) *errorCode = QStringLiteral("declaration_budget_exceeded");
    return false;
  }

  if (chargeConfigLedger) {
    if (!checkedAdd(ledger.turnConfigBytesUsed, snapshot.wireBytes, &report.piConfigBytesAfter) ||
        report.piConfigBytesAfter > kPiMaxConfigBytes) {
      if (budgetOut) *budgetOut = report;
      if (errorCode) *errorCode = QStringLiteral("pi_config_budget_exceeded");
      return false;
    }
    if (!checkedAdd(ledger.piRetainedHistoryBytes, deltaHistoryBytes, &report.piRetainedHistoryBytesAfter) ||
        report.piRetainedHistoryBytesAfter > kPiMaxRetainedHistoryBytes) {
      if (budgetOut) *budgetOut = report;
      if (errorCode) *errorCode = QStringLiteral("pi_history_budget_exceeded");
      return false;
    }
  } else {
    report.piConfigBytesAfter = snapshot.wireBytes;
    if (report.piConfigBytesAfter > kPiMaxConfigBytes) {
      if (budgetOut) *budgetOut = report;
      if (errorCode) *errorCode = QStringLiteral("pi_config_budget_exceeded");
      return false;
    }
    report.piRetainedHistoryBytesAfter = ledger.piRetainedHistoryBytes;
  }

  const QString prompt = promptBuilder ? promptBuilder(specs) : QString();
  const ContextProjection projection = projectChatRequest(session, prompt, specs, turnConfig, limits);
  report.requestBodyBytes = projection.diagnostics.requestBodyBytes;
  if (!projection.diagnostics.sendable) {
    if (budgetOut) *budgetOut = report;
    if (errorCode) {
      if (projection.diagnostics.rejectionCode == QLatin1String("tool_declarations_exceed_budget") ||
          report.declarationBytes > limits.maxToolDeclarationsBytes)
        *errorCode = QStringLiteral("declaration_budget_exceeded");
      else if (projection.diagnostics.rejectionCode == QLatin1String("request_body_exceeds_byte_budget"))
        *errorCode = QStringLiteral("request_body_budget_exceeded");
      else
        *errorCode = projection.diagnostics.rejectionCode;
    }
    return false;
  }

  if (budgetOut) *budgetOut = report;
  if (errorCode) errorCode->clear();
  return true;
}

bool finalizeSnapshot(quint64 revision,
                      QVector<ToolWireEntry> entries,
                      ToolDeclarationSnapshot *out,
                      QString *errorCode) {
  entries = sortCanonicalEntries(entries);
  qsizetype wireTotal = 0;
  for (const ToolWireEntry &entry : entries) {
    if (!checkedAdd(wireTotal, entry.wireBytes, &wireTotal)) {
      if (errorCode) *errorCode = QStringLiteral("wire_size_overflow");
      return false;
    }
  }
  ToolDeclarationSnapshot snap;
  snap.revision = revision;
  snap.entries = std::move(entries);
  snap.wireBytes = wireTotal;
  snap.declarationBytes = toolDeclarationBytes(snap.specs());
  snap.digest = computeToolSnapshotDigest(revision, snap.entries);
  if (out)
    *out = std::move(snap);
  if (errorCode)
    errorCode->clear();
  return true;
}

} // namespace

const QStringList &pinnedCoreToolNames() {
  static const QStringList kPinned = {
      QLatin1String(kCapabilityInspectTool),
      QStringLiteral("paleo.read_result"),
      QLatin1String(kSelectToolsTool),
  };
  return kPinned;
}

bool ToolWireEntry::sameWireBytes(const ToolWireEntry &other) const {
  return name == other.name && description == other.description &&
         parametersJson == other.parametersJson;
}

QVector<AiToolSpec> ToolDeclarationSnapshot::specs() const {
  QVector<AiToolSpec> out;
  out.reserve(entries.size());
  for (const ToolWireEntry &entry : entries)
    out.append(entry.spec);
  return out;
}

QStringList ToolDeclarationSnapshot::toolNames() const {
  QStringList names;
  names.reserve(entries.size());
  for (const ToolWireEntry &entry : entries)
    names.append(entry.name);
  return names;
}

bool ToolDeclarationSnapshot::contains(const QString &name) const {
  for (const ToolWireEntry &entry : entries)
    if (entry.name == name)
      return true;
  return false;
}

AiToolSpec ToolDeclarationSnapshot::findSpec(const QString &name) const {
  for (const ToolWireEntry &entry : entries)
    if (entry.name == name)
      return entry.spec;
  return {};
}

bool checkedAdd(qsizetype a, qsizetype b, qsizetype *out) {
  if (a < 0 || b < 0)
    return false;
  if (a > std::numeric_limits<qsizetype>::max() - b)
    return false;
  if (out)
    *out = a + b;
  return true;
}

QByteArray buildToolSnapshotDigestPreimage(quint64 revision, const QVector<ToolWireEntry> &entries) {
  static const char kHeader[] = "paleo.pi-tool-snapshot.v1";
  QByteArray preimage;
  preimage.append(kHeader, sizeof(kHeader)); // 包含末尾 '\0' 共 26 字节
  appendUint64LE(preimage, revision);
  appendUint32LE(preimage, static_cast<quint32>(entries.size()));
  for (const ToolWireEntry &entry : entries) {
    const QByteArray nameUtf8 = entry.name.toUtf8();
    const QByteArray descUtf8 = entry.description.toUtf8();
    const QByteArray &paramsJson = entry.parametersJson;
    appendUint32LE(preimage, static_cast<quint32>(nameUtf8.size()));
    preimage.append(nameUtf8);
    appendUint32LE(preimage, static_cast<quint32>(descUtf8.size()));
    preimage.append(descUtf8);
    appendUint32LE(preimage, static_cast<quint32>(paramsJson.size()));
    preimage.append(paramsJson);
  }
  return preimage;
}

QString computeToolSnapshotDigest(quint64 revision, const QVector<ToolWireEntry> &entries) {
  const QByteArray preimage = buildToolSnapshotDigestPreimage(revision, entries);
  return QString::fromLatin1(QCryptographicHash::hash(preimage, QCryptographicHash::Sha256).toHex());
}

bool wireEntryFromSpec(const AiToolSpec &spec, ToolWireEntry *out, QString *errorCode) {
  if (spec.name.isEmpty()) {
    if (errorCode) *errorCode = QStringLiteral("invalid_tool_spec");
    return false;
  }
  const QByteArray nameUtf8 = spec.name.toUtf8();
  const QByteArray descUtf8 = spec.description.toUtf8();
  const QByteArray paramsJson = QJsonDocument(spec.toJsonSchema()).toJson(QJsonDocument::Compact);
  if (nameUtf8.size() > kMaxJsonBlobBytes || descUtf8.size() > kMaxJsonBlobBytes ||
      paramsJson.size() > kMaxJsonBlobBytes) {
    if (errorCode) *errorCode = QStringLiteral("wire_size_overflow");
    return false;
  }
  qsizetype wireBytes = 0;
  if (!checkedAdd(nameUtf8.size(), descUtf8.size(), &wireBytes) ||
      !checkedAdd(wireBytes, paramsJson.size(), &wireBytes)) {
    if (errorCode) *errorCode = QStringLiteral("wire_size_overflow");
    return false;
  }
  if (out) {
    out->name = spec.name;
    out->description = spec.description;
    out->parametersJson = paramsJson;
    out->wireBytes = wireBytes;
    out->spec = spec;
  }
  if (errorCode)
    errorCode->clear();
  return true;
}

QJsonObject ToolSelectionPlanResult::toToolPayload() const {
  QJsonArray rejectedArray;
  for (const ToolSelectionRejection &r : rejected) {
    QJsonObject obj{
        {QStringLiteral("id"), r.id},
        {QStringLiteral("code"), r.code},
        {QStringLiteral("detail"), r.detail},
    };
    if (!r.identifierKind.isEmpty())
      obj.insert(QStringLiteral("identifier_kind"), r.identifierKind);
    if (!r.suggestedTools.isEmpty())
      obj.insert(QStringLiteral("suggested_tools"), QJsonArray::fromStringList(r.suggestedTools));
    rejectedArray.append(obj);
  }
  QJsonObject budgetObj{
      {QStringLiteral("declaration_bytes"), static_cast<qint64>(budget.declarationBytes)},
      {QStringLiteral("declaration_limit"), static_cast<qint64>(budget.declarationLimit)},
      {QStringLiteral("request_body_bytes"), static_cast<qint64>(budget.requestBodyBytes)},
      {QStringLiteral("request_body_limit"), static_cast<qint64>(budget.requestBodyLimit)},
      {QStringLiteral("pi_tool_count"), budget.piToolCount},
      {QStringLiteral("pi_tool_count_limit"), budget.piToolCountLimit},
      {QStringLiteral("max_single_schema_bytes"), static_cast<qint64>(budget.maxSingleSchemaBytes)},
      {QStringLiteral("pi_single_schema_limit"), static_cast<qint64>(budget.piSingleSchemaLimit)},
      {QStringLiteral("next_snapshot_wire_bytes"), static_cast<qint64>(budget.nextSnapshotWireBytes)},
      {QStringLiteral("pi_config_bytes_after"), static_cast<qint64>(budget.piConfigBytesAfter)},
      {QStringLiteral("pi_config_limit"), static_cast<qint64>(budget.piConfigLimit)},
      {QStringLiteral("delta_history_bytes"), static_cast<qint64>(budget.deltaHistoryBytes)},
      {QStringLiteral("pi_retained_history_bytes_after"), static_cast<qint64>(budget.piRetainedHistoryBytesAfter)},
      {QStringLiteral("pi_retained_history_limit"), static_cast<qint64>(budget.piRetainedHistoryLimit)},
  };
  QJsonObject payload{
      {QStringLiteral("contract"), QStringLiteral("paleo.tool-selection.v1")},
      {QStringLiteral("ok"), ok},
      {QStringLiteral("code"), code},
      {QStringLiteral("changed"), changed},
      {QStringLiteral("revision"), static_cast<qint64>(snapshot.revision)},
      {QStringLiteral("digest"), snapshot.digest},
      {QStringLiteral("activeTools"), QJsonArray::fromStringList(snapshot.toolNames())},
      {QStringLiteral("addedTools"), QJsonArray::fromStringList(addedTools)},
      {QStringLiteral("removedTools"), QJsonArray::fromStringList(removedTools)},
      {QStringLiteral("pinnedCore"), QJsonArray::fromStringList(pinnedCore)},
      {QStringLiteral("rejected"), rejectedArray},
      {QStringLiteral("budget"), budgetObj},
      {QStringLiteral("no_execution_ticket"), true},
  };
  if (!mode.isEmpty())
    payload.insert(QStringLiteral("mode"), mode);
  if (!field.isEmpty())
    payload.insert(QStringLiteral("field"), field);
  return payload;
}

ToolSelectionPlanResult buildInitialSnapshot(const QVector<AiToolSpec> &availableTools,
                                             const ChatSession &session,
                                             const LlmConfig &turnConfig,
                                             const ToolPromptBuilder &promptBuilder,
                                             const ContextProjectionLimits &limits) {
  ToolSelectionPlanResult result;
  result.pinnedCore = pinnedCoreToolNames();
  const QHash<QString, AiToolSpec> availableByName = indexSpecs(availableTools);

  QVector<ToolWireEntry> initialEntries;
  for (const QString &core : pinnedCoreToolNames()) {
    if (!availableByName.contains(core)) {
      result.code = QStringLiteral("core_tool_unavailable");
      result.rejected.append({core, QStringLiteral("tool_unavailable"),
                              QStringLiteral("missing_from_available_tools"), {}, {}});
      return result;
    }
    ToolWireEntry entry;
    QString err;
    if (!wireEntryFromSpec(availableByName.value(core), &entry, &err)) {
      result.code = err;
      return result;
    }
    initialEntries.append(entry);
  }
  const QString queryName = QStringLiteral("paleo.query_project");
  if (availableByName.contains(queryName)) {
    ToolWireEntry entry;
    QString err;
    if (!wireEntryFromSpec(availableByName.value(queryName), &entry, &err)) {
      result.code = err;
      return result;
    }
    initialEntries.append(entry);
  }

  QString finalizeErr;
  if (!finalizeSnapshot(1, std::move(initialEntries), &result.snapshot, &finalizeErr)) {
    result.code = finalizeErr;
    return result;
  }

  QString budgetErr;
  if (!evaluateSnapshotBudgets(result.snapshot, ToolSelectionLedger{}, 0, session, turnConfig,
                               promptBuilder, limits, false, &result.budget, &budgetErr)) {
    result.code = budgetErr;
    return result;
  }

  result.ok = true;
  result.changed = true;
  result.code = QStringLiteral("ok");
  return result;
}

ToolSelectionPlanResult planToolSelection(const ToolDeclarationSnapshot &activeSnapshot,
                                          const ToolSelectionLedger &ledger,
                                          const QVector<AiToolSpec> &availableTools,
                                          const QJsonObject &arguments,
                                          const ChatSession &session,
                                          const LlmConfig &turnConfig,
                                          const ToolPromptBuilder &promptBuilder,
                                          const ToolReadinessLookup &readinessLookup,
                                          const ContextProjectionLimits &limits) {
  ToolSelectionPlanResult result;
  result.snapshot = activeSnapshot;
  result.pinnedCore = pinnedCoreToolNames();

  QString argField;
  const QString argErr = validateToolSelectionArguments(arguments, &argField);
  if (!argErr.isEmpty()) {
    result.code = argErr;
    result.field = argField;
    return result;
  }

  const QString mode = arguments.value(QStringLiteral("mode")).toString();
  result.mode = mode;

  QStringList requested;
  QSet<QString> seenRequested;
  const QJsonArray rawTools = arguments.value(QStringLiteral("tools")).toArray();
  for (const QJsonValue &v : rawTools) {
    const QString name = v.toString();
    if (!seenRequested.contains(name)) {
      seenRequested.insert(name);
      requested.append(name);
    }
  }

  const QSet<QString> pinnedSet(pinnedCoreToolNames().cbegin(), pinnedCoreToolNames().cend());
  const QHash<QString, AiToolSpec> availableByName = indexSpecs(availableTools);
  const QHash<QString, AiToolSpec> builtinByName = indexSpecs(builtinAiToolSpecs());
  QHash<QString, ToolWireEntry> activeByName;
  for (const ToolWireEntry &entry : activeSnapshot.entries)
    activeByName.insert(entry.name, entry);

  QString primaryRejectCode;
  if (mode == QLatin1String("remove")) {
    for (const QString &name : requested) {
      if (pinnedSet.contains(name)) {
        if (primaryRejectCode.isEmpty())
          primaryRejectCode = QStringLiteral("core_tool_protected");
        result.rejected.append({name, QStringLiteral("core_tool_protected"),
                                QStringLiteral("pinned_core_tool_cannot_be_removed"), {}, {}});
      } else if (!availableByName.contains(name) && !activeByName.contains(name)) {
        const auto rej = classifyNonSelectableId(name, builtinByName, availableTools, readinessLookup);
        if (primaryRejectCode.isEmpty())
          primaryRejectCode = rej.code;
        result.rejected.append(rej);
      }
    }
  } else {
    for (const QString &name : requested) {
      if (!availableByName.contains(name)) {
        const auto rej = classifyNonSelectableId(name, builtinByName, availableTools, readinessLookup);
        if (primaryRejectCode.isEmpty())
          primaryRejectCode = rej.code;
        result.rejected.append(rej);
      }
    }
  }

  if (!result.rejected.isEmpty()) {
    result.code = primaryRejectCode;
    return result;
  }

  QHash<QString, ToolWireEntry> nextByName;
  if (mode == QLatin1String("add")) {
    nextByName = activeByName;
    for (const QString &name : requested) {
      ToolWireEntry entry;
      QString err;
      ToolSelectionRejection rej;
      if (!buildSelectedWireEntry(name, activeByName, availableByName, &entry, &err, &rej)) {
        result.code = err;
        if (!rej.code.isEmpty())
          result.rejected.append(rej);
        return result;
      }
      nextByName.insert(name, entry);
    }
  } else if (mode == QLatin1String("replace")) {
    for (const QString &core : pinnedCoreToolNames()) {
      if (activeByName.contains(core)) {
        nextByName.insert(core, activeByName.value(core));
      } else if (availableByName.contains(core)) {
        ToolWireEntry entry;
        QString err;
        if (!wireEntryFromSpec(availableByName.value(core), &entry, &err)) {
          result.code = err;
          return result;
        }
        nextByName.insert(core, entry);
      } else {
        result.code = QStringLiteral("core_tool_unavailable");
        return result;
      }
    }
    for (const QString &name : requested) {
      if (pinnedSet.contains(name))
        continue;
      ToolWireEntry entry;
      QString err;
      ToolSelectionRejection rej;
      if (!buildSelectedWireEntry(name, activeByName, availableByName, &entry, &err, &rej)) {
        result.code = err;
        if (!rej.code.isEmpty())
          result.rejected.append(rej);
        return result;
      }
      nextByName.insert(name, entry);
    }
  } else { // remove
    nextByName = activeByName;
    for (const QString &name : requested)
      nextByName.remove(name);
  }

  QVector<ToolWireEntry> nextEntries = sortCanonicalEntries(nextByName.values());
  bool identical = nextEntries.size() == activeSnapshot.entries.size();
  if (identical) {
    for (qsizetype i = 0; i < nextEntries.size(); ++i) {
      if (!nextEntries[i].sameWireBytes(activeSnapshot.entries[i])) {
        identical = false;
        break;
      }
    }
  }

  if (identical) {
    const ChatSession evalSession = planningSessionWithAnsweredCalls(session);
    result.ok = true;
    result.changed = false;
    result.code = QStringLiteral("no_op");
    result.snapshot = activeSnapshot;
    evaluateSnapshotBudgets(activeSnapshot, ledger, 0, evalSession, turnConfig, promptBuilder, limits,
                            false, &result.budget, nullptr);
    result.budget.piConfigBytesAfter = ledger.turnConfigBytesUsed;
    result.budget.piRetainedHistoryBytesAfter = ledger.piRetainedHistoryBytes;
    return result;
  }

  QStringList added;
  QStringList removed;
  for (const ToolWireEntry &entry : nextEntries)
    if (!activeByName.contains(entry.name))
      added.append(entry.name);
  for (const ToolWireEntry &entry : activeSnapshot.entries)
    if (!nextByName.contains(entry.name))
      removed.append(entry.name);

  ToolDeclarationSnapshot candidate;
  QString finalizeErr;
  if (!finalizeSnapshot(activeSnapshot.revision + 1, std::move(nextEntries), &candidate, &finalizeErr)) {
    result.code = finalizeErr;
    return result;
  }

  const ChatSession evalSession = planningSessionWithAnsweredCalls(session);
  const qsizetype deltaHistory = computeHistoryDeltaBytes(candidate.entries, added, removed);
  QString budgetErr;
  if (!evaluateSnapshotBudgets(candidate, ledger, deltaHistory, evalSession, turnConfig, promptBuilder,
                               limits, true, &result.budget, &budgetErr)) {
    result.code = budgetErr;
    result.snapshot = activeSnapshot;
    return result;
  }

  result.ok = true;
  result.changed = true;
  result.code = QStringLiteral("ok");
  result.snapshot = std::move(candidate);
  result.addedTools = std::move(added);
  result.removedTools = std::move(removed);
  result.deltaHistoryBytes = deltaHistory;
  return result;
}

ToolSelectionPlanResult commitTimeVerifySelection(const StagedToolSelection &staged,
                                                  const ToolDeclarationSnapshot &activeSnapshot,
                                                  const ToolSelectionLedger &ledger,
                                                  const QVector<AiToolSpec> &availableTools,
                                                  const ChatSession &session,
                                                  const LlmConfig &turnConfig,
                                                  const ToolPromptBuilder &promptBuilder,
                                                  const ToolReadinessLookup &readinessLookup,
                                                  const ContextProjectionLimits &limits) {
  ToolSelectionPlanResult result;
  result.mode = staged.mode;
  result.pinnedCore = pinnedCoreToolNames();
  result.snapshot = activeSnapshot;
  result.addedTools = staged.addedTools;
  result.removedTools = staged.removedTools;
  result.deltaHistoryBytes = staged.deltaHistoryBytes;

  if (staged.snapshot.revision != activeSnapshot.revision + 1) {
    result.code = QStringLiteral("stale_snapshot_revision");
    return result;
  }
  const QHash<QString, AiToolSpec> availableByName = indexSpecs(availableTools);
  for (const QString &added : staged.addedTools) {
    if (!availableByName.contains(added)) {
      result.code = QStringLiteral("tool_became_unavailable");
      const QString detail = readinessLookup ? readinessLookup(added) : QString();
      result.rejected.append({added, QStringLiteral("tool_unavailable"),
                              detail.isEmpty() ? QStringLiteral("unavailable_at_commit_time") : detail,
                              {}, {}});
      return result;
    }
  }
  for (const QString &core : pinnedCoreToolNames()) {
    if (!staged.snapshot.contains(core)) {
      result.code = QStringLiteral("core_tool_protected");
      return result;
    }
  }

  QString budgetErr;
  if (!evaluateSnapshotBudgets(staged.snapshot, ledger, staged.deltaHistoryBytes, session,
                               turnConfig, promptBuilder, limits, true, &result.budget, &budgetErr)) {
    result.code = budgetErr;
    return result;
  }

  result.ok = true;
  result.changed = true;
  result.code = QStringLiteral("ok");
  result.snapshot = staged.snapshot;
  return result;
}

} // namespace paleo::chat
