// 层：数据
#include "pythonprocess_linux_internal.h"
#include "pythonprocess_linux_lock.h"
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUuid>
#include <cerrno>
#include <fcntl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/xattr.h>
#include <unistd.h>
#include <algorithm>

namespace paleo::python::process_detail::linux_native {
Fd::~Fd() { if(value>=0)::close(value); }
namespace {
bool trustedParents(const QString &path) {
  auto directory=QFileInfo(path).absolutePath();
  for(;;) {
    const auto raw=QFile::encodeName(directory);struct stat st{};
    if(::stat(raw.constData(),&st)||!S_ISDIR(st.st_mode)||st.st_uid!=0||(st.st_mode&(S_IWGRP|S_IWOTH)))return false;
    if(directory=="/")return true;
    directory=QFileInfo(directory).absolutePath();
  }
}
bool trustedFile(const QJsonObject &row) {
  const auto path=row.value("path").toString();const auto raw=QFile::encodeName(path);
  struct stat st{};
  if(::stat(raw.constData(),&st)||st.st_uid!=0||!S_ISREG(st.st_mode)||
      (st.st_mode&(S_IWGRP|S_IWOTH|S_ISUID|S_ISGID))||st.st_size<1||st.st_size>64*1024*1024||
      QFileInfo(path).canonicalFilePath()!=path||!trustedParents(path))return false;
  const auto capabilities=::getxattr(raw.constData(),"security.capability",nullptr,0);
  if(capabilities>=0||(errno!=ENODATA&&errno!=ENOTSUP))return false;
  QFile file(path);QCryptographicHash hash(QCryptographicHash::Sha256);
  return file.open(QIODevice::ReadOnly)&&hash.addData(&file)&&
    QString::fromLatin1(hash.result().toHex())==row.value("sha256").toString();
}
}
QJsonObject verifiedHelpers() {
  for(const auto &item:QJsonDocument::fromJson(LinuxHelperLock).array()) {
    const auto profile=item.toObject();bool valid=true;
    for(const auto &entry:profile.value("files").toArray())if(!trustedFile(entry.toObject())) {valid=false;break;}
    if(valid)return profile;
  }
  return {};
}
QString linuxHelperLockReason() {
  if (verifiedHelpers().isEmpty()) {
    const bool bwrap = QFileInfo::exists(QStringLiteral("/usr/bin/bwrap"));
    const bool systemd = QFileInfo::exists(QStringLiteral("/usr/bin/systemctl")) &&
                         QFileInfo::exists(QStringLiteral("/usr/bin/systemd-run"));
    const bool seccomp = QFileInfo::exists(QStringLiteral("/usr/lib/libseccomp.so.2.6.0"));
    return linuxHelperLockReasonFromPresence(bwrap, systemd, seccomp, false);
  }
  if (helperEnvironment().isEmpty())
    return QStringLiteral("python_linux_user_manager_missing");
  return {};
}
QJsonObject linuxHelperLockDiagnostics() {
  const bool bwrap = QFileInfo::exists(QStringLiteral("/usr/bin/bwrap"));
  const bool systemd = QFileInfo::exists(QStringLiteral("/usr/bin/systemctl")) &&
                       QFileInfo::exists(QStringLiteral("/usr/bin/systemd-run"));
  const bool seccomp = QFileInfo::exists(QStringLiteral("/usr/lib/libseccomp.so.2.6.0"));
  const bool matched = !verifiedHelpers().isEmpty();
  const bool userManager = !helperEnvironment().isEmpty();
  QJsonObject checks{{"bwrap", bwrap}, {"systemdTools", systemd},
                     {"seccompLibrary", seccomp}, {"helperHashMatched", matched},
                     {"userManager", userManager}};
  QString code = linuxHelperLockReasonFromPresence(bwrap, systemd, seccomp, matched);
  if (code.isEmpty() && !userManager)
    code = QStringLiteral("python_linux_user_manager_missing");
  return {{"code", code.isEmpty() ? QStringLiteral("ok") : code},
          {"ready", code.isEmpty()}, {"checks", checks},
          {"supportedProfiles", QJsonArray{QStringLiteral("bubblewrap 0.12.0 + systemd 261 (261.2-1-arch)"),
                                            QStringLiteral("bubblewrap 0.13.1 + systemd 262 (262.1-1-arch)")}}};
}
QProcessEnvironment helperEnvironment() {
  const auto uid=::getuid();const auto path=QStringLiteral("/run/user/%1").arg(uid);
  const auto raw=QFile::encodeName(path);struct stat st{};
  if(uid==0||::stat(raw.constData(),&st)||!S_ISDIR(st.st_mode)||st.st_uid!=uid||
      (st.st_mode&077)!=0||!QFileInfo::exists(path+"/bus"))return {};
  QProcessEnvironment env;env.insert("LANG","C.UTF-8");env.insert("PATH","/usr/bin");
  env.insert("XDG_RUNTIME_DIR",path);env.insert("DBUS_SESSION_BUS_ADDRESS","unix:path="+path+"/bus");return env;
}
QStringList scopeArguments(const QString &unit,const ExecutionPolicy &p) {
  return {"--user","--scope","--quiet","--collect","--expand-environment=no","--unit="+unit,
    "-p","MemoryMax="+QString::number(p.memoryBytes),"-p","MemorySwapMax=0","-p","TasksMax=8",
    "-p","CPUQuota=100%","-p","RuntimeMaxSec="+QString::number(p.wallSeconds)+"s",
    "-p","TimeoutStopSec=1s","-p","KillMode=control-group","-p","OOMPolicy=kill"};
}
QString verifyResourceLimits(const QString &directory,const ExecutionPolicy &policy) {
  const auto read=[&](const char *name) {
    QFile file(directory+'/'+QLatin1String(name));
    if(!file.open(QIODevice::ReadOnly))return QByteArray();
    const auto bytes=file.read(129);return bytes.size()>128?QByteArray():bytes.trimmed();
  };
  if(read("memory.max")!=QByteArray::number(policy.memoryBytes)||read("memory.swap.max")!="0"||read("pids.max")!="8")
    return "python_linux_resource_limits_unenforced";
  const auto cpu=read("cpu.max").simplified().split(' ');bool quotaValid=false,periodValid=false;
  if(cpu.size()!=2)return "python_linux_resource_limits_unenforced";
  const auto quota=cpu[0].toULongLong(&quotaValid),period=cpu[1].toULongLong(&periodValid);
  if(!quotaValid||!periodValid||!quota||!period||quota>period)return "python_linux_resource_limits_unenforced";
  return {};
}
QString prepareEnvelope(const Launch &request,Prepared &prepared) {
  if(const auto code=request.policy.validate();!code.isEmpty())return code;
  prepared.helperProfile=verifiedHelpers();
  if(prepared.helperProfile.isEmpty())return "python_linux_helpers_untrusted";
  prepared.environment=helperEnvironment();if(prepared.environment.isEmpty())return "python_linux_user_manager_missing";
  int pipe[2];if(::pipe2(pipe,O_CLOEXEC))return "python_linux_barrier_failed";
  prepared.blockRead=std::make_shared<Fd>(pipe[0]);prepared.blockWrite=std::make_shared<Fd>(pipe[1]);
  prepared.unit="paleo-python-"+QUuid::createUuid().toString(QUuid::Id128);
  prepared.arguments=scopeArguments(prepared.unit,request.policy);return {};
}
void configureProcess(QProcess &process,const Prepared &prepared,const ExecutionPolicy &policy) {
  const int filterFd=prepared.filter?prepared.filter->value:-1,blockFd=prepared.blockRead->value;
  const qint64 fileBytes=prepared.fileBytes;
  auto images=prepared.imageFds;std::sort(images.begin(),images.end());
  const int highest=images.isEmpty()?4:images.last();
  process.setProcessEnvironment(prepared.environment);process.setProcessChannelMode(QProcess::SeparateChannels);
  process.setChildProcessModifier([filterFd,blockFd,fileBytes,policy,images,highest,&process] {
    // No allocation or Qt logging after fork. Copies prevent descriptor collisions.
    const int filterCopy=filterFd>=0?::fcntl(filterFd,F_DUPFD_CLOEXEC,5):-1;
    const int blockCopy=::fcntl(blockFd,F_DUPFD_CLOEXEC,5);
    if(blockCopy<0||(filterFd>=0&&(filterCopy<0||::dup2(filterCopy,3)<0))||::dup2(blockCopy,4)<0)
      process.failChildProcessModifier("python process descriptors",errno);
    if(filterFd<0)::close(3);
    qsizetype imageIndex=0;
    for(int fd=5;fd<=highest;++fd) {
      const bool retained=imageIndex<images.size()&&images[imageIndex]==fd;
      if(retained)++imageIndex;
      if(::fcntl(fd,F_SETFD,retained?0:FD_CLOEXEC)<0&&retained)
        process.failChildProcessModifier("python image descriptor",errno);
    }
    const struct rlimit cpu{rlim_t(policy.cpuSeconds),rlim_t(policy.cpuSeconds)},file{rlim_t(fileBytes),rlim_t(fileBytes)},core{0,0};
    if(::setrlimit(RLIMIT_CPU,&cpu)||::setrlimit(RLIMIT_FSIZE,&file)||::setrlimit(RLIMIT_CORE,&core))
      process.failChildProcessModifier("python process limits",errno);
    const struct rlimit descriptors{4096,4096};
    if(!images.isEmpty()&&::setrlimit(RLIMIT_NOFILE,&descriptors))
      process.failChildProcessModifier("python image descriptor limits",errno);
  });
  QProcess::UnixProcessParameters params;
  params.flags=QProcess::UnixProcessFlag::CloseFileDescriptors;params.lowestFileDescriptorToClose=highest+1;
  process.setUnixProcessParameters(params);
}
}
