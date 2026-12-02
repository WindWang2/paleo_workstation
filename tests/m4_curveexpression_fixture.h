// 层：测试壳
// tests/m4_curveexpression_fixture.h — M4 测井曲线受限表达式原子共用夹具。
#pragma once

#include "fixtures/documentsourcefixture.h"

#include "app/aiwiring.h"
#include "app/capabilityhostwiring.h"
#include "domain/wellref.h"
#include "linkage/selectioncontext.h"
#include "metadata/layermanifest.h"
#include "metadata/projectlock.h"
#include "qgis/qgislayerservice.h"
#include "qgis/qgisprojectservice.h"
#include "qgis/qgisruntime.h"
#include "services/curveexpressioncapabilityspec.h"
#include "services/curveexpressioncompiler.h"
#include "services/curveexpressioncontract.h"
#include "services/curveexpressioninputs.h"
#include "services/curveexpressionresult.h"
#include "services/projectquerycapability.h"
#include "workflow/aiassistworkflow.h"
#include "workflow/aichatcontroller.h"
#include "workflow/capabilityhost.h"
#include "workflow/wellboresourceconfirmation.h"

#include <paleo_data/service.h>

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSet>
#include <QSignalSpy>
#include <QUuid>

#include <cmath>
#include <limits>

namespace m4_fixture
{

using namespace paleo;
using namespace paleo::curve_expr_atom;

inline constexpr auto kChatSession = "m4-curveexpr-chat";
inline const double kNull = std::numeric_limits<double>::quiet_NaN();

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

inline QJsonObject syntheticInputRef( qlonglong curveId, qlonglong sourceId, const QString &unit = QStringLiteral( "API" ),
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

inline QJsonObject windowObj( const QJsonObject &inputRef, int first, int count )
{
  return { { QStringLiteral( "input_ref" ), inputRef },
           { QStringLiteral( "first_sample" ), QString::number( first ) },
           { QStringLiteral( "sample_count" ), count } };
}

inline QJsonObject varObj( const QString &alias, const QJsonObject &inputRef, int first, int count )
{
  QJsonObject out = windowObj( inputRef, first, count );
  out.insert( QStringLiteral( "alias" ), alias );
  return out;
}

inline QJsonObject prepareArgs( const QJsonObject &wellRef, const QJsonObject &axis, const QJsonArray &variables,
                                const QString &expr, const QString &mnemonic, bool processed = true,
                                const QString &reqId = QStringLiteral( "req-1" ),
                                const QString &desc = QString(), const QString &unitAnn = QString() )
{
  QJsonObject inputs{ { QStringLiteral( "well_ref" ), wellRef },
                      { QStringLiteral( "axis" ), axis },
                      { QStringLiteral( "variables" ), variables },
                      { QStringLiteral( "processed" ), processed } };
  QJsonObject params{ { QStringLiteral( "EXPRESSION" ), expr },
                      { QStringLiteral( "OUTPUT_MNEMONIC" ), mnemonic } };
  if( !desc.isEmpty() )
    params.insert( QStringLiteral( "OUTPUT_DESCRIPTION" ), desc );
  if( !unitAnn.isEmpty() )
    params.insert( QStringLiteral( "OUTPUT_UNIT_ANNOTATION" ), unitAnn );
  return { { QStringLiteral( "client_request_id" ), reqId },
           { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
           { QStringLiteral( "contract_version" ), 1 },
           { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) },
           { QStringLiteral( "inputs" ), inputs },
           { QStringLiteral( "parameters" ), params } };
}

inline QJsonObject inheritArgs( const QString &reqId, const QString &intent, const QString &sourceId )
{
  return { { QStringLiteral( "client_request_id" ), reqId },
           { QStringLiteral( "publish_intent" ), intent },
           { QStringLiteral( "contract_version" ), 1 },
           { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) },
           { QStringLiteral( "inputs" ), QJsonObject{ { QStringLiteral( "source_operation_id" ), sourceId } } } };
}

struct CurveSpec
{
  QString name, unit, description;
  QVector<double> values;
};

struct LogSource
{
  QString fileName;
  QString wellName = QStringLiteral( "M4-WELL" );
  QString depthType = QStringLiteral( "MD" );
  QString depthUnit = QStringLiteral( "M" );
  QString depthReference = QStringLiteral( "KB" );
  QVector<double> depths;
  QVector<CurveSpec> curves;
};

inline QString lasNumber( double value )
{
  return std::isnan( value ) ? QStringLiteral( "-999.25" ) : QString::number( value, 'g', 12 );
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
  values.reserve( count );
  for( int i = 0; i < count; ++i )
    values.append( first + step * i );
  return values;
}

inline LogSource standardSource( const QString &fileName = QStringLiteral( "m4_std.las" ),
                                 const QString &wellName = QStringLiteral( "M4-WELL" ) )
{
  LogSource source;
  source.fileName = fileName;
  source.wellName = wellName;
  source.depths = ramp( 6, 100.0, 1.0 );
  source.curves = { { QStringLiteral( "A" ), QStringLiteral( "API" ), QStringLiteral( "curve A" ),
                      { 0.0, 2.0, 4.0, 0.0, kNull, 10.0 } },
                    { QStringLiteral( "B" ), QStringLiteral( "G/CC" ), QStringLiteral( "curve B" ),
                      { 10.0, 8.0, kNull, 6.0, 5.0, 25.0 } },
                    { QStringLiteral( "GR" ), QStringLiteral( "API" ), QStringLiteral( "gamma ray" ),
                      { 20.0, 40.0, 60.0, 80.0, 100.0, 120.0 } } };
  return source;
}

struct ModelFixture : document_fixture::Fixture
{
  QString modelDirectory, error, wellEntity;
  QJsonObject well;
  QHash<QString, document::SourceRecord> sources;
  QHash<QString, QJsonObject> refs;
  QSet<qlonglong> confirmedLogSets;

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

  bool importTyped( const LogSource &source )
  {
    if( !init() )
      return false;
    paleo::data::DataService sdk;
    std::string why;
    if( !sdk.createProject( paleo::area_model::directory( project ).toStdString(), "m4-typed", why ) &&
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
    const std::string unit =
        source.depthUnit == QLatin1String( "FT" ) ? "ft" : ( source.depthUnit == QLatin1String( "M" ) ? "m" : source.depthUnit.toStdString() );
    logs.depthInfo = { source.depthType.toStdString(), unit, source.depthReference.toStdString(), "", "", "" };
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

  QJsonObject query( const QJsonObject &args )
  {
    paleo::query::ProjectQueryCapability q;
    q.bind( &catalog, { session.documentId(), 1, catalog.mutationSeq(), QStringLiteral( "chat" ) } );
    q.setSourceResolver( [this]( const document::SourceRef &r ) { return session.source( r ); } );
    return q.query( args );
  }

  bool collectRefs( const QString &wellId, const QString &bore = QString() )
  {
    well = query( { { QStringLiteral( "topic" ), QStringLiteral( "well_details" ) },
                    { QStringLiteral( "well_id" ), wellId } } )
               .value( QStringLiteral( "well_ref" ) )
               .toObject();
    QJsonObject args{ { QStringLiteral( "topic" ), QStringLiteral( "well_curves" ) },
                      { QStringLiteral( "well_ref" ), well } };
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
      const QJsonObject inputRef = row.value( QStringLiteral( "input_ref" ) ).toObject();
      if( inputRef.isEmpty() )
        continue;
      const QString key = row.value( QStringLiteral( "name" ) ).toString() +
                          ( bore.isEmpty() ? QString() : QLatin1Char( '@' ) + bore );
      refs.insert( key, inputRef );
    }
    return true;
  }

  bool bindModel( int expectedWells = 1, const QHash<QString, QString> &bores = {} )
  {
    if( !bind() )
      return false;
    for( const document::SourceRecord &record : session.sources() )
      sources.insert( QFileInfo( record.originalPath ).fileName(), record );
    const auto wells = catalog.storedEntities( QStringLiteral( "well" ) );
    if( wells.size() != expectedWells )
    {
      error = QStringLiteral( "expected %1 well(s), got %2" ).arg( expectedWells ).arg( wells.size() );
      return false;
    }
    wellEntity = wells.first().id;
    for( auto it = bores.constBegin(); it != bores.constEnd(); ++it )
    {
      const document::SourceRecord src = sources.value( it.key() );
      if( !src.ref.valid() )
        return false;
      const auto res = session.confirmWellboreSource(
          { src.ref, src.versionId, wellEntity, it.value(), it.value(), session.epoch(), session.revision() } );
      if( !res.ok )
      {
        error = res.error;
        return false;
      }
    }
    return collectRefs( wellEntity, bores.isEmpty() ? QString() : *bores.cbegin() );
  }

  bool open( const QVector<LogSource> &logs, const QHash<QString, QString> &bores = {} )
  {
    if( !init() )
      return false;
    for( const LogSource &log : logs )
      if( !importLas( log ) )
        return false;
    return bindModel( 1, bores );
  }

  QJsonObject ref( const QString &curve, const QString &bore = QString() ) const
  {
    return refs.value( curve + ( bore.isEmpty() ? QString() : QLatin1Char( '@' ) + bore ) );
  }
};

inline int runHostTest( QObject *test, int argc, char **argv )
{
  if( !QgisRuntime::initialize() )
    return 2;
  const int result = QTest::qExec( test, argc, argv );
  QgisRuntime::shutdown();
  return result;
}

struct HostFixture : ModelFixture
{
  ProjectDirLock lock{ project };
  LayerManifest manifest{ meta };
  QgisProjectService qgisProject;
  QgisLayerService layers{ &qgisProject, &manifest };
  SelectionContext selection;
  paleo::capability::CapabilityHost host;
  AiAssistWorkflow assist{ &layers };
  AiChatController chat;

  void rebind()
  {
    bindChatToolRunner( &chat, &assist, &layers, &catalog, project, session.documentId(), &host, &session );
  }

  bool openHost( const QVector<LogSource> &logs, const QHash<QString, QString> &bores = {} )
  {
    if( !open( logs, bores ) || !lock.tryLock( &error ) || !manifest.open( &error ) )
      return false;
    configureCapabilityCallers( &host );
    host.setTaskService( &tasks );
    host.setBindingProvider( [this] {
      return captureCapabilityBinding( &session, &catalog, &lock, &selection, chat.toolRunner() );
    } );
    session.setHostContextProvider( [this] { return host.context(); } );
    assist.setCatalog( &catalog, project );
    assist.setTaskService( &tasks );
    chat.toolRunner()->setTaskService( &tasks );
    rebind();
    chat.toolRunner()->setResultSession( QString::fromLatin1( kChatSession ) );
    return true;
  }

  QString scope() { return host.callerScope( paleo::host::Caller::Agent, QString::fromLatin1( kChatSession ) ); }
  QString operationDir() const { return project + QStringLiteral( "/.paleo/capability-ops" ); }

  static QJsonObject runOn( AiChatToolRunner &runner, const QString &name, const QJsonObject &args, bool *ok = nullptr,
                            int timeoutMs = 60000 )
  {
    QSignalSpy done( &runner, &AiChatToolRunner::toolFinished );
    runner.run( { QUuid::createUuid().toString( QUuid::WithoutBraces ), name,
                  QString::fromUtf8( QJsonDocument( args ).toJson( QJsonDocument::Compact ) ) } );
    QElapsedTimer timer;
    timer.start();
    while( done.isEmpty() && timer.elapsed() < timeoutMs )
      QCoreApplication::processEvents( QEventLoop::AllEvents, 20 );
    if( done.isEmpty() )
    {
      if( ok )
        *ok = false;
      return { { QStringLiteral( "ok" ), false }, { QStringLiteral( "code" ), QStringLiteral( "test_timeout" ) } };
    }
    if( ok )
      *ok = done.first().at( 1 ).toBool();
    return QJsonDocument::fromJson( done.first().at( 2 ).toString().toUtf8() ).object();
  }

  QJsonObject call( const QString &name, const QJsonObject &args, bool *ok = nullptr, int timeoutMs = 60000 )
  {
    return runOn( *chat.toolRunner(), name, args, ok, timeoutMs );
  }

  QJsonObject exprCall( const QJsonObject &args, bool *ok = nullptr )
  {
    return call( QString::fromLatin1( kToolName ), args, ok );
  }

  QJsonObject readCall( const QJsonObject &args, bool *ok = nullptr )
  {
    return call( QString::fromLatin1( kReadToolName ), args, ok );
  }

  QJsonObject getOp( const QString &id )
  {
    return call( QStringLiteral( "paleo.operation_get" ), { { QStringLiteral( "operation_id" ), id } } );
  }

  int modelCurveCount() const
  {
    paleo::data::DataService model;
    std::string why;
    if( !model.openProjectReadOnly( modelDirectory.toStdString(), why ) )
      return -1;
    std::vector<paleo::data::DataEntry> curves;
    const qlonglong modelWellId =
        catalog.storedEntityById( wellEntity ).extra.value( QStringLiteral( "areaModelWellId" ) ).toLongLong();
    if( !model.listData( "curves", modelWellId, curves, why ) )
      return -1;
    return int( curves.size() );
  }
};

} // namespace m4_fixture
