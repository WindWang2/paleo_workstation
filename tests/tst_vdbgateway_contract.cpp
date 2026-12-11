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
#include <QPointer>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

using namespace paleo::vdb;

namespace {
QString errorText(const VdbError &error) {
  return QStringLiteral("kind=%1 %2").arg(int(error.kind)).arg(error.message);
}

// 回环桩（引擎自带夹具的精简版，不引引擎的测试头）：一台 QTcpServer 既当本机取票代理，又当平台。
// 按路径应答，并记下票据和次数，供断言用。默认第一张票在平台上过期（401），换到的票才放行。
class LoopbackStub {
public:
  LoopbackStub() {
    listening = server.listen(QHostAddress::LocalHost, 0);
    QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
      while (server.hasPendingConnections()) accept(server.nextPendingConnection());
    });
  }
  bool listening = false;
  bool rejectTickets = false;   // /getTicket 一律回“本机没有委派凭据”
  int expiredTickets = 1;       // 票号不超过它的票据在平台上一律过期（401）；0 = 都不过期
  qint64 pageTotal = 0;         // 工区分页应答里报的总条数
  bool holdPlatform = false;    // 平台应答先扣住，等 release()：用例借此在网关调用进行中插进一段代码
  bool dropSubmissions = false; // 提交（POST saveResourceList）读完后直接断开、不应答
  int ticketRequests = 0;
  int pageRequests = 0;
  int catalogRequests = 0;      // 上传前取“可上传的数据集目录”的次数
  int resourceRequests = 0;     // 下载资源清单查询次数
  QJsonObject lastResourceQuery;
  int submitPosts = 0;          // 平台收到的提交次数
  QStringList ticketsSeen;      // 平台请求带来的票据，按先后
  QString fault;                // 桩遇到的不合预期的请求；用例断言它为空

  quint16 port() const { return server.serverPort(); }
  QString baseUrl() const { return QStringLiteral("http://127.0.0.1:%1/vdb").arg(port()); }
  QString serverError() const { return server.errorString(); }

  // 放行扣住的平台应答。
  void release() {
    const auto pending = held;
    held.clear();
    for (const auto &item : pending) {
      if (!item.socket) continue; // 引擎那边已经放弃这个请求
      item.socket->write(item.bytes);
      item.socket->disconnectFromHost();
    }
  }

private:
  struct Held {
    QPointer<QTcpSocket> socket;
    QByteArray bytes;
  };
  std::vector<Held> held;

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
      if (dropSubmissions && target.startsWith(QLatin1String("/vdb/exchange/saveResourceList"))) {
        // 读完就断：平台可能已经收下，客户端无从知道结果。
        ++submitPosts;
        socket->disconnectFromHost();
        return;
      }
      const auto body = QJsonDocument::fromJson(buffer->mid(split + 4, length)).object();
      const auto bytes = respond(target, headers, body);
      const bool helper = target.startsWith(QLatin1String("/getTicket")) ||
                          target.startsWith(QLatin1String("/decryptTicket"));
      if (holdPlatform && !helper) {
        held.push_back({socket, bytes});
        return;
      }
      socket->write(bytes);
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
    // 票据是桩自己发的 "ticket-N"。
    const auto number = ticket.mid(7).toInt();
    if (number >= 1 && number <= expiredTickets)
      return reply(401, "Unauthorized",
                   {{"code", 401}, {"data", QJsonValue::Null}, {"msg", "session expired"}});
    if (path == QLatin1String("/vdb/resource/pageBosByArea")) {
      auto current = QUrlQuery(QUrl(target)).queryItemValue(QStringLiteral("current")).toInt();
      if (current < 1) current = 1;
      return reply(200, "OK",
                   ok(QJsonObject{{"current", current}, {"total", pageTotal}, {"records", QJsonArray()}}));
    }
    if (path == QLatin1String("/vdb/resource/modelResources")) {
      ++catalogRequests;
      return reply(200, "OK", ok(uploadCatalog()));
    }
    if (path == QLatin1String("/vdb/exchange/getResourceList")) {
      ++resourceRequests;
      lastResourceQuery = body;
      return reply(200, "OK",
                   ok(QJsonObject{{"current", body.value("current").toInt(1)},
                                  {"total", 0}, {"records", QJsonArray()}}));
    }
    if (path == QLatin1String("/vdb/exchange/saveResourceList")) {
      ++submitPosts;
      return reply(200, "OK", ok(QJsonArray{QStringLiteral("stub-log")}));
    }
    return reply(200, "OK", ok(QJsonArray()));
  }

  // 上传前引擎要拿“可上传的数据集目录”核对资源和元数据（exchange.cpp 的 prepareSubmission）。
  // 形状照引擎自带测试 transport_tests.cpp 的 datasets()：一个数据集、一个对象类型、一个必填字段。
  static QJsonArray uploadCatalog() {
    const QJsonArray fields{QJsonObject{{"metaCode", "unit"},
                                        {"metaName", "Unit"},
                                        {"metaDataType", "string"},
                                        {"required", true}}};
    const QJsonArray groups{QJsonObject{{"bot", "well"}, {"metaDataDtos", fields}}};
    const QJsonObject dataset{{"typeId", "type"},
                              {"typeCode", "VDB_3"},
                              {"isTable", 1},
                              {"botPts", QString::fromLatin1("{\"well\":[\"a\"]}")},
                              {"metaFeilds", groups}};
    return {dataset};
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

// 在网关调用进行中执行 action，返回 action 是否真的落在调用里面。引擎每个请求里跑一层嵌套事件循环，
// 零延时定时器会在那里面触发；桩扣住平台应答，保证调用不会在 action 之前返回。
template <class Call> bool actDuring(LoopbackStub &stub, const std::function<void()> &action, Call call) {
  stub.holdPlatform = true;
  bool inCall = false, acted = false;
  // 定时器挂在这个作用域的对象上：调用没等到定时器就返回（出错）时，定时器随它取消，不会等调用方的
  // 栈帧没了之后还触发。
  QObject scope;
  QTimer::singleShot(0, &scope, [&] {
    acted = inCall;
    action();
    stub.holdPlatform = false;
    stub.release();
  });
  inCall = true;
  call();
  inCall = false;
  return acted;
}

// 一条能过引擎核对的上传项（数据集目录见 LoopbackStub::uploadCatalog）。
VdbUploadItem stubUploadItem() {
  VdbUploadItem item;
  item.bo = QStringLiteral("a");
  item.bot = QStringLiteral("well");
  item.resourceId = QStringLiteral("local");
  item.resourceName = QStringLiteral("freeze");
  item.typeId = QStringLiteral("type");
  item.fileIds = {QStringLiteral("in-file"), QStringLiteral("aux")};
  item.metadata.append({QStringLiteral("unit"), QString(), QString(), QStringLiteral("\"m\""), true});
  return item;
}
} // namespace

class TestVdbGatewayContract : public QObject {
  Q_OBJECT
private slots:
  void invalidSettingsAreReportedBeforeAnyRequest();
  void invalidSettingsDoNotCreateTheDestinationDirectory();
  void simulatorDownloadsWellHeaders();
  void expiredSessionIsRetriedOnce();
  void persistentExpiryStopsAfterOneRetry();
  void rejectedCredentialIsNotRetried();
  void unknownSubmissionOutcomeIsNotResent();
  void entryEnabledOnlyChangeKeepsTheConnection();
  void pageTotalIsPassedThrough();
  void resourceQueryForwardsSourceAndObjects();
  void cancelCheckSetDuringACallLeavesTheCallAlone();
  void callMadeDuringACallIsRefused();
  void fieldRulesComeFromTheCatalogue();
  void wireValueJsonRoundTrips();
  void standardJsonRoundTrip();
  void settingsChangedDuringACallApplyAtTheNextCall(); // 放最后：修复前这一条是 use-after-free
};

void TestVdbGatewayContract::invalidSettingsDoNotCreateTheDestinationDirectory() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  VdbGateway gateway;
  gateway.applySettings(VdbConnectionSettings{});
  const QString path = dir.filePath(QStringLiteral("nested/VDB_1.json"));
  QVERIFY(gateway.download(QStringLiteral("file"), path, nullptr).kind == VdbErrorKind::Configuration);
  QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("nested")))); // 校验没过，不在盘上留目录
}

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
  QCOMPARE(first.typeId, wellHeaderTypeId); // 清单里只有勾选的数据集（别的数据集的行引擎已滤掉）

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

// 先登录，之后每张票在平台上都过期：重取一次、重试一次，然后如实报 Authentication，不再循环。
void TestVdbGatewayContract::persistentExpiryStopsAfterOneRetry() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  stub.expiredTickets = (std::numeric_limits<int>::max)();
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QVERIFY2(!gateway.authenticate().has(), "authenticate failed");
  QVector<VdbChoice> areas;
  const auto error = gateway.workAreas(1, 20, &areas);
  QVERIFY2(error.kind == VdbErrorKind::Authentication, qPrintable(errorText(error)));
  QCOMPARE(stub.ticketRequests, 2); // 第一张，加重取的那张
  QCOMPARE(stub.pageRequests, 2);   // 原调用，加重试
  QVERIFY(areas.isEmpty());
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

// 提交发出去之后连接断了：平台可能已经收下。网关报 SubmissionUnknown，不重发，也不去重取票。
void TestVdbGatewayContract::unknownSubmissionOutcomeIsNotResent() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  stub.expiredTickets = 0;
  stub.dropSubmissions = true;
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QStringList logs;
  const auto error = gateway.submit({stubUploadItem()}, {}, QString(), &logs);
  QVERIFY2(error.kind == VdbErrorKind::SubmissionUnknown, qPrintable(errorText(error)));
  QCOMPARE(stub.submitPosts, 1);
  QCOMPARE(stub.catalogRequests, 1);
  QCOMPARE(stub.ticketRequests, 1); // 这不是会话失效，不走重取票
  QVERIFY(logs.isEmpty());
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

// 只改界面开关不重建连接：平台上用的还是原来那张票。
void TestVdbGatewayContract::entryEnabledOnlyChangeKeepsTheConnection() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  stub.expiredTickets = 0;
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QVERIFY2(!gateway.authenticate().has(), "authenticate failed");
  QCOMPARE(stub.ticketRequests, 1);
  auto settings = gateway.settings();
  settings.entryEnabled = true;
  gateway.applySettings(settings);
  QVERIFY(gateway.settings().entryEnabled);
  QVector<VdbChoice> areas;
  const auto error = gateway.workAreas(1, 20, &areas);
  QVERIFY2(!error.has(), qPrintable(errorText(error)));
  QCOMPARE(stub.ticketsSeen, (QStringList{QStringLiteral("ticket-1")}));
  QCOMPARE(stub.ticketRequests, 1);
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

// 分页的平台总条数要交给界面（资源表翻页，设计 §5.3），不传就不写。
void TestVdbGatewayContract::pageTotalIsPassedThrough() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  stub.pageTotal = 7;
  stub.expiredTickets = 0;
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QVector<VdbChoice> areas;
  qint64 total = -1;
  const auto error = gateway.workAreas(1, 20, &areas, &total);
  QVERIFY2(!error.has(), qPrintable(errorText(error)));
  QCOMPARE(total, 7);
  QVERIFY(areas.isEmpty()); // 这一页没有行，总条数照样报出来
  QVERIFY2(!gateway.workAreas(1, 20, &areas).has(), "without the total pointer");
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

// 下载清单的来源软件与对象列表必须原样映射到 Data_service 线格式。
void TestVdbGatewayContract::resourceQueryForwardsSourceAndObjects() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  stub.expiredTickets = 0;
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  VdbResourceQuery query;
  query.bot = "well";
  query.typeIds = {"type-1", "type-2"};
  query.source = "paleo-vdb-stub";
  query.bos = {"BO-A", "BO-B"};
  QVector<VdbResource> resources;
  const auto error = gateway.resources(query, &resources);
  QVERIFY2(!error.has(), qPrintable(errorText(error)));
  QCOMPARE(stub.resourceRequests, 1);
  QCOMPARE(stub.lastResourceQuery.value("source").toString(), query.source);
  const QJsonArray expectedObjects{"BO-A", "BO-B"};
  QCOMPARE(stub.lastResourceQuery.value("bos").toArray(), expectedObjects);
  QVERIFY(resources.isEmpty());
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

// 下面三个用例都是“调用进行中，同线程的排队回调经引擎的嵌套事件循环插进来”。
void TestVdbGatewayContract::cancelCheckSetDuringACallLeavesTheCallAlone() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QVERIFY2(!gateway.authenticate().has(), "authenticate failed");
  QVector<VdbChoice> areas;
  VdbError error;
  const auto acted = actDuring(
      stub, [&] { gateway.setCancelCheck([] { return true; }); },
      [&] { error = gateway.workAreas(1, 20, &areas); });
  QVERIFY(acted);
  QVERIFY2(!error.has(), qPrintable(errorText(error))); // 引擎正在用的回调不在半路换掉
  // 下一次调用开头才换上。
  QVERIFY(gateway.workAreas(1, 20, &areas).kind == VdbErrorKind::Cancelled);
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

void TestVdbGatewayContract::callMadeDuringACallIsRefused() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QVERIFY2(!gateway.authenticate().has(), "authenticate failed");
  QVector<VdbChoice> areas;
  VdbError outer, nested;
  const auto acted = actDuring(
      stub, [&] { nested = gateway.workAreas(1, 20, &areas); },
      [&] { outer = gateway.workAreas(1, 20, &areas); });
  QVERIFY(acted);
  QVERIFY2(!outer.has(), qPrintable(errorText(outer)));
  QVERIFY(nested.kind == VdbErrorKind::InvalidInput);
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

// 离线能力不连网络：字段规则直接取自引擎的字段目录，不认识的数据集给空表。
void TestVdbGatewayContract::fieldRulesComeFromTheCatalogue() {
  VdbGateway gateway;
  const auto header = gateway.fields(QStringLiteral("VDB_1"));
  QVERIFY(!header.isEmpty());
  const auto rule = std::find_if(header.cbegin(), header.cend(), [](const VdbFieldRule &field) {
    return field.wireCode == QStringLiteral("Longitude");
  });
  QVERIFY(rule != header.cend());
  QVERIFY(rule->required);
  QCOMPARE(rule->decimals, 6);
  // 类型、精度、必填同出于合并后的规则：A02 表上没标必填的字段，项目表（A01 U）要求了也算必填。
  const auto survey = gateway.fields(QStringLiteral("VDB_4"));
  const auto wellbore = std::find_if(survey.cbegin(), survey.cend(), [](const VdbFieldRule &field) {
    return field.wireCode == QStringLiteral("Wellbore_Name");
  });
  QVERIFY(wellbore != survey.cend());
  QVERIFY(wellbore->required);
  for (const auto &field : header) {
    QVERIFY2(!field.valueType.isEmpty(), qPrintable(field.wireCode));
    QVERIFY(field.decimals >= -1);
  }
  QVERIFY(!gateway.supportsJson(QStringLiteral("VDB_5"))); // 原始 LAS 没有 JSON 档案
  QVERIFY(gateway.supportsJson(QStringLiteral("VDB_4")));
  QVERIFY(gateway.fields(QStringLiteral("VDB_9999")).isEmpty());
}

// 线格式值的 JSON 写法：转义交给 Qt，数字取最短精确表示，读不出来的输入当空值。
void TestVdbGatewayContract::wireValueJsonRoundTrips() {
  const QString tricky = QStringLiteral("a\"b\\c\td\u00e9\u4e2d");
  QCOMPARE(VdbWireValue::fromJson(VdbWireValue::fromString(tricky).toJson()).text, tricky);
  QCOMPARE(VdbWireValue::fromString(QString()).toJson(), QStringLiteral("\"\"")); // 空串不是空值
  QCOMPARE(VdbWireValue::null().toJson(), QStringLiteral("null"));
  QCOMPARE(VdbWireValue::fromBool(true).toJson(), QStringLiteral("true"));
  QVERIFY(VdbWireValue::fromJson(QStringLiteral("null")).kind == VdbWireValue::Kind::Null);
  QVERIFY(VdbWireValue::fromJson(QStringLiteral("false")).kind == VdbWireValue::Kind::Bool);

  for (const double number : {100.5, 1000.0, 1e6, 4050123.45, 0.0001, 1e-7, 1e21, 0.1 + 0.2, -0.5}) {
    const auto back = VdbWireValue::fromJson(VdbWireValue::fromNumber(number).toJson());
    QVERIFY(back.kind == VdbWireValue::Kind::Number);
    QVERIFY(back.number == number); // 逐位往返，不是近似相等
  }
  // 不带指数的十进制：'g' 格式会把 1000 写成 1e+03，网格坐标、整数都要踩到。
  QCOMPARE(VdbWireValue::fromNumber(1000).toJson(), QStringLiteral("1000"));
  QCOMPARE(VdbWireValue::fromNumber(1e6).toJson(), QStringLiteral("1000000"));
  QCOMPARE(VdbWireValue::fromNumber(1500.25).toJson(), QStringLiteral("1500.25"));
  QCOMPARE(VdbWireValue::fromNumber(0.0001).toJson(), QStringLiteral("0.0001"));
  QCOMPARE(VdbWireValue::fromNumber(0).toJson(), QStringLiteral("0"));
  QCOMPARE(VdbWireValue::fromNumber(-0.5).toJson(), QStringLiteral("-0.5"));
  // 离常规范围太远的小数和大数保留指数形式（仍是合法 JSON）。
  QCOMPARE(VdbWireValue::fromNumber(1e-7).toJson(), QStringLiteral("1e-7"));
  QCOMPARE(VdbWireValue::fromNumber(1e21).toJson(), QStringLiteral("1e21"));
  // 非有限数不是合法的 JSON 数值：当空值写出，让编解码器按“这个字段没有值”报出来。
  QCOMPARE(VdbWireValue::fromNumber(std::numeric_limits<double>::quiet_NaN()).toJson(), QStringLiteral("null"));
  QCOMPARE(VdbWireValue::fromNumber(std::numeric_limits<double>::infinity()).toJson(), QStringLiteral("null"));
  // 读不出来的输入一律当空值。
  for (const auto &json : {QString(), QStringLiteral("nan"), QStringLiteral("[1,2]"), QStringLiteral("{\"a\":1}")})
    QVERIFY2(VdbWireValue::fromJson(json).kind == VdbWireValue::Kind::Null, qPrintable(json));

  // 记录：按编码取值是精确匹配，覆盖不改变字段的位置。
  VdbWireRecord record;
  record.set(QStringLiteral("A"), VdbWireValue::fromNumber(1));
  record.set(QStringLiteral("B"), VdbWireValue::fromString(QStringLiteral("x")));
  record.set(QStringLiteral("A"), VdbWireValue::fromNumber(2));
  QCOMPARE(record.fields.size(), 2);
  QCOMPARE(record.fields.front().first, QStringLiteral("A"));
  QCOMPARE(record.value(QStringLiteral("A"))->number, 2.0);
  QVERIFY(!record.value(QStringLiteral("a")));
  const VdbWireRecord &frozen = record;
  QCOMPARE(frozen.value(QStringLiteral("B"))->text, QStringLiteral("x"));
  QVERIFY(!frozen.value(QStringLiteral("C")));
}

// 标准档案的 JSON 往返：编码出的文件引擎自己能解回来；缺必填字段按规则代号拒绝，且不留目标文件。
void TestVdbGatewayContract::standardJsonRoundTrip() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("survey.json"));
  VdbWireRecord record;
  record.set(QStringLiteral("Well_Name"), VdbWireValue::fromString(QStringLiteral("A-1")));
  // A02 表上没标必填，但项目行 37（A01 U）要求必填：编解码器按两边合并后的规则校验。
  record.set(QStringLiteral("Wellbore_Name"), VdbWireValue::fromString(QStringLiteral("A-1")));
  record.set(QStringLiteral("MD"), VdbWireValue::fromNumber(100.5));
  record.set(QStringLiteral("INCL"), VdbWireValue::fromNumber(1.25));
  record.set(QStringLiteral("AZIM"), VdbWireValue::fromNumber(90));
  record.set(QStringLiteral("TVD"), VdbWireValue::null()); // 空值不会变成 0 或空串
  QString error = QStringLiteral("stale");                 // 进入时清空
  QVERIFY2(VdbGateway::encode(QStringLiteral("VDB_4"), {record}, path, &error), qPrintable(error));
  QVERIFY(error.isEmpty());
  QVERIFY(QFileInfo::exists(path));
  QVector<VdbWireRecord> decoded;
  QVERIFY2(VdbGateway::decode(QStringLiteral("VDB_4"), path, &decoded, &error), qPrintable(error));
  QCOMPARE(decoded.size(), 1);
  const auto wellName = decoded.front().value(QStringLiteral("Well_Name"));
  const auto md = decoded.front().value(QStringLiteral("MD"));
  const auto tvd = decoded.front().value(QStringLiteral("TVD"));
  QVERIFY(wellName && md);
  QCOMPARE(wellName->text, QStringLiteral("A-1"));
  QCOMPARE(md->number, 100.5);
  QVERIFY(!tvd || tvd->kind == VdbWireValue::Kind::Null);

  // 缺必填字段：编解码器按标准档案拒绝，错误原文是规则代号。
  VdbWireRecord incomplete;
  incomplete.set(QStringLiteral("Well_Name"), VdbWireValue::fromString(QStringLiteral("A-1")));
  QVERIFY(!VdbGateway::encode(QStringLiteral("VDB_4"), {incomplete}, dir.filePath(QStringLiteral("bad.json")), &error));
  QVERIFY2(error.contains(QStringLiteral("VdbMissingField")), qPrintable(error));
  QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("bad.json"))));

  // 目录里没有的字段：网关自己拦下，原因带字段名。
  VdbWireRecord stray = record;
  stray.set(QStringLiteral("No_Such_Field"), VdbWireValue::fromNumber(1));
  QVERIFY(!VdbGateway::encode(QStringLiteral("VDB_4"), {stray}, dir.filePath(QStringLiteral("stray.json")), &error));
  QCOMPARE(error, QStringLiteral("VdbUnknownField: No_Such_Field"));
  QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("stray.json"))));

  // 目标文件已经存在：引擎不覆盖，原内容不动。
  QFile existing(path);
  QVERIFY(existing.open(QIODevice::ReadOnly));
  const QByteArray before = existing.readAll();
  existing.close();
  QVERIFY(!before.isEmpty());
  QVERIFY(!VdbGateway::encode(QStringLiteral("VDB_4"), {record}, path, &error));
  QCOMPARE(error, QStringLiteral("VdbOutputPublishFailed"));
  QVERIFY(existing.open(QIODevice::ReadOnly));
  QCOMPARE(existing.readAll(), before);
  existing.close();

  // 解码失败不动调用方的数据，原因照写。
  const QString broken = dir.filePath(QStringLiteral("broken.json"));
  {
    QFile file(broken);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write("{ not json");
  }
  QVERIFY(!VdbGateway::decode(QStringLiteral("VDB_4"), broken, &decoded, &error));
  QVERIFY(!error.isEmpty());
  QCOMPARE(decoded.size(), 1);
  QVERIFY(!VdbGateway::decode(QStringLiteral("VDB_9999"), path, &decoded, &error));
  QCOMPARE(error, QStringLiteral("VdbNoStandardProfile: VDB_9999"));
  QCOMPARE(decoded.size(), 1);
}

// 调用进行中改设置：进行中的调用不受影响，新设置从下一次调用开始生效。
void TestVdbGatewayContract::settingsChangedDuringACallApplyAtTheNextCall() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QVERIFY2(!gateway.authenticate().has(), "authenticate failed");
  QVector<VdbChoice> areas;
  VdbError error;
  const auto acted = actDuring(
      stub, [&] { gateway.applySettings(VdbConnectionSettings{}); },
      [&] { error = gateway.workAreas(1, 20, &areas); });
  QVERIFY(acted);
  QVERIFY2(!error.has(), qPrintable(errorText(error)));
  QCOMPARE(stub.ticketRequests, 2); // 401 一次重取，和没改设置时一样
  QVERIFY(gateway.settings().baseUrl.isEmpty());
  QVERIFY(gateway.workAreas(1, 20, &areas).kind == VdbErrorKind::Configuration);
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

QTEST_GUILESS_MAIN(TestVdbGatewayContract)
#include "tst_vdbgateway_contract.moc"
