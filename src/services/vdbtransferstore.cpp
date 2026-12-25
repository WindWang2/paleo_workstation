// 层：数据
#include "vdbtransferstore.h"
#include "../catalog/datacatalog.h"

#include "jsonsidecar.h"

#include <QDateTime>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QTimer>
#include <QUuid>

namespace paleo::vdb {
namespace {


paleo::VoidResult storeError(const QString &code, const QString &message, const QString &operation)
{
  return paleo::VoidResult::error(code, message,
                                  {{QStringLiteral("operation"), operation}});
}

bool settle(VdbTransferRecord &record)
{
  const VdbTransferStage previous = record.stage;
  if (record.direction == VdbDirection::Download) {
    if (record.stage == VdbTransferStage::Queued || record.stage == VdbTransferStage::Converting ||
        record.stage == VdbTransferStage::Downloading || record.stage == VdbTransferStage::Importing)
      record.stage = VdbTransferStage::Cancelled;
  } else if (record.direction == VdbDirection::Upload) {
    if (record.stage == VdbTransferStage::Uploading)
      record.stage = VdbTransferStage::PendingUpload;
    // 提交中而没有日志号，才无法确认平台是否收到（设计 §7）。手里有日志号就是已受理的证据：保持
    // 原阶段，重试时按日志号重新轮询。
    else if (record.stage == VdbTransferStage::Submitting && record.conversionLogId.isEmpty() &&
             record.submitLogIds.isEmpty())
      record.stage = VdbTransferStage::NeedsReview;
  }
  if (record.stage == previous) return false;
  record.updated = QDateTime::currentDateTimeUtc();
  return true;
}

} // namespace

VdbTransferStore::VdbTransferStore(QObject *parent)
  : QObject(parent), m_writeTimer(new QTimer(this))
{
  m_writeTimer->setSingleShot(true);
  m_writeTimer->setInterval(0);
  connect(m_writeTimer, &QTimer::timeout, this, [this] { writeNow(); });
}

VdbTransferStore::~VdbTransferStore()
{
  close();
}

paleo::VoidResult VdbTransferStore::open(DataCatalog *catalog)
{
  close();
  if (m_dirty)
    return storeError(QStringLiteral("vdb_store_conflict"),
                      QStringLiteral("VDB transfer store has pending writes that could not be saved"),
                      QStringLiteral("open")); // 旧工程唯一副本仍在内存里；不清空、不换路径
  m_records.clear();
  m_path.clear();
  m_needsBackup = false;
  if (!catalog || !catalog->isOpen())
    return storeError(QStringLiteral("catalog_not_open"),
                      QStringLiteral("VDB transfer store requires an open catalog"),
                      QStringLiteral("open"));
  m_path = dataopsSidecarPath(catalog, QStringLiteral("vdb_transfers.json"));
  if (m_path.isEmpty())
    return storeError(QStringLiteral("vdb_store_unavailable"),
                      QStringLiteral("VDB transfer store cannot resolve the project sidecar path"),
                      QStringLiteral("open"));
  m_open = true;

  bool readable = true;
  const QJsonDocument doc = readJsonFile(m_path, "vdb transfers", &readable);
  if (!readable) {
    m_needsBackup = true;
    return paleo::VoidResult::ok(paleo::Unit{});
  }
  if (doc.isNull() && !QFileInfo::exists(m_path)) return paleo::VoidResult::ok(paleo::Unit{});
  if (!doc.isObject()) {
    qWarning() << "vdb transfers corrupt root, expected object:" << m_path;
    m_needsBackup = true;
    return paleo::VoidResult::ok(paleo::Unit{});
  }
  const QJsonValue recordsValue = doc.object().value(QStringLiteral("records"));
  if (!recordsValue.isArray()) {
    qWarning() << "vdb transfers corrupt root, missing records array:" << m_path;
    m_needsBackup = true;
    return paleo::VoidResult::ok(paleo::Unit{});
  }

  const QJsonArray array = recordsValue.toArray();
  m_records.reserve(array.size());
  QSet<QString> ids;
  for (const QJsonValue &value : array) {
    if (!value.isObject()) {
      qWarning() << "vdb transfers corrupt record, expected object:" << m_path;
      m_needsBackup = true;
      continue;
    }
    bool ok = false;
    const VdbTransferRecord record = vdbTransferFromJson(value.toObject(), &ok);
    if (!ok) {
      qWarning() << "vdb transfers unknown enum in record:" << m_path;
      m_needsBackup = true;
      continue;
    }
    if (record.id.isEmpty()) {
      qWarning() << "vdb transfers corrupt record, missing id:" << m_path;
      m_needsBackup = true;
      continue;
    }
    if (ids.contains(record.id)) {
      qWarning() << "vdb transfers duplicate id, skipped:" << record.id << m_path;
      m_needsBackup = true;
      continue;
    }
    ids.insert(record.id);
    m_records.append(record);
  }

  bool changed = false;
  for (VdbTransferRecord &record : m_records) changed = settle(record) || changed;
  if (changed) {
    m_dirty = true;
    scheduleWrite();
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

void VdbTransferStore::close()
{
  if (m_writeTimer->isActive()) m_writeTimer->stop();
  if (m_dirty && !writeNow()) {
    qWarning() << "vdb transfers close failed, pending writes kept in memory:" << m_path;
    return; // 仍保持 open，调用者可 flush/重试；open() 会看到 dirty 并拒绝清空
  }
  m_open = false;
}

bool VdbTransferStore::isOpen() const
{
  return m_open;
}

QString VdbTransferStore::add(VdbTransferRecord record)
{
  if (!m_open) {
    qWarning() << "vdb transfers add called while closed";
    return QString();
  }
  record.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
  record.created = QDateTime::currentDateTimeUtc();
  record.updated = record.created;
  m_records.append(record);
  m_dirty = true;
  scheduleWrite();
  emit changed();
  return record.id;
}

const VdbTransferRecord *VdbTransferStore::find(const QString &id) const
{
  for (const VdbTransferRecord &record : m_records)
    if (record.id == id) return &record;
  return nullptr;
}

void VdbTransferStore::update(const QString &id,
                              const std::function<void(VdbTransferRecord &)> &change)
{
  if (!m_open) {
    qWarning() << "vdb transfers update called while closed";
    return;
  }
  if (!change) {
    qWarning() << "vdb transfers update empty callback:" << id;
    return;
  }
  for (VdbTransferRecord &record : m_records) {
    if (record.id != id) continue;
    const QString originalId = record.id;
    change(record);
    if (record.id != originalId) {
      qWarning() << "vdb transfer record id is immutable:" << id;
      record.id = originalId;
    }
    record.updated = QDateTime::currentDateTimeUtc();
    m_dirty = true;
    scheduleWrite();
    emit changed();
    return;
  }
  qWarning() << "vdb transfers update missing id:" << id;
}

QVector<VdbTransferRecord> VdbTransferStore::records() const
{
  return m_records;
}

bool VdbTransferStore::flush()
{
  return m_open && writeNow();
}

void VdbTransferStore::scheduleWrite()
{
  if (!m_open || !m_dirty || m_writeTimer->isActive()) return;
  m_writeTimer->start(0);
}

bool VdbTransferStore::backupCorruptFile()
{
  if (!m_needsBackup) return true;
  if (QFileInfo::exists(m_path)) {
    const QString backup = m_path + QStringLiteral(".corrupt-") +
                           QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddHHmmsszzz"));
    if (!QFile::copy(m_path, backup)) {
      qWarning() << "vdb transfers corrupt backup failed, refusing to overwrite:" << backup;
      return false;
    }
    qInfo() << "vdb transfers corrupt file preserved as" << backup;
  }
  m_needsBackup = false;
  return true;
}

bool VdbTransferStore::writeNow()
{
  if (m_writeTimer->isActive()) m_writeTimer->stop();
  if (!m_dirty) return true;
  if (m_path.isEmpty()) {
    qWarning() << "vdb transfers write has no path";
    return false;
  }
  if (!backupCorruptFile()) return false;

  QJsonObject root;
  QJsonArray records;
  for (const VdbTransferRecord &record : m_records) records.append(vdbTransferToJson(record));
  root.insert(QStringLiteral("records"), records);
  if (!writeJsonFile(m_path, QJsonDocument(root), "vdb transfers")) return false;
  m_dirty = false;
  return true;
}

} // namespace paleo::vdb
