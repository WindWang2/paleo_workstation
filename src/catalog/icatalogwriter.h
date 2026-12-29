// 层：数据
#pragma once

// ICatalogWriter — DataCatalog 写/发布虚接口（PR-1.1）。
// 仅 workflow / io 等写路径引入；不含 CatalogIndex / CatalogStore 细节。
// DataCatalog 继承本接口（PALEO_STORE_EXPORT 锚定 DLL/SO 虚表导出）。

#include "domain/paleoexport.h"
#include "domain/result.h"
#include "catalog_ids.h"
#include "mapping_catalog_types.h"
#include "publicationreceipt.h"
#include "seismic_catalog_types.h"
#include "well_catalog_types.h"

#include <QString>
#include <QStringList>
#include <QVariant>
#include <QVariantMap>

namespace paleo::catalog
{

class PALEO_STORE_EXPORT ICatalogWriter
{
  public:
    virtual ~ICatalogWriter();

    virtual bool hasActiveBatch() const = 0;

    virtual paleo::VoidResult addEntityResult(const CatalogEntity &e) = 0;
    virtual paleo::VoidResult updateEntityResult(const CatalogEntity &e) = 0;
    virtual paleo::VoidResult addAssetResult(const CatalogAsset &a) = 0;
    virtual paleo::VoidResult addVersionResult(const CatalogVersion &v) = 0;
    virtual paleo::VoidResult addLinkResult(const EntityAssetLink &l) = 0;
    virtual paleo::VoidResult updateLinkResult(int index, const EntityAssetLink &link) = 0;

    virtual paleo::VoidResult renameAssetResult(const QString &assetId, const QString &newName) = 0;

    virtual paleo::VoidResult updateVersionExtraResult(const QString &versionId, const QString &key,
                                                       const QVariant &value) = 0;
    virtual paleo::VoidResult updateVersionExtraResult(const QString &versionId, const QVariantMap &extra) = 0;
    virtual paleo::VoidResult updateAssetExtraResult(const QString &assetId, const QVariantMap &extra) = 0;

    virtual paleo::VoidResult removeAssetResult(const QString &assetId) = 0;
    virtual paleo::VoidResult removeAssetsResult(const QStringList &assetIds) = 0;
    virtual paleo::VoidResult removeStaleVersionsResult(const QStringList &versionIds) = 0;

    virtual QString nextAssetId() = 0;
    virtual QString nextVersionId() = 0;
    virtual QString nextEntityId(const QString &prefix) = 0;
};

} // namespace paleo::catalog
