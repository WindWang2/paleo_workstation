#include <QtTest>
#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>

#include "../src/catalog/datacatalog.h"
#include "../src/services/jsonsidecar.h"
#include "../src/services/vdbtransferstore.h"

using paleo::dataopsSidecarPath;
using namespace paleo::vdb;

namespace {

bool openStoreForTest(VdbTransferStore &store, DataCatalog *catalog, QString *error)
{
  if (error) error->clear();
  const paleo::VoidResult opened = store.open(catalog);
  if (!opened && error) *error = opened.message();
  return opened.hasValue();
}

VdbTransferRecord sampleRecord()
{
  VdbTransferRecord record;
  record.direction = VdbDirection::Upload;
  record.typeCode = QStringLiteral("WELL");
  record.typeId = QStringLiteral("type-7");
  record.resourceName = QStringLiteral("资源-A");
  record.objectType = VdbObjectType::Wellbore;
  record.objectName = QStringLiteral("Well-1/Wellbore-A");
  record.wellbore = QStringLiteral("WB-A");
  record.workArea = QStringLiteral("Area-1");
  record.crs = QStringLiteral("EPSG:4326");
  record.uploadLogId = QStringLiteral("UL-9");
  record.conversionLogId = QStringLiteral("CL-8");
  record.submitLogIds = {QStringLiteral("SL-1"), QStringLiteral("SL-2")};
  record.resourceId = QStringLiteral("R-42");
  record.fileId = QStringLiteral("F-77");
  record.multipartFileId = QStringLiteral("MP-9");
  record.sha256 = QStringLiteral("0123456789abcdef");
  record.bytes = 987654321LL;
  record.stagingPath = QStringLiteral(".paleo/staging/R-42/F-77");
  record.assetId = QStringLiteral("asset-1");
  record.versionId = QStringLiteral("version-2");
  record.wellId = QStringLiteral("well-3");
  record.stage = VdbTransferStage::Failed;
  record.errorType = QStringLiteral("RemoteFailure");
  record.errorText = QStringLiteral("remote says no");
  record.unitAssumed = false;
  return record;
}

void compareRecords(const VdbTransferRecord &actual, const VdbTransferRecord &expected)
{  QCOMPARE(actual.id, expected.id);
  QCOMPARE(actual.direction, expected.direction);
  QCOMPARE(actual.typeCode, expected.typeCode);
  QCOMPARE(actual.typeId, expected.typeId);
  QCOMPARE(actual.resourceName, expected.resourceName);
  QCOMPARE(actual.objectType, expected.objectType);
  QCOMPARE(actual.objectName, expected.objectName);
  QCOMPARE(actual.wellbore, expected.wellbore);
  QCOMPARE(actual.workArea, expected.workArea);
  QCOMPARE(actual.crs, expected.crs);
  QCOMPARE(actual.uploadLogId, expected.uploadLogId);
  QCOMPARE(actual.conversionLogId, expected.conversionLogId);
  QCOMPARE(actual.submitLogIds, expected.submitLogIds);
  QCOMPARE(actual.resourceId, expected.resourceId);
  QCOMPARE(actual.fileId, expected.fileId);
  QCOMPARE(actual.multipartFileId, expected.multipartFileId);
  QCOMPARE(actual.sha256, expected.sha256);
  QCOMPARE(actual.bytes, expected.bytes);
  QCOMPARE(actual.stagingPath, expected.stagingPath);
  QCOMPARE(actual.assetId, expected.assetId);
  QCOMPARE(actual.versionId, expected.versionId);
  QCOMPARE(actual.wellId, expected.wellId);
  QCOMPARE(actual.stage, expected.stage);
  QCOMPARE(actual.errorType, expected.errorType);
  QCOMPARE(actual.errorText, expected.errorText);
  QCOMPARE(actual.unitAssumed, expected.unitAssumed);
  QCOMPARE(actual.created, expected.created);
  QCOMPARE(actual.updated, expected.updated);
}

bool writeRaw(const QString &path, const QByteArray &bytes)
{
  QFile file(path);
  return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

class CountingStore : public VdbTransferStore {
public:
  int writes = 0;
  bool failWrites = false;
  bool failBackup = false;
protected:
  bool backupCorruptFile() override
  {
    if (failBackup) return false;
    return VdbTransferStore::backupCorruptFile();
  }
  bool writeNow() override
  {
    ++writes;
    if (failWrites) return false;
    return VdbTransferStore::writeNow();
  }
};

QVector<VdbTransferRecord> interruptedRecords()
{
  QVector<VdbTransferRecord> records;
  records.append(VdbTransferRecord{});
  records.last().direction = VdbDirection::Download;
  records.last().stage = VdbTransferStage::Converting;
  records.append(VdbTransferRecord{});
  records.last().direction = VdbDirection::Download;
  records.last().stage = VdbTransferStage::Downloading;
  records.append(VdbTransferRecord{});
  records.last().direction = VdbDirection::Upload;
  records.last().stage = VdbTransferStage::Uploading;
  records.append(VdbTransferRecord{});
  records.last().direction = VdbDirection::Upload;
  records.last().stage = VdbTransferStage::UploadedAwaitingSubmit;
  records.append(VdbTransferRecord{});
  records.last().direction = VdbDirection::Upload;
  records.last().stage = VdbTransferStage::ConvertingUpload;
  records.append(VdbTransferRecord{});
  records.last().direction = VdbDirection::Upload;
  records.last().stage = VdbTransferStage::Submitting;
  return records;
}

} // namespace

class TestVdbTransferStore : public QObject {
  Q_OBJECT
private slots:
  void opensInsideTheProject();
  void addThenFlushPersists();
  void writesAreCoalesced();
  void updateNotifiesBeforeWriting();
  void emptyUpdateIsIgnored();
  void invalidEnumsAreHandled();
  void unknownEnumsAreRejectedAndBackedUp();
  void malformedEnumValuesAreRejected();
  void backupFailureKeepsOriginalAndDirty();
  void duplicateIdsAreSkippedAndIdIsImmutable();
  void openFailurePreservesPendingRecords();
  void corruptFileIsTreatedAsEmpty();
  void interruptedRecordsSettle();
  void submittingWithAKnownLogStaysPollable();
  void closeFlushesPendingWrites();
};

void TestVdbTransferStore::opensInsideTheProject()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  VdbTransferStore store;
  QString error;
  QVERIFY(openStoreForTest(store, &cat, &error));
  QVERIFY(error.isEmpty());
  QVERIFY(store.isOpen());
  QVERIFY(store.records().isEmpty());

  const QString id = store.add(sampleRecord());
  QVERIFY(!id.isEmpty());
  QVERIFY(store.flush());
  const QString actual = dataopsSidecarPath(&cat, QStringLiteral("vdb_transfers.json"));
  const QString expected = QDir(dir.path()).filePath(QStringLiteral(".paleo/vdb_transfers.json"));
  QVERIFY(QFileInfo::exists(actual));
  QCOMPARE(QFileInfo(actual).canonicalFilePath(), QFileInfo(expected).canonicalFilePath());

  QFile file(actual);
  QVERIFY(file.open(QIODevice::ReadOnly));
  const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
  QVERIFY(root.value(QStringLiteral("records")).isArray());
  QCOMPARE(root.value(QStringLiteral("records")).toArray().size(), 1);
}

void TestVdbTransferStore::addThenFlushPersists()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  VdbTransferStore store;
  QString error;
  QVERIFY(openStoreForTest(store, &cat, &error));

  const QString id = store.add(sampleRecord());
  QVERIFY(!id.isEmpty());
  const VdbTransferRecord *stored = store.find(id);
  QVERIFY(stored);
  QCOMPARE(stored->id, id);
  QVERIFY(stored->created.isValid());
  QVERIFY(stored->updated.isValid());
  VdbTransferRecord expected = sampleRecord();
  expected.id = stored->id;
  expected.created = stored->created;
  expected.updated = stored->updated;
  compareRecords(*stored, expected);
  QVERIFY(store.flush());
  store.close();

  VdbTransferStore reopened;
  QVERIFY(openStoreForTest(reopened, &cat, &error));
  const QVector<VdbTransferRecord> records = reopened.records();
  QCOMPARE(records.size(), 1);
  compareRecords(records.first(), expected);
}

void TestVdbTransferStore::writesAreCoalesced()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  CountingStore store;
  QString error;
  QVERIFY(openStoreForTest(store, &cat, &error));
  const QString id = store.add(sampleRecord());
  QVERIFY(!id.isEmpty());
  QVERIFY(store.flush());
  store.writes = 0;

  for (int i = 0; i < 20; ++i)
  {
    store.update(id, [i](VdbTransferRecord &record) {
      record.stage = (i % 2 == 0) ? VdbTransferStage::Converting : VdbTransferStage::Downloading;
    });
  }
  QCOMPARE(store.writes, 0);
  QTRY_COMPARE(store.writes, 1);
  QTest::qWait(60);
  QCoreApplication::processEvents(QEventLoop::AllEvents);
  QCOMPARE(store.writes, 1);
}

void TestVdbTransferStore::updateNotifiesBeforeWriting()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  CountingStore store;
  QString error;
  QVERIFY(openStoreForTest(store, &cat, &error));
  const QString id = store.add(sampleRecord());
  QVERIFY(!id.isEmpty());
  QVERIFY(store.flush());
  store.writes = 0;
  const QString path = dataopsSidecarPath(&cat, QStringLiteral("vdb_transfers.json"));
  QSignalSpy changed(&store, &VdbTransferStore::changed);

  store.update(id, [](VdbTransferRecord &record) { record.stage = VdbTransferStage::Imported; });
  QCOMPARE(changed.count(), 1);
  QCOMPARE(store.writes, 0);

  QFile file(path);
  QVERIFY(file.open(QIODevice::ReadOnly));
  const QJsonArray records = QJsonDocument::fromJson(file.readAll())
                                 .object()
                                 .value(QStringLiteral("records"))
                                 .toArray();
  QCOMPARE(records.size(), 1);
  QCOMPARE(vdbTransferFromJson(records.first().toObject()).stage, VdbTransferStage::Failed);
}

void TestVdbTransferStore::emptyUpdateIsIgnored()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  CountingStore store;
  QString error;
  QVERIFY(openStoreForTest(store, &cat, &error));
  const QString id = store.add(sampleRecord());
  QVERIFY(!id.isEmpty());
  QVERIFY(store.flush());
  store.writes = 0;
  QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("vdb transfers update empty.*")));
  store.update(id, {});
  QCOMPARE(store.writes, 0);
  QVERIFY(store.find(id));
  QCOMPARE(store.find(id)->stage, VdbTransferStage::Failed);
}

void TestVdbTransferStore::invalidEnumsAreHandled()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  VdbTransferStore store;
  QString error;
  QVERIFY(openStoreForTest(store, &cat, &error));
  VdbTransferRecord record = sampleRecord();
  record.direction = static_cast<VdbDirection>(99);
  record.objectType = static_cast<VdbObjectType>(99);
  record.stage = static_cast<VdbTransferStage>(99);
  QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("vdb transfers.*invalid.*direction.*")));
  QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("vdb transfers.*invalid.*object.*")));
  QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("vdb transfers.*invalid.*stage.*")));
  const QString id = store.add(record);
  QVERIFY(!id.isEmpty());
  QVERIFY(store.flush());
  VdbTransferStore reopened;
  QVERIFY(openStoreForTest(reopened, &cat, &error));
  const VdbTransferRecord *stored = reopened.find(id);
  QVERIFY(stored);
  QCOMPARE(stored->direction, VdbDirection::Download);
  QCOMPARE(stored->objectType, VdbObjectType::Well);
  QCOMPARE(stored->stage, VdbTransferStage::Cancelled); // 重开时 Queued 按中断记录归位
}

void TestVdbTransferStore::unknownEnumsAreRejectedAndBackedUp()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  const QString path = dataopsSidecarPath(&cat, QStringLiteral("vdb_transfers.json"));
  QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
  const QByteArray original("{\"records\":[{\"id\":\"future\",\"direction\":\"future_direction\","
                            "\"objectType\":\"future_object\",\"stage\":\"future_stage\"}]}");
  QVERIFY(writeRaw(path, original));
  QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("vdb transfers.*unknown enum.*")));
  VdbTransferStore store;
  QString error;
  QVERIFY(openStoreForTest(store, &cat, &error));
  QVERIFY(store.records().isEmpty());
  QVERIFY(!store.add(sampleRecord()).isEmpty());
  QVERIFY(store.flush());
  const QStringList backups = QDir(QFileInfo(path).absolutePath())
                                  .entryList({QStringLiteral("vdb_transfers.json.corrupt-*")}, QDir::Files);
  QCOMPARE(backups.size(), 1);
  QFile backup(QFileInfo(path).absolutePath() + QLatin1Char('/') + backups.first());
  QVERIFY(backup.open(QIODevice::ReadOnly));
  QCOMPARE(backup.readAll(), original);
}

void TestVdbTransferStore::malformedEnumValuesAreRejected()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  const QString path = dataopsSidecarPath(&cat, QStringLiteral("vdb_transfers.json"));
  QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
  const QList<QByteArray> payloads{
      QByteArray("{\"records\":[{\"id\":\"x\",\"direction\":123,\"stage\":\"downloading\"}]}"),
      QByteArray("{\"records\":[{\"id\":\"x\",\"direction\":\"\",\"stage\":\"downloading\"}]}"),
      QByteArray("{\"records\":[{\"id\":\"x\",\"direction\":null,\"stage\":\"downloading\"}]}"),
      QByteArray("{\"records\":[{\"id\":\"x\",\"objectType\":[],\"stage\":\"downloading\"}]}"),
      QByteArray("{\"records\":[{\"id\":\"x\",\"stage\":false}]}"),
  };
  for (const QByteArray &payload : payloads) {
    QVERIFY(writeRaw(path, payload));
    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("vdb transfers.*unknown enum.*")));
    VdbTransferStore store;
    QString error;
    QVERIFY(openStoreForTest(store, &cat, &error));
    QVERIFY(store.records().isEmpty());
  }
}

void TestVdbTransferStore::backupFailureKeepsOriginalAndDirty()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  const QString path = dataopsSidecarPath(&cat, QStringLiteral("vdb_transfers.json"));
  QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
  const QByteArray original("{\"records\":[{}]}");
  QVERIFY(writeRaw(path, original));
  QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("vdb transfers.*missing id.*")));
  CountingStore store;
  QString error;
  QVERIFY(openStoreForTest(store, &cat, &error));
  const QString id = store.add(sampleRecord());
  QVERIFY(!id.isEmpty());
  store.failBackup = true;
  QVERIFY(!store.flush());
  QFile unchanged(path);
  QVERIFY(unchanged.open(QIODevice::ReadOnly));
  QCOMPARE(unchanged.readAll(), original);
  unchanged.close();
  store.failBackup = false;
  QVERIFY(store.flush());
  const QStringList backups = QDir(QFileInfo(path).absolutePath())
                                  .entryList({QStringLiteral("vdb_transfers.json.corrupt-*")}, QDir::Files);
  QCOMPARE(backups.size(), 1);
  VdbTransferStore reopened;
  QVERIFY(openStoreForTest(reopened, &cat, &error));
  QVERIFY(reopened.find(id));
}

void TestVdbTransferStore::duplicateIdsAreSkippedAndIdIsImmutable()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  const QString path = dataopsSidecarPath(&cat, QStringLiteral("vdb_transfers.json"));
  QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
  QJsonObject first = vdbTransferToJson(sampleRecord());
  first.insert(QStringLiteral("id"), QStringLiteral("duplicate"));
  QJsonObject second = first;
  second.insert(QStringLiteral("resourceName"), QStringLiteral("second"));
  const QJsonObject root{{QStringLiteral("records"), QJsonArray{first, second}}};
  QVERIFY(writeRaw(path, QJsonDocument(root).toJson(QJsonDocument::Compact)));
  QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("vdb transfers.*duplicate id.*")));
  VdbTransferStore store;
  QString error;
  QVERIFY(openStoreForTest(store, &cat, &error));
  QCOMPARE(store.records().size(), 1);
  QCOMPARE(store.find(QStringLiteral("duplicate"))->resourceName, QStringLiteral("资源-A"));
  QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("vdb transfer record id is immutable.*")));
  store.update(QStringLiteral("duplicate"), [](VdbTransferRecord &record) { record.id = QStringLiteral("changed"); });
  QVERIFY(store.find(QStringLiteral("duplicate")));
  QCOMPARE(store.find(QStringLiteral("duplicate"))->id, QStringLiteral("duplicate"));
  QVERIFY(!store.find(QStringLiteral("changed")));
}

void TestVdbTransferStore::openFailurePreservesPendingRecords()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  CountingStore store;
  QString error;
  QVERIFY(openStoreForTest(store, &cat, &error));
  const QString id = store.add(sampleRecord());
  QVERIFY(!id.isEmpty());
  store.failWrites = true;
  QVERIFY(!openStoreForTest(store, nullptr, &error));
  QVERIFY(!error.isEmpty());
  const auto rejected = store.open(nullptr);
  QCOMPARE(rejected.code(), QStringLiteral("vdb_store_conflict")); // 未落盘写入优先于 catalog 前置
  QVERIFY(store.isOpen());
  QVERIFY(store.find(id));
  QCOMPARE(store.records().size(), 1);
  store.failWrites = false;
  QVERIFY(store.flush());
  store.close();
  VdbTransferStore reopened;
  QVERIFY(openStoreForTest(reopened, &cat, &error));
  QVERIFY(reopened.find(id));
}

void TestVdbTransferStore::corruptFileIsTreatedAsEmpty()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  const QString path = dataopsSidecarPath(&cat, QStringLiteral("vdb_transfers.json"));
  QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
  const QList<QByteArray> payloads{
      QByteArray("{\"records\": ["),
      QByteArray("[]"),
      QByteArray("{}"),
      QByteArray("{\"records\": {}}"),
      QByteArray("{\"records\": [42]}"),
      QByteArray("{\"records\": [{}]}"),
  };
  for (const QByteArray &payload : payloads)
  {
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QCOMPARE(file.write(payload), qint64(payload.size()));
    file.close();

    QTest::ignoreMessage(QtWarningMsg, QRegularExpression(QStringLiteral("vdb transfers.*")));
    VdbTransferStore reopened;
    QString error;
    QVERIFY(openStoreForTest(reopened, &cat, &error));
    QVERIFY(error.isEmpty());
    QVERIFY(reopened.records().isEmpty());
  }
}

void TestVdbTransferStore::interruptedRecordsSettle()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  VdbTransferStore store;
  QString error;
  QVERIFY(openStoreForTest(store, &cat, &error));
  const QVector<VdbTransferRecord> interrupted = interruptedRecords();
  QVector<QString> ids;
  for (const VdbTransferRecord &record : interrupted)
    ids.append(store.add(record));
  QVERIFY(store.flush());
  store.close();

  const QVector<VdbTransferStage> expected{
      VdbTransferStage::Cancelled,
      VdbTransferStage::Cancelled,
      VdbTransferStage::PendingUpload,
      VdbTransferStage::UploadedAwaitingSubmit,
      VdbTransferStage::ConvertingUpload,
      VdbTransferStage::NeedsReview,
  };
  CountingStore reopened;
  QVERIFY(openStoreForTest(reopened, &cat, &error));
  QTRY_COMPARE(reopened.writes, 1); // 归位后必须自动安排一次落盘
  for (int i = 0; i < ids.size(); ++i)
  {
    const VdbTransferRecord *record = reopened.find(ids.at(i));
    QVERIFY(record);
    QCOMPARE(record->stage, expected.at(i));
  }
  reopened.close();

  VdbTransferStore persisted;
  QVERIFY(openStoreForTest(persisted, &cat, &error));
  for (int i = 0; i < ids.size(); ++i)
  {
    const VdbTransferRecord *record = persisted.find(ids.at(i));
    QVERIFY(record);
    QCOMPARE(record->stage, expected.at(i));
  }
}

// 提交中而手里有日志号（对上的，或还没对上条目的整批），平台受理是确定的事：不归为待核对，
// 保持提交中，重试时按日志号重新轮询。只有手里没有日志号的才无法确认（上一条用例）。
void TestVdbTransferStore::submittingWithAKnownLogStaysPollable()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  QVector<VdbTransferRecord> records;
  records.append(sampleRecord());
  records.last().stage = VdbTransferStage::Submitting;
  records.append(sampleRecord());
  records.last().stage = VdbTransferStage::Submitting;
  records.last().conversionLogId.clear();
  records.last().submitLogIds = {QStringLiteral("SL-3"), QStringLiteral("SL-4")};
  QStringList ids;
  {
    VdbTransferStore store;
    QString error;
    QVERIFY(openStoreForTest(store, &cat, &error));
    for (const VdbTransferRecord &record : records) ids.append(store.add(record));
    QVERIFY(store.flush());
    store.close();
  }
  VdbTransferStore reopened;
  QString error;
  QVERIFY(openStoreForTest(reopened, &cat, &error));
  const VdbTransferRecord *resolved = reopened.find(ids.at(0));
  const VdbTransferRecord *batch = reopened.find(ids.at(1));
  QVERIFY(resolved && batch);
  QCOMPARE(resolved->stage, VdbTransferStage::Submitting);
  QCOMPARE(resolved->conversionLogId, QStringLiteral("CL-8"));
  QCOMPARE(batch->stage, VdbTransferStage::Submitting);
  QCOMPARE(batch->conversionLogId, QString());
  QCOMPARE(batch->submitLogIds, QStringList({"SL-3", "SL-4"})); // 往返后次序不变
}

void TestVdbTransferStore::closeFlushesPendingWrites()
{
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  DataCatalog cat;
  QVERIFY(cat.open(dir.path(), nullptr));
  VdbTransferStore store;
  QString error;
  QVERIFY(openStoreForTest(store, &cat, &error));
  const QString id = store.add(sampleRecord());
  QVERIFY(!id.isEmpty());
  QVERIFY(store.flush());
  store.update(id, [](VdbTransferRecord &record) { record.stage = VdbTransferStage::Imported; });
  store.close();

  VdbTransferStore reopened;
  QVERIFY(openStoreForTest(reopened, &cat, &error));
  const VdbTransferRecord *record = reopened.find(id);
  QVERIFY(record);
  QCOMPARE(record->stage, VdbTransferStage::Imported);
}

QTEST_MAIN(TestVdbTransferStore)
#include "tst_vdbtransferstore.moc"
