// 层：数据
#include "datacatalog_read.h"

#include "datacatalog.h"

DataCatalogRead::DataCatalogRead(const DataCatalog *catalog) noexcept
    : m_catalog(catalog)
{
}

bool DataCatalogRead::isNull() const noexcept
{
  return m_catalog.isNull();
}

void DataCatalogRead::clear() noexcept
{
  m_catalog.clear();
}

void DataCatalogRead::reset(const DataCatalog *catalog) noexcept
{
  m_catalog = catalog;
}

const DataCatalog *DataCatalogRead::data() const noexcept
{
  return m_catalog.data();
}

#define FWD0(ret, name, empty) \
  ret DataCatalogRead::name() const \
  { \
    if (!m_catalog) \
      return empty; \
    return m_catalog->name(); \
  }

#define FWD1(ret, name, t1, a1, empty) \
  ret DataCatalogRead::name(t1 a1) const \
  { \
    if (!m_catalog) \
      return empty; \
    return m_catalog->name(a1); \
  }

#define FWD2(ret, name, t1, a1, t2, a2, empty) \
  ret DataCatalogRead::name(t1 a1, t2 a2) const \
  { \
    if (!m_catalog) \
      return empty; \
    return m_catalog->name(a1, a2); \
  }

#define FWD3(ret, name, t1, a1, t2, a2, t3, a3, empty) \
  ret DataCatalogRead::name(t1 a1, t2 a2, t3 a3) const \
  { \
    if (!m_catalog) \
      return empty; \
    return m_catalog->name(a1, a2, a3); \
  }

#define FWD4(ret, name, t1, a1, t2, a2, t3, a3, t4, a4, empty) \
  ret DataCatalogRead::name(t1 a1, t2 a2, t3 a3, t4 a4) const \
  { \
    if (!m_catalog) \
      return empty; \
    return m_catalog->name(a1, a2, a3, a4); \
  }

FWD0(bool, isOpen, false)
FWD0(bool, refusesWrites, true)
FWD0(QString, openError, {})
FWD0(QString, catalogPath, {})
FWD0(QString, projectDir, {})
FWD0(QString, sqliteCatalogPath, {})
FWD0(bool, isLockedReadOnly, false)
FWD0(bool, recoveredFromBackup, false)
FWD0(QString, lastBackupRecoveryReason, {})
FWD0(int, catalogRevision, 0)
FWD0(quint64, mutationSeq, 0)
FWD0(int, backupKeepCount, 0)
FWD0(bool, hasActiveBatch, false)
QVector<CatalogAsset> DataCatalogRead::assets() const
{
  if (!m_catalog)
    return {};
  return m_catalog->assets();
}
QVector<CatalogVersion> DataCatalogRead::versions() const
{
  if (!m_catalog)
    return {};
  return m_catalog->versions();
}
QVector<EntityAssetLink> DataCatalogRead::links() const
{
  if (!m_catalog)
    return {};
  return m_catalog->links();
}
QVector<EntityAssetLink> DataCatalogRead::unresolvedLinks() const
{
  if (!m_catalog)
    return {};
  return m_catalog->unresolvedLinks();
}
QVector<EntityAssetLink> DataCatalogRead::invalidRoleLinks() const
{
  if (!m_catalog)
    return {};
  return m_catalog->invalidRoleLinks();
}
QHash<QString, int> DataCatalogRead::entityCountsByType() const
{
  if (!m_catalog)
    return {};
  return m_catalog->entityCountsByType();
}
QHash<QString, int> DataCatalogRead::assetCountsByType() const
{
  if (!m_catalog)
    return {};
  return m_catalog->assetCountsByType();
}
QSet<QString> DataCatalogRead::timeDepthConsumers() const
{
  if (!m_catalog)
    return {};
  return m_catalog->timeDepthConsumers();
}
FWD0(bool, isStaging, false)
QVector<CatalogOp> DataCatalogRead::journal() const
{
  if (!m_catalog)
    return {};
  return m_catalog->journal();
}

bool DataCatalogRead::exportCatalogJson(const QString &path, QString *error) const
{
  if (!m_catalog) {
    if (error)
      *error = QStringLiteral("catalog is null");
    return false;
  }
  return m_catalog->exportCatalogJson(path, error);
}

const RoleRegistry &DataCatalogRead::roleRegistry() const
{
  if (!m_catalog) {
    static const RoleRegistry kDefaults = RoleRegistry::defaults();
    return kDefaults;
  }
  return m_catalog->roleRegistry();
}

bool DataCatalogRead::indexHealthy(QString *mismatch) const
{
  if (!m_catalog) {
    if (mismatch)
      *mismatch = QStringLiteral("catalog is null");
    return false;
  }
  return m_catalog->indexHealthy(mismatch);
}

FWD1(CatalogProjectionCheckpoint, projectionCheckpoint, const QString &, projection, {})
FWD1(QVector<CatalogEntity>, storedEntities, const QString &, entityType, {})
FWD1(CatalogVersion, versionBySha256, const QString &, sha256, {})
FWD1(bool, hasEntity, const QString &, id, false)
FWD1(QVector<CatalogEntity>, entities, const QString &, entityType, {})
FWD1(CatalogEntity, entityById, const QString &, id, {})
FWD1(CatalogEntity, storedEntityById, const QString &, id, {})
FWD1(CatalogAsset, assetById, const QString &, id, {})
FWD1(QVector<CatalogVersion>, versionsForAsset, const QString &, assetId, {})
FWD1(CatalogVersion, versionById, const QString &, id, {})
FWD1(CatalogVersion, currentVersion, const QString &, assetId, {})
FWD1(QVector<EntityAssetLink>, linksForEntity, const QString &, entityId, {})
FWD1(QVector<EntityAssetLink>, linksForAsset, const QString &, assetId, {})
FWD1(QVector<CatalogVersion>, downstreamClosure, const QString &, versionId, {})
FWD1(QSet<QString>, timeDepthConsumersForSlot, const QString &, slot, {})
FWD1(QSet<QString>, timeDepthConsumersForTable, qlonglong, tableId, {})
FWD1(QStringList, wellsMatchingName, const QString &, name, {})
FWD1(bool, isStagedVersion, const QString &, versionId, false)
FWD1(QString, versionFilePath, const CatalogVersion &, v, {})

bool DataCatalogRead::verifyExternalVersionSha(const CatalogVersion &version, QString *error) const
{
  if (!m_catalog) {
    if (error)
      *error = QStringLiteral("catalog is null");
    return false;
  }
  return m_catalog->verifyExternalVersionSha(version, error);
}

CatalogPage<CatalogEntity> DataCatalogRead::entityPage(const QString &type, const QString &after, int limit) const
{
  if (!m_catalog)
    return {};
  return m_catalog->entityPage(type, after, limit);
}
CatalogPage<CatalogAsset> DataCatalogRead::assetPage(const QString &type, const QString &after, int limit) const
{
  if (!m_catalog)
    return {};
  return m_catalog->assetPage(type, after, limit);
}
CatalogPage<EntityAssetLink> DataCatalogRead::linkPage(const QString &entityId, const QString &role, const QString &after, int limit) const
{
  if (!m_catalog)
    return {};
  return m_catalog->linkPage(entityId, role, after, limit);
}
CatalogPage<EntityAssetLink> DataCatalogRead::assetLinkPage(const QString &assetId, const QString &role, const QString &after,
                                                            int limit, int maxScan, bool *cursorValid) const
{
  if (!m_catalog)
    return {};
  return m_catalog->assetLinkPage(assetId, role, after, limit, maxScan, cursorValid);
}
CatalogPage<QString> DataCatalogRead::versionParentsPage(const QString &id, const QString &after, int limit) const
{
  if (!m_catalog)
    return {};
  return m_catalog->versionParentsPage(id, after, limit);
}
CatalogPage<QString> DataCatalogRead::versionChildrenPage(const QString &id, const QString &after, int limit) const
{
  if (!m_catalog)
    return {};
  return m_catalog->versionChildrenPage(id, after, limit);
}
CatalogPage<CatalogEntity> DataCatalogRead::wellNamePage(const QString &normalizedName, const QString &after, int limit) const
{
  if (!m_catalog)
    return {};
  return m_catalog->wellNamePage(normalizedName, after, limit);
}
CatalogPage<CatalogEntity> DataCatalogRead::modelWellPage(qlonglong id, const QString &after, int limit) const
{
  if (!m_catalog)
    return {};
  return m_catalog->modelWellPage(id, after, limit);
}
CatalogPage<CatalogAsset> DataCatalogRead::assetNamePage(const QString &name, const QString &after, int limit) const
{
  if (!m_catalog)
    return {};
  return m_catalog->assetNamePage(name, after, limit);
}

PublicationLookup DataCatalogRead::publication(const QString &documentId, const QString &operationId,
                                               const QString &requestHash) const
{
  if (!m_catalog)
    return {};
  return m_catalog->publication(documentId, operationId, requestHash);
}

QSet<QString> DataCatalogRead::timeDepthConsumersForObjects(const QSet<qlonglong> &sourceIds, qlonglong volumeId) const
{
  if (!m_catalog)
    return {};
  return m_catalog->timeDepthConsumersForObjects(sourceIds, volumeId);
}

bool DataCatalogRead::writeWellsGeoJson(const QString &path, QString *error) const
{
  if (!m_catalog) {
    if (error)
      *error = QStringLiteral("catalog is null");
    return false;
  }
  return m_catalog->writeWellsGeoJson(path, error);
}
bool DataCatalogRead::writeSurveyGeoJson(const QString &path, QString *error) const
{
  if (!m_catalog) {
    if (error)
      *error = QStringLiteral("catalog is null");
    return false;
  }
  return m_catalog->writeSurveyGeoJson(path, error);
}

QString DataCatalogRead::resolvedVersionPath(const QString &projectDir, const CatalogVersion &version)
{
  return DataCatalog::resolvedVersionPath(projectDir, version);
}
QString DataCatalogRead::sha256FileHex(const QString &path, QString *error,
                                       const std::function<bool()> &cancelled)
{
  return DataCatalog::sha256FileHex(path, error, cancelled);
}
bool DataCatalogRead::isSafePathSegment(const QString &segment)
{
  return DataCatalog::isSafePathSegment(segment);
}
QString DataCatalogRead::normalizeWellName(const QString &name)
{
  return DataCatalog::normalizeWellName(name);
}
QString DataCatalogRead::managedPath(const QString &stage, const QString &assetId,
                                     const QString &versionId, const QString &fileName)
{
  return DataCatalog::managedPath(stage, assetId, versionId, fileName);
}
QString DataCatalogRead::localGridCrsWkt()
{
  return DataCatalog::localGridCrsWkt();
}
int DataCatalogRead::threadViolationCount()
{
  return DataCatalog::threadViolationCount();
}
void DataCatalogRead::resetThreadViolationCount()
{
  DataCatalog::resetThreadViolationCount();
}

#undef FWD0
#undef FWD1
#undef FWD2
#undef FWD3
#undef FWD4
