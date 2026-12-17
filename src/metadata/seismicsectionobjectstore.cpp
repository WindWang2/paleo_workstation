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

bool runThroughStore(PaleoProjectStore *store,
                     const std::function<bool(QString *)> &writeFn,
                     QString *error) {
  const PaleoProjectStore::WriteResult res = store->enqueueWrite(
      [&writeFn]() -> PaleoProjectStore::WriteResult {
        QString err;
        if (writeFn(&err)) return {true, QString()};
        return {false, err};
      });
  if (!res.ok) {
    setError(error, res.error);
    return false;
  }
  return true;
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

bool ensureOpen(const QString &path, bool readOnly, QString *error) {
  if (path.isEmpty()) {
    setError(error, QStringLiteral("SeismicSectionObjectStore 缺少数据库路径"));
    return false;
  }
  QSqlDatabase db = MetaStore::openConnection(
      path, storeConnectionName(path, readOnly), error, readOnly, MetaStore::kUserVersion,
      [](QSqlDatabase &db, int, int, QString *err) { return ensureSchema(db, err); });
  return db.isValid();
}

} // namespace

SeismicSectionObjectStore::SeismicSectionObjectStore(const QString &metaSqlitePath,
                                                     PaleoProjectStore *projectStore)
    : m_dbPath(metaSqlitePath), m_store(projectStore) {}

bool SeismicSectionObjectStore::open(QString *error) {
  return ensureOpen(m_dbPath, m_readOnly, error);
}

void SeismicSectionObjectStore::rebind(const QString &metaSqlitePath, PaleoProjectStore *projectStore) {
  m_dbPath = metaSqlitePath;
  m_store = projectStore;
  m_readOnly = false;
}

bool SeismicSectionObjectStore::loadAll(paleo::seismicobj::SeismicSectionCollection *out,
                                        QString *error) const {
  if (!out) return false;
  out->sections.clear();
  if (m_dbPath.isEmpty()) {
    setError(error, QStringLiteral("SeismicSectionObjectStore 尚未绑定工程数据库"));
    return false;
  }
  const bool ro = m_readOnly;
  if (!ensureOpen(m_dbPath, ro, error)) return false;

  QSqlDatabase db = QSqlDatabase::database(storeConnectionName(m_dbPath, ro));
  QSqlQuery check(db);
  if (!check.exec(QStringLiteral(
          "SELECT name FROM sqlite_master WHERE type='table' AND name='seismic_section_objects'"))) {
    setError(error, check.lastError().text());
    return false;
  }
  if (!check.next()) {
    return true; // 只读打开尚未建表的旧库：视作空集合
  }

  QSqlQuery q(db);
  if (!q.exec(QStringLiteral(
          "SELECT id, name, payload, updated_utc FROM seismic_section_objects ORDER BY updated_utc DESC, id ASC"))) {
    setError(error, q.lastError().text());
    return false;
  }
  while (q.next()) {
    const QByteArray payload = q.value(2).toString().toUtf8();
    bool ok = false;
    auto obj = paleo::seismicobj::SeismicSectionObject::fromJson(payload, &ok);
    if (!ok) {
      setError(error, QStringLiteral("地震剖面对象 JSON 损坏（id=%1）").arg(q.value(0).toString()));
      return false;
    }
    if (obj.id.isEmpty()) obj.id = q.value(0).toString();
    if (obj.name.isEmpty()) obj.name = q.value(1).toString();
    if (obj.updatedUtc.isEmpty()) obj.updatedUtc = q.value(3).toString();
    out->sections.append(obj);
  }
  return true;
}

bool SeismicSectionObjectStore::saveSection(const paleo::seismicobj::SeismicSectionObject &section,
                                            QString *error) {
  if (m_readOnly) {
    setError(error, QStringLiteral("SeismicSectionObjectStore 只读（工程被其他实例锁定）"));
    return false;
  }
  if (!section.isValid()) {
    setError(error, QStringLiteral("地震剖面对象无效（缺少 id 或 name）"));
    return false;
  }
  const QByteArray payload = section.toJson();
  const QString nowUtc = section.updatedUtc.isEmpty()
      ? QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs)
      : section.updatedUtc;

  const auto writeFn = [&](QString *err) -> bool {
    if (!ensureOpen(m_dbPath, false, err)) return false;
    QSqlQuery q(QSqlDatabase::database(storeConnectionName(m_dbPath, false)));
    q.prepare(QStringLiteral(
        "INSERT OR REPLACE INTO seismic_section_objects (id, name, payload, updated_utc) "
        "VALUES (?, ?, ?, ?)"));
    q.addBindValue(section.id);
    q.addBindValue(section.name);
    q.addBindValue(QString::fromUtf8(payload));
    q.addBindValue(nowUtc);
    if (!q.exec()) {
      setError(err, q.lastError().text());
      return false;
    }
    return true;
  };

  if (m_store) return runThroughStore(m_store, writeFn, error);
  return writeFn(error);
}

bool SeismicSectionObjectStore::removeSection(const QString &sectionId, QString *error) {
  if (m_readOnly) {
    setError(error, QStringLiteral("SeismicSectionObjectStore 只读（工程被其他实例锁定）"));
    return false;
  }
  if (sectionId.isEmpty()) return true;

  const auto writeFn = [&](QString *err) -> bool {
    if (!ensureOpen(m_dbPath, false, err)) return false;
    QSqlQuery q(QSqlDatabase::database(storeConnectionName(m_dbPath, false)));
    q.prepare(QStringLiteral("DELETE FROM seismic_section_objects WHERE id = ?"));
    q.addBindValue(sectionId);
    if (!q.exec()) {
      setError(err, q.lastError().text());
      return false;
    }
    return true;
  };

  if (m_store) return runThroughStore(m_store, writeFn, error);
  return writeFn(error);
}

bool SeismicSectionObjectStore::saveAll(const paleo::seismicobj::SeismicSectionCollection &collection,
                                        QString *error) {
  if (m_readOnly) {
    setError(error, QStringLiteral("SeismicSectionObjectStore 只读（工程被其他实例锁定）"));
    return false;
  }
  const auto writeFn = [&](QString *err) -> bool {
    if (!ensureOpen(m_dbPath, false, err)) return false;
    QSqlDatabase db = QSqlDatabase::database(storeConnectionName(m_dbPath, false));
    if (!db.transaction()) {
      setError(err, db.lastError().text());
      return false;
    }
    QSqlQuery del(db);
    if (!del.exec(QStringLiteral("DELETE FROM seismic_section_objects"))) {
      setError(err, del.lastError().text());
      db.rollback();
      return false;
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
        setError(err, ins.lastError().text());
        db.rollback();
        return false;
      }
    }
    if (!db.commit()) {
      setError(err, db.lastError().text());
      db.rollback();
      return false;
    }
    return true;
  };

  if (m_store) return runThroughStore(m_store, writeFn, error);
  return writeFn(error);
}

} // namespace metadata
