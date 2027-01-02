// 层：功能
#pragma once
#include "domain/paleoexport.h"
#include "remotepredictionservice.h"
#include <QObject>
#include <QPointer>
#include <QString>
#include <QThreadPool>
#include <QUrl>
#include <QVector>
#include <atomic>
#include <memory>
#include <vector>

class QNetworkAccessManager;
class QNetworkReply;
class QTimer;
class PaleoOnnxService;

// ai/ — 远端推理路由（原 goal/ai-geological-assist 范围6，方向51 重写传输为异步）。
//
// 策略：先健康检查（/health，超时判死）→ 健康走远端预测（/predict，超时判
// 失败）→ 任一环节失败且允许降级 → 本地同网格重跑（请求须携带 samples 数据
// ——没有数据就不造假，如实失败）。全部环节错误链保留原始信息。无默认外网
// 端点：base URL 由调用方显式给（测试用 loopback）。
//
// 方向51 两条硬约束：
//  ① 全链路异步：传输不许阻塞任何线程（旧实现嵌套事件循环等
//     QNetworkReply::finished，GUI 线程会被卡拉住）。超时用 QTimer 判，
//     取消/重入用轮次号（runId）作废迟到的应答。
//  ② 本地降级抽象化：router 只认 LocalPredictor 接口，不再直接调 ORT——
//     没有 ONNX 运行库的构建里降级语义仍可被测（桩 Predictor 走同一条路）。

// ---------------------------------------------------------------------------
// LocalPredictor — 本地降级引擎接口（实现见 onnxlocalpredictor.cpp（ORT））
// ---------------------------------------------------------------------------
class LocalPredictor {
public:
  virtual ~LocalPredictor();
  // 引擎在场且可跑；返回 false = 降级不可用（router 走如实失败，不造假）。
  virtual bool isConfigured() const = 0;
  // 结果 method 字段（如 "local-ort:seg3"），同时用于 lastRoute()。
  virtual QString engineId() const = 0;
  // 同网格重跑：成功填 cells（columns×rows 行主序相码；nodata 记 -9999——
  // 与远端 PW-124 的逐像元口径一致，255 只是模型内部未分类哨兵，不外泄）。
  virtual bool predict(const RemotePredictionRequest &request,
                       QVector<int> &cells, QString *error) = 0;
  // 可选协作取消：router 取消/析构时通知在飞降级尽快返回；默认空实现（实现方可
  // 覆写检查取消位，避免退出被长推理阻塞）。
  virtual void cancel() {}
};

// ---------------------------------------------------------------------------
// RemoteTransport — 传输抽象（异步；测试注入 loopback 假服务器）
// ---------------------------------------------------------------------------
class PALEO_DOMAIN_SERVICES_EXPORT RemoteTransport : public QObject {
  Q_OBJECT
public:
  explicit RemoteTransport(QObject *parent = nullptr);
  ~RemoteTransport() override;
  // 三个方法都立即返回；结果经信号回。runId 是**调用方给的轮次号**，
  // 实现必须在信号里原样带回——调用方据此丢弃上一轮迟到的应答
  // （取消/重入后到达的结果绝不能被当成新结论）。
  virtual void healthCheck(int timeoutMs, quint64 runId) = 0;
  virtual void predict(const RemotePredictionRequest &request, int timeoutMs,
                       quint64 runId) = 0;
  // 中止进行中的请求（不等也不回信号）；由 router 的 cancel() 调用。
  virtual void abort() = 0;
signals:
  void healthDone(quint64 runId, bool ok, const QString &error);
  void wellPredictDone(quint64 runId, const QVariantList &points);
  void predictDone(quint64 runId, const QVector<int> &cells,
                   const QString &error);
};

// HTTP 实现（QNetworkAccessManager）。全异步：finished 信号处理 + QTimer
// 超时；超时先 bump 世代号再 abort，保证 finishing 的 reply 被判为过期。
class PALEO_DOMAIN_SERVICES_EXPORT HttpRemoteTransport : public RemoteTransport {
  Q_OBJECT
public:
  explicit HttpRemoteTransport(const QUrl &base, QObject *parent = nullptr);
  ~HttpRemoteTransport() override;
  void healthCheck(int timeoutMs, quint64 runId) override;
  void predict(const RemotePredictionRequest &request, int timeoutMs,
               quint64 runId) override;
  void abort() override;

  // 诊断：传输层自身的作废计数（测试可按此断言 abort 确实发生过）。
  int generation() const { return m_generation; }

  // 响应体上限（默认 64 MiB，#469）。超限在**接收途中**即 abort 并如实报错——
  // QNetworkReply 默认把整个响应体缓冲进内存，只在 finished 时检查等于没闸。
  static constexpr qint64 kDefaultMaxResponseBytes = 64ll * 1024 * 1024;
  void setMaxResponseBytes(qint64 bytes) { m_maxResponseBytes = bytes > 0 ? bytes : kDefaultMaxResponseBytes; }
  qint64 maxResponseBytes() const { return m_maxResponseBytes; }

private:
  // 进行中的操作种类：决定超时/结束时应回 healthDone 还是 predictDone。
  enum class Op { None, Health, Predict };
  void begin(int timeoutMs, Op op, QNetworkReply *reply, quint64 runId);

  Op m_op = Op::None;
  quint64 m_runId = 0;       // 在跑那一轮的轮次号（回包原样带回）
  int m_opTimeoutMs = 0;
  int m_gridColumns = 0;
  int m_gridRows = 0;
  bool m_wellsRequest = false;
  QUrl m_base;
  QNetworkAccessManager *m_nam = nullptr;
  QPointer<QNetworkReply> m_reply;
  QTimer *m_timer = nullptr;
  int m_generation = 0;
  qint64 m_maxResponseBytes = kDefaultMaxResponseBytes;
};

// ---------------------------------------------------------------------------
// RemotePredictionRouter — 实现既有 RemotePredictionService 接口
// （mappingworkbench 消费面零改动）
// ---------------------------------------------------------------------------
class PALEO_DOMAIN_SERVICES_EXPORT RemotePredictionRouter : public RemotePredictionService {
  Q_OBJECT
public:
  explicit RemotePredictionRouter(RemoteTransport *transport,
                                  QObject *parent = nullptr);
  ~RemotePredictionRouter() override;

  // 本地降级引擎（可选；所有权不转移）。router 只按接口调用。
  void setLocalPredictor(LocalPredictor *predictor);
  // ORT 便捷构造：内部建 OnnxLocalPredictor（实现在 onnxlocalpredictor.cpp，
  // 无 ONNX 运行库的构建不编译该 TU）。
  void setLocalFallback(PaleoOnnxService *onnx, const QString &model);
  void setFallbackEnabled(bool enabled); // 默认 true（绑了本地才有意义）
  void setHealthTimeoutMs(int ms) { m_healthTimeoutMs = ms; }
  void setPredictTimeoutMs(int ms) { m_predictTimeoutMs = ms; }
  int healthTimeoutMs() const { return m_healthTimeoutMs; }
  int predictTimeoutMs() const { return m_predictTimeoutMs; }

  void start(const RemotePredictionRequest &request) override;
  void cancel() override;
  // 当前链是否仍在跑（cancel 后为 false）。
  bool busy() const { return m_running; }

  // 诊断：最近一次请求走了哪条路（"remote" / "<engineId>" / 空）。
  QString lastRoute() const { return m_lastRoute; }

private:
  void beginChain(quint64 runId, const RemotePredictionRequest &request);
  void onHealth(quint64 runId, bool ok, const QString &error);
  void onPredict(quint64 runId, const QVector<int> &cells,
                 const QString &error);
  void degradeOrDie(quint64 runId, const QString &stageName,
                    const QString &stageError);
  // #479：本地降级推理经专用单线程池跑（SHA256 全读+会话构建+warmup+全网格
  // 推理是秒~分钟级重活，不得在 GUI 线程槽内同步执行）。结果按轮次号排队回
  // router 线程结算——迟到（取消/重入之后）即丢弃，语义与远端迟到回包一致。
  void runLocalFallback(quint64 runId, const RemotePredictionRequest &request,
                        const QString &stageError);
  void settleLocalResult(quint64 runId, const RemotePredictionRequest &request,
                         const QString &stageError, bool ok,
                         const QVector<int> &cells, const QString &localError);
  void settleFail(const QString &reason);

  QPointer<RemoteTransport> m_transport;
  LocalPredictor *m_local = nullptr;             // 非拥有（调用方持有）
  std::unique_ptr<LocalPredictor> m_ownedLocal; // setLocalFallback 建的引擎
  // 重绑后等池排空再释放的旧引擎（在飞降级持其快照；析构序在池之后清空）。
  std::vector<std::unique_ptr<LocalPredictor>> m_retiredLocals;
  // 降级推理专用池（≤1 线程）；堆持有以便析构超时时放弃等待（见 .cpp）。
  std::unique_ptr<QThreadPool> m_fallbackPool;
  // 本轮本地降级任务的取消令牌：cancel() 置真后，尚未开跑的池任务入口即
  // 放弃，不占用单线程降级池；新一轮提交时换新令牌，旧轮次互不影响。
  std::shared_ptr<std::atomic_bool> m_fallbackCancel;
  bool m_fallbackEnabled = true;
  int m_healthTimeoutMs = 2000;
  int m_predictTimeoutMs = 10000;
  QString m_lastRoute;
  RemotePredictionRequest m_request;
  quint64 m_runId = 0;      // 轮次号：每次 start 递增；cancel 置 0 作废在飞的一轮
  quint64 m_nextRunId = 0;  // 只增不复用，避免旧回包撞上新轮次
  bool m_running = false;
  bool m_cancelled = false;
};
