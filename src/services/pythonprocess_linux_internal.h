// 层：数据
#pragma once
#include "pythonprocess_internal.h"
#include <QJsonObject>
#include <QProcess>
#include <QProcessEnvironment>
#include <QVector>

namespace paleo::python::process_detail::linux_native {
struct Fd {
  int value=-1;
  explicit Fd(int fd=-1):value(fd) {}
  ~Fd();
  Fd(const Fd &)=delete;
};
// Execution authority belongs to the caller. A prepared launch never grants it.
// Strong sandbox preparation must not fall back to trusted preparation.
struct Prepared {
  QString unit;
  QStringList arguments;
  QProcessEnvironment environment;
  QJsonObject helperProfile;
  std::shared_ptr<Fd> filter, blockRead, blockWrite;
  QVector<int> imageFds;
  qint64 fileBytes=0;
};
QJsonObject verifiedHelpers();
// 空串表示某一锁定快照的哈希已命中。否则按 bwrap、systemd 工具、libseccomp、哈希不符的顺序给原因。
QString linuxHelperLockReason();
// readiness 的分项诊断：presence/hash/user-manager 各自独立报告，调用方仍以 code fail-closed。
QJsonObject linuxHelperLockDiagnostics();
QProcessEnvironment helperEnvironment();
QStringList scopeArguments(const QString &unit,const ExecutionPolicy &policy);
QString prepareEnvelope(const Launch &request,Prepared &prepared);
QString verifyResourceLimits(const QString &directory,const ExecutionPolicy &policy);
void configureProcess(QProcess &process,const Prepared &prepared,const ExecutionPolicy &policy);
ProcessResult runPreparedChild(const Launch &request,Prepared &prepared);
}
