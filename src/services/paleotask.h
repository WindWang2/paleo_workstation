// 层：数据
#pragma once
#include "domain/paleoexport.h"
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QVariantMap>
#include <atomic>
#include <deque>

class PaleoTaskService;

// services/paleotask — PaleoTask：单个异步任务的状态/进度/取消句柄（PR-1.2 自
// paleotaskservice.h 原样拆出）。只观察任务进度、取消或持有 QPointer<PaleoTask>
// 的 TU 直接包含本头，不必连带包含 PaleoTaskService 的调度/线程池/保留策略定义。
// paleotaskservice.h 包含本头，未迁移调用方源码完全兼容。

class PALEO_RUNTIME_HOST_EXPORT PaleoTask : public QObject
{
  Q_OBJECT
public:
  enum class State { Running, Succeeded, Failed, Cancelled };

  // D4.6 优先级（QThreadPool 语义：高优先级先出队）。用户交互路径 High/
  // Normal，预取与后台扫描 Low。
  enum class Priority { Low = 0, Normal = 1, High = 2 };
  enum class Scope { Document, Application };
  Scope scope() const { return m_scope; }

  qint64 id() const { return m_id; }
  QString title() const { return m_title; }
  QString layerId() const { return m_layerId; }
  // Owner-thread navigation metadata; never used as a catalog identity or worker input.
  QVariantMap navigationContext() const { return m_navigationContext; }
  void setNavigationContext(const QVariantMap &context) { m_navigationContext = context; emit changed(); }
  State state() const { return m_state; }
  QString errorText() const { return m_error; }
  QString detailText() const { return m_detail; }
  qint64 bytesDone() const { return m_bytesDone; }
  qint64 bytesTotal() const { return m_bytesTotal; }
  // bytesTotal>0 → 字节百分比；无总量运行中 → -1（面板跑马灯）；
  // Succeeded → 100；Failed/Cancelled → 停在最后进度。
  int percent() const;
  QString etaText() const; // 「约 Ns」/「约 Nm」/「--」（速率未知或已结束）
  bool running() const { return m_state == State::Running; }
  // quiet：交互内嵌任务（切片/剖面解码/预取等）——照常进任务页列表、可取消，
  // 但不触发主窗口任务中心自动露出（交互控件自带进度语义，弹出会打断操作）。
  bool quiet() const { return m_quiet; }
  // 发起时的任务会话号（PaleoTaskService::session()）。消费点：JobRunner
  // 的 commit 入口比对 task->session() != service->session() 即按过期丢弃
  // （#235——取消投递与自然完成之间的窄窗防线）。其他提交路径如需同款
  // 防线，自行在登记入口比对，勿假设框架已兜底。
  quint64 session() const { return m_session; }
  // 统一 stale-session 判定：文档任务必须与当前服务会话一致；Application 任务
  // 不随工程切换失效。供 raw start/beginExternal 的提交点复用。
  bool belongsToSession(const PaleoTaskService *service) const;

  bool cancellable() const { return m_cancellable.load(); }
  void setCancellable(bool value) {
    m_cancellable.store(value);
    emit changed();
  }
  Q_INVOKABLE void requestCancel();
  bool cancelRequested() const { return m_cancel.load(); }
  // Host session/shutdown interruption stops existing workers without recording
  // a permanent user cancellation. A later requestCancel() upgrades this flag.
  bool explicitCancelRequested() const { return m_explicitCancel.load(); }
  void requestInterruption(); // Host-only lifecycle interruption; no invokable UI entry.

  // worker 侧上报：非 GUI 线程可直调，内部排队回主线程。
  void reportBytes(qint64 done, qint64 total);
  void reportDetail(const QString &detail);
  // D4.3 阶段化进度：stage 用标准词表（scan/parse/index/decode/hash/build/
  // publish）；percent 无意义时 -1（字节进度仍走 reportBytes）。ETA 面不替
  // 换——阶段是给人看的分组，速率仍按字节估。
  void reportStage(const QString &stage, int percent = -1);
  QString stage() const { return m_stage; }
  int stagePercent() const { return m_stagePercent; }
  bool isFinished() const { return m_state != State::Running; }

  // 外部驱动任务（PaleoTaskService::beginExternal）的终态上报：主线程调用，
  // 与 reportBytes 同走排队，保证进度先于终态落地。cancelRequested() 为真 →
  // Cancelled（忽略 error）；error 非空 → Failed；否则 Succeeded。池内任务
  // 由服务统一判终态，不要对 start() 出来的任务调它。
  void finishExternal(const QString &error = QString());
  // Owner-thread publication may fail after worker success. Flips a Succeeded
  // task to Failed/Cancelled and emits changed() — finished() is NOT re-emitted
  // (终态信号只发一次，见 applyFinish). Ordering contract (#159): observers
  // connected to finished() AFTER the creating start()/beginExternal() call
  // returns are invoked after the owner's commit step and read the final state;
  // observers connected earlier (e.g. inside a taskAdded slot) run before
  // publication — they must re-read state()/errorText() on changed().
  void failPublication(const QString &error);
  void discardPublication();
  // 测试/诊断直构（full-audit F14 回归用；生产创建走
  // PaleoTaskService::createTask 单口，不经此）。
  static PaleoTask *forTesting(const QString &title = {})
  { return new PaleoTask(0, title, QString(), nullptr); }
  // 无父、不登记服务的「worker 侧代理」任务（PW-009）：外部驱动作业把它交给
  // worker 线程（由 shared_ptr 保活，删除经 deleteLater 回到创建线程），真实
  // 任务只在主线程被访问——避免 worker 对 QPointer<PaleoTask> 判空后再用的
  // UAF 竞争。调用方负责把代理的进度转发给真实任务、把取消转发给代理。
  static PaleoTask *detachedProxy(const QString &title = {})
  { return new PaleoTask(0, title, QString(), nullptr); }

signals:
  void changed();
  void finished(); // 终态后读 state()/errorText()
  // 取消或宿主中断首次生效时发（任务页「取消」按钮 / 会话切换 / 关停）。池内
  // 任务靠 worker 自查 cancelRequested()；外部驱动任务靠此信号中止自己的 IO。
  void cancelAsked();

private:
  friend class PaleoTaskService;
  PaleoTask(qint64 id, const QString &title, const QString &layerId,
            QObject *parent);
  Q_INVOKABLE void applyProgress(qint64 done, qint64 total);
  Q_INVOKABLE void applyDetail(const QString &detail);
  Q_INVOKABLE void applyStage(const QString &stage, int percent);
  Q_INVOKABLE void applyFinish(const QString &error);

  qint64 m_id;
  QString m_title, m_layerId, m_error, m_detail;
  QVariantMap m_navigationContext;
  QString m_stage;
  int m_stagePercent = -1;
  State m_state = State::Running;
  bool m_quiet = false;
  Scope m_scope = Scope::Document;
  quint64 m_session = 0;
  std::atomic_bool m_cancel{false};
  std::atomic_bool m_explicitCancel{false};
  std::atomic_bool m_cancellable{true};
  std::atomic<qint64> m_lastStageReport{0};
  qint64 m_bytesDone = 0, m_bytesTotal = -1;
  double m_rateBytesPerSec = -1.0; // 最近 ≤10s 窗口字节速率；-1 不可估
  QElapsedTimer m_clock;
  std::deque<QPair<qint64, qint64>> m_etaSamples; // (elapsedMs, bytesDone)
};
