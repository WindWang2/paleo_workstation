// 层：数据
#pragma once

// ICatalogReader — DataCatalog 纯只读查询虚接口（PR-1.1）。
// 供只读面板、服务层与单元测试通过窄接口消费目录查询，不暴露写方法、
// CatalogStore 或 CatalogIndex 实现细节。
// DataCatalog 继承本接口（PALEO_RUNTIME_EXPORT 锚定 DLL/SO 虚表导出）。

#include "domain/paleoexport.h"
#include "catalog_ids.h"
#include "mapping_catalog_types.h"
#include "seismic_catalog_types.h"
#include "well_catalog_types.h"

#include <QHash>
#include <QString>
#include <QStringList>
#include <QVector>

namespace paleo::catalog
{

class PALEO_RUNTIME_EXPORT ICatalogReader
{
  public:
    virtual ~ICatalogReader();

    virtual bool isOpen() const = 0;
    virtual bool refusesWrites() const = 0;
    virtual bool isLockedReadOnly() const = 0;
    virtual QString projectDir() const = 0;
    virtual QString catalogPath() const = 0;
    virtual int catalogRevision() const = 0;
    virtual quint64 mutationSeq() const = 0;

    virtual bool hasEntity(const QString &id) const = 0;
    virtual QVector<CatalogEntity> entities(const QString &entityType = QString()) const = 0;
    virtual CatalogEntity entityById(const QString &id) const = 0;

    virtual QVector<CatalogAsset> assets() const = 0;
    virtual CatalogAsset assetById(const QString &id) const = 0;

    virtual QVector<CatalogVersion> versionsForAsset(const QString &assetId) const = 0;
    virtual CatalogVersion versionById(const QString &id) const = 0;
    virtual CatalogVersion currentVersion(const QString &assetId) const = 0;
    virtual CatalogVersion versionBySha256(const QString &sha256) const = 0;

    virtual QVector<EntityAssetLink> linksForEntity(const QString &entityId) const = 0;
    virtual QVector<EntityAssetLink> linksForAsset(const QString &assetId) const = 0;
    virtual QVector<EntityAssetLink> links() const = 0;
    virtual QVector<EntityAssetLink> unresolvedLinks() const = 0;

    virtual QStringList wellsMatchingName(const QString &name) const = 0;
    virtual QHash<QString, int> entityCountsByType() const = 0;
    virtual QHash<QString, int> assetCountsByType() const = 0;
    virtual QVector<CatalogVersion> downstreamClosure(const QString &versionId) const = 0;
    virtual QString versionFilePath(const CatalogVersion &v) const = 0;
};

} // namespace paleo::catalog
