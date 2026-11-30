// 层：测试壳
#pragma once

#include "ai/chat/traceinversiontools.h"
#include "algorithms/inversion/bandlimit.h"
#include "algorithms/inversion/sparse.h"
#include "algorithms/inversion/wavelet.h"
#include "app/aiwiring.h"
#include "app/capabilityhostwiring.h"
#include "catalog/areasourceprojection.h"
#include "catalog/areawellprojection.h"
#include "catalog/datacatalog.h"
#include "io/areamodel.h"
#include "metadata/layermanifest.h"
#include "metadata/paleoprojectstore.h"
#include "metadata/projectlock.h"
#include "qgis/qgislayerservice.h"
#include "qgis/qgisprojectservice.h"
#include "qgis/qgisruntime.h"
#include "services/paleotaskservice.h"
#include "services/traceinversioncapabilityspec.h"
#include "services/traceinversioncontract.h"
#include "services/traceinversioninputs.h"
#include "services/traceinversionresult.h"
#include "workflow/aichatcontroller.h"
#include "workflow/aichattoolrunner.h"
#include "workflow/capabilityhost.h"
#include "workflow/capabilityrecovery.h"
#include "workflow/documentsession.h"

#include <paleo_data/service.h>

#include <QDir>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QTimer>
#include <QtEndian>
#include <QtTest>

#include <cmath>
#include <cstring>
#include <limits>
#include <vector>

namespace k1_fixture
{

inline std::vector<float> convolveSame( const std::vector<float> &r, const paleo::inversion::Wavelet &w )
{
  const int n = int( r.size() );
  const int wl = w.sampleCount();
  const int peakOffset = int( std::lround( w.t0Ms / w.sampleIntervalMs ) );
  std::vector<float> out( size_t( n ), 0.0f );
  for( int i = 0; i < n; ++i )
  {
    double acc = 0.0;
    for( int j = 0; j < wl; ++j )
    {
      const int k = i - peakOffset - j;
      if( k >= 0 && k < n )
        acc += double( r[size_t( k )] ) * double( w.samples[size_t( j )] );
    }
    out[size_t( i )] = float( acc );
  }
  return out;
}

inline QByteArray makeSegy( int nSamples, double dtMs, double firstTimeMs,
                            const std::vector<std::vector<float>> &traces )
{
  QByteArray bytes( 3600, '\0' );
  for( int i = 0; i < 3200; ++i )
    bytes[i] = ' ';
  const quint16 dtUs = quint16( std::lround( dtMs * 1000.0 ) );
  qToBigEndian<quint16>( dtUs, bytes.data() + 3216 );
  qToBigEndian<quint16>( quint16( nSamples ), bytes.data() + 3220 );
  qToBigEndian<quint16>( 5, bytes.data() + 3224 ); // IEEE float32
  qToBigEndian<quint16>( 0x0100, bytes.data() + 3500 );
  qToBigEndian<quint16>( 1, bytes.data() + 3502 );
  const qint16 delrt = qint16( std::lround( firstTimeMs ) );
  for( int t = 0; t < int( traces.size() ); ++t )
  {
    QByteArray tr( 240 + nSamples * 4, '\0' );
    qToBigEndian<quint32>( quint32( t + 1 ), tr.data() + 0 );
    qToBigEndian<quint32>( quint32( 1000 + t ), tr.data() + 4 ); // traceNumber != traceIndex
    qToBigEndian<quint16>( 1, tr.data() + 70 );
    qToBigEndian<qint16>( delrt, tr.data() + 108 );
    qToBigEndian<quint16>( quint16( nSamples ), tr.data() + 114 );
    qToBigEndian<quint16>( dtUs, tr.data() + 116 );
    qToBigEndian<quint32>( quint32( 500000 + t * 25 ), tr.data() + 180 );
    qToBigEndian<quint32>( quint32( 4000000 + t * 25 ), tr.data() + 184 );
    qToBigEndian<quint32>( quint32( 100 + t / 2 ), tr.data() + 188 );
    qToBigEndian<quint32>( quint32( 200 + t % 2 ), tr.data() + 192 );
    const auto &vals = traces[size_t( t )];
    for( int s = 0; s < nSamples; ++s )
    {
      const float v = s < int( vals.size() ) ? vals[size_t( s )] : 0.0f;
      quint32 bits = 0;
      std::memcpy( &bits, &v, 4 );
      qToBigEndian<quint32>( bits, tr.data() + 240 + s * 4 );
    }
    bytes.append( tr );
  }
  return bytes;
}

inline bool writeFile( const QString &path, const QByteArray &bytes )
{
  QDir().mkpath( QFileInfo( path ).absolutePath() );
  QFile f( path );
  return f.open( QIODevice::WriteOnly ) && f.write( bytes ) == bytes.size();
}

struct ToolResult
{
  bool ok = false;
  QJsonObject payload;
  QString raw;
};

inline ToolResult callTool( AiChatToolRunner *runner, const QString &id, const QString &name, const QJsonObject &args )
{
  ToolResult out;
  bool done = false;
  QEventLoop loop;
  QMetaObject::Connection conn = QObject::connect(
      runner, &AiChatToolRunner::toolFinished, runner,
      [&]( const ChatToolCall &call, bool ok, const QString &json ) {
        if( call.id != id )
          return;
        out.ok = ok;
        out.raw = json;
        out.payload = QJsonDocument::fromJson( json.toUtf8() ).object();
        done = true;
        loop.quit();
      } );
  ChatToolCall call;
  call.id = id;
  call.name = name;
  call.argumentsJson = QString::fromUtf8( QJsonDocument( args ).toJson( QJsonDocument::Compact ) );
  runner->run( call );
  if( !done )
  {
    QTimer timer;
    timer.setSingleShot( true );
    QObject::connect( &timer, &QTimer::timeout, &loop, &QEventLoop::quit );
    timer.start( 25000 );
    loop.exec();
  }
  QObject::disconnect( conn );
  return out;
}

inline int runHostTest( QObject *test, int argc, char **argv )
{
  if( !QgisRuntime::initialize() )
    return 2;
  const int result = QTest::qExec( test, argc, argv );
  QgisRuntime::shutdown();
  return result;
}

struct SeismicProjectFixture
{
  QTemporaryDir temp;
  QString project = temp.filePath( QStringLiteral( "project" ) );
  QString meta = project + QStringLiteral( "/project.sqlite" );
  QString error;
  DataCatalog catalog;
  PaleoProjectStore store;
  PaleoTaskService tasks{ &store };
  paleo::document::DocumentSession session{ &store, &tasks };
  std::unique_ptr<ProjectDirLock> lock;
  std::unique_ptr<LayerManifest> manifest;
  std::unique_ptr<QgisProjectService> qgisProject;
  std::unique_ptr<QgisLayerService> layers;
  std::unique_ptr<paleo::capability::CapabilityHost> host;
  std::unique_ptr<AiChatController> controller;
  std::shared_ptr<const ProjectWriteClaim> writeClaim;

  bool init( bool readOnly = false )
  {
    QDir().mkpath( project );
    store.setProjectPaths( project + QStringLiteral( "/project.qgz" ), project + QStringLiteral( "/project.gpkg" ),
                           meta );
    if( !catalog.open( project, &error ) )
      return false;
    if( readOnly )
      catalog.setLockedReadOnly( true );
    return true;
  }

  bool importSegy( const QString &name, const QByteArray &segyBytes, const QString &timeType = QStringLiteral( "TWT" ),
                   const QString &timeUnit = QStringLiteral( "ms" ),
                   const QString &timeRef = QStringLiteral( "MSL" ),
                   const QString &ampUnit = QStringLiteral( "arbitrary" ), bool projectToCatalog = true )
  {
    const QString path = temp.filePath( name );
    if( !writeFile( path, segyBytes ) )
    {
      error = QStringLiteral( "write failed" );
      return false;
    }
    paleo::data::DataService service;
    std::string why;
    const std::string root = paleo::area_model::directory( project ).toStdString();
    const bool exists = QFileInfo::exists( QString::fromStdString( root ) + QStringLiteral( "/data.sqlite" ) );
    if( !( exists ? service.openProject( root, why ) : service.createProject( root, "fixture", why ) ) )
    {
      error = QString::fromUtf8( why );
      return false;
    }
    paleo::data::ImportOptions opts;
    opts.copySources = false;
    paleo::data::ImportReport report;
    if( !service.importFile( path.toUtf8().toStdString(), opts, report, why ) )
    {
      error = QString::fromUtf8( why );
      return false;
    }
    std::vector<paleo::data::DataEntry> volumes;
    if( !service.listData( "volumes", 0, volumes, why ) || volumes.empty() )
    {
      error = QStringLiteral( "no imported volume" );
      return false;
    }
    if( !timeType.isEmpty() || !timeUnit.isEmpty() || !timeRef.isEmpty() || !ampUnit.isEmpty() )
    {
      const long long vid = volumes.back().id;
      paleo::data::SeismicVolume vol;
      if( !service.readVolume( vid, vol, why ) )
      {
        error = QString::fromUtf8( why );
        return false;
      }
      vol.sampling.timeType = timeType.toStdString();
      if( !timeUnit.isEmpty() )
      {
        if( timeUnit == QLatin1String( "s" ) && vol.sampling.timeUnit == "ms" )
        {
          vol.sampling.firstTime /= 1000.0;
          vol.sampling.sampleInterval /= 1000.0;
        }
        vol.sampling.timeUnit = timeUnit.toStdString();
      }
      vol.sampling.timeReference = timeRef.toStdString();
      vol.amplitudeUnit = ampUnit.toStdString();
      if( !service.saveVolume( vid, vol, why ) )
      {
        error = QString::fromUtf8( why );
        return false;
      }
    }
    service.closeProject();
    if( !projectToCatalog )
      return true;
    return registerAreaWells( catalog, &error ) && registerAreaSources( catalog, &error );
  }

  bool bindHost( bool readOnly = false )
  {
    if( readOnly )
      catalog.setLockedReadOnly( true );
    if( !session.bind( &catalog, meta, QStringLiteral( "fixture-document" ), readOnly, &error ) )
      return false;
    session.setHostContextProvider( [this] { return host ? host->context() : paleo::host::CallContext{}; } );
    lock = std::make_unique<ProjectDirLock>( project );
    if( !readOnly && !lock->tryLock( &error ) )
      return false;
    manifest = std::make_unique<LayerManifest>( meta );
    if( !manifest->open( &error ) )
      return false;
    qgisProject = std::make_unique<QgisProjectService>();
    layers = std::make_unique<QgisLayerService>( qgisProject.get(), manifest.get() );
    host = std::make_unique<paleo::capability::CapabilityHost>();
    host->setTaskService( &tasks );
    configureCapabilityCallers( host.get() );
    writeClaim = ( !readOnly && lock ) ? lock->claim() : nullptr;
    host->setBindingProvider( [this, readOnly]() {
      paleo::capability::HostBinding b;
      b.context.open = true;
      b.context.documentId = session.documentId();
      b.context.epoch = session.epoch();
      b.context.catalogRevision = catalog.catalogRevision();
      b.context.mutationSequence = catalog.mutationSeq();
      b.context.persistentIdentity = session.hasPersistentIdentity();
      b.context.readOnly = readOnly;
      b.context.recoveryRequired = session.recoveryRequired();
      b.writeClaim = ( !readOnly && lock ) ? lock->claim() : nullptr;
      b.context.ownsWrites = b.writeClaim && b.writeClaim->isHeldFor( catalog.projectDir() );
      b.context.allowedEffects = unsigned( paleo::host::Read | paleo::host::PrivateStage |
                                           paleo::host::CatalogPublish | paleo::host::Presentation );
      b.projectDir = project;
      b.operationDir = project + QStringLiteral( "/.paleo/capability-ops" );
      b.catalog = &catalog;
      return b;
    } );
    controller = std::make_unique<AiChatController>();
    controller->toolRunner()->setTaskService( &tasks );
    bindChatToolRunner( controller.get(), nullptr, layers.get(), &catalog, project,
                        QStringLiteral( "fixture-document" ), host.get(), &session );
    controller->toolRunner()->setResultSession( QStringLiteral( "k1-trace-chat" ) );
    return true;
  }

  QString scope() const
  {
    return host ? host->callerScope( paleo::host::Caller::Agent, QStringLiteral( "k1-trace-chat" ) ) : QString();
  }

  QString operationDir() const { return project + QStringLiteral( "/.paleo/capability-ops" ); }

  void rebindHost( bool readOnly = false )
  {
    writeClaim = ( !readOnly && lock ) ? lock->claim() : nullptr;
    host->setBindingProvider( [this, readOnly]() {
      paleo::capability::HostBinding b;
      b.context.open = true;
      b.context.documentId = session.documentId();
      b.context.epoch = session.epoch();
      b.context.catalogRevision = catalog.catalogRevision();
      b.context.mutationSequence = catalog.mutationSeq();
      b.context.persistentIdentity = session.hasPersistentIdentity();
      b.context.readOnly = readOnly;
      b.context.recoveryRequired = session.recoveryRequired();
      b.writeClaim = ( !readOnly && lock ) ? lock->claim() : nullptr;
      b.context.ownsWrites = b.writeClaim && b.writeClaim->isHeldFor( catalog.projectDir() );
      b.context.allowedEffects = unsigned( paleo::host::Read | paleo::host::PrivateStage |
                                           paleo::host::CatalogPublish | paleo::host::Presentation );
      b.projectDir = project;
      b.operationDir = project + QStringLiteral( "/.paleo/capability-ops" );
      b.catalog = &catalog;
      return b;
    } );
  }

  bool restartHost( bool readOnly = false )
  {
    controller.reset();
    host.reset();
    writeClaim.reset();
    lock.reset();
    layers.reset();
    qgisProject.reset();
    manifest.reset();
    return bindHost( readOnly );
  }
};

} // namespace k1_fixture
