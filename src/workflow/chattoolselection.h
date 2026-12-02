// 层：功能
#pragma once
#include "../ai/chat/chatmessage.h"
#include "../ai/chat/chatsession.h"
#include "../ai/chat/domaintools.h"
#include "../ai/chat/llmclient.h"
#include "aichatcontextprojection.h"
#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QStringList>
#include <QVector>
#include <functional>

namespace paleo::chat {

inline constexpr int kPiMaxToolCount = 128;
inline constexpr qsizetype kPiMaxSingleSchemaBytes = 16 * 1024;
inline constexpr qsizetype kPiMaxConfigBytes = 512 * 1024;
inline constexpr qsizetype kPiMaxRetainedHistoryBytes = 512 * 1024;

// 受保护的只读核心工具（固定顺序；任何 mode 都不得移除）。
const QStringList &pinnedCoreToolNames();

// 一项序列化冻结后的工具声明。未在后续选择中显式重建的保留条目，
// 原样延续其 description/parametersJson，不静默重投影。
struct ToolWireEntry {
  QString name;
  QString description;
  QByteArray parametersJson;
  qsizetype wireBytes = 0;
  AiToolSpec spec;

  bool sameWireBytes(const ToolWireEntry &other) const;
};

struct ToolDeclarationSnapshot {
  quint64 revision = 0;
  QString digest; // 64 位小写 hex SHA-256（paleo.pi-tool-snapshot.v1 规范前像）
  QVector<ToolWireEntry> entries;
  qsizetype declarationBytes = 0;
  qsizetype wireBytes = 0;

  bool isValid() const { return revision > 0 && digest.size() == 64 && !entries.isEmpty(); }
  QVector<AiToolSpec> specs() const;
  QStringList toolNames() const;
  bool contains(const QString &name) const;
  AiToolSpec findSpec(const QString &name) const;
};

struct ToolSelectionLedger {
  qsizetype turnConfigBytesUsed = 0;
  qsizetype piRetainedHistoryBytes = 0;
  int switchesApplied = 0;
  int switchesRejected = 0;
};

struct ToolSelectionRejection {
  QString id;
  QString code;
  QString detail;
  QString identifierKind;
  QStringList suggestedTools;
};

struct ToolSelectionBudgetReport {
  qsizetype declarationBytes = 0;
  qsizetype declarationLimit = 0;
  qsizetype requestBodyBytes = 0;
  qsizetype requestBodyLimit = 0;
  int piToolCount = 0;
  int piToolCountLimit = kPiMaxToolCount;
  qsizetype maxSingleSchemaBytes = 0;
  qsizetype piSingleSchemaLimit = kPiMaxSingleSchemaBytes;
  qsizetype nextSnapshotWireBytes = 0;
  qsizetype piConfigBytesAfter = 0;
  qsizetype piConfigLimit = kPiMaxConfigBytes;
  qsizetype deltaHistoryBytes = 0;
  qsizetype piRetainedHistoryBytesAfter = 0;
  qsizetype piRetainedHistoryLimit = kPiMaxRetainedHistoryBytes;
};

struct StagedToolSelection {
  QString callId;
  QString mode;
  QStringList requestedTools;
  QStringList addedTools;
  QStringList removedTools;
  ToolDeclarationSnapshot snapshot;
  qsizetype deltaHistoryBytes = 0;
};

struct ToolSelectionPlanResult {
  bool ok = false;
  bool changed = false;
  QString code;
  QString field;
  QString mode;
  ToolDeclarationSnapshot snapshot;
  QStringList addedTools;
  QStringList removedTools;
  QStringList pinnedCore;
  QVector<ToolSelectionRejection> rejected;
  ToolSelectionBudgetReport budget;
  qsizetype deltaHistoryBytes = 0;

  QJsonObject toToolPayload() const;
};

struct ToolSelectionStatus {
  quint64 revision = 0;
  int activeCount = 0;
  int availableCount = 0;
  qsizetype declarationBytes = 0;
  qsizetype declarationLimit = 0;
  qsizetype turnConfigBytesUsed = 0;
  qsizetype turnConfigLimit = kPiMaxConfigBytes;
  bool switching = false;
  QString lastCode;

  bool operator==(const ToolSelectionStatus &other) const = default;
};

// 溢出安全的有界加法。
bool checkedAdd(qsizetype a, qsizetype b, qsizetype *out);

// 构造规范二进制前像并计算 SHA-256（C++ / Pi JS 共用同一 byte-for-byte 规范）：
//   "paleo.pi-tool-snapshot.v1\0" (26B)
// + uint64LE(revision) + uint32LE(count)
// + count * (uint32LE(|nameUtf8|)+nameUtf8 + uint32LE(|descUtf8|)+descUtf8 + uint32LE(|paramsJson|)+paramsJson)
QByteArray buildToolSnapshotDigestPreimage(quint64 revision, const QVector<ToolWireEntry> &entries);
QString computeToolSnapshotDigest(quint64 revision, const QVector<ToolWireEntry> &entries);
bool wireEntryFromSpec(const AiToolSpec &spec, ToolWireEntry *out, QString *errorCode = nullptr);

using ToolPromptBuilder = std::function<QString(const QVector<AiToolSpec> &)>;
using ToolReadinessLookup = std::function<QString(const QString &toolName)>; // 空串 = 当前可执行

// 回合开始（revision=1）确定性核心快照：
// pinnedCore（capability_inspect, read_result, select_tools） + query_project（仅当开局可用）。
ToolSelectionPlanResult buildInitialSnapshot(const QVector<AiToolSpec> &availableTools,
                                             const ChatSession &session,
                                             const LlmConfig &turnConfig,
                                             const ToolPromptBuilder &promptBuilder,
                                             const ContextProjectionLimits &limits = {});

// 对 model 发起的 paleo.select_tools(mode, tools) 做纯规划与原子预算验证（不改控制器状态）。
ToolSelectionPlanResult planToolSelection(const ToolDeclarationSnapshot &activeSnapshot,
                                          const ToolSelectionLedger &ledger,
                                          const QVector<AiToolSpec> &availableTools,
                                          const QJsonObject &arguments,
                                          const ChatSession &session,
                                          const LlmConfig &turnConfig,
                                          const ToolPromptBuilder &promptBuilder,
                                          const ToolReadinessLookup &readinessLookup = {},
                                          const ContextProjectionLimits &limits = {});

// 在 tool group 全部完成并经 G2 saveCurrentSession 落盘后、Pi 边界下发前做最终复核：
// 核对新增工具 live readiness、H1 声明/请求体预算（含本组工具结果后的新 session）与 Pi 累计预算。
ToolSelectionPlanResult commitTimeVerifySelection(const StagedToolSelection &staged,
                                                  const ToolDeclarationSnapshot &activeSnapshot,
                                                  const ToolSelectionLedger &ledger,
                                                  const QVector<AiToolSpec> &availableTools,
                                                  const ChatSession &session,
                                                  const LlmConfig &turnConfig,
                                                  const ToolPromptBuilder &promptBuilder,
                                                  const ToolReadinessLookup &readinessLookup = {},
                                                  const ContextProjectionLimits &limits = {});

} // namespace paleo::chat
