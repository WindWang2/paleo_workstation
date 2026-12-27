// 层：数据
#pragma once

#include "datacatalog_api.h"
#include "../domain/paleoexport.h"
#include "../domain/result.h"
#include "../domain/sourcesink/sourcesinksystem.h"

#include <QString>
#include <QStringList>
#include <QVariantList>

// catalog/ — 源汇沉积系统（source_sink_system）持久化与矢量导出。
//
// 契约要点：
//   · 资产类型 "source_sink_system"，与 edited_facies / paleogeographic_map / ConstraintStore 独立。
//   · 受管 GeoPackage：{stage}/{asset_id}/{version_id}/source_sink.gpkg
//     含 sources（Point + azimuthDeg 字段）、sinks（MultiPolygon + 溯源字段）、
//     source_sink_meta（绑定与文档元数据）。
//   · 写盘走 DataCatalog::BatchSave，遵守 refusesWrites 只读门闩；打包随 catalog 走，无旁路存储。
//   · 工作副本放在 artifacts/working/source_sink/{draftId}/source_sink.gpkg，提交时登记新版本。
namespace SourceSink
{

struct PALEO_RUNTIME_EXPORT SaveResult
{
  QString assetId;
  QString versionId;
};

class PALEO_RUNTIME_EXPORT SourceSinkStore
{
  public:
    SourceSinkStore( DataCatalog *catalog, const QString &projectDir );

    DataCatalog *catalog() const { return m_catalog; }
    QString projectDir() const { return m_projectDir; }

    static QString assetType() { return QStringLiteral( "source_sink_system" ); }
    static QString payloadFileName() { return QStringLiteral( "source_sink.gpkg" ); }

    // 纯 GPKG 读写（GDAL/OGR，不依赖 QGIS）。
    static paleo::VoidResult writeGpkg( const QString &gpkgPath, const SystemDocument &doc );
    static paleo::Result<SystemDocument> readGpkg( const QString &gpkgPath );
    // 检测既有工作副本是否为旧版（< v3 / 非 MultiPolygon / 缺汇溯源字段）。
    static bool needsWorkingCopyUpgrade( const QString &gpkgPath );

    // 矢量导出：format 支持 "gpkg" / "shp" / "geojson"。
    // 保留源的点几何与 azimuthDeg 属性、汇的多边形几何。
    // 返回实际写出的文件路径列表（SHP 为 *_sources.shp / *_sinks.shp）。
    static paleo::Result<QStringList> exportVector( const SystemDocument &doc, const QString &destPath,
                                                    const QString &format );

    // 工作副本路径（编辑中未提交的草稿 GPKG）。
    QString workingCopyPath( const QString &draftId ) const;

    // 查询工程内已有源汇系统资产。
    QStringList assetIds() const;
    QString assetIdForUnit( const QString &unitId ) const;

    // 读取并按当前 SequenceFramework 刷新格架绑定（单元改名/删除保留 unitPath 并标 stale）。
    paleo::Result<SystemDocument> load( const QString &assetId ) const;

    // 提交受管版本（stage 通常为 "DERIVED" 或 "OUTPUT"；发布时可登记 map_exports）。
    paleo::Result<SaveResult> saveVersion( const QString &existingAssetId,
                                           const SystemDocument &doc,
                                           const QString &stage,
                                           const QVariantList &mapExports = {} );

  private:
    DataCatalog *m_catalog = nullptr;
    QString m_projectDir;
};

} // namespace SourceSink
