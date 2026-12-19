// 层：功能
#pragma once
#include "domain/paleoexport.h"
#include "ai/chat/chatmessage.h"
#include "ai/chat/domaintools.h"
#include "chattoolselection.h"
#include "services/piconversation.h"
#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>

class PaleoTaskService;
class PaleoTask;
// The Pi conversation loop. No model settings/auth client or tool executor
// lives here: the existing controller receives requests and remains authority.
class PALEO_DOMAIN_MAPPING_WF_EXPORT PiChatBridge : public QObject {
  Q_OBJECT
public:
  explicit PiChatBridge(QObject *parent = nullptr);
  ~PiChatBridge() override;
  QString start(const paleo::pi::RuntimeConfig &, PaleoTaskService *, const QString &session,
      const QString &turn, const QVector<AiToolSpec> &, std::function<bool()> contextCurrent);
  QString startWithSnapshot(const paleo::pi::RuntimeConfig &, PaleoTaskService *, const QString &session,
      const QString &turn, const paleo::chat::ToolDeclarationSnapshot &, std::function<bool()> contextCurrent);
  bool busy() const { return m_active; }
  bool isSwitchingTools() const {
    return m_active && (m_phase == Phase::AwaitBoundary || m_phase == Phase::BoundarySnapshotBegin ||
                        m_phase == Phase::BoundaryConfiguring || m_phase == Phase::BoundarySnapshotCommit);
  }
  const paleo::chat::ToolDeclarationSnapshot &activeSnapshot() const { return m_activeSnapshot; }
  bool modelDelta(const QString &);
  bool modelFinished(const QVector<ChatToolCall> &, const QString &reason);
  void modelFailed(const QString &code);
  bool toolFinished(const ChatToolCall &, bool ok, const QString &modelContent);
  bool reuseActiveSnapshot();
  bool stageSnapshot(const paleo::chat::ToolDeclarationSnapshot &nextSnapshot);
  void abort(bool explicitUser);
  // G2 测试缝：受控进程内 peer 取代 Node 会话 worker（仅测试注入，生产为
  // 空）。桥的相位/控制/清理记账全部保持真实路径；driver 在 worker 线程只
  // 经线程安全 channel（takeOutgoing/acceptPeer）与 task->cancelRequested()
  // 交互，notify 即生产路径的 incoming 通知（投递到宿主线 drain），返回值
  // 空 = ok，否则为 ConversationResult.code。
  using WorkerDriver = std::function<QString(PaleoTask *, const std::shared_ptr<paleo::pi::ConversationChannel> &,
                                             const std::function<void()> &)>;
  void setWorkerDriver(WorkerDriver driver) { m_workerDriver = std::move(driver); }
signals:
  void userCancelRequested(); // Task Center cancellation also stops the host model and tool.
  void modelRequested();
  void toolRequested(const ChatToolCall &);
  void turnBoundaryReached(int nextRound, quint64 activeRevision, const QString &activeDigest);
  void snapshotActivated(quint64 revision, const QString &digest);
  void finished(const QString &code);
  void failed(const QString &code); // Immediate host interruption; cleanup finishes asynchronously.
  // G2-W5：收尾补充——worker 侧报了与终态主因不同的失败（如进程回收失败）
  // 时各发一次，供诊断呈现；不改变 finished 的主因，也不撤销已提交工具。
  void cleanupNotice(const QString &workerCode);
private:
  enum class Phase {
    Opening,
    SnapshotBegin,
    Configuring,
    SnapshotCommit,
    AwaitModel,
    Model,
    AwaitTool,
    Tool,
    AwaitBoundary,
    BoundarySnapshotBegin,
    BoundaryConfiguring,
    BoundarySnapshotCommit,
    AwaitIdle,
    Closing,
    Closed
  };
  void drain();
  void frame(const QJsonObject &);
  bool sendSnapshotBegin();
  void configureNext();
  bool send(const QString &, const QJsonObject & = {});
  void fail(const QString &);
  void controlTick();
  void flushModel();
  std::shared_ptr<paleo::pi::ConversationChannel> m_channel;
  QPointer<PaleoTask> m_task;
  QPointer<PaleoTaskService> m_service;
  paleo::chat::ToolDeclarationSnapshot m_activeSnapshot;
  paleo::chat::ToolDeclarationSnapshot m_pendingSnapshot;
  qsizetype m_turnConfigBytesUsed = 0;
  QVector<ChatToolCall> m_calls;
  QHash<QString, QJsonObject> m_completed;
  std::function<bool()> m_contextCurrent;
  WorkerDriver m_workerDriver;
  QTimer m_timer;
  QElapsedTimer m_controlAge;
  quint64 m_generation = 0, m_round = 0;
  int m_definition = 0, m_nextCall = 0;
  Phase m_phase = Phase::Closed;
  QString m_failure;
  QString m_pendingText, m_modelReason;
  qsizetype m_pendingTextBytes = 0;
  int m_sentCalls = 0;
  bool m_modelEnding = false;
  bool m_drainScheduled = false;
  bool m_active = false;
};
