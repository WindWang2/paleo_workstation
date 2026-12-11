// tst_vdbgateway_contract — VdbGateway：设置校验的落点，以及对本机模拟器的真实收发（PR-B）。
// 模拟器是仓库钉住的子模块 vendor/vdb-simulator；没检出时收发用例明确失败（设计 §9）。
#include "../src/services/vdbgateway.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QUrlQuery>

using namespace paleo::vdb;

namespace {
QString errorText(const VdbError &error) {
  return QStringLiteral("kind=%1 %2").arg(int(error.kind)).arg(error.message);
}

// 回环桩（引擎自带夹具的精简版，不引引擎的测试头）：一台 QTcpServer 既当本机取票代理，又当平台。
// 按路径应答，并记下票据和次数，供断言用。第一张票在平台上一律过期（401），换到的票才放行。
class LoopbackStub {
public:
  LoopbackStub() {
    listening = server.listen(QHostAddress::LocalHost, 0);
    QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
      while (server.hasPendingConnections()) accept(server.nextPendingConnection());
    });
  }
  bool listening = false;
  bool rejectTickets = false; // /getTicket 一律回“本机没有委派凭据”
  int ticketRequests = 0;
  int pageRequests = 0;
  QStringList ticketsSeen;     // 平台请求带来的票据，按先后
  QString fault;               // 桩遇到的不合预期的请求；用例断言它为空

  quint16 port() const { return server.serverPort(); }
  QString baseUrl() const { return QStringLiteral("http://127.0.0.1:%1/vdb").arg(port()); }
  QString serverError() const { return server.errorString(); }

private:
  // 引擎每次请求新开连接，所以一个连接只服务一个请求。
  void accept(QTcpSocket *socket) {
    auto *buffer = new QByteArray;
    QObject::connect(socket, &QObject::destroyed, socket, [buffer] { delete buffer; });
    QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer] {
      *buffer += socket->readAll();
      const auto split = buffer->indexOf("\r\n\r\n");
      if (split < 0 || socket->property("served").toBool()) return;
      QMap<QByteArray, QByteArray> headers;
      const auto lines = buffer->first(split).split('\n');
      const auto requestLine = lines.first().trimmed().split(' ');
      for (const auto &line : lines) {
        const auto colon = line.indexOf(':');
        if (colon > 0) headers.insert(line.first(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
      }
      const auto length = headers.value("content-length").toLongLong();
      if (buffer->size() < split + 4 + length) return;
      socket->setProperty("served", true);
      const QString target = QString::fromLatin1(requestLine.value(1));
      const auto body = QJsonDocument::fromJson(buffer->mid(split + 4, length)).object();
      socket->write(respond(target, headers, body));
      socket->disconnectFromHost();
    });
    QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
  }

  QByteArray respond(const QString &target, const QMap<QByteArray, QByteArray> &headers, const QJsonObject &body) {
    if (target == QLatin1String("/getTicket")) {
      ++ticketRequests;
      if (headers.contains("ticket")) fault = QStringLiteral("Ticket header sent to the helper");
      software = body.value(QStringLiteral("software")).toString();
      softwareVersion = body.value(QStringLiteral("softwareVersion")).toString();
      if (rejectTickets)
        return reply(401, "Unauthorized",
                     {{"code", 401}, {"data", QJsonValue::Null}, {"msg", "Credential not found"}});
      return reply(200, "OK", ok(QJsonObject{{"software", software},
                                             {"softwareVersion", softwareVersion},
                                             {"domain", baseUrl()},
                                             {"ticket", QStringLiteral("ticket-%1").arg(ticketRequests)}}));
    }
    if (target == QLatin1String("/decryptTicket")) {
      if (headers.contains("ticket")) fault = QStringLiteral("Ticket header sent to the helper");
      return reply(200, "OK", ok(QJsonObject{{"software", software},
                                             {"softwareVersion", softwareVersion},
                                             {"loginName", QStringLiteral("stub-user")}}));
    }
    // 平台：业务请求必须带票。
    const auto ticket = headers.value("ticket");
    if (ticket.isEmpty()) {
      fault = QStringLiteral("platform request without a Ticket header: ") + target;
      return reply(500, "Internal Server Error", {});
    }
    ticketsSeen << QString::fromLatin1(ticket);
    const auto path = QUrl(target).path();
    if (path == QLatin1String("/vdb/resource/pageBosByArea")) ++pageRequests;
    if (ticket == QByteArray("ticket-1"))
      return reply(401, "Unauthorized",
                   {{"code", 401}, {"data", QJsonValue::Null}, {"msg", "session expired"}});
    if (path == QLatin1String("/vdb/resource/pageBosByArea")) {
      auto current = QUrlQuery(QUrl(target)).queryItemValue(QStringLiteral("current")).toInt();
      if (current < 1) current = 1;
      return reply(200, "OK", ok(QJsonObject{{"current", current}, {"total", 0}, {"records", QJsonArray()}}));
    }
    return reply(200, "OK", ok(QJsonArray()));
  }

  static QByteArray reply(int status, const char *reason, const QJsonObject &body) {
    const auto payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    return "HTTP/1.1 " + QByteArray::number(status) + ' ' + reason +
           "\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: " +
           QByteArray::number(payload.size()) + "\r\n\r\n" + payload;
  }
  static QJsonObject ok(const QJsonValue &data) { return {{"code", 0}, {"data", data}, {"msg", ""}}; }

  QTcpServer server;
  QString software, softwareVersion;
};

VdbConnectionSettings stubSettings(const LoopbackStub &stub) {
  VdbConnectionSettings settings;
  settings.software = QStringLiteral("paleo-vdb-stub");
  settings.softwareVersion = QStringLiteral("1.0.0");
  settings.baseUrl = stub.baseUrl();
  settings.helperPort = stub.port();
  settings.developmentHttp = true;
  settings.inactivityTimeoutMs = 5000;
  return settings;
}

// 起一个本机模拟器：两个端口都取临时端口，就绪后从 ready 文件读回来。
class Simulator {
public:
  // 默认用仓库钉住的子模块 vendor/vdb-simulator；PALEO_VDB_SIMULATOR_DIR 可以指到别的 checkout。
  static QString root() {
    return qEnvironmentVariable("PALEO_VDB_SIMULATOR_DIR", QStringLiteral(PALEO_VDB_SIMULATOR_DEFAULT));
  }
  static bool available() { return QFileInfo::exists(root() + QStringLiteral("/server.py")); }
  bool start() {
    const QString directory = root();
    // 解释器沿用仓库给每个 ctest 注入的 PALEO_PYTHON（cmake/paleo-test-infra.cmake）；PATH 上排在
    // 最前的 python 在 Windows 上可能是 OSGeo4W 的那个，换个工作目录它起不来。专用覆盖优先。
    const QString python = qEnvironmentVariable("PALEO_VDB_SIMULATOR_PYTHON",
                                                qEnvironmentVariable("PALEO_PYTHON", QStringLiteral("python")));
    const QString ready = m_dir.filePath(QStringLiteral("ready.json"));
    QDir().mkpath(m_dir.filePath(QStringLiteral("state")));
    m_process.setProcessChannelMode(QProcess::MergedChannels);
    m_process.setWorkingDirectory(directory);
    m_process.start(python, {directory + QStringLiteral("/server.py"),
                              QStringLiteral("--state"), m_dir.filePath(QStringLiteral("state")),
                              QStringLiteral("--helper-port"), QStringLiteral("0"),
                              QStringLiteral("--port"), QStringLiteral("0"),
                              QStringLiteral("--ready-file"), ready});
    if (!m_process.waitForStarted(10000)) return false;
    for (int waited = 0; waited < 600 && !QFileInfo::exists(ready); ++waited) QTest::qWait(50);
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
    m_process.terminate();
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
  QString filePath(const QString &name) const {
    QDir().mkpath(m_dir.filePath(QStringLiteral("download")));
    return m_dir.filePath(QStringLiteral("download/") + name);
  }
private:
  QTemporaryDir m_dir;
  QProcess m_process;
  VdbConnectionSettings m_settings;
};

// 平台转换需要时间：等到 SUCCESS（返回 fileId）；FAIL、出错或超时都返回空串。
QString waitForSuccess(VdbGateway &gateway, const QString &logId, int timeoutMs = 60000) {
  const QDeadlineTimer deadline(timeoutMs);
  for (;;) {
    QVector<VdbExchangeStatus> statuses;
    if (gateway.statuses({logId}, &statuses).has()) return QString();
    for (const auto &status : statuses) {
      if (status.state == VdbExchangeState::Success) return status.fileId;
      if (status.state == VdbExchangeState::Fail) return QString();
    }
    if (deadline.hasExpired()) return QString();
    QTest::qWait(200);
  }
}
} // namespace

class TestVdbGatewayContract : public QObject {
  Q_OBJECT
private slots:
  void invalidSettingsAreReportedBeforeAnyRequest();
  void simulatorDownloadsWellHeaders();
  void expiredSessionIsRetriedOnce();
  void rejectedCredentialIsNotRetried();
};

void TestVdbGatewayContract::invalidSettingsAreReportedBeforeAnyRequest() {
  VdbGateway gateway;
  gateway.applySettings(VdbConnectionSettings{});
  QVector<VdbChoice> areas;
  const auto error = gateway.workAreas(1, 20, &areas);
  QVERIFY(error.kind == VdbErrorKind::Configuration);
  QVERIFY2(!error.message.isEmpty(), qPrintable(error.message));
  QVERIFY(areas.isEmpty());
  // 只改界面开关不重建连接，也绕不过校验。
  VdbConnectionSettings settings;
  settings.entryEnabled = true;
  gateway.applySettings(settings);
  QVERIFY(gateway.authenticate().kind == VdbErrorKind::Configuration);
}

void TestVdbGatewayContract::simulatorDownloadsWellHeaders() {
  Simulator simulator;
  // 设计 §9：缺模拟器不静默跳过，明确失败并说明怎么补。
  if (!Simulator::available())
    QFAIL("VDB simulator is missing: run git submodule update --init -- vendor/vdb-simulator (needs Python 3.10+)");
  QVERIFY2(simulator.start(), qPrintable(simulator.failure()));
  VdbGateway gateway;
  gateway.applySettings(simulator.settings());
  const auto authenticated = gateway.authenticate();
  QVERIFY2(!authenticated.has(), qPrintable(errorText(authenticated)));
  QString login;
  const auto user = gateway.localUser(&login);
  QVERIFY2(!user.has(), qPrintable(errorText(user)));
  QVERIFY(!login.isEmpty());

  QVector<VdbDataset> datasets;
  const auto catalogued = gateway.datasets(false, QString(), &datasets);
  QVERIFY2(!catalogued.has(), qPrintable(errorText(catalogued)));
  QStringList codes;
  QString wellHeaderTypeId;
  QString wellboreType; // 对象类型（引擎里的 bot）：资源清单按它筛，数据集的元数据分组带着它
  for (const auto &dataset : datasets) {
    codes << dataset.typeCode;
    if (dataset.typeCode == QStringLiteral("VDB_1")) {
      wellHeaderTypeId = dataset.typeId;
      if (!dataset.bot.isEmpty()) wellboreType = dataset.bot;
    }
  }
  for (const char *code : {"VDB_1", "VDB_3", "VDB_4", "VDB_16", "VDB_5"})
    QVERIFY2(codes.contains(QLatin1String(code)), code);
  QVERIFY(!wellHeaderTypeId.isEmpty());

  // 模拟器的标准夹具把井筒数据都挂在对象类型“井筒”下（site_fixtures.py）。
  VdbResourceQuery query;
  query.bot = wellboreType.isEmpty() ? QStringLiteral("井筒") : wellboreType;
  query.typeIds = {wellHeaderTypeId};
  QVector<VdbResource> resources;
  const auto listed = gateway.resources(query, &resources);
  QVERIFY2(!listed.has(), qPrintable(errorText(listed)));
  QVERIFY(!resources.isEmpty());
  const auto &first = resources.front();

  QVector<VdbDownloadLog> logs;
  const auto requested = gateway.requestDownload(first.bot, first.typeId, {first.resourceId}, &logs);
  QVERIFY2(!requested.has(), qPrintable(errorText(requested)));
  QVERIFY(!logs.isEmpty());
  const QString fileId = waitForSuccess(gateway, logs.front().logId);
  QVERIFY2(!fileId.isEmpty(), "the simulator did not convert the download");

  const QString path = simulator.filePath(QStringLiteral("VDB_1.json"));
  VdbDownloadReceipt receipt;
  const auto downloaded = gateway.download(fileId, path, &receipt);
  QVERIFY2(!downloaded.has(), qPrintable(errorText(downloaded)));
  QVERIFY(QFileInfo::exists(path));
  QVERIFY(receipt.bytes > 0);
  QCOMPARE(receipt.sha256.size(), 64);

  // 目标已存在：引擎不覆盖，报本地文件错误。
  VdbDownloadReceipt again;
  QVERIFY(gateway.download(fileId, path, &again).kind == VdbErrorKind::LocalFile);

  // 取消：不发布半成品。
  gateway.setCancelCheck([] { return true; });
  const QString cancelled = simulator.filePath(QStringLiteral("cancelled.json"));
  QVERIFY(gateway.download(fileId, cancelled, &receipt).kind == VdbErrorKind::Cancelled);
  QVERIFY(!QFileInfo::exists(cancelled));
}

// 平台回 401：网关自己重取一次票并重试，调用方看到的是成功（设计 §4.4）。
void TestVdbGatewayContract::expiredSessionIsRetriedOnce() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  const auto authenticated = gateway.authenticate();
  QVERIFY2(!authenticated.has(), qPrintable(errorText(authenticated)));
  QCOMPARE(stub.ticketRequests, 1);

  QVector<VdbChoice> areas;
  const auto error = gateway.workAreas(1, 20, &areas);
  QVERIFY2(!error.has(), qPrintable(errorText(error)));
  QCOMPARE(stub.ticketRequests, 2);
  QCOMPARE(stub.ticketsSeen, (QStringList{QStringLiteral("ticket-1"), QStringLiteral("ticket-2")}));
  QCOMPARE(stub.pageRequests, 2);
  QVERIFY(areas.isEmpty());
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

// 本机代理一直拒绝发票：返回 Authentication，不重试，平台一个请求都不发。
void TestVdbGatewayContract::rejectedCredentialIsNotRetried() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  stub.rejectTickets = true;
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QVector<VdbChoice> areas;
  const auto error = gateway.workAreas(1, 20, &areas);
  QVERIFY(error.kind == VdbErrorKind::Authentication);
  QCOMPARE(stub.ticketRequests, 1);
  QVERIFY(stub.ticketsSeen.isEmpty());
  QVERIFY(areas.isEmpty());
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

QTEST_GUILESS_MAIN(TestVdbGatewayContract)
#include "tst_vdbgateway_contract.moc"
