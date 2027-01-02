// tst_wellfaciesconfig — 测井相预测服务配置的传输安全与密钥落盘（#133）。
#include "../support/paleo_qtest_batch.h"
#include <QtTest>
#include <QRegularExpression>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QScopeGuard>

#include "ai/wellfacieskeystore.h"
#include "ai/wellfaciesservice.h"

namespace {
// 保存环境变量原值并在离开作用域时恢复（含断言失败提前返回的路径）。
auto restoreEnvOnExit(const char *name)
{
  const QByteArray prev = qgetenv(name);
  const bool hadPrev = qEnvironmentVariableIsSet(name);
  return qScopeGuard([name, prev, hadPrev] {
    if (hadPrev) qputenv(name, prev);
    else qunsetenv(name);
  });
}
} // namespace

class TestWellFaciesConfig : public QObject
{
  Q_OBJECT
  QTemporaryDir m_home;
  QString m_config;

private slots:
  void initTestCase()
  {
    QVERIFY(m_home.isValid());
    // 方向 81：配置文件经 PALEO_WELL_FACIES_CONFIG 钉进本用例临时目录——
    // Windows 的 GenericConfigLocation 是 %LOCALAPPDATA%（known folder，不看
    // XDG_CONFIG_HOME），旧写法在本机读写开发者真实的
    // %LOCALAPPDATA%/paleo/well-facies.json：已配置过服务的机器上
    // saveRejectsCleartextPublicHttp 的 !exists 断言必红、
    // saveWithoutKeyForKeychainRoute 覆盖真实配置；仓库树内进程的文件监狱
    // 也拒写树外 %LOCALAPPDATA%。全平台同一路径，CI 可验。
    m_config = m_home.filePath(QStringLiteral("cfg/paleo/well-facies.json"));
    qputenv("PALEO_WELL_FACIES_CONFIG", QFile::encodeName(m_config));
    QCOMPARE(WellFaciesConfig::path(), m_config);
    // 自洽前提：从「无配置文件」开始（不依赖上一轮/他测试留下的状态）。
    QFile::remove(WellFaciesConfig::path());
    QVERIFY2(!QFile::exists(WellFaciesConfig::path()), qPrintable(WellFaciesConfig::path()));
    qunsetenv("PALEO_WELL_FACIES_URL");
    qunsetenv("PALEO_WELL_FACIES_API_KEY");
    qunsetenv("PALEO_WELL_FACIES_ALLOW_INSECURE_HTTP");
  }

  void cleanupTestCase()
  {
    QFile::remove(WellFaciesConfig::path());
    qunsetenv("PALEO_WELL_FACIES_CONFIG");
  }

  void defaultPathIsGenericConfig()
  {
    // 覆盖关掉即回到产品缺省位置（只算路径，不读写）。
    const QByteArray saved = qgetenv("PALEO_WELL_FACIES_CONFIG");
    qunsetenv("PALEO_WELL_FACIES_CONFIG");
    const QString def = WellFaciesConfig::path();
    qputenv("PALEO_WELL_FACIES_CONFIG", saved);
    QCOMPARE(def, QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
                      QStringLiteral("/paleo/well-facies.json"));
  }

  void noHardcodedDefault()
  {
    const WellFaciesConfig c;
    QVERIFY(c.baseUrl.isEmpty());
    QVERIFY(!c.allowInsecureHttp);
    QVERIFY(!WellFaciesConfig::validateUrl(c.baseUrl, false).isEmpty());
  }

  void loadWithoutConfigInjectsNoBuiltinCredential()
  {
    // 预测专项（安全）：无配置文件、无 env 时 load() 不得兜底注入源码内置
    // 的服务地址或 API 密钥——明文密钥进源码即随仓库/安装包扩散。只有在
    // 构建期显式给出 PALEO_WELL_FACIES_DEFAULT_URL（CMake 缓存变量，不入库）
    // 时才有缺省地址，且密钥仍须用户配置（钥匙串 / env / 配置文件）。
    QFile::remove(WellFaciesConfig::path());
    const WellFaciesConfig c = WellFaciesConfig::load();
    QVERIFY2(c.apiKey.isEmpty(), "load() must not ship a built-in API key");
#ifndef PALEO_WELL_FACIES_DEFAULT_URL
    QVERIFY(c.baseUrl.isEmpty());
    QVERIFY(!c.allowInsecureHttp);
#endif
  }

  void validateUrl_data()
  {
    QTest::addColumn<QString>("url");
    QTest::addColumn<bool>("allowInsecure");
    QTest::addColumn<bool>("ok");
    QTest::newRow("https") << "https://facies.example.com/api/v1" << false << true;
    QTest::newRow("http-public") << "http://203.0.113.7:3100/api/v1" << false << false;
    QTest::newRow("http-public-optin") << "http://203.0.113.7:3100/api/v1" << true << true;
    QTest::newRow("http-loopback-v4") << "http://127.0.0.1:8080/api/v1" << false << true;
    QTest::newRow("http-loopback-v6") << "http://[::1]:8080/api/v1" << false << true;
    QTest::newRow("http-localhost") << "http://localhost:8080/api" << false << true;
    QTest::newRow("http-localhost-lookalike") << "http://localhost.evil.example/api" << false << false;
    QTest::newRow("ftp") << "ftp://example.com/x" << true << false;
    QTest::newRow("userinfo") << "https://u:p@example.com/x" << false << false;
    QTest::newRow("query") << "https://example.com/x?a=1" << false << false;
    QTest::newRow("empty") << "" << true << false;
  }
  void validateUrl()
  {
    QFETCH(QString, url);
    QFETCH(bool, allowInsecure);
    QFETCH(bool, ok);
    const QString err = WellFaciesConfig::validateUrl(QUrl(url), allowInsecure);
    QCOMPARE(err.isEmpty(), ok);
  }

  void saveRejectsCleartextPublicHttp()
  {
    WellFaciesConfig c;
    c.baseUrl = QUrl(QStringLiteral("http://203.0.113.7:3100/api/v1"));
    c.apiKey = "secret";
    QString error;
    QVERIFY(!c.save(&error));
    QVERIFY(error.contains(QStringLiteral("https")));
    QVERIFY(!QFile::exists(WellFaciesConfig::path()));
  }

  void saveWithoutKeyForKeychainRoute()
  {
    WellFaciesConfig c;
    c.baseUrl = QUrl(QStringLiteral("https://facies.example.com/api/v1"));
    c.apiKey = "secret-key";
    QString error;
    QVERIFY2(c.save(&error, false), qPrintable(error));
    QFile f(WellFaciesConfig::path());
    QVERIFY(f.open(QIODevice::ReadOnly));
    const QByteArray raw = f.readAll();
    QVERIFY(!raw.contains("secret-key"));
    const auto j = QJsonDocument::fromJson(raw).object();
    QVERIFY(!j.contains("apiKey"));
    QVERIFY(!j.contains("allowInsecureHttp"));
#ifndef Q_OS_WIN
    QCOMPARE(f.permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther),
             QFileDevice::Permissions());
#endif
    const WellFaciesConfig back = WellFaciesConfig::load();
    QCOMPARE(back.baseUrl, c.baseUrl);
    QVERIFY(back.apiKey.isEmpty());
  }

  void fileFallbackRoundTripAndOptIn()
  {
    WellFaciesConfig c;
    c.baseUrl = QUrl(QStringLiteral("http://10.0.0.5:3100/api/v1"));
    c.apiKey = "k";
    c.allowInsecureHttp = true;
    QString error;
    // review-fix-dataio：明文落盘是已弃用的兼容回落，必须留告警。
    QTest::ignoreMessage(QtWarningMsg,
                         QRegularExpression(QStringLiteral("API 密钥以明文写入")));
    QVERIFY2(c.save(&error, true), qPrintable(error));
    const WellFaciesConfig back = WellFaciesConfig::load();
    QCOMPARE(back.apiKey, QByteArray("k"));
    QVERIFY(back.allowInsecureHttp);
  }

  void legacyHttpConfigWithoutOptInIsRefused()
  {
    // M1：旧配置只有 http 地址 + 密钥、没有 allowInsecureHttp 字段时，
    // 不得自动开启明文传输；必须显式开启，且报错要说明开启方式。
    QDir().mkpath(QFileInfo(WellFaciesConfig::path()).absolutePath());
    QFile f(WellFaciesConfig::path());
    QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    const QJsonObject legacy{{QStringLiteral("baseUrl"), QStringLiteral("http://10.0.0.5:3100/api/v1")},
                             {QStringLiteral("apiKey"), QStringLiteral("legacy-k")}};
    f.write(QJsonDocument(legacy).toJson());
    f.close();
    const WellFaciesConfig c = WellFaciesConfig::load();
    QCOMPARE(c.baseUrl, QUrl(QStringLiteral("http://10.0.0.5:3100/api/v1")));
    QCOMPARE(c.apiKey, QByteArray("legacy-k"));
    QVERIFY(!c.allowInsecureHttp);
    const QString err = WellFaciesConfig::validateUrl(c.baseUrl, c.allowInsecureHttp);
    QVERIFY(!err.isEmpty());
    QVERIFY2(err.contains(QStringLiteral("allowInsecureHttp")), qPrintable(err));
    QVERIFY2(err.contains(QStringLiteral("PALEO_WELL_FACIES_ALLOW_INSECURE_HTTP=1")), qPrintable(err));
    // 显式环境变量开启后才允许。
    const auto restoreInsecure = restoreEnvOnExit("PALEO_WELL_FACIES_ALLOW_INSECURE_HTTP");
    qputenv("PALEO_WELL_FACIES_ALLOW_INSECURE_HTTP", "1");
    QVERIFY(WellFaciesConfig::load().allowInsecureHttp);
    QFile::remove(WellFaciesConfig::path());
  }

  void envOverrides()
  {
    const auto restoreUrl = restoreEnvOnExit("PALEO_WELL_FACIES_URL");
    const auto restoreKey = restoreEnvOnExit("PALEO_WELL_FACIES_API_KEY");
    const auto restoreInsecure = restoreEnvOnExit("PALEO_WELL_FACIES_ALLOW_INSECURE_HTTP");
    qputenv("PALEO_WELL_FACIES_URL", "https://env.example.com/api");
    qputenv("PALEO_WELL_FACIES_API_KEY", "env-key");
    qputenv("PALEO_WELL_FACIES_ALLOW_INSECURE_HTTP", "1");
    const WellFaciesConfig c = WellFaciesConfig::load();
    QCOMPARE(c.baseUrl, QUrl(QStringLiteral("https://env.example.com/api")));
    QCOMPARE(c.apiKey, QByteArray("env-key"));
    QVERIFY(c.allowInsecureHttp);
  }

  void keychainCanBeDisabled()
  {
    const auto restoreNoKeychain = restoreEnvOnExit("PALEO_WELL_FACIES_NO_KEYCHAIN");
    qputenv("PALEO_WELL_FACIES_NO_KEYCHAIN", "1");
    QVERIFY(!WellFaciesKeyStore::available());
    bool called = false;
    WellFaciesKeyStore::read(this, [&](bool found, const QByteArray &, const QString &) {
      called = true;
      QVERIFY(!found);
    });
    QVERIFY(called); // 不可用时同步回调，调用方立即回落文件
  }
};

PALEO_QTEST_GUILESS_MAIN( TestWellFaciesConfig )
#include "tst_wellfaciesconfig.moc"
