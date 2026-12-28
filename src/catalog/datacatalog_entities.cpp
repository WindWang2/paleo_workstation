// 层：数据
#include "datacatalog.h"
#include "catalogindex.h"
#include "areawellprojection.h"
#include "catalogresult_internal.h"

// 实体族（方向 99 拆分）：addEntity/hasEntity/entities/entityById/井名规范化
// 匹配/前缀 id 分配。查询事实源是内存四表 + D5 邻接索引。

bool DataCatalog::addEntity(const CatalogEntity &e, QString *error)
{
  return paleo::catalog_detail::legacyBool(addEntityResult(e), error);
}

paleo::VoidResult DataCatalog::addEntityResult(const CatalogEntity &e)
{
  auto context = paleo::catalog_detail::catalogContext("addEntity");
  context.insert(QStringLiteral("entityId"), e.id);
  context.insert(QStringLiteral("entityType"), e.entityType);
  if (const auto failure = writePrecheckFailure("addEntity", context))
    return *failure;
  if (e.id.isEmpty() || hasEntity(e.id))
  {
    return paleo::catalog_detail::catalogError(
        e.id.isEmpty() ? QStringLiteral("catalog_invalid_argument")
                       : QStringLiteral("catalog_conflict"),
        QStringLiteral("entity id empty or duplicate: %1").arg(e.id), context);
  }
  m_entities.append(e);
  m_idx->entityAdded(m_entities.size() - 1, e.id, e.entityType); // D5.2 增量
  m_idx->entityMetadataChanged(m_entities.size() - 1, e);
  m_dirtyEntities.insert(e.id);
  QString saveError;
  if (save(&saveError))
  {
    CatalogOp op;
    op.kind = CatalogOp::Kind::AddEntity;
    op.entity = e;
    recordOp(std::move(op));
    return paleo::catalog_detail::catalogOk();
  }
  m_entities.removeLast();
  m_idx->rebuild(m_entities, m_assets, m_versions, m_links); // 回滚——罕见路径全量换正确性
  return saveWriteFailure(saveError, context);
}

bool DataCatalog::updateEntity(const CatalogEntity &e, QString *error)
{
  return paleo::catalog_detail::legacyBool(updateEntityResult(e), error);
}

paleo::VoidResult DataCatalog::updateEntityResult(const CatalogEntity &e)
{
  auto context = paleo::catalog_detail::catalogContext("updateEntity");
  context.insert(QStringLiteral("entityId"), e.id);
  context.insert(QStringLiteral("entityType"), e.entityType);
  if (const auto failure = writePrecheckFailure("updateEntity", context))
    return *failure;
  const int row = m_idx->entityRow(e.id);
  if (e.id.isEmpty() || row < 0)
  {
    return paleo::catalog_detail::catalogError(
        e.id.isEmpty() ? QStringLiteral("catalog_invalid_argument")
                       : QStringLiteral("catalog_not_found"),
        QStringLiteral("updateEntity: unknown entity id: %1").arg(e.id), context);
  }
  if (m_entities.at(row).entityType != e.entityType)
  {
    // 索引按 (id,type) 键——改类型会让 D5 邻接索引失真；类型不可经更新改换。
    return paleo::catalog_detail::catalogError(
        QStringLiteral("catalog_conflict"),
        QStringLiteral("updateEntity: entityType mismatch for %1").arg(e.id), context);
  }
  const CatalogEntity old = m_entities.at(row);
  m_entities[row] = e; // 行位不动：m_entityRow/m_entitiesByType 索引无需维护
  m_idx->entityMetadataChanged(row, e);
  m_dirtyEntities.insert(e.id);
  QString saveError;
  if (save(&saveError))
  {
    CatalogOp op;
    op.kind = CatalogOp::Kind::UpdateEntity;
    op.entity = e;
    recordOp(std::move(op));
    return paleo::catalog_detail::catalogOk();
  }
  m_entities[row] = old; // 回滚
  m_idx->entityMetadataChanged(row, old);
  return saveWriteFailure(saveError, context);
}

bool DataCatalog::hasEntity(const QString &id) const
{
  if (!noteRead("hasEntity"))
    return false;
  return m_idx->entityRow(id) >= 0; // D5.1 O(1)
}

QVector<CatalogEntity> DataCatalog::entities(const QString &entityType) const
{
  if (!noteRead("entities"))
    return {};
  QVector<CatalogEntity> out;
  if (entityType.isEmpty()) {
    out = m_entities; projectAreaWells(projectDir(), out); return out;
  }
  const QVector<int> rows = m_idx->entityRowsByType(entityType); // D5.1
  out.reserve(rows.size());
  for (int r : rows)
    out.append(m_entities.at(r));
  if (entityType == "well") projectAreaWells(projectDir(), out);
  return out;
}

CatalogEntity DataCatalog::entityById(const QString &id) const
{
  if (!noteRead("entityById"))
    return {};
  const int row = m_idx->entityRow(id); // D5.1 O(1)
  return row >= 0 ? projectAreaWell(projectDir(), m_entities.at(row)) : CatalogEntity();
}

CatalogEntity DataCatalog::storedEntityById(const QString &id) const
{
  if (!noteRead("storedEntityById"))
    return {};
  const int row = m_idx->entityRow(id);
  return row >= 0 ? m_entities.at(row) : CatalogEntity();
}

QString DataCatalog::normalizeWellName(const QString &name)
{
  QString out;
  out.reserve(name.size());
  for (const QChar c : name)
  {
    if (c.isSpace() || c == QLatin1Char('-') || c == QLatin1Char('_'))
      continue;
    out.append(c.toLower());
  }
  return out;
}

QStringList DataCatalog::wellsMatchingName(const QString &name) const
{
  if (!noteRead("wellsMatchingName"))
    return {};
  const QString needle = normalizeWellName(name);
  if (needle.isEmpty())
    return {};
  return matchingAreaWellIds(projectDir(), needle, *m_idx, m_entities);
}

QString DataCatalog::nextEntityId(const QString &prefix)
{
  if (!noteRead("nextEntityId"))
    return {};
  ++m_mutationSeq; // 分配 id 也是 owner 侧状态变化（提交基线要看见）
  // WP2：前缀最大序号走索引（旧实现线性扫全实体表——导入井/辅助实体逐个
  // 调用即 O(N²)）。语义等价：只认「prefix 后跟 '-' 且余段纯数字」的既有 id。
  const int max = m_idx->maxEntitySeqForPrefix(prefix);
  return QStringLiteral("%1-%2").arg(prefix).arg(max + 1);
}
