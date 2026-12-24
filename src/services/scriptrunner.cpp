// 层：数据
#include "scriptrunner.h"

#include "pythonenv.h"
#include "scriptprocessscope.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>

#include <memory>

#ifdef Q_OS_UNIX
#include <csignal>
#include <unistd.h>
#endif

namespace
{
  // 取消/超时的优雅退出窗口：terminate（Unix=进程组 SIGTERM）后给脚本
  // finally/atexit 清理机会，仍未退出再 kill。
  constexpr int kKillGraceMs = 2000;
  // Windows：主进程退出后给 Job 内残留后代的有界收敛窗口（#960）。
  constexpr int kTreeReapMs = 3000;
  // 无换行输出的半行缓冲上限（#479）：巨量无换行输出（如误把二进制写进
  // stdout）不得无上限积攒——超限即按「强制行」冲刷，单行长度恒有界，
  // 恶意/失控脚本不再能把宿主内存吃穿。
  constexpr qsizetype kMaxLineBytes = 1024 * 1024;
} // namespace

struct ScriptRunnerService::Run
{
  qint64 id = 0;
  RunRequest request;
  QProcess *proc = nullptr;
  QTimer *timeoutTimer = nullptr;
  QTimer *killTimer = nullptr;
  // 本次运行的进程树所有权（Windows=创建时 Job 归属；Unix=空操作）。
  // launch 时才创建：排队项不占系统资源，取消出队即无痕释放。
  std::unique_ptr<ScriptProcessScope> scope;
  QByteArray outBuffer; // 行组包残留（跨 readyRead 的半行）
  QByteArray errBuffer;
  bool cancelRequested = false;
  bool timedOut = false;
  bool finishing = false; // finishRun 收尾中（cancel 此时无意义且会谎报状态）
  qint64 pid = 0;
};

ScriptRunnerService::ScriptRunnerService(QObject *parent) : QObject(parent) {}

ScriptRunnerService::~ScriptRunnerService()
{
  m_shuttingDown = true;
  // 排队项直接丢弃（宿主退出，不再发信号）；运行项强制整组回收。
  qDeleteAll(m_queue);
  m_queue.clear();
  for (Run *run : std::as_const(m_running))
  {
    if (run->timeoutTimer)
    {
      run->timeoutTimer->stop();
      delete run->timeoutTimer;
      run->timeoutTimer = nullptr;
    }
    if (run->killTimer)
    {
      run->killTimer->stop();
      delete run->killTimer;
      run->killTimer = nullptr;
    }
    if (run->proc)
    {
      run->proc->disconnect(this);
      clearProcessLaunchModifier(run->proc);
#ifdef Q_OS_UNIX
      if (run->pid > 0)
        ::kill(-run->pid, SIGKILL);
#endif
      // Windows：先整树终止再有界等待——析构不依赖已停止的事件循环派发
      // 清理信号，也不无限等（kTreeReapMs 内收敛，句柄关闭另有内核兜底）。
      if (run->scope)
      {
        run->scope->terminateTree();
        run->scope->waitForTreeIdle(kTreeReapMs);
      }
      run->proc->kill();
      run->proc->waitForFinished(1000);
      delete run->proc;
      run->proc = nullptr;
    }
    delete run;
  }
  m_running.clear();
}

qint64 ScriptRunnerService::start(const RunRequest &request, QString *error)
{
  const auto fail = [error](const QString &reason) -> qint64 {
    if (error)
      *error = reason;
    return 0;
  };
  if (m_shuttingDown)
    return fail(tr("脚本运行服务正在关闭"));
  QString scriptPath = request.scriptPath;
  if (QDir(scriptPath).isRelative() && !request.workingDir.isEmpty())
    scriptPath = QDir(request.workingDir).absoluteFilePath(scriptPath);
  const QFileInfo scriptInfo(scriptPath);
  if (scriptPath.isEmpty() || !scriptInfo.isFile())
    return fail(tr("脚本文件不存在：%1").arg(request.scriptPath));
  QString interpreter = request.interpreter;
  if (interpreter.isEmpty())
    interpreter = PythonEnvService::findBasePython();
  if (interpreter.isEmpty())
    return fail(tr("未找到 Python 解释器——请安装 Python 3，或设置 PALEO_PYTHON "
                   "环境变量指向解释器"));
  if (!QFileInfo(interpreter).isExecutable())
    return fail(tr("Python 解释器不可执行：%1").arg(interpreter));

  auto *run = new Run;
  run->id = m_nextId++;
  run->request = request;
  run->request.scriptPath = scriptInfo.absoluteFilePath();
  run->request.interpreter = interpreter;
  if (run->request.workingDir.isEmpty())
    run->request.workingDir = scriptInfo.absolutePath();

  if (m_running.size() >= m_maxConcurrent)
  {
    m_queue.append(run);
    // 入队后 run 归队列所有：updateBusy()/runQueued 的槽可能同步 cancel 并删除 run。
    const qint64 runId = run->id;
    const QString scriptPath = run->request.scriptPath;
    updateBusy();
    if (isQueued(runId))
      emit runQueued(runId, scriptPath);
    return runId;
  }
  m_running.append(run);
  launch(run);
  updateBusy();
  return run->id;
}

void ScriptRunnerService::cancel(qint64 runId)
{
  for (int i = 0; i < m_queue.size(); ++i)
  {
    Run *run = m_queue.at(i);
    if (run->id != runId)
      continue;
    m_queue.removeAt(i);
    const QString scriptPath = run->request.scriptPath;
    delete run;
    emit runFinished(runId, scriptPath, -1, false, true, false);
    updateBusy();
    return;
  }
  Run *run = findRun(runId);
  if (!run || run->finishing)
    return; // finishing：退出收尾（冲刷输出）中，取消无意义且会谎报状态
  run->cancelRequested = true;
  terminateGracefully(run);
}

bool ScriptRunnerService::isRunning(qint64 runId) const { return findRun(runId) != nullptr; }

bool ScriptRunnerService::isQueued(qint64 runId) const
{
  for (const Run *run : m_queue)
  {
    if (run->id == runId)
      return true;
  }
  return false;
}

int ScriptRunnerService::runningCount() const { return int(m_running.size()); }
int ScriptRunnerService::queuedCount() const { return int(m_queue.size()); }

qint64 ScriptRunnerService::processId(qint64 runId) const
{
  const Run *run = findRun(runId);
  return run ? run->pid : 0;
}

void ScriptRunnerService::setMaxConcurrent(int n)
{
  n = qBound(1, n, 4);
  if (n == m_maxConcurrent)
    return;
  m_maxConcurrent = n;
  pumpQueue();
  updateBusy();
}

ScriptRunnerService::Run *ScriptRunnerService::findRun(qint64 runId) const
{
  for (Run *run : m_running)
  {
    if (run->id == runId)
      return run;
  }
  return nullptr;
}

void ScriptRunnerService::updateBusy()
{
  const bool busy = !m_running.isEmpty() || !m_queue.isEmpty();
  if (busy == m_busy)
    return;
  m_busy = busy;
  emit busyChanged(busy);
}

void ScriptRunnerService::pumpQueue()
{
  while (m_running.size() < m_maxConcurrent && !m_queue.isEmpty())
  {
    Run *run = m_queue.takeFirst();
    m_running.append(run);
    launch(run);
  }
}

void ScriptRunnerService::launch(Run *run)
{
  auto *proc = new QProcess(this);
  run->proc = proc;
  run->scope = std::make_unique<ScriptProcessScope>();
  proc->setProcessChannelMode(QProcess::SeparateChannels);
#ifdef Q_OS_UNIX
  // 独立进程组：取消/超时时整组回收脚本拉起的子进程，不留孤儿。
  proc->setChildProcessModifier([] { ::setsid(); });
#endif
  // Windows：创建时 Job 归属（JOB_LIST 属性）——首条脚本指令可能执行之前
  // 树已可回收；归属/属性失败由修饰器以 FailedToStart 拒绝，不回退。
  run->scope->configure(*proc);
  auto env = QProcessEnvironment::systemEnvironment();
  // 无缓冲保证流式回传的时效；不落 __pycache__ 污染脚本目录。Python 3 子进程
  // IO 统一 UTF-8（#479）：管道编码钉死，宿主侧 fromUtf8——Windows 非 UTF-8
  // locale 下中文脚本输出不再乱码。
  env.insert(QStringLiteral("PYTHONUNBUFFERED"), QStringLiteral("1"));
  env.insert(QStringLiteral("PYTHONDONTWRITEBYTECODE"), QStringLiteral("1"));
  env.insert(QStringLiteral("PYTHONIOENCODING"), QStringLiteral("utf-8"));
  proc->setProcessEnvironment(env);
  proc->setWorkingDirectory(run->request.workingDir);

  connect(proc, &QProcess::started, this, [this, run] {
    if (!run->proc)
      return;
    run->pid = run->proc->processId();
    // started 送达前已被取消/超时：terminateGracefully 已在 pid==0 时跑过
    //（terminate 落空、killTimer 已武装），此刻 pid 就位——补整组 SIGTERM，
    // 不再等满优雅窗口。若 killTimer 已耗尽（spawn 慢于优雅窗口，SIGKILL 档
    // 在 pid==0 时落空、单发不再武装），递进链在此闭合：直接整组 SIGKILL，
    // 保证忽略 SIGTERM 的脚本也必然了结。
    if ((run->cancelRequested || run->timedOut) && run->pid > 0)
    {
      const bool graceElapsed = run->killTimer && !run->killTimer->isActive();
#ifdef Q_OS_UNIX
      ::kill(-run->pid, graceElapsed ? SIGKILL : SIGTERM);
      if (graceElapsed)
        run->proc->kill();
#else
      if (graceElapsed)
      {
        run->scope->terminateTree(); // 整树强停：脚本拉起的后代一并了结
        run->proc->kill();
      }
      else
        run->proc->terminate();
#endif
    }
  });
  connect(proc, &QProcess::readyReadStandardOutput, this,
          [this, run] { drainChannel(run, false, false); });
  connect(proc, &QProcess::readyReadStandardError, this,
          [this, run] { drainChannel(run, true, false); });
  // FailedToStart 一律排队送达：Windows 上 CreateProcess 失败在 start()
  // 内同步发出 errorOccurred，直连会让 finishRun 在 start() 返回前就发
  // runFinished 并释放 run——launch() 尾部的 runStarted 随之读到已释放
  // 内存，且顺序倒成「先结束后开始」。排队后两端恒为 runStarted→
  // runFinished；按 id 回查而非捕获裸指针，run 已了结则静默。
  const qint64 runId = run->id;
  connect(
      proc, &QProcess::errorOccurred, this,
      [this, runId](QProcess::ProcessError err) {
        if (err != QProcess::FailedToStart)
          return;
        if (Run *r = findRun(runId))
          finishRun(r, -1, true);
      },
      Qt::QueuedConnection);
  connect(proc, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this,
          [this, run](int exitCode, QProcess::ExitStatus status) {
            finishRun(run, exitCode, status != QProcess::NormalExit);
          });
  if (run->request.timeoutMs > 0)
  {
    run->timeoutTimer = new QTimer(proc);
    run->timeoutTimer->setSingleShot(true);
    connect(run->timeoutTimer, &QTimer::timeout, this, [this, run] {
      run->timedOut = true;
      terminateGracefully(run);
    });
    run->timeoutTimer->start(run->request.timeoutMs);
  }
  // start() 之后不再触碰 run：先取走发信号所需的值（防御同步回调路径）。
  const QString scriptPath = run->request.scriptPath;
  proc->start(run->request.interpreter, QStringList{scriptPath} + run->request.args);
  emit runStarted(runId, scriptPath);
}

void ScriptRunnerService::drainChannel(Run *run, bool stderrChannel, bool flush)
{
  QProcess *proc = run->proc;
  if (!proc)
    return;
  QByteArray &buffer = stderrChannel ? run->errBuffer : run->outBuffer;
  buffer += stderrChannel ? proc->readAllStandardError() : proc->readAllStandardOutput();
  int nl = -1;
  while ((nl = buffer.indexOf('\n')) >= 0)
  {
    QByteArray line = buffer.left(nl);
    buffer.remove(0, nl + 1);
    if (line.endsWith('\r'))
      line.chop(1);
    emit runOutput(run->id, QString::fromUtf8(line), stderrChannel);
  }
  // 半行超限（#479）：不等换行，按 kMaxLineBytes 强制切块冲刷，缓冲恒有界。
  while (!flush && buffer.size() > kMaxLineBytes)
  {
    const QByteArray line = buffer.left(kMaxLineBytes);
    buffer.remove(0, kMaxLineBytes);
    emit runOutput(run->id, QString::fromUtf8(line), stderrChannel);
  }
  if (flush && !buffer.isEmpty())
  {
    QByteArray line = buffer;
    buffer.clear();
    if (line.endsWith('\r'))
      line.chop(1);
    emit runOutput(run->id, QString::fromUtf8(line), stderrChannel);
  }
}

void ScriptRunnerService::terminateGracefully(Run *run)
{
  if (!run->proc || run->killTimer)
    return;
#ifdef Q_OS_UNIX
  if (run->pid > 0)
    ::kill(-run->pid, SIGTERM); // 整组：脚本拉起的子进程一并收到
  else
    run->proc->terminate();
#else
  run->proc->terminate();
#endif
  run->killTimer = new QTimer(run->proc);
  run->killTimer->setSingleShot(true);
  connect(run->killTimer, &QTimer::timeout, this, [this, run] {
    QProcess *proc = run->proc;
    if (!proc)
      return;
#ifdef Q_OS_UNIX
    if (run->pid > 0)
      ::kill(-run->pid, SIGKILL);
#endif
    // Windows：递进终止档整树强停（TerminateJobObject），proc->kill() 保留
    // Qt 侧 CrashExit 语义（被强杀的运行对观察者仍是 crashed=true）。
    run->scope->terminateTree();
    proc->kill();
  });
  run->killTimer->start(kKillGraceMs);
}

void ScriptRunnerService::finishRun(Run *run, int exitCode, bool crashed)
{
  QProcess *proc = run->proc;
  if (!proc)
    return; // 已了结（防御：finished 与 FailedToStart 不会双发）
  run->finishing = true;
  // 冲刷残余输出：残缺行作为最后一行发出，保持整行纪律。
  drainChannel(run, false, true);
  drainChannel(run, true, true);
  run->proc = nullptr;
  if (run->timeoutTimer)
  {
    run->timeoutTimer->stop();
    delete run->timeoutTimer;
    run->timeoutTimer = nullptr;
  }
  if (run->killTimer)
  {
    run->killTimer->stop();
    delete run->killTimer;
    run->killTimer = nullptr;
  }
  proc->disconnect(this);
  // 释放修饰器闭包持有的 scope 状态，再让 QProcess 按自身节奏销毁。
  clearProcessLaunchModifier(proc);
  // 整树收敛（#960）：主进程先退、后代仍存活/持有输出管道时在此强停 +
  // 有界等待，确认本次运行的后代已回收后才对外发终结信号——runFinished
  // 即「该运行的进程树已了结」。超时仍有存活则如实告警，句柄关闭由
  // KILL_ON_JOB_CLOSE 兜底，不伪称排空成功。
#ifdef Q_OS_UNIX
  // Unix：组 id 在成员存活期间不可被新会话复用，kill(-pid) 只会命中本组
  // 残留成员（主进程已退，对其为空操作）；全组已退时 ESRCH 无害。
  if (run->pid > 0)
    ::kill(-run->pid, SIGKILL);
#endif
  const bool treeReclaimed = run->scope ? run->scope->reclaim(kTreeReapMs) : true;
  if (!treeReclaimed)
  {
    qWarning("scriptrunner: run %lld process tree still busy after reclamation",
             static_cast<long long>(run->id));
    crashed = true;
  }
  const qint64 id = run->id;
  const QString scriptPath = run->request.scriptPath;
  const bool cancelled = run->cancelRequested && !run->timedOut;
  const bool timedOut = run->timedOut;
  m_running.removeAll(run);
  proc->deleteLater();
  // timers 已停且删、proc 已 disconnect——没有任何挂起路径会再触碰
  // run（全部同线程直连），直接释放（scope 随之关闭 Job 句柄）。
  delete run;
  if (!treeReclaimed)
    emit runOutput(id, tr("无法确认 Python 进程树已完成清理。"), true);
  emit runFinished(id, scriptPath, exitCode, crashed, cancelled, timedOut);
  pumpQueue();
  updateBusy();
}
