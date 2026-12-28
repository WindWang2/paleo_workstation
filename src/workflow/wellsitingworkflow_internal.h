// 层：功能
#pragma once

// PR-2.4：wellsitingworkflow.cpp（1523 行）拆 TU 的共享辅助。
// 原匿名 namespace 的几何 / CSV / 指标小工具改为 inline 收进本头，
// 供 wellsitingworkflow.cpp 与 wellsitingworkflow_scenario.cpp（方案评估、
// 持久化与导出）共用。函数体逐字搬迁。

#include "wellsitingworkflow.h"
#include "algorithmadapters.h"
#include "nativecppadapter.h"
#include "nativeinputs_wellsiting.h"
#include "../algorithms/wellsiting/wellsiting.h"
#include "workflowerrors_internal.h" // raiseToErrorHub：#556 吞错路径收口

#include "../catalog/datacatalog_write.h"
#include "../domain/wellsitingplan.h"
#include "../io/wellsitinglayerstore.h"
#include "../metadata/paleoprojectstore.h"
#include "../metadata/wellsitingstore.h"
#include "../qgis/qgislayerservice.h"
#include "../qgis/wktlineparts.h"
#include "../qgis/workflowlayerops.h"
#include "../services/projectdata.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHash>
#include <QImage>
#include <QPainter>
#include <QSaveFile>
#include <QSet>
#include <QTextStream>
#include <QThreadPool>
#include <QtConcurrent>
#include "../services/futuretask.h"
#include "../services/jobrunner_types.h"

#include <algorithm>
#include <cmath>

namespace
{


using paleo::wellsiting::Point2;

// RFC4180 简易转义：含逗号/引号/换行的字段包引号、内嵌引号翻倍。
inline QString csvField( const QString &value )
{
  if ( value.contains( QLatin1Char( ',' ) ) || value.contains( QLatin1Char( '"' ) ) ||
       value.contains( QLatin1Char( '\n' ) ) || value.contains( QLatin1Char( '\r' ) ) )
    return QStringLiteral( "\"%1\"" ).arg( QString( value ).replace( QLatin1Char( '"' ),
                                                               QLatin1String( "\"\"" ) ) );
  return value;
}

inline QVariantMap metricsToMap( const paleo::wellsiting::ScenarioMetrics &metrics )
{
  QVariantMap m;
  m.insert( QStringLiteral( "hole_area_total" ), metrics.holeAreaTotal );
  m.insert( QStringLiteral( "hole_count" ), metrics.holeCount );
  m.insert( QStringLiteral( "coverage_ratio" ), metrics.coverageRatio );
  m.insert( QStringLiteral( "domain_mean_distance" ), metrics.domainMeanDistance );
  m.insert( QStringLiteral( "inter_well_mean_spacing" ), metrics.interWellMeanSpacing );
  m.insert( QStringLiteral( "weighted_density" ), metrics.weightedDensity );
  if ( !metrics.note.empty() )
    m.insert( QStringLiteral( "note" ), QString::fromStdString( metrics.note ) );
  return m;
}

inline QString coordsText( double value )
{
  return QString::number( value, 'f', 1 );
}

inline QString ringToWkt( const std::vector<Point2> &ring )
{
  if ( ring.size() < 3 )
    return QString();
  QString wkt = QStringLiteral( "(" );
  for ( std::size_t i = 0; i < ring.size(); ++i )
    wkt += QStringLiteral( "%1 %2%3" )
               .arg( coordsText( ring[i].x ), coordsText( ring[i].y ),
                     i + 1 < ring.size() ? QStringLiteral( ", " ) : QString() );
  wkt += QStringLiteral( ")" );
  return wkt;
}

// 空洞边界 WKT：单段 POLYGON，多段 MULTIPOLYGON（8 连通域角点相接时）。
inline QString boundaryWkt( const std::vector<std::vector<Point2>> &parts )
{
  QStringList polys;
  for ( const std::vector<Point2> &ring : parts )
  {
    const QString one = ringToWkt( ring );
    if ( !one.isEmpty() )
      polys.append( QStringLiteral( "(%1)" ).arg( one ) );
  }
  if ( polys.isEmpty() )
    return QString();
  if ( polys.size() == 1 )
    return QStringLiteral( "POLYGON%1" ).arg( polys.first() );
  return QStringLiteral( "MULTIPOLYGON(%1)" ).arg( polys.join( QStringLiteral( "," ) ) );
}

inline paleo::wellsiting::Polygon ringFromPts( const QVector<QPointF> &pts )
{
  paleo::wellsiting::Polygon polygon;
  polygon.exterior.points.reserve( pts.size() );
  for ( const QPointF &p : pts )
    polygon.exterior.points.push_back( Point2{ p.x(), p.y() } );
  return polygon;
}

inline std::vector<Point2> lineFromPts( const QVector<QPointF> &pts )
{
  std::vector<Point2> out;
  out.reserve( pts.size() );
  for ( const QPointF &p : pts )
    out.push_back( Point2{ p.x(), p.y() } );
  return out;
}

inline paleo::wellsiting::Polygon rectDomain( double minX, double minY, double maxX, double maxY )
{
  paleo::wellsiting::Polygon domain;
  domain.exterior.points = { Point2{ minX, minY }, Point2{ maxX, minY }, Point2{ maxX, maxY },
                             Point2{ minX, maxY } };
  return domain;
}

inline std::vector<Point2> wellPoints( const QList<QVariantMap> &wells )
{
  std::vector<Point2> pts;
  pts.reserve( wells.size() );
  for ( const QVariantMap &w : wells )
    pts.push_back( Point2{ w.value( QStringLiteral( "x" ) ).toDouble(),
                           w.value( QStringLiteral( "y" ) ).toDouble() } );
  return pts;
}

// WKT → 核多边形外环集（multipart 一并展开，经 qgis/wktlineparts 封装）。
inline std::vector<paleo::wellsiting::Polygon> polygonsFromWkt( const QString &wkt )
{
  const QVector<QVector<QPointF>> rings = paleo::qgis::parsePolygonWktRings( wkt );
  std::vector<paleo::wellsiting::Polygon> out;
  out.reserve( rings.size() );
  for ( const QVector<QPointF> &ring : rings )
    out.push_back( ringFromPts( ring ) );
  return out;
}

inline std::vector<std::vector<Point2>> linesFromWkt( const QString &wkt )
{
  const QVector<QVector<QPointF>> parts = paleo::qgis::parseLineWktParts( wkt );
  std::vector<std::vector<Point2>> out;
  out.reserve( parts.size() );
  for ( const QVector<QPointF> &line : parts )
    if ( line.size() >= 2 )
      out.push_back( lineFromPts( line ) );
  return out;
}

inline paleo::wellsiting::SitingOptions kernelOptions( const WellSitingParams &params )
{
  paleo::wellsiting::SitingOptions options;
  options.controlRadius = params.controlRadius;
  options.cellSize = params.cellSize;
  return options;
}

} // namespace

// Impl 完整定义：wellsitingworkflow.cpp 与 wellsitingworkflow_scenario.cpp 共用。
struct WellSitingWorkflow::Impl
{
  QPointer<QgisLayerService> layers;
  QPointer<PaleoProjectStore> store;
  QPointer<ProjectDataFacade> projectData;
  QPointer<DataCatalog> catalog;
  WellSitingStore *sitingStore = nullptr; // 非 QObject——裸指针（不持有）
  QString projectDir;

  std::function<QList<SitingConstraintGeometry>()> constraintProvider;
  std::function<QStringList()> faultCutsProvider;

  paleo::siting::ScenarioSet scenarios;
  bool scenariosLoaded = false;
  QString scenariosLoadError;
};

