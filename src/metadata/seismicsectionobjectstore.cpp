// 层：数据
#include "seismicsectionobjectstore.h"

#include "metastore.h"
#include "paleoprojectstore.h"
#include "storeerrors_internal.h"

#include <QDateTime>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QVariant>

#include <functional>

namespace metadata {
namespace {

using paleo::store_detail::setError;

paleo::VoidResult okUnit() { return paleo::VoidResult::ok({}); }

paleo::VoidResult runThroughStore(PaleoProjectStore *store,
                                  const std::function<paleo::VoidResult()> &writeFn) {
  QString errCode;
  const PaleoProjectStore::WriteResult res = store->enqueueWrite(
      [&writeFn, &errCode]() -> PaleoProjectStore::WriteResult {
        const auto inner = writeFn();
        if (inner) return {true, QString()};
        errCode = inner.code();
        return {false, inner.message()};
      });
  if (!res.ok) {
    return paleo::VoidResult::error(
        errCode.isEmpty() ? QStringLiteral("seismic.store.write_failed") : errCode,
        res.error);
  }
  return okUnit();
}

QString storeConnectionName(const QString &path, bool readOnly) {
  return QStringLiteral("paleo_seissecobj_") + QString::number(qHash(path)) +
         (readOnly ? QStringLiteral("_ro") : QString());
}

bool ensureSchema(QSqlDatabase &db, QString *error) {
  QSqlQuery schema(db);
  if (!schema.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS seismic_section_objects ("
          "id TEXT PRIMARY KEY, "
          "name TEXT NOT NULL, "
          "payload TEXT NOT NULL, "
          "updated_utc TEXT NOT NULL)"))) {
    setError(error, schema.lastError().text());
    return false;
  }
  return true;
}

paleo::VoidResult ensureOpen(const QString &path, bool readOnly) {
  if (path.isEmpty()) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.store.missing_path"),
        QStringLiteral("SeismicSectionObjectStore 缺少数据库路径"));
  }
  QString err;
  QSqlDatabase db = MetaStore::openConnection(
      path, storeConnectionName(path, readOnly), &err, readOnly, MetaStore::kUserVersion,
      [](QSqlDatabase &db, int, int, QString *schemaErr) { return ensureSchema(db, schemaErr); });
  if (!db.isValid()) {
    return paleo::VoidResult::error(QStringLiteral("seismic.store.open_failed"), err);
  }
  return okUnit();
}

} // namespace

SeismicSectionObjectStore::SeismicSectionObjectStore(const QString &metaSqlitePath,
                                                     PaleoProjectStore *projectStore)
    : m_dbPath(metaSqlitePath), m_store(projectStore) {}

paleo::VoidResult SeismicSectionObjectStore::open() {
  return ensureOpen(m_dbPath, m_readOnly);
}

void SeismicSectionObjectStore::rebind(const QString &metaSqlitePath, PaleoProjectStore *projectStore) {
  m_dbPath = metaSqlitePath;
  m_store = projectStore;
  m_readOnly = false;
}

paleo::Result<paleo::seismicobj::SeismicSectionCollection> SeismicSectionObjectStore::loadAll() const {
  using LoadResult = paleo::Result<paleo::seismicobj::SeismicSectionCollection>;
  if (m_dbPath.isEmpty()) {
    return LoadResult::error(
        QStringLiteral("seismic.store.not_bound"),
        QStringLiteral("SeismicSectionObjectStore 尚未绑定工程数据库"));
  }
  const bool ro = m_readOnly;
  const auto opened = ensureOpen(m_dbPath, ro);
  if (!opened) {
    return LoadResult::error(opened.code(), opened.message(), opened.context());
  }

  QSqlDatabase db = QSqlDatabase::database(storeConnectionName(m_dbPath, ro));
  QSqlQuery check(db);
  if (!check.exec(QStringLiteral(
          "SELECT name FROM sqlite_master WHERE type='table' AND name='seismic_section_objects'"))) {
    return LoadResult::error(QStringLiteral("seismic.store.sql_failed"), check.lastError().text());
  }
  paleo::seismicobj::SeismicSectionCollection out;
  if (!check.next()) {
    return LoadResult::ok(std::move(out)); // 只读打开尚未建表的旧库：视作空集合
  }

  QSqlQuery q(db);
  if (!q.exec(QStringLiteral(
          "SELECT id, name, payload, updated_utc FROM seismic_section_objects ORDER BY updated_utc DESC, id ASC"))) {
    return LoadResult::error(QStringLiteral("seismic.store.sql_failed"), q.lastError().text());
  }
  while (q.next()) {
    const QByteArray payload = q.value(2).toString().toUtf8();
    bool ok = false;
    auto obj = paleo::seismicobj::SeismicSectionObject::fromJson(payload, &ok);
    if (!ok) {
      return LoadResult::error(
          QStringLiteral("seismic.store.corrupt_json"),
          QStringLiteral("地震剖面对象 JSON 损坏（id=%1）").arg(q.value(0).toString()));
    }
    if (obj.id.isEmpty()) obj.id = q.value(0).toString();
    if (obj.name.isEmpty()) obj.name = q.value(1).toString();
    if (obj.updatedUtc.isEmpty()) obj.updatedUtc = q.value(3).toString();
    out.sections.append(obj);
  }
  return LoadResult::ok(std::move(out));
}

paleo::VoidResult SeismicSectionObjectStore::saveSection(
    const paleo::seismicobj::SeismicSectionObject &section) {
  if (m_readOnly) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.store.read_only"),
        QStringLiteral("SeismicSectionObjectStore 只读（工程被其他实例锁定）"));
  }
  if (!section.isValid()) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.store.invalid_section"),
        QStringLiteral("地震剖面对象无效（缺少 id 或 name）"));
  }
  const QByteArray payload = section.toJson();
  const QString nowUtc = section.updatedUtc.isEmpty()
      ? QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)
      : section.updatedUtc;

  const auto writeFn = [&]() -> paleo::VoidResult {
    const auto opened = ensureOpen(m_dbPath, false);
    if (!opened) return opened;
    QSqlQuery q(QSqlDatabase::database(storeConnectionName(m_dbPath, false)));
    q.prepare(QStringLiteral(
        "INSERT OR REPLACE INTO seismic_section_objects (id, name, payload, updated_utc) "
        "VALUES (?, ?, ?, ?)"));
    q.addBindValue(section.id);
    q.addBindValue(section.name);
    q.addBindValue(QString::fromUtf8(payload));
    q.addBindValue(nowUtc);
    if (!q.exec()) {
      return paleo::VoidResult::error(QStringLiteral("seismic.store.sql_failed"), q.lastError().text());
    }
    return okUnit();
  };

  if (m_store) return runThroughStore(m_store, writeFn);
  return writeFn();
}

paleo::VoidResult SeismicSectionObjectStore::removeSection(const QString &sectionId) {
  if (m_readOnly) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.store.read_only"),
        QStringLiteral("SeismicSectionObjectStore 只读（工程被其他实例锁定）"));
  }
  if (sectionId.isEmpty()) return okUnit();

  const auto writeFn = [&]() -> paleo::VoidResult {
    const auto opened = ensureOpen(m_dbPath, false);
    if (!opened) return opened;
    QSqlQuery q(QSqlDatabase::database(storeConnectionName(m_dbPath, false)));
    q.prepare(QStringLiteral("DELETE FROM seismic_section_objects WHERE id = ?"));
    q.addBindValue(sectionId);
    if (!q.exec()) {
      return paleo::VoidResult::error(QStringLiteral("seismic.store.sql_failed"), q.lastError().text());
    }
    return okUnit();
  };

  if (m_store) return runThroughStore(m_store, writeFn);
  return writeFn();
}

paleo::VoidResult SeismicSectionObjectStore::saveAll(
    const paleo::seismicobj::SeismicSectionCollection &collection) {
  if (m_readOnly) {
    return paleo::VoidResult::error(
        QStringLiteral("seismic.store.read_only"),
        QStringLiteral("SeismicSectionObjectStore 只读（工程被其他实例锁定）"));
  }
  const auto writeFn = [&]() -> paleo::VoidResult {
    const auto opened = ensureOpen(m_dbPath, false);
    if (!opened) return opened;
    QSqlDatabase db = QSqlDatabase::database(storeConnectionName(m_dbPath, false));
    if (!db.transaction()) {
      return paleo::VoidResult::error(QStringLiteral("seismic.store.sql_failed"), db.lastError().text());
    }
    QSqlQuery del(db);
    if (!del.exec(QStringLiteral("DELETE FROM seismic_section_objects"))) {
      const QString msg = del.lastError().text();
      db.rollback();
      return paleo::VoidResult::error(QStringLiteral("seismic.store.sql_failed"), msg);
    }
    for (const auto &sec : collection.sections) {
      if (!sec.isValid()) continue;
      QSqlQuery ins(db);
      ins.prepare(QStringLiteral(
          "INSERT INTO seismic_section_objects (id, name, payload, updated_utc) "
          "VALUES (?, ?, ?, ?)"));
      ins.addBindValue(sec.id);
      ins.addBindValue(sec.name);
      ins.addBindValue(QString::fromUtf8(sec.toJson()));
      ins.addBindValue(sec.updatedUtc.isEmpty()
                           ? QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)
                           : sec.updatedUtc);
      if (!ins.exec()) {
        const QString msg = ins.lastError().text();
        db.rollback();
        return paleo::VoidResult::error(QStringLiteral("seismic.store.sql_failed"), msg);
      }
    }
    if (!db.commit()) {
      const QString msg = db.lastError().text();
      db.rollback();
      return paleo::VoidResult::error(QStringLiteral("seismic.store.sql_failed"), msg);
    }
    return okUnit();
  };

  if (m_store) return runThroughStore(m_store, writeFn);
  return writeFn();
}

} // namespace metadata
