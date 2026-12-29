// tst_vdbgateway_contract — VdbGateway：设置校验的落点，以及对本机模拟器的真实收发（PR-B）。
// 模拟器是仓库钉住的子模块 vendor/vdb-simulator；没检出时收发用例明确失败（设计 §9）。
#include "../src/services/vdbgateway.h"
#include "support/vdbsimulatorfixture.h"

#include <QDeadlineTimer>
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
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <utility>
#include <vector>

using namespace paleo::vdb;

namespace {
using paleo::vdb::test::Simulator;

QString errorText(const VdbError &error) {
  return QStringLiteral("kind=%1 %2").arg(int(error.kind)).arg(error.message);
}

bool encodeGatewayForTest(const QString &typeCode, const QVector<VdbWireRecord> &records, const QString &path,
                          QString *error) {
  if (error) error->clear();
  const paleo::VoidResult result = VdbGateway::encode(typeCode, records, path);
  if (!result && error) *error = result.message();
  return result.hasValue();
}

bool decodeGatewayForTest(const QString &typeCode, const QString &path, QVector<VdbWireRecord> *records,
                          QString *error) {
  if (error) error->clear();
  const paleo::VoidResult result = VdbGateway::decode(typeCode, path, records);
  if (!result && error) *error = result.message();
  return result.hasValue();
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

// ---- 上传链路（PR-D Task 3）。数据集、校验、提交的口径同上传编排（vdbexchangeworkflow_upload.cpp）----

// 上传目录里的一个数据集：编号，和它授权的对象类型（井优先，只授权了井筒才用井筒）。
struct UploadDataset {
  QString typeId, bot;
};

UploadDataset uploadDataset(const QVector<VdbDataset> &datasets, const char *code) {
  UploadDataset out;
  const auto wellbore = [](const QString &bot) {
    return bot.contains(QStringLiteral("wellbore"), Qt::CaseInsensitive) || bot.contains(QStringLiteral("井筒"));
  };
  for (const VdbDataset &dataset : datasets) {
    if (dataset.typeCode != QLatin1String(code)) continue;
    if (out.bot.isEmpty() || (wellbore(out.bot) && !wellbore(dataset.bot))) {
      out.bot = dataset.bot;
      out.typeId = dataset.typeId;
    }
  }
  return out;
}

// 一条必填齐全的井头：井名、经度、纬度（来源坐标就是度，不写投影坐标）。
VdbWireRecord geographicWellHead(const QString &well) {
  VdbWireRecord record;
  record.set(QStringLiteral("Well_Name"), VdbWireValue::fromString(well));
  record.set(QStringLiteral("Longitude"), VdbWireValue::fromNumber(120.5));
  record.set(QStringLiteral("Latitude"), VdbWireValue::fromNumber(30.25));
  return record;
}

// 等一条上传的转换日志到终态（模拟器前两次查询回 WAIT、PROCESS），返回终态行；没等到返回的行没有日志号。
VdbExchangeStatus waitTerminal(VdbGateway &gateway, const QString &logId, int timeoutMs = 60000) {
  QDeadlineTimer deadline(timeoutMs);
  for (;;) {
    QVector<VdbExchangeStatus> rows;
    if (gateway.statuses({logId}, &rows).has()) return {};
    for (const VdbExchangeStatus &row : rows)
      if (row.state == VdbExchangeState::Success || row.state == VdbExchangeState::Fail) return row;
    if (deadline.hasExpired()) return {};
    QTest::qWait(200);
  }
}

// 模拟器状态库里数一个数。只读打开（模拟器自己一直开着这个库），用完即撤连接。
int simulatorCount(const Simulator &simulator, const QString &sql, const QVariant &argument = {}) {
  static int connection = 0;
  const QString name = QStringLiteral("vdb_simulator_probe_%1").arg(++connection);
  int count = -1;
  {
    QSqlDatabase db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), name);
    db.setDatabaseName(simulator.stateDatabase());
    db.setConnectOptions(QStringLiteral("QSQLITE_OPEN_READONLY"));
    if (db.open()) {
      QSqlQuery pragma(db);
      pragma.exec(QStringLiteral("PRAGMA busy_timeout = 8000"));
      QSqlQuery query(db);
      query.prepare(sql);
      if (argument.isValid()) query.addBindValue(argument);
      if (query.exec() && query.next()) count = query.value(0).toInt();
    }
    db.close();
  }
  QSqlDatabase::removeDatabase(name);
  return count;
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
  void simulatorAcceptsPaleoLithofaciesIdentityAndWkt1Crs();
  void simulatorVideoParityEndpoints();
  void simulatorUploadsAndSubmits();
  void simulatorRejectsMissingMetadata();
  void simulatorLostSubmitReplyIsSubmissionUnknown();
  void simulatorConversionErrorIsReported();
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
  void v2CatalogAndZmapGridRoundTrip();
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

// 上传链路对着仓库钉住的模拟器（设计 §9）：上传得到文件号，校验通过，提交得到日志号，轮询到终态。
// 状态行带回资源号——编排靠它把一批日志号对回各条。
void TestVdbGatewayContract::simulatorUploadsAndSubmits() {
  Simulator simulator;
  Simulator::requireAvailable();
  QVERIFY2(simulator.start(), qPrintable(simulator.failure()));
  VdbGateway gateway;
  gateway.applySettings(simulator.settings());
  const auto authenticated = gateway.authenticate();
  QVERIFY2(!authenticated.has(), qPrintable(errorText(authenticated)));
  QVector<VdbDataset> datasets;
  const auto catalogued = gateway.datasets(true, QString(), &datasets);
  QVERIFY2(!catalogued.has(), qPrintable(errorText(catalogued)));
  const UploadDataset head = uploadDataset(datasets, "VDB_1");
  QVERIFY(!head.typeId.isEmpty());
  QVERIFY(!head.bot.isEmpty());

  QTemporaryDir dir;
  const QString path = dir.filePath(QStringLiteral("VDB_1.json"));
  QString error;
  QVERIFY2(encodeGatewayForTest(QStringLiteral("VDB_1"), {geographicWellHead(QStringLiteral("PALEO-CONTRACT-1"))}, path,
                              &error),
           qPrintable(error));
  QString fileId;
  const auto uploaded = gateway.upload(path, QStringLiteral("VDB_1.json"), &fileId);
  QVERIFY2(!uploaded.has(), qPrintable(errorText(uploaded)));
  QVERIFY(!fileId.isEmpty());
  VdbUploadItem item;
  item.bo = QStringLiteral("PALEO-CONTRACT-1");
  item.bot = head.bot;
  item.resourceId = QStringLiteral("paleo-contract-1");
  item.resourceName = QStringLiteral("PALEO-CONTRACT-1 well header");
  item.typeId = head.typeId;
  item.fileIds = {fileId};
  const auto validated = gateway.validateSubmission({item}, {}, QString());
  QVERIFY2(!validated.has(), qPrintable(errorText(validated)));
  QStringList logs;
  const auto submitted = gateway.submit({item}, {}, QString(), &logs);
  QVERIFY2(!submitted.has(), qPrintable(errorText(submitted)));
  QCOMPARE(logs.size(), 1);
  const VdbExchangeStatus terminal = waitTerminal(gateway, logs.first());
  QVERIFY2(terminal.state == VdbExchangeState::Success, qPrintable(simulator.output()));
  QCOMPARE(terminal.resourceId, item.resourceId);
  QCOMPARE(terminal.logId, logs.first());
}

// 平台登记了必填元数据（模拟器 --require-metadata）：缺它的提交在校验这一步就被明确拦下，不是“结果未知”。
// 编排先校验再提交，所以平台上一条记录都没有。补上之后通过。
void TestVdbGatewayContract::simulatorRejectsMissingMetadata() {
  Simulator simulator;
  Simulator::requireAvailable();
  QVERIFY2(simulator.start({QStringLiteral("--require-metadata")}), qPrintable(simulator.failure()));
  VdbGateway gateway;
  gateway.applySettings(simulator.settings());
  const auto authenticated = gateway.authenticate();
  QVERIFY2(!authenticated.has(), qPrintable(errorText(authenticated)));
  QVector<VdbDataset> datasets;
  QVERIFY2(!gateway.datasets(true, QString(), &datasets).has(), "upload catalogue");
  const UploadDataset head = uploadDataset(datasets, "VDB_1");
  QTemporaryDir dir;
  const QString path = dir.filePath(QStringLiteral("VDB_1.json"));
  QString error;
  QVERIFY2(encodeGatewayForTest(QStringLiteral("VDB_1"), {geographicWellHead(QStringLiteral("PALEO-META-1"))}, path,
                              &error),
           qPrintable(error));
  QString fileId;
  const auto uploaded = gateway.upload(path, QStringLiteral("VDB_1.json"), &fileId);
  QVERIFY2(!uploaded.has(), qPrintable(errorText(uploaded)));
  VdbUploadItem item;
  item.bo = QStringLiteral("PALEO-META-1");
  item.bot = head.bot;
  item.resourceId = QStringLiteral("paleo-contract-meta");
  item.resourceName = QStringLiteral("PALEO-META-1 well header");
  item.typeId = head.typeId;
  item.fileIds = {fileId};

  const auto refused = gateway.validateSubmission({item}, {}, QString());
  QVERIFY2(refused.has(), "the platform registered a mandatory field; validation must report it");
  QVERIFY2(refused.kind != VdbErrorKind::SubmissionUnknown && refused.kind != VdbErrorKind::Cancelled,
           qPrintable(errorText(refused))); // 平台没受理：是明确的拒绝，不是“不知道收没收到”
  QCOMPARE(refused.kind, VdbErrorKind::InvalidInput);
  QStringList logs;
  const auto submitted = gateway.submit({item}, {}, QString(), &logs);
  QVERIFY2(submitted.has() && submitted.kind != VdbErrorKind::SubmissionUnknown, qPrintable(errorText(submitted)));
  QVERIFY(logs.isEmpty());
  QCOMPARE(simulatorCount(simulator, QStringLiteral("SELECT COUNT(*) FROM logs WHERE resource=? AND direction='up'"),
                          item.resourceId),
           0);

  // 补上平台登记的那一条（reviewRef，字符串，必填）：校验和提交都通过。值按平台要的 JSON 类型给。
  item.metadata.append({QStringLiteral("reviewRef"), QStringLiteral("Synthetic review reference"),
                        QStringLiteral("string"), QStringLiteral("\"PALEO-REVIEW-1\""), true});
  const auto validated = gateway.validateSubmission({item}, {}, QString());
  QVERIFY2(!validated.has(), qPrintable(errorText(validated)));
  const auto accepted = gateway.submit({item}, {}, QString(), &logs);
  QVERIFY2(!accepted.has(), qPrintable(errorText(accepted)));
  QCOMPARE(logs.size(), 1);
  QCOMPARE(simulatorCount(simulator, QStringLiteral("SELECT COUNT(*) FROM logs WHERE resource=? AND direction='up'"),
                          item.resourceId),
           1);
}

// 提交已经在平台上落库、应答没回来（模拟器 --lose-first-submit-reply）：引擎报“结果未知”，网关不重发。
// 平台那边只有一份、只收到一次提交——从模拟器的状态库里数出来。这一条钉的是“不重发”：
// 再提交一次模拟器会照收（它不按资源号去重），平台上就有两份。
void TestVdbGatewayContract::simulatorLostSubmitReplyIsSubmissionUnknown() {
  Simulator simulator;
  Simulator::requireAvailable();
  QVERIFY2(simulator.start({QStringLiteral("--lose-first-submit-reply")}), qPrintable(simulator.failure()));
  VdbGateway gateway;
  gateway.applySettings(simulator.settings());
  const auto authenticated = gateway.authenticate();
  QVERIFY2(!authenticated.has(), qPrintable(errorText(authenticated)));
  QVector<VdbDataset> datasets;
  QVERIFY2(!gateway.datasets(true, QString(), &datasets).has(), "upload catalogue");
  const UploadDataset head = uploadDataset(datasets, "VDB_1");
  QTemporaryDir dir;
  const QString path = dir.filePath(QStringLiteral("VDB_1.json"));
  QString error;
  QVERIFY2(encodeGatewayForTest(QStringLiteral("VDB_1"), {geographicWellHead(QStringLiteral("PALEO-LOST-1"))}, path,
                              &error),
           qPrintable(error));
  QString fileId;
  const auto uploaded = gateway.upload(path, QStringLiteral("VDB_1.json"), &fileId);
  QVERIFY2(!uploaded.has(), qPrintable(errorText(uploaded)));
  VdbUploadItem item;
  item.bo = QStringLiteral("PALEO-LOST-1");
  item.bot = head.bot;
  item.resourceId = QStringLiteral("paleo-contract-lost");
  item.resourceName = QStringLiteral("PALEO-LOST-1 well header");
  item.typeId = head.typeId;
  item.fileIds = {fileId};
  const auto validated = gateway.validateSubmission({item}, {}, QString());
  QVERIFY2(!validated.has(), qPrintable(errorText(validated)));

  QStringList logs;
  const auto submitted = gateway.submit({item}, {}, QString(), &logs);
  QVERIFY2(submitted.kind == VdbErrorKind::SubmissionUnknown, qPrintable(errorText(submitted)));
  QVERIFY(logs.isEmpty()); // 手里没有日志号：这就是编排把它记成“待复核”的原因
  // 平台落了库、提交只到过一次。审计行在应答掐断之后才写，等它出现。
  QTRY_COMPARE(simulatorCount(simulator, QStringLiteral(
                                  "SELECT COUNT(*) FROM wire_audit WHERE route='/exchange/saveResourceList'")),
               1);
  QCOMPARE(simulatorCount(simulator, QStringLiteral("SELECT COUNT(*) FROM logs WHERE resource=? AND direction='up'"),
                          item.resourceId),
           1);
}

// 平台转换上传的文件失败（模拟器 --conversion-error）：终态 Fail，错误类型和原文是平台给的。
void TestVdbGatewayContract::simulatorConversionErrorIsReported() {
  Simulator simulator;
  Simulator::requireAvailable();
  QVERIFY2(simulator.start({QStringLiteral("--conversion-error"), QStringLiteral("DataFileServerError")}),
           qPrintable(simulator.failure()));
  VdbGateway gateway;
  gateway.applySettings(simulator.settings());
  const auto authenticated = gateway.authenticate();
  QVERIFY2(!authenticated.has(), qPrintable(errorText(authenticated)));
  QVector<VdbDataset> datasets;
  QVERIFY2(!gateway.datasets(true, QString(), &datasets).has(), "upload catalogue");
  const UploadDataset head = uploadDataset(datasets, "VDB_1");
  QTemporaryDir dir;
  const QString path = dir.filePath(QStringLiteral("VDB_1.json"));
  QString error;
  QVERIFY2(encodeGatewayForTest(QStringLiteral("VDB_1"), {geographicWellHead(QStringLiteral("PALEO-FAIL-1"))}, path,
                              &error),
           qPrintable(error));
  QString fileId;
  const auto uploaded = gateway.upload(path, QStringLiteral("VDB_1.json"), &fileId);
  QVERIFY2(!uploaded.has(), qPrintable(errorText(uploaded)));
  VdbUploadItem item;
  item.bo = QStringLiteral("PALEO-FAIL-1");
  item.bot = head.bot;
  item.resourceId = QStringLiteral("paleo-contract-fail");
  item.resourceName = QStringLiteral("PALEO-FAIL-1 well header");
  item.typeId = head.typeId;
  item.fileIds = {fileId};
  const auto validated = gateway.validateSubmission({item}, {}, QString());
  QVERIFY2(!validated.has(), qPrintable(errorText(validated)));
  QStringList logs;
  const auto submitted = gateway.submit({item}, {}, QString(), &logs);
  QVERIFY2(!submitted.has(), qPrintable(errorText(submitted)));
  QCOMPARE(logs.size(), 1);
  const VdbExchangeStatus terminal = waitTerminal(gateway, logs.first());
  QVERIFY2(terminal.state == VdbExchangeState::Fail, qPrintable(simulator.output()));
  QCOMPARE(terminal.errorType, QString("DataFileServerError"));
  QVERIFY2(!terminal.errorMessage.isEmpty(), "the platform's own diagnostic text");
  QCOMPARE(terminal.resourceId, item.resourceId);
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
  QVERIFY2(encodeGatewayForTest(QStringLiteral("VDB_4"), {record}, path, &error), qPrintable(error));
  QVERIFY(error.isEmpty());
  QVERIFY(QFileInfo::exists(path));
  QVector<VdbWireRecord> decoded;
  QVERIFY2(decodeGatewayForTest(QStringLiteral("VDB_4"), path, &decoded, &error), qPrintable(error));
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
  QVERIFY(!encodeGatewayForTest(QStringLiteral("VDB_4"), {incomplete}, dir.filePath(QStringLiteral("bad.json")), &error));
  QVERIFY2(error.contains(QStringLiteral("VdbMissingField")), qPrintable(error));
  QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("bad.json"))));

  // 目录里没有的字段：网关自己拦下，原因带字段名。
  VdbWireRecord stray = record;
  stray.set(QStringLiteral("No_Such_Field"), VdbWireValue::fromNumber(1));
  QVERIFY(!encodeGatewayForTest(QStringLiteral("VDB_4"), {stray}, dir.filePath(QStringLiteral("stray.json")), &error));
  QCOMPARE(error, QStringLiteral("VdbUnknownField: No_Such_Field"));
  const auto strayResult = VdbGateway::encode(QStringLiteral("VDB_4"), {stray}, dir.filePath(QStringLiteral("stray2.json")));
  QCOMPARE(strayResult.code(), QStringLiteral("vdb_codec_failed"));
  QCOMPARE(strayResult.context().value(QStringLiteral("rule")).toString(), QStringLiteral("VdbUnknownField"));
  QCOMPARE(strayResult.context().value(QStringLiteral("typeCode")).toString(), QStringLiteral("VDB_4"));
  QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("stray.json"))));

  // 目标文件已经存在：引擎不覆盖，原内容不动。
  QFile existing(path);
  QVERIFY(existing.open(QIODevice::ReadOnly));
  const QByteArray before = existing.readAll();
  existing.close();
  QVERIFY(!before.isEmpty());
  QVERIFY(!encodeGatewayForTest(QStringLiteral("VDB_4"), {record}, path, &error));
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
  QVERIFY(!decodeGatewayForTest(QStringLiteral("VDB_4"), broken, &decoded, &error));
  QVERIFY(!error.isEmpty());
  QCOMPARE(decoded.size(), 1);
  QVERIFY(!decodeGatewayForTest(QStringLiteral("VDB_9999"), path, &decoded, &error));
  QCOMPARE(error, QStringLiteral("VdbNoStandardProfile: VDB_9999"));
  QCOMPARE(decoded.size(), 1);
}

// 视频/端点对齐：packages、deptTree、datasets、resources、geoscope 各端点
// 与模拟器返回一致（与设置变更隔离无关）。
void TestVdbGatewayContract::simulatorAcceptsPaleoLithofaciesIdentityAndWkt1Crs() {
  Simulator simulator;
  Simulator::requireAvailable();
  QVERIFY2(simulator.start({QStringLiteral("--software"), QString::fromLatin1(kDefaultSoftware),
                            QStringLiteral("--software-version"), QString::fromLatin1(kDefaultSoftwareVersion),
                            QStringLiteral("--crs-parameters"), QStringLiteral("body")}),
           qPrintable(simulator.failure()));
  VdbConnectionSettings cfg = simulator.settings();
  cfg.software = QString::fromLatin1(kDefaultSoftware);
  cfg.softwareVersion = QString::fromLatin1(kDefaultSoftwareVersion);
  VdbGateway gateway;
  gateway.applySettings(cfg);
  const auto authErr = gateway.authenticate();
  QVERIFY2(!authErr.has(), qPrintable(errorText(authErr)));

  QVector<VdbCrs> utm50, mercator;
  QVERIFY2(!gateway.coordinateSystems(true, 1, 10, QStringLiteral("32650"), &utm50).has(), "getCrsListByPage 32650");
  QVERIFY2(!gateway.coordinateSystems(true, 1, 10, QStringLiteral("3857"), &mercator).has(), "getCrsListByPage 3857");
  QVERIFY(!utm50.isEmpty() && !utm50.first().wkt.isEmpty());
  QVERIFY(!mercator.isEmpty() && !mercator.first().wkt.isEmpty());

  // 上传 VDB_1（携带 WKT1 crs）并等待入库成功
  QVector<VdbDataset> upDatasets;
  QVERIFY2(!gateway.datasets(true, QString(), &upDatasets).has(), "upload datasets");
  const UploadDataset upHead = uploadDataset(upDatasets, "VDB_1");
  QVERIFY(!upHead.typeId.isEmpty() && !upHead.bot.isEmpty());
  QTemporaryDir dir;
  const QString path = dir.filePath(QStringLiteral("VDB_1_wkt.json"));
  QString encodeErr;
  VdbWireRecord headRec = geographicWellHead(QStringLiteral("PALEO-WKT-1"));
  headRec.set(QStringLiteral("X"), VdbWireValue::fromNumber(837170.0));
  headRec.set(QStringLiteral("Y"), VdbWireValue::fromNumber(3350500.0));
  headRec.set(QStringLiteral("Horizontal_coordinate_system"), VdbWireValue::fromString(utm50.first().wkt));
  headRec.set(QStringLiteral("Coord_Units"), VdbWireValue::fromString(QStringLiteral("m")));
  QVERIFY2(encodeGatewayForTest(QStringLiteral("VDB_1"), {headRec}, path, &encodeErr), qPrintable(encodeErr));
  QString fileId;
  QVERIFY2(!gateway.upload(path, QStringLiteral("VDB_1_wkt.json"), &fileId).has(), "upload file");
  VdbUploadItem upItem;
  upItem.bo = QStringLiteral("PALEO-WKT-1");
  upItem.bot = upHead.bot;
  upItem.resourceId = QStringLiteral("paleo-wkt-1");
  upItem.resourceName = QStringLiteral("PALEO-WKT-1 well header");
  upItem.typeId = upHead.typeId;
  upItem.fileIds = {fileId};
  upItem.crs = utm50.first().wkt;
  QVERIFY2(!gateway.validateSubmission({upItem}, {}, QString()).has(), "validate WKT1 upload");
  QStringList upLogs;
  QVERIFY2(!gateway.submit({upItem}, {}, QString(), &upLogs).has(), "submit WKT1 upload");
  QCOMPARE(upLogs.size(), 1);
  const VdbExchangeStatus upDone = waitTerminal(gateway, upLogs.first());
  QVERIFY2(upDone.state == VdbExchangeState::Success, qPrintable(upDone.errorMessage));

  // 下载 VDB_1 并请求目标 WKT1（EPSG:3857），验证服务端按 WKT1 转换坐标并返回文件
  QVector<VdbDataset> dlDatasets;
  QVERIFY2(!gateway.datasets(false, QString(), &dlDatasets).has(), "download datasets");
  QString headTypeId, headBot;
  for (const auto &d : dlDatasets) {
    if (d.typeCode == QLatin1String("VDB_1")) {
      headTypeId = d.typeId;
      headBot = d.bot.isEmpty() ? QStringLiteral("井筒") : d.bot;
      break;
    }
  }
  VdbResourceQuery rq;
  rq.bot = headBot;
  rq.typeIds = {headTypeId};
  QVector<VdbResource> resources;
  QVERIFY2(!gateway.resources(rq, &resources).has(), "list resources");
  QVERIFY(!resources.isEmpty());
  QVector<VdbDownloadLog> dlLogs;
  const auto dlReqErr = gateway.requestDownload(headBot, headTypeId, {resources.first()},
                                                mercator.first().wkt, &dlLogs);
  QVERIFY2(!dlReqErr.has(), qPrintable(errorText(dlReqErr)));
  const QString dlFileId = waitForSuccess(gateway, dlLogs.first().logId);
  QVERIFY(!dlFileId.isEmpty());
  const QString dlPath = simulator.filePath(QStringLiteral("VDB_1_3857.json"));
  VdbDownloadReceipt receipt;
  QVERIFY2(!gateway.download(dlFileId, dlPath, &receipt).has(), "download 3857");
  QVector<VdbWireRecord> decoded;
  QString decodeErr;
  QVERIFY2(decodeGatewayForTest(QStringLiteral("VDB_1"), dlPath, &decoded, &decodeErr), qPrintable(decodeErr));
  QVERIFY(!decoded.isEmpty());
  QCOMPARE(decoded.first().value(QStringLiteral("Horizontal_coordinate_system"))->text,
           QStringLiteral("EPSG:3857"));
}

void TestVdbGatewayContract::simulatorVideoParityEndpoints() {
  Simulator simulator;
  Simulator::requireAvailable();
  QVERIFY2(simulator.start(), qPrintable(simulator.failure()));
  VdbGateway gateway;
  gateway.applySettings(simulator.settings());
  QVERIFY2(!gateway.authenticate().has(), "authenticate failed");

  QVector<VdbPackage> pkgs;
  qint64 pkgTotal = -1;
  const auto pkgErr = gateway.packages(1, 15, simulator.settings().software, QStringLiteral("sim-user"), &pkgs, &pkgTotal);
  QVERIFY2(!pkgErr.has(), qPrintable(errorText(pkgErr)));
  QCOMPARE(pkgs.size(), 1);
  QCOMPARE(pkgTotal, qint64(1));
  QCOMPARE(pkgs.first().softwareVersion, simulator.settings().softwareVersion);
  QCOMPARE(pkgs.first().creator, QStringLiteral("sim-user"));
  QVERIFY(!pkgs.first().createDate.isEmpty());

  QVector<VdbDeptNode> deptTree;
  const auto deptErr = gateway.deptTree(&deptTree);
  QVERIFY2(!deptErr.has(), qPrintable(errorText(deptErr)));
  QCOMPARE(deptTree.size(), 1);
  QCOMPARE(deptTree.first().name, QStringLiteral("Simulation"));
  QVERIFY(!deptTree.first().users.isEmpty());
  QCOMPARE(deptTree.first().users.first().nickName, QStringLiteral("Synthetic reader"));

  QVector<VdbDataset> datasets;
  QVERIFY2(!gateway.datasets(false, pkgs.first().id, QString(), &datasets).has(), "datasets failed");
  QString headTypeId;
  for (const auto &ds : datasets) {
    QVERIFY(!ds.typePath.isEmpty());
    QVERIFY(!ds.bots.isEmpty());
    if (ds.typeCode == QLatin1String("VDB_1")) headTypeId = ds.typeId;
  }
  QVERIFY(!headTypeId.isEmpty());

  VdbResourceQuery rq;
  rq.bot = QStringLiteral("well");
  rq.typeIds = {headTypeId};
  rq.packageId = pkgs.first().id;
  rq.current = 1;
  rq.size = 15;
  QVector<VdbResource> resources;
  qint64 resTotal = -1;
  const auto resErr = gateway.resources(rq, &resources, &resTotal);
  QVERIFY2(!resErr.has(), qPrintable(errorText(resErr)));
  QVERIFY(!resources.isEmpty());
  QVERIFY(!resources.first().typeName.isEmpty());
  QVERIFY(!resources.first().workArea.isEmpty());
  QVERIFY(!resources.first().source.isEmpty());
  QVERIFY(!resources.first().creator.isEmpty());
  QVERIFY(!resources.first().createTime.isEmpty());
  QVERIFY(!resources.first().vdbFileId.isEmpty());
  QVERIFY(!resources.first().epObject.isEmpty());
  QVERIFY(!resources.first().epObjectType.isEmpty());

  QVector<VdbDownloadLog> logs;
  const auto crsErr = gateway.requestDownload(resources.first().bot, headTypeId, {resources.first()},
                                              QStringLiteral("EPSG:4326"), &logs);
  QVERIFY2(!crsErr.has(), qPrintable(errorText(crsErr)));
  QCOMPARE(logs.size(), 1);

  Simulator geoSim;
  QVERIFY2(geoSim.start({QStringLiteral("--profile"), QStringLiteral("geoscope-catalog")}), qPrintable(geoSim.failure()));
  VdbGateway geoGw;
  auto geoSettings = geoSim.settings();
  geoSettings.software = QStringLiteral("GeoScope");
  geoSettings.softwareVersion = QStringLiteral("4.0.1");
  geoGw.applySettings(geoSettings);
  QVERIFY2(!geoGw.authenticate().has(), "geoscope authenticate failed");
  QVector<VdbDataset> geoDatasets;
  QVERIFY2(!geoGw.datasets(false, QString(), QString(), &geoDatasets).has(), "geoscope datasets failed");
  QCOMPARE(geoDatasets.size(), 23);
}

void TestVdbGatewayContract::v2CatalogAndZmapGridRoundTrip() {
  for (const char *code : {"VDB_316", "VDB_302", "VDB_304", "VDB_2268"})
    QVERIFY2(VdbGateway::supportsJson(QString::fromLatin1(code)), code);
  QVERIFY(VdbGateway::supportsZmapGrid(QStringLiteral("VDB_305")));
  QVERIFY(VdbGateway::supportsZmapGrid(QStringLiteral("VDB_306")));
  QVERIFY(!VdbGateway::supportsJson(QStringLiteral("VDB_305")));

  const auto wFields = VdbGateway::fields(QStringLiteral("VDB_2268"));
  bool hasWelborel = false;
  for (const auto &f : wFields)
    if (f.wireCode == QLatin1String("Welborel_No")) hasWelborel = true;
  QVERIFY(hasWelborel);

  VdbZmapGrid grid;
  grid.typeCode = QStringLiteral("VDB_306");
  grid.comments = {QStringLiteral("Depth grid test")};
  grid.rowCount = 2;
  grid.colCount = 3;
  grid.xMin = 100.0; grid.xMax = 300.0;
  grid.yMin = 200.0; grid.yMax = 300.0;
  grid.values = {1500.25, std::numeric_limits<double>::quiet_NaN(), 1502.75, 1504.0, 1505.5, 1506.0};
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  const QString gridPath = tmp.filePath(QStringLiteral("depth.grid"));
  const auto enc = VdbGateway::encodeZmapGrid(QStringLiteral("VDB_306"), grid, gridPath);
  QVERIFY2(enc.hasValue(), qPrintable(enc.message()));
  const auto dec = VdbGateway::decodeZmapGrid(QStringLiteral("VDB_306"), gridPath);
  QVERIFY2(dec.hasValue(), qPrintable(dec.message()));
  QCOMPARE(dec.value().rowCount, 2);
  QCOMPARE(dec.value().colCount, 3);
  QVERIFY(std::isnan(dec.value().values.at(1)));
  QCOMPARE(dec.value().values.at(0), 1500.25);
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
