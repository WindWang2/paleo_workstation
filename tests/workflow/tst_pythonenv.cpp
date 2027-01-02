// tst_pythonenv — PythonEnvService（路径契约 / 真实建 venv / 空 requirements
// 安装）与 MamclTool（路径推导 / 旗标 / 缺包失败链）。MAMCL 全链（解包 +
// 真实依赖 + GUI 启动）体量超出单测范畴，由手动验证兜底。
#include "../support/paleo_qtest_batch.h"
#include <QtTest>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QCryptographicHash>
#include <QScopeGuard>

#ifdef Q_OS_UNIX
#include <csignal>
#include <unistd.h>
#endif

#include "../src/services/pythonenv.h"
#include "../src/workflow/mamcltool.h"

class TestPythonEnv : public QObject
{
  Q_OBJECT

  private slots:
    void initTestCase()
    {
      qunsetenv("PALEO_MAMCL_ZIP");
      qunsetenv("PALEO_MAMCL_ZIP_SHA256");
      qunsetenv("PALEO_MAMCL_ALLOW_UNPINNED");
    }

    void paths()
    {
      QTemporaryDir tmp;
      PythonEnvService env(tmp.path());
      QCOMPARE(env.venvDir(QStringLiteral("mamcl")),
               tmp.path() + QStringLiteral("/venv/mamcl"));
      // 未创建时无解释器、未就绪
      QVERIFY(env.pythonExecutable(QStringLiteral("mamcl")).isEmpty());
      QVERIFY(!env.venvReady(QStringLiteral("mamcl")));
      QVERIFY(!env.isBusy());
    }

    void createVenvAndInstall()
    {
      if (PythonEnvService::findBasePython().isEmpty())
        QSKIP("[env] no base python on PATH");
      QTemporaryDir tmp;
      PythonEnvService env(tmp.path());
      QSignalSpy spy(&env, &PythonEnvService::stepFinished);

      env.createVenv(QStringLiteral("t"));
      QVERIFY2(spy.wait(180000), "createVenv timed out");
      const QList<QVariant> created = spy.takeFirst();
      QCOMPARE(created.at(0).toString(), QStringLiteral("createVenv"));
      QVERIFY2(created.at(1).toBool(), qPrintable(created.at(2).toString()));
      QVERIFY(env.venvReady(QStringLiteral("t")));

      // 空 requirements 仍会触发 pip 的版本检查；隔离本机配置与包源。
      const auto previousConfig = qgetenv("PIP_CONFIG_FILE");
      const auto restoreConfig = qScopeGuard([&] {
        if (previousConfig.isNull())
          qunsetenv("PIP_CONFIG_FILE");
        else
          qputenv("PIP_CONFIG_FILE", previousConfig);
      });
#ifdef Q_OS_WIN
      QVERIFY(qputenv("PIP_CONFIG_FILE", "nul"));
#else
      QVERIFY(qputenv("PIP_CONFIG_FILE", "/dev/null"));
#endif
      QFile req(tmp.filePath(QStringLiteral("req.txt")));
      QVERIFY(req.open(QIODevice::WriteOnly));
      req.write("# nothing\n");
      req.close();
      env.installRequirements(QStringLiteral("t"), req.fileName(),
                              {QStringLiteral("--isolated"), QStringLiteral("--no-index"),
                               QStringLiteral("--disable-pip-version-check")});
      QVERIFY2(!spy.isEmpty() || spy.wait(180000), "installRequirements timed out");
      const QList<QVariant> installed = spy.takeFirst();
      QCOMPARE(installed.at(0).toString(), QStringLiteral("installRequirements"));
      QVERIFY2(installed.at(1).toBool(), qPrintable(installed.at(2).toString()));
    }

    void mamclFailOnMissingZip()
    {
      QTemporaryDir tmp;
      PythonEnvService env(tmp.path());
      MamclTool tool(&env);
      tool.setPackageZip(tmp.path() + QStringLiteral("/nonexistent.zip"));
      QSignalSpy spy(&tool, &MamclTool::launchFinished);
      tool.open();
      QCOMPARE(spy.count(), 1); // 同步失败，不进状态机
      QCOMPARE(spy.first().at(0).toBool(), false);
      QVERIFY(!tool.isBusy());
    }

    void mamclPathsAndMarkers()
    {
      QTemporaryDir tmp;
      PythonEnvService env(tmp.path());
      MamclTool tool(&env);
      tool.setPackageZip(QStringLiteral("/data/MAMCL_v9.zip"));
      QCOMPARE(tool.packageDir(), tmp.path() + QStringLiteral("/pkg/MAMCL_v9"));
      QCOMPARE(tool.appScript(), tool.packageDir() + QStringLiteral("/app.py"));

      // 伪造已解包程序目录：app.py + requirements 就位但 venv 未建 → 不就绪。
      QDir().mkpath(tool.packageDir());
      QFile app(tool.appScript());
      QVERIFY(app.open(QIODevice::WriteOnly));
      app.write("# app\n");
      app.close();
      QFile req(tool.requirementsFile());
      QVERIFY(req.open(QIODevice::WriteOnly));
      req.write("numpy\n");
      req.close();
      QVERIFY(!tool.ready());
      // 依赖旗标钉在 venv 目录内，随 requirements 内容哈希命名。
      QVERIFY(tool.depsMarkerPath().startsWith(env.venvDir(QStringLiteral("mamcl"))));
      QVERIFY(tool.depsMarkerPath().contains(QStringLiteral(".paleo-deps-")));
    }

    // #142：外部程序包未登记 SHA-256 / 哈希不符 → 同步拒绝，不进解包。
    void mamclRejectsUnverifiedZip()
    {
      QTemporaryDir tmp;
      PythonEnvService env(tmp.path());
      MamclTool tool(&env);
      const QString zip = tmp.filePath(QStringLiteral("MAMCL_x.zip"));
      QFile f(zip);
      QVERIFY(f.open(QIODevice::WriteOnly));
      f.write("not really a zip");
      f.close();
      tool.setPackageZip(zip);
      QVERIFY(tool.expectedZipSha256().isEmpty()); // setPackageZip 不信编译期哈希
      {
        QSignalSpy spy(&tool, &MamclTool::launchFinished);
        tool.open();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.first().at(0).toBool(), false);
        QVERIFY(spy.first().at(1).toString().contains(QStringLiteral("SHA-256")));
        QVERIFY(!tool.isBusy());
      }
      qputenv("PALEO_MAMCL_ZIP_SHA256", QByteArray(64, '0'));
      const auto restoreSha = qScopeGuard([] { qunsetenv("PALEO_MAMCL_ZIP_SHA256"); });
      {
        QSignalSpy spy(&tool, &MamclTool::launchFinished);
        tool.open();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy.first().at(0).toBool(), false);
        QVERIFY(spy.first().at(1).toString().contains(QStringLiteral("不符")));
      }
      QCOMPARE(MamclTool::sha256OfFile(zip),
               QString::fromLatin1(QCryptographicHash::hash("not really a zip",
                                                            QCryptographicHash::Sha256).toHex()));
    }

    void mamclLockFileBesideZip()
    {
      QTemporaryDir tmp;
      PythonEnvService env(tmp.path());
      MamclTool tool(&env);
      tool.setPackageZip(QStringLiteral("/data/MAMCL_v9.zip"));
      QCOMPARE(tool.lockFile(), QStringLiteral("/data/MAMCL_v9.requirements.lock"));
    }

    // #479 挂死路径：假基底解释器（可执行 shell 桩）永不退出——超时与取消
    // 两条防线都必须把 stepFinished(false)+busyChanged(false) 送达，且随后
    // 新步骤照常可启（busy 不再锁死到重启）。POSIX-only（桩脚本不可执行于
    // Windows）。
    void stepTimesOutAndUnblocks()
    {
#ifdef Q_OS_UNIX
      QTemporaryDir tmp;
      const QString hanger = writeStub(tmp.path(), QStringLiteral("hanger"),
                                       QStringLiteral("#!/bin/sh\nexec sleep 300\n"));
      const QString quick = writeStub(tmp.path(), QStringLiteral("quick"),
                                      QStringLiteral("#!/bin/sh\nexit 0\n"));
      const auto restorePython = qScopeGuard([] { qunsetenv("PALEO_PYTHON"); });
      qputenv("PALEO_PYTHON", hanger.toUtf8());
      PythonEnvService env(tmp.path());
      env.setTimeoutMs(1500);
      QSignalSpy stepSpy(&env, &PythonEnvService::stepFinished);
      QSignalSpy busySpy(&env, &PythonEnvService::busyChanged);
      env.createVenv(QStringLiteral("t"));
      QVERIFY2(stepSpy.wait(15000), "hung step never timed out");
      const QList<QVariant> timedOut = stepSpy.takeFirst();
      QCOMPARE(timedOut.at(0).toString(), QStringLiteral("createVenv"));
      QCOMPARE(timedOut.at(1).toBool(), false);
      QVERIFY2(timedOut.at(2).toString().contains(QStringLiteral("超时")),
               qPrintable(timedOut.at(2).toString()));
      QVERIFY(!env.isBusy());
      QVERIFY(busySpy.count() >= 2);
      QCOMPARE(busySpy.last().at(0).toBool(), false);

      // busy 闸门真的复位：换上「秒退」桩，新步骤正常走完。
      qputenv("PALEO_PYTHON", quick.toUtf8());
      stepSpy.clear();
      env.createVenv(QStringLiteral("t2"));
      QVERIFY2(stepSpy.wait(15000), "service stayed busy after timeout");
      const QList<QVariant> next = stepSpy.takeFirst();
      QCOMPARE(next.at(1).toBool(), true);
#else
      QSKIP("hanging stub interpreter is Unix-specific");
#endif
    }

    void stepCancelAndUnblocks()
    {
#ifdef Q_OS_UNIX
      QTemporaryDir tmp;
      const QString hanger = writeStub(tmp.path(), QStringLiteral("hanger"),
                                       QStringLiteral("#!/bin/sh\nexec sleep 300\n"));
      const QString quick = writeStub(tmp.path(), QStringLiteral("quick"),
                                      QStringLiteral("#!/bin/sh\nexit 0\n"));
      const auto restorePython = qScopeGuard([] { qunsetenv("PALEO_PYTHON"); });
      qputenv("PALEO_PYTHON", hanger.toUtf8());
      PythonEnvService env(tmp.path());
      QSignalSpy stepSpy(&env, &PythonEnvService::stepFinished);
      QSignalSpy busySpy(&env, &PythonEnvService::busyChanged);
      env.createVenv(QStringLiteral("t"));
      QTRY_COMPARE(busySpy.count(), 1); // busyChanged(true) 已到
      env.cancel();
      QVERIFY2(stepSpy.wait(15000), "hung step never cancelled");
      const QList<QVariant> cancelled = stepSpy.takeFirst();
      QCOMPARE(cancelled.at(0).toString(), QStringLiteral("createVenv"));
      QCOMPARE(cancelled.at(1).toBool(), false);
      QVERIFY2(cancelled.at(2).toString().contains(QStringLiteral("取消")),
               qPrintable(cancelled.at(2).toString()));
      QVERIFY(!env.isBusy());
      QCOMPARE(busySpy.last().at(0).toBool(), false);

      qputenv("PALEO_PYTHON", quick.toUtf8());
      stepSpy.clear();
      env.createVenv(QStringLiteral("t2"));
      QVERIFY2(stepSpy.wait(15000), "service stayed busy after cancel");
      QCOMPARE(stepSpy.takeFirst().at(1).toBool(), true);
#else
      QSKIP("hanging stub interpreter is Unix-specific");
#endif
    }

    // #1659：取消不能只 terminate 直接子进程。假解释器扇出一个忽略 SIGTERM
    // 的后代；递进回收必须走到整组 SIGKILL，stepFinished 后不得留下写 venv 的孤儿。
    void cancelReapsWholeProcessTree()
    {
#ifdef Q_OS_UNIX
      QTemporaryDir tmp;
      const QString childPidPath = tmp.filePath(QStringLiteral("child.pid"));
      const QString script = QStringLiteral(
          "#!/bin/sh\n"
          "sh -c 'echo $$ > \"$1\"; trap \"\" TERM; while :; do sleep 1; done' sh '%1' &\n"
          "exec sleep 300\n").arg(childPidPath);
      const QString hanger = writeStub(tmp.path(), QStringLiteral("tree-hanger"), script);
      QVERIFY(!hanger.isEmpty());
      qputenv("PALEO_PYTHON", hanger.toUtf8());
      const auto restorePython = qScopeGuard([] { qunsetenv("PALEO_PYTHON"); });
      PythonEnvService env(tmp.path());
      QSignalSpy stepSpy(&env, &PythonEnvService::stepFinished);
      env.createVenv(QStringLiteral("t"));
      QTRY_VERIFY_WITH_TIMEOUT(QFile::exists(childPidPath), 5000);
      QFile pidFile(childPidPath);
      QVERIFY(pidFile.open(QIODevice::ReadOnly));
      const qint64 childPid = QString::fromUtf8(pidFile.readAll()).trimmed().toLongLong();
      QVERIFY(childPid > 0);
      QCOMPARE(::kill(static_cast<pid_t>(childPid), 0), 0);

      env.cancel();
      QVERIFY2(stepSpy.wait(15000), "cancelled process step never finished");
      QCOMPARE(stepSpy.takeFirst().at(1).toBool(), false);
      // kill(pid,0) 对僵尸仍成功；ctest/PID1 可能在测试进程退出后才收养回收。
      // 僵尸已不能再写 venv，与不存在一样满足无孤儿工作负载断言。
      const auto processReaped = []( qint64 pid ) {
        if ( ::kill( static_cast<pid_t>( pid ), 0 ) != 0 )
          return true;
        QFile stat( QStringLiteral( "/proc/%1/stat" ).arg( pid ) );
        if ( !stat.open( QIODevice::ReadOnly ) )
          return false;
        const QByteArray text = stat.readAll();
        const qsizetype closeParen = text.lastIndexOf( ')' );
        return closeParen >= 0 && closeParen + 2 < text.size() && text[closeParen + 2] == 'Z';
      };
      QTRY_VERIFY_WITH_TIMEOUT(processReaped(childPid), 5000);
#else
      QSKIP("process-group orphan assertion is Unix-specific");
#endif
    }

  private:
    // 落一个带执行位的 shell 桩脚本，返回绝对路径（Unix 专用）。
    static QString writeStub(const QString &dir, const QString &name,
                             const QString &content)
    {
      const QString path = QDir(dir).filePath(name);
      QFile f(path);
      if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return QString();
      f.write(content.toUtf8());
      f.close();
      f.setPermissions(QFileDevice::ExeOwner | QFileDevice::ReadOwner |
                       QFileDevice::WriteOwner);
      return path;
    }
};

PALEO_QTEST_GUILESS_MAIN( TestPythonEnv )
#include "tst_pythonenv.moc"
