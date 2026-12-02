// 层：测试壳
#pragma once

// M1 受管多曲线原生聚类模型原子的测试夹具：真实 LAS/SDK 导入 → 生产 query_project 取 refs →
// 生产 Runner/Host/Recovery 驱动工具。只读保存的曲线 fixture，不用手填路径冒充发现。

#include "ai/chat/wellclustertools.h"
#include "app/aiwiring.h"
#include "app/capabilityhostwiring.h"
#include "catalog/areasourceprojection.h"
#include "catalog/areawellprojection.h"
#include "catalog/datacatalog.h"
#include "domain/documentrelation.h"
#include "fixtures/documentsourcefixture.h"
#include "io/areamodel.h"
#include "metadata/layermanifest.h"
#include "metadata/paleoprojectstore.h"
#include "metadata/projectlock.h"
#include "qgis/qgislayerservice.h"
#include "qgis/qgisprojectservice.h"
#include "services/paleotaskservice.h"
#include "services/wellclustercapabilityspec.h"
#include "services/wellclustercontract.h"
#include "services/wellclusterinputs.h"
#include "services/wellclusterresult.h"
#include "workflow/aichatcontroller.h"
#include "workflow/aichattoolrunner.h"
#include "workflow/capabilityhost.h"
#include "workflow/capabilityrecovery.h"
#include "workflow/documentsession.h"

#include <paleo_data/object_descriptor.h>
#include <paleo_data/service.h>
#include <paleo_data/wellbore_identity.h>

#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSignalSpy>
#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <QUuid>
#include <QtEndian>
#include <QtTest>

#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace m1_fixture
{

inline QString lasNumber( double v )
{
  return std::isfinite( v ) ? QString::number( v, 'g', 10 ) : QStringLiteral( "-999.25" );
}

inline QByteArray makeLasBytes( const QString &wellName, const QString &depthUnit, const QString &depthRef,
                                const QVector<double> &depths,
                                const QVector<QPair<QString, QPair<QString, QVector<double>>>> &curves )
{
  const double step = depths.size() > 1 ? ( depths.last() - depths.first() ) / ( depths.size() - 1 ) : 0.0;
  QString text = QStringLiteral(
                     "~Version\nVERS. 2.0\nWRAP. NO\n~Well\nWELL. %1\n~Parameter\nSTRT.%2 %3\nSTOP.%2 %4\nSTEP.%2 %5\n"
                     "NULL. -999.25\n%6~Curve\nDEPT.%2 : measured depth\n" )
                     .arg( wellName, depthUnit, lasNumber( depths.first() ), lasNumber( depths.last() ),
                           lasNumber( step ),
                           depthRef.isEmpty() ? QString()
                                              : QStringLiteral( "DREF. %1 : depth reference\n" ).arg( depthRef ) );
  for( const auto &c : curves )
    text += c.first + QLatin1Char( '.' ) + c.second.first + QStringLiteral( " : log\n" );
  text += QStringLiteral( "~Ascii\n" );
  for( int i = 0; i < depths.size(); ++i )
  {
    QStringList row{ lasNumber( depths.at( i ) ) };
    for( const auto &c : curves )
      row.append( lasNumber( c.second.second.at( i ) ) );
    text += row.join( QLatin1Char( ' ' ) ) + QLatin1Char( '\n' );
  }
  return text.toUtf8();
}

struct ToolResult
{
  bool ok = false;
  QJsonObject json;
  QString raw;
  // 宿主/worker 阶段的拒绝在 code；解码阶段的拒绝经 runner 错误信封带「本构建不可用：」前缀，比较时剥掉。
  QString code() const
  {
    const QString err = json.value( QStringLiteral( "error" ) ).toString();
    if( !err.isEmpty() )
    {
      const int sep = err.lastIndexOf( QChar( 0xFF1A ) ); // 全角冒号
      return sep >= 0 ? err.mid( sep + 1 ) : err;
    }
    return json.value( QStringLiteral( "code" ) ).toString();
  }
};

struct ClusterFixture : document_fixture::Fixture
{
  std::unique_ptr<LayerManifest> layers;
  std::unique_ptr<QgisProjectService> projectService;
  std::unique_ptr<QgisLayerService> layerService;
  std::unique_ptr<ProjectDirLock> lock;
  std::shared_ptr<const ProjectWriteClaim> writeClaim;
  paleo::capability::CapabilityHost host;
  AiChatController chat;
  QString error;
  bool wired = false;
  bool allowRead = true;

  bool initProject( bool readOnly = false )
  {
    if( !init() )
    {
      error = Fixture::error;
      return false;
    }
    if( readOnly )
      catalog.setLockedReadOnly( true );
    if( !bind( readOnly ) )
    {
      error = Fixture::error;
      return false;
    }
    layers = std::make_unique<LayerManifest>( meta );
    if( !layers->open( &error ) )
      return false;
    projectService = std::make_unique<QgisProjectService>();
    layerService = std::make_unique<QgisLayerService>( projectService.get(), layers.get() );
    lock = std::make_unique<ProjectDirLock>( project );
    if( !readOnly && !lock->tryLock( &error ) )
      return false;
    session.setHostContextProvider( [this] { return host.context(); } );
    rewire( readOnly );
    return true;
  }

  void bindHostInstance( paleo::capability::CapabilityHost *targetHost, AiChatController *targetChat,
                         bool readOnly = false )
  {
    writeClaim = ( !readOnly && lock ) ? lock->claim() : nullptr;
    configureCapabilityCallers( targetHost );
    targetHost->setTaskService( &tasks );
    targetHost->setCallerScope( paleo::host::Caller::Agent, QStringLiteral( "agent-m1" ) );
    targetHost->setBindingProvider( [this, readOnly]() {
      paleo::capability::HostBinding b;
      b.context.open = true;
      b.context.documentId = session.documentId();
      b.context.epoch = session.epoch();
      b.context.catalogRevision = catalog.catalogRevision();
      b.context.mutationSequence = catalog.mutationSeq();
      b.context.persistentIdentity = session.hasPersistentIdentity();
      b.context.readOnly = readOnly || catalog.refusesWrites() || store.isReadOnly();
      b.context.recoveryRequired = session.recoveryRequired();
      b.writeClaim = ( !readOnly && lock ) ? lock->claim() : nullptr;
      b.context.ownsWrites = b.writeClaim && b.writeClaim->isHeldFor( catalog.projectDir() );
      b.context.allowedEffects =
          allowRead ? unsigned( paleo::host::Read | paleo::host::PrivateStage | paleo::host::CatalogPublish |
                                paleo::host::Presentation )
                    : 0U;
      b.projectDir = project;
      b.operationDir = project + QStringLiteral( "/.paleo/capability-ops" );
      b.catalog = &catalog;
      return b;
    } );
    bindChatToolRunner( targetChat, nullptr, layerService.get(), &catalog, project, session.documentId(), targetHost, &session );
    targetChat->toolRunner()->setTaskService( &tasks );
    targetChat->toolRunner()->setResultSession( QStringLiteral( "m1-test-session" ) );
  }

  void rewire( bool readOnly = false )
  {
    bindHostInstance( &host, &chat, readOnly );
    wired = true;
  }

  bool importLasWithOptionalRef( const QString &fileName, const QString &wellName, const QString &depthUnit,
                                 const QString &lasDepthRef, const QString &confirmedMdRef, const QVector<double> &depths,
                                 const QVector<QPair<QString, QPair<QString, QVector<double>>>> &curves )
  {
    const QString path = temp.filePath( fileName );
    if( !document_fixture::write( path, makeLasBytes( wellName, depthUnit, lasDepthRef, depths, curves ) ) )
    {
      error = QStringLiteral( "write LAS failed" );
      return false;
    }
    if( !importModel( path ) )
    {
      error = Fixture::error;
      return false;
    }
    if( !confirmedMdRef.isEmpty() )
    {
      paleo::data::DataService model;
      std::string why;
      if( !model.openProject( paleo::area_model::directory( project ).toStdString(), why ) )
      {
        error = QString::fromStdString( why );
        return false;
      }
      for( const CatalogEntity &entity : catalog.storedEntities( QStringLiteral( "well" ) ) )
      {
        if( entity.name != wellName )
          continue;
        const qlonglong modelWellId = entity.extra.value( QStringLiteral( "areaModelWellId" ) ).toLongLong();
        std::vector<paleo::data::DataEntry> list;
        if( !model.listData( "curves", modelWellId, list, why ) )
        {
          error = QString::fromStdString( why );
          return false;
        }
        for( const paleo::data::DataEntry &c : list )
        {
          paleo::data::DepthInfo info;
          info.mdReference = confirmedMdRef.toStdString();
          if( !model.saveLogSetDepthInfo( c.parentId, info, why ) )
          {
            error = QString::fromStdString( why );
            return false;
          }
        }
      }
      model.closeProject();
      if( !registerAreaWells( catalog, &error ) || !registerAreaSources( catalog, &error ) )
        return false;
    }
    return true;
  }

  struct TypedCurve
  {
    paleo::data::LogCurve curve;
    std::vector<double> depths;
    std::vector<unsigned char> quality;
  };

  bool importTypedDataset( const QString &sourceName, const QString &wellName, const paleo::data::DepthInfo &logDepthInfo,
                           const QVector<TypedCurve> &curves )
  {
    const QString path = temp.filePath( sourceName );
    const QByteArray payloadBytes = sourceName.toUtf8() + QByteArray::number( curves.size() );
    if( !document_fixture::write( path, payloadBytes ) )
    {
      error = QStringLiteral( "write source failed" );
      return false;
    }
    paleo::data::DataService sdk;
    std::string why;
    const std::string root = paleo::area_model::directory( project ).toStdString();
    const bool exists = QFileInfo::exists( QString::fromStdString( root ) + QStringLiteral( "/data.sqlite" ) );
    if( !( exists ? sdk.openProject( root, why ) : sdk.createProject( root, "m1-typed", why ) ) )
    {
      error = QString::fromStdString( why );
      return false;
    }
    paleo::data::ParsedFile parsed;
    parsed.kind = "logs";
    parsed.status = "parsed";
    paleo::data::WellDataset ds;
    ds.wellInfo.wellName = wellName.toStdString();
    for( const TypedCurve &c : curves )
    {
      int idx = -1;
      for( int i = 0; i < int( ds.wellbore.logSets.size() ); ++i )
      {
        if( ds.wellbore.logSets[size_t( i )].samplingAxis.depthValues == c.depths )
        {
          idx = i;
          break;
        }
      }
      if( idx < 0 )
      {
        paleo::data::LogSet logSet;
        logSet.logSetName = ( sourceName + QStringLiteral( "_set_%1" ).arg( ds.wellbore.logSets.size() ) ).toStdString();
        logSet.depthInfo = logDepthInfo;
        logSet.samplingAxis.depthValues = c.depths;
        ds.wellbore.logSets.push_back( std::move( logSet ) );
        idx = int( ds.wellbore.logSets.size() ) - 1;
      }
      ds.wellbore.logSets[size_t( idx )].logCurves.push_back( c.curve );
    }
    parsed.wells.push_back( std::move( ds ) );
    const auto sha = QCryptographicHash::hash( payloadBytes, QCryptographicHash::Sha256 ).toHex().toStdString();
    long long srcId = 0;
    if( !sdk.importPreparedFile( path.toStdString(), path.toStdString(), path.toStdString(), sha, parsed, srcId, why ) )
    {
      error = QString::fromStdString( why );
      return false;
    }
    sdk.closeProject();

    bool needQualityPatch = false;
    for( const TypedCurve &c : curves )
      needQualityPatch = needQualityPatch || !c.quality.empty();
    if( needQualityPatch )
    {
      const QString connName = QStringLiteral( "m1-qual-%1" ).arg( QUuid::createUuid().toString( QUuid::WithoutBraces ) );
      {
        QSqlDatabase db = QSqlDatabase::addDatabase( QStringLiteral( "QSQLITE" ), connName );
        db.setDatabaseName( QString::fromStdString( root ) + QStringLiteral( "/data.sqlite" ) );
        if( !db.open() )
        {
          error = QStringLiteral( "open data.sqlite failed" );
          return false;
        }
        for( const TypedCurve &c : curves )
        {
          if( c.quality.empty() )
            continue;
          QByteArray qBytes( reinterpret_cast<const char *>( c.quality.data() ), int( c.quality.size() ) );
          QSqlQuery q( db );
          q.prepare( QStringLiteral(
              "UPDATE curves SET quality=? WHERE name=? AND id IN (SELECT c.id FROM curves c JOIN log_sets l ON "
              "l.id=c.set_id JOIN wells w ON w.id=l.well_id WHERE w.name=?)" ) );
          q.addBindValue( qBytes );
          q.addBindValue( QString::fromStdString( c.curve.curveName ) );
          q.addBindValue( wellName );
          if( !q.exec() )
          {
            error = QStringLiteral( "update quality failed" );
            db.close();
            return false;
          }
        }
        db.close();
      }
      QSqlDatabase::removeDatabase( connName );
      if( !sdk.openProject( root, why ) || !sdk.upgradeCurveWindowStorage( why ) )
      {
        error = QString::fromStdString( why );
        return false;
      }
      sdk.closeProject();
    }
    if( !registerAreaWells( catalog, &error ) || !registerAreaSources( catalog, &error ) )
      return false;
    return true;
  }

  ToolResult runTool( const QString &name, const QJsonObject &args, int quotaBytes = 0 )
  {
    ToolResult out;
    AiChatToolRunner *runner = chat.toolRunner();
    QSignalSpy spy( runner, &AiChatToolRunner::toolFinished );
    const QString id = QUuid::createUuid().toString( QUuid::WithoutBraces );
    const QByteArray rawArgs = QJsonDocument( args ).toJson( QJsonDocument::Compact );
    runner->run( ChatToolCall{ id, name, QString::fromUtf8( rawArgs ) }, quotaBytes );
    QElapsedTimer timer;
    timer.start();
    while( timer.elapsed() < 15000 )
    {
      QCoreApplication::processEvents( QEventLoop::AllEvents, 10 );
      for( const auto &row : spy )
      {
        const ChatToolCall call = qvariant_cast<ChatToolCall>( row.at( 0 ) );
        if( call.id == id )
        {
          out.ok = row.at( 1 ).toBool();
          out.raw = row.at( 2 ).toString();
          out.json = QJsonDocument::fromJson( out.raw.toUtf8() ).object();
          return out;
        }
      }
      QTest::qWait( 2 );
    }
    out.json = QJsonObject{ { QStringLiteral( "code" ), QStringLiteral( "timeout" ) } };
    return out;
  }

  static ToolResult runOn( AiChatController &target, const QString &name, const QJsonObject &args, int quotaBytes = 0 )
  {
    ToolResult out;
    AiChatToolRunner *runner = target.toolRunner();
    QSignalSpy spy( runner, &AiChatToolRunner::toolFinished );
    const QString id = QUuid::createUuid().toString( QUuid::WithoutBraces );
    const QByteArray rawArgs = QJsonDocument( args ).toJson( QJsonDocument::Compact );
    runner->run( ChatToolCall{ id, name, QString::fromUtf8( rawArgs ) }, quotaBytes );
    QElapsedTimer timer;
    timer.start();
    while( timer.elapsed() < 15000 )
    {
      QCoreApplication::processEvents( QEventLoop::AllEvents, 10 );
      for( const auto &row : spy )
      {
        const ChatToolCall call = qvariant_cast<ChatToolCall>( row.at( 0 ) );
        if( call.id == id )
        {
          out.ok = row.at( 1 ).toBool();
          out.raw = row.at( 2 ).toString();
          out.json = QJsonDocument::fromJson( out.raw.toUtf8() ).object();
          return out;
        }
      }
      QTest::qWait( 2 );
    }
    out.json = QJsonObject{ { QStringLiteral( "code" ), QStringLiteral( "timeout" ) } };
    return out;
  }

  QJsonObject queryWellRef( const QString &wellName )
  {
    const ToolResult wells = runTool( QStringLiteral( "paleo.query_project" ),
                                      { { QStringLiteral( "topic" ), QStringLiteral( "wells" ) },
                                        { QStringLiteral( "page_size" ), 16 } } );
    if( !wells.ok )
      return {};
    for( const QJsonValue &v : wells.json.value( QStringLiteral( "wells" ) ).toArray() )
    {
      const QJsonObject w = v.toObject();
      if( w.value( QStringLiteral( "name" ) ).toString() == wellName )
        return w.value( QStringLiteral( "well_ref" ) ).toObject();
    }
    return {};
  }

  // wellboreKey 非空时按公开查询的 wellbore_key 过滤：input_ref 携带已确认井支键。
  QHash<QString, QJsonObject> queryCurveRefs( const QJsonObject &wellRef, const QString &wellboreKey = {} )
  {
    QJsonObject args{ { QStringLiteral( "topic" ), QStringLiteral( "well_curves" ) },
                      { QStringLiteral( "well_ref" ), wellRef },
                      { QStringLiteral( "page_size" ), 16 } };
    if( !wellboreKey.isEmpty() )
      args.insert( QStringLiteral( "wellbore_key" ), wellboreKey );
    const ToolResult res = runTool( QStringLiteral( "paleo.query_project" ), args );
    QHash<QString, QJsonObject> out;
    if( !res.ok )
      return out;
    for( const QJsonValue &v : res.json.value( QStringLiteral( "curves" ) ).toArray() )
    {
      const QJsonObject row = v.toObject();
      if( row.value( QStringLiteral( "metadataReady" ) ).toBool() )
        out.insert( row.value( QStringLiteral( "name" ) ).toString(), row.value( QStringLiteral( "input_ref" ) ).toObject() );
    }
    return out;
  }
};

// 两簇可分的合成曲线：上半段低 GR 高 RHOB，下半段高 GR 低 RHOB（中点切换）。
inline void twoClusterCurves( int rows, QVector<double> *depths, QVector<double> *gr, QVector<double> *rhob )
{
  depths->clear();
  gr->clear();
  rhob->clear();
  for( int i = 0; i < rows; ++i )
  {
    depths->append( 1000.0 + double( i ) * 0.5 );
    const bool upper = i < rows / 2;
    gr->append( upper ? 40.0 + double( i % 3 ) : 110.0 + double( i % 3 ) );
    rhob->append( upper ? 2.55 - double( i % 2 ) * 0.01 : 2.25 - double( i % 2 ) * 0.01 );
  }
}

inline QJsonObject fitPrepareArgs( const QJsonObject &wellRef, const QStringList &names, const QHash<QString, QJsonObject> &curves,
                                   int firstSample, int sampleCount, const QString &reqId, const QString &method = {},
                                   int k = 2, const QString &seed = {}, int maxIterations = 100 )
{
  QJsonArray features;
  int slot = 0;
  for( const QString &name : names )
  {
    features.append( QJsonObject{ { QStringLiteral( "slot" ), slot++ },
                                  { QStringLiteral( "curve_name" ), name },
                                  { QStringLiteral( "window" ),
                                    QJsonObject{ { QStringLiteral( "input_ref" ), curves.value( name ) },
                                                 { QStringLiteral( "first_sample" ), firstSample },
                                                 { QStringLiteral( "sample_count" ), sampleCount } } } } );
  }
  QJsonObject parameters{ { QStringLiteral( "k" ), k }, { QStringLiteral( "max_iterations" ), maxIterations },
                          { QStringLiteral( "seed" ), seed.isEmpty() ? QStringLiteral( "42" ) : seed } };
  if( !method.isEmpty() )
    parameters.insert( QStringLiteral( "method" ), method );
  return { { QStringLiteral( "client_request_id" ), reqId },
           { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
           { QStringLiteral( "contract_version" ), 1 },
           { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) },
           { QStringLiteral( "inputs" ),
             QJsonObject{ { QStringLiteral( "mode" ), QStringLiteral( "fit" ) },
                          { QStringLiteral( "well_ref" ), wellRef },
                          { QStringLiteral( "features" ), features },
                          { QStringLiteral( "processed" ), false } } },
           { QStringLiteral( "parameters" ), parameters } };
}

inline QJsonObject applyPrepareArgs( const QJsonObject &wellRef, const QStringList &names, const QHash<QString, QJsonObject> &curves,
                                     int firstSample, int sampleCount, const QJsonObject &modelRef, const QString &reqId )
{
  QJsonArray features;
  int slot = 0;
  for( const QString &name : names )
  {
    features.append( QJsonObject{ { QStringLiteral( "slot" ), slot++ },
                                  { QStringLiteral( "curve_name" ), name },
                                  { QStringLiteral( "window" ),
                                    QJsonObject{ { QStringLiteral( "input_ref" ), curves.value( name ) },
                                                 { QStringLiteral( "first_sample" ), firstSample },
                                                 { QStringLiteral( "sample_count" ), sampleCount } } } } );
  }
  return { { QStringLiteral( "client_request_id" ), reqId },
           { QStringLiteral( "publish_intent" ), QStringLiteral( "prepare" ) },
           { QStringLiteral( "contract_version" ), 1 },
           { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) },
           { QStringLiteral( "inputs" ),
             QJsonObject{ { QStringLiteral( "mode" ), QStringLiteral( "apply" ) },
                          { QStringLiteral( "well_ref" ), wellRef },
                          { QStringLiteral( "features" ), features },
                          { QStringLiteral( "processed" ), false },
                          { QStringLiteral( "model_ref" ), modelRef } } } };
}

inline QJsonObject inheritArgs( const QString &reqId, const QString &intent, const QString &sourceOpId )
{
  return { { QStringLiteral( "client_request_id" ), reqId },
           { QStringLiteral( "publish_intent" ), intent },
           { QStringLiteral( "contract_version" ), 1 },
           { QStringLiteral( "binding_mode" ), QStringLiteral( "pinned-value" ) },
           { QStringLiteral( "inputs" ), QJsonObject{ { QStringLiteral( "source_operation_id" ), sourceOpId } } } };
}

} // namespace m1_fixture
