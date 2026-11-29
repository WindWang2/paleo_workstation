// 层：测试壳
// tests/j1_petrophys_model.h — J1 轻量模型夹具（不依赖宿主/Runner/QGIS）。
//
// 真实 LAS 文本 → 主干 LAS 导入链（Data_service 解析器，非手塞模型行）→ 井/来源
// 登记 → 逐曲线组确认 MD 基准（LAS 读取器保留 MD.M，起算面取来源 DREF 声明）→
// 文档会话绑定 →（可选）井支确认 → 经生产 well_curves 查询取 input_ref。另可走
// typed SDK 导入（importPreparedFile）构造真实 LAS 导入器不会接受的病态轴。
// 纯值构造器（WellRef / input_ref / prepare 实参）供合同测试使用。
#pragma once

#include "fixtures/documentsourcefixture.h"

#include "domain/wellref.h"
#include "services/projectquerycapability.h"
#include "services/petrophysatomcontract.h"
#include "workflow/wellboresourceconfirmation.h"

#include <paleo_data/service.h>

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>

#include <cmath>
#include <limits>

namespace j1_fixture
{

using namespace paleo;

inline constexpr auto kCurveTool = "paleo.petrophysics_curve";
inline constexpr auto kReadTool = "paleo.petrophysics_curve_read";

// ---- 纯值构造器（合同测试用；id 任意，解码不解析真实对象）----

inline QJsonObject syntheticWellRef( qlonglong wellId = 7, const QString &documentId = QStringLiteral( "doc" ) )
{
  return { { QStringLiteral( "contract_version" ), 1 },
           { QStringLiteral( "document_id" ), documentId },
           { QStringLiteral( "catalog_entity_id" ), QStringLiteral( "well-1" ) },
           { QStringLiteral( "model_store_id" ), QStringLiteral( "area-model" ) },
           { QStringLiteral( "model_store_identity" ), QStringLiteral( "store" ) },
           { QStringLiteral( "model_generation" ), QStringLiteral( "gen" ) },
           { QStringLiteral( "model_well_id" ), QString::number( wellId ) },
           { QStringLiteral( "model_head" ), QStringLiteral( "12" ) },
           { QStringLiteral( "model_available" ), true } };
}

inline QJsonObject syntheticInputRef( qlonglong curveId, qlonglong sourceId, const QString &unit,
                                     const QString &depthUnit = QStringLiteral( "M" ),
                                     const QString &depthType = QStringLiteral( "MD" ), qlonglong total = 1000,
                                     const QString &reference = QStringLiteral( "KB" ),
                                     const QString &bore = QString(), qlonglong wellId = 7 )
{
  QJsonObject ref{ { QStringLiteral( "source_ref" ),
                     QJsonObject{ { QStringLiteral( "documentId" ), QStringLiteral( "doc" ) },
                                   { QStringLiteral( "modelStoreId" ), QStringLiteral( "area-model" ) },
                                   { QStringLiteral( "sourceId" ), QString::number( sourceId ) },
                                   { QStringLiteral( "fileRevisionId" ), QString( 64, QLatin1Char( 'a' ) ) } } },
                   { QStringLiteral( "source_version_id" ), QStringLiteral( "ver-%1" ).arg( sourceId ) },
                   { QStringLiteral( "well_id" ), QString::number( wellId ) },
                   { QStringLiteral( "log_set_id" ), QString::number( sourceId * 10 ) },
                   { QStringLiteral( "curve_id" ), QString::number( curveId ) },
                   { QStringLiteral( "unit" ), unit },
                   { QStringLiteral( "depth_type" ), depthType },
                   { QStringLiteral( "depth_unit" ), depthUnit },
                   { QStringLiteral( "depth_reference" ), reference },
                   { QStringLiteral( "total_samples" ), QString::number( total ) } };
  if( !bore.isEmpty() )
    ref.insert( QStringLiteral( "wellbore_key" ), bore );
  return ref;
}

inline QJsonObject prepareArgs( const QJsonObject &well, const QJsonObject &roles, const QJsonObject &parameters,
                                int count = 4, int first = 0, const QString &driver = QString(), bool processed = true )
{
  QJsonObject inputs{ { QStringLiteral( "well_ref" ), well },
                      { QStringLiteral( "roles" ), roles },
                      { QStringLiteral( "window" ),
                        QJsonObject{ { QStringLiteral( "first_sample" ), first }, { QStringLiteral( "sample_count" ), count } } },
                      { QStringLiteral( "processed" ), processed } };
  if( !driver.isEmpty() )
    inputs.insert( QStringLiteral( "driver_role" ), driver );
  return { { QStringLiteral( "client_request_id" ), QStringLiteral( "k" ) },
           { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
           { QStringLiteral( "inputs" ), inputs },
           { QStringLiteral( "parameters" ), parameters } };
}

// ---- LAS 夹具 ----

struct CurveSpec
{
  QString name, unit, description;
  QVector<double> values; // NaN → LAS NULL token（-999.25）
};

// 一份 LAS = 一个来源/一个曲线组；同井多份即多来源。
struct LogSource
{
  QString fileName;
  QString wellName = QStringLiteral( "J1-WELL" );
  QString depthUnit = QStringLiteral( "M" );        // M / FT
  QString depthReference = QStringLiteral( "KB" );  // DREF 声明的起算面
  QVector<double> depths;
  QVector<CurveSpec> curves;
};

inline QString lasNumber( double value )
{
  return std::isnan( value ) ? QStringLiteral( "-999.25" ) : QString::number( value, 'g', 10 );
}

inline QByteArray lasBytes( const LogSource &source )
{
  const double step = source.depths.size() > 1
                          ? ( source.depths.last() - source.depths.first() ) / ( source.depths.size() - 1 )
                          : 0.0;
  QString text =
      QStringLiteral( "~Version\nVERS. 2.0\nWRAP. NO\n~Well\nWELL. %1\n~Parameter\nSTRT.%2 %3\nSTOP.%2 %4\nSTEP.%2 %5\n"
                      "NULL. -999.25\nDREF. %6 : depth reference\n~Curve\nMD.%2 : measured depth\n" );
  text = text.arg( source.wellName, source.depthUnit, lasNumber( source.depths.first() ), lasNumber( source.depths.last() ),
                   lasNumber( step ), source.depthReference );
  for( const CurveSpec &curve : source.curves )
    text += curve.name + QLatin1Char( '.' ) + curve.unit + QStringLiteral( " : " ) + curve.description + QLatin1Char( '\n' );
  text += QStringLiteral( "~Ascii\n" );
  for( int i = 0; i < source.depths.size(); ++i )
  {
    QStringList row{ lasNumber( source.depths.at( i ) ) };
    for( const CurveSpec &curve : source.curves )
      row.append( lasNumber( curve.values.at( i ) ) );
    text += row.join( QLatin1Char( ' ' ) ) + QLatin1Char( '\n' );
  }
  return text.toUtf8();
}

inline QVector<double> ramp( int count, double first, double step )
{
  QVector<double> values;
  for( int i = 0; i < count; ++i )
    values.append( first + step * i );
  return values;
}

const double kNull = std::numeric_limits<double>::quiet_NaN();

// 六角色标准井：深度 100–104 m；每道末行缺测（LAS NULL）。
inline LogSource standardSource( const QString &fileName = QStringLiteral( "std.las" ) )
{
  LogSource source;
  source.fileName = fileName;
  source.depths = ramp( 5, 100.0, 1.0 );
  source.curves = { { QStringLiteral( "GR" ), QStringLiteral( "API" ), QStringLiteral( "gamma ray" ),
                      { 20, 40, 100, kNull, 60 } },
                    { QStringLiteral( "RHOB" ), QStringLiteral( "G/CC" ), QStringLiteral( "bulk density" ),
                      { 2.65, 2.30, 2.71, 2.95, kNull } },
                    { QStringLiteral( "NPHI" ), QStringLiteral( "%" ), QStringLiteral( "neutron porosity" ),
                      { 25, 30, 15, 40, kNull } },
                    { QStringLiteral( "DT" ), QStringLiteral( "US/M" ), QStringLiteral( "sonic" ),
                      { 182, 300, 620, 400, kNull } },
                    { QStringLiteral( "RT" ), QStringLiteral( "OHM.M" ), QStringLiteral( "resistivity" ),
                      { 10, 2, 20, 5, kNull } },
                    { QStringLiteral( "PHI" ), QStringLiteral( "V/V" ), QStringLiteral( "porosity" ),
                      { 0.2, 0.25, 0.1, 0.3, kNull } } };
  return source;
}

struct ModelFixture : document_fixture::Fixture
{
  QString modelDirectory, error, wellEntity;
  QJsonObject well;                               // well_details 返回的 WellRef（与引用同头）
  QHash<QString, document::SourceRecord> sources; // LAS 文件名 → 来源记录
  QHash<QString, QJsonObject> refs;               // "曲线名" 或 "曲线名@井支" → input_ref
  QSet<qlonglong> confirmedLogSets;

  // 逐曲线组确认 MD 基准（新出现的曲线组用 reference）。
  bool confirmDepthReferences( const QString &reference )
  {
    paleo::data::DataService model;
    std::string why;
    if( !model.openProject( paleo::area_model::directory( project ).toStdString(), why ) )
    {
      error = QString::fromUtf8( why );
      return false;
    }
    for( const CatalogEntity &entity : catalog.storedEntities( QStringLiteral( "well" ) ) )
    {
      const qlonglong modelWellId = entity.extra.value( QStringLiteral( "areaModelWellId" ) ).toLongLong();
      std::vector<paleo::data::DataEntry> curves;
      if( !model.listData( "curves", modelWellId, curves, why ) )
      {
        error = QString::fromUtf8( why );
        return false;
      }
      for( const paleo::data::DataEntry &curve : curves )
      {
        if( confirmedLogSets.contains( curve.parentId ) )
          continue;
        paleo::data::DepthInfo depth;
        depth.mdReference = reference.toStdString();
        if( !model.saveLogSetDepthInfo( curve.parentId, depth, why ) )
        {
          error = QString::fromUtf8( why );
          return false;
        }
        confirmedLogSets.insert( curve.parentId );
      }
    }
    model.closeProject();
    return true;
  }

  // 真实 LAS 文本 → 主干导入链。
  bool importLas( const LogSource &source )
  {
    if( !init() )
      return false;
    const QString path = temp.filePath( source.fileName );
    if( !document_fixture::write( path, lasBytes( source ) ) || !importModel( path ) )
      return false;
    modelDirectory = paleo::area_model::directory( project );
    return confirmDepthReferences( source.depthReference );
  }

  // typed SDK 导入：曲线/深度原样进模型（用于真实 LAS 导入器不会接受的病态轴等）。
  bool importTyped( const LogSource &source )
  {
    if( !init() )
      return false;
    paleo::data::DataService sdk;
    std::string why;
    if( !sdk.createProject( paleo::area_model::directory( project ).toStdString(), "j1-typed", why ) &&
        !sdk.openProject( paleo::area_model::directory( project ).toStdString(), why ) )
    {
      error = QString::fromUtf8( why );
      return false;
    }
    paleo::data::ParsedFile parsed;
    parsed.kind = "logs";
    parsed.status = "parsed";
    paleo::data::WellDataset dataset;
    dataset.wellInfo.wellName = source.wellName.toStdString();
    paleo::data::LogSet logs;
    logs.logSetName = source.fileName.toStdString();
    logs.depthInfo = { "MD", source.depthUnit == QLatin1String( "FT" ) ? "ft" : "m", source.depthReference.toStdString(), "", "" };
    for( double depth : source.depths )
      logs.samplingAxis.depthValues.push_back( depth );
    for( const CurveSpec &curve : source.curves )
    {
      paleo::data::LogCurve sdkCurve;
      sdkCurve.curveName = curve.name.toStdString();
      sdkCurve.curveUnit = curve.unit.toStdString();
      for( double value : curve.values )
        sdkCurve.sampleValues.push_back( value );
      logs.logCurves.push_back( sdkCurve );
    }
    dataset.wellbore.logSets.push_back( logs );
    parsed.wells.push_back( dataset );
    const QString path = temp.filePath( source.fileName + QStringLiteral( ".data" ) );
    const QByteArray bytes = source.fileName.toUtf8();
    if( !document_fixture::write( path, bytes ) )
      return false;
    qlonglong sourceId = 0;
    const auto sha = QCryptographicHash::hash( bytes, QCryptographicHash::Sha256 ).toHex();
    if( !sdk.importPreparedFile( path.toStdString(), path.toStdString(), path.toStdString(), sha.toStdString(), parsed,
                                sourceId, why ) )
    {
      error = QString::fromUtf8( why );
      return false;
    }
    sdk.closeProject();
    modelDirectory = paleo::area_model::directory( project );
    return registerAreaWells( catalog, &error ) && registerAreaSources( catalog, &error );
  }

  bool confirmBore( const QString &fileName, const QString &key )
  {
    const document::SourceRecord source = sources.value( fileName );
    if( !source.ref.valid() )
    {
      error = QStringLiteral( "unknown source " ) + fileName;
      return false;
    }
    const auto result = session.confirmWellboreSource(
        { source.ref, source.versionId, wellEntity, key, key, session.epoch(), session.revision() } );
    if( !result.ok )
      error = result.error;
    return result.ok;
  }

  QJsonObject query( const QJsonObject &args )
  {
    paleo::query::ProjectQueryCapability query;
    query.bind( &catalog, { session.documentId(), 1, catalog.mutationSeq(), QStringLiteral( "chat" ) } );
    query.setSourceResolver( [this]( const document::SourceRef & ref ) { return session.source( ref ); } );
    return query.query( args );
  }

  QJsonObject wellRef()
  {
    well = query( { { QStringLiteral( "topic" ), QStringLiteral( "well_details" ) },
                    { QStringLiteral( "well_id" ), wellEntity } } )
               .value( QStringLiteral( "well_ref" ) )
               .toObject();
    return well;
  }

  // 经生产 well_curves 取 input_ref；bore 为空 = 井级（未确认井支）引用。
  bool collectRefs( const QString &bore = QString() )
  {
    QJsonObject args{ { QStringLiteral( "topic" ), QStringLiteral( "well_curves" ) },
                      { QStringLiteral( "well_ref" ), wellRef() } };
    if( !bore.isEmpty() )
      args.insert( QStringLiteral( "wellbore_key" ), bore );
    const QJsonObject page = query( args );
    if( !page.value( QStringLiteral( "ok" ) ).toBool() )
    {
      error = QString::fromUtf8( QJsonDocument( page ).toJson( QJsonDocument::Compact ) );
      return false;
    }
    for( const QJsonValue value : page.value( QStringLiteral( "curves" ) ).toArray() )
    {
      const QJsonObject row = value.toObject();
      const QJsonObject ref = row.value( QStringLiteral( "input_ref" ) ).toObject();
      if( ref.isEmpty() )
        continue;
      refs.insert( row.value( QStringLiteral( "name" ) ).toString() +
                       ( bore.isEmpty() ? QString() : QLatin1Char( '@' ) + bore ),
                   ref );
    }
    return true;
  }

  // 绑定会话；bores：LAS 文件名 → 井支键（确认后 well_curves 才发出带 wellbore_key 的引用）。
  bool bindModel( const QHash<QString, QString> &bores = {} )
  {
    if( !bind() )
      return false;
    for( const document::SourceRecord &record : session.sources() )
      sources.insert( QFileInfo( record.originalPath ).fileName(), record );
    const auto wells = catalog.storedEntities( QStringLiteral( "well" ) );
    if( wells.size() != 1 )
    {
      error = QStringLiteral( "expected exactly one well, got " ) + QString::number( wells.size() );
      return false;
    }
    wellEntity = wells.first().id;
    for( auto it = bores.constBegin(); it != bores.constEnd(); ++it )
      if( !confirmBore( it.key(), it.value() ) )
        return false;
    return collectRefs( bores.isEmpty() ? QString() : *bores.cbegin() );
  }

  bool open( const QVector<LogSource> &logs, const QHash<QString, QString> &bores = {} )
  {
    if( !init() )
      return false;
    for( const LogSource &log : logs )
      if( !importLas( log ) )
        return false;
    return bindModel( bores );
  }

  QJsonObject ref( const QString &curve, const QString &bore = QString() ) const
  {
    return refs.value( curve + ( bore.isEmpty() ? QString() : QLatin1Char( '@' ) + bore ) );
  }

  // 用真实引用组装 prepare 实参（roles：角色 → 引用；bore 为空取井级引用）。
  QJsonObject arguments( const QJsonObject &parameters, const QStringList &roleNames, int count, int first = 0,
                         const QString &driver = QString(), const QString &bore = QString(), bool processed = true ) const
  {
    QJsonObject roles;
    for( const QString &name : roleNames )
      roles.insert( name, ref( name, bore ) );
    return prepareArgs( well, roles, parameters, count, first, driver, processed );
  }
};

inline QString json( const QJsonObject &value )
{
  return QString::fromUtf8( QJsonDocument( value ).toJson( QJsonDocument::Compact ) );
}

// 工具回包的机器码：宿主/Runner 层给 {code}；工具表面（解码/分派）给 {tool,error}
// 且 error 文本携带同一机器码。两种形态都按同一码断言。
inline bool reportsCode( const QJsonObject &response, const QString &code )
{
  if( response.contains( QStringLiteral( "code" ) ) )
    return response.value( QStringLiteral( "code" ) ).toString() == code;
  return response.value( QStringLiteral( "error" ) ).toString().contains( code );
}

} // namespace j1_fixture