// 层：数据
#pragma once

#include "../domain/paleoexport.h"

#include <QString>
#include <QStringList>
#include <QVector>

class DataCatalog;

// io/areamodelmaps — Data_service GeologicalMap（findMaps / readMap / saveMap）宿主封装。
// 不在头文件暴露 paleo_data/*，路径统一相对工区底座目录（artifacts/metadata/area-model）。
namespace paleo::area_model
{

struct PALEO_RUNTIME_EXPORT AreaGeologicalMap
{
  int mapId = 0;
  QString mapName;
  QString mapType;
  QString areaName;
  QStringList stratigraphicNames;
  QString imagePath;
  QString sourceFile;
  QString sourceLocation;
  QString coordinateSystem;
  int georeferenceStatus = -1; // -1 未核实, 0 无可用配准, 1 配准资料已核实
  QString georeferenceFile;
  QString description;
};

struct PALEO_RUNTIME_EXPORT CatalogMapSyncInput
{
  QString assetId;
  QString versionId;
  QString mapName;
  QString mapType;
  QString horizon;
  QString absSourceFile;
  QString layerName;
  QString coordinateSystem;
  QString absPreviewPng;
  QString description;
};

PALEO_RUNTIME_EXPORT bool hasMapDatabase( const QString &projectDir );
PALEO_RUNTIME_EXPORT QString toAreaRelativePath( const QString &projectDir, const QString &absPath );
PALEO_RUNTIME_EXPORT QString resolveAreaRelativePath( const QString &projectDir, const QString &relPath );
PALEO_RUNTIME_EXPORT QString catalogAssetIdFromMapSource( const QString &sourceFile );

PALEO_RUNTIME_EXPORT bool findMaps( const QString &projectDir,
                                    const QString &area,
                                    const QString &type,
                                    const QString &stratum,
                                    QVector<AreaGeologicalMap> *result,
                                    QString *error = nullptr );

PALEO_RUNTIME_EXPORT bool readMap( const QString &projectDir,
                                   long long id,
                                   AreaGeologicalMap *result,
                                   QString *error = nullptr );

PALEO_RUNTIME_EXPORT bool saveMap( const QString &projectDir,
                                   long long *id,
                                   const AreaGeologicalMap &value,
                                   QString *error = nullptr );

// 按来源文件路径中的资产标识匹配已有记录并更新（mapId 不变），未登记则新增。
// 无底座库时静默跳过并返回 true。
PALEO_RUNTIME_EXPORT bool syncCatalogMaps( const QString &projectDir,
                                           const QVector<CatalogMapSyncInput> &maps,
                                           int *updatedCount = nullptr,
                                           QString *error = nullptr );

// 列出数据底座中不属于当前工程古地理图库的图件，支持按类型与层位筛选。
PALEO_RUNTIME_EXPORT bool listExternalMaps( const DataCatalog *catalog,
                                            const QString &projectDir,
                                            const QString &typeFilter,
                                            const QString &stratumFilter,
                                            QVector<AreaGeologicalMap> *result,
                                            QString *error = nullptr );

} // namespace paleo::area_model
