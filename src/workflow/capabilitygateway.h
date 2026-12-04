// 层：功能
// workflow/capabilitygateway.h — 试点能力的准备、执行、操作身份与预算。
// 不建立第二套算法注册表或任务线程池。
#pragma once

#include "../services/algorithmcontract.h"
#include "../services/capabilityspec.h"
#include "capabilityplan.h"

#include <QJsonObject>
#include <QJsonArray>
#include <QByteArrayView>
#include <QMutex>
#include <QSet>
#include <QString>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

#include <functional>
#include <memory>

class DataCatalog;
class ProjectWriteClaim;
namespace paleo::document { class DocumentSession; }

namespace paleo::capability {

struct ResolvedSeismicTraceInput;
struct SeismicTraceSelection;

struct ExecuteRequest {
  QString capabilityId;
  int contractVersion = 1;
  QString documentId;
  QString callerScope;
  QString clientRequestId;
  QString bindingMode;
  QString bindingId;
  QString frozenHead;
  QString currentHead;
  QVariantMap parameters;
  QVariantMap inputs;
  QString publishIntent; // prepare | compute-only | publish。空表示 prepare（约束）或既有计算（时深/地震）
  bool presentOk = true;
  std::function<bool()> cancelled;
  // 宿主在运行标记落下之后调用，便于把取消打进正在跑的循环。不是模型参数。
  std::function<void(const QString &operationId)> onRunning;
  QString operationDir;
  DataCatalog *catalog = nullptr;
  QString projectDir;
  std::shared_ptr<const ProjectWriteClaim> writeClaim; // host-only, never decoded from JSON
  // Synchronous worker-only sink for actual numerical values; owns no QObject,
  // Catalog or presentation callback. Empty means the legacy summary-only path.
  std::function<QString(const QString &portId, QByteArrayView bytes)> stageBytes;
  std::shared_ptr<const ResolvedSeismicTraceInput> seismicTrace;
};

struct ExecuteResult {
  bool ok = false;
  QString code;
  QString operationId;
  QString execution;
  QString commitState;
  QString presentation;
  QString requestHash;
  bool cacheHit = false;
  bool recomputed = false;
  QVariantMap summary;
  QVector<ContractIssue> issues;
  QByteArray responseJson;
};

// 宿主线程上已经冻结的点与约束。不含 Qgs 类型，避免网关再散布 QGIS 头。
struct FrozenIdwJob {
  QVariantList points; // x, y, z, well_id
  QVariantList lines;  // wkt, type
  QString field = QStringLiteral("z");
  double cellSize = 0;
  double aniso = 2;
  QString outputPath;
  QString gridWkt;
  std::function<bool()> cancelled;
};

struct FrozenIdwResult {
  bool ok = false;
  bool cancelled = false; // #1022：取消只看这个标志，不看中英文消息子串
  QString code;
  QString rasterPath;
  int width = 0;
  int height = 0;
  QString receipts;
};

FrozenIdwResult runFrozenConstraintIdw(const FrozenIdwJob &job);

class ProcessBudgetLedger {
public:
  static ProcessBudgetLedger &instance();
  void setLimit(qint64 bytes);
  qint64 limit() const;
  qint64 reserved() const;
  bool tryReserve(qint64 bytes);
  void release(qint64 bytes);

private:
  ProcessBudgetLedger() = default;
  mutable QMutex m_mutex;
  qint64 m_limit = 256LL * 1024LL * 1024LL;
  qint64 m_reserved = 0;
};

class OperationLog {
public:
  struct Record {
    int schemaVersion = 1;
    QString operationId;
    QString key;
    QString requestHash;
    QString execution;
    QString commitState;
    QString presentation;
    QString code;
    int computeCount = 0;
    QByteArray summaryJson;
    QString documentId, callerScope, clientRequestId;
    QString capabilityId, implementationVersion, planHash, storeGeneration;
    int contractVersion = 1;
    quint64 stateRevision = 0;
    QString ownerAttempt, ownerProcess;
    bool cancelRequested = false;
    QJsonObject frozenRequest, stagePlan, preparedManifest, artifactManifest, presentationIntent;
    QJsonObject externalRequest; // frozen IDs/hashes only, never credentials
    QJsonObject remoteCompletionProof; // direct synchronous response, bound to frozen request hash
    QString remoteJobId, externalOutcome;
    QJsonArray events;
    bool operator==(const Record &) const = default;
  };
  struct Accept {
    QString code;
    Record record;
  };
  // G4：磁盘读取状态的可区分诊断。found 之外的三种 code 供调用方区分
  // "日志不可读/损坏"、"目标记录被隔离（身份不明，不得二次立项）"与
  // "确实不存在"。安全 ID 形态本身不授予任何读取或执行权限。
  struct RecordLookup {
    QString code; // found | operation_not_found | operation_log_unavailable | operation_record_quarantined
    Record record;
  };
  struct JournalHealth {
    QString code; // ok | operation_log_unavailable | operation_log_quarantined
    int quarantined = 0;
  };
  // H4（只读发现薄缝）：一次加锁、一次加载得到的当前作用域一致快照。records
  // 仅含合法 schema v2 且 document/caller 精确匹配的记录；quarantinedIds 只在
  // 进程内用于区分"锚点被隔离"与"不存在"（与 lookupRecordById 同口径），
  // 永不投影给模型。scopedDigest 是本作用域记录与隔离事实的 SHA-256，作为
  // 快照身份——刻意不覆盖其他 document/caller 的行，使其不成为他人操作
  // 变化的旁路信号；全部出自同一次加载，不含跨次拼接。本调用不写盘、
  // 不 mkpath、不对账。
  struct ScopedSnapshot {
    QString code; // ok | operation_log_unavailable
    QByteArray scopedDigest;
    int quarantinedRows = 0;
    QSet<QString> quarantinedIds;
    QVector<Record> records;
  };

  explicit OperationLog(const QString &directory);
  OperationLog(const QString &directory, const QString &projectDir,
               std::shared_ptr<const ProjectWriteClaim> claim);
  // 测试故障注入：先放过 succeedBeforeFail 次 operations.json 写入，再让下一次失败且不改文件。
  // 负数关闭。缓存文件失败不会撤销已经写上的 operation 回执。
  static void armOperationFileWriteFault(int succeedBeforeFail);
  Accept accept(const QString &documentId, const QString &callerScope, const QString &clientRequestId,
                const QString &requestHash);
  Record recordById(const QString &operationId);
  RecordLookup lookupRecordById(const QString &operationId);
  JournalHealth journalHealth();
  ScopedSnapshot snapshotScope(const QString &documentId, const QString &callerScope);
  Record artifactOwner(const QString &documentId, const QString &callerScope, const QString &relativePath);
  Accept lookup(const QString &documentId, const QString &callerScope, const QString &clientRequestId);
  Accept acceptDurable(const Record &seed);
  enum class Transition { Advance, Resume, Reconcile };
  QString saveDurable(const Record &record, quint64 expectedRevision, const QString &expectedAttempt,
                      Record *current = nullptr, Transition transition = Transition::Advance);
  bool ownsWrites() const;
  // current receives the persisted record, including on a rejected transition.
  bool save(const Record &record, Record *current = nullptr);
  QString cancel(const QString &operationId);
  QByteArray cacheGet(const QString &fingerprint);
  void cachePut(const QString &fingerprint, const QByteArray &summaryJson);

private:
  bool projectPathSafe(const QString &path) const;
  bool loadOperations();
  bool persistOperations() const;
  QString m_path;
  QString m_cachePath;
  QString m_projectDir;
  std::shared_ptr<const ProjectWriteClaim> m_claim;
  QHash<QString, Record> m_byKey;
  QHash<QString, QString> m_idToKey;
  // 本次 loadOperations() 的隔离结论：被拒记录的安全 ID 形态（仅用于把
  // "目标被隔离"与"确实不存在"区分开）；原始行永不回写。
  QSet<QString> m_quarantinedIds;
  QSet<QString> m_quarantinedKeys;
  int m_quarantinedRows = 0; // 包括无法确定任何身份字段的坏行。
};

QVariantMap effectiveScalarParams(const QString &algorithmId, int contractVersion, const QVariantMap &user,
                                  QString *code);

ExecuteResult execute(const ExecuteRequest &request);
// Resolve the document's source on the owner thread and retain only immutable
// value references for the computation worker.
QString bindSeismicTrace(ExecuteRequest &request, const document::DocumentSession &document,
                        const SeismicTraceSelection &selection);
ExecuteResult executePlan(const ExecuteRequest &host, const QVector<PlanNode> &nodes, const QVector<PlanEdge> &edges);
QByteArray boundToolResponse(const QJsonObject &object, int budgetBytes = 64 * 1024);
// Converts a chat request without reading model data or starting work.
// An empty object indicates that the host can dispatch the returned value.
QJsonObject prepareChatToolRequest(ExecuteRequest &out, const QString &toolName, const QJsonObject &arguments,
                                   const QString &hostScope, const QString &documentId, const QString &operationDir,
                                   const QString &hostHead = QString());
// Parse only. The product caller must submit this value to CapabilityHost;
// no actor, path, alleged current head or execution permission is supplied here.
QJsonObject prepareHostedChatToolRequest(ExecuteRequest &out,const QString &toolName,const QJsonObject &arguments);
QJsonObject chatToolResponse(const ExecuteResult &result);
// hostHead 由宿主传入。arguments 里的 current_head 不作为提交事实。
QJsonObject runChatTool(const QString &toolName, const QJsonObject &arguments, const QString &hostScope,
                        const QString &documentId, const QString &operationDir,
                        const QString &hostHead = QString(),
                        const std::function<bool()> &cancelled = {},
                        DataCatalog *catalog = nullptr, const QString &projectDir = QString());
bool cancelRequested(const QString &operationId);
void noteIssuedResult(const QString &documentId, const QString &path);
bool isIssuedResult(const QString &documentId, const QString &path);

} // namespace paleo::capability
