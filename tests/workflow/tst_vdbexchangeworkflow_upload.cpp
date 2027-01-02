// 层：测试壳
// PR-D Task 2：上传编排。假平台是测试自己派生的子类：不连模拟器，作业在调用线程同步跑。
#include "../vdbexchangeworkflow_testfixture.h"
#include "../support/paleo_qtest_batch.h"

#include "../src/metadata/paleoprojectfile.h"
#include "../src/services/welllogset.h"

#include <QDebug>
#include <QDir>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>

namespace {
constexpr qint64 kOrdinaryLimit = 4'000'000'000LL;
using UploadItemInput = VdbExchangeWorkflow::UploadItemInput;

// 派生的假平台。基类的下载那一套原样保留，这里加上传、提交、上传目录三个落点。
class UploadFake : public FakeWorkflow {
public:
  using FakeWorkflow::FakeWorkflow;
  int uploadCalls = 0, validateCalls = 0, submitCalls = 0, statusCalls = 0;
  QList<int> batchSizes;                       // 每次提交校验到的条数
  VdbError uploadError, validateError, submitError, uploadCatalogError;
  QString lastSubmittedSoftware;
  QVector<VdbUploadItem> submitted;            // 每一次提交的条目，按提交次序
  QList<QByteArray> uploadedBodies;            // 每一次上传的暂存文件内容，按上次序
  // 第 n 次上传：返回的错就是这次上传的结果（默认成功）。
  std::function<VdbError(int n, const QString &path)> onUpload;
  std::function<void()> onSubmit;              // 每次提交成功之后
  // 第 n 次查询转换状态：返回的错就是这次查询的结果（默认交给基类）。
  std::function<VdbError(int n)> onStatus;
  QSet<QString> oversizedWells;                // 这些井的出站文件写成 4,000,000,000 字节
  std::optional<VdbExchangeWorkflow::OutboundSource> anySource; // 非空：出站内容一律用它
  QString fakeWireWkt;                         // 非空：resolveWireCrs 对 EPSG:32650 返回该 WKT1
protected:
  QString resolveWireCrs(VdbGateway &gw, const QString &crs, QHash<QString, QString> *cache) override {
    if (!fakeWireWkt.isEmpty() && crs == QLatin1String("EPSG:32650")) return fakeWireWkt;
    return FakeWorkflow::resolveWireCrs(gw, crs, cache);
  }
  VdbError uploadFile(VdbGateway &, const QString &path, const QString &, QString *fileId) override {
    ++uploadCalls;
    const VdbError error = onUpload ? onUpload(uploadCalls, path) : VdbError{};
    if (error.has()) return error;
    *fileId = QStringLiteral("file:") + QString::number(uploadCalls);
    QFile file(path);
    uploadedBodies.append(file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray());
    return {};
  }
  // 引擎在提交前查条目的形状（vendor/Data_service vdb/exchange.cpp 的 prepareSubmission）：资源号非空
  // 且不重复、对象、对象类型、资源名、数据集编号、文件号都要有，缺一项整批拒。假平台照查——真实壳上的
  // 验收查出来过“首次上传的条目没带资源名”，只有引擎才拒，离线测试原先看不见。
  static bool shaped(const QVector<VdbUploadItem> &items) {
    QSet<QString> ids;
    for (const VdbUploadItem &item : items) {
      if (item.resourceId.isEmpty() || ids.contains(item.resourceId) || item.bo.isEmpty() || item.bot.isEmpty() ||
          item.resourceName.isEmpty() || item.typeId.isEmpty() || item.fileIds.isEmpty())
        return false;
      ids.insert(item.resourceId);
    }
    return !items.isEmpty();
  }
  VdbError validateSubmission(VdbGateway &, const QVector<VdbUploadItem> &items, const QStringList &,
                              const QString &relatedSoftwareId) override {
    ++validateCalls;
    lastSubmittedSoftware = relatedSoftwareId;
    if (!shaped(items)) return {VdbErrorKind::InvalidInput, QStringLiteral("Invalid or duplicate submission resource")};
    return validateError.has() ? validateError : VdbError{};
  }
  VdbError submitUpload(VdbGateway &, const QVector<VdbUploadItem> &items, const QStringList &,
                        const QString &relatedSoftwareId, QStringList *logIds) override {
    ++submitCalls;
    lastSubmittedSoftware = relatedSoftwareId;
    batchSizes.append(items.size());
    submitted += items;
    if (submitError.has()) return submitError;
    for (const VdbUploadItem &item : items) *logIds << QStringLiteral("log:") + item.resourceId;
    std::reverse(logIds->begin(), logIds->end()); // 平台不按条目顺序返回日志号
    if (onSubmit) onSubmit();
    return {};
  }
  VdbError statuses(VdbGateway &gw, const QStringList &logs, QVector<VdbExchangeStatus> *out) override {
    ++statusCalls;
    if (onStatus) {
      const VdbError error = onStatus(statusCalls);
      if (error.has()) return error;
    }
    return FakeWorkflow::statuses(gw, logs, out);
  }
  // 上传方向的目录：五个数据集。分层有两个对象类型（井筒在前、井在后），提交时要选井。
  VdbError catalogDatasets(VdbGateway &gw, bool upload, const QString &packageId,
                           QVector<VdbDataset> *out) override {
    if (!upload) return FakeWorkflow::catalogDatasets(gw, upload, packageId, out);
    if (uploadCatalogError.has()) return uploadCatalogError;
    out->clear();
    for (const char *code : {"VDB_1", "VDB_4", "VDB_16", "VDB_5", "VDB_313"}) {
      VdbDataset dataset;
      dataset.typeCode = QLatin1String(code);
      dataset.typeId = QStringLiteral("upload-") + QLatin1String(code);
      dataset.bot = QStringLiteral("well");
      out->append(dataset);
    }
    VdbDataset layers;
    layers.typeCode = QStringLiteral("VDB_3");
    layers.typeId = QStringLiteral("upload-VDB_3");
    layers.bot = QStringLiteral("wellbore");
    out->append(layers);
    layers.bot = QStringLiteral("well");
    out->append(layers);
    return {};
  }
  std::optional<VdbExchangeWorkflow::OutboundSource> outboundSource(const UploadItemInput &item,
                                                                    QString *reason) const override {
    if (!anySource) return VdbExchangeWorkflow::outboundSource(item, reason);
    return anySource;
  }
  paleo::VoidResult writeOutbound(const VdbExchangeWorkflow::OutboundSource &source, const QString &path) const override {
    if (oversizedWells.contains(source.well)) {
      QFile file(path);
      if (!file.open(QIODevice::WriteOnly) || !file.resize(kOrdinaryLimit))
        return paleo::VoidResult::error(QStringLiteral("vdb_io_failed"), file.errorString(),
                                        {{QStringLiteral("operation"), QStringLiteral("writeOutbound")},
                                         {QStringLiteral("path"), path}});
      return paleo::VoidResult::ok(paleo::Unit{});
    }
    return VdbExchangeWorkflow::writeOutbound(source, path);
  }
};

bool decodeGatewayForTest(const QString &typeCode, const QString &path, QVector<VdbWireRecord> *records,
                          QString *error) {
  if (error) error->clear();
  const paleo::VoidResult result = VdbGateway::decode(typeCode, path, records);
  if (!result && error) *error = result.message();
  return result.hasValue();
}

QVector<VdbExchangeWorkflow::Uploadable> listUploadableForTest(VdbExchangeWorkflow &workflow, QString *error) {
  if (error) error->clear();
  const auto result = workflow.listUploadable();
  if (!result && error) *error = result.message();
  return result.valueOr(QVector<VdbExchangeWorkflow::Uploadable>());
}

QString previewUploadForTest(VdbExchangeWorkflow &workflow, const UploadItemInput &item, QString *error) {
  if (error) error->clear();
  const auto result = workflow.previewUpload(item);
  if (!result && error) *error = result.message();
  return result.valueOr(QString());
}

struct UploadHarness : BasicHarness<UploadFake> {};

void importA1(UploadHarness &h);

// 导入井会走一遍下载的轮询：计数器从上传用例自己的那一段数起。
void resetCounters(UploadHarness &h) {
  h.workflow.uploadCalls = h.workflow.validateCalls = h.workflow.submitCalls = h.workflow.statusCalls = 0;
  h.workflow.batchSizes.clear();
  h.workflow.submitted.clear();
  h.workflow.uploadedBodies.clear();
}

QVector<VdbTransferRecord> uploadRecords(const UploadHarness &h) { // 只有上传方向的（导入井留下的是下载记录）
  QVector<VdbTransferRecord> out;
  for (const VdbTransferRecord &record : h.store.records())
    if (record.direction == VdbDirection::Upload) out.append(record);
  return out;
}
// 下载并导入一口井：五类数据齐全（夹具的 wire()），测井是一份 LAS。
void importWell(UploadHarness &h, const QString &name, const QStringList &ids) {
  VdbDownloadRequest request;
  const QStringList codes = {"VDB_1", "VDB_3", "VDB_4", "VDB_16", "VDB_5"};
  for (int index = 0; index < codes.size(); ++index) {
    request.resources.append(resource(ids.at(index), codes.at(index)));
    h.workflow.records.insert(ids.at(index), wire(codes.at(index), name));
  }
  h.workflow.logResources.insert(ids.last());
  if (name != QLatin1String("A1")) // 夹具默认的 LAS 头里写的是 A1
    h.workflow.logBytes = QByteArray("~Version Information\nVERS. 2.0:\nWRAP. NO:\n~Well\nWELL. ") + name.toUtf8() +
                           " : WELL\n~Curve\nDEPT.M :\nGR.API :\n~A DEPT GR\n100.0 50.0\n101.0 51.0\n";
  QCOMPARE(run(h.workflow, request).size(), 5);
  resetCounters(h);
}

void importA1(UploadHarness &h) {
  importWell(h, QStringLiteral("A1"), {"r1", "r3", "r4", "r16", "r5"});
  QCOMPARE(h.facade.wells().size(), 1);
}

// 两口井：A1（资源 r1…r5）和 B2（资源 b1…b5）。多数用例只用 A1（见 importA1）。
void importTwoWells(UploadHarness &h) {
  importA1(h);
  importWell(h, QStringLiteral("B2"), {"b1", "b3", "b4", "b16", "b5"});
  QCOMPARE(h.facade.wells().size(), 2);
}

QString wellIdOf(const UploadHarness &h, const QString &name) {
  for (const ProjectWell &well : h.facade.wells())
    if (well.name == name) return well.id;
  return {};
}

// 给一口井经纬度（导入时算好存下的那一种）并把坐标状态记成 ok；coordinateSystem 写进井的元数据。
void positionWell(UploadHarness &h, const QString &name, double lon, double lat) {
  DataCatalog *catalog = h.project.service.catalog();
  CatalogEntity entity = catalog->entityById(wellIdOf(h, name));
  entity.coordinateStatus = QStringLiteral("ok");
  entity.extra.insert(QStringLiteral("projectLon"), lon);
  entity.extra.insert(QStringLiteral("projectLat"), lat);
  QVERIFY(catalog->updateEntity(entity));
}

// A1 的五类数据。分层的层底由用户补填成 150（夹具里只有一层，预填不出层底）。
QVector<UploadItemInput> fiveItems(const UploadHarness &h) {
  QVector<UploadItemInput> items;
  for (const char *dataset : {"VDB_1", "VDB_3", "VDB_4", "VDB_16", "VDB_5"}) {
    UploadItemInput item;
    item.wellId = wellIdOf(h, QStringLiteral("A1"));
    item.wellName = QStringLiteral("A1");
    item.dataset = QLatin1String(dataset);
    items.append(item);
  }
  items[1].hasBottomMd = true;
  items[1].bottomMd = 150;
  return items;
}

QVector<UploadItemInput> itemsOf(const UploadHarness &h, std::initializer_list<const char *> datasets) {
  QVector<UploadItemInput> items;
  for (const char *dataset : datasets) {
    UploadItemInput item;
    item.wellId = wellIdOf(h, QStringLiteral("A1"));
    item.wellName = QStringLiteral("A1");
    item.dataset = QLatin1String(dataset);
    items.append(item);
  }
  return items;
}

// 提交并等到结束。假平台在调用线程同步跑，续段排队回工程线程，wait 期间落地。
QVector<VdbUploadResult> runUpload(UploadFake &workflow, const QVector<UploadItemInput> &items) {
  QSignalSpy finished(&workflow, &VdbExchangeWorkflow::uploadFinished);
  const qint64 id = workflow.upload(items, {}, {}, true);
  // 发起就失败的那条路在 upload() 里同步回报；wait 只等它调用之后才发的信号，所以先看手里有没有。
  if (finished.isEmpty() && !finished.wait(30000)) return {};
  if (finished.first().at(0).toLongLong() != id) { // 回报里的作业号必须是发起时拿到的那个
    qWarning() << "uploadFinished carried job" << finished.first().at(0).toLongLong() << "instead of" << id;
    return {};
  }
  return qvariant_cast<QVector<VdbUploadResult>>(finished.first().at(1));
}

QVector<VdbUploadResult> runRetry(UploadFake &workflow, const QStringList &transferIds) {
  QSignalSpy finished(&workflow, &VdbExchangeWorkflow::uploadFinished);
  const qint64 id = workflow.retryUpload(transferIds);
  if (finished.isEmpty() && !finished.wait(30000)) return {};
  if (finished.first().at(0).toLongLong() != id) { // 回报里的作业号必须是发起时拿到的那个
    qWarning() << "uploadFinished carried job" << finished.first().at(0).toLongLong() << "instead of" << id;
    return {};
  }
  return qvariant_cast<QVector<VdbUploadResult>>(finished.first().at(1));
}

QString stagedPath(const UploadHarness &h, const VdbTransferRecord &record) {
  return QDir(h.project.directory.path()).absoluteFilePath(record.stagingPath);
}

QVector<VdbWireRecord> decoded(const QByteArray &bytes, const char *typeCode) {
  QTemporaryDir dir;
  QFile file(dir.filePath(QStringLiteral("out.json")));
  QVector<VdbWireRecord> records;
  if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size()) return records;
  file.close();
  QString error;
  if (!decodeGatewayForTest(QLatin1String(typeCode), file.fileName(), &records, &error)) records.clear();
  return records;
}

double numberOf(const VdbWireRecord &record, const char *field) {
  const VdbWireValue *value = record.value(QLatin1String(field));
  return value ? value->number : qQNaN();
}

QString textOf(const VdbWireRecord &record, const char *field) {
  const VdbWireValue *value = record.value(QLatin1String(field));
  return value ? value->text : QString();
}

// 分片上传的最小 HTTP 桩：只认上传用到的三个端点（外加取票）。
class MultipartStubServer : public QObject {
public:
  using Handler = std::function<QByteArray(const QByteArray &path, const QByteArray &body)>;
  explicit MultipartStubServer(Handler handler) : m_handler(std::move(handler)) {
    connect(&m_server, &QTcpServer::newConnection, this, [this] {
      while (QTcpSocket *sock = m_server.nextPendingConnection()) {
        auto buf = std::make_shared<QByteArray>();
        connect(sock, &QTcpSocket::readyRead, sock, [this, sock, buf] {
          *buf += sock->readAll();
          const int headEnd = buf->indexOf("\r\n\r\n");
          if (headEnd < 0) return;
          const QList<QByteArray> lines = buf->left(headEnd).split('\n');
          int length = 0;
          for (const QByteArray &line : lines) {
            const int colon = line.indexOf(':');
            if (colon > 0 && line.left(colon).trimmed().toLower() == "content-length")
              length = line.mid(colon + 1).trimmed().toInt();
          }
          if (buf->size() < headEnd + 4 + length) return;
          const QList<QByteArray> start = lines.first().trimmed().split(' ');
          if (start.size() < 2) return;
          const QByteArray body = buf->mid(headEnd + 4, length);
          buf->clear();
          const QByteArray payload = m_handler(start.at(1), body);
          QByteArray out("HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: ");
          out += QByteArray::number(payload.size()) + "\r\nConnection: close\r\n\r\n" + payload;
          sock->write(out);
          sock->disconnectFromHost();
        });
        connect(sock, &QTcpSocket::disconnected, sock, &QObject::deleteLater);
      }
    });
  }
  bool start() { return m_server.listen(QHostAddress::LocalHost, 0); }
  quint16 port() const { return m_server.serverPort(); }
private:
  QTcpServer m_server;
  Handler m_handler;
};

QByteArray v28Envelope(const QJsonValue &data) {
  return QJsonDocument(QJsonObject{{QStringLiteral("code"), 0}, {QStringLiteral("msg"), QString()},
                                   {QStringLiteral("data"), data}})
      .toJson(QJsonDocument::Compact);
}
} // namespace
Q_DECLARE_METATYPE(VdbUploadResult)

class TestVdbExchangeWorkflowUpload : public QObject {
  Q_OBJECT
private slots:
  void initTestCase() { qRegisterMetaType<QVector<VdbUploadResult>>(); }
  void prepareListsUploadableWells();
  void requiredFieldsArePrefilledAndEditable();
  void submitRequiresConfirmation();
  void uploadRunsInBatchesOf128();
  void retryReusesFileIdAndResourceId();
  void lostReplyBecomesNeedsReview();
  void oversizedFileIsRefused();
  void cancelKeepsUploadedFiles();
  void cancelAfterSubmitKeepsSubmittedRecords();
  void successfulUploadClearsStaging();
  void projectCloseCancelsUpload();
  void uploadedFilesCarryTheWellData();
  void longitudeFallsBackToTheProjectGeoreference();
  void platformConversionFailureIsRecorded();
  void setupFailuresReachEveryItem();
  void doubleClickStartsOneUpload();
  void aWellInDegreesUploadsOnlyLongitudeLatitude();
  void preparationNamesTheUnfilledLayersAndLogFileSizes();
  void previewShowsTheFileThatWouldBeUploaded();
  void aWellThatNeverDeclaredACrsUploadsInTheProjectCrs();
  void videoParityPrepareAllPreviewUploadsAndMetadata();
  void concurrentUploadRunsWorkersInParallel();
  void oversizedFileUsesChunkedMultipartUploadAndResumes();
  void extendedCatalogAssetsListPrepareAndBlockNoUpload();
  void outboundAssetConversionsAndSuffixes();
  void failedConversionLeavesNoStagingAndRetryRegenerates();
  void multipartFailurePersistsSessionAndResumes();
};
// 清单：一口井五类数据各一行；能传的没有原因，不能传的写明缺什么。B2 没有经纬度，井头、分层传不了；
// 井斜、时深、测井不要经纬度。
void TestVdbExchangeWorkflowUpload::prepareListsUploadableWells() {
  UploadHarness h;
  importTwoWells(h);
  positionWell(h, QStringLiteral("A1"), 120.5, 30.25);
  h.workflow.setProject(&h.facade, h.project.service.catalog(), true, QStringLiteral("EPSG:32650"));
  QString error;
  const auto list = listUploadableForTest(h.workflow, &error);
  QVERIFY(error.isEmpty());
  QCOMPARE(list.size(), 10);
  const auto rowOf = [&list](const QString &well, const char *dataset) -> VdbExchangeWorkflow::Uploadable {
    for (const auto &row : list)
      if (row.wellName == well && row.dataset == QLatin1String(dataset)) return row;
    return {};
  };
  QCOMPARE(rowOf(QStringLiteral("A1"), "VDB_1").displayName, QString("A1 井头"));
  for (const char *dataset : {"VDB_1", "VDB_3", "VDB_4", "VDB_16", "VDB_5"}) {
    const auto row = rowOf(QStringLiteral("A1"), dataset);
    QVERIFY2(row.available, qPrintable(row.dataset + QStringLiteral(": ") + row.reason));
    QVERIFY(row.reason.isEmpty());
    QCOMPARE(row.wellboreName, QString("A1")); // Paleo 的分层没有井筒名：预填井名
    QVERIFY(!row.wellId.isEmpty());
  }
  QVERIFY(!rowOf(QStringLiteral("B2"), "VDB_1").available);
  QVERIFY(rowOf(QStringLiteral("B2"), "VDB_1").reason.contains(QStringLiteral("缺经纬度")));
  QVERIFY(!rowOf(QStringLiteral("B2"), "VDB_3").available);
  QVERIFY(rowOf(QStringLiteral("B2"), "VDB_3").reason.contains(QStringLiteral("缺经纬度")));
  QVERIFY(rowOf(QStringLiteral("B2"), "VDB_4").available);
  QVERIFY(rowOf(QStringLiteral("B2"), "VDB_16").available);
  QVERIFY(rowOf(QStringLiteral("B2"), "VDB_5").available);

  // 分层只有一层 S1，预填不出层底：它进清单，必填项里点名要用户补。
  const auto layers = h.workflow.prepareUpload({rowOf(QStringLiteral("A1"), "VDB_3")});
  QCOMPARE(layers.items.size(), 1);
  QCOMPARE(layers.blockers, QStringList({QStringLiteral("井 A1 分层：缺层底 MD（S1）")}));
  QCOMPARE(layers.items.first().wellboreName, QString("A1"));
  QCOMPARE(layers.items.first().strataLevel, QString("组"));
  QVERIFY(!layers.items.first().hasBottomMd);
  // 不能传的进不了清单：原因单列在 refused 里（上传页照实写出来），不混进必填项——它不挡其余条目提交。
  const auto refused = h.workflow.prepareUpload({rowOf(QStringLiteral("B2"), "VDB_1")});
  QVERIFY(refused.items.isEmpty());
  QVERIFY(refused.blockers.isEmpty());
  QCOMPARE(refused.refused.size(), 1);
  QVERIFY(refused.refused.first().startsWith(QStringLiteral("井 B2：缺经纬度")));
  // 两种都有：缺层底的进清单并挡提交，传不了的单列。
  const auto both = h.workflow.prepareUpload({rowOf(QStringLiteral("A1"), "VDB_3"),
                                               rowOf(QStringLiteral("B2"), "VDB_1")});
  QCOMPARE(both.items.size(), 1);
  QCOMPARE(both.blockers, QStringList({QStringLiteral("井 A1 分层：缺层底 MD（S1）")}));
  QCOMPARE(both.refused.size(), 1);
}

// 必填的井筒名、地层级别、层底 MD 都是预填值，用户改了就按改的写。
void TestVdbExchangeWorkflowUpload::requiredFieldsArePrefilledAndEditable() {
  UploadHarness h;
  importA1(h);
  positionWell(h, QStringLiteral("A1"), 120.5, 30.25);
  h.workflow.setProject(&h.facade, h.project.service.catalog(), true, QStringLiteral("EPSG:32650"));
  VdbExchangeWorkflow::Uploadable entry;
  for (const auto &row : listUploadableForTest(h.workflow, nullptr))
    if (row.wellName == QStringLiteral("A1") && row.dataset == QLatin1String("VDB_3")) entry = row;
  auto item = h.workflow.prepareUpload({entry}).items.first();
  QCOMPARE(item.wellboreName, QString("A1"));
  QCOMPARE(item.strataLevel, QString("组"));
  item.wellboreName = QStringLiteral("WB-9");
  item.strataLevel = QStringLiteral("段");
  item.hasBottomMd = true;
  item.bottomMd = 150;
  const auto results = runUpload(h.workflow, {item});
  QCOMPARE(results.size(), 1);
  QCOMPARE(results.first().outcome, VdbUploadOutcome::Succeeded);
  const auto records = decoded(h.workflow.uploadedBodies.first(), "VDB_3");
  QCOMPARE(records.size(), 1);
  const VdbWireRecord &record = records.first();
  QCOMPARE(textOf(record, "Well_Name"), QString("A1"));
  QCOMPARE(textOf(record, "Wellbore_Name"), QString("WB-9"));
  QCOMPARE(textOf(record, "Strata_Name"), QString("S1"));
  QCOMPARE(textOf(record, "STRATA_LEVEL"), QString("段"));
  QCOMPARE(numberOf(record, "MD"), 100.0);
  QCOMPARE(numberOf(record, "Bottom_MD"), 150.0);
  QCOMPARE(numberOf(record, "Longitude"), 120.5);
  // 提交项：对象是井（这个数据集授权了井筒和井两种，取井），编号取上传目录的。
  QCOMPARE(h.workflow.submitted.size(), 1);
  QCOMPARE(h.workflow.submitted.first().bot, QString("well"));
  QCOMPARE(h.workflow.submitted.first().typeId, QString("upload-VDB_3"));
  QCOMPARE(h.workflow.submitted.first().bo, QString("A1"));
}

// 提交前必须经过确认：没有确认就什么都不做，只回一条空结果。
void TestVdbExchangeWorkflowUpload::submitRequiresConfirmation() {
  UploadHarness h;
  importA1(h);
  QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::uploadFinished);
  QCOMPARE(h.workflow.upload(itemsOf(h, {"VDB_4"}), {}, {}, false), qint64(0));
  QVERIFY(finished.wait(3000));
  QCOMPARE(finished.first().at(0).toLongLong(), qint64(0));
  QVERIFY(qvariant_cast<QVector<VdbUploadResult>>(finished.first().at(1)).isEmpty());
  QCOMPARE(h.workflow.uploadCalls, 0);
  for (const VdbTransferRecord &record : h.store.records())
    QCOMPARE(record.direction, VdbDirection::Download); // 只有导入井时留下的下载记录
  QVERIFY(!h.workflow.uploadBusy());
}

// 平台一次提交最多 128 条：三百条分三批（128、128、44），每批各自校验、提交。
void TestVdbExchangeWorkflowUpload::uploadRunsInBatchesOf128() {
  UploadHarness h;
  importA1(h);
  // 出站内容不读工程：三百条都用同一份（一站井斜），这里看的只是分批与对号。
  VdbExchangeWorkflow::OutboundSource source;
  source.typeCode = QStringLiteral("VDB_4");
  source.well = QStringLiteral("A1");
  source.wellbore = QStringLiteral("A1");
  VdbExchangeWorkflow::OutboundStation station;
  station.md = 0;
  station.incl = 5;
  station.azim = 20;
  source.stations.append(station);
  h.workflow.anySource = source;
  QVector<UploadItemInput> items;
  for (int n = 0; n < 300; ++n) items.append(itemsOf(h, {"VDB_4"}).first());
  const auto results = runUpload(h.workflow, items);
  QCOMPARE(results.size(), 300);
  QCOMPARE(h.workflow.batchSizes, QList<int>({128, 128, 44}));
  QCOMPARE(h.workflow.validateCalls, 3);
  QCOMPARE(h.workflow.submitCalls, 3);
  QCOMPARE(h.workflow.uploadCalls, 300);
  QSet<QString> resources;
  for (const auto &row : results) {
    QCOMPARE(row.outcome, VdbUploadOutcome::Succeeded);
    resources.insert(row.resourceId);
  }
  QCOMPARE(resources.size(), 300); // 资源号各不相同
  QCOMPARE(uploadRecords(h).size(), 300);
}

// 校验没过、平台没受理：文件已经在平台上，记录里留着文件号。重试不重传，资源号、文件号都不变。
void TestVdbExchangeWorkflowUpload::retryReusesFileIdAndResourceId() {
  UploadHarness h;
  importA1(h);
  h.workflow.validateError = {VdbErrorKind::InvalidInput, QStringLiteral("bad metadata")};
  const auto failed = runUpload(h.workflow, itemsOf(h, {"VDB_4"}));
  QCOMPARE(failed.size(), 1);
  QCOMPARE(failed.first().outcome, VdbUploadOutcome::Failed);
  QCOMPARE(h.workflow.uploadCalls, 1);
  QCOMPARE(h.workflow.submitCalls, 0);
  const VdbTransferRecord record = *h.store.find(failed.first().transferId);
  QCOMPARE(record.stage, VdbTransferStage::Failed);
  QCOMPARE(record.errorType, QString("InvalidInput"));
  QCOMPARE(record.errorText, QString("bad metadata"));
  QVERIFY(!record.fileId.isEmpty());
  QVERIFY(!record.resourceId.isEmpty());
  QVERIFY(!record.stagingPath.isEmpty());
  QVERIFY(QFileInfo::exists(stagedPath(h, record))); // 没传完的，暂存文件留着
  QVERIFY(!h.workflow.uploadBusy());

  h.workflow.validateError = {};
  const auto retried = runRetry(h.workflow, {record.id});
  QCOMPARE(retried.size(), 1);
  QCOMPARE(retried.first().outcome, VdbUploadOutcome::Succeeded);
  QCOMPARE(h.workflow.uploadCalls, 1);
  QCOMPARE(h.workflow.submitCalls, 1);
  QCOMPARE(h.workflow.submitted.size(), 1); // 第一次在校验就被拦下，没到提交
  QCOMPARE(h.workflow.submitted.last().resourceId, record.resourceId);
  QCOMPARE(h.workflow.submitted.last().fileIds, QStringList({record.fileId}));
}

// 提交的应答丢了：平台可能已经收到，也可能没有。不自动重发，记为“结果待核对”，等用户在平台侧核对。
void TestVdbExchangeWorkflowUpload::lostReplyBecomesNeedsReview() {
  UploadHarness h;
  importA1(h);
  h.workflow.submitError = {VdbErrorKind::SubmissionUnknown, QStringLiteral("reply lost")};
  const auto results = runUpload(h.workflow, itemsOf(h, {"VDB_4", "VDB_16"}));
  QCOMPARE(results.size(), 2);
  for (const auto &row : results) QCOMPARE(row.outcome, VdbUploadOutcome::NeedsReview);
  const VdbTransferRecord first = *h.store.find(results.at(0).transferId);
  const VdbTransferRecord second = *h.store.find(results.at(1).transferId);
  QCOMPARE(first.stage, VdbTransferStage::NeedsReview);
  QCOMPARE(first.errorType, QString("SubmissionUnknown"));
  QCOMPARE(h.workflow.submitCalls, 1); // 不自动重发
  QCOMPARE(h.workflow.statusCalls, 0); // 手里没有日志号，没什么可查的
  QVERIFY(QFileInfo::exists(stagedPath(h, first)));
  QVERIFY(!h.workflow.uploadBusy());

  // 核对结果：平台其实收到了 → 标记上传成功，暂存文件清掉。
  QCOMPARE(h.workflow.resolveNeedsReview(first.id, true), qint64(0));
  const VdbTransferRecord received = *h.store.find(first.id);
  QCOMPARE(received.stage, VdbTransferStage::UploadSucceeded);
  QVERIFY(received.errorType.isEmpty());
  QVERIFY(received.stagingPath.isEmpty());
  QVERIFY(!QFileInfo::exists(stagedPath(h, first)));

  // 核对结果：平台没收到 → 沿用资源号和文件号重新提交一次。
  QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::uploadFinished);
  h.workflow.submitError = {};
  const qint64 job = h.workflow.resolveNeedsReview(second.id, false);
  QVERIFY(job != 0);
  QVERIFY(finished.wait(30000));
  QCOMPARE(finished.first().at(0).toLongLong(), job);
  const auto rows = qvariant_cast<QVector<VdbUploadResult>>(finished.first().at(1));
  QCOMPARE(rows.size(), 1);
  QCOMPARE(rows.first().outcome, VdbUploadOutcome::Succeeded);
  QCOMPARE(h.workflow.uploadCalls, 2); // 两份文件各传了一次，没有重传
  QCOMPARE(h.workflow.submitCalls, 2);
  QCOMPARE(h.workflow.submitted.last().resourceId, second.resourceId);
  QCOMPARE(h.workflow.submitted.last().fileIds, QStringList({second.fileId}));
  // 不再是待核对的记录：两个操作都什么都不做。
  QCOMPARE(h.workflow.resolveNeedsReview(second.id, true), qint64(0));
  QCOMPARE(h.workflow.submitCalls, 2);
}

// 达到 4,000,000,000 字节自动切入 V2.8 §4.14 分片续传：不再在本地以 Limit 硬拒，
// 无分片服务端（未配置假网关）时如实报告网关/配置错误，不退回普通上传。
void TestVdbExchangeWorkflowUpload::oversizedFileIsRefused() {
  UploadHarness h;
  importA1(h);
  h.workflow.oversizedWells.insert(QStringLiteral("A1"));
  const auto results = runUpload(h.workflow, itemsOf(h, {"VDB_4"}));
  QCOMPARE(results.size(), 1);
  QCOMPARE(results.first().outcome, VdbUploadOutcome::Failed);
  QCOMPARE(h.workflow.uploadCalls, 0); // 不走普通单请求上传
  const VdbTransferRecord record = *h.store.find(results.first().transferId);
  QCOMPARE(record.stage, VdbTransferStage::Failed);
  QVERIFY(record.errorType != QLatin1String("Limit"));
  QVERIFY(record.fileId.isEmpty());
  QVERIFY(!h.workflow.uploadBusy());
}

// 第二份文件传到一半取消：传完的那份文件号留在记录里，没传完的那份没有。重试只补没传完的，
// 然后两份一起提交。
void TestVdbExchangeWorkflowUpload::cancelKeepsUploadedFiles() {
  UploadHarness h;
  importA1(h);
  h.workflow.onUpload = [&h](int n, const QString &) {
    VdbError error;
    if (n == 2) {
      h.workflow.activeTask->requestCancel();
      error = {VdbErrorKind::Cancelled, QStringLiteral("interrupted")};
    }
    return error;
  };
  const auto results = runUpload(h.workflow, itemsOf(h, {"VDB_4", "VDB_16"}));
  h.workflow.onUpload = {};
  QCOMPARE(results.size(), 2);
  for (const auto &row : results) QCOMPARE(row.outcome, VdbUploadOutcome::Cancelled);
  QCOMPARE(h.workflow.submitCalls, 0); // 取消在提交之前：没有提交
  const VdbTransferRecord uploaded = *h.store.find(results.at(0).transferId);
  const VdbTransferRecord interrupted = *h.store.find(results.at(1).transferId);
  QCOMPARE(uploaded.stage, VdbTransferStage::Cancelled);
  QVERIFY(!uploaded.fileId.isEmpty());
  QCOMPARE(interrupted.stage, VdbTransferStage::Cancelled);
  QVERIFY(interrupted.fileId.isEmpty());
  QVERIFY(!h.workflow.uploadBusy());

  const auto retried = runRetry(h.workflow, {uploaded.id, interrupted.id});
  QCOMPARE(retried.size(), 2);
  for (const auto &row : retried) QCOMPARE(row.outcome, VdbUploadOutcome::Succeeded);
  QCOMPARE(h.workflow.uploadCalls, 3);
  QCOMPARE(h.workflow.submitCalls, 1);
  QCOMPARE(h.workflow.submitted.size(), 2);
  QCOMPARE(h.workflow.submitted.first().fileIds.first(), uploaded.fileId);
  QCOMPARE(h.workflow.submitted.last().fileIds.first(), QString("file:3")); // 只有第二份重新上传
}

// 提交成功之后、查询转换结果时取消：平台已经受理，不能报成没传。记录停在提交中，手里是整批的
// 日志号（平台不按条目顺序返回，对不上号）。重试只是重新查询，状态行带回资源号之后各归各。
void TestVdbExchangeWorkflowUpload::cancelAfterSubmitKeepsSubmittedRecords() {
  UploadHarness h;
  importA1(h);
  QStringList resourceIds;
  QStringList batchIds;
  h.workflow.onSubmit = [&h, &resourceIds] {
    const auto &batch = h.workflow.submitted;
    resourceIds = {batch.at(batch.size() - 2).resourceId, batch.at(batch.size() - 1).resourceId};
  };
  h.workflow.onStatus = [&](int) {
    for (const auto &row : h.store.records()) batchIds << row.submitLogIds;
    h.workflow.activeTask->requestCancel();
    return VdbError{VdbErrorKind::Cancelled, QStringLiteral("stopped")};
  };
  const auto results = runUpload(h.workflow, itemsOf(h, {"VDB_4", "VDB_16"}));
  h.workflow.onStatus = {};
  QCOMPARE(results.size(), 2);
  for (const auto &row : results) QCOMPARE(row.outcome, VdbUploadOutcome::AwaitingResult);
  QCOMPARE(h.workflow.submitCalls, 1);
  // 两条记录记的是同一批日志号，次序是平台返回的次序（假平台故意反过来给）。
  const QStringList reversed = {QStringLiteral("log:") + resourceIds.at(1),
                                QStringLiteral("log:") + resourceIds.at(0)};
  QCOMPARE(batchIds, QStringList({reversed.at(0), reversed.at(1), reversed.at(0), reversed.at(1)}));
  for (const auto &row : results) {
    const VdbTransferRecord record = *h.store.find(row.transferId);
    QCOMPARE(record.stage, VdbTransferStage::Submitting);
    QVERIFY(record.conversionLogId.isEmpty());
    QCOMPARE(record.submitLogIds, reversed);
  }
  QVERIFY(!h.workflow.uploadBusy()); // 作业收了，记录等着用户点“继续”

  const auto retried = runRetry(h.workflow, {results.at(0).transferId, results.at(1).transferId});
  QCOMPARE(retried.size(), 2);
  for (const auto &row : retried) QCOMPARE(row.outcome, VdbUploadOutcome::Succeeded);
  QCOMPARE(h.workflow.uploadCalls, 2);
  QCOMPARE(h.workflow.submitCalls, 1);
  QCOMPARE(h.workflow.statusCalls, 2);
  for (const auto &row : retried) {
    const VdbTransferRecord record = *h.store.find(row.transferId);
    QCOMPARE(record.stage, VdbTransferStage::UploadSucceeded);
    QCOMPARE(record.conversionLogId, QStringLiteral("log:") + row.resourceId); // 对上了自己那一条
    QVERIFY(record.submitLogIds.isEmpty());
  }
}

// 上传成功之后出站暂存文件清除；上传途中它在，记录里有大小、摘要和文件号。
void TestVdbExchangeWorkflowUpload::successfulUploadClearsStaging() {
  UploadHarness h;
  importA1(h);
  positionWell(h, QStringLiteral("A1"), 120.5, 30.25);
  h.workflow.setProject(&h.facade, h.project.service.catalog(), true, QStringLiteral("EPSG:32650"));
  bool stagedPathsSeen = false;
  QStringList stagedPaths;
  h.workflow.onUpload = [&stagedPathsSeen, &stagedPaths](int, const QString &path) {
    stagedPathsSeen = stagedPathsSeen || QFileInfo::exists(path);
    stagedPaths.append(path);
    return VdbError{};
  };
  const auto results = runUpload(h.workflow, fiveItems(h));
  h.workflow.onUpload = {};
  QCOMPARE(results.size(), 5);
  for (const auto &row : results) {
    QVERIFY2(row.outcome == VdbUploadOutcome::Succeeded, qPrintable(row.message));
    QVERIFY(row.message.isEmpty());
    const VdbTransferRecord record = *h.store.find(row.transferId);
    QCOMPARE(record.stage, VdbTransferStage::UploadSucceeded);
    QCOMPARE(record.errorType, QString());
    QVERIFY(!record.fileId.isEmpty());
    QVERIFY(record.bytes > 0);
    QVERIFY(!record.sha256.isEmpty());
    QVERIFY(record.conversionLogId.startsWith(QStringLiteral("log:")));
    QCOMPARE(record.typeId, QStringLiteral("upload-") + record.typeCode);
    QCOMPARE(record.direction, VdbDirection::Upload);
    QCOMPARE(record.resourceId, row.resourceId);
  }
  QCOMPARE(stagedPaths.size(), 5);
  QVERIFY(stagedPathsSeen); // 上传的时候暂存文件在
  for (const QString &path : stagedPaths) QVERIFY2(!QFileInfo::exists(path), qPrintable(path));
  QVERIFY(!stagedPaths.first().isEmpty());
  QCOMPARE(h.tasks.tasks().size(), 2); // 导入井的任务 + 上传任务：一个作业一个任务
  QVERIFY(!h.workflow.uploadBusy());
}

// 传到一半关工程：传输停下，提交之前被打断的记为已取消，存储关掉，作业收干净。
void TestVdbExchangeWorkflowUpload::projectCloseCancelsUpload() {
  UploadHarness h;
  importA1(h);
  h.workflow.onUpload = [&h](int, const QString &) {
    VdbError error;
    h.workflow.projectAboutToClose();
    return error;
  };
  const auto results = runUpload(h.workflow, itemsOf(h, {"VDB_4", "VDB_16"}));
  h.workflow.onUpload = {};
  QCOMPARE(results.size(), 2);
  for (const auto &row : results) QCOMPARE(row.outcome, VdbUploadOutcome::Cancelled);
  QVERIFY(!h.store.isOpen());
  const auto records = uploadRecords(h);
  QCOMPARE(records.size(), 2);
  for (const auto &record : records) QCOMPARE(record.stage, VdbTransferStage::Cancelled);
  QCOMPARE(h.workflow.submitCalls, 0);
  QVERIFY(!h.workflow.uploadBusy());
}

// 出站文件里是工程里的那口井：五类数据的必填字段都对得上。测井原件是 LAS，原样上传。
void TestVdbExchangeWorkflowUpload::uploadedFilesCarryTheWellData() {
  UploadHarness h;
  importA1(h);
  positionWell(h, QStringLiteral("A1"), 120.5, 30.25);
  h.workflow.setProject(&h.facade, h.project.service.catalog(), true, QStringLiteral("EPSG:32650"));
  const auto results = runUpload(h.workflow, fiveItems(h));
  QCOMPARE(results.size(), 5);
  for (const auto &row : results) QVERIFY2(row.outcome == VdbUploadOutcome::Succeeded, qPrintable(row.message));
  QCOMPARE(h.workflow.uploadedBodies.size(), 5);

  // 井头：必填的井名、经度、纬度；井筒名 Paleo 没有，按井名补。井位在工程坐标系里（米）：投影坐标、
  // 坐标系、单位照写，经纬度一并带上。
  const auto head = decoded(h.workflow.uploadedBodies.at(0), "VDB_1");
  QCOMPARE(head.size(), 1);
  QCOMPARE(textOf(head.first(), "Well_Name"), QString("A1"));
  QCOMPARE(textOf(head.first(), "Wellbore_Name"), QString("A1"));
  QCOMPARE(numberOf(head.first(), "Longitude"), 120.5);
  QCOMPARE(numberOf(head.first(), "Latitude"), 30.25);
  QCOMPARE(numberOf(head.first(), "KB"), 30.0);
  QCOMPARE(numberOf(head.first(), "Drilled_MD"), 1200.0);
  QCOMPARE(numberOf(head.first(), "X"), 500000.0);
  QCOMPARE(textOf(head.first(), "Horizontal_coordinate_system"), QString("EPSG:32650"));
  QCOMPARE(textOf(head.first(), "Coord_Units"), QString("m"));

  // 分层：层名、层顶、层底（用户补填的 150）、级别（预填的“组”）。
  const auto layers = decoded(h.workflow.uploadedBodies.at(1), "VDB_3");
  QCOMPARE(layers.size(), 1);
  QCOMPARE(textOf(layers.first(), "Strata_Name"), QString("S1"));
  QCOMPARE(textOf(layers.first(), "STRATA_LEVEL"), QString("组"));
  QCOMPARE(textOf(layers.first(), "Wellbore_Name"), QString("A1"));
  QCOMPARE(numberOf(layers.first(), "MD"), 100.0);
  QCOMPARE(numberOf(layers.first(), "Bottom_MD"), 150.0);
  QCOMPARE(numberOf(layers.first(), "Longitude"), 120.5);

  // 井斜：测深、井斜角、方位角。
  const auto survey = decoded(h.workflow.uploadedBodies.at(2), "VDB_4");
  QCOMPARE(survey.size(), 1);
  QCOMPARE(textOf(survey.first(), "Wellbore_Name"), QString("A1"));
  QCOMPARE(numberOf(survey.first(), "MD"), 0.0);
  QCOMPARE(numberOf(survey.first(), "INCL"), 5.0);
  QCOMPARE(numberOf(survey.first(), "AZIM"), 20.0);

  // 时深：必填的双程时间、海拔垂深、测深。海拔垂深 Paleo 的时深面不直接给，由补心海拔减垂深
  // 折算：30 − 95 = −65（下载来的 90 是平台按另一种口径算的，不沿用）。
  const auto timeDepth = decoded(h.workflow.uploadedBodies.at(3), "VDB_16");
  QCOMPARE(timeDepth.size(), 1);
  QCOMPARE(numberOf(timeDepth.first(), "TWT"), 100.0);
  QCOMPARE(numberOf(timeDepth.first(), "TVDSS"), -65.0);
  QCOMPARE(numberOf(timeDepth.first(), "MD"), 100.0);

  QCOMPARE(h.workflow.uploadedBodies.at(4), las());
}

// 井位没有存下的经纬度时，由工程的大地参考从 X、Y 正算。编排留一份发起时的副本：调用方之后改了
// 手里那份，不影响在途的作业。
void TestVdbExchangeWorkflowUpload::longitudeFallsBackToTheProjectGeoreference() {
  UploadHarness h;
  importTwoWells(h);
  DataCatalog *catalog = h.project.service.catalog();
  CatalogEntity entity = catalog->entityById(wellIdOf(h, QStringLiteral("B2")));
  entity.extra.insert(QStringLiteral("wellCoordinatesCrs"), QStringLiteral("EPSG:32650"));
  QVERIFY(catalog->updateEntity(entity));
  const auto rowOf = [&h](const char *dataset) {
    for (const auto &row : listUploadableForTest(h.workflow, nullptr))
      if (row.wellName == QStringLiteral("B2") && row.dataset == QLatin1String(dataset)) return row;
    return VdbExchangeWorkflow::Uploadable{};
  };
  QVERIFY(!rowOf("VDB_1").available); // 没有大地参考：没有经纬度
  QVERIFY(rowOf("VDB_1").reason.contains(QStringLiteral("缺经纬度")));

  PaleoGeoreference georeference; // 与 tst_singlefactor_constraintcrs 同一组实测参数
  georeference.kind = QStringLiteral("similarity2d");
  georeference.targetCrs = QStringLiteral("EPSG:4326");
  georeference.anchorLonDeg = 108.05;
  georeference.anchorLatDeg = 36.10;
  georeference.metersPerDegLon = 90049.687955;
  georeference.metersPerDegLat = 110960.830261;
  georeference.a = 1.000896238;
  georeference.b = 0.030275703;
  georeference.tE = -6182.244744;
  georeference.tN = -9871.264523;
  QVERIFY(georeference.isComplete());
  ProjectWell well;
  for (const ProjectWell &candidate : h.facade.wells())
    if (candidate.name == QStringLiteral("B2")) well = candidate;
  double longitude = 0, latitude = 0;
  QVERIFY(applyGeoreference(georeference, well.surfaceX, well.surfaceY, &longitude, &latitude));
  h.workflow.setProject(&h.facade, catalog, true, QStringLiteral("EPSG:4326"), 0, &georeference);
  QVERIFY2(rowOf("VDB_1").available, qPrintable(rowOf("VDB_1").reason));
  UploadItemInput item;
  item.wellId = well.id;
  item.wellName = well.name;
  item.dataset = QStringLiteral("VDB_1");
  // 调用方手里那份改掉了：编排用的是副本。
  h.workflow.onUpload = [&georeference](int, const QString &) {
    georeference.a = 0;
    return VdbError{};
  };
  const auto results = runUpload(h.workflow, {item});
  QCOMPARE(results.size(), 1);
  QCOMPARE(results.first().outcome, VdbUploadOutcome::Succeeded);
  const auto head = decoded(h.workflow.uploadedBodies.first(), "VDB_1");
  QCOMPARE(head.size(), 1);
  QVERIFY(qAbs(numberOf(head.first(), "Longitude") - longitude) < 1e-6); // 线格式留 6 位小数
  QVERIFY(qAbs(numberOf(head.first(), "Latitude") - latitude) < 1e-6);
  // 井位没换算过：投影坐标按井自己声明的坐标系写。
  QCOMPARE(textOf(head.first(), "Horizontal_coordinate_system"), QString("EPSG:32650"));
  QCOMPARE(numberOf(head.first(), "X"), 500000.0);
}

// 真实壳上的验收查出来的（PR-D Task 6）：井下载进一个还没有大地参考的工程——导入器把井位记成“未换算”，
// 井实体上也没有来源坐标系；工程重开后从数据收养了坐标系（kind 是 crs）。这时井头要能传：X、Y 按工程
// 坐标系写——坐标系正是由这批数据确认下来的，经纬度也是拿它由 X、Y 正算的。
void TestVdbExchangeWorkflowUpload::aWellThatNeverDeclaredACrsUploadsInTheProjectCrs() {
  UploadHarness h;
  importTwoWells(h);
  DataCatalog *catalog = h.project.service.catalog();
  CatalogEntity entity = catalog->entityById(wellIdOf(h, QStringLiteral("B2")));
  entity.coordinateStatus = QStringLiteral("untransformed");
  entity.extra.remove(QStringLiteral("wellCoordinatesCrs"));
  entity.extra.insert(QStringLiteral("projectLon"), 120.5);
  entity.extra.insert(QStringLiteral("projectLat"), 30.25);
  QVERIFY(catalog->updateEntity(entity));
  ProjectWell well;
  for (const ProjectWell &candidate : h.facade.wells())
    if (candidate.name == QStringLiteral("B2")) well = candidate;
  const auto headRow = [&h] {
    for (const auto &row : listUploadableForTest(h.workflow, nullptr))
      if (row.wellName == QStringLiteral("B2") && row.dataset == QLatin1String("VDB_1")) return row;
    return VdbExchangeWorkflow::Uploadable{};
  };

  // 工程没有坐标系：说不出 X、Y 在哪个坐标系里，井头不可传。
  h.workflow.setProject(&h.facade, catalog, true, QString());
  QVERIFY(!headRow().available);
  QVERIFY2(headRow().reason.contains(QStringLiteral("缺坐标系")), qPrintable(headRow().reason));

  // 工程收养了坐标系：X、Y 按它写。
  PaleoGeoreference georeference;
  georeference.kind = QStringLiteral("crs");
  georeference.sourceCrs = QStringLiteral("EPSG:32650");
  h.workflow.setProject(&h.facade, catalog, true, georeference.sourceCrs, 0, &georeference);
  QVERIFY2(headRow().available, qPrintable(headRow().reason));
  UploadItemInput item;
  item.wellId = well.id;
  item.wellName = well.name;
  item.dataset = QStringLiteral("VDB_1");
  const auto results = runUpload(h.workflow, {item});
  QCOMPARE(results.size(), 1);
  QCOMPARE(results.first().outcome, VdbUploadOutcome::Succeeded);
  const auto head = decoded(h.workflow.uploadedBodies.first(), "VDB_1");
  QCOMPARE(head.size(), 1);
  QCOMPARE(textOf(head.first(), "Horizontal_coordinate_system"), QString("EPSG:32650"));
}

// 平台转换失败落在那一条上：别的条不受影响。失败的原因、暂存文件留着；重试只重新查询。
void TestVdbExchangeWorkflowUpload::platformConversionFailureIsRecorded() {
  UploadHarness h;
  importA1(h);
  h.workflow.onSubmit = [&h] {
    const auto &batch = h.workflow.submitted;
    h.workflow.failure = batch.at(batch.size() - 1).resourceId; // 第二条转换失败
  };
  const auto results = runUpload(h.workflow, itemsOf(h, {"VDB_4", "VDB_16"}));
  QCOMPARE(results.size(), 2);
  QCOMPARE(results.at(0).outcome, VdbUploadOutcome::Succeeded);
  QCOMPARE(results.at(1).outcome, VdbUploadOutcome::Failed);
  const VdbTransferRecord failed = *h.store.find(results.at(1).transferId);
  QCOMPARE(failed.stage, VdbTransferStage::Failed);
  QCOMPARE(failed.errorType, QString("PlatformFailure"));
  QCOMPARE(failed.errorText, QString("platform said no"));
  QCOMPARE(results.at(1).message, QString("platform said no"));
  QCOMPARE(results.at(1).errorType, QString("PlatformFailure"));
  QVERIFY(!failed.conversionLogId.isEmpty()); // 平台受理过
  QVERIFY(QFileInfo::exists(stagedPath(h, failed)));
  const VdbTransferRecord done = *h.store.find(results.at(0).transferId);
  QVERIFY(done.stagingPath.isEmpty());

  h.workflow.failure.clear();
  h.workflow.onSubmit = {};
  const auto retried = runRetry(h.workflow, {failed.id});
  QCOMPARE(retried.size(), 1);
  QCOMPARE(retried.first().outcome, VdbUploadOutcome::Succeeded);
  QCOMPARE(h.workflow.uploadCalls, 2);
  QCOMPARE(h.workflow.submitCalls, 1); // 没有重新提交
  QCOMPARE(h.workflow.statusCalls, 2);
}

// 发起不成（引擎没接、拿不到上传目录）：一条都不提交，每一条的结果和记录里都写明原因。
void TestVdbExchangeWorkflowUpload::setupFailuresReachEveryItem() {
  UploadHarness h;
  importA1(h);
  const auto items = itemsOf(h, {"VDB_4", "VDB_16"});
  h.workflow.rejectJobs = true;
  const auto refused = runUpload(h.workflow, items);
  QCOMPARE(refused.size(), 2);
  for (const auto &row : refused) {
    QCOMPARE(row.outcome, VdbUploadOutcome::Failed);
    QCOMPARE(row.errorType, QString("Setup"));
    QCOMPARE(row.message, QString("VDB 引擎未接受作业"));
  }
  QCOMPARE(h.workflow.uploadCalls, 0);
  QVERIFY(!h.workflow.uploadBusy());

  // 平台没有授权上传：文件都不传。
  h.workflow.rejectJobs = false;
  h.workflow.uploadCatalogError = {VdbErrorKind::Permission, QStringLiteral("upload not authorized")};
  const auto unauthorized = runUpload(h.workflow, items);
  QCOMPARE(unauthorized.size(), 2);
  for (const auto &row : unauthorized) {
    QCOMPARE(row.outcome, VdbUploadOutcome::Failed);
    QCOMPARE(row.errorType, QString("Permission"));
    QCOMPARE(row.message, QString("upload not authorized"));
    const VdbTransferRecord record = *h.store.find(row.transferId);
    QCOMPARE(record.stage, VdbTransferStage::Failed);
    QCOMPARE(record.errorType, QString("Permission"));
  }
  QCOMPARE(h.workflow.uploadCalls, 0);
  QCOMPARE(h.workflow.submitCalls, 0);
  QCOMPARE(uploadRecords(h).size(), 4);

  // 没有打开的工程：什么都不做，只回一条空结果。
  h.workflow.uploadCatalogError = {};
  h.workflow.setProject(nullptr, nullptr);
  QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::uploadFinished);
  QCOMPARE(h.workflow.upload(items, {}, {}, true), qint64(0));
  QVERIFY(finished.wait(3000));
  QVERIFY(qvariant_cast<QVector<VdbUploadResult>>(finished.first().at(1)).isEmpty());
  QCOMPARE(h.workflow.uploadCalls, 0);
}

// 同一批数据还在传：再点一次不另起作业。
void TestVdbExchangeWorkflowUpload::doubleClickStartsOneUpload() {
  UploadHarness h;
  importA1(h);
  const auto items = itemsOf(h, {"VDB_4", "VDB_16"});
  QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::uploadFinished);
  const qint64 first = h.workflow.upload(items, {}, {}, true);
  const qint64 second = h.workflow.upload(items, {}, {}, true);
  QVERIFY(first != 0);
  QCOMPARE(first, second);
  QVERIFY(finished.wait(30000));
  QCOMPARE(finished.size(), 1);
  QCOMPARE(h.workflow.uploadCalls, 2);
  QCOMPARE(h.workflow.submitCalls, 1);
  QCOMPARE(h.tasks.tasks().size(), 2); // 导入井的任务 + 这一个上传作业
  QCOMPARE(uploadRecords(h).size(), 2);
}

// 井位坐标本来就是度的：X、Y 就是经纬度，只写经纬度，不写 X、Y 和坐标系——没有工程坐标系也能传。
// 英尺一期不换算：井头不提供上传，原因里写明。
void TestVdbExchangeWorkflowUpload::aWellInDegreesUploadsOnlyLongitudeLatitude() {
  UploadHarness h;
  importA1(h);
  DataCatalog *catalog = h.project.service.catalog();
  CatalogEntity entity = catalog->entityById(wellIdOf(h, QStringLiteral("A1")));
  entity.extra.insert(QStringLiteral("wellCoordinateUnit"), QStringLiteral("degree"));
  entity.hasSurface = true;
  entity.surfaceX = 120.5;
  entity.surfaceY = 30.25;
  QVERIFY(catalog->updateEntity(entity));
  const auto headRow = [&h] {
    for (const auto &row : listUploadableForTest(h.workflow, nullptr))
      if (row.wellName == QStringLiteral("A1") && row.dataset == QLatin1String("VDB_1")) return row;
    return VdbExchangeWorkflow::Uploadable{};
  };
  QVERIFY2(headRow().available, qPrintable(headRow().reason));
  const auto results = runUpload(h.workflow, itemsOf(h, {"VDB_1"}));
  QCOMPARE(results.size(), 1);
  QCOMPARE(results.first().outcome, VdbUploadOutcome::Succeeded);
  const auto head = decoded(h.workflow.uploadedBodies.first(), "VDB_1");
  QCOMPARE(head.size(), 1);
  QCOMPARE(textOf(head.first(), "Well_Name"), QString("A1"));
  QCOMPARE(numberOf(head.first(), "Longitude"), 120.5);
  QCOMPARE(numberOf(head.first(), "Latitude"), 30.25);
  QVERIFY(!head.first().value(QLatin1String("X"))); // 度不是投影坐标
  QVERIFY(!head.first().value(QLatin1String("Y")));
  QVERIFY(!head.first().value(QLatin1String("Horizontal_coordinate_system")));
  QVERIFY(h.workflow.submitted.first().crs.isEmpty());

  entity.extra.insert(QStringLiteral("wellCoordinateUnit"), QStringLiteral("ft"));
  QVERIFY(catalog->updateEntity(entity));
  QVERIFY(!headRow().available);
  QVERIFY2(headRow().reason.contains(QStringLiteral("ft")) && headRow().reason.contains(QStringLiteral("一期只上传")),
           qPrintable(headRow().reason));
}
// 清单条目上带着“哪几层还没有层底”（上传页据此点名）和测井原件的大小。其余数据集的文件在传输线程里
// 才生成，事先没有大小。
void TestVdbExchangeWorkflowUpload::preparationNamesTheUnfilledLayersAndLogFileSizes() {
  UploadHarness h;
  importA1(h);
  positionWell(h, QStringLiteral("A1"), 120.5, 30.25);
  h.workflow.setProject(&h.facade, h.project.service.catalog(), true, QStringLiteral("EPSG:32650"));
  QVector<VdbExchangeWorkflow::Uploadable> chosen;
  for (const auto &row : listUploadableForTest(h.workflow, nullptr))
    if (row.wellName == QStringLiteral("A1") &&
        (row.dataset == QLatin1String("VDB_3") || row.dataset == QLatin1String("VDB_5")))
      chosen.append(row);
  const auto prepared = h.workflow.prepareUpload(chosen);
  QCOMPARE(prepared.items.size(), 2);
  const auto &layers = prepared.items.at(0);
  const auto &log = prepared.items.at(1);
  QCOMPARE(layers.dataset, QString("VDB_3"));
  QCOMPARE(layers.displayName, QString("A1 分层"));
  QVERIFY(!layers.hasBottomMd);
  QCOMPARE(layers.unfilledLayers, QStringList({QStringLiteral("S1")}));
  QCOMPARE(layers.bytes, qint64(0));
  QCOMPARE(log.dataset, QString("VDB_5"));
  QVERIFY(log.unfilledLayers.isEmpty());
  const auto files = WellLogSet::wellLogFiles(h.project.service.catalog(), h.project.directory.path(),
                                              wellIdOf(h, QStringLiteral("A1")), nullptr);
  QCOMPARE(files.size(), 1);
  QCOMPARE(log.displayName, QFileInfo(files.first().path).fileName()); // 测井一行一个文件，名字是文件名
  QCOMPARE(log.bytes, QFileInfo(files.first().path).size()); // 测井：原件是 LAS，原样上传
  QVERIFY(log.bytes > 0);
  QCOMPARE(h.workflow.uploadCalls, 0); // 只是清单：没有生成、没有上传
}

// 预览：把这一条将要上传的文件生成到临时目录，取回它的文本（JSON 或 LAS）。读不出内容的条目给原因。
void TestVdbExchangeWorkflowUpload::previewShowsTheFileThatWouldBeUploaded() {
  UploadHarness h;
  importA1(h);
  positionWell(h, QStringLiteral("A1"), 120.5, 30.25);
  h.workflow.setProject(&h.facade, h.project.service.catalog(), true, QStringLiteral("EPSG:32650"));
  const auto items = fiveItems(h);
  QString error;
  const QString head = previewUploadForTest(h.workflow, items.at(0), &error); // 井头：JSON
  QVERIFY2(error.isEmpty(), qPrintable(error));
  QVERIFY(!head.isEmpty());
  {
    QTemporaryDir dir;
    QFile file(dir.filePath(QStringLiteral("preview.json")));
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(head.toUtf8()), head.toUtf8().size());
    file.close();
    QVector<VdbWireRecord> records;
    QString failure;
    QVERIFY2(decodeGatewayForTest(QLatin1String("VDB_1"), file.fileName(), &records, &failure),
             qPrintable(failure));
    QCOMPARE(records.size(), 1);
    QCOMPARE(textOf(records.first(), "Well_Name"), QString("A1"));
  }
  const QString log = previewUploadForTest(h.workflow, items.at(4), &error); // 测井：LAS 原件
  QVERIFY2(error.isEmpty(), qPrintable(error));
  QVERIFY(log.startsWith(QLatin1String("~Version")));
  QVERIFY(log.contains(QStringLiteral("WELL. A1")));
  // 读不出内容的条目：空的预览，原因里点名。
  auto broken = items.at(1);
  broken.hasBottomMd = false;
  QVERIFY(previewUploadForTest(h.workflow, broken, &error).isEmpty());
  QVERIFY2(error.contains(QStringLiteral("缺层底 MD")), qPrintable(error));
  QVERIFY(previewUploadForTest(h.workflow, items.at(0), nullptr).contains(QStringLiteral("A1"))); // 不收原因也行
  // 没有打开的工程。
  h.workflow.setProject(nullptr, nullptr);
  QVERIFY(previewUploadForTest(h.workflow, items.at(0), &error).isEmpty());
  QVERIFY(!error.isEmpty());
  const auto noProject = h.workflow.previewUpload(items.at(0));
  QCOMPARE(noProject.code(), QStringLiteral("vdb_project_not_open"));
  QCOMPARE(h.workflow.uploadCalls, 0); // 预览不上传
  QCOMPARE(h.store.records().size(), 5);              // 也不登记传输记录（只有导入井留下的那五条下载）
  QCOMPARE(uploadRecords(h).size(), 0);
}

void TestVdbExchangeWorkflowUpload::videoParityPrepareAllPreviewUploadsAndMetadata() {
  UploadHarness h;
  importA1(h);
  positionWell(h, QStringLiteral("A1"), 120.5, 30.25);
  h.workflow.setProject(&h.facade, h.project.service.catalog(), true, QStringLiteral("EPSG:32650"));

  const auto prepAll = h.workflow.prepareAllUploadable();
  QCOMPARE(prepAll.items.size(), 5);
  for (const auto &it : prepAll.items) {
    QVERIFY(!it.objectName.isEmpty());
    QVERIFY(!it.projectName.isEmpty());
    QVERIFY(!it.filePath.isEmpty());
  }

  auto edited = prepAll.items;
  edited[0].displayName = QStringLiteral("Custom Head");
  edited[0].description = QStringLiteral("Head note");
  edited[0].crs = QStringLiteral("4326"); // VDB_1 numeric CRS normalized to EPSG:4326
  edited[1].hasBottomMd = true;
  edited[1].bottomMd = 180.0;
  edited[1].objectType = QStringLiteral("wellbore");
  edited[1].description = QStringLiteral("Strata note");
  edited[1].crs = QStringLiteral("EPSG:32650"); // non-VDB_1 CRS MUST be stripped

  // Multi-file previewUploads: JSON pretty-printed + broken item flagged without aborting
  auto broken = edited.at(1);
  broken.hasBottomMd = false;
  const auto previews = h.workflow.previewUploads({edited.at(0), broken, edited.at(4)});
  QCOMPARE(previews.size(), 3);
  QVERIFY(previews.at(0).ok);
  QVERIFY(previews.at(0).content.contains(QStringLiteral("\n"))); // pretty-printed JSON
  QVERIFY(!previews.at(1).ok);
  QVERIFY(previews.at(1).error.contains(QStringLiteral("缺层底 MD")));
  QVERIFY(previews.at(2).ok);

  // Submitting with receiverSoftware non-empty but empty receivers MUST clear relatedSoftwareId
  h.workflow.fakeWireWkt = QStringLiteral("PROJCS[\"WGS 84 / UTM zone 50N\",AUTHORITY[\"EPSG\",\"32650\"]]");
  QSignalSpy batchSpy(&h.workflow, &VdbExchangeWorkflow::uploadBatchProgress);
  QSignalSpy finished(&h.workflow, &VdbExchangeWorkflow::uploadFinished);
  QVERIFY(h.workflow.upload({edited.at(0), edited.at(1)}, QStringLiteral("sim-receiver"), {}, true) > 0);
  QTRY_COMPARE(finished.size(), 1);
  QVERIFY(!batchSpy.isEmpty());
  QCOMPARE(h.workflow.lastSubmittedSoftware, QString());
  QCOMPARE(h.workflow.submitted.size(), 2);
  QCOMPARE(h.workflow.submitted.at(0).resourceName, QStringLiteral("Custom Head"));
  QCOMPARE(h.workflow.submitted.at(0).description, QStringLiteral("Head note"));
  QCOMPARE(h.workflow.submitted.at(0).crs, QStringLiteral("EPSG:4326"));
  QCOMPARE(h.workflow.submitted.at(1).epObjectType, QStringLiteral("wellbore"));
  QCOMPARE(h.workflow.submitted.at(1).bot, QStringLiteral("wellbore"));
  QCOMPARE(h.workflow.submitted.at(1).crs, QString());

  // input.crs 留空：自动上传工程 CRS，并经 resolveWireCrs 转为 WKT1；批量进度快照标记 finished
  auto autoItem = prepAll.items.at(0);
  autoItem.crs.clear();
  batchSpy.clear();
  const auto autoRes = runUpload(h.workflow, {autoItem});
  QCOMPARE(autoRes.size(), 1);
  QCOMPARE(autoRes.first().outcome, VdbUploadOutcome::Succeeded);
  QCOMPARE(h.workflow.submitted.last().crs, h.workflow.fakeWireWkt);
  QVERIFY(!batchSpy.isEmpty());
}

void TestVdbExchangeWorkflowUpload::concurrentUploadRunsWorkersInParallel() {
  struct ParallelUploadFake : public UploadFake {
    using UploadFake::UploadFake;
    std::atomic<int> inFlight{0}, peak{0}, seq{0};
    int transferConcurrency() const override { return 4; }
    VdbError uploadFile(VdbGateway &, const QString &path, const QString &, QString *fileId) override {
      const int cur = ++inFlight;
      int prev = peak.load();
      while (cur > prev && !peak.compare_exchange_weak(prev, cur)) {}
      QThread::msleep(120);
      QFile file(path);
      if (!file.open(QIODevice::ReadOnly)) { --inFlight; return {VdbErrorKind::LocalFile, file.errorString()}; }
      *fileId = QStringLiteral("pfile:%1").arg(++seq);
      --inFlight;
      return {};
    }
  };
  BasicHarness<ParallelUploadFake> h;
  UploadHarness &uh = reinterpret_cast<UploadHarness &>(h);
  importA1(uh);
  positionWell(uh, QStringLiteral("A1"), 120.5, 30.25);
  h.workflow.setProject(&h.facade, h.project.service.catalog(), true, QStringLiteral("EPSG:32650"));
  auto items = fiveItems(uh);
  items.removeAt(4); // 4 concurrent JSON items (head, strata, deviation, TD)
  QSignalSpy batchSpy(&h.workflow, &VdbExchangeWorkflow::uploadBatchProgress);
  const auto res = runUpload(h.workflow, items);
  QCOMPARE(res.size(), 4);
  for (const auto &r : res) QCOMPARE(r.outcome, VdbUploadOutcome::Succeeded);
  QVERIFY2(h.workflow.peak.load() >= 2, qPrintable(QStringLiteral("expected parallel uploads, peak=%1").arg(h.workflow.peak.load())));
  bool sawConcurrency4 = false;
  for (const auto &args : batchSpy)
    if (args.first().value<VdbBatchProgressSnapshot>().concurrency == 4) sawConcurrency4 = true;
  QVERIFY(sawConcurrency4);
}

void TestVdbExchangeWorkflowUpload::oversizedFileUsesChunkedMultipartUploadAndResumes() {
  // 直接驱动 VdbExchangeWorkflow::uploadLargeFileWithGateway：断点续传跳过已传分片、
  // uploadedBytes 统计、取消检查与合并编排（HTTP 协议往返由 tst_vdbwirequery_v28 覆盖）。
  struct Probe : public UploadFake {
    using UploadFake::UploadFake;
    qint64 limit() const { return ordinaryUploadLimit(); }
    qint64 chunk() const { return multipartChunkBytes(); }
    static VdbError uploadLarge(VdbGateway &gateway, const QString &localPath, const QString &fileName,
                                qint64 partBytes, const QString &existingFileId, const VdbJobContext &ctx,
                                QString *outFileId) {
      return uploadLargeFileWithGateway(gateway, localPath, fileName, partBytes, existingFileId, ctx, outFileId);
    }
  };
  BasicHarness<Probe> h;
  QCOMPARE(h.workflow.limit(), 4'000'000'000LL);
  QCOMPARE(h.workflow.chunk(), 20LL * 1024 * 1024);
  QCOMPARE(VdbConnectionSettings{}.maxDownloadBytes, 64LL * 1024 * 1024 * 1024);

  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  const QString bigPath = tmp.filePath(QStringLiteral("seismic_3d.sgy"));
  QFile f(bigPath);
  QVERIFY(f.open(QIODevice::WriteOnly));
  const QByteArray payload(30, 'S'); // 12 字节分片 → 3 片（12 + 12 + 6）
  QVERIFY(f.write(payload) == payload.size());
  f.close();

  int portRef = 0;
  QByteArray stateMode = "resume"; // resume | merged | merge_fail
  int mergeCalls = 0;
  int cancelChecks = 0;
  QVector<int> uploadedParts;
  QStringList progressText;
  QVector<QPair<qint64, qint64>> progressBytes;
  MultipartStubServer server([&](const QByteArray &path, const QByteArray &body) -> QByteArray {
    if (path == "/getTicket") {
      return v28Envelope(QJsonObject{{QStringLiteral("software"), QStringLiteral("PaleoLithofacies")},
                                     {QStringLiteral("softwareVersion"), QStringLiteral("1.0.0")},
                                     {QStringLiteral("domain"), QStringLiteral("http://127.0.0.1:%1").arg(portRef)},
                                     {QStringLiteral("ticket"), QStringLiteral("tk-mp")}});
    }
    if (path == "/exchange/getMultipartlargefile") {
      if (stateMode == "merged")
        return v28Envelope(QJsonObject{{QStringLiteral("id"), QStringLiteral("mp-done")},
                                       {QStringLiteral("isMerge"), true}});
      return v28Envelope(QJsonObject{
          {QStringLiteral("id"), QStringLiteral("mp-1")},
          {QStringLiteral("isMerge"), false},
          {QStringLiteral("parts"), QJsonArray{
              QJsonObject{{QStringLiteral("partNumber"), 1}, {QStringLiteral("uploaded"), true}},
              QJsonObject{{QStringLiteral("partNumber"), 2}, {QStringLiteral("uploaded"), false}},
              QJsonObject{{QStringLiteral("partNumber"), 3}, {QStringLiteral("uploaded"), false}}}}});
    }
    if (path == "/exchange/multipartUploadlargefile") {
      const int pos = body.indexOf("name=\"partNumber\"\r\n\r\n");
      const int end = body.indexOf("\r\n", pos + 21);
      const int partNo = pos < 0 || end < 0 ? 0 : body.mid(pos + 21, end - (pos + 21)).trimmed().toInt();
      uploadedParts.append(partNo);
      return v28Envelope(true);
    }
    if (path == "/exchange/mergeChunkedfiles") {
      ++mergeCalls;
      if (stateMode == "merge_fail")
        return QByteArray(R"({"code":1,"msg":"merge failed","data":null})");
      return v28Envelope(true);
    }
    return v28Envelope(QJsonValue());
  });
  QVERIFY(server.start());
  portRef = server.port();

  VdbConnectionSettings settings;
  settings.software = QStringLiteral("PaleoLithofacies");
  settings.softwareVersion = QStringLiteral("1.0.0");
  settings.baseUrl = QStringLiteral("http://127.0.0.1:%1").arg(portRef);
  settings.helperPort = portRef;
  settings.developmentHttp = true;
  settings.inactivityTimeoutMs = 5000;
  VdbGateway gateway;
  gateway.applySettings(settings);

  VdbJobContext ctx;
  ctx.cancelled = [] { return false; };
  ctx.progress = [&](const QString &text, qint64 done, qint64 total) {
    progressText.append(text);
    progressBytes.append(qMakePair(done, total));
  };

  // 续传：第 1 片已传，只传第 2/3 片；已传字节计入进度，末尾合并一次。
  QString outFileId;
  const VdbError resumed = Probe::uploadLarge(gateway, bigPath, QStringLiteral("seismic_3d.sgy"), 12,
                                              QString(), ctx, &outFileId);
  QVERIFY2(!resumed.has(), qPrintable(resumed.message));
  QCOMPARE(outFileId, QStringLiteral("mp-1"));
  QCOMPARE(uploadedParts.size(), 2);
  QCOMPARE(uploadedParts.at(0), 2);
  QCOMPARE(uploadedParts.at(1), 3);
  QCOMPARE(mergeCalls, 1);
  QCOMPARE(progressBytes.size(), 3);
  QCOMPARE(progressBytes.at(0).first, qint64(12)); // 跳过第 1 片仍计已传 12 字节
  QCOMPARE(progressBytes.at(0).second, qint64(30));
  QCOMPARE(progressBytes.at(1).first, qint64(24));
  QCOMPARE(progressBytes.at(2).first, qint64(30));
  QCOMPARE(progressBytes.at(2).second, qint64(30));
  QVERIFY(progressText.at(0).contains(QStringLiteral("2/3")));
  QVERIFY(progressText.at(2).contains(QStringLiteral("合并")));

  // 已合并会话直接成功返回，不重传也不重复合并。
  stateMode = "merged";
  uploadedParts.clear();
  mergeCalls = 0;
  progressBytes.clear();
  progressText.clear();
  outFileId.clear();
  const VdbError merged = Probe::uploadLarge(gateway, bigPath, QStringLiteral("seismic_3d.sgy"), 12,
                                             QStringLiteral("mp-done"), ctx, &outFileId);
  QVERIFY2(!merged.has(), qPrintable(merged.message));
  QCOMPARE(outFileId, QStringLiteral("mp-done"));
  QVERIFY(uploadedParts.isEmpty());
  QCOMPARE(mergeCalls, 0);
  QVERIFY(progressBytes.isEmpty());

  // 分片传完、合并前取消：返回 Cancelled 且不调用 mergeChunks。
  stateMode = "resume";
  uploadedParts.clear();
  mergeCalls = 0;
  cancelChecks = 0;
  ctx.cancelled = [&cancelChecks] { return ++cancelChecks > 3; }; // 3 片循环各查一次，合并前第 4 次命中
  const VdbError cancelled = Probe::uploadLarge(gateway, bigPath, QStringLiteral("seismic_3d.sgy"), 12,
                                                QString(), ctx, &outFileId);
  QCOMPARE(cancelled.kind, VdbErrorKind::Cancelled);
  QCOMPARE(uploadedParts.size(), 2);
  QCOMPARE(mergeCalls, 0);

  // 合并失败向上传播。
  stateMode = "merge_fail";
  uploadedParts.clear();
  mergeCalls = 0;
  ctx.cancelled = [] { return false; };
  const VdbError failedMerge = Probe::uploadLarge(gateway, bigPath, QStringLiteral("seismic_3d.sgy"), 12,
                                                  QString(), ctx, &outFileId);
  QVERIFY(failedMerge.has());
  QCOMPARE(failedMerge.kind, VdbErrorKind::RemoteFailure);
  QVERIFY(failedMerge.message.contains(QStringLiteral("merge failed")));
  QCOMPARE(uploadedParts.size(), 2);
  QCOMPARE(mergeCalls, 1);
}

void TestVdbExchangeWorkflowUpload::extendedCatalogAssetsListPrepareAndBlockNoUpload() {
  UploadHarness h;
  importA1(h);
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  auto *cat = h.project.service.catalog();
  auto addAsset = [&](const QString &name, const QString &type, const QString &code, const QByteArray &bytes) -> QString {
    const QString path = tmp.filePath(name);
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return {};
    if (f.write(bytes) != bytes.size()) return {};
    f.close();
    DataImportService::ImportOptions opts;
    opts.forceType = type;
    QString err;
    const QString aid = h.project.service.importProjectFile(path, opts, &err);
    if (aid.isEmpty()) return {};
    const auto v = cat->currentVersion(aid);
    const QVariantMap extra{{QStringLiteral("vdb"),
                             QVariantMap{{QStringLiteral("typeCode"), code}}}};
    if (!cat->updateVersionExtra(v.id, extra, &err)) return {};
    return aid;
  };
  const QString owId = addAsset(QStringLiteral("ow.json"), QStringLiteral("vdb_table"), QStringLiteral("VDB_2206"),
                                R"([{"Well_Name":"A1","Top_MD":100,"Bottom_MD":120,"解释结论":"油水同层"}])");
  const QString polyId = addAsset(QStringLiteral("fp.geojson"), QStringLiteral("geojson"), QStringLiteral("VDB_308"),
                                  R"({"type":"FeatureCollection","features":[]})");
  const QString wvId = addAsset(QStringLiteral("wv.json"), QStringLiteral("wavelet"), QStringLiteral("VDB_2217"),
                                R"({"name":"R30","sampleIntervalMs":2.0,"t0Ms":0.0,"samples":[0.0,1.0,0.0]})");
  QVERIFY(!owId.isEmpty());
  QVERIFY(!polyId.isEmpty());
  QVERIFY(!wvId.isEmpty());
  const auto listed = h.workflow.listUploadable();
  QVERIFY2(listed.hasValue(), qPrintable(listed.message()));
  bool foundOw = false, foundPolyBlocked = false, foundWv = false;
  VdbExchangeWorkflow::Uploadable owEntry, wvEntry;
  for (const auto &u : listed.value()) {
    if (u.wellId == QStringLiteral("asset:") + owId) { foundOw = u.available; owEntry = u; }
    if (u.wellId == QStringLiteral("asset:") + polyId) { foundPolyBlocked = !u.available; }
    if (u.wellId == QStringLiteral("asset:") + wvId) { foundWv = u.available; wvEntry = u; }
  }
  QVERIFY(foundOw);
  QVERIFY(foundPolyBlocked);
  QVERIFY(foundWv);
  const auto prep = h.workflow.prepareUpload({owEntry, wvEntry});
  QCOMPARE(prep.items.size(), 2);
  const auto preview = h.workflow.previewUpload(prep.items.first());
  QVERIFY2(preview.hasValue(), qPrintable(preview.message()));
  QVERIFY(preview.value().contains(QStringLiteral("油水同层")));
}

void TestVdbExchangeWorkflowUpload::outboundAssetConversionsAndSuffixes() {
  struct SuffixProbe : public UploadFake {
    using UploadFake::UploadFake;
    static QString suffixOf(const OutboundSource &s) { return outboundFileSuffix(s); }
    static paleo::Result<QString> sgyPreview(const QString &p) { return previewSeismicAsset(p); }
    static paleo::VoidResult assetOut(const OutboundSource &s, const QString &p) { return writeOutboundAsset(s, p); }
  };
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());

  // 1. Outbound suffixes: XML log -> .las, seismic -> .sgy, grid -> .grid, JSON -> .json.
  VdbExchangeWorkflow::OutboundSource xmlLog;
  xmlLog.typeCode = QStringLiteral("VDB_5");
  xmlLog.logPath = tmp.filePath(QStringLiteral("well.xml"));
  xmlLog.logName = QStringLiteral("well.xml");
  xmlLog.logIsLas = false;
  QCOMPARE(SuffixProbe::suffixOf(xmlLog), QStringLiteral(".las"));

  VdbExchangeWorkflow::OutboundSource sgySrc;
  sgySrc.typeCode = QStringLiteral("VDB_2067");
  sgySrc.assetPath = tmp.filePath(QStringLiteral("vol.sgy"));
  QCOMPARE(SuffixProbe::suffixOf(sgySrc), QStringLiteral(".sgy"));

  VdbExchangeWorkflow::OutboundSource gridSrc;
  gridSrc.typeCode = QStringLiteral("VDB_305");
  gridSrc.assetPath = tmp.filePath(QStringLiteral("h.grid"));
  QCOMPARE(SuffixProbe::suffixOf(gridSrc), QStringLiteral(".grid"));

  // 2. SEG-Y header preview works without copying the volume.
  QByteArray sgyBytes(3600, '\0');
  const QByteArray c01 = "C01 SYNTHETIC SURVEY TEST";
  std::memcpy(sgyBytes.data(), c01.constData(), size_t(c01.size()));
  sgyBytes[3216] = 0x0F; sgyBytes[3217] = 0xA0; // 4000 us
  sgyBytes[3220] = 0x02; sgyBytes[3221] = 0x72; // 626 samples
  sgyBytes[3224] = 0x00; sgyBytes[3225] = 0x05; // IEEE float32
  QFile sf(sgySrc.assetPath);
  QVERIFY(sf.open(QIODevice::WriteOnly) && sf.write(sgyBytes) == sgyBytes.size());
  sf.close();
  const auto sp = SuffixProbe::sgyPreview(sgySrc.assetPath);
  QVERIFY2(sp.hasValue(), qPrintable(sp.message()));
  QVERIFY(sp.value().contains(QStringLiteral("dt: 4000 us")));
  QVERIFY(sp.value().contains(QStringLiteral("samples/trace: 626")));
  QVERIFY(sp.value().contains(QStringLiteral("format: 5")));
  QVERIFY(sp.value().contains(QStringLiteral("SYNTHETIC SURVEY TEST")));

  // 3. Charisma ASCII horizon -> VDB_313 JSON with georeferenced lon/lat and 2-dec Z.
  const QString hzPath = tmp.filePath(QStringLiteral("T72_charisma"));
  QFile hf(hzPath);
  QVERIFY(hf.open(QIODevice::WriteOnly));
  hf.write("INLINE : 1260 XLINE : 3588 354601.74687 2363381.81799 2788.42725\n"
           "INLINE : 1260 XLINE : 3592 354617.19769 2363429.37070 -9999.00000\n");
  hf.close();
  auto geo = std::make_shared<PaleoGeoreference>();
  geo->kind = QStringLiteral("crs");
  geo->sourceCrs = QStringLiteral("EPSG:32650");
  geo->targetCrs = QStringLiteral("EPSG:4326");
  VdbExchangeWorkflow::OutboundSource hzSrc;
  hzSrc.typeCode = QStringLiteral("VDB_313");
  hzSrc.well = QStringLiteral("T72");
  hzSrc.assetPath = hzPath;
  hzSrc.georef = geo;
  const QString hzOut = tmp.filePath(QStringLiteral("out_313.json"));
  const auto hzRes = SuffixProbe::assetOut(hzSrc, hzOut);
  QVERIFY2(hzRes.hasValue(), qPrintable(hzRes.message()));
  QFile ho(hzOut);
  QVERIFY(ho.open(QIODevice::ReadOnly));
  const QJsonArray hzArr = QJsonDocument::fromJson(ho.readAll()).array();
  QCOMPARE(hzArr.size(), 1); // sentinel -9999 skipped
  const QJsonObject pt = hzArr.first().toObject();
  QCOMPARE(pt.value(QStringLiteral("Strata_Name")).toString(), QStringLiteral("T72"));
  QCOMPARE(pt.value(QStringLiteral("Inline")).toString(), QStringLiteral("1260"));
  QCOMPARE(pt.value(QStringLiteral("Crossline")).toString(), QStringLiteral("3588"));
  QCOMPARE(pt.value(QStringLiteral("Z")).toDouble(), 2788.43);
  QVERIFY(pt.value(QStringLiteral("Longitude")).toDouble() > 114.0 &&
          pt.value(QStringLiteral("Longitude")).toDouble() < 117.0);
  QVERIFY(pt.value(QStringLiteral("Latitude")).toDouble() > 20.0 &&
          pt.value(QStringLiteral("Latitude")).toDouble() < 23.0);

  // 4. 没有大地参考的 ASCII 层位：转换失败不留半成品文件（writtenCount == 0 分支）。
  VdbExchangeWorkflow::OutboundSource unprojected;
  unprojected.typeCode = QStringLiteral("VDB_313");
  unprojected.well = QStringLiteral("T72");
  unprojected.assetPath = hzPath;
  const QString badOut = tmp.filePath(QStringLiteral("unprojected_313.json"));
  const auto badRes = SuffixProbe::assetOut(unprojected, badOut);
  QVERIFY(!badRes.hasValue());
  QVERIFY(!QFileInfo::exists(badOut));
}

// 转换失败不留暂存半成品；重试不信任残留暂存文件，按工程当前状态重新生成后再上传。
void TestVdbExchangeWorkflowUpload::failedConversionLeavesNoStagingAndRetryRegenerates() {
  UploadHarness h;
  importA1(h);
  QTemporaryDir tmp;
  QVERIFY(tmp.isValid());
  const QString hzPath = tmp.filePath(QStringLiteral("T72_charisma"));
  QFile hf(hzPath);
  QVERIFY(hf.open(QIODevice::WriteOnly));
  hf.write("INLINE : 1260 XLINE : 3588 354601.74687 2363381.81799 2788.42725\n");
  hf.close();
  DataImportService::ImportOptions options;
  options.forceType = QStringLiteral("horizon");
  QString error;
  const QString assetId = h.project.service.importProjectFile(hzPath, options, &error);
  QVERIFY2(!assetId.isEmpty(), qPrintable(error));
  DataCatalog *catalog = h.project.service.catalog();
  const auto version = catalog->currentVersion(assetId);
  const QVariantMap extra{{QStringLiteral("vdb"), QVariantMap{{QStringLiteral("typeCode"), QStringLiteral("VDB_313")}}}};
  QVERIFY(catalog->updateVersionExtra(version.id, extra, &error));
  VdbExchangeWorkflow::Uploadable horizon;
  for (const auto &row : listUploadableForTest(h.workflow, nullptr))
    if (row.wellId == QStringLiteral("asset:") + assetId) horizon = row;
  QVERIFY(horizon.available);
  const auto prepared = h.workflow.prepareUpload({horizon});
  QCOMPARE(prepared.items.size(), 1);

  // 工程没有大地参考：ASCII 层位转换不出经纬度，转换失败。
  const auto failed = runUpload(h.workflow, prepared.items);
  QCOMPARE(failed.size(), 1);
  QCOMPARE(failed.first().outcome, VdbUploadOutcome::Failed);
  QCOMPARE(failed.first().errorType, QStringLiteral("Conversion"));
  const VdbTransferRecord record = *h.store.find(failed.first().transferId);
  QCOMPARE(record.stage, VdbTransferStage::Failed);
  QVERIFY(!QFileInfo::exists(stagedPath(h, record))); // 失败转换不留半成品

  // 模拟异常中断留下的陈旧暂存文件（空 JSON）。
  QVERIFY(QDir().mkpath(QFileInfo(stagedPath(h, record)).absolutePath()));
  {
    QFile stale(stagedPath(h, record));
    QVERIFY(stale.open(QIODevice::WriteOnly));
    QCOMPARE(stale.write("[]\n"), qint64(3));
  }
  // 用户补设大地参考后重试：重新生成出站文件，而不是把残留的 [] 当成品上传。
  auto georeference = std::make_shared<PaleoGeoreference>();
  georeference->kind = QStringLiteral("crs");
  georeference->sourceCrs = QStringLiteral("EPSG:32650");
  georeference->targetCrs = QStringLiteral("EPSG:4326");
  h.workflow.setProject(&h.facade, catalog, true, QStringLiteral("EPSG:32650"), 0, georeference.get());
  const auto retried = runRetry(h.workflow, {record.id});
  QCOMPARE(retried.size(), 1);
  QVERIFY2(retried.first().outcome == VdbUploadOutcome::Succeeded,
           qPrintable(retried.first().errorType + QStringLiteral(": ") + retried.first().message));
  QCOMPARE(h.workflow.uploadedBodies.size(), 1);
  const QJsonArray points = QJsonDocument::fromJson(h.workflow.uploadedBodies.first()).array();
  QCOMPARE(points.size(), 1);
  const QJsonObject point = points.first().toObject();
  QCOMPARE(point.value(QStringLiteral("Strata_Name")).toString(), horizon.wellName.trimmed());
  QVERIFY(point.value(QStringLiteral("Longitude")).toDouble() > 114.0);
  QVERIFY(point.value(QStringLiteral("Latitude")).toDouble() > 20.0);
}

// 分片上传中途失败：已拿到的分片会话号落进记录；重试沿用它续传，不重传已上传分片、不另开会话。
void TestVdbExchangeWorkflowUpload::multipartFailurePersistsSessionAndResumes() {
  struct MultipartFake : public UploadFake {
    using UploadFake::UploadFake;
    qint64 ordinaryUploadLimit() const override { return 24; }
    qint64 multipartChunkBytes() const override { return 12; }
  };
  BasicHarness<MultipartFake> h;
  UploadHarness &uh = reinterpret_cast<UploadHarness &>(h);
  importA1(uh);
  const auto restore = qScopeGuard([before = h.workflow.settings()] { saveVdbConnectionSettings(before); });
  int portRef = 0;
  int partOneUploads = 0, partTwoFailures = 0, merges = 0;
  QStringList stateBodies;
  MultipartStubServer server([&](const QByteArray &path, const QByteArray &body) -> QByteArray {
    if (path == "/getTicket") {
      return v28Envelope(QJsonObject{{QStringLiteral("software"), QStringLiteral("PaleoLithofacies")},
                                     {QStringLiteral("softwareVersion"), QStringLiteral("1.0.0")},
                                     {QStringLiteral("domain"), QStringLiteral("http://127.0.0.1:%1").arg(portRef)},
                                     {QStringLiteral("ticket"), QStringLiteral("tk-mp")}});
    }
    if (path == "/exchange/getMultipartlargefile") {
      stateBodies.append(QString::fromUtf8(body));
      return v28Envelope(QJsonObject{
          {QStringLiteral("id"), QStringLiteral("mp-1")},
          {QStringLiteral("isMerge"), false},
          {QStringLiteral("parts"), QJsonArray{
              QJsonObject{{QStringLiteral("partNumber"), 1}, {QStringLiteral("uploaded"), stateBodies.size() > 1}},
              QJsonObject{{QStringLiteral("partNumber"), 2}, {QStringLiteral("uploaded"), false}},
              QJsonObject{{QStringLiteral("partNumber"), 3}, {QStringLiteral("uploaded"), false}}}}});
    }
    if (path == "/exchange/multipartUploadlargefile") {
      const int pos = body.indexOf("name=\"partNumber\"\r\n\r\n");
      const int end = body.indexOf("\r\n", pos + 21);
      const int partNo = pos < 0 || end < 0 ? 0 : body.mid(pos + 21, end - (pos + 21)).trimmed().toInt();
      if (partNo == 1) ++partOneUploads;
      if (partNo == 2 && partTwoFailures++ == 0)
        return QByteArray(R"({"code":1,"msg":"part upload failed","data":null})");
      return v28Envelope(true);
    }
    if (path == "/exchange/mergeChunkedfiles") {
      ++merges;
      return v28Envelope(true);
    }
    return v28Envelope(QJsonValue());
  });
  QVERIFY(server.start());
  portRef = server.port();
  VdbConnectionSettings settings;
  settings.software = QStringLiteral("PaleoLithofacies");
  settings.softwareVersion = QStringLiteral("1.0.0");
  settings.baseUrl = QStringLiteral("http://127.0.0.1:%1").arg(portRef);
  settings.helperPort = portRef;
  settings.developmentHttp = true;
  settings.inactivityTimeoutMs = 5000;
  h.workflow.applySettings(settings, true, {});
  QCOMPARE(h.workflow.settings().baseUrl, settings.baseUrl);

  const auto failed = runUpload(h.workflow, itemsOf(uh, {"VDB_4"}));
  QCOMPARE(failed.size(), 1);
  QCOMPARE(failed.first().outcome, VdbUploadOutcome::Failed);
  const VdbTransferRecord interrupted = *h.store.find(failed.first().transferId);
  QCOMPARE(interrupted.stage, VdbTransferStage::Failed);
  QVERIFY(interrupted.fileId.isEmpty());
  QCOMPARE(interrupted.multipartFileId, QStringLiteral("mp-1"));
  QCOMPARE(stateBodies.size(), 1);
  QVERIFY(!stateBodies.first().contains(QStringLiteral("fileId")));
  QCOMPARE(partOneUploads, 1);
  QCOMPARE(merges, 0);

  const auto retried = runRetry(h.workflow, {interrupted.id});
  QCOMPARE(retried.size(), 1);
  QCOMPARE(retried.first().outcome, VdbUploadOutcome::Succeeded);
  QCOMPARE(stateBodies.size(), 2);
  QVERIFY(stateBodies.at(1).contains(QStringLiteral("\"fileId\":\"mp-1\"")));
  QCOMPARE(partOneUploads, 1); // 第 1 片已上传：续传跳过
  QCOMPARE(merges, 1);
  const VdbTransferRecord done = *h.store.find(interrupted.id);
  QCOMPARE(done.stage, VdbTransferStage::UploadSucceeded);
  QCOMPARE(done.fileId, QStringLiteral("mp-1"));
  QVERIFY(done.multipartFileId.isEmpty());
  QCOMPARE(h.workflow.submitted.size(), 1);
  QCOMPARE(h.workflow.submitted.first().fileIds, QStringList({QStringLiteral("mp-1")}));
}

PALEO_QTEST_GUILESS_MAIN(TestVdbExchangeWorkflowUpload)
#include "tst_vdbexchangeworkflow_upload.moc"
