// 层：数据
#include "datacatalog.h"
#include "catalogresult_internal.h"
#include "datacatalog_internal.h"

#include <QSet>

#include <algorithm>

// 资产族（方向 99 拆分）：addAsset/assets/assetById/物理删除（方向 30 回收站
// 的 catalog 面）/受 "ast-N" id 分配。

bool DataCatalog::addAsset(const CatalogAsset &a, QString *error)
{
  return paleo::catalog_detail::legacyBool(addAssetResult(a), error);
}

paleo::VoidResult DataCatalog::addAssetResult(const CatalogAsset &a)
{
  auto context = paleo::catalog_detail::catalogContext("addAsset");
  context.insert(QStringLiteral("assetId"), a.id);
  if (const auto failure = writePrecheckFailure("addAsset", context))
    return *failure;
  if (a.id.isEmpty() || !assetById(a.id).id.isEmpty())
  {
    return paleo::catalog_detail::catalogError(
        a.id.isEmpty() ? QStringLiteral("catalog_invalid_argument")
                       : QStringLiteral("catalog_conflict"),
        QStringLiteral("asset id is empty or duplicate: %1").arg(a.id), context);
  }
  // T17 同型：显式给的 "ast-N" 也推进序号——否则 nextAssetId() 回发已用 id。
  {
    bool ok = false;
    const int n = a.id.startsWith(QStringLiteral("ast-")) ? a.id.mid(4).toInt(&ok) : 0;
    if (ok && n > 0)
      m_assetSeq = qMax(m_assetSeq, n);
  }
  m_assets.append(a);
  m_idx->assetAdded(m_assets.size() - 1, a.id, a.type); // D5.2
  m_idx->assetMetadataChanged(m_assets.size() - 1, a);
  m_dirtyAssets.insert(a.id);
  QString saveError;
  if (save(&saveError))
  {
    CatalogOp op;
    op.kind = CatalogOp::Kind::AddAsset;
    op.asset = a;
    recordOp(std::move(op));
    return paleo::catalog_detail::catalogOk();
  }
  m_assets.removeLast();
  m_idx->rebuild(m_entities, m_assets, m_versions, m_links);
  return saveWriteFailure(saveError, context);
}

QVector<CatalogAsset> DataCatalog::assets() const
{
  if (!noteRead("assets"))
    return {};
  return m_assets;
}

CatalogAsset DataCatalog::assetById(const QString &id) const
{
  if (!noteRead("assetById"))
    return {};
  const int row = m_idx->assetRow(id); // D5.1 O(1)
  return row >= 0 ? m_assets.at(row) : CatalogAsset();
}

// ---- 方向 30：物理删除资产（回收站「物理删除」的 catalog 面）----
bool DataCatalog::removeAsset(const QString &assetId, QString *error)
{
  return paleo::catalog_detail::legacyBool(removeAssetResult(assetId), error);
}

paleo::VoidResult DataCatalog::removeAssetResult(const QString &assetId)
{
  auto result = removeAssetsResult({assetId});
  if (!result)
  {
    auto context = result.context();
    context.remove(QStringLiteral("assetIds")); // 单数 API 不泄漏委托实现合成的批量输入
    context.insert(QStringLiteral("assetId"), assetId);
    context.insert(QStringLiteral("operation"), QStringLiteral("removeAsset"));
    return paleo::catalog_detail::catalogError(result.code(), result.message(), context);
  }
  return result;
}

bool DataCatalog::removeAssets(const QStringList &assetIds, QString *error)
{
  return paleo::catalog_detail::legacyBool(removeAssetsResult(assetIds), error);
}

paleo::VoidResult DataCatalog::removeAssetsResult(const QStringList &assetIds)
{
  auto context = paleo::catalog_detail::catalogContext("removeAssets");
  context.insert(QStringLiteral("assetIds"), assetIds);
  if (const auto failure = writePrecheckFailure("removeAssets", context))
    return *failure;
  if (m_staging)
  {
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_unsupported"),
        QStringLiteral("staging copy does not support removeAsset (journal has no delete op)"),
        context);
  }
  const QSet<QString> selected(assetIds.begin(), assetIds.end());
  if (selected.isEmpty()) return paleo::catalog_detail::catalogOk();
  for (const QString &assetId : selected)
    if (assetById(assetId).id.isEmpty()) {
      auto failureContext = context;
      failureContext.insert(QStringLiteral("assetId"), assetId);
      return paleo::catalog_detail::catalogError(
          assetId.isEmpty() ? QStringLiteral("catalog_invalid_argument")
                            : QStringLiteral("catalog_not_found"),
          QStringLiteral("asset not found: %1").arg(assetId), failureContext);
    }
  // 血缘保护：待删版本被他资产的版本列为 parentVersionIds → 拒绝。
  // 同资产互引不拦（随资产一起删）。
  QVector<CatalogVersion> doomedVersions;
  for (const auto &v : m_versions) if (selected.contains(v.assetId)) doomedVersions.append(v);
  for (const CatalogVersion &v : doomedVersions) {
    auto failureContext = context;
    failureContext.insert(QStringLiteral("assetId"), v.assetId);
    failureContext.insert(QStringLiteral("versionId"), v.id);
    const auto retained =
        paleo::catalog_detail::mapResultRetention(v.extra.value(QStringLiteral("retained_by_map_results")));
    if (!retained.isEmpty()) {
      failureContext.insert(QStringLiteral("mapResultToken"), retained.first());
      return paleo::catalog_detail::catalogError(
          QStringLiteral("catalog_conflict"),
          QStringLiteral("version %1 is cited by map result %2 — the saved result still references it")
              .arg(v.id, retained.first()),
          failureContext);
    }
    for (const QString &cid : m_idx->childVersionIds(v.id))
    {
      const int row = m_idx->versionRow(cid);
      if (row < 0 || selected.contains(m_versions.at(row).assetId))
        continue;
      failureContext.insert(QStringLiteral("childVersionId"), cid);
      failureContext.insert(QStringLiteral("referencingAssetId"), m_versions.at(row).assetId);
      return paleo::catalog_detail::catalogError(
          QStringLiteral("catalog_conflict"),
          QStringLiteral("version %1 (v%2) is referenced as parent by "
                         "asset %3 — delete the derived asset first")
              .arg(v.id, QString::number(v.versionNumber),
                   m_versions.at(row).assetId),
          failureContext);
    }
  }
  // 回滚快照：删除是罕见路径，O(N) 拷贝换 save 失败时的精确还原（与
  // 索引 rebuild 的「罕见路径花全量换正确性」同一纪律）。
  const QVector<CatalogAsset> prevAssets = m_assets;
  const QVector<CatalogVersion> prevVersions = m_versions;
  const QVector<EntityAssetLink> prevLinks = m_links;
  const CatalogIndex prevIdx = *m_idx;
  const bool prevLinksFullRewrite = m_linksFullRewrite;
  // Compact once: interleaved bulk removals must not repeatedly shift tails.
  m_links.erase(std::remove_if(m_links.begin(), m_links.end(),
    [&](const auto &l) { return selected.contains(l.assetId); }), m_links.end());
  m_versions.erase(std::remove_if(m_versions.begin(), m_versions.end(),
    [&](const auto &v) { return selected.contains(v.assetId); }), m_versions.end());
  m_assets.erase(std::remove_if(m_assets.begin(), m_assets.end(),
    [&](const auto &a) { return selected.contains(a.id); }), m_assets.end());
  m_idx->rebuild(m_entities, m_assets, m_versions, m_links);
  const auto previousRemovedAssets = m_removedAssets;
  const auto previousRemovedVersions = m_removedVersions;
  m_removedAssets.unite(selected);
  for (const CatalogVersion &v : doomedVersions)
    m_removedVersions.insert(v.id);
  m_linksFullRewrite = true;
  QString saveError;
  if (save(&saveError))
  {
    ++m_mutationSeq; // 同 mutator 口径：成功变更推进基线序号（无 journal op）
    return paleo::catalog_detail::catalogOk();
  }
  m_assets = prevAssets;
  m_versions = prevVersions;
  m_links = prevLinks;
  *m_idx = prevIdx;
  m_removedAssets = previousRemovedAssets;
  m_removedVersions = previousRemovedVersions;
  m_linksFullRewrite = prevLinksFullRewrite;
  return saveWriteFailure(saveError, context);
}

// 数据对象重命名（方向：数据资产自定义名称）：就地更新 displayName，
// 物理文件名不动。契约同 removeAssets——staging 副本拒绝（journal 无此 op），
// save 失败内存还原；同名是真 no-op，不落盘不空涨 revision。
bool DataCatalog::renameAsset(const QString &assetId, const QString &newName, QString *error)
{
  return paleo::catalog_detail::legacyBool(renameAssetResult(assetId, newName), error);
}

paleo::VoidResult DataCatalog::renameAssetResult(const QString &assetId, const QString &newName)
{
  auto context = paleo::catalog_detail::catalogContext("renameAsset");
  context.insert(QStringLiteral("assetId"), assetId);
  if (const auto failure = writePrecheckFailure("renameAsset", context))
    return *failure;
  if (m_staging)
  {
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_unsupported"),
        QStringLiteral("staging copy does not support renameAsset (journal has no rename op)"),
        context);
  }
  const QString trimmed = newName.trimmed();
  if (trimmed.isEmpty())
  {
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_invalid_argument"),
        QStringLiteral("asset display name must not be empty"), context);
  }
  const int row = m_idx->assetRow(assetId);
  if (row < 0)
  {
    return paleo::catalog_detail::catalogError(
        assetId.isEmpty() ? QStringLiteral("catalog_invalid_argument")
                          : QStringLiteral("catalog_not_found"),
        QStringLiteral("asset not found: %1").arg(assetId), context);
  }
  if (m_assets.at(row).displayName == trimmed)
    return paleo::catalog_detail::catalogOk(); // 无操作成功：不落盘不涨 revision
  const QString prev = m_assets.at(row).displayName;
  m_assets[row].displayName = trimmed;
  m_idx->assetMetadataChanged(row, m_assets.at(row));
  m_dirtyAssets.insert(assetId);
  QString saveError;
  if (save(&saveError))
  {
    ++m_mutationSeq; // 同 removeAssets 口径：成功变更推进基线序号（无 journal op）
    return paleo::catalog_detail::catalogOk();
  }
  m_assets[row].displayName = prev;
  m_idx->assetMetadataChanged(row, m_assets.at(row));
  return saveWriteFailure(saveError, context);
}

QString DataCatalog::nextAssetId()
{
  if (!noteRead("nextAssetId"))
    return {};
  ++m_mutationSeq; // 分配 id 也是 owner 侧状态变化（提交基线要看见）
  QString id;
  do { id = QStringLiteral("ast-%1").arg(++m_assetSeq); }
  while (!assetById(id).id.isEmpty());
  return id;
}
