// 层：测试壳
#pragma once

// 起一个仓库钉住的 VDB 本机模拟器（vendor/vdb-simulator），给要对真实平台收发的测试用：
// tst_vdbgateway_contract（网关契约）和 tst_vdbshellwiring（真实壳上的端到端下载）。
// 两个端口都取临时端口，就绪后从 ready 文件读回来；状态目录是临时的，每次都是一个新的平台。
// 用到它的测试目标各自定义 PALEO_VDB_SIMULATOR_DEFAULT（仓库里的模拟器目录）。
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QTemporaryDir>
#include <QTest>

#include "../../src/domain/vdbtypes.h"

namespace paleo::vdb::test {

class Simulator {
public:
  // 默认用仓库钉住的子模块 vendor/vdb-simulator；PALEO_VDB_SIMULATOR_DIR 可以指到别的 checkout。
  static QString root() {
    return qEnvironmentVariable("PALEO_VDB_SIMULATOR_DIR", QStringLiteral(PALEO_VDB_SIMULATOR_DEFAULT));
  }
  static bool available() { return QFileInfo::exists(root() + QStringLiteral("/server.py")); }

  // 没检出模拟器时明确失败并说明怎么补（设计 §9：不静默跳过）。
  static void requireAvailable() {
    if (!available())
      QFAIL("VDB simulator is missing: run git submodule update --init -- vendor/vdb-simulator (needs Python 3.10+)");
  }

  // extraArguments 是模拟器的故障开关（server.py --help）：--lose-first-submit-reply、--require-metadata、
  // --conversion-error <类型> 等。
  bool start(const QStringList &extraArguments = {}) {
    const QString directory = root();
    // 解释器沿用仓库给每个 ctest 注入的 PALEO_PYTHON（cmake/paleo-test-infra.cmake）；PATH 上排在
    // 最前的 python 在 Windows 上可能是 OSGeo4W 的那个，换个工作目录它起不来。专用覆盖优先。
    const QString python = qEnvironmentVariable("PALEO_VDB_SIMULATOR_PYTHON",
                                                qEnvironmentVariable("PALEO_PYTHON", QStringLiteral("python")));
    const QString ready = m_dir.filePath(QStringLiteral("ready.json"));
    QDir().mkpath(m_dir.filePath(QStringLiteral("state")));
    m_process.setProcessChannelMode(QProcess::MergedChannels);
    m_process.setWorkingDirectory(directory);
    QStringList arguments{directory + QStringLiteral("/server.py"),
                          QStringLiteral("--state"), m_dir.filePath(QStringLiteral("state")),
                          QStringLiteral("--helper-port"), QStringLiteral("0"),
                          QStringLiteral("--port"), QStringLiteral("0"),
                          QStringLiteral("--ready-file"), ready};
    arguments += extraArguments;
    m_process.start(python, arguments);
    if (!m_process.waitForStarted(10000)) return false;
    // 解释器起不来的（缺依赖、参数不对）会自己退出：别干等满 30 秒，马上按失败回报。
    for (int waited = 0; waited < 600 && !QFileInfo::exists(ready) && m_process.state() == QProcess::Running;
         ++waited)
      QTest::qWait(50);
    QFile file(ready);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const auto facts = QJsonDocument::fromJson(file.readAll()).object();
    m_settings.software = QStringLiteral("paleo-vdb-fixture");
    m_settings.softwareVersion = QStringLiteral("1.0.0");
    m_settings.baseUrl = facts.value(QStringLiteral("base")).toString();
    m_settings.helperPort = facts.value(QStringLiteral("helperPort")).toInt();
    m_settings.developmentHttp = true;
    return !m_settings.baseUrl.isEmpty() && m_settings.helperPort > 0;
  }

  ~Simulator() {
#ifdef Q_OS_WIN
    // Windows 上 terminate() 拦不住控制台里的 Python（没有窗口可关），直接结束进程。
    m_process.kill();
#else
    m_process.terminate();
#endif
    if (!m_process.waitForFinished(3000)) {
      m_process.kill();
      m_process.waitForFinished(1000);
    }
  }

  // 起不来时把模拟器自己打印的也带上（合并了标准输出和标准错误），别只剩一句 Unknown error。
  QString failure() {
    m_process.waitForFinished(200);
    const auto output = QString::fromLocal8Bit(m_process.readAllStandardOutput());
    return output.trimmed().isEmpty() ? m_process.errorString()
                                      : QStringLiteral("%1\n%2").arg(m_process.errorString(), output.trimmed());
  }

  const VdbConnectionSettings &settings() const { return m_settings; }

  // 模拟器的状态库（sqlite）。应答丢了的时候 workstation 手里没有日志号，“平台上只有一份、
  // 只收到一次提交”只能从平台那边数：logs 表按资源号数，wire_audit 表按路由数。
  QString stateDatabase() const { return m_dir.filePath(QStringLiteral("state/simulator.sqlite")); }

  // 模拟器到此刻的输出（访问日志、报错）：断言失败时带在消息里。读过就没有了。
  QString output() { return QString::fromUtf8(m_process.readAllStandardOutput()); }

  QString filePath(const QString &name) const {
    QDir().mkpath(m_dir.filePath(QStringLiteral("download")));
    return m_dir.filePath(QStringLiteral("download/") + name);
  }

private:
  QTemporaryDir m_dir;
  QProcess m_process;
  VdbConnectionSettings m_settings;
};

} // namespace paleo::vdb::test
