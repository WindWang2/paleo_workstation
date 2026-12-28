// 层：数据
#include "datacatalog.h"
#include "catalogresult_internal.h"
#include "catalogversionunit.h"
#include "datacatalog_internal.h"
#include "externalsourceverification.h"
#include "../metadata/managedpath.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSet>

#include <algorithm>

namespace
{
// updateVersionExtra 的 #history 审计保留条数（FIFO）——足够覆盖「改错
// 再改回」的常见往返，又不让长期反复编辑的 extra 无界膨胀。
constexpr int kExtraHistoryKeep = 8;
bool frozenProvenanceKey(const QString &key) {
  static const QSet<QString> keys{"evidence", "interpretation_reference_versions",
    "ordered_inputs", "algorithm_parameters", "feature_identity", "feature_summary",
    "interpretation_events", "spatial_edit_events", "spatial_edit_history",
    "timeDepthDependencies", "outputSet", "auto_explanations", "edit_revision", "edit_save_token"};
  return keys.contains(key);
}
bool contentEquivalentRelocation(const CatalogVersion &next, const CatalogVersion &previous) {
  if(previous.id.isEmpty() || previous.stage != "RAW" || next.stage != "RAW" ||
     next.assetId != previous.assetId || next.managed || previous.managed ||
     next.sha256.isEmpty() || next.sha256 != previous.sha256 ||
     next.parentVersionIds != previous.parentVersionIds ||
     next.extra.value("documentSourceOperation").toString().isEmpty()) return false;
  const auto request=next.extra.value("documentSourceRequest").toMap();
  if(request.value("source").toMap().isEmpty() ||
     QDir::cleanPath(request.value("newPath").toString()) != QDir::cleanPath(next.path)) return false;
  const auto content=[](QVariantMap extra) {
    for(const auto &key:{"relocatedFrom","documentSourceOperation","documentSourceRequest"})extra.remove(key);
    if(extra.contains("nativeModel")) {
      auto native=extra.value("nativeModel").toMap();
      if(!native.contains("storeIdentity"))native.insert("storeIdentity",native.value("path"));
      // The verified snapshot has a new physical database and hash, but keeps
      // the same model/source identity and all interpretation metadata.
      native.remove("path");native.remove("sha256");extra.insert("nativeModel",native);
    }
    return extra;
  };
  return content(next.extra)==content(previous.extra);
}
} // namespace

// 版本族（方向 99 拆分）：addVersion（含 supersede 级联标 stale）、
// 版本查询、extra 就地更新（方向 79 锚深编辑 + 旧 map 合并面）、
// 治理删除（stale DERIVED）、受管路径解析/校验与 SHA-256 流式摘要、
// 受 "ver-N" id 分配。

bool DataCatalog::addVersion(const CatalogVersion &v, QString *error)
{
  return paleo::catalog_detail::legacyBool(addVersionResult(v), error);
}

paleo::VoidResult DataCatalog::addVersionResult(const CatalogVersion &v)
{
  auto context = paleo::catalog_detail::catalogContext("addVersion");
  context.insert(QStringLiteral("versionId"), v.id);
  context.insert(QStringLiteral("assetId"), v.assetId);
  if (const auto failure = writePrecheckFailure("addVersion", context))
    return *failure;
  if (v.id.isEmpty() || v.assetId.isEmpty())
  {
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_invalid_argument"),
        QStringLiteral("version id or asset id is empty"), context);
  }
  if (!versionById(v.id).id.isEmpty())
  {
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_conflict"),
        QStringLiteral("duplicate version id: %1").arg(v.id), context);
  }
  if (assetById(v.assetId).id.isEmpty())
  {
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_not_found"),
        QStringLiteral("version references unknown asset: %1").arg(v.assetId), context);
  }
  // #476：同资产同版本号重复——对照 mapversionstore 的 UNIQUE INDEX 口径
  // （map_versions(horizon,version)）。0/1 档 = 未编号/首版（存量调用面广，
  // 允许重复）；>1 的显式编号族（assetops 等 current+1 单调面）唯一，
  // currentVersion 的 >= 行序 tie-break 在该族内从此不可达。
  for (int r : m_idx->versionRowsForAsset(v.assetId)) // D5.1 O(命中集) 非全表
  {
    if (v.versionNumber > 1 && m_versions.at(r).versionNumber == v.versionNumber)
    {
      auto conflictContext = context;
      conflictContext.insert(QStringLiteral("existingVersionId"), m_versions.at(r).id);
      return paleo::catalog_detail::catalogError(
          QStringLiteral("catalog_conflict"),
          QStringLiteral("duplicate version number %1 for asset %2 "
                         "(existing version id: %3)")
              .arg(v.versionNumber)
              .arg(v.assetId)
              .arg(m_versions.at(r).id),
          conflictContext);
    }
  }
  // §3：fileName 与受管 path 的每一段都必须是合法路径段——catalog 不落坏段。
  // （外链 path 是文件系统绝对路径，含分隔符属正常，不查；空 path 表示未落位，
  // 交给调用方兜底。）
  if (!v.fileName.isEmpty() && !isSafePathSegment(v.fileName))
  {
    auto invalidContext = context;
    invalidContext.insert(QStringLiteral("fileName"), v.fileName);
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_invalid_argument"),
        QStringLiteral("unsafe path segment in version file name: %1").arg(v.fileName),
        invalidContext);
  }
  if (!v.stage.isEmpty() && !isSafePathSegment(v.stage))
  {
    auto invalidContext = context;
    invalidContext.insert(QStringLiteral("stage"), v.stage);
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_invalid_argument"),
        QStringLiteral("unsafe path segment in version stage: %1").arg(v.stage),
        invalidContext);
  }
  if (v.managed && !v.path.isEmpty())
  {
    for (const QString &seg : v.path.split(QLatin1Char('/')))
      if (!isSafePathSegment(seg))
      {
        auto invalidContext = context;
        invalidContext.insert(QStringLiteral("path"), v.path);
        invalidContext.insert(QStringLiteral("pathSegment"), seg);
        return paleo::catalog_detail::catalogError(
            QStringLiteral("catalog_invalid_argument"),
            QStringLiteral("unsafe managed path segment: %1").arg(seg), invalidContext);
      }
    if (resolvedVersionPath(m_dir, v).isEmpty())
    {
      auto invalidContext = context;
      invalidContext.insert(QStringLiteral("path"), v.path);
      return paleo::catalog_detail::catalogError(
          QStringLiteral("catalog_invalid_argument"),
          QStringLiteral("unsafe managed path: %1").arg(v.path), invalidContext);
    }
  }
  // T17：显式给的 "ver-N" 也推进序号——不然 addVersion("ver-9") 之后
  // nextVersionId() 还会发 ver-9（被 dup 检查挡下报错）而不是发 ver-10。
  {
    bool ok = false;
    const int n = v.id.startsWith(QStringLiteral("ver-")) ? v.id.mid(4).toInt(&ok) : 0;
    if (ok && n > 0)
      m_versionSeq = qMax(m_versionSeq, n);
  }
  // WP2（catalog 写路径线性化）：不再全表快照 previousVersions——那会让
  // 每次 append 触发 QVector COW detach 的 O(N) 深拷贝（N 次导入即 O(N²)，
  // 100k 夹具实测 ~950s 的大头）。改精确 undo：新增行 removeLast 回退，
  // staleness 标记经 markStaleDownstreamOf 的 undo 栈逆序还原——save 失败
  // 仍是「版本与 stale 标记同进同退」的同一纪律，只是回退成本从 O(N)/次
  // 降到 O(undo)/次（undo 大小 = 下游闭包命中数，通常个位数）。
  m_versions.append(v);
  m_idx->versionAdded(m_versions.size() - 1, v); // D5.2
  // B 包 staleness-lite：新版本入库 = 同资产 versionNumber 更低的旧版本被
  // 取代（supersede）——其下游闭包中的 DERIVED 版本输入失效，随本次
  // addVersion 同一原子写落 extra["stale"]/["staleReason"]，不二次落盘。
  QStringList superseded;
  const auto relocatedParent=versionById(v.extra.value("relocatedFrom").toString());
  bool locationOnly=relocatedParent.id!=v.id && relocatedParent.versionNumber<v.versionNumber &&
    contentEquivalentRelocation(v,relocatedParent);
  if(locationOnly)
    for(int r : m_idx->versionRowsForAsset(v.assetId))
    {
      const auto &raw=m_versions.at(r);
      // Re-publishing historical A after a different RAW B restores A as the
      // current input. B's descendants must become stale even though A itself
      // has only moved. Equivalent newer RAWs and all DERIVED stages are safe.
      if(raw.id!=v.id && raw.stage=="RAW" && raw.versionNumber>relocatedParent.versionNumber &&
         !contentEquivalentRelocation(v,raw))
      {
        locationOnly=false;
        break;
      }
    }
  // A verified locator update changes no computational input. Preserve derived
  // validity and original parent IDs; a later content replacement still stales them.
  if(!locationOnly)
    for (int r : m_idx->versionRowsForAsset(v.assetId)) // D5.1 O(命中集) 非全表
      if (m_versions.at(r).versionNumber < v.versionNumber)
        superseded.append(m_versions.at(r).id);
  QVector<QPair<int, CatalogVersion>> staleUndo;
  for (const QString &pid : superseded)
    markStaleDownstreamOf(
        pid, QStringLiteral("上游版本 %1 已被同资产新版本 %2 取代").arg(pid, v.id),
        &staleUndo, v.id);
  m_dirtyVersions.insert(v.id);
  QString saveError;
  if (save(&saveError))
  {
    CatalogOp op;
    op.kind = CatalogOp::Kind::AddVersion;
    op.version = v;
    recordOp(std::move(op));
    return paleo::catalog_detail::catalogOk();
  }
  for (int i = staleUndo.size() - 1; i >= 0; --i) // 逆序：同行的最早原值最后落
    m_versions[staleUndo[i].first] = staleUndo[i].second;
  m_versions.removeLast();
  m_idx->versionsMutated(m_versions);
  return saveWriteFailure(saveError, context);
}

// 方向 79：版本 extra 就地更新（锚深后补编辑）。就地 vs 新版本的定案
// 与审计/撤销判据见 datacatalog.h 契约注与 ledger——不 fork 血统、不动
// versionNumber/path/sha256；改前值进 #history（FIFO ≤8）、来源标 #source。
// history 条目 {v, had, at}：had=false 表示此前无值（补锚场景），v 省略——
// 无效 QVariant 转 JSON 会整键消失，不用 null 冒充。
bool DataCatalog::updateVersionExtra(const QString &versionId, const QString &key,
                                     const QVariant &value, QString *error)
{
  return paleo::catalog_detail::legacyBool(
      updateVersionExtraResult(versionId, key, value), error);
}

paleo::VoidResult DataCatalog::updateVersionExtraResult(
    const QString &versionId, const QString &key, const QVariant &value)
{
  auto context = paleo::catalog_detail::catalogContext("updateVersionExtra");
  context.insert(QStringLiteral("versionId"), versionId);
  context.insert(QStringLiteral("key"), key);
  if (const auto failure = writePrecheckFailure("updateVersionExtra", context))
    return *failure;
  if (key.isEmpty() || key.contains(QLatin1Char('#')))
  {
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_invalid_argument"),
        QStringLiteral("extra key 不能为空、不能含 '#'（#history/#source 是审计保留字）"),
        context);
  }
  const int row = m_idx->versionRow(versionId);
  if (row < 0 || row >= m_versions.size() || m_versions.at(row).id != versionId)
  {
    return paleo::catalog_detail::catalogError(
        versionId.isEmpty() ? QStringLiteral("catalog_invalid_argument")
                            : QStringLiteral("catalog_not_found"),
        QStringLiteral("unknown version id: %1").arg(versionId), context);
  }
  const CatalogVersion undo = m_versions.at(row);
  CatalogVersion next = undo;
  const QVariant old = next.extra.value(key);
  // 真 no-op：同值重写（含清不存在的键）不动 catalog——不涨 revision、
  // 不留 history 噪声（用户打开编辑器没改值点确定，不是一次编辑）。
  const bool sameValue =
      value.isValid() == old.isValid() &&
      (!value.isValid() || value == old);
  if (sameValue)
    return paleo::catalog_detail::catalogOk();
  if (frozenProvenanceKey(key)) {
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_conflict"),
        QStringLiteral("版本证据快照不可就地修改；请保存新版本: %1").arg(key), context);
  }
  QVariantList history = next.extra.value(QStringLiteral("%1#history").arg(key)).toList();
  QVariantMap entry;
  if (old.isValid())
    entry.insert(QStringLiteral("v"), old);
  entry.insert(QStringLiteral("had"), old.isValid());
  entry.insert(QStringLiteral("at"),
               QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
  history.append(entry);
  while (history.size() > kExtraHistoryKeep)
    history.removeFirst();
  next.extra.insert(QStringLiteral("%1#history").arg(key), history);
  if (value.isValid())
  {
    next.extra.insert(key, value);
    next.extra.insert(QStringLiteral("%1#source").arg(key),
                      QStringLiteral("manual"));
  }
  else
  {
    next.extra.remove(key);
    next.extra.remove(QStringLiteral("%1#source").arg(key));
  }
  m_versions[row] = next;
  m_dirtyVersions.insert(versionId);
  QString saveError;
  if (save(&saveError))
  {
    CatalogOp op;
    op.kind = CatalogOp::Kind::UpdateVersionExtra;
    op.id = versionId;
    op.extraKey = key;
    op.extraValue = value;
    recordOp(std::move(op));
    return paleo::catalog_detail::catalogOk();
  }
  m_versions[row] = undo; // save 失败：内存还原，盘上不动
  return saveWriteFailure(saveError, context);
}

CatalogVersion DataCatalog::versionBySha256(const QString &sha256) const
{
  if (!noteRead("versionBySha256"))
    return {};
  if (sha256.isEmpty())
    return CatalogVersion();
  // WP2：sha 命中行集走索引（旧实现线性全表扫——导入 dedup 每行调一次，
  // N 文件导入即 O(N²)）。行集升序＝表序——「第一个匹配」语义逐字节不变；
  // 命中后照旧复核文件在且字节一致（死路径旧记录不冒充命中）。
  const QVector<int> rows = m_idx->versionRowsForSha(sha256.toLower());
  for (int r : rows)
  {
    const CatalogVersion &v = m_versions.at(r);
    const QString path = versionFilePath(v); // staging：同批新增受管版本在暂存根
    if (path.isEmpty() || !QFileInfo(path).isFile()) continue;
    if (sha256FileHex(path).compare(sha256, Qt::CaseInsensitive) == 0)
      return v;
  }
  return CatalogVersion();
}

bool DataCatalog::removeStaleVersions(const QStringList &versionIds, QString *error)
{
  return paleo::catalog_detail::legacyBool(removeStaleVersionsResult(versionIds), error);
}

paleo::VoidResult DataCatalog::removeStaleVersionsResult(const QStringList &versionIds)
{
  auto context = paleo::catalog_detail::catalogContext("removeStaleVersions");
  context.insert(QStringLiteral("versionIds"), versionIds);
  if (const auto failure = writePrecheckFailure("removeStaleVersions", context))
    return *failure;
  if (m_staging) {
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_unsupported"),
        QStringLiteral("stale removal requires a live catalog and selected versions"),
        context);
  }
  if (versionIds.isEmpty()) {
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_invalid_argument"),
        QStringLiteral("stale removal requires a live catalog and selected versions"),
        context);
  }
  const QSet<QString> selected(versionIds.begin(), versionIds.end());
  for (const QString &id : selected) {
    auto failureContext = context;
    failureContext.insert(QStringLiteral("versionId"), id);
    const CatalogVersion v = versionById(id);
    if (v.id.isEmpty()) {
      return paleo::catalog_detail::catalogError(
          id.isEmpty() ? QStringLiteral("catalog_invalid_argument")
                       : QStringLiteral("catalog_not_found"),
          QStringLiteral("version is not stale DERIVED: %1").arg(id),
          failureContext);
    }
    if (v.stage != QLatin1String("DERIVED") || !v.extra.value(QStringLiteral("stale")).toBool()) {
      return paleo::catalog_detail::catalogError(
          QStringLiteral("catalog_conflict"),
          QStringLiteral("version is not stale DERIVED: %1").arg(id),
          failureContext);
    }
    // 图版证据引用保护：被已存图版结果引用的版本不得经存储治理路径静默删除
    // ——与 removeAssets 同口径（那里护的是资产血统，这里护的是图版证据链）。
    // 存量 stale 版本只标 stale 不标引用，治理预览看不出它仍被图斑引用，
    // 确认回收即让图版的 cited_sources 指向一个不存在的版本。
    const auto retained = paleo::catalog_detail::mapResultRetention(
        v.extra.value(QStringLiteral("retained_by_map_results")));
    if (!retained.isEmpty()) {
      failureContext.insert(QStringLiteral("mapResultToken"), retained.first());
      return paleo::catalog_detail::catalogError(
          QStringLiteral("catalog_conflict"),
          QStringLiteral("version %1 is cited by map result %2 — the saved result still references it")
              .arg(v.id, retained.first()),
          failureContext);
    }
    for (const QString &child : m_idx->childVersionIds(id))
      if (!selected.contains(child)) {
        failureContext.insert(QStringLiteral("childVersionId"), child);
        return paleo::catalog_detail::catalogError(
            QStringLiteral("catalog_conflict"),
            QStringLiteral("version %1 is referenced by retained version %2").arg(id, child),
            failureContext);
      }
  }
  const auto previous = m_versions;
  const auto previousRemoved = m_removedVersions;
  m_versions.erase(std::remove_if(m_versions.begin(), m_versions.end(),
    [&](const auto &v) { return selected.contains(v.id); }), m_versions.end());
  m_removedVersions.unite(selected);
  m_idx->rebuild(m_entities, m_assets, m_versions, m_links);
  QString saveError;
  if (save(&saveError)) { ++m_mutationSeq; return paleo::catalog_detail::catalogOk(); }
  m_versions = previous;
  m_removedVersions = previousRemoved;
  m_idx->rebuild(m_entities, m_assets, m_versions, m_links);
  return saveWriteFailure(saveError, context);
}

bool DataCatalog::updateVersionExtra(const QString &versionId, const QVariantMap &extra, QString *error)
{
  return paleo::catalog_detail::legacyBool(
      updateVersionExtraResult(versionId, extra), error);
}

paleo::VoidResult DataCatalog::updateVersionExtraResult(
    const QString &versionId, const QVariantMap &extra)
{
  auto context = paleo::catalog_detail::catalogContext("updateVersionExtra");
  context.insert(QStringLiteral("versionId"), versionId);
  if (const auto failure = writePrecheckFailure("updateVersionExtra", context))
    return *failure;
  if (versionId.isEmpty())
  {
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_invalid_argument"),
        QStringLiteral("cannot update extra of an empty version id"), context);
  }
  // 保留字口径与单键重载一致：'#' 是 #history/#source 审计命名空间的分隔
  // 符——批量合并通道绕过校验会静默污染审计面（或伪造成 history 条目）。
  for (auto it = extra.cbegin(); it != extra.cend(); ++it)
    if (it.key().isEmpty() || it.key().contains(QLatin1Char('#')))
    {
      auto invalidContext = context;
      invalidContext.insert(QStringLiteral("key"), it.key());
      return paleo::catalog_detail::catalogError(
          QStringLiteral("catalog_invalid_argument"),
          QStringLiteral("extra key 不能为空、不能含 '#'（#history/#source 是审计保留字）: %1")
              .arg(it.key()),
          invalidContext);
    }
  const int row = m_idx->versionRow(versionId);
  if (row < 0 || row >= m_versions.size())
  {
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_not_found"),
        QStringLiteral("unknown version id: %1").arg(versionId), context);
  }
  // 契约同单键重载：save 失败回滚内存（h:160 mutator 契约），成功后逐键
  // 记 journal op（staging 重放不丢 extra 补丁）。
  const QVariantMap prevExtra = m_versions.at(row).extra;
  for (auto it = extra.cbegin(); it != extra.cend(); ++it)
    if (frozenProvenanceKey(it.key()) && prevExtra.value(it.key()) != it.value()) {
      auto conflictContext = context;
      conflictContext.insert(QStringLiteral("key"), it.key());
      return paleo::catalog_detail::catalogError(
          QStringLiteral("catalog_conflict"),
          QStringLiteral("版本证据快照不可就地修改；请保存新版本: %1").arg(it.key()),
          conflictContext);
    }
  // C-5（full-audit-20261021）：真 no-op 短路——与单键重载同口径。查询路径
  // 反复回写同一 patch（如连井剖面岩性装配的落选标注）此前每次都走
  // save + ++mutationSeq + changed：既抬发布闸门又刷 UI 重算。
  {
    bool anyChange = false;
    for (auto it = extra.cbegin(); it != extra.cend(); ++it)
    {
      const QVariant old = prevExtra.value(it.key());
      if (it.value().isValid() != old.isValid() ||
          (it.value().isValid() && it.value() != old))
      {
        anyChange = true;
        break;
      }
    }
    if (!anyChange)
      return paleo::catalog_detail::catalogOk();
  }
  for (auto it = extra.begin(); it != extra.end(); ++it)
    m_versions[row].extra.insert(it.key(), it.value());
  m_dirtyVersions.insert(versionId);
  QString saveError;
  if (save(&saveError))
  {
    ++m_mutationSeq;
    for (auto it = extra.begin(); it != extra.end(); ++it)
    {
      CatalogOp op;
      op.kind = CatalogOp::Kind::UpdateVersionExtra;
      op.id = versionId;
      op.extraKey = it.key();
      op.extraValue = it.value();
      recordOp(std::move(op));
    }
    return paleo::catalog_detail::catalogOk();
  }
  m_versions[row].extra = prevExtra; // save 失败：内存还原，盘上不动
  return saveWriteFailure(saveError, context);
}

bool DataCatalog::updateAssetExtra(const QString &assetId, const QVariantMap &extra, QString *error)
{
  return paleo::catalog_detail::legacyBool(updateAssetExtraResult(assetId, extra), error);
}

paleo::VoidResult DataCatalog::updateAssetExtraResult(
    const QString &assetId, const QVariantMap &extra)
{
  auto context = paleo::catalog_detail::catalogContext("updateAssetExtra");
  context.insert(QStringLiteral("assetId"), assetId);
  if (const auto failure = writePrecheckFailure("updateAssetExtra", context))
    return *failure;
  if (assetId.isEmpty())
  {
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_invalid_argument"),
        QStringLiteral("cannot update extra of an empty asset id"), context);
  }
  const CatalogVersion v = currentVersion(assetId);
  if (v.id.isEmpty())
  {
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_not_found"),
        QStringLiteral("asset has no current version: %1").arg(assetId), context);
  }
  auto result = updateVersionExtraResult(v.id, extra);
  if (!result)
  {
    auto nestedContext = result.context();
    nestedContext.insert(QStringLiteral("assetId"), assetId);
    nestedContext.insert(QStringLiteral("operation"), QStringLiteral("updateAssetExtra"));
    return paleo::catalog_detail::catalogError(result.code(), result.message(), nestedContext);
  }
  return paleo::catalog_detail::catalogOk();
}

QString DataCatalog::resolvedVersionPath(const QString &projectDir, const CatalogVersion &version)
{
  if (version.path.isEmpty()) return QString();
  if (!version.managed) return version.path;
  return paleo::managedpath::resolveManagedPath(projectDir, version.path);
}

QString DataCatalog::sha256FileHex(const QString &path, QString *error, const std::function<bool()> &cancelled)
{
  return paleo::managedpath::sha256FileHex(path, error, cancelled);
}

bool DataCatalog::verifyExternalVersionSha(const CatalogVersion &v, QString *error) const
{
  return verifyExternalSourceFile(projectDir(), v, error);
}

bool DataCatalog::isSafePathSegment(const QString &segment)
{
  return paleo::managedpath::isSafePathSegment(segment);
}

QVector<CatalogVersion> DataCatalog::versionsForAsset(const QString &assetId) const
{
  if (!noteRead("versionsForAsset"))
    return {};
  QVector<CatalogVersion> out;
  const QVector<int> rows = m_idx->versionRowsForAsset(assetId); // D5.1 O(1)+收集
  out.reserve(rows.size());
  for (int r : rows)
    out.append(m_versions.at(r));
  return out;
}

CatalogVersion DataCatalog::versionById(const QString &id) const
{
  if (!noteRead("versionById"))
    return {};
  const int row = m_idx->versionRow(id); // D5.1 O(1)
  return row >= 0 ? m_versions.at(row) : CatalogVersion();
}

AnalysisUnitLineage analysisResultUnitLineage(const DataCatalog *catalog,
    const CatalogVersion &version, paleo::strat::UnitSelection *unit)
{
  if (unit) *unit = {};
  if (!catalog || version.id.isEmpty())
    return AnalysisUnitLineage::BrokenLineage;

  paleo::strat::UnitSelection resolved;
  QSet<QString> seen{version.id};
  QStringList pending;
  CatalogVersion current = version;
  for (;;) {
    if (paleo::strat::isRetiredAnalysisResult(current.extra))
      return AnalysisUnitLineage::RetiredLineage;
    auto field = current.extra.value("unitSelection");
    if (field.isNull() || (field.canConvert<QVariantMap>() && field.toMap().isEmpty()))
      field = current.extra.value("algorithm_parameters").toMap().value("unitSelection");
    const auto metadata = field.toMap();
    // Empty maps occur in legacy products. An explicit scalar or array is a
    // malformed declaration and cannot be replaced by a parent's identity.
    if (!metadata.isEmpty() || (!field.isNull() && !field.canConvert<QVariantMap>())) {
      const auto declared = paleo::strat::fromMap(metadata);
      if (!declared.isValid())
        return AnalysisUnitLineage::MalformedUnit;
      if (resolved.isValid() && resolved != declared)
        return AnalysisUnitLineage::ConflictingUnits;
      if (!resolved.isValid()) resolved = declared;
    } else {
      for (auto it = current.parentVersionIds.crbegin(); it != current.parentVersionIds.crend(); ++it) {
        if (!seen.contains(*it)) {
          seen.insert(*it);
          pending.append(*it);
        }
      }
    }
    if (pending.isEmpty()) {
      if (unit) *unit = resolved;
      return resolved.isValid() ? AnalysisUnitLineage::Consistent
                                : AnalysisUnitLineage::UnscopedLegacy;
    }
    current = catalog->versionById(pending.takeLast());
    if (current.id.isEmpty())
      return AnalysisUnitLineage::BrokenLineage;
  }
}

paleo::strat::UnitSelection analysisResultUnitSelection(const DataCatalog *catalog,
    const CatalogVersion &version, bool *inconsistent)
{
  paleo::strat::UnitSelection resolved;
  const auto lineage = analysisResultUnitLineage(catalog, version, &resolved);
  if (inconsistent)
    *inconsistent = lineage != AnalysisUnitLineage::Consistent &&
                    lineage != AnalysisUnitLineage::UnscopedLegacy;
  return resolved;
}

bool resolveDerivedAnalysisUnit(const DataCatalog *catalog,
    const QStringList &parentVersionIds, const QVariantMap &declaredExtra,
    paleo::strat::UnitSelection *out, bool *conflict)
{
  if (conflict) *conflict = false;
  if (out) *out = {};
  if (!catalog) return false;

  paleo::strat::UnitSelection resolved;
  const auto explicitField = declaredExtra.value(QStringLiteral("unitSelection"));
  // 生产调用常写入空 map 表示“未声明”；只有非空声明才参与一致性校验。
  const bool hasExplicit = !explicitField.isNull() &&
      (!explicitField.canConvert<QVariantMap>() || !explicitField.toMap().isEmpty());
  if (hasExplicit) {
    resolved = paleo::strat::fromMap(explicitField.toMap());
    if (!resolved.isValid()) {
      if (conflict) *conflict = true;
      return false;
    }
  }

  for (const QString &parentId : parentVersionIds) {
    const auto parent = catalog->versionById(parentId);
    if (parent.id.isEmpty()) {
      if (conflict) *conflict = true;
      return false;
    }
    bool inconsistent = false;
    const auto parentUnit = analysisResultUnitSelection(catalog, parent, &inconsistent);
    if (inconsistent) {
      if (conflict) *conflict = true;
      return false;
    }
    if (!parentUnit.isValid()) continue;
    if (resolved.isValid() && resolved != parentUnit) {
      if (conflict) *conflict = true;
      return false;
    }
    if (!resolved.isValid()) resolved = parentUnit;
  }
  if (out) *out = resolved;
  return true;
}

CatalogVersion DataCatalog::currentVersion(const QString &assetId) const
{
  if (!noteRead("currentVersion"))
    return {};
  const int row = m_idx->currentVersionRow(assetId);
  return row < 0 ? CatalogVersion{} : m_versions.at(row);
}

QString DataCatalog::managedPath(const QString &stage, const QString &assetId,
                                 const QString &versionId, const QString &fileName)
{
  // §3：任一段不是合法路径段就回空串——catalog 拒绝产出坏路径。
  if (!isSafePathSegment(stage) || !isSafePathSegment(assetId) ||
      !isSafePathSegment(versionId) || !isSafePathSegment(fileName))
    return QString();
  return QStringLiteral("%1/%2/%3/%4").arg(stage.toLower(), assetId, versionId, fileName);
}

QString DataCatalog::nextVersionId()
{
  if (!noteRead("nextVersionId"))
    return {};
  ++m_mutationSeq; // 分配 id 也是 owner 侧状态变化（提交基线要看见）
  QString id;
  do { id = QStringLiteral("ver-%1").arg(++m_versionSeq); }
  while (!versionById(id).id.isEmpty());
  return id;
}
