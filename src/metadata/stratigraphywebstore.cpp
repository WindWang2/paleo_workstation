// 层：数据
#include "stratigraphywebstore.h"
#include "metastore.h"
#include "paleoprojectstore.h"
#include "storeerrors_internal.h"

#include <QDateTime>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QThread>

namespace metadata {
namespace {

using paleo::store_detail::setError;

QString connectionName(const QString &path, bool readOnly) {
  return QStringLiteral("paleo_stratigraphy_web_") + QString::number(qHash(path)) +
         (readOnly ? QStringLiteral("_ro") : QString()) +
         QStringLiteral("_") + QString::number(reinterpret_cast<quintptr>(QThread::currentThread()));
}

bool ensureSchema(QSqlDatabase &db, QString *error) {
  QSqlQuery query(db);
  if (!query.exec(QStringLiteral(
          "CREATE TABLE IF NOT EXISTS stratigraphy_web_results ("
          "interpretation_id TEXT NOT NULL, "
          "revision TEXT NOT NULL, "
          "payload BLOB NOT NULL, "
          "digest TEXT NOT NULL, "
          "version INTEGER NOT NULL, "
          "updated_utc TEXT NOT NULL, "
          "PRIMARY KEY(interpretation_id, revision))"))) {
    setError(error, query.lastError().text());
    return false;
  }
  return true;
}

bool ensureOpen(const QString &path, bool readOnly, QString *error) {
  const QSqlDatabase db = MetaStore::openConnection(
      path, connectionName(path, readOnly), error, readOnly, MetaStore::kUserVersion,
      [](QSqlDatabase &database, int, int, QString *detail) {
        return ensureSchema(database, detail);
      });
  return db.isValid();
}

} // namespace

StratigraphyWebStore::StratigraphyWebStore(const QString &metaSqlitePath,
                                           PaleoProjectStore *projectStore)
    : m_dbPath(metaSqlitePath), m_store(projectStore) {}

bool StratigraphyWebStore::open(QString *error) {
  if (m_dbPath.isEmpty()) {
    setError(error, QStringLiteral("StratigraphyWebStore 未绑定工程库路径"));
    return false;
  }
  return ensureOpen(m_dbPath, m_readOnly, error);
}

void StratigraphyWebStore::rebind(const QString &metaSqlitePath,
                                  PaleoProjectStore *projectStore) {
  m_dbPath = metaSqlitePath;
  m_store = projectStore;
}

bool StratigraphyWebStore::save(const QString &interpretationId,
                                const QString &revision,
                                const QJsonObject &payload, int expectedVersion,
                                StratigraphyWebRecord &out, QString *error) {
  out = {};
  if (m_readOnly) {
    setError(error, QStringLiteral("StratigraphyWebStore 只读"));
    return false;
  }
  if (interpretationId.isEmpty() || revision.isEmpty() || payload.isEmpty() ||
      expectedVersion < 0) {
    setError(error, QStringLiteral("地层对比扩展结果参数无效"));
    return false;
  }
  const QByteArray bytes = QJsonDocument(payload).toJson(QJsonDocument::Compact);
  const QString digest = QString::fromLatin1(
      QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());

  const auto write = [&](QString *detail) -> bool {
    if (!ensureOpen(m_dbPath, false, detail))
      return false;
    QSqlDatabase db = QSqlDatabase::database(connectionName(m_dbPath, false));
    if (!db.transaction()) {
      setError(detail, db.lastError().text());
      return false;
    }
    bool committed = false;
    const auto rollback = qScopeGuard([&] {
      if (!committed)
        db.rollback();
    });
    QSqlQuery current(db);
    current.prepare(QStringLiteral(
        "SELECT version FROM stratigraphy_web_results "
        "WHERE interpretation_id = ? AND revision = ?"));
    current.addBindValue(interpretationId);
    current.addBindValue(revision);
    if (!current.exec()) {
      setError(detail, current.lastError().text());
      return false;
    }
    int version = 0;
    if (current.next())
      version = current.value(0).toInt();
    if (version != expectedVersion) {
      setError(detail, QStringLiteral("地层对比扩展结果版本冲突：期望 %1，实际 %2")
                          .arg(expectedVersion).arg(version));
      return false;
    }
    const int nextVersion = version + 1;
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs);
    QSqlQuery query(db);
    query.prepare(QStringLiteral(
        "INSERT OR REPLACE INTO stratigraphy_web_results "
        "(interpretation_id, revision, payload, digest, version, updated_utc) "
        "VALUES (?, ?, ?, ?, ?, ?)"));
    query.addBindValue(interpretationId);
    query.addBindValue(revision);
    query.addBindValue(bytes);
    query.addBindValue(digest);
    query.addBindValue(nextVersion);
    query.addBindValue(now);
    if (!query.exec()) {
      setError(detail, query.lastError().text());
      return false;
    }
    if (!db.commit()) {
      setError(detail, db.lastError().text());
      return false;
    }
    committed = true;
    out = {interpretationId, revision, payload, digest, nextVersion, now};
    return true;
  };

  if (m_store) {
    QString detail;
    const auto result = m_store->enqueueWrite([&]() -> PaleoProjectStore::WriteResult {
      return write(&detail) ? PaleoProjectStore::WriteResult{true, QString()}
                            : PaleoProjectStore::WriteResult{false, detail};
    });
    if (!result.ok)
      setError(error, result.error);
    return result.ok;
  }
  return write(error);
}

StratigraphyWebRecord StratigraphyWebStore::load(const QString &interpretationId,
                                                 const QString &revision,
                                                 QString *error) const {
  if (interpretationId.isEmpty() || revision.isEmpty()) {
    setError(error, QStringLiteral("地层对比扩展结果查询参数无效"));
    return {};
  }
  if (!ensureOpen(m_dbPath, m_readOnly, error))
    return {};
  QSqlQuery query(QSqlDatabase::database(connectionName(m_dbPath, m_readOnly)));
  query.prepare(QStringLiteral(
      "SELECT payload, digest, version, updated_utc FROM stratigraphy_web_results "
      "WHERE interpretation_id = ? AND revision = ?"));
  query.addBindValue(interpretationId);
  query.addBindValue(revision);
  if (!query.exec()) {
    setError(error, query.lastError().text());
    return {};
  }
  if (!query.next())
    return {};
  const QByteArray bytes = query.value(0).toByteArray();
  const QString digest = query.value(1).toString();
  const QString actual = QString::fromLatin1(
      QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
  if (actual != digest) {
    setError(error, QStringLiteral("地层对比扩展结果完整性校验失败"));
    return {};
  }
  QJsonParseError parseError{};
  const auto document = QJsonDocument::fromJson(bytes, &parseError);
  if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
    setError(error, QStringLiteral("地层对比扩展结果 JSON 无效：%1")
                        .arg(parseError.errorString()));
    return {};
  }
  return {interpretationId, revision, document.object(), digest,
          query.value(2).toInt(), query.value(3).toString()};
}

} // namespace metadata
