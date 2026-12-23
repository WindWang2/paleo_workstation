// 层：功能
#include "sourcesinkworkflow.h"

#include "../catalog/datacatalog.h"
#include "../catalog/frameworkstore.h"
#include "../catalog/sourcesinkstore.h"
#include "../qgis/sourcesinklayerops.h"

#include <QDir>
#include <QFileInfo>
#include <QVariantMap>
#include <cmath>

namespace SourceSink
{

SourceSinkWorkflow::SourceSinkWorkflow( QObject *parent )
  : QObject( parent )
{
}

void SourceSinkWorkflow::bindProject( DataCatalog *catalog, const QString &projectDir )
{
  m_catalog = catalog;
  m_projectDir = projectDir;
  m_hasDocument = false;
  m_activeAssetId.clear();
  m_workingCopyPath.clear();
  m_doc = SystemDocument();
  setDirty( false );
  emit documentChanged();
}

void SourceSinkWorkflow::setReadOnly( bool readOnly )
{
  m_readOnly = readOnly;
}

bool SourceSinkWorkflow::isReadOnly() const
{
  return m_readOnly || ( m_catalog != nullptr && m_catalog->refusesWrites() );
}

bool SourceSinkWorkflow::hasFramework() const
{
  if ( !m_catalog || m_projectDir.isEmpty() )
    return false;
  SequenceFramework::FrameworkStore fwStore( m_catalog, m_projectDir );
  if ( !fwStore.hasFramework() )
    return false;
  SequenceFramework::Framework fw;
  return fwStore.load( &fw ) && !fw.units.isEmpty();
}

QVector<SequenceFramework::FrameworkUnit> SourceSinkWorkflow::availableUnits() const
{
  if ( !m_catalog || m_projectDir.isEmpty() )
    return {};
  SequenceFramework::FrameworkStore fwStore( m_catalog, m_projectDir );
  SequenceFramework::Framework fw;
  if ( !fwStore.load( &fw ) || fw.units.isEmpty() )
    return {};
  const QVector<SequenceFramework::FrameworkUnit> leaves = SequenceFramework::leavesOf( fw );
  return leaves.isEmpty() ? fw.units : leaves;
}

QString SourceSinkWorkflow::unitDisplayPath( const QString &unitId ) const
{
  if ( !m_catalog || m_projectDir.isEmpty() || unitId.isEmpty() )
    return QString();
  SequenceFramework::FrameworkStore fwStore( m_catalog, m_projectDir );
  SequenceFramework::Framework fw;
  if ( !fwStore.load( &fw ) )
    return QString();
  return SequenceFramework::unitPath( fw, unitId );
}

paleo::VoidResult SourceSinkWorkflow::ensureWritable() const
{
  if ( !m_catalog || m_projectDir.isEmpty() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_project" ),
                                     QStringLiteral( "请先打开工程" ) );
  if ( isReadOnly() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.read_only" ),
                                     QStringLiteral( "工程处于只读状态，禁止绘制或保存源汇系统" ) );
  return paleo::VoidResult::ok( {} );
}

void SourceSinkWorkflow::setDirty( bool dirty )
{
  if ( m_dirty == dirty )
    return;
  m_dirty = dirty;
  emit dirtyChanged( m_dirty );
}

paleo::VoidResult SourceSinkWorkflow::persistWorkingCopy()
{
  if ( !m_hasDocument || m_workingCopyPath.isEmpty() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_working_copy" ),
                                     QStringLiteral( "没有已打开的源汇系统工作副本" ) );
  const paleo::VoidResult w = SourceSinkStore::writeGpkg( m_workingCopyPath, m_doc );
  if ( !w )
    return w;
  if ( m_autoSyncLayers )
    (void)syncWorkingCopyToLayers();
  return paleo::VoidResult::ok( {} );
}

paleo::VoidResult SourceSinkWorkflow::syncWorkingCopyToLayers()
{
  if ( !m_hasDocument || m_workingCopyPath.isEmpty() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_working_copy" ),
                                     QStringLiteral( "没有已打开的源汇系统工作副本" ) );
  const auto r = loadIntoProject( m_workingCopyPath, m_doc.title, m_doc.binding.unitId );
  if ( !r )
    return paleo::VoidResult::error( r.code(), r.message() );
  return paleo::VoidResult::ok( {} );
}

paleo::VoidResult SourceSinkWorkflow::createOrOpenForUnit( const QString &unitId )
{
  if ( !m_catalog || m_projectDir.isEmpty() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_project" ),
                                     QStringLiteral( "请先打开工程" ) );
  SequenceFramework::FrameworkStore fwStore( m_catalog, m_projectDir );
  SequenceFramework::Framework fw;
  QString fwErr;
  if ( !fwStore.hasFramework() || !fwStore.load( &fw, &fwErr ) || fw.units.isEmpty() )
    return paleo::VoidResult::error(
        QStringLiteral( "sourcesink.no_framework" ),
        QStringLiteral( "当前工程尚未建立地层格架，请先创建地层格架并选择单元后再新建源汇系统" ) );

  SourceSinkStore store( m_catalog, m_projectDir );
  const QString existingId = store.assetIdForUnit( unitId );
  if ( !existingId.isEmpty() )
    return openAsset( existingId );

  const paleo::VoidResult wr = ensureWritable();
  if ( !wr )
    return wr;

  const QString fwAssetId = fwStore.assetId();
  const QString fwVerId = m_catalog->currentVersion( fwAssetId ).id;
  const auto bindRes = bindToFrameworkUnit( fw, fwAssetId, fwVerId, unitId );
  if ( !bindRes )
    return paleo::VoidResult::error( bindRes.code(), bindRes.message() );

  const FrameworkBinding binding = bindRes.value();
  SystemDocument doc;
  doc.schemaVersion = kSchemaVersion;
  doc.title = QStringLiteral( "%1 源汇系统" ).arg( binding.unitPath );
  doc.crsWkt = DataCatalog::localGridCrsWkt();
  doc.binding = binding;

  m_doc = doc;
  m_activeAssetId.clear();
  m_workingCopyPath = store.workingCopyPath( unitId );
  m_hasDocument = true;

  const paleo::VoidResult pr = persistWorkingCopy();
  if ( !pr )
  {
    m_hasDocument = false;
    return pr;
  }
  setDirty( true );
  emit documentChanged();
  emit statusMessage( QStringLiteral( "已新建源汇系统工作副本：%1" ).arg( m_doc.title ) );
  return paleo::VoidResult::ok( {} );
}

paleo::VoidResult SourceSinkWorkflow::openAsset( const QString &assetId )
{
  if ( !m_catalog || m_projectDir.isEmpty() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_project" ),
                                     QStringLiteral( "请先打开工程" ) );
  SourceSinkStore store( m_catalog, m_projectDir );
  const auto loadRes = store.load( assetId );
  if ( !loadRes )
    return paleo::VoidResult::error( loadRes.code(), loadRes.message() );

  m_doc = loadRes.value();
  m_activeAssetId = assetId;
  const QString draftKey = m_doc.binding.unitId.isEmpty() ? assetId : m_doc.binding.unitId;
  m_workingCopyPath = store.workingCopyPath( draftKey );
  m_hasDocument = true;

  const paleo::VoidResult pr = persistWorkingCopy();
  if ( !pr )
  {
    m_hasDocument = false;
    return pr;
  }
  setDirty( false );
  emit documentChanged();
  emit statusMessage( QStringLiteral( "已打开源汇系统：%1" ).arg( m_doc.title ) );
  return paleo::VoidResult::ok( {} );
}

paleo::Result<QString> SourceSinkWorkflow::addSource( const QPointF &localPoint, double azimuthDeg,
                                                      const QString &name, const QString &linkId,
                                                      const QString &note )
{
  const paleo::VoidResult wr = ensureWritable();
  if ( !wr )
    return paleo::Result<QString>::error( wr.code(), wr.message() );
  if ( !m_hasDocument )
    return paleo::Result<QString>::error( QStringLiteral( "sourcesink.no_document" ),
                                          QStringLiteral( "请先新建或打开一个源汇系统" ) );

  SourceFeature s;
  s.id = nextSourceId( m_doc );
  s.name = name.trimmed().isEmpty() ? QStringLiteral( "源 %1" ).arg( m_doc.sources.size() + 1 ) : name.trimmed();
  s.point = localPoint;
  s.azimuthDeg = normalizeAzimuthDeg( azimuthDeg );
  s.linkId = linkId.trimmed();
  s.note = note.trimmed();

  const paleo::VoidResult vr = validateSource( s );
  if ( !vr )
    return paleo::Result<QString>::error( vr.code(), vr.message() );

  m_doc.sources.append( s );
  const paleo::VoidResult pr = persistWorkingCopy();
  if ( !pr )
  {
    m_doc.sources.removeLast();
    return paleo::Result<QString>::error( pr.code(), pr.message() );
  }
  setDirty( true );
  emit documentChanged();
  emit statusMessage( QStringLiteral( "已添加源点 %1（方位角 %2°）" ).arg( s.name ).arg( s.azimuthDeg, 0, 'f', 1 ) );
  return paleo::Result<QString>::ok( s.id );
}

paleo::VoidResult SourceSinkWorkflow::updateSourceAzimuth( const QString &sourceId, double azimuthDeg )
{
  const paleo::VoidResult wr = ensureWritable();
  if ( !wr )
    return wr;
  if ( !m_hasDocument )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_document" ),
                                     QStringLiteral( "没有已打开的源汇系统" ) );
  const double norm = normalizeAzimuthDeg( azimuthDeg );
  if ( !std::isfinite( norm ) )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.invalid_azimuth" ),
                                     QStringLiteral( "方位角数值无效" ) );
  for ( SourceFeature &s : m_doc.sources )
  {
    if ( s.id == sourceId )
    {
      const double prev = s.azimuthDeg;
      s.azimuthDeg = norm;
      const paleo::VoidResult pr = persistWorkingCopy();
      if ( !pr )
      {
        s.azimuthDeg = prev;
        return pr;
      }
      setDirty( true );
      emit documentChanged();
      emit statusMessage( QStringLiteral( "已更新源点 %1 方位角为 %2°" ).arg( s.name ).arg( norm, 0, 'f', 1 ) );
      return paleo::VoidResult::ok( {} );
    }
  }
  return paleo::VoidResult::error( QStringLiteral( "sourcesink.feature_not_found" ),
                                   QStringLiteral( "未找到源点：%1" ).arg( sourceId ) );
}

paleo::VoidResult SourceSinkWorkflow::updateSourceAttributes( const QString &sourceId, const QString &name,
                                                              double azimuthDeg, const QString &linkId,
                                                              const QString &note )
{
  const paleo::VoidResult wr = ensureWritable();
  if ( !wr )
    return wr;
  if ( !m_hasDocument )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_document" ),
                                     QStringLiteral( "没有已打开的源汇系统" ) );
  const double norm = normalizeAzimuthDeg( azimuthDeg );
  if ( !std::isfinite( norm ) )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.invalid_azimuth" ),
                                     QStringLiteral( "方位角数值无效" ) );
  for ( SourceFeature &s : m_doc.sources )
  {
    if ( s.id == sourceId )
    {
      const SourceFeature backup = s;
      if ( !name.trimmed().isEmpty() )
        s.name = name.trimmed();
      s.azimuthDeg = norm;
      s.linkId = linkId.trimmed();
      s.note = note.trimmed();
      const paleo::VoidResult pr = persistWorkingCopy();
      if ( !pr )
      {
        s = backup;
        return pr;
      }
      setDirty( true );
      emit documentChanged();
      return paleo::VoidResult::ok( {} );
    }
  }
  return paleo::VoidResult::error( QStringLiteral( "sourcesink.feature_not_found" ),
                                   QStringLiteral( "未找到源点：%1" ).arg( sourceId ) );
}

paleo::Result<QString> SourceSinkWorkflow::addSink( const QPolygonF &localPolygon, const QString &name,
                                                    const QString &linkId, const QString &note )
{
  const paleo::VoidResult wr = ensureWritable();
  if ( !wr )
    return paleo::Result<QString>::error( wr.code(), wr.message() );
  if ( !m_hasDocument )
    return paleo::Result<QString>::error( QStringLiteral( "sourcesink.no_document" ),
                                          QStringLiteral( "请先新建或打开一个源汇系统" ) );
  SinkFeature k;
  k.id = nextSinkId( m_doc );
  k.name = name.trimmed().isEmpty() ? QStringLiteral( "汇 %1" ).arg( m_doc.sinks.size() + 1 ) : name.trimmed();
  k.polygon = closedRing( localPolygon );
  k.linkId = linkId.trimmed();
  k.note = note.trimmed();

  const paleo::VoidResult vr = validateSink( k );
  if ( !vr )
    return paleo::Result<QString>::error( vr.code(), vr.message() );

  m_doc.sinks.append( k );
  const paleo::VoidResult pr = persistWorkingCopy();
  if ( !pr )
  {
    m_doc.sinks.removeLast();
    return paleo::Result<QString>::error( pr.code(), pr.message() );
  }
  setDirty( true );
  emit documentChanged();
  emit statusMessage( QStringLiteral( "已添加汇多边形 %1" ).arg( k.name ) );
  return paleo::Result<QString>::ok( k.id );
}

paleo::VoidResult SourceSinkWorkflow::removeFeature( const QString &featureId )
{
  const paleo::VoidResult wr = ensureWritable();
  if ( !wr )
    return wr;
  if ( !m_hasDocument )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_document" ),
                                     QStringLiteral( "没有已打开的源汇系统" ) );

  for ( int i = 0; i < m_doc.sources.size(); ++i )
  {
    if ( m_doc.sources[i].id == featureId )
    {
      const SourceFeature backup = m_doc.sources[i];
      m_doc.sources.removeAt( i );
      const paleo::VoidResult pr = persistWorkingCopy();
      if ( !pr )
      {
        m_doc.sources.insert( i, backup );
        return pr;
      }
      setDirty( true );
      emit documentChanged();
      return paleo::VoidResult::ok( {} );
    }
  }
  for ( int i = 0; i < m_doc.sinks.size(); ++i )
  {
    if ( m_doc.sinks[i].id == featureId )
    {
      const SinkFeature backup = m_doc.sinks[i];
      m_doc.sinks.removeAt( i );
      const paleo::VoidResult pr = persistWorkingCopy();
      if ( !pr )
      {
        m_doc.sinks.insert( i, backup );
        return pr;
      }
      setDirty( true );
      emit documentChanged();
      return paleo::VoidResult::ok( {} );
    }
  }
  return paleo::VoidResult::error( QStringLiteral( "sourcesink.feature_not_found" ),
                                   QStringLiteral( "未找到要素：%1" ).arg( featureId ) );
}

paleo::Result<CommitResult> SourceSinkWorkflow::commitVersion()
{
  const paleo::VoidResult wr = ensureWritable();
  if ( !wr )
    return paleo::Result<CommitResult>::error( wr.code(), wr.message() );
  if ( !m_hasDocument )
    return paleo::Result<CommitResult>::error( QStringLiteral( "sourcesink.no_document" ),
                                               QStringLiteral( "没有可提交的源汇系统" ) );

  SourceSinkStore store( m_catalog, m_projectDir );
  const auto res = store.saveVersion( m_activeAssetId, m_doc, QStringLiteral( "DERIVED" ) );
  if ( !res )
    return paleo::Result<CommitResult>::error( res.code(), res.message() );

  m_activeAssetId = res.value().assetId;
  setDirty( false );
  emit versionCommitted( res.value().assetId, res.value().versionId );
  emit statusMessage( QStringLiteral( "已提交源汇系统版本：%1" ).arg( m_doc.title ) );
  return paleo::Result<CommitResult>::ok( CommitResult{ res.value().assetId, res.value().versionId } );
}

paleo::Result<CommitResult> SourceSinkWorkflow::publishVersion( bool registerMapExport )
{
  const paleo::VoidResult wr = ensureWritable();
  if ( !wr )
    return paleo::Result<CommitResult>::error( wr.code(), wr.message() );
  if ( !m_hasDocument )
    return paleo::Result<CommitResult>::error( QStringLiteral( "sourcesink.no_document" ),
                                               QStringLiteral( "没有可发布的源汇系统" ) );

  QVariantList mapExports;
  if ( registerMapExport )
  {
    QVariantMap entry;
    entry.insert( QStringLiteral( "kind" ), QStringLiteral( "source_sink_system" ) );
    entry.insert( QStringLiteral( "title" ), m_doc.title );
    entry.insert( QStringLiteral( "unitPath" ), m_doc.binding.unitPath );
    entry.insert( QStringLiteral( "format" ), QStringLiteral( "gpkg" ) );
    mapExports.append( entry );
  }

  SourceSinkStore store( m_catalog, m_projectDir );
  const auto res = store.saveVersion( m_activeAssetId, m_doc, QStringLiteral( "OUTPUT" ), mapExports );
  if ( !res )
    return paleo::Result<CommitResult>::error( res.code(), res.message() );

  m_activeAssetId = res.value().assetId;
  setDirty( false );
  emit versionCommitted( res.value().assetId, res.value().versionId );
  emit statusMessage( QStringLiteral( "已发布源汇系统成果：%1" ).arg( m_doc.title ) );
  return paleo::Result<CommitResult>::ok( CommitResult{ res.value().assetId, res.value().versionId } );
}

paleo::Result<QStringList> SourceSinkWorkflow::exportVector( const QString &destPath,
                                                             const QString &format ) const
{
  if ( !m_hasDocument )
    return paleo::Result<QStringList>::error( QStringLiteral( "sourcesink.no_document" ),
                                              QStringLiteral( "没有可导出的源汇系统" ) );
  return SourceSinkStore::exportVector( m_doc, destPath, format );
}

} // namespace SourceSink
