// 层：数据
#include "catalogstore.h"
#include "datacatalog.h"
#include "catalogstore_internal.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlDatabase>

namespace
{
using paleo::store_detail::setError;

QVariantMap mapFromJson(const QString &text)
{
  if (text.isEmpty() || text == QLatin1String("{}"))
    return {};
  const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8());
  if (!doc.isObject())
  {
    // 空/“{}”是合法空；非空却解析不出对象 = 单格损坏——如实告警，不静默丢 extra。
    qWarning("catalog: corrupt JSON object column, dropping value: %s",
             qPrintable(text.left(120)));
    return {};
  }
  return doc.object().toVariantMap();
}

QVector<QPair<double, double>> cornersFromJsonText(const QString &text)
{
  QVector<QPair<double, double>> cs;
  if (text.isEmpty())
    return cs;
  const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8());
  if (!doc.isArray())
  {
    qWarning("catalog: corrupt JSON corners column, dropping value: %s",
             qPrintable(text.left(120)));
    return cs;
  }
  for (const auto &v : doc.array())
  {
    const QJsonObject o = v.toObject();
    cs.append({o.value(QStringLiteral("x")).toDouble(), o.value(QStringLiteral("y")).toDouble()});
  }
  return cs;
}

QStringList parentsFromJson(const QString &text)
{
  QStringList ids;
  if (text.isEmpty())
    return ids;
  const QJsonDocument doc = QJsonDocument::fromJson(text.toUtf8());
  if (!doc.isArray())
  {
    // 血缘列损坏：静默返回空会把「有父版本」读成「无父版本」——必须可见。
    qWarning("catalog: corrupt JSON parents column, dropping lineage: %s",
             qPrintable(text.left(120)));
    return ids;
  }
  for (const auto &v : doc.array())
    ids.append(v.toString());
  return ids;
}

QString unsafeVersionReason(const CatalogVersion &v)
{
  if (!v.fileName.isEmpty() && !DataCatalog::isSafePathSegment(v.fileName))
    return QStringLiteral("file name: %1").arg(v.fileName);
  if (!v.stage.isEmpty() && !DataCatalog::isSafePathSegment(v.stage))
    return QStringLiteral("stage: %1").arg(v.stage);
  if (v.managed && !v.path.isEmpty())
    for (const QString &seg : v.path.split(QLatin1Char('/')))
      if (!DataCatalog::isSafePathSegment(seg))
        return QStringLiteral("managed path segment: %1").arg(seg);
  return QString();
}

void absorbSeqs(CatalogStore::Tables *t)
{
  // 资产侧与版本侧同口径：只认 "ast-"/"ver-" 前缀且余段为正整数的 id。
  // 缺前缀闸时，任意「前 4 字符后紧跟正整数」的 id（如 "doc12"）都会抬高
  // assetSeq，永久跳过 ast-N 号（addAsset 与版本侧都有这两道闸）。
  for (const CatalogAsset &a : t->assets)
  {
    bool ok = false;
    const int n = a.id.startsWith(QStringLiteral("ast-")) ? a.id.mid(4).toInt(&ok) : 0;
    if (ok && n > 0)
      t->meta.assetSeq = qMax(t->meta.assetSeq, n);
  }
  for (const CatalogVersion &v : t->versions)
  {
    bool ok = false;
    const int n = v.id.startsWith(QStringLiteral("ver-")) ? v.id.mid(4).toInt(&ok) : 0;
    if (ok && n > 0)
      t->meta.versionSeq = qMax(t->meta.versionSeq, n);
  }
}

QJsonArray cornersToJsonArray(const QVector<QPair<double, double>> &cs)
{
  QJsonArray a;
  for (const auto &c : cs)
  {
    QJsonObject o;
    o.insert(QStringLiteral("x"), c.first);
    o.insert(QStringLiteral("y"), c.second);
    a.append(o);
  }
  return a;
}

void absorbMetaRow(CatalogStore::Meta *meta, const QString &key, const QString &value)
{
  if (key == QLatin1String("catalog_revision"))
    meta->revision = value.toInt();
  else if (key == QLatin1String("mutation_seq"))
  {
    meta->mutationSeq = value.toULongLong();
    meta->hasMutationSeq = true;
  }
  else if (key == QLatin1String("asset_seq"))
    meta->assetSeq = qMax(meta->assetSeq, value.toInt());
  else if (key == QLatin1String("version_seq"))
    meta->versionSeq = qMax(meta->versionSeq, value.toInt());
  else if (key == QLatin1String("backup_keep"))
  {
    meta->backupKeep = value.toInt();
    meta->hasBackupKeep = true;
  }
  else if(key==QLatin1String("projection_checkpoints_v1")) {
    const auto document=QJsonDocument::fromJson(value.toUtf8());
    meta->projectionCheckpoints=document.object();
    meta->projectionCheckpointsValid=document.isObject() && validProjectionCheckpoints(meta->projectionCheckpoints);
  }
}
} // namespace

// JSON 编解码 + SQL 装载域（方向 99 拆分）：toJson/fromJson（catalog.json
// 迁移输入与快照导出的编解码面）、路径静态、loadTables（四表 + meta
// ORDER BY rowid 装载——「表序最先」语义的事实源）。

namespace paleo::catalog_detail
{

bool loadTables(QSqlDatabase &db, CatalogStore::Tables *out, QString *error)
{
  *out = {};
  if (!loadPublicationRecords(db, &out->publications, &out->publicationGeneration, error)) return false;
  paleo::data::CatalogStorage store(db.connectionName().toUtf8().toStdString());
  paleo::data::CatalogSnapshot snapshot;
  std::string detail;
  if (!store.load(snapshot, detail)) {
    setError(error, QString::fromUtf8(detail.data(), qsizetype(detail.size())));
    return false;
  }
  const auto q = [](const std::string &v) { return QString::fromUtf8(v.data(), qsizetype(v.size())); };
  for (const auto &[key, value] : snapshot.meta) absorbMetaRow(&out->meta, q(key), q(value));
  if(!out->meta.projectionCheckpointsValid) {setError(error,QStringLiteral("投影水位元数据无效"));return false;}
  for (const auto &row : snapshot.entities) {
    CatalogEntity e;
    e.id = q(row.id);
    e.entityType = q(row.entityType);
    e.name = q(row.name);
    e.surfaceX = row.surfaceX;
    e.surfaceY = row.surfaceY;
    e.hasSurface = row.hasSurface;
    e.coordinateStatus = q(row.coordinateStatus);
    e.inlineMin = row.inlineMin;
    e.inlineMax = row.inlineMax;
    e.xlineMin = row.xlineMin;
    e.xlineMax = row.xlineMax;
    e.sampleIntervalUs = row.sampleIntervalUs;
    e.startTimeMs = row.startTimeMs;
    e.corners = cornersFromJsonText(q(row.cornersJson));
    e.extra = mapFromJson(q(row.extraJson));
    e.kb = paleo::catalog_detail::storedKb(row.kb, e.extra).value_or(qQNaN());
    e.td = paleo::catalog_detail::storedTd(row.td, e.extra).value_or(qQNaN());
    e.extra.remove(paleo::catalog_detail::kKbMissingKey);
    e.extra.remove(paleo::catalog_detail::kTdMissingKey);
    e.extra.remove(paleo::catalog_detail::kLegacyKbMissingKey);
    e.extra.remove(paleo::catalog_detail::kLegacyTdMissingKey);
    out->entities.append(e);
  }
  for (const auto &row : snapshot.assets)
    out->assets.append({q(row.id), q(row.type), q(row.format), q(row.displayName)});
  for (const auto &row : snapshot.versions) {
    CatalogVersion v;
    v.id = q(row.id);
    v.assetId = q(row.assetId);
    v.stage = q(row.stage);
    v.versionNumber = row.versionNumber;
    v.managed = row.managed;
    v.path = q(row.path);
    v.sourceUri = q(row.sourceUri);
    v.sha256 = q(row.sha256);
    v.fileName = q(row.fileName);
    v.parentVersionIds = parentsFromJson(q(row.parentVersionIdsJson));
    v.extra = mapFromJson(q(row.extraJson));
    const QString bad = unsafeVersionReason(v);
    if (!bad.isEmpty())
    {
      // 已落盘的坏段留在库里，只从内存跳过。增量保存不会 DELETE 它。
      qWarning("catalog: skipping version %s with unsafe path segment: %s", qPrintable(v.id),
               qPrintable(bad));
      // 但它的 ver-N 序号必须吸收：行还在 sqlite 里占着这个 id，后续
      // absorbSeqs 只扫内存表看不到它——不吸收会让 nextVersionId 重发
      // 同号，dup 检查（内存）也看不见坏行 → upsert 静默覆盖坏行，其它
      // 版本 parentVersionIds 里指向旧 ver-N 的引用随之改接新版本。
      bool seqOk = false;
      const int seqN = v.id.startsWith(QStringLiteral("ver-")) ? v.id.mid(4).toInt(&seqOk) : 0;
      if (seqOk && seqN > 0)
        out->meta.versionSeq = qMax(out->meta.versionSeq, seqN);
      continue;
    }
    out->versions.append(v);
  }
  int lastOrd = -1;
  for (const auto &row : snapshot.links) {
    EntityAssetLink l;
    l.entityType = q(row.entityType);
    l.entityId = q(row.entityId);
    l.assetId = q(row.assetId);
    l.role = q(row.role);
    l.isPrimary = row.isPrimary;
    l.unresolved = row.unresolved;
    l.ordinal = row.ordinal;
    l.note = q(row.note);
    const int ord = row.ord;
    if (ord < 0)
    {
      // A-13（full-audit-20261020）：负 ord 行此前静默丢弃无告警——与同函数
      // unsafeVersion 行/巨值 ord 口径对齐，外部损坏可见（行为不变）。
      qWarning("catalogstore: skip link row with negative ord=%d (asset %s)",
               ord, qPrintable(l.assetId));
      continue;
    }
    if (ord == out->links.size())
      out->links.append(l);
    else
    {
      // FA-004：损坏/手改库的 ord 巨值会让 resize 做天文数字分配（工程
      // 打开即崩）。正常增量写的 ord 恒连续——与已读行数偏离过大按损坏
      // 行跳过并告警（同上方 unsafeVersion 行的既有口径）。
      if (ord > out->links.size() + 4096)
      {
        qWarning("catalogstore: skip corrupt link row ord=%d (row count %lld)",
                 ord, static_cast<qint64>(out->links.size()));
        continue;
      }
      if (ord <= lastOrd)
        qWarning("catalogstore: duplicate link ord=%d retained (asset %s)",
                 ord, qPrintable(l.assetId));
      // 跳号也不得 resize 补位：默认构造的 EntityAssetLink 是空 id 幻影
      // 链接行，随后经 links()/toJson/replaceAllLinks 永久回流（查询侧
      // 跳过空 id 所以看不见，整表重写却把它写回盘）。按表序追加保住这
      // 一行；ord 的致密化由下一次 replaceAllLinks（ord = 行号）完成。
      out->links.append(l);
    }
    lastOrd = ord;
  }
  absorbSeqs(out);
  return true;
}

} // namespace paleo::catalog_detail

QString CatalogStore::sqlitePathFor(const QString &projectDir)
{
  return QDir(projectDir).filePath(QStringLiteral("artifacts/metadata/catalog.sqlite"));
}

QString CatalogStore::jsonPathFor(const QString &projectDir)
{
  return QDir(projectDir).filePath(QStringLiteral("artifacts/metadata/catalog.json"));
}

QJsonObject CatalogStore::toJson(const Tables &tables)
{
  QJsonObject root;
  root.insert(QStringLiteral("schema_version"), kJsonSchemaVersion);
  root.insert(QStringLiteral("catalog_revision"), tables.meta.revision);
  root.insert(QStringLiteral("projection_checkpoints_v1"),tables.meta.projectionCheckpoints);
  QJsonArray ents, asts, vers, lnks;
  for (const CatalogEntity &e : tables.entities)
  {
    QJsonObject o;
    o.insert(QStringLiteral("id"), e.id);
    o.insert(QStringLiteral("entity_type"), e.entityType);
    o.insert(QStringLiteral("name"), e.name);
    o.insert(QStringLiteral("surface_x"), e.surfaceX);
    o.insert(QStringLiteral("surface_y"), e.surfaceY);
    o.insert(QStringLiteral("has_surface"), e.hasSurface);
    o.insert(QStringLiteral("kb"), e.kb);
    o.insert(QStringLiteral("td"), e.td);
    o.insert(QStringLiteral("coordinate_status"), e.coordinateStatus);
    o.insert(QStringLiteral("inline_min"), e.inlineMin);
    o.insert(QStringLiteral("inline_max"), e.inlineMax);
    o.insert(QStringLiteral("xline_min"), e.xlineMin);
    o.insert(QStringLiteral("xline_max"), e.xlineMax);
    o.insert(QStringLiteral("sample_interval_us"), e.sampleIntervalUs);
    o.insert(QStringLiteral("start_time_ms"), e.startTimeMs);
    o.insert(QStringLiteral("corners"), cornersToJsonArray(e.corners));
    if (!e.extra.isEmpty())
      o.insert(QStringLiteral("extra"), QJsonObject::fromVariantMap(e.extra));
    ents.append(o);
  }
  for (const CatalogAsset &a : tables.assets)
  {
    QJsonObject o;
    o.insert(QStringLiteral("id"), a.id);
    o.insert(QStringLiteral("type"), a.type);
    o.insert(QStringLiteral("format"), a.format);
    o.insert(QStringLiteral("display_name"), a.displayName);
    asts.append(o);
  }
  for (const CatalogVersion &v : tables.versions)
  {
    QJsonObject o;
    o.insert(QStringLiteral("id"), v.id);
    o.insert(QStringLiteral("asset_id"), v.assetId);
    o.insert(QStringLiteral("stage"), v.stage);
    o.insert(QStringLiteral("version_number"), v.versionNumber);
    o.insert(QStringLiteral("managed"), v.managed);
    o.insert(QStringLiteral("path"), v.path);
    o.insert(QStringLiteral("source_uri"), v.sourceUri);
    o.insert(QStringLiteral("sha256"), v.sha256);
    o.insert(QStringLiteral("file_name"), v.fileName);
    o.insert(QStringLiteral("parent_version_ids"), QJsonArray::fromStringList(v.parentVersionIds));
    if (!v.extra.isEmpty())
      o.insert(QStringLiteral("extra"), QJsonObject::fromVariantMap(v.extra));
    vers.append(o);
  }
  for (const EntityAssetLink &l : tables.links)
  {
    QJsonObject o;
    o.insert(QStringLiteral("entity_type"), l.entityType);
    o.insert(QStringLiteral("entity_id"), l.entityId);
    o.insert(QStringLiteral("asset_id"), l.assetId);
    o.insert(QStringLiteral("role"), l.role);
    o.insert(QStringLiteral("is_primary"), l.isPrimary);
    o.insert(QStringLiteral("unresolved"), l.unresolved);
    o.insert(QStringLiteral("ordinal"), l.ordinal);
    o.insert(QStringLiteral("note"), l.note);
    lnks.append(o);
  }
  root.insert(QStringLiteral("entities"), ents);
  root.insert(QStringLiteral("assets"), asts);
  root.insert(QStringLiteral("versions"), vers);
  root.insert(QStringLiteral("entity_asset_links"), lnks);
  if (!tables.publicationGeneration.isEmpty())
    root.insert(QStringLiteral("publication_generation_v2"), tables.publicationGeneration);
  if (!tables.publications.isEmpty()) {
    QJsonArray receipts;
    for (const auto &receipt : tables.publications) receipts.append(receipt.value);
    root.insert(QStringLiteral("operation_publications_v2"), receipts);
  }
  return root;
}

bool CatalogStore::fromJson(const QJsonObject &root, Tables *out, QString *error)
{
  return fromJson(root, out, error, nullptr);
}

bool CatalogStore::fromJson(const QJsonObject &root, Tables *out, QString *error,
                            bool *schemaUnsupported)
{
  if (schemaUnsupported)
    *schemaUnsupported = false;
  if (!out)
  {
    setError(error, QStringLiteral("catalog json destination is null"));
    return false;
  }
  *out = Tables();
  // PW-077：schema_version 门必须在解析任何 receipt/扩展结构之前——未来
  // schema 改了 receipt 形状时不能被判成损坏，必须返回 Unsupported。
  const QString schemaKey = QStringLiteral("schema_version");
  if (root.contains(schemaKey) && root.value(schemaKey).toInt() != kJsonSchemaVersion)
  {
    setError(error, QStringLiteral("unsupported catalog schema"));
    if (schemaUnsupported)
      *schemaUnsupported = true;
    return false;
  }
  out->publicationGeneration = root.value("publication_generation_v2").toString();
  if (root.contains("operation_publications_v2")) {
    if (!root.value("operation_publications_v2").isArray()) {
      setError(error, QStringLiteral("invalid_publication_receipts")); return false;
    }
    for (const auto &entry : root.value("operation_publications_v2").toArray()) {
      PublicationReceipt receipt{entry.toObject()};
      if (!receipt.valid(error)) return false;
      out->publications.append(std::move(receipt));
    }
  }
  out->meta.revision = root.value(QStringLiteral("catalog_revision")).toInt();
  if(root.contains("projection_checkpoints_v1")) {
    if(!root.value("projection_checkpoints_v1").isObject() || !validProjectionCheckpoints(root.value("projection_checkpoints_v1").toObject())) {
      setError(error,QStringLiteral("投影水位元数据无效"));return false;
    }
    out->meta.projectionCheckpoints=root.value("projection_checkpoints_v1").toObject();
  }
  for (const auto &v : root.value(QStringLiteral("entities")).toArray())
  {
    const QJsonObject o = v.toObject();
    CatalogEntity e;
    e.id = o.value(QStringLiteral("id")).toString();
    e.entityType = o.value(QStringLiteral("entity_type")).toString();
    e.name = o.value(QStringLiteral("name")).toString();
    e.surfaceX = o.value(QStringLiteral("surface_x")).toDouble();
    e.surfaceY = o.value(QStringLiteral("surface_y")).toDouble();
    e.hasSurface = o.value(QStringLiteral("has_surface")).toBool();
    e.kb = o.value(QStringLiteral("kb")).toDouble(qQNaN());
    e.td = o.value(QStringLiteral("td")).toDouble(qQNaN());
    e.coordinateStatus = o.value(QStringLiteral("coordinate_status")).toString();
    e.inlineMin = o.value(QStringLiteral("inline_min")).toDouble();
    e.inlineMax = o.value(QStringLiteral("inline_max")).toDouble();
    e.xlineMin = o.value(QStringLiteral("xline_min")).toDouble();
    e.xlineMax = o.value(QStringLiteral("xline_max")).toDouble();
    e.sampleIntervalUs = o.value(QStringLiteral("sample_interval_us")).toDouble();
    e.startTimeMs = o.value(QStringLiteral("start_time_ms")).toDouble();
    for (const auto &c : o.value(QStringLiteral("corners")).toArray())
    {
      const QJsonObject co = c.toObject();
      e.corners.append({co.value(QStringLiteral("x")).toDouble(),
                        co.value(QStringLiteral("y")).toDouble()});
    }
    e.extra = o.value(QStringLiteral("extra")).toObject().toVariantMap();
    // #814：与 loadTables 同口径——内部记账键（'#' 前缀）不进内存 extra。
    // JSON 轨的 kb/td 缺失本来就是真 null（toJson 把 NaN 写成 null），
    // 不靠标记还原；剥键只为两条装载路径对「什么是内部键」给同一答案。
    e.extra.remove(paleo::catalog_detail::kKbMissingKey);
    e.extra.remove(paleo::catalog_detail::kTdMissingKey);
    out->entities.append(e);
  }
  for (const auto &v : root.value(QStringLiteral("assets")).toArray())
  {
    const QJsonObject o = v.toObject();
    out->assets.append(CatalogAsset{o.value(QStringLiteral("id")).toString(),
                                    o.value(QStringLiteral("type")).toString(),
                                    o.value(QStringLiteral("format")).toString(),
                                    o.value(QStringLiteral("display_name")).toString()});
  }
  for (const auto &v : root.value(QStringLiteral("versions")).toArray())
  {
    const QJsonObject o = v.toObject();
    CatalogVersion cv;
    cv.id = o.value(QStringLiteral("id")).toString();
    cv.assetId = o.value(QStringLiteral("asset_id")).toString();
    cv.stage = o.value(QStringLiteral("stage")).toString();
    cv.versionNumber = o.value(QStringLiteral("version_number")).toInt(1);
    cv.managed = o.value(QStringLiteral("managed")).toBool(true);
    cv.path = o.value(QStringLiteral("path")).toString();
    cv.sourceUri = o.value(QStringLiteral("source_uri")).toString();
    cv.sha256 = o.value(QStringLiteral("sha256")).toString();
    cv.fileName = o.value(QStringLiteral("file_name")).toString();
    for (const auto &p : o.value(QStringLiteral("parent_version_ids")).toArray())
      cv.parentVersionIds.append(p.toString());
    cv.extra = o.value(QStringLiteral("extra")).toObject().toVariantMap();
    const QString bad = unsafeVersionReason(cv);
    if (!bad.isEmpty())
    {
      qWarning("catalog: skipping version %s with unsafe path segment: %s", qPrintable(cv.id),
               qPrintable(bad));
      continue;
    }
    out->versions.append(cv);
  }
  for (const auto &v : root.value(QStringLiteral("entity_asset_links")).toArray())
  {
    const QJsonObject o = v.toObject();
    EntityAssetLink l;
    l.entityType = o.value(QStringLiteral("entity_type")).toString();
    l.entityId = o.value(QStringLiteral("entity_id")).toString();
    l.assetId = o.value(QStringLiteral("asset_id")).toString();
    l.role = o.value(QStringLiteral("role")).toString();
    l.isPrimary = o.value(QStringLiteral("is_primary")).toBool(true);
    l.unresolved = o.value(QStringLiteral("unresolved")).toBool(false);
    l.ordinal = o.value(QStringLiteral("ordinal")).toInt(0);
    l.note = o.value(QStringLiteral("note")).toString();
    out->links.append(l);
  }
  absorbSeqs(out);
  out->meta.hasMutationSeq = false;
  return true;
}
