// 层：数据
#pragma once

// DataCatalog 读侧窄接口（模块化 P1）：转发代理，不改 DataCatalog 继承/ABI。
// 调用方只 #include 本头即可调用只读查询；实现落在 datacatalog_read.cpp
//（该 TU 才拉齐完整 datacatalog.h）。写操作仍只在 DataCatalog 上。
//
// CatalogQuery::operator->() 返回 const DataCatalogRead*，因此持有
// CatalogQuery 并做 query->xxx() 的 TU 不再需要完整 DataCatalog 类声明。

#include "datacatalog_types.h"
#include "catalogpage.h"
#include "projectioncheckpoint.h"
#include "publicationreceipt.h"
#include "roleregistry.h"
#include "metadata/localgridcrs.h"

#include <QHash>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVector>

#include <functional>

class DataCatalog;

class DataCatalogRead
{
  public:
    DataCatalogRead() noexcept = default;
    explicit DataCatalogRead(const DataCatalog *catalog) noexcept;
    DataCatalogRead(const DataCatalogRead &) noexcept = default;
    DataCatalogRead &operator=(const DataCatalogRead &) noexcept = default;

    bool isNull() const noexcept;
    explicit operator bool() const noexcept { return !isNull(); }
    void clear() noexcept;
    void reset(const DataCatalog *catalog) noexcept;

    const DataCatalog *data() const noexcept;
    const DataCatalog *get() const noexcept { return data(); }
    explicit operator const DataCatalog *() const noexcept { return data(); }

    bool isOpen() const;
    bool refusesWrites() const;
    QString openError() const;
    QString catalogPath() const;
    QString projectDir() const;
    QString sqliteCatalogPath() const;
    bool exportCatalogJson(const QString &path, QString *error = nullptr) const;
    bool isLockedReadOnly() const;
    bool recoveredFromBackup() const;
    QString lastBackupRecoveryReason() const;
    int catalogRevision() const;
    quint64 mutationSeq() const;
    const RoleRegistry &roleRegistry() const;
    QHash<QString, int> entityCountsByType() const;
    bool indexHealthy(QString *mismatch = nullptr) const;
    int backupKeepCount() const;
    QVector<EntityAssetLink> invalidRoleLinks() const;
    bool hasActiveBatch() const;
    CatalogProjectionCheckpoint projectionCheckpoint(const QString &projection) const;
    QVector<CatalogEntity> storedEntities(const QString &entityType = {}) const;

    CatalogVersion versionBySha256(const QString &sha256) const;
    static QString resolvedVersionPath(const QString &projectDir, const CatalogVersion &version);
    bool verifyExternalVersionSha(const CatalogVersion &version, QString *error = nullptr) const;
    static QString sha256FileHex(const QString &path, QString *error = nullptr,
                                 const std::function<bool()> &cancelled = {});
    static bool isSafePathSegment(const QString &segment);

    bool hasEntity(const QString &id) const;
    QVector<CatalogEntity> entities(const QString &entityType = QString()) const;
    CatalogEntity entityById(const QString &id) const;
    CatalogEntity storedEntityById(const QString &id) const;
    CatalogPage<CatalogEntity> entityPage(const QString &type, const QString &after, int limit) const;
    CatalogPage<CatalogAsset> assetPage(const QString &type, const QString &after, int limit) const;
    CatalogPage<EntityAssetLink> linkPage(const QString &entityId, const QString &role, const QString &after, int limit) const;
    CatalogPage<EntityAssetLink> assetLinkPage(const QString &assetId, const QString &role, const QString &after,
                                               int limit, int maxScan = 256, bool *cursorValid = nullptr) const;
    CatalogPage<QString> versionParentsPage(const QString &id, const QString &after, int limit) const;
    CatalogPage<QString> versionChildrenPage(const QString &id, const QString &after, int limit) const;
    QHash<QString, int> assetCountsByType() const;
    CatalogPage<CatalogEntity> wellNamePage(const QString &normalizedName, const QString &after, int limit) const;
    CatalogPage<CatalogEntity> modelWellPage(qlonglong id, const QString &after, int limit) const;
    CatalogPage<CatalogAsset> assetNamePage(const QString &name, const QString &after, int limit) const;
    QVector<CatalogAsset> assets() const;
    CatalogAsset assetById(const QString &id) const;
    QVector<CatalogVersion> versionsForAsset(const QString &assetId) const;
    QVector<CatalogVersion> versions() const;
    CatalogVersion versionById(const QString &id) const;
    PublicationLookup publication(const QString &documentId, const QString &operationId,
                                  const QString &requestHash) const;
    CatalogVersion currentVersion(const QString &assetId) const;
    QVector<EntityAssetLink> linksForEntity(const QString &entityId) const;
    QVector<EntityAssetLink> linksForAsset(const QString &assetId) const;
    QVector<EntityAssetLink> links() const;
    QVector<EntityAssetLink> unresolvedLinks() const;
    QVector<CatalogVersion> downstreamClosure(const QString &versionId) const;
    QSet<QString> timeDepthConsumers() const;
    QSet<QString> timeDepthConsumersForSlot(const QString &slot) const;
    QSet<QString> timeDepthConsumersForTable(qlonglong tableId) const;
    QSet<QString> timeDepthConsumersForObjects(const QSet<qlonglong> &sourceIds, qlonglong volumeId) const;
    static QString normalizeWellName(const QString &name);
    QStringList wellsMatchingName(const QString &name) const;
    static QString managedPath(const QString &stage, const QString &assetId,
                               const QString &versionId, const QString &fileName);
    bool writeWellsGeoJson(const QString &path, QString *error = nullptr) const;
    bool writeSurveyGeoJson(const QString &path, QString *error = nullptr) const;
    static QString localGridCrsWkt();
    static int threadViolationCount();
    static void resetThreadViolationCount();
    bool isStaging() const;
    QVector<CatalogOp> journal() const;
    bool isStagedVersion(const QString &versionId) const;
    QString versionFilePath(const CatalogVersion &v) const;

  private:
    QPointer<const DataCatalog> m_catalog;
};
