// tst_vdbsettings — VDB 连接设置的读写与校验（PR-B）。
#include "../support/paleo_qtest_batch.h"
#include "../src/services/vdbsettings.h"

#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace paleo::vdb;

namespace {
std::unique_ptr<QSettings> store(const QTemporaryDir &dir) {
  return std::make_unique<QSettings>(dir.filePath(QStringLiteral("paleo.ini")), QSettings::IniFormat);
}

bool validateSettingsForTest(const VdbConnectionSettings &settings, QString *error) {
  if (error) error->clear();
  const paleo::VoidResult result = validateVdbConnectionSettings(settings);
  if (!result && error) *error = result.message();
  return result.hasValue();
}

VdbConnectionSettings loopback() {
  VdbConnectionSettings settings;
  settings.software = QStringLiteral("paleo-vdb-fixture");
  settings.softwareVersion = QStringLiteral("1.0.0");
  settings.baseUrl = QStringLiteral("http://127.0.0.1:19877/vdb");
  settings.developmentHttp = true;
  return settings;
}

bool writeFile(const QString &path) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly))
    return false;
  file.write("certificate");
  return file.error() == QFileDevice::NoError;
}
} // namespace

class TestVdbSettings : public QObject {
  Q_OBJECT
private slots:
  void defaultsKeepTheEntryHidden();
  void roundTrip();
  void lastSelectionRoundTrip();
  void validation();
  void certificatePathsAreShared();
};

void TestVdbSettings::defaultsKeepTheEntryHidden() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const auto settings = loadVdbConnectionSettings(store(dir).get());
  QCOMPARE(settings.software, QStringLiteral("PaleoLithofacies"));
  QCOMPARE(settings.softwareVersion, QStringLiteral("1.0.0"));
  QVERIFY(settings.baseUrl.isEmpty());
  QCOMPARE(settings.helperPort, 9876);
  QVERIFY(!settings.developmentHttp);
  QVERIFY(!settings.entryEnabled); // 没配置过的机器上看不到入口
  // 旧配置里留下的空软件标识在读取时回落到默认值
  auto legacy = store(dir);
  legacy->beginGroup(QStringLiteral("vdb"));
  legacy->setValue(QStringLiteral("software"), QString());
  legacy->setValue(QStringLiteral("softwareVersion"), QString());
  legacy->endGroup();
  const auto migrated = loadVdbConnectionSettings(legacy.get());
  QCOMPARE(migrated.software, QStringLiteral("PaleoLithofacies"));
  QCOMPARE(migrated.softwareVersion, QStringLiteral("1.0.0"));
}

void TestVdbSettings::roundTrip() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  auto settings = loopback();
  settings.trustAnchorFile = QStringLiteral("C:/certs/root.pem");
  settings.intermediateCaFile = QStringLiteral("C:/certs/issue.pem");
  settings.helperPort = 19876;
  settings.inactivityTimeoutMs = 45000;
  settings.maxDownloadBytes = 3LL * 1024 * 1024 * 1024; // 超过 32 位：读回来要是同一个 64 位数
  settings.entryEnabled = true;
  const auto written = store(dir);
  saveVdbConnectionSettings(settings, written.get());
  QCOMPARE(written->childKeys(), QStringList{}); // 顶层不留散键
  QCOMPARE(written->childGroups(), QStringList{QStringLiteral("vdb")});
  const auto loaded = loadVdbConnectionSettings(written.get());
  QCOMPARE(loaded.software, settings.software);
  QCOMPARE(loaded.softwareVersion, settings.softwareVersion);
  QCOMPARE(loaded.baseUrl, settings.baseUrl);
  QCOMPARE(loaded.trustAnchorFile, settings.trustAnchorFile);
  QCOMPARE(loaded.intermediateCaFile, settings.intermediateCaFile);
  QCOMPARE(loaded.helperPort, settings.helperPort);
  QCOMPARE(loaded.inactivityTimeoutMs, settings.inactivityTimeoutMs);
  QCOMPARE(loaded.maxDownloadBytes, settings.maxDownloadBytes);
  QVERIFY(loaded.developmentHttp);
  QVERIFY(loaded.entryEnabled);
}

void TestVdbSettings::lastSelectionRoundTrip() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  auto settings = store(dir);
  VdbLastSelection selection;
  selection.source = QStringLiteral("source-1");
  selection.package = QStringLiteral("package-2");
  selection.workArea = QStringLiteral("area-3");
  selection.object = QStringLiteral("object-4");
  saveVdbLastSelection(selection, settings.get());
  settings->sync();
  QCOMPARE(settings->value(QStringLiteral("vdb/lastSource")).toString(), selection.source);
  QCOMPARE(settings->value(QStringLiteral("vdb/lastPackage")).toString(), selection.package);
  QCOMPARE(settings->value(QStringLiteral("vdb/lastWorkArea")).toString(), selection.workArea);
  QCOMPARE(settings->value(QStringLiteral("vdb/lastObject")).toString(), selection.object);
  const auto loaded = loadVdbLastSelection(settings.get());
  QCOMPARE(loaded.source, selection.source);
  QCOMPARE(loaded.package, selection.package);
  QCOMPARE(loaded.workArea, selection.workArea);
  QCOMPARE(loaded.object, selection.object);
}

void TestVdbSettings::validation() {
  QTemporaryDir certs;
  QVERIFY(certs.isValid());
  const QString missing = certs.filePath(QStringLiteral("missing.pem")); // 确实不存在
  QString error;
  QVERIFY(validateSettingsForTest(loopback(), &error));
  QVERIFY(error.isEmpty());

  auto settings = loopback();
  settings.software.clear();
  QVERIFY(!validateSettingsForTest(settings, &error));
  QVERIFY(!error.isEmpty());

  settings = loopback();
  settings.helperPort = 70000;
  QVERIFY(!validateSettingsForTest(settings, &error));

  settings = loopback();
  settings.inactivityTimeoutMs = 0;
  QVERIFY(!validateSettingsForTest(settings, &error));

  settings = loopback();
  settings.maxDownloadBytes = 0;
  QVERIFY(!validateSettingsForTest(settings, &error));

  settings = loopback();
  settings.baseUrl = QStringLiteral("http://10.0.0.5/vdb"); // 未启用 allowTestHttp 时明文 HTTP 只许回环
  QVERIFY(!validateSettingsForTest(settings, &error));

  settings.allowTestHttp = true;
  settings.baseUrl = QStringLiteral("http://10.39.255.82:9065"); // 显式开启后放行 RFC1918 内网测试 HTTP
  QVERIFY(validateSettingsForTest(settings, &error));
  settings.baseUrl = QStringLiteral("http://8.8.8.8:9065"); // 公网明文 HTTP 始终拒绝
  QVERIFY(!validateSettingsForTest(settings, &error));
  settings.baseUrl = QStringLiteral("http://vdb.example.org/vdb"); // 域名明文 HTTP 始终拒绝
  QVERIFY(!validateSettingsForTest(settings, &error));
  settings.developmentHttp = false;
  settings.baseUrl = QStringLiteral("http://10.39.255.82:9065"); // 仍需同时启用 developmentHttp
  QVERIFY(!validateSettingsForTest(settings, &error));

  settings = loopback();
  settings.baseUrl = QStringLiteral("http://localhost:19877/vdb");
  QVERIFY(validateSettingsForTest(settings, &error));
  settings.baseUrl = QStringLiteral("http://[::1]:19877/vdb");
  QVERIFY(validateSettingsForTest(settings, &error));

  settings = loopback();
  settings.developmentHttp = false;
  QVERIFY(!validateSettingsForTest(settings, &error)); // http 地址不能配成 https 信任

  settings = loopback();
  settings.baseUrl = QStringLiteral("paleo/vdb"); // 相对地址
  QVERIFY(!validateSettingsForTest(settings, &error));

  settings = loopback();
  settings.baseUrl = QStringLiteral("ftp://127.0.0.1/vdb"); // 协议只认 http / https
  QVERIFY(!validateSettingsForTest(settings, &error));

  settings = loopback(); // 连接设置不存凭据：地址里的用户名、密码当场拒掉
  settings.baseUrl = QStringLiteral("http://user:secret@127.0.0.1:19877/vdb");
  QVERIFY(!validateSettingsForTest(settings, &error));

  settings = loopback();
  settings.baseUrl = QStringLiteral("https://vdb.example.org/vdb");
  QVERIFY(!validateSettingsForTest(settings, &error)); // https 不能带着明文开关

  settings.developmentHttp = false;
  QVERIFY(!validateSettingsForTest(settings, &error)); // https 必须给根证书
  settings.trustAnchorFile = missing;
  QVERIFY(!validateSettingsForTest(settings, &error)); // 根证书文件要真的在
  settings.trustAnchorFile = certs.path();
  QVERIFY(!validateSettingsForTest(settings, &error)); // 目录不算
  settings.trustAnchorFile = certs.filePath(QStringLiteral("relative.pem"));
  QVERIFY(writeFile(settings.trustAnchorFile));
  settings.trustAnchorFile = QStringLiteral("relative.pem"); // 相对路径跟着当前目录走，不算
  QVERIFY(!validateSettingsForTest(settings, &error));

  settings.baseUrl = QStringLiteral("https://user:secret@vdb.example.org/vdb");
  QVERIFY(!validateSettingsForTest(settings, &error));
  settings.baseUrl = QStringLiteral("https://vdb.example.org/vdb");

  settings.trustAnchorFile = certs.filePath(QStringLiteral("root.pem"));
  QVERIFY(writeFile(settings.trustAnchorFile));
  QVERIFY(validateSettingsForTest(settings, &error));

  settings.intermediateCaFile = missing;
  QVERIFY(!validateSettingsForTest(settings, &error)); // 给了下级 CA 路径，文件也要在
  settings.intermediateCaFile = certs.filePath(QStringLiteral("issue.pem"));
  QVERIFY(writeFile(settings.intermediateCaFile));
  QVERIFY(validateSettingsForTest(settings, &error));

  settings.intermediateCaFile = QStringLiteral("   "); // 全是空白 = 没给下级 CA，照样放行
  QVERIFY(validateSettingsForTest(settings, &error));
  settings.intermediateCaFile = QStringLiteral("  ") + missing + QStringLiteral("  "); // 去掉空白后读不开的仍然拒
  QVERIFY(!validateSettingsForTest(settings, &error));
  settings.intermediateCaFile.clear();
  settings.trustAnchorFile = QStringLiteral(" ") + certs.filePath(QStringLiteral("root.pem")) + QStringLiteral(" ");
  QVERIFY(validateSettingsForTest(settings, &error)); // 首尾空白不算路径的一部分
}

// 校验和网关用的是同一份路径：空白怎么归一只有这一处口径。
void TestVdbSettings::certificatePathsAreShared() {
  VdbConnectionSettings settings;
  settings.trustAnchorFile = QStringLiteral(" C:/certs/root.pem\n");
  settings.intermediateCaFile = QStringLiteral("\t ");
  const auto paths = vdbCertificatePaths(settings);
  QCOMPARE(paths.anchor, QStringLiteral("C:/certs/root.pem"));
  QVERIFY(paths.intermediate.isEmpty());
}

PALEO_QTEST_GUILESS_MAIN( TestVdbSettings )
#include "tst_vdbsettings.moc"
