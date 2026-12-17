// 层：功能
#pragma once

#include "workflowerrors_internal.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QMetaType>
#include <QString>
#include <QVariantList>
#include <QVariantMap>

#include "../catalog/datacatalog.h"
#include "../domain/faciescatalog.h"

#include <gdal.h>
#include <qgis.h>
#include <qgscoordinatereferencesystem.h>

class QgisLayerService;
class QObject;
class DerivedAssetRegistrar;

#if PALEO_HAVE_ORT
// onnxAreaGrid/resolveOnnxGrid 的 inline 体使用全型——
// 头部自含（IWYU），不再靠各 .cpp 恰好把这些头排在本头之前。
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QVector>
#include <cstring>
#include <cmath>
#include <cpl_conv.h>
#include <ogr_spatialref.h>
#include <qgis.h>
#include <qgscoordinatereferencesystem.h>
#include "../catalog/datacatalog.h"
#include "../domain/arearules.h"
#include "../qgis/qgislayerservice.h"
#endif

namespace paleo::workflow_detail {

// catalog/projectDir 绑定属性键：低层 workflows.cpp 只读动态属性，
// 不反向依赖各具体 workflow 的实现对象。
inline const char kCatalogProp[] = "paleo.wf.catalog";
inline const char kProjectDirProp[] = "paleo.wf.projectdir";

inline void stampDerivedCatalogBinding(QObject *workflow, DataCatalog *catalog, const QString &projectDir)
{
  if (!workflow) return;
  workflow->setProperty(kCatalogProp, QVariant::fromValue(static_cast<QObject *>(catalog)));
  workflow->setProperty(kProjectDirProp, projectDir);
}

// #1016：预测写井与编辑写井共用。缺省 method/jobId 时编辑路径不写预测字段。
inline QVariantList wellAttributeUpdates(const QVariantList &points, const QVariantList &schema,
                                        const QString &horizon, bool predicted,
                                        const QString &method = {}, const QString &jobId = {}) {
  QVariantList updates;
  for (const auto &v : points) {
    const auto point = v.toMap();
    if (point.value("depth_mock").toBool()) continue; // 合成深度只供旧结果展示，不能维护真实井段。
    const auto intervals = QJsonDocument::fromJson(point.value("facies_intervals").toString().toUtf8()).toVariant().toList();
    for (const auto &value : intervals) {
      const auto interval = value.toMap();
      const auto code = interval.value("code");
      const auto name = FaciesCatalog::find(schema, code).value("name").toString();
      const auto hierarchy = FaciesCatalog::attributes(schema, code);
      QVariantMap row{{"well_id", point.value("id")}, {"horizon", horizon},
        {"top_md", interval.value("top")}, {"base_md", interval.value("bottom")},
        {"facies_code", code}, {"facies", hierarchy.value("facies_name")},
        {"sub_facies", hierarchy.value("subfacies")},
        {"micro_facies", hierarchy.value("microfacies")}, {"facies_pattern", QStringLiteral("")}};
      if (predicted) {
        row.insert("predicted_facies", name);
        row.insert("model", point.value("prediction_model", method));
        row.insert("job_id", point.value("prediction_job_id", jobId));
      }
      if (predicted && point.contains("prediction_status")) {
        row.insert("prediction_status", point.value("prediction_status"));
        row.insert("prediction_reason", point.value("prediction_reason"));
      }
      updates << row;
    }
  }
  return updates;
}

// #1016：编辑导入与证据复核共用这一道门。工程网格按 QGIS 相等或 WKT 全等直达
// （OGR 往返会改基准名，严格 == 会误伤合法成果）。其余米制工程 CRS 也接受，
// 与画布写入门 constraintcrs::toStoreWkt 有意不同：画布只认同一 CRS 或显式
// 坐标操作，导入是用户断言「文件就在本工程局部网格」并另记 crs_verified。
inline bool isProjectLocalGridCrs(const QgsCoordinateReferenceSystem &c)
{
  const auto local = QgsCoordinateReferenceSystem::fromWkt(DataCatalog::localGridCrsWkt());
  return c == local || (c.isValid() && local.isValid() && c.toWkt() == local.toWkt());
}

inline bool isLocalGridCrs(const QgsCoordinateReferenceSystem &c)
{
  return c.isValid() && !c.isGeographic() &&
         c.mapUnits() == Qgis::DistanceUnit::Meters &&
         c.type() == Qgis::CrsType::Engineering;
}

inline bool acceptsLocalGrid(const QgsCoordinateReferenceSystem &c)
{
  return isProjectLocalGridCrs(c) || isLocalGridCrs(c);
}

/// 约束层 GPKG datasource 的层位过滤子句（|subset=horizon='…'）。
/// 层位名是用户输入：单引号按 SQL 方式翻倍转义，杜绝 subset 失效/过滤注入
/// （O'Connell-1、含引号/空格/中文层位都只命中本层位行）。
/// 含 '|' 的层位名无法进入 OGR URI（'|' 是 URI 选项分隔符，无法转义）——
/// 返回空串并经 error 给出原因（二轮 F3）；调用方必须按失败处理，
/// 绝不静默退化为无过滤全表层。
inline QString constraintHorizonSubsetSuffix( const QString &horizon, QString *error = nullptr )
{
  if ( horizon.contains( QLatin1Char( '|' ) ) )
  {
    if ( error )
      *error = QStringLiteral( "层位名包含 '|'，无法构造安全的图层过滤器：%1" ).arg( horizon );
    return QString();
  }
  QString escaped = horizon;
  escaped.replace( QLatin1Char( '\'' ), QStringLiteral( "''" ) );
  return QStringLiteral( "|subset=horizon='%1'" ).arg( escaped );
}

/// 结果图层 id ↔ 资产 id 的互链（写在 QgsMapLayer 的自定义属性上）。
/// QgisLayerService/QgsMapLayer 只在 .cpp 侧可见，故这里只前向声明。
void stampLayerAssetLink( QgisLayerService *layers, const QString &layerId,
                          const QString &assetId );

/// 派生产物登记通道（catalog 与 projectDir 走 QObject 动态属性，见 workflows.h）。
/// 返回值是按值的 registrar，需要完整类型，故定义在 workflows.cpp。
DerivedAssetRegistrar derivedRegistrarOf( const QObject *wf, QString *error );

/// OUTPUT 是约定的目的地键；为空时回落到首个字符串值的结果，让目的地命名
/// 不同的算法也能声明产物。
inline QString outputPathOf( const QVariantMap &results )
{
  QString out = results.value( QStringLiteral( "OUTPUT" ) ).toString();
  if ( out.isEmpty() )
  {
    for ( const QVariant &v : results )
    {
      if ( v.typeId() == QMetaType::QString && !v.toString().isEmpty() )
      {
        out = v.toString();
        break;
      }
    }
  }
  return out;
}

/// 已声明的源在「基底（去掉 "|layername=" 之类后缀）是本地文件系统路径」时算
/// file-backed。内存伪 URI 与远程/VSI 源无法用 QFile 检查，跳过。
inline bool isFileBackedSource( const QString &source )
{
  if ( source.isEmpty() )
    return false;
  const QString base = source.section( QLatin1Char( '|' ), 0, 0 );
  if ( base.isEmpty() )
    return false;
  if ( base.startsWith( QStringLiteral( "memory" ), Qt::CaseInsensitive ) )
    return false;
  if ( base.contains( QLatin1Char( '?' ) ) )          // memory provider URI ("Point?crs=...")
    return false;
  if ( base.contains( QStringLiteral( "://" ) ) )     // remote URI
    return false;
  if ( base.startsWith( QStringLiteral( "/vsi" ) ) )  // GDAL virtual filesystem
    return false;
  return true;
}

/// 紧凑 UTC 时间戳——让结果图层 id 逐次运行唯一。
inline QString stamp()
{
  return QDateTime::currentDateTimeUtc().toString( QStringLiteral( "yyyyMMdd-hhmmss-zzz" ) );
}

// ---------------------------------------------------------------------------
// ONNX 推理面的工区网格辅助（方向20 轮4 从 workflows.cpp 迁入）。
//
// 跨 Prediction 与 Constraint 两段共用（前者 4 处、后者 7 处），故随 Constraint
// 段迁移前先搬进这个共享头——留在 workflows.cpp 的匿名命名空间里会让
// predictionworkflow.cpp 链接不到（且本机未启用 ORT 时察觉不到）。
// ---------------------------------------------------------------------------

#if PALEO_HAVE_ORT
// project_area 工区网格（PROJECT_AREA_PLAN §3 + autoplan eng trap）：ONNX 结果
// 落在标定层位的工程栅格上（默认 D61 411×641，北向上 geotransform
// (0, 12793/640, 0, 16406, 0, -16406/410)）。清单里已声明的
// horizon.<target>* 栅格优先提供 geotransform 与 SRS，读不到时用这组常量；
// 行列数硬要求 = AreaRules::onnxGrid（工程配置），不是就失败。
// 注：geotransform 常量仍是本工区兜底——新工区应声明供体栅格（清单
// horizon.<target>*），否则 GT 会落在 project_area 的原点上。

struct OnnxAreaGrid
{
  // (xmin, dx, 0, ymax, 0, -dy) — 原点是左上角像元的外角。
  double gt[6] = { 0.0, 12793.0 / 640.0, 0.0, 16406.0, 0.0, -16406.0 / 410.0 };
  QString projection; // 声明的 D61 栅格自身 SRS（可读时优先于参数/常量）
  QString sourcePath; // 提供几何的 D61 栅格文件（DERIVED 父版本溯源用）
  bool fromDecl = false;
};

// 从图层清单取 horizon.D61* 栅格声明的网格几何；声明缺失或文件不可读时
// 保持常量（常量本来就是同一套 D61 geotransform）。
inline OnnxAreaGrid onnxAreaGrid( const QgisLayerService *layers, const QString &horizon = {} )
{
  OnnxAreaGrid grid;
  if ( !layers )
    return grid;
  const QString target = horizon.trimmed().isEmpty()
                             ? AreaRules::active().targetHorizon
                             : horizon.trimmed();
  const QString prefix = QStringLiteral( "horizon.%1" ).arg( target );
  QString source;
  for ( const LayerDeclaration &d : layers->declared() )
  {
    if ( !d.layerId.startsWith( prefix ) ||
         d.type.compare( QStringLiteral( "raster" ), Qt::CaseInsensitive ) != 0 )
      continue;
    source = d.source;
    break;
  }
  if ( source.isEmpty() && target != AreaRules::active().targetHorizon )
  {
    const QString fallbackPrefix = QStringLiteral( "horizon.%1" ).arg( AreaRules::active().targetHorizon );
    for ( const LayerDeclaration &d : layers->declared() )
    {
      if ( !d.layerId.startsWith( fallbackPrefix ) ||
           d.type.compare( QStringLiteral( "raster" ), Qt::CaseInsensitive ) != 0 )
        continue;
      source = d.source;
      break;
    }
  }
  if ( source.isEmpty() )
    return grid;
  const QString path = source.section( QLatin1Char( '|' ), 0, 0 );
  if ( path.isEmpty() || !QFile::exists( path ) )
    return grid;
  GDALAllRegister();
  GDALDatasetH ds = GDALOpen( path.toUtf8().constData(), GA_ReadOnly );
  if ( !ds )
    return grid;
  double gt[6] = { 0, 0, 0, 0, 0, 0 };
  if ( GDALGetGeoTransform( ds, gt ) == CE_None )
  {
    std::memcpy( grid.gt, gt, sizeof( gt ) );
    grid.fromDecl = true;
    grid.sourcePath = path;
  }
  const char *proj = GDALGetProjectionRef( ds );
  if ( proj && *proj )
    grid.projection = QString::fromUtf8( proj );
  GDALClose( ds );
  return grid;
}

// 挤成二维（去掉全部长度-1 维）后必须正好是工区网格 411×641，否则不写栅格、
// 不登记图层——plan 钉死的文案，附实际行列数（标量/点结果同样拒绝）。
inline bool resolveOnnxGrid( const QVector<float> &values, const QVector<int64_t> &outShape,
                             int &rows, int &cols, QString *error )
{
  const qsizetype n = values.size();
  if ( n <= 0 )
  {
    paleo::workflow_detail::setError( error, QObject::tr( "ONNX output is empty" ) );
    return false;
  }
  QVector<qint64> dims;
  for ( qint64 d : outShape )
  {
    if ( d != 1 )
      dims.append( d );
  }
  // 标量（shape [] 或全 1）按 1×1 报告实际行列数。
  QStringList parts;
  for ( qint64 d : dims )
    parts << QString::number( d );
  const QString actual = parts.isEmpty() && n == 1 ? QStringLiteral( "1×1" )
                                                   : parts.join( QStringLiteral( "×" ) );
  if ( dims.size() == 2 && dims[0] > 0 && dims[1] > 0 &&
       dims[0] * dims[1] == static_cast<qint64>( n ) )
  {
    rows = static_cast<int>( dims[0] );
    cols = static_cast<int>( dims[1] );
  }
  else if ( dims.size() == 3 && dims[0] > 0 && dims[1] > 0 && dims[2] > 0 &&
            dims[0] * dims[1] * dims[2] == static_cast<qint64>( n ) )
  {
    rows = static_cast<int>( dims[1] );
    cols = static_cast<int>( dims[2] );
  }
  else
  {
    rows = ( n == 1 ) ? 1 : 0;
    cols = ( n == 1 ) ? 1 : 0;
  }
  const AreaRules::OnnxGrid want = AreaRules::active().onnxGrid;
  if ( rows != want.rows || cols != want.cols )
  {
    paleo::workflow_detail::setError( error, QObject::tr( "结果不是 %1×%2，没有写入栅格（实际 %3）" )
                         .arg( want.rows )
                         .arg( want.cols )
                         .arg( actual.isEmpty() ? QString::number( n ) : actual ) );
    return false;
  }
  return true;
}

// 把通过门禁的 411×641 结果写成 Float32 GeoTIFF，geotransform/SRS 用
// OnnxAreaGrid（D61 声明优先，否则 §3 常量 + 局部测网 CRS）。
QString writeOnnxRaster( const QString &path, const QVector<float> &values, int rows, int cols,
                         const OnnxAreaGrid &grid, const QVariantMap &params, const QString &model,
                         const QVector<int64_t> &outShape, QString *error );
#endif
} // namespace paleo::workflow_detail
