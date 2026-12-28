// 层：测试壳
#include <QByteArray>
#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QUrlQuery>

#include <functional>
#include <memory>

#include "services/vdbgateway.h"

using namespace paleo::vdb;

namespace {

struct RecordedRequest {
  QByteArray method;
  QByteArray target;
  QString path;
  QUrlQuery query;
  QHash<QByteArray, QByteArray> headers;
  QByteArray body;
};

struct MockResponse {
  int status = 200;
  QByteArray contentType = "application/json";
  QByteArray body = R"({"code":0,"msg":"","data":null})";
};

class MockHttpServer final : public QObject {
public:
  using Handler = std::function<MockResponse(const RecordedRequest &)>;
  explicit MockHttpServer(Handler handler, QObject *parent = nullptr)
      : QObject(parent), m_handler(std::move(handler)) {
    connect(&m_server, &QTcpServer::newConnection, this, [this] {
      while (QTcpSocket *sock = m_server.nextPendingConnection()) {
        auto buf = std::make_shared<QByteArray>();
        connect(sock, &QTcpSocket::readyRead, sock, [this, sock, buf] {
          *buf += sock->readAll();
          const int headerEnd = buf->indexOf("\r\n\r\n");
          if (headerEnd < 0) return;
          const QByteArray head = buf->left(headerEnd);
          const QList<QByteArray> lines = head.split('\n');
          if (lines.isEmpty()) return;
          const QList<QByteArray> start = lines.first().trimmed().split(' ');
          if (start.size() < 2) return;
          RecordedRequest req;
          req.method = start[0];
          req.target = start[1];
          const QUrl url = QUrl::fromEncoded("http://127.0.0.1" + req.target);
          req.path = url.path();
          req.query = QUrlQuery(url);
          int contentLength = 0;
          for (int i = 1; i < lines.size(); ++i) {
            const QByteArray line = lines[i].trimmed();
            const int colon = line.indexOf(':');
            if (colon <= 0) continue;
            const QByteArray k = line.left(colon).trimmed().toLower();
            const QByteArray v = line.mid(colon + 1).trimmed();
            req.headers.insert(k, v);
            if (k == "content-length") contentLength = v.toInt();
          }
          const int bodyStart = headerEnd + 4;
          if (buf->size() < bodyStart + contentLength) return;
          req.body = buf->mid(bodyStart, contentLength);
          buf->clear();
          requests.append(req);
          const MockResponse resp = m_handler(req);
          const QByteArray statusText = resp.status == 200 ? "OK" : (resp.status == 404 ? "Not Found" : "Error");
          QByteArray out = "HTTP/1.1 " + QByteArray::number(resp.status) + " " + statusText + "\r\n";
          out += "Content-Type: " + resp.contentType + "\r\n";
          out += "Content-Length: " + QByteArray::number(resp.body.size()) + "\r\n";
          out += "Connection: close\r\n\r\n";
          out += resp.body;
          sock->write(out);
          sock->disconnectFromHost();
        });
        connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
      }
    });
  }

  bool start() { return m_server.listen(QHostAddress::LocalHost, 0); }
  quint16 port() const { return m_server.serverPort(); }
  QVector<RecordedRequest> requests;

private:
  QTcpServer m_server;
  Handler m_handler;
};

VdbConnectionSettings makeSettings(quint16 port) {
  VdbConnectionSettings s;
  s.software = QStringLiteral("PaleoLithofacies");
  s.softwareVersion = QStringLiteral("1.0.0");
  s.baseUrl = QStringLiteral("http://127.0.0.1:%1").arg(port);
  s.helperPort = port;
  s.developmentHttp = true;
  s.inactivityTimeoutMs = 5000;
  return s;
}

MockResponse jsonOk(const QJsonValue &data) {
  QJsonObject env{{QStringLiteral("code"), 0}, {QStringLiteral("msg"), QString()}, {QStringLiteral("data"), data}};
  return {200, "application/json", QJsonDocument(env).toJson(QJsonDocument::Compact)};
}

} // namespace

class TestVdbWireQueryV28 final : public QObject {
  Q_OBJECT
private slots:
  void allV28EndpointsAndFallbacks();
  void multipartNullDataAndForeignTypeCodeRejection();
  void allowTestHttpToggleInvalidatesCachedConnection();
  void ticketOverrideAndBearerValidationAndRedaction();
  void multipartPartNumberOverflowAndFilenameEscaping();
  void multipartResumeSkipsUploadedPartsAndPreservesBytes();
};

void TestVdbWireQueryV28::allV28EndpointsAndFallbacks() {
  int deptAttempts = 0;
  int portRef = 0;
  QByteArray seenDataItemsBody;
  QByteArray seenAuthHeader;
  QByteArray seenMultipartBody;
  QString seenPushBatchId;

  MockHttpServer server([&](const RecordedRequest &req) -> MockResponse {
    if (req.path == QLatin1String("/getTicket")) {
      return jsonOk(QJsonObject{
          {QStringLiteral("software"), QStringLiteral("PaleoLithofacies")},
          {QStringLiteral("softwareVersion"), QStringLiteral("1.0.0")},
          {QStringLiteral("domain"), QStringLiteral("http://127.0.0.1:%1").arg(portRef)},
          {QStringLiteral("ticket"), QStringLiteral("ticket-123")},
      });
    }
    if (req.path == QLatin1String("/decryptTicket")) {
      return jsonOk(QJsonObject{
          {QStringLiteral("software"), QStringLiteral("PaleoLithofacies")},
          {QStringLiteral("softwareVersion"), QStringLiteral("1.0.0")},
          {QStringLiteral("loginName"), QStringLiteral("alice")},
      });
    }
    if (req.path == QLatin1String("/user/generateVDBTicket")) {
      seenAuthHeader = req.headers.value("authorization");
      return jsonOk(QStringLiteral("syn-ticket-xyz"));
    }
    if (req.path == QLatin1String("/exchange/searchAllPackageList")) {
      return jsonOk(QJsonObject{
          {QStringLiteral("current"), 1},
          {QStringLiteral("total"), 2},
          {QStringLiteral("records"), QJsonArray{
              QJsonObject{{QStringLiteral("id"), QStringLiteral("p1")},
                          {QStringLiteral("packageName"), QStringLiteral("pkg-1")},
                          {QStringLiteral("software"), QStringLiteral("GeoScope")},
                          {QStringLiteral("softwareVerison"), QStringLiteral("2.0")},
                          {QStringLiteral("creator"), QStringLiteral("bob")},
                          {QStringLiteral("createDate"), QStringLiteral("2026-12-26")}},
          }},
      });
    }
    if (req.path == QLatin1String("/exchange/getResourceListBySynergistic")) {
      return jsonOk(QJsonObject{
          {QStringLiteral("current"), 1},
          {QStringLiteral("total"), 1},
          {QStringLiteral("records"), QJsonArray{
              QJsonObject{{QStringLiteral("id"), QStringLiteral("res-9")},
                          {QStringLiteral("typeId"), QStringLiteral("t-foreign")},
                          {QStringLiteral("typeCode"), QStringLiteral("VDB_1")},
                          {QStringLiteral("typeName"), QStringLiteral("井头信息")},
                          {QStringLiteral("dataType"), QStringLiteral("json")},
                          {QStringLiteral("vdbFileId"), QStringLiteral("fid-9")},
                          {QStringLiteral("updateDate"), QStringLiteral("2026-12-26 10:00:00")},
                          {QStringLiteral("bo"), QStringLiteral("W1")},
                          {QStringLiteral("bot"), QStringLiteral("井筒")}},
          }},
      });
    }
    if (req.path == QLatin1String("/exchange/getResourceList")) {
      return jsonOk(QJsonObject{
          {QStringLiteral("current"), 1},
          {QStringLiteral("total"), 1},
          {QStringLiteral("records"), QJsonArray{
              QJsonObject{{QStringLiteral("resourceId"), QStringLiteral("r1")},
                          {QStringLiteral("typeId"), QStringLiteral("foreign-type-id")},
                          {QStringLiteral("typeCode"), QStringLiteral("VDB_1")},
                          {QStringLiteral("dataType"), QStringLiteral("json")}},
          }},
      });
    }
    if (req.path == QLatin1String("/softScenarioMapping/queryDatasetMapping")) {
      return jsonOk(QJsonArray{
          QJsonObject{{QStringLiteral("id"), QStringLiteral("m1")},
                      {QStringLiteral("scenarioId"), QStringLiteral("sc1")},
                      {QStringLiteral("vdbDatasetId"), QStringLiteral("vd1")},
                      {QStringLiteral("vdbDatasetCode"), QStringLiteral("VDB_1")},
                      {QStringLiteral("datasetType"), 1}},
      });
    }
    if (req.path == QLatin1String("/softScenarioMapping/queryDataItems")) {
      seenDataItemsBody = req.body;
      return jsonOk(QJsonArray{
          QJsonObject{{QStringLiteral("Id"), QStringLiteral("item-1")},
                      {QStringLiteral("datasetMappingId"), QStringLiteral("m1")},
                      {QStringLiteral("platformDataitemCode"), QStringLiteral("Well_Name")},
                      {QStringLiteral("vdbDataitemCode"), QStringLiteral("Well_Name")}},
      });
    }
    if (req.path == QLatin1String("/exchangeResource/oioToSoftware")) {
      return jsonOk(true);
    }
    if (req.path == QLatin1String("/pushDataMsg/resourceList")) {
      seenPushBatchId = req.query.queryItemValue(QStringLiteral("pushDataBachId"));
      return jsonOk(QJsonArray{
          QJsonObject{{QStringLiteral("id"), QStringLiteral("ps1")},
                      {QStringLiteral("resourceId"), QStringLiteral("r1")},
                      {QStringLiteral("status"), QStringLiteral("SUCCESS")}},
      });
    }
    if (req.path == QLatin1String("/exchange/getMultipartlargefile")) {
      return jsonOk(QJsonObject{
          {QStringLiteral("id"), QStringLiteral("mp-1")},
          {QStringLiteral("isMerge"), false},
          {QStringLiteral("parts"), QJsonArray{
              QJsonObject{{QStringLiteral("partNumber"), 2}, {QStringLiteral("uploaded"), true}},
              QJsonObject{{QStringLiteral("partNumber"), 1}, {QStringLiteral("uploaded"), false}},
          }},
      });
    }
    if (req.path == QLatin1String("/exchange/multipartUploadlargefile")) {
      seenMultipartBody = req.body;
      return jsonOk(QStringLiteral("上传成功"));
    }
    if (req.path == QLatin1String("/exchange/mergeChunkedfiles")) {
      return jsonOk(QStringLiteral("分片合并成功"));
    }
    if (req.path == QLatin1String("/user/getDeptTree")) {
      ++deptAttempts;
      if (req.method == "POST") {
        QJsonObject fail{{QStringLiteral("code"), 1},
                         {QStringLiteral("msg"), QStringLiteral("Request method 'POST' not supported")}};
        return {200, "application/json", QJsonDocument(fail).toJson(QJsonDocument::Compact)};
      }
      return jsonOk(QJsonArray{
          QJsonObject{{QStringLiteral("id"), QStringLiteral("d1")},
                      {QStringLiteral("name"), QStringLiteral("GeoDept")},
                      {QStringLiteral("userList"), QJsonArray{
                          QJsonObject{{QStringLiteral("username"), QStringLiteral("alice")},
                                      {QStringLiteral("nickName"), QStringLiteral("Alice")}}}}},
      });
    }
    return {404, "text/plain", "not found"};
  });
  QVERIFY(server.start());
  portRef = server.port();

  VdbGateway gw;
  gw.applySettings(makeSettings(server.port()));

  // §4.20 decryptTicket
  VdbTicketUser tu;
  const auto decErr = gw.decryptTicket(QStringLiteral("ticket-123"), &tu);
  QVERIFY2(!decErr.has(), qPrintable(decErr.message));
  QCOMPARE(tu.loginName, QStringLiteral("alice"));

  // §4.16 generateVDBTicket
  QString generated;
  const auto genErr = gw.generateVdbTicket(QStringLiteral("bearer-abc"),
                                           QStringLiteral("PaleoLithofacies"),
                                           QStringLiteral("1.0.0"), &generated);
  QVERIFY2(!genErr.has(), qPrintable(genErr.message));
  QCOMPARE(generated, QStringLiteral("syn-ticket-xyz"));
  QCOMPARE(seenAuthHeader, QByteArray("Bearer bearer-abc"));

  // §4.17 searchAllPackageList (with ticket override)
  gw.setTicketOverride(generated.toUtf8());
  QVector<VdbPackage> pkgs;
  qint64 pkgTotal = 0;
  const auto pkgErr = gw.allPackages(1, 10, {}, {}, &pkgs, &pkgTotal);
  QVERIFY2(!pkgErr.has(), qPrintable(pkgErr.message));
  QCOMPARE(pkgTotal, qint64(2));
  QCOMPARE(pkgs.first().softwareVersion, QStringLiteral("2.0"));
  gw.setTicketOverride({});

  // §4.18 getResourceListBySynergistic
  QVector<VdbResource> synRes;
  qint64 synTotal = 0;
  const auto synErr = gw.synergisticResources(QStringLiteral("p1"), 1, 10, {}, {}, &synRes, &synTotal);
  QVERIFY2(!synErr.has(), qPrintable(synErr.message));
  QCOMPARE(synRes.first().resourceId, QStringLiteral("res-9"));
  QCOMPARE(synRes.first().vdbFileId, QStringLiteral("fid-9"));
  QCOMPARE(synRes.first().createTime, QStringLiteral("2026-12-26 10:00:00"));

  // §4.8 allowForeignTypeId + expectedTypeCodes
  VdbResourceQuery rq;
  rq.bot = QStringLiteral("井筒");
  rq.typeIds = {QStringLiteral("paleo-type-id")};
  QVector<VdbResource> listed;
  QCOMPARE(gw.resources(rq, &listed, nullptr).kind, VdbErrorKind::Contract);
  rq.allowForeignTypeId = true;
  rq.expectedTypeCodes = {QStringLiteral("VDB_1")};
  const auto resOk = gw.resources(rq, &listed, nullptr);
  QVERIFY2(!resOk.has(), qPrintable(resOk.message));
  QCOMPARE(listed.size(), 1);
  QCOMPARE(listed.first().typeId, QStringLiteral("foreign-type-id"));

  // §4.21 & §4.22 scenario mappings (queryDataItems body MUST be JSON array!)
  QVector<VdbDatasetMapping> dsMaps;
  QVERIFY(!gw.datasetMappings(QStringLiteral("sc1"), QStringLiteral("PaleoLithofacies"),
                              QStringLiteral("1.0.0"), &dsMaps).has());
  QCOMPARE(dsMaps.first().datasetType, QStringLiteral("1"));
  QVector<VdbDataItemMapping> itemMaps;
  QVERIFY(!gw.dataItemMappings({QStringLiteral("m1")}, &itemMaps).has());
  QVERIFY(QJsonDocument::fromJson(seenDataItemsBody).isArray());
  QCOMPARE(itemMaps.first().id, QStringLiteral("item-1"));

  // §4.23 & §4.24 push & status
  VdbPushToSoftwareRequest pushReq;
  pushReq.scenarioId = QStringLiteral("sc1");
  pushReq.dataSource = {QStringLiteral("oio")};
  pushReq.dtoList = {{QStringLiteral("slice-1"), QStringLiteral("vd1"), QStringLiteral("EPSG:4326"), QStringLiteral("json")}};
  bool accepted = false;
  QVERIFY(!gw.pushResourcesToSoftware(pushReq, &accepted).has());
  QVERIFY(accepted);
  QVector<VdbPushResourceStatus> pushStatuses;
  QVERIFY(!gw.pushResourceStatuses(QStringLiteral("batch-42"), &pushStatuses).has());
  QCOMPARE(seenPushBatchId, QStringLiteral("batch-42"));
  QCOMPARE(pushStatuses.first().status, QStringLiteral("SUCCESS"));

  // §4.14.1~4.14.3 multipart
  VdbMultipartState mp;
  QVERIFY(!gw.multipartState(QStringLiteral("big.bin"), 10, 5, {}, &mp).has());
  QCOMPARE(mp.fileId, QStringLiteral("mp-1"));
  QCOMPARE(mp.parts.first().partNumber, 1);
  QVERIFY(!mp.parts.first().uploaded);
  QVERIFY(mp.parts.last().uploaded);
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  const QString filePath = tmp.filePath(QStringLiteral("big.bin"));
  QFile f(filePath);
  QVERIFY(f.open(QIODevice::WriteOnly));
  f.write("0123456789");
  f.close();
  QVERIFY(!gw.uploadPart(mp.fileId, 1, filePath, 0, 5).has());
  QVERIFY(seenMultipartBody.contains("01234"));
  QVERIFY(seenMultipartBody.contains("partData"));
  QVERIFY(!gw.mergeChunks(mp.fileId).has());

  // §4.25 getDeptTree POST -> GET fallback
  QVector<VdbDeptNode> tree;
  const auto deptErr = gw.deptTree(&tree);
  QVERIFY2(!deptErr.has(), qPrintable(deptErr.message));
  QCOMPARE(deptAttempts, 2);
  QCOMPARE(tree.first().name, QStringLiteral("GeoDept"));
}

void TestVdbWireQueryV28::multipartNullDataAndForeignTypeCodeRejection() {
  int portRef = 0;
  MockHttpServer server([&](const RecordedRequest &req) -> MockResponse {
    if (req.path == QLatin1String("/getTicket")) {
      return jsonOk(QJsonObject{
          {QStringLiteral("software"), QStringLiteral("PaleoLithofacies")},
          {QStringLiteral("softwareVersion"), QStringLiteral("1.0.0")},
          {QStringLiteral("domain"), QStringLiteral("http://127.0.0.1:%1").arg(portRef)},
          {QStringLiteral("ticket"), QStringLiteral("ticket-456")},
      });
    }
    if (req.path == QLatin1String("/exchange/getMultipartlargefile"))
      return jsonOk(QJsonValue::Null);
    if (req.path == QLatin1String("/exchange/getResourceList")) {
      return jsonOk(QJsonObject{
          {QStringLiteral("current"), 1},
          {QStringLiteral("total"), 1},
          {QStringLiteral("records"), QJsonArray{
              QJsonObject{{QStringLiteral("resourceId"), QStringLiteral("r2")},
                          {QStringLiteral("typeId"), QStringLiteral("foreign-type-id")},
                          {QStringLiteral("typeCode"), QStringLiteral("VDB_999")},
                          {QStringLiteral("dataType"), QStringLiteral("json")}},
          }},
      });
    }
    return {404, "text/plain", "not found"};
  });
  QVERIFY(server.start());
  portRef = server.port();

  VdbGateway gw;
  gw.applySettings(makeSettings(server.port()));
  VdbMultipartState mp;
  const auto mpErr = gw.multipartState(QStringLiteral("probe.bin"), 100, 50, {}, &mp);
  QCOMPARE(mpErr.kind, VdbErrorKind::RemoteFailure);
  QVERIFY(mpErr.message.contains(QStringLiteral("empty data")));

  VdbResourceQuery rq;
  rq.bot = QStringLiteral("井筒");
  rq.typeIds = {QStringLiteral("paleo-type-id")};
  rq.allowForeignTypeId = true;
  rq.expectedTypeCodes = {QStringLiteral("VDB_1")};
  QVector<VdbResource> listed;
  QCOMPARE(gw.resources(rq, &listed, nullptr).kind, VdbErrorKind::Contract);
}

void TestVdbWireQueryV28::allowTestHttpToggleInvalidatesCachedConnection() {
  VdbConnectionSettings s = makeSettings(19876);
  s.baseUrl = QStringLiteral("http://10.39.255.82:9065");
  s.allowTestHttp = true;
  s.inactivityTimeoutMs = 200;

  VdbGateway gw;
  gw.applySettings(s);
  VdbTicketUser tu;
  // allowTestHttp=true 应通过配置校验并缓存连接（随后进入网络层，而非 Configuration 错误）。
  const auto firstErr = gw.decryptTicket(QStringLiteral("ticket-1"), &tu);
  QVERIFY2(firstErr.kind != VdbErrorKind::Configuration, qPrintable(firstErr.message));

  // 关闭 allowTestHttp 后必须立即失效连接缓存并重新走配置校验，禁止继续明文发包。
  s.allowTestHttp = false;
  gw.applySettings(s);
  const auto secondErr = gw.decryptTicket(QStringLiteral("ticket-1"), &tu);
  QCOMPARE(secondErr.kind, VdbErrorKind::Configuration);
}

void TestVdbWireQueryV28::ticketOverrideAndBearerValidationAndRedaction() {
  int requestCount = 0;
  MockHttpServer server([&](const RecordedRequest &req) -> MockResponse {
    ++requestCount;
    if (req.path == QLatin1String("/exchange/searchAllPackageList")) {
      const QJsonObject env{
          {QStringLiteral("code"), 500},
          {QStringLiteral("msg"), QStringLiteral("rejected override-secret-token-42")},
          {QStringLiteral("data"), QJsonValue::Null},
      };
      return {200, "application/json", QJsonDocument(env).toJson(QJsonDocument::Compact)};
    }
    if (req.path == QLatin1String("/user/generateVDBTicket")) {
      const QJsonObject env{
          {QStringLiteral("code"), 401},
          {QStringLiteral("msg"), QStringLiteral("bad token bearer-secret-99")},
          {QStringLiteral("data"), QJsonValue::Null},
      };
      return {200, "application/json", QJsonDocument(env).toJson(QJsonDocument::Compact)};
    }
    return {404, "text/plain", "not found"};
  });
  QVERIFY(server.start());

  VdbGateway gw;
  gw.applySettings(makeSettings(server.port()));

  // CRLF 注入的 override ticket 和 Bearer Token 必须在发包前被拒绝。
  gw.setTicketOverride(QByteArray("good\r\nX-Injected: 1"));
  QVector<VdbPackage> pkgs;
  const auto crlfOverrideErr = gw.allPackages(1, 10, {}, {}, &pkgs, nullptr);
  QCOMPARE(crlfOverrideErr.kind, VdbErrorKind::InvalidInput);
  QCOMPARE(requestCount, 0);

  QString outTicket;
  const auto crlfBearerErr = gw.generateVdbTicket(QStringLiteral("tok\r\nX-Evil: 1"),
                                                  QStringLiteral("PaleoLithofacies"),
                                                  QStringLiteral("1.0.0"), &outTicket);
  QCOMPARE(crlfBearerErr.kind, VdbErrorKind::InvalidInput);
  QCOMPARE(requestCount, 0);

  // 合法 override ticket 在服务端回显时必须被脱敏，不得泄露到错误消息。
  gw.setTicketOverride(QByteArray("override-secret-token-42"));
  const auto overrideFail = gw.allPackages(1, 10, {}, {}, &pkgs, nullptr);
  QCOMPARE(overrideFail.kind, VdbErrorKind::RemoteFailure);
  QVERIFY(!overrideFail.message.contains(QStringLiteral("override-secret-token-42")));
  QVERIFY(overrideFail.message.contains(QStringLiteral("[redacted]")));
  gw.setTicketOverride({});

  // 合法 Bearer Token 在服务端回显时也必须被脱敏。
  const auto bearerFail = gw.generateVdbTicket(QStringLiteral("bearer-secret-99"),
                                               QStringLiteral("PaleoLithofacies"),
                                               QStringLiteral("1.0.0"), &outTicket);
  QCOMPARE(bearerFail.kind, VdbErrorKind::RemoteFailure);
  QVERIFY(!bearerFail.message.contains(QStringLiteral("bearer-secret-99")));
  QVERIFY(bearerFail.message.contains(QStringLiteral("[redacted]")));
}

void TestVdbWireQueryV28::multipartPartNumberOverflowAndFilenameEscaping() {
  int portRef = 0;
  QByteArray seenMultipartBody;
  MockHttpServer server([&](const RecordedRequest &req) -> MockResponse {
    if (req.path == QLatin1String("/getTicket")) {
      return jsonOk(QJsonObject{
          {QStringLiteral("software"), QStringLiteral("PaleoLithofacies")},
          {QStringLiteral("softwareVersion"), QStringLiteral("1.0.0")},
          {QStringLiteral("domain"), QStringLiteral("http://127.0.0.1:%1").arg(portRef)},
          {QStringLiteral("ticket"), QStringLiteral("ticket-mp")},
      });
    }
    if (req.path == QLatin1String("/exchange/getMultipartlargefile")) {
      return jsonOk(QJsonObject{
          {QStringLiteral("id"), QStringLiteral("mp-ovf")},
          {QStringLiteral("isMerge"), false},
          {QStringLiteral("parts"), QJsonArray{
              QJsonObject{{QStringLiteral("partNumber"), qint64(3000000000LL)},
                          {QStringLiteral("uploaded"), false}},
          }},
      });
    }
    if (req.path == QLatin1String("/exchange/multipartUploadlargefile")) {
      seenMultipartBody = req.body;
      return jsonOk(QJsonValue(true));
    }
    return {404, "text/plain", "not found"};
  });
  QVERIFY(server.start());
  portRef = server.port();

  VdbGateway gw;
  gw.applySettings(makeSettings(server.port()));

  // partNumber 超出 int 上限必须按 Contract 错误拒绝，避免 64->32 位截断成负分片号。
  VdbMultipartState mp;
  const auto ovfErr = gw.multipartState(QStringLiteral("big.bin"), 100, 50, {}, &mp);
  QCOMPARE(ovfErr.kind, VdbErrorKind::Contract);

  // uploadPart 文件名中的双引号必须转义，避免破坏 Content-Disposition 头结构。
  // 断言不得嵌进 if (f.open(...))：创建失败时零断言恒绿（Windows 文件名禁止 '"'，
  // 该车道原本一直空转）。Windows 上用不带引号的文件名钉住 uploadPart 通路，
  // 转义契约由允许 '"' 文件名的车道覆盖。
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
#ifdef Q_OS_WIN
  const QString trickyPath = tmp.filePath(QStringLiteral("ab.bin"));
#else
  const QString trickyPath = tmp.filePath(QStringLiteral("a\"b.bin"));
#endif
  QFile f(trickyPath);
  QVERIFY2(f.open(QIODevice::WriteOnly), qPrintable(f.errorString()));
  f.write("hello");
  f.close();
  const auto upErr = gw.uploadPart(QStringLiteral("mp-ovf"), 1, trickyPath, 0, 5);
  QVERIFY2(!upErr.has(), qPrintable(upErr.message));
#ifdef Q_OS_WIN
  QVERIFY(seenMultipartBody.contains("filename=\"ab.bin.part1\""));
#else
  QVERIFY(seenMultipartBody.contains("filename=\"a\\\"b.bin.part1\""));
#endif
}

void TestVdbWireQueryV28::multipartResumeSkipsUploadedPartsAndPreservesBytes() {
  QByteArray expected;
  expected.reserve(10000);
  for (int i = 0; i < 10000; ++i) expected.append(char((i * 31 + 7) & 0x7f));
  const int chunk = 4096;
  QMap<int, QByteArray> receivedParts;
  bool merged = false;
  int portRef = 0;
  MockHttpServer server([&](const RecordedRequest &req) -> MockResponse {
    if (req.path == QLatin1String("/getTicket")) {
      return jsonOk(QJsonObject{
          {QStringLiteral("software"), QStringLiteral("PaleoLithofacies")},
          {QStringLiteral("softwareVersion"), QStringLiteral("1.0.0")},
          {QStringLiteral("domain"), QStringLiteral("http://127.0.0.1:%1").arg(portRef)},
          {QStringLiteral("ticket"), QStringLiteral("tk-mp")},
      });
    }
    if (req.path == QLatin1String("/exchange/getMultipartlargefile")) {
      return jsonOk(QJsonObject{
          {QStringLiteral("id"), QStringLiteral("mp-resume")},
          {QStringLiteral("isMerge"), false},
          {QStringLiteral("parts"), QJsonArray{
              QJsonObject{{QStringLiteral("partNumber"), 1}, {QStringLiteral("uploaded"), true}},
              QJsonObject{{QStringLiteral("partNumber"), 2}, {QStringLiteral("uploaded"), false}},
              QJsonObject{{QStringLiteral("partNumber"), 3}, {QStringLiteral("uploaded"), false}},
          }}});
    }
    if (req.path == QLatin1String("/exchange/multipartUploadlargefile")) {
      const QByteArray b = req.body;
      const int pPos = b.indexOf("name=\"partNumber\"\r\n\r\n");
      const int pEnd = b.indexOf("\r\n", pPos + 21);
      const int partNo = b.mid(pPos + 21, pEnd - (pPos + 21)).trimmed().toInt();
      const int dPos = b.indexOf("\r\n\r\n", b.indexOf("name=\"partData\""));
      const int dEnd = b.lastIndexOf("\r\n--");
      receivedParts.insert(partNo, b.mid(dPos + 4, dEnd - (dPos + 4)));
      return jsonOk(QJsonValue(true));
    }
    if (req.path == QLatin1String("/exchange/mergeChunkedfiles")) {
      merged = true;
      return jsonOk(QJsonValue(true));
    }
    return {404, "text/plain", "not found"};
  });
  QVERIFY(server.start());
  portRef = server.port();

  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  const QString path = tmp.filePath(QStringLiteral("vol.sgy"));
  QFile f(path);
  QVERIFY(f.open(QIODevice::WriteOnly));
  QCOMPARE(f.write(expected), qint64(expected.size()));
  f.close();

  VdbGateway gw;
  gw.applySettings(makeSettings(server.port()));
  VdbMultipartState state;
  QVERIFY(!gw.multipartState(QStringLiteral("vol.sgy"), expected.size(), chunk, QStringLiteral("mp-resume"), &state).has());
  QCOMPARE(state.fileId, QStringLiteral("mp-resume"));
  // 断点续传：跳过已上传的第 1 片，流式上传第 2、3 片
  receivedParts.insert(1, expected.mid(0, chunk));
  for (const auto &p : state.parts) {
    if (p.uploaded) continue;
    const qint64 off = qint64(p.partNumber - 1) * chunk;
    const qint64 len = qMin(qint64(chunk), qint64(expected.size()) - off);
    QVERIFY(!gw.uploadPart(state.fileId, p.partNumber, path, off, len).has());
  }
  QVERIFY(!gw.mergeChunks(state.fileId).has());
  QVERIFY(merged);
  QCOMPARE(receivedParts.size(), 3);
  const QByteArray assembled = receivedParts.value(1) + receivedParts.value(2) + receivedParts.value(3);
  QCOMPARE(assembled, expected);
}

QTEST_MAIN(TestVdbWireQueryV28)
#include "tst_vdbwirequery_v28.moc"
