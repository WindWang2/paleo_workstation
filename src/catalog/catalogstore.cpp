// 层：数据
#include "catalogstore.h"
#include "catalogstore_internal.h"

#include "../metadata/atomicfile.h"
#include "../metadata/metastore.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>

// catalogstore 主 TU（方向 99 拆分后）：openProject 编排（建库/JSON 迁移/
// 既有库打开）、损坏恢复链（.bak 轮读/JSON 兜底/主库隔离重写）。连接/
// DDL/事务在 _schema TU，CRUD 写在 _crud TU，JSON 编解码与四表装载在
// _json TU；共享助手见 catalogstore_internal.h（paleo::catalog_detail）。

namespace
{
using paleo::store_detail::setError;
using paleo::catalog_detail::applyWritablePragmas;
using paleo::catalog_detail::catalogConnectionName;
using paleo::catalog_detail::execScript;
using paleo::catalog_detail::ensureVersionNumberUniqueIndex;
using paleo::catalog_detail::forgetConnection;
using paleo::catalog_detail::kCatalogUserVersion;
using paleo::catalog_detail::kSchemaSql;
using paleo::catalog_detail::loadTables;


  bool readEpoch(QSqlDatabase &db, int *epoch, QString *error)
  {
    *epoch = 1; // 缺表 / 缺键 = 1，与缺 JSON schema_version 同口径
    QSqlQuery exists(db);
    if (!exists.exec(QStringLiteral(
            "SELECT 1 FROM sqlite_master WHERE type='table' AND name='catalog_meta'")))
    {
      setError(error, exists.lastError().text());
      return false;
    }
    if (!exists.next())
      return true;
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral(
            "SELECT value FROM catalog_meta WHERE key='schema_epoch'")))
    {
      setError(error, q.lastError().text());
      return false;
    }
    if (!q.next())
      return true;
    bool ok = false;
    const int v = q.value(0).toString().toInt(&ok);
    *epoch = (ok && v > 0) ? v : 1;
    return true;
  }

  bool integrityOk(QSqlDatabase &db, QString *detail)
  {
    QSqlQuery q(db);
    if (!q.exec(QStringLiteral("PRAGMA integrity_check")))
    {
      setError(detail, q.lastError().text().isEmpty() ? QStringLiteral("integrity_check failed")
                                                      : q.lastError().text());
      return false;
    }
    bool any = false;
    while (q.next())
    {
      any = true;
      const QString row = q.value(0).toString();
      if (row.compare(QStringLiteral("ok"), Qt::CaseInsensitive) != 0)
      {
        setError(detail, row.isEmpty() ? QStringLiteral("integrity_check failed") : row);
        return false;
      }
    }
    if (!any)
    {
      setError(detail, QStringLiteral("integrity_check failed"));
      return false;
    }
    return true;
  }

  // #79：只在 integrity 已通过、连接已关闭之后调用。损坏主文件不得进 .bak。
  bool rotateFiles(const QString &primary, int keep, QString *error)
  {
    if (!QFile::exists(primary))
      return true;
    const QString bak = primary + QStringLiteral(".bak");
    keep = qBound(1, keep, 9);
    if (keep == 1)
    {
      for (int g = 2; g <= 9; ++g)
        QFile::remove(bak + QStringLiteral(".%1").arg(g));
    }
    else
    {
      QFile::remove(bak + QStringLiteral(".%1").arg(keep));
      for (int gen = keep - 1; gen >= 2; --gen)
      {
        const QString src = bak + QStringLiteral(".%1").arg(gen);
        // #859：任一代移位失败即停止轮转——继续会让新备份盖掉尚未移走的旧代。
        if (QFile::exists(src) && !paleoReplaceFile(src, bak + QStringLiteral(".%1").arg(gen + 1)))
        {
          setError(error, QStringLiteral("cannot rotate backup %1").arg(src));
          return false;
        }
      }
      if (QFile::exists(bak) && !paleoReplaceFile(bak, bak + QStringLiteral(".2")))
      {
        setError(error, QStringLiteral("cannot rotate backup %1").arg(bak));
        return false;
      }
    }
    const QString bakTmp = bak + QStringLiteral(".tmp");
    QFile::remove(bakTmp);
    if (!QFile::copy(primary, bakTmp))
    {
      setError(error, QStringLiteral("cannot copy %1 to backup tmp %2").arg(primary, bakTmp));
      return false;
    }
    if (!paleoReplaceFile(bakTmp, bak))
    {
      QFile::remove(bakTmp);
      setError(error, QStringLiteral("cannot rotate %1 to %2").arg(primary, bak));
      return false;
    }
    return true;
  }

  void removeSqliteFamily(const QString &path)
  {
    QFile::remove(path);
    QFile::remove(path + QStringLiteral("-wal"));
    QFile::remove(path + QStringLiteral("-shm"));
  }

  // 连接已关。内容 fsync 失败则调用方不得用这份文件替换主库。
  bool fsyncClosedFile(const QString &path, QString *error)
  {
    QFile file(path);
    if (!file.open(QIODevice::ReadWrite))
    {
      setError(error, QStringLiteral("cannot open %1 for fsync: %2").arg(path, file.errorString()));
      return false;
    }
    if (!paleoSyncFile(file))
    {
      setError(error, QStringLiteral("cannot fsync %1").arg(path));
      return false;
    }
    return true;
  }

  QString quarantineDest(const QString &src, const QString &primary, const QString &stamp)
  {
    if (src.endsWith(QStringLiteral("-wal")))
      return primary + QStringLiteral("-wal.corrupt-") + stamp;
    if (src.endsWith(QStringLiteral("-shm")))
      return primary + QStringLiteral("-shm.corrupt-") + stamp;
    return primary + QStringLiteral(".corrupt-") + stamp;
  }

  // 失败的 replaceAll 回滚后：表已在（attachWritable 建的），catalog_revision
  // 没有，entities 是空的。合法空目录（createEmpty）一定写下 revision，
  // 不得当成这种空壳。sqlite_master / revision 查询失败 → false。
  // 没有 meta 表、已有 revision、或没有 entities 表 → *shell = false。
  bool failedRewriteShell(QSqlDatabase &db, bool *shell, QString *error)
  {
    *shell = false;
    QSqlQuery meta(db);
    if (!meta.exec(QStringLiteral(
            "SELECT 1 FROM sqlite_master WHERE type='table' AND name='catalog_meta'")))
    {
      setError(error, meta.lastError().text());
      return false;
    }
    if (!meta.next())
      return true;
    QSqlQuery rev(db);
    if (!rev.exec(QStringLiteral(
            "SELECT 1 FROM catalog_meta WHERE key='catalog_revision'")))
    {
      setError(error, rev.lastError().text());
      return false;
    }
    if (rev.next())
      return true;
    QSqlQuery n(db);
    if (!n.exec(QStringLiteral("SELECT COUNT(*) FROM entities")) || !n.next())
      return true; // 缺 entities 表不是这条空壳
    *shell = n.value(0).toInt() == 0;
    return true;
  }

  enum class JsonRead
  {
    Ok,
    Unsupported,
    Corrupt
  };

  JsonRead readJsonFile(const QString &path, CatalogStore::Tables *out, QString *error,
                        QString *parseDetail)
  {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
    {
      const QString why = f.errorString();
      if (parseDetail)
        *parseDetail = why;
      setError(error, QStringLiteral("cannot open catalog %1").arg(path));
      return JsonRead::Corrupt;
    }
    constexpr qint64 kMaxCatalogJsonBytes = 64 * 1024 * 1024;
    const QByteArray raw = f.read(kMaxCatalogJsonBytes + 1);
    if (raw.size() > kMaxCatalogJsonBytes)
    {
      const QString why = QStringLiteral("catalog json exceeds %1 bytes").arg(kMaxCatalogJsonBytes);
      if (parseDetail)
        *parseDetail = why;
      setError(error, why);
      return JsonRead::Corrupt;
    }
    QJsonParseError pe;
    const QJsonDocument doc = QJsonDocument::fromJson(raw, &pe);
    if (pe.error != QJsonParseError::NoError || !doc.isObject())
    {
      if (parseDetail)
        *parseDetail = pe.errorString();
      setError(error, pe.errorString());
      return JsonRead::Corrupt;
    }
    QString ferr;
    bool unsupported = false;
    if (!CatalogStore::fromJson(doc.object(), out, &ferr, &unsupported))
    {
      setError(error, ferr);
      if (parseDetail)
        *parseDetail = ferr;
      if (unsupported) // PW-077：结构化标志，不匹配错误文本
        return JsonRead::Unsupported;
      return JsonRead::Corrupt;
    }
    return JsonRead::Ok;
  }

  QString migratedDest(const QString &jsonPath)
  {
    const QString base = jsonPath + QStringLiteral(".migrated");
    if (!QFileInfo::exists(base))
      return base;
    for (int i = 2; i < 100; ++i)
    {
      const QString alt = jsonPath + QStringLiteral(".migrated.%1").arg(i);
      if (!QFileInfo::exists(alt))
        return alt;
    }
    return jsonPath + QStringLiteral(".migrated-") +
           QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddTHHmmsszzzZ"));
  }

  // H2：「sqlite 文件在」≠「权威库在」。migrateFromJson（attachWritable 建库后
  // replaceAll 才 renameAside(json)）的崩溃窗口会留下零长/无表 sqlite。把它
  // 当权威空库放行，JSON/.bak 恢复链就永远不可达——工程以空目录成功打开，
  // 真实数据退化成盘上孤儿文件。rewritePrimary 改为先写旁路，提交并 fsync
  // 之后才替换主库；失败删旁路，不再把「有 entities 表的空库」留在主路径。
  // 开库前先探一次 sqlite_master（只读、不建表、不写 pragma）。
  // 只有 SchemaLess 改判：探不动（坏头/锁/WAL 只读不可读）时不夺权，
  // 照旧交给 openExisting 的可写连接与它既有的 recover 链——只读探针不得
  // 把「可写连接本可恢复的库」误判成坏库。有 revision 的合法空目录仍是
  // Usable（零行不是损坏）；无 revision 的失败写回空壳在 openExisting 里
  // 拒绝轮转，不在这里改判。
  // Foreign（有表但不是完整 catalog 表族，含半建库/误放异库）同样不夺权为
  // 权威库：不得在异构库上补表打开，openProject 直接走 recover 链。
  enum class SqliteProbe
  {
    Missing,    // 文件不在
    Usable,     // catalog 四表族 + catalog_meta 齐备——权威
    SchemaLess, // 能打开且 sqlite_master 可读，但零表
    Foreign,    // 有表但缺 catalog 必需表（异库/DDL 中途崩溃的半建库）
    Unreadable  // 打不开/读不出（坏头、锁）
  };

  SqliteProbe probeSqlite(const QString &path, const QString &connectionName)
  {
    if (!QFileInfo::exists(path))
      return SqliteProbe::Missing;
    SqliteProbe probe = SqliteProbe::Unreadable;
    {
      QSqlDatabase db = MetaStore::openConnection(path, connectionName, nullptr, true,
                                                  kCatalogUserVersion);
      if (db.isValid() && db.isOpen())
      {
        QSqlQuery q(db);
        const bool countOk =
            q.exec(QStringLiteral("SELECT COUNT(*) FROM sqlite_master WHERE type='table' AND "
                                  "name IN ('entities','assets','versions','entity_asset_links','catalog_meta')")) &&
            q.next();
        if (!countOk)
          probe = SqliteProbe::Unreadable; // 坏头等：sqlite_master 本身读不出
        else if (q.value(0).toInt() == 5)
          probe = SqliteProbe::Usable;
        else
        {
          // 有表但不是 catalog 表族：按读不出处理（不得当空库覆盖/补表打开）。
          QSqlQuery any(db);
          probe = (any.exec(QStringLiteral("SELECT 1 FROM sqlite_master WHERE type='table'")) &&
                   !any.next())
                      ? SqliteProbe::SchemaLess
                      : SqliteProbe::Foreign;
        }
      }
    }
    forgetConnection(connectionName);
    return probe;
  }

  // 「无表主库」/空壳主库时决定能否安全建空库：有 .bak 代、仍在原位的
  // catalog.json（待迁移的权威数据）或 json.migrated 说明数据可能还在恢复源
  // 里，必须先走 recover；一样都没有才按崩溃残留重建空工程。
  bool anyRecoverySource(const QString &sqlitePath, const QString &jsonPath)
  {
    for (int gen = 1; gen <= 9; ++gen)
    {
      const QString candidate = gen == 1 ? sqlitePath + QStringLiteral(".bak")
                                         : sqlitePath + QStringLiteral(".bak.%1").arg(gen);
      if (QFileInfo::exists(candidate))
        return true;
    }
    return QFileInfo::exists(jsonPath) || QFileInfo::exists(jsonPath + QStringLiteral(".migrated"));
  }

  // Foreign 库能否按崩溃残留重建：只含 catalog 表族（含建表脚本中途崩溃留下的
  // 半建库）且所有表都为空——没有可丢的数据。混入异表或有任何行一律 false
  // （异库/误放的库不得覆盖）。
  bool foreignIsEmptyCatalogShell(const QString &path, const QString &connectionName)
  {
    bool emptyCatalog = false;
    {
      QSqlDatabase db = MetaStore::openConnection(path, connectionName, nullptr, true,
                                                  kCatalogUserVersion);
      if (db.isValid() && db.isOpen())
      {
        QSqlQuery tables(db);
        if (tables.exec(QStringLiteral(
                "SELECT name FROM sqlite_master WHERE type='table' AND name NOT LIKE 'sqlite_%'")))
        {
          emptyCatalog = true;
          while (tables.next())
          {
            const QString name = tables.value(0).toString();
            const bool known = name == QLatin1String("entities") ||
                               name == QLatin1String("assets") ||
                               name == QLatin1String("versions") ||
                               name == QLatin1String("entity_asset_links") ||
                               name == QLatin1String("catalog_meta") ||
                               name == QLatin1String("paleo_operation_publications") ||
                               name == QLatin1String("paleo_publication_meta");
            if (!known)
            {
              emptyCatalog = false;
              break;
            }
            QSqlQuery row(db);
            if (!row.exec(QStringLiteral("SELECT 1 FROM \"%1\" LIMIT 1").arg(name)) || row.next())
            {
              emptyCatalog = false;
              break;
            }
          }
        }
      }
    }
    forgetConnection(connectionName);
    return emptyCatalog;
  }

  bool renameAside(const QString &src, const QString &dest)
  {
    if (!QFileInfo::exists(src))
      return true;
    if (QFile::rename(src, dest))
      return true;
    if (!QFile::copy(src, dest))
      return false;
    return QFile::remove(src);
  }
} // namespace

CatalogStore::~CatalogStore()
{
  close();
}

bool CatalogStore::createEmpty(Tables *out, QString *error)
{
  Tables tables;
  tables.meta.revision = 1;
  tables.meta.backupKeep = 3;
  if (!attachWritable(error))
  {
    removeSqliteFamily(m_sqlitePath);
    return false;
  }
  if (!replaceAll(tables, error))
  {
    close();
    removeSqliteFamily(m_sqlitePath);
    return false;
  }
  *out = tables;
  out->publicationGeneration = publication({}, {}, {}).storeGeneration;
  return true;
}

bool CatalogStore::migrateFromJson(Tables *out, QString *error)
{
  const QString jsonPath = jsonPathFor(m_projectDir);
  Tables parsed;
  QString parseDetail;
  QString perr;
  const JsonRead kind = readJsonFile(jsonPath, &parsed, &perr, &parseDetail);
  if (kind == JsonRead::Unsupported)
  {
    // 未来 JSON 不是损坏：不建 sqlite，不回退 .bak。
    setError(error, perr.isEmpty() ? QStringLiteral("unsupported catalog schema") : perr);
    return false;
  }

  bool fromBak = false;
  if (kind == JsonRead::Corrupt)
  {
    QString detail;
    bool got = false;
    for (int gen = 1; gen <= 9 && !got; ++gen)
    {
      const QString candidate = gen == 1 ? jsonPath + QStringLiteral(".bak")
                                         : jsonPath + QStringLiteral(".bak.%1").arg(gen);
      if (!QFileInfo::exists(candidate))
        continue;
      Tables loaded;
      QString berr;
      QString bdetail;
      const JsonRead br = readJsonFile(candidate, &loaded, &berr, &bdetail);
      if (br != JsonRead::Ok)
      {
        detail += QStringLiteral("%1: corrupt backup: %2; ")
                      .arg(candidate, bdetail.isEmpty() ? berr : bdetail);
        continue;
      }
      parsed = loaded;
      got = true;
    }
    if (!got)
    {
      setError(error, QStringLiteral("corrupt catalog %1: %2 (no usable %3[.2..9]: %4)")
                          .arg(jsonPath, parseDetail.isEmpty() ? perr : parseDetail,
                               jsonPath + QStringLiteral(".bak"),
                               detail.isEmpty() ? QStringLiteral("backup missing") : detail));
      return false;
    }
    fromBak = true;
    m_recovered = true;
    m_recoveryReason = QStringLiteral("%1: %2").arg(jsonPath, parseDetail);
  }

  if (fromBak) parsed.publicationGeneration.clear();
  if (!attachWritable(error))
  {
    removeSqliteFamily(m_sqlitePath);
    return false;
  }
  if (!replaceAll(parsed, error))
  {
    close();
    removeSqliteFamily(m_sqlitePath);
    return false;
  }
  parsed.publicationGeneration = publication({}, {}, {}).storeGeneration;

  if (fromBak)
  {
    const QString dest =
        jsonPath + QStringLiteral(".corrupt-") +
        QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddTHHmmsszzzZ"));
    if (!renameAside(jsonPath, dest))
      qWarning("catalog: cannot quarantine corrupt json %s", qPrintable(jsonPath));
  }
  else
  {
    const QString dest = migratedDest(jsonPath);
    if (!renameAside(jsonPath, dest))
      qWarning("catalog: cannot rename %s to %s", qPrintable(jsonPath), qPrintable(dest));
    else
      m_migratedFromJson = true;
  }
  *out = parsed;
  return true;
}

bool CatalogStore::recover(const QString &primaryError, Tables *out, QString *error)
{
  // 连接不得留在 .bak 上。只读打开备份，装进内存后立刻关掉。
  QString detail;
  bool anyBak = false;
  for (int gen = 1; gen <= 9; ++gen)
  {
    const QString candidate = gen == 1 ? m_sqlitePath + QStringLiteral(".bak")
                                       : m_sqlitePath + QStringLiteral(".bak.%1").arg(gen);
    if (!QFileInfo::exists(candidate))
      continue;
    anyBak = true;
    // 只读打开 WAL 库会要 -shm 写权限，等于改备份现场。拷到临时文件再读，
    // .bak 本体不打开、不改。
    const QString tmp = candidate + QStringLiteral(".read.tmp");
    removeSqliteFamily(tmp);
    if (!QFile::copy(candidate, tmp))
    {
      detail += QStringLiteral("%1: corrupt backup: cannot copy; ").arg(candidate);
      continue;
    }
    const QString name = catalogConnectionName(this, tmp, false);
    QString localErr;
    bool loadedOk = false;
    Tables loaded;
    {
      QSqlDatabase db = MetaStore::openConnection(tmp, name, &localErr, false,
                                                  kCatalogUserVersion);
      if (!db.isValid() || !db.isOpen())
      {
        // 打开失败：下面 forget。localErr 已填。
      }
      else
      {
        int epoch = 1;
        QString integ;
        if (!readEpoch(db, &epoch, &localErr))
          loadedOk = false;
        else if (epoch > kSchemaEpoch)
        {
          localErr = QStringLiteral("unsupported catalog schema epoch %1").arg(epoch);
          loadedOk = false;
        }
        else if (!integrityOk(db, &integ))
        {
          localErr = integ.isEmpty() ? QStringLiteral("integrity_check failed") : integ;
          loadedOk = false;
        }
        else
          loadedOk = loadTables(db, &loaded, &localErr);
      }
    }
    forgetConnection(name);
    removeSqliteFamily(tmp);
    if (!loadedOk)
    {
      detail += QStringLiteral("%1: corrupt backup: %2; ").arg(candidate, localErr);
      continue;
    }
    *out = loaded;
    m_recovered = true;
    m_recoveryReason = QStringLiteral("%1: %2").arg(m_sqlitePath, primaryError);
    m_open = false;
    m_writable = false;
    m_connectionName.clear();
    return true;
  }

  // 主库和 sqlite.bak 都不可用时，最后试 catalog.json / catalog.json.migrated。
  // 迁完后、下一次 open 快照之前崩溃，这两份还是上一代可读文本。
  const QString jsonPath = jsonPathFor(m_projectDir);
  const QStringList jsons{jsonPath, jsonPath + QStringLiteral(".migrated")};
  for (const QString &jp : jsons)
  {
    if (!QFileInfo::exists(jp))
      continue;
    Tables loaded;
    QString jerr;
    if (readJsonFile(jp, &loaded, &jerr, nullptr) != JsonRead::Ok)
      continue;
    *out = loaded;
    m_recovered = true;
    m_recoveryReason = QStringLiteral("%1: %2").arg(m_sqlitePath, primaryError);
    m_open = false;
    m_writable = false;
    m_connectionName.clear();
    return true;
  }

  setError(error, QStringLiteral("corrupt catalog %1: %2 (no usable %3[.2..9]: %4)")
                      .arg(m_sqlitePath, primaryError, m_sqlitePath + QStringLiteral(".bak"),
                           (!anyBak || detail.isEmpty()) ? QStringLiteral("backup missing")
                                                         : detail));
  return false;
}

bool CatalogStore::openExisting(bool readOnly, Tables *out, QString *error)
{
  QString openErr;
  bool schemaRejected = false;
  if (!connectPrimary(readOnly, &openErr, &schemaRejected))
  {
    if (schemaRejected) // PW-077：结构化判定（user_version 头探测），不匹配错误文本
    {
      setError(error, openErr);
      return false;
    }
    return recover(openErr, out, error);
  }

  enum class Step
  {
    Ready,
    Schema,
    Corrupt,
    Failed
  };
  Step step = Step::Ready;
  QString stepErr;
  int keep = 3;
  bool doRotate = false;
  // 失败写回留下的空壳：有表、无 catalog_revision、entities 为零。
  // 合法空目录有 revision，不走这里。
  bool shell = false;
  {
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    int epoch = 1;
    if (!readEpoch(db, &epoch, &stepErr))
      step = Step::Corrupt;
    else if (epoch > kSchemaEpoch)
    {
      step = Step::Schema;
      stepErr = QStringLiteral("unsupported catalog schema epoch %1").arg(epoch);
    }
    // A.1：integrity_check 必须先于任何会写盘的动作（WAL/journal pragma、
    // DDL）。否则损坏库一打开就被改写成「看似可写」，坏块被 pragma/DDL 的
    // 副产物盖住；且 pragma/DDL 失败原先被路由成硬错误直接 return false，
    // .bak/JSON 恢复链永远够不着——损坏库可能永远打不开工程。
    else if (!integrityOk(db, &stepErr))
      step = Step::Corrupt;
    else if (!failedRewriteShell(db, &shell, &stepErr))
      step = Step::Corrupt;
    else if (shell && anyRecoverySource(m_sqlitePath, jsonPathFor(m_projectDir)))
    {
      // 有恢复源就不是权威。先改判再写 pragma，避免 checkpoint 后把空壳
      // 轮转盖上好的 .bak。
      step = Step::Corrupt;
      stepErr = QStringLiteral("catalog sqlite has no committed revision");
    }
    else if (!readOnly && !applyWritablePragmas(db, &stepErr))
      step = Step::Corrupt; // 同上：写盘前置动作失败按损坏走 recover，不硬拒
    else if (!readOnly && (!execScript(db, kSchemaSql, &stepErr) ||
                           !paleo::catalog_detail::ensurePublicationSchema(db, &stepErr)))
      step = Step::Corrupt;
    else if (!readOnly)
    {
      ensureVersionNumberUniqueIndex(db); // #476：宽容唯一索引（存量重复行仅告警）
      {
        QSqlQuery q(db);
        if (q.exec(QStringLiteral(
                "SELECT value FROM catalog_meta WHERE key='backup_keep'")) &&
            q.next())
          keep = qBound(1, q.value(0).toString().toInt(), 9);
      }
      bool ckptOk = false;
      {
        QSqlQuery cq(db);
        if (cq.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)")) && cq.next())
          ckptOk = cq.value(0).toInt() == 0;
      }
      if (!ckptOk)
        qWarning("catalog: wal_checkpoint failed for %s; skipping backup copy",
                 qPrintable(m_sqlitePath));
      else if (!shell)
        doRotate = true;
      if (!doRotate)
      {
        if (!loadTables(db, out, &stepErr))
          step = Step::Failed;
        else
        {
          m_open = true;
          m_writable = true;
        }
      }
    }
    else if (!loadTables(db, out, &stepErr))
      step = Step::Failed;
    else
    {
      m_open = true;
      m_writable = false;
    }
  }

  if (step == Step::Schema)
  {
    close();
    setError(error, stepErr);
    return false;
  }
  if (step == Step::Corrupt)
  {
    close();
    return recover(stepErr.isEmpty() ? QStringLiteral("integrity_check failed") : stepErr, out,
                   error);
  }
  if (step == Step::Failed)
  {
    close();
    setError(error, stepErr);
    return false;
  }
  if (!doRotate)
    return m_open;

  // 拷贝前必须关掉连接（Windows 共享锁）。integrity 已通过，坏库不会进 .bak。
  // 失败写回留下的空壳也不进 .bak（上面 shell 已经把 doRotate 按住）。
  // 本次 open 新建的库不走这里（create / JSON 迁移直接返回）。
  const QString path = m_sqlitePath;
  close();
  QString rotErr;
  if (!rotateFiles(path, keep, &rotErr))
    qWarning("catalog: backup copy failed for %s: %s", qPrintable(path), qPrintable(rotErr));
  if (!attachWritable(error))
    return false;
  bool loaded = false;
  {
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    loaded = loadTables(db, out, error);
  }
  if (!loaded)
  {
    close();
    return false;
  }
  return true;
}

bool CatalogStore::openProject(const QString &projectDir, bool readOnly, Tables *out,
                               QString *error)
{
  close();
  m_recovered = false;
  m_recoveryReason.clear();
  m_migratedFromJson = false;
  m_projectDir = projectDir.trimmed();
  if (!out)
  {
    setError(error, QStringLiteral("catalog destination is null"));
    return false;
  }
  *out = Tables();
  if (m_projectDir.isEmpty())
  {
    setError(error, QStringLiteral("project directory is empty"));
    return false;
  }
  m_sqlitePath = sqlitePathFor(m_projectDir);
  const QString jsonPath = jsonPathFor(m_projectDir);
  const bool haveJson = QFileInfo::exists(jsonPath);
  const bool sqliteFilePresent = QFileInfo::exists(m_sqlitePath);
  // H2：权威性按「库可用」判，不按「文件在」判（详见 probeSqlite）。零长/无表
  // 库让位给 JSON 迁移 / .bak 恢复链；异构库（有表但非 catalog 表族）走 recover
  // ——有恢复源则恢复；无恢复源的空半建库（只含空 catalog 表）按新建空工程
  // 重建，其余按损坏报错，绝不在异构库上补表打开；探不动的库仍交
  // openExisting 的可写连接与 recover 链。
  const QString probeName = catalogConnectionName(this, m_sqlitePath, true);
  const SqliteProbe probe =
      sqliteFilePresent ? probeSqlite(m_sqlitePath, probeName) : SqliteProbe::Missing;
  if (probe == SqliteProbe::Foreign)
  {
    // 半建库（首次建库 DDL 中途崩溃/旧失败写回）：无恢复源且只含空的 catalog
    // 表时没有可丢的数据，删掉半成品按新建空工程重建——与基线经 openExisting
    // 补表自愈的结果一致。只读不删不建（#80）；异库/带数据的库仍走 recover 报错。
    if (!anyRecoverySource(m_sqlitePath, jsonPath) &&
        foreignIsEmptyCatalogShell(m_sqlitePath, probeName))
    {
      if (readOnly)
        return true;
      removeSqliteFamily(m_sqlitePath);
      return createEmpty(out, error);
    }
    return recover(QStringLiteral("catalog sqlite is not a catalog database"), out, error);
  }
  const bool schemaLessPrimary = probe == SqliteProbe::SchemaLess;
  const bool haveSqlite = sqliteFilePresent && !schemaLessPrimary;

  if (!haveSqlite)
  {
    if (readOnly)
    {
      if (!haveJson)
      {
        // #80 只读不建主库，但 .migrated/.bak 里有真实数据时不能把工程
        // 显示成空的——同一磁盘状态下读/写实例答案必须一致（写侧同款
        // 恢复链；recover 只读 .bak 拷贝与 json，不写主路径）。
        if (anyRecoverySource(m_sqlitePath, jsonPath))
          return recover(QStringLiteral("primary missing (read-only open)"), out, error);
        return true; // #80：不建文件，查询为空
      }
      QString parseDetail;
      QString perr;
      const JsonRead kind = readJsonFile(jsonPath, out, &perr, &parseDetail);
      if (kind == JsonRead::Ok)
        return true;
      if (kind == JsonRead::Unsupported)
      {
        setError(error, perr.isEmpty() ? QStringLiteral("unsupported catalog schema") : perr);
        *out = Tables();
        return false;
      }
      // 只读：可读 .bak 进内存，不隔离、不建 sqlite。
      QString detail;
      for (int gen = 1; gen <= 9; ++gen)
      {
        const QString candidate = gen == 1 ? jsonPath + QStringLiteral(".bak")
                                           : jsonPath + QStringLiteral(".bak.%1").arg(gen);
        if (!QFileInfo::exists(candidate))
          continue;
        Tables loaded;
        QString berr;
        QString bdetail;
        if (readJsonFile(candidate, &loaded, &berr, &bdetail) != JsonRead::Ok)
        {
          detail += QStringLiteral("%1: corrupt backup: %2; ")
                        .arg(candidate, bdetail.isEmpty() ? berr : bdetail);
          continue;
        }
        *out = loaded;
        m_recovered = true;
        m_recoveryReason = QStringLiteral("%1: %2").arg(jsonPath, parseDetail);
        return true;
      }
      *out = Tables();
      setError(error, QStringLiteral("corrupt catalog %1: %2 (no usable %3[.2..9]: %4)")
                          .arg(jsonPath, parseDetail.isEmpty() ? perr : parseDetail,
                               jsonPath + QStringLiteral(".bak"),
                               detail.isEmpty() ? QStringLiteral("backup missing") : detail));
      return false;
    }
    if (haveJson)
      return migrateFromJson(out, error);
    // 无表主库（零长/异构空库）或有恢复源：数据可能在 .bak 代或
    // json.migrated 里，先走 recover；一样都没有才按崩溃残留重建空工程
    // （这一档没有数据可丢——createEmpty 的崩溃窗口正是它的来源）。
    // 主库整文件缺失但恢复源在场时同样必须 recover——闸在
    // schemaLessPrimary 上会把已迁移工程静默重建为空工程（H2）。
    if (anyRecoverySource(m_sqlitePath, jsonPath))
      return recover(QStringLiteral("catalog sqlite unusable"), out, error);
    return createEmpty(out, error);
  }
  return openExisting(readOnly, out, error);
}

bool CatalogStore::rewritePrimary(const Tables &tables, bool quarantineCorrupt, QString *error)
{
  auto rewriteTables = tables;
  // A recovered old image cannot prove that a later operation never committed.
  // Rotate the namespace so control records cannot treat its absence as proof.
  if (quarantineCorrupt) rewriteTables.publicationGeneration.clear();
  const QString path = m_sqlitePath;
  if (path.isEmpty())
  {
    setError(error, QStringLiteral("catalog sqlite path is empty"));
    return false;
  }
  close();

  // 旁路与主库同目录，替换才是同卷 rename。失败只删旁路，主库与 .bak 不动。
  const QString side = path + QStringLiteral(".rewrite");
  removeSqliteFamily(side);
  const auto discardSide = [&]() {
    close();
    removeSqliteFamily(side);
    m_sqlitePath = path;
  };

  m_sqlitePath = side;
  if (!attachWritable(error))
  {
    discardSide();
    return false;
  }
  if (!replaceAll(rewriteTables, error))
  {
    discardSide();
    return false;
  }

  bool checkpointed = false;
  {
    QSqlDatabase db = QSqlDatabase::database(m_connectionName);
    QSqlQuery cq(db);
    if (cq.exec(QStringLiteral("PRAGMA wal_checkpoint(TRUNCATE)")) && cq.next())
      checkpointed = cq.value(0).toInt() == 0;
    if (!checkpointed)
    {
      setError(error, cq.lastError().text().isEmpty()
                          ? QStringLiteral("catalog rewrite checkpoint failed")
                          : cq.lastError().text());
    }
  }
  if (!checkpointed)
  {
    discardSide();
    return false;
  }

  // 先关连接再 fsync / rename（Windows 共享锁）。checkpoint 已把 WAL 收进主文件。
  close();
  m_sqlitePath = path;
  QString syncErr;
  if (!fsyncClosedFile(side, &syncErr))
  {
    removeSqliteFamily(side);
    setError(error, syncErr);
    return false;
  }
  const QString sideWal = side + QStringLiteral("-wal");
  if (QFileInfo::exists(sideWal) && QFileInfo(sideWal).size() > 0)
  {
    removeSqliteFamily(side);
    setError(error, QStringLiteral("catalog rewrite wal not checkpointed"));
    return false;
  }
  QFile::remove(sideWal);
  QFile::remove(side + QStringLiteral("-shm"));

  // 隔离是复制，不是先删主库。替换失败时连同这些副本一起撤掉。
  QStringList quarantined;
  if (quarantineCorrupt)
  {
    const QString stamp =
        QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddTHHmmsszzzZ"));
    const QStringList sources{path, path + QStringLiteral("-wal"), path + QStringLiteral("-shm")};
    for (const QString &src : sources)
    {
      if (!QFileInfo::exists(src))
        continue;
      const QString dest = quarantineDest(src, path, stamp);
      if (!QFileInfo::exists(dest))
      {
        if (!QFile::copy(src, dest))
        {
          for (const QString &copied : quarantined)
            QFile::remove(copied);
          removeSqliteFamily(side);
          setError(error, QStringLiteral("cannot quarantine %1").arg(src));
          return false;
        }
        quarantined.append(dest);
      }
    }
  }

  if (!paleoReplaceFile(side, path))
  {
    for (const QString &copied : quarantined)
      QFile::remove(copied);
    removeSqliteFamily(side);
    setError(error, QStringLiteral("cannot replace catalog %1").arg(path));
    return false;
  }

  // 旧 WAL 的 salt 对不上新主文件，但留着会让下次打开去套它。新内容已在主文件里。
  QFile::remove(path + QStringLiteral("-wal"));
  QFile::remove(path + QStringLiteral("-shm"));
  if (!paleoSyncDir(QFileInfo(path).absolutePath()))
    qWarning("catalog: parent directory fsync failed for %s", qPrintable(path));

  if (!attachWritable(error))
    return false;
  m_recovered = false;
  m_recoveryReason.clear();
  return true;
}
