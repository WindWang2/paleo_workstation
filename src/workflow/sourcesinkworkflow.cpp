// 层：功能
#include "sourcesinkworkflow.h"

#include "../catalog/datacatalog.h"
#include "../catalog/frameworkstore.h"
#include "../catalog/sourcesinkstore.h"
#include "../qgis/sourcesinkfaciesimport.h"
#include "../qgis/sourcesinklayerops.h"
#include "../qgis/sourcesinknativesession.h"
#include "../services/jsonsidecar.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QSet>
#include <QVariantMap>
#include <cmath>

namespace SourceSink
{

SourceSinkWorkflow::SourceSinkWorkflow( QObject *parent )
  : QObject( parent )
  , m_nativeSession( new SourceSinkNativeSession( this ) )
{
  connect( m_nativeSession, &SourceSinkNativeSession::liveFeaturesChanged,
           this, &SourceSinkWorkflow::syncDocumentFromLiveSession );
}

void SourceSinkWorkflow::setEditingService( QgisEditingService *editingSvc )
{
  m_editingSvc = editingSvc;
  if ( m_nativeSession )
    m_nativeSession->setEditingService( editingSvc );
}

void SourceSinkWorkflow::bindProject( DataCatalog *catalog, const QString &projectDir )
{
  if ( m_catalogConn )
  {
    disconnect( m_catalogConn );
    m_catalogConn = {};
  }
  if ( m_nativeSession )
    m_nativeSession->detach( false );
  m_catalog = catalog;
  m_projectDir = projectDir;
  if ( m_catalog )
  {
    m_catalogConn = connect( m_catalog, &DataCatalog::changed, this, [this]() {
      (void)refreshSinkOriginStaleStates();
    } );
  }
  m_hasDocument = false;
  m_activeAssetId.clear();
  m_workingCopyPath.clear();
  m_doc = SystemDocument();
  setDirty( false );
  emit documentChanged();
}

paleo::VoidResult SourceSinkWorkflow::setReadOnly( bool readOnly )
{
  const bool wasReadOnly = isReadOnly();
  m_readOnly = readOnly;
  if ( m_nativeSession )
  {
    const paleo::VoidResult r = m_nativeSession->setReadOnly( isReadOnly() );
    if ( !r )
    {
      // 刷盘失败时图层无法真正锁定为只读：回退工作流只读意图，保持三者一致。
      m_readOnly = !readOnly;
      emit statusMessage( r.message() );
      return r;
    }
  }
  if ( wasReadOnly && !isReadOnly() && m_hasDocument && !m_workingCopyPath.isEmpty() )
  {
    if ( SourceSinkStore::needsWorkingCopyUpgrade( m_workingCopyPath ) )
    {
      if ( m_nativeSession && m_nativeSession->isAttached() )
        m_nativeSession->detach( false );
      if ( upgradeWorkingCopyIfNeeded() && m_autoSyncLayers )
        (void)syncWorkingCopyToLayers();
    }
  }
  return paleo::VoidResult::ok( {} );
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
  // Windows 下 writeGpkg 原子替换目标文件前必须先卸下占用该 GPKG 的已同步图层，否则文件句柄未释放导致删除/改名失败。
  if ( m_autoSyncLayers )
    (void)removeFromProject( m_doc.binding.unitId, m_canvasCtl );
  const paleo::VoidResult w = SourceSinkStore::writeGpkg( m_workingCopyPath, m_doc );
  // 写后按既有 autoSyncLayers 语义重载图层（写失败则把磁盘原工作副本挂回，避免画布残留空窗）。
  if ( m_autoSyncLayers && ( w || QFileInfo::exists( m_workingCopyPath ) ) )
    (void)syncWorkingCopyToLayers();
  if ( !w )
    return w;
  return paleo::VoidResult::ok( {} );
}

namespace
{
bool samePoint( const QPointF &a, const QPointF &b )
{
  return std::abs( a.x() - b.x() ) <= 1e-6 && std::abs( a.y() - b.y() ) <= 1e-6;
}

bool sameRing( const QPolygonF &a, const QPolygonF &b )
{
  if ( a.size() != b.size() )
    return false;
  for ( int i = 0; i < a.size(); ++i )
    if ( !samePoint( a[i], b[i] ) )
      return false;
  return true;
}

bool sameDocumentContent( const SystemDocument &a, const SystemDocument &b )
{
  if ( a.title != b.title || a.sources.size() != b.sources.size() || a.sinks.size() != b.sinks.size() )
    return false;
  for ( int i = 0; i < a.sources.size(); ++i )
  {
    const auto &sa = a.sources[i];
    const auto &sb = b.sources[i];
    if ( sa.id != sb.id || sa.name != sb.name || !samePoint( sa.point, sb.point ) ||
         std::abs( sa.azimuthDeg - sb.azimuthDeg ) > 1e-6 || sa.linkId != sb.linkId ||
         sa.note != sb.note || sa.colorHex != sb.colorHex ||
         sa.origin.kind != sb.origin.kind || sa.origin.sectionId != sb.origin.sectionId ||
         sa.origin.markerId != sb.origin.markerId || sa.origin.originStale != sb.origin.originStale )
      return false;
  }
  for ( int i = 0; i < a.sinks.size(); ++i )
  {
    const auto &ka = a.sinks[i];
    const auto &kb = b.sinks[i];
    const auto pa = effectiveSinkParts( ka );
    const auto pb = effectiveSinkParts( kb );
    if ( ka.id != kb.id || ka.name != kb.name || pa.size() != pb.size() ||
         ka.linkId != kb.linkId || ka.note != kb.note ||
         ka.fillColorHex != kb.fillColorHex || ka.strokeColorHex != kb.strokeColorHex ||
         ka.origin.kind != kb.origin.kind || ka.origin.mapAssetId != kb.origin.mapAssetId ||
         ka.origin.mapVersionId != kb.origin.mapVersionId ||
         ka.origin.featureUid != kb.origin.featureUid )
      return false;
    for ( int p = 0; p < pa.size(); ++p )
    {
      if ( !sameRing( pa[p].exterior, pb[p].exterior ) || pa[p].holes.size() != pb[p].holes.size() )
        return false;
      for ( int h = 0; h < pa[p].holes.size(); ++h )
        if ( !sameRing( pa[p].holes[h], pb[p].holes[h] ) )
          return false;
    }
  }
  return true;
}
} // namespace

paleo::VoidResult SourceSinkWorkflow::upgradeWorkingCopyIfNeeded()
{
  if ( isReadOnly() || !m_hasDocument || m_workingCopyPath.isEmpty() )
    return paleo::VoidResult::ok( {} );
  if ( !SourceSinkStore::needsWorkingCopyUpgrade( m_workingCopyPath ) )
    return paleo::VoidResult::ok( {} );
  m_doc.schemaVersion = kSchemaVersion;
  if ( m_autoSyncLayers )
    (void)removeFromProject( m_doc.binding.unitId, m_canvasCtl );
  return SourceSinkStore::writeGpkg( m_workingCopyPath, m_doc );
}

void SourceSinkWorkflow::syncDocumentFromLiveSession()
{
  if ( isReadOnly() || !m_hasDocument || !m_nativeSession || !m_nativeSession->isAttached() )
    return;
  QVector<SourceFeature> liveSrc;
  QVector<SinkFeature> liveSnk;
  if ( !m_nativeSession->readLiveFeatures( &liveSrc, &liveSnk ) )
    return;
  m_doc.sources = std::move( liveSrc );
  m_doc.sinks = std::move( liveSnk );
  (void)refreshSinkOriginStaleStates();
  setDirty( true );
  emit documentChanged();
}

paleo::VoidResult SourceSinkWorkflow::flushWorkingCopy()
{
  if ( !m_hasDocument || m_workingCopyPath.isEmpty() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_working_copy" ),
                                     QStringLiteral( "没有已打开的源汇系统工作副本" ) );
  if ( m_nativeSession && m_nativeSession->isAttached() )
  {
    syncDocumentFromLiveSession();
    return m_nativeSession->flushToGpkg( false );
  }
  return persistWorkingCopy();
}

paleo::VoidResult SourceSinkWorkflow::syncWorkingCopyToLayers()
{
  if ( !m_hasDocument || m_workingCopyPath.isEmpty() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_working_copy" ),
                                     QStringLiteral( "没有已打开的源汇系统工作副本" ) );
  if ( m_nativeSession && m_nativeSession->isAttached() &&
       m_nativeSession->unitId() == m_doc.binding.unitId )
  {
    return m_nativeSession->setReadOnly( isReadOnly() );
  }
  const auto r = loadIntoProject( m_workingCopyPath, m_doc.title, m_doc.binding.unitId,
                                  m_canvasCtl, m_layerSvc, false );
  if ( !r )
    return paleo::VoidResult::error( r.code(), r.message() );
  if ( m_nativeSession )
    m_nativeSession->attach( m_doc.binding.unitId, r.value().sourcesLayerId,
                             r.value().sinksLayerId, m_canvasCtl, isReadOnly() );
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
  const QString workingPath = store.workingCopyPath( unitId );
  SystemDocument doc;
  bool recoveredDraft = false;
  if ( QFileInfo::exists( workingPath ) )
  {
    const auto draftRes = SourceSinkStore::readGpkg( workingPath );
    if ( draftRes && ( draftRes.value().binding.unitId.isEmpty() ||
                       draftRes.value().binding.unitId == unitId ) )
    {
      doc = draftRes.value();
      recoveredDraft = true;
    }
  }
  doc.schemaVersion = kSchemaVersion;
  if ( doc.title.trimmed().isEmpty() )
    doc.title = QStringLiteral( "%1 源汇系统" ).arg( binding.unitPath );
  if ( doc.crsWkt.trimmed().isEmpty() )
    doc.crsWkt = DataCatalog::localGridCrsWkt();
  doc.binding = binding;

  // 立即登记 catalog 资产（对齐 MappingWorkbench::createBlankMap），使其立刻出现在数据列表「源汇系统」。
  const auto saveRes = store.saveVersion( QString(), doc, QStringLiteral( "DERIVED" ) );
  if ( !saveRes )
    return paleo::VoidResult::error( saveRes.code(), saveRes.message() );

  if ( m_nativeSession && m_nativeSession->isAttached() &&
       m_nativeSession->unitId() != unitId )
  {
    const paleo::VoidResult dr = m_nativeSession->detach( m_dirty );
    if ( !dr )
      return dr;
  }
  m_doc = doc;
  m_activeAssetId = saveRes.value().assetId;
  m_workingCopyPath = workingPath;
  m_hasDocument = true;

  if ( m_nativeSession && m_nativeSession->isAttached() )
    m_nativeSession->detach( false );
  const paleo::VoidResult pr = persistWorkingCopy();
  if ( !pr )
  {
    m_hasDocument = false;
    return pr;
  }
  setDirty( false );
  emit documentChanged();
  emit versionCommitted( saveRes.value().assetId, saveRes.value().versionId );
  emit statusMessage( recoveredDraft
                          ? QStringLiteral( "已恢复草稿并登记源汇系统：%1" ).arg( m_doc.title )
                          : QStringLiteral( "已新建并登记源汇系统：%1" ).arg( m_doc.title ) );
  return paleo::VoidResult::ok( {} );
}

paleo::VoidResult SourceSinkWorkflow::openAsset( const QString &assetId )
{
  if ( !m_catalog || m_projectDir.isEmpty() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_project" ),
                                     QStringLiteral( "请先打开工程" ) );
  if ( m_hasDocument && m_activeAssetId == assetId && !m_workingCopyPath.isEmpty() )
  {
    if ( m_autoSyncLayers )
      (void)syncWorkingCopyToLayers();
    return paleo::VoidResult::ok( {} );
  }

  SourceSinkStore store( m_catalog, m_projectDir );
  const auto loadRes = store.load( assetId );
  if ( !loadRes )
    return paleo::VoidResult::error( loadRes.code(), loadRes.message() );

  const SystemDocument committedDoc = loadRes.value();
  // 切换至另一单元前先刷盘并分离旧单元活编辑会话，避免草稿恢复分支提前返回时静默丢失旧单元未保存编辑。
  if ( m_nativeSession && m_nativeSession->isAttached() &&
       m_nativeSession->unitId() != committedDoc.binding.unitId )
  {
    const paleo::VoidResult dr = m_nativeSession->detach( m_dirty );
    if ( !dr )
      return dr;
  }

  const QString draftKey = committedDoc.binding.unitId.isEmpty() ? assetId : committedDoc.binding.unitId;
  const QString workingPath = store.workingCopyPath( draftKey );

  // 若存在未提交的工作副本且内容与已提交版本不同，优先保留工作副本，避免覆盖用户未保存编辑。
  if ( QFileInfo::exists( workingPath ) )
  {
    const auto draftRes = SourceSinkStore::readGpkg( workingPath );
    if ( draftRes && !sameDocumentContent( draftRes.value(), committedDoc ) )
    {
      SystemDocument draftDoc = draftRes.value();
      draftDoc.binding = committedDoc.binding;
      m_doc = draftDoc;
      m_activeAssetId = assetId;
      m_workingCopyPath = workingPath;
      m_hasDocument = true;
      (void)upgradeWorkingCopyIfNeeded();
      if ( m_autoSyncLayers )
        (void)syncWorkingCopyToLayers();
      (void)refreshSinkOriginStaleStates();
      setDirty( true );
      emit documentChanged();
      emit statusMessage( QStringLiteral( "已恢复未提交的源汇系统工作副本：%1" ).arg( m_doc.title ) );
      return paleo::VoidResult::ok( {} );
    }
  }
  m_doc = committedDoc;
  m_activeAssetId = assetId;
  m_hasDocument = true;

  if ( isReadOnly() )
  {
    const CatalogVersion ver = m_catalog->currentVersion( assetId );
    m_workingCopyPath = DataCatalog::resolvedVersionPath( m_projectDir, ver );
    if ( m_autoSyncLayers && !m_workingCopyPath.isEmpty() )
      (void)syncWorkingCopyToLayers();
  }
  else
  {
    m_workingCopyPath = workingPath;
    if ( !QFileInfo::exists( workingPath ) )
    {
      const paleo::VoidResult pr = persistWorkingCopy();
      if ( !pr )
      {
        m_hasDocument = false;
        return pr;
      }
    }
    else
    {
      const paleo::VoidResult up = upgradeWorkingCopyIfNeeded();
      if ( !up )
      {
        m_hasDocument = false;
        return up;
      }
      if ( m_autoSyncLayers )
        (void)syncWorkingCopyToLayers();
    }
  }
  (void)refreshSinkOriginStaleStates();
  setDirty( false );
  emit documentChanged();
  emit statusMessage( QStringLiteral( "已打开源汇系统：%1" ).arg( m_doc.title ) );
  return paleo::VoidResult::ok( {} );
}

paleo::Result<QString> SourceSinkWorkflow::addSource( const QPointF &localPoint, double azimuthDeg,
                                                      const QString &name, const QString &linkId,
                                                      const QString &note,
                                                      const SourceOriginProvenance &origin )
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
  s.origin = origin;

  const paleo::VoidResult vr = validateSource( s );
  if ( !vr )
    return paleo::Result<QString>::error( vr.code(), vr.message() );

  m_doc.sources.append( s );
  const bool needSchemaUpgrade =
      origin.hasOrigin() && m_nativeSession && m_nativeSession->isAttached() &&
      !m_nativeSession->hasProvenanceFields();
  if ( needSchemaUpgrade )
    m_nativeSession->detach( false );
  const paleo::VoidResult pr = ( m_autoSyncLayers && m_nativeSession && m_nativeSession->isAttached() )
      ? m_nativeSession->addSourceFeature( s )
      : persistWorkingCopy();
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

namespace
{
paleo::Result<QPointF> markerSeedToLocalPoint( const SeismicMarkerSeed &seed )
{
  if ( !isValidPoint( seed.mapPoint ) )
    return paleo::Result<QPointF>::error( QStringLiteral( "sourcesink.invalid_marker_point" ),
                                          QStringLiteral( "地震标注点缺少有效的平面坐标" ) );
  const QString crs = seed.crsWkt.trimmed();
  const QString localCrs = DataCatalog::localGridCrsWkt().trimmed();
  if ( crs.isEmpty() || crs == localCrs )
    return paleo::Result<QPointF>::ok( seed.mapPoint );
  return transformPointToLocalGrid( seed.mapPoint, crs );
}
} // namespace

paleo::Result<QString> SourceSinkWorkflow::addSourceFromSeismicMarker( const SeismicMarkerSeed &seed,
                                                                       double azimuthDeg )
{
  if ( seed.sectionId.trimmed().isEmpty() || seed.markerId.trimmed().isEmpty() )
    return paleo::Result<QString>::error( QStringLiteral( "sourcesink.invalid_marker_origin" ),
                                          QStringLiteral( "地震标注点缺少剖面或标注标识" ) );
  const auto ptRes = markerSeedToLocalPoint( seed );
  if ( !ptRes )
    return paleo::Result<QString>::error( ptRes.code(), ptRes.message() );
  SourceOriginProvenance origin;
  origin.kind = OriginKind::SeismicMarker;
  origin.sectionId = seed.sectionId.trimmed();
  origin.sectionTitle = seed.sectionTitle.trimmed();
  origin.markerId = seed.markerId.trimmed();
  origin.markerLabel = seed.markerLabel.trimmed();
  origin.twtMs = seed.twtMs;
  origin.depthM = seed.depthM;
  origin.horizonName = seed.horizonName.trimmed().isEmpty() ? seed.unitPath.trimmed()
                                                            : seed.horizonName.trimmed();
  return addSource( ptRes.value(), azimuthDeg, seed.markerLabel, QString(), QString(), origin );
}

paleo::Result<QStringList> SourceSinkWorkflow::addSourcesFromSeismicMarkers(
    const QVector<SeismicMarkerSeed> &seeds,
    double defaultAzimuthDeg,
    bool skipAlreadyLinked )
{
  const paleo::VoidResult wr = ensureWritable();
  if ( !wr )
    return paleo::Result<QStringList>::error( wr.code(), wr.message() );
  if ( !m_hasDocument )
    return paleo::Result<QStringList>::error( QStringLiteral( "sourcesink.no_document" ),
                                              QStringLiteral( "请先新建或打开一个源汇系统" ) );
  QStringList created;
  int skipped = 0;
  for ( const SeismicMarkerSeed &seed : seeds )
  {
    if ( skipAlreadyLinked )
    {
      bool exists = false;
      for ( const SourceFeature &s : m_doc.sources )
      {
        if ( s.origin.isSeismicMarker() &&
             s.origin.sectionId == seed.sectionId.trimmed() &&
             s.origin.markerId == seed.markerId.trimmed() )
        {
          exists = true;
          break;
        }
      }
      if ( exists )
      {
        ++skipped;
        continue;
      }
    }
    const auto r = addSourceFromSeismicMarker( seed, defaultAzimuthDeg );
    if ( !r )
      return paleo::Result<QStringList>::error( r.code(), r.message() );
    created.append( r.value() );
  }
  emit statusMessage( QStringLiteral( "已从地震标注点引入 %1 个源点%2" )
                          .arg( created.size() )
                          .arg( skipped > 0 ? QStringLiteral( "（跳过已关联 %1 个）" ).arg( skipped ) : QString() ) );
  return paleo::Result<QStringList>::ok( std::move( created ) );
}

int SourceSinkWorkflow::refreshOriginStaleStates( const OriginMarkerLookup &lookup )
{
  if ( !m_hasDocument || !lookup )
    return 0;
  bool anyChanged = false;
  int staleCount = 0;
  for ( SourceFeature &s : m_doc.sources )
  {
    if ( !s.origin.isSeismicMarker() )
      continue;
    const auto opt = lookup( s.origin.sectionId, s.origin.markerId );
    bool changed = false;
    if ( !opt )
    {
      changed = refreshSourceOrigin( &s, nullptr, QString(), QString(), false );
    }
    else
    {
      const auto ptRes = markerSeedToLocalPoint( *opt );
      const QPointF *ptPtr = ptRes.hasValue() ? &ptRes.value() : nullptr;
      const QPointF localPt = ptPtr ? *ptPtr : QPointF();
      changed = refreshSourceOrigin( &s, ptPtr ? &localPt : nullptr,
                                     opt->sectionTitle, opt->markerLabel, true );
    }
    if ( changed )
    {
      anyChanged = true;
      if ( !isReadOnly() && m_autoSyncLayers && m_nativeSession &&
           m_nativeSession->isAttached() && m_nativeSession->hasProvenanceFields() )
        (void)m_nativeSession->updateSourceProvenance( s.id, s.origin );
    }
    if ( s.origin.originStale )
      ++staleCount;
  }
  if ( anyChanged )
    emit documentChanged();
  return staleCount;
}

paleo::VoidResult SourceSinkWorkflow::realignSourceToOrigin( const QString &sourceId,
                                                             const OriginMarkerLookup &lookup )
{
  const paleo::VoidResult wr = ensureWritable();
  if ( !wr )
    return wr;
  if ( !m_hasDocument )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_document" ),
                                     QStringLiteral( "没有已打开的源汇系统" ) );
  if ( !lookup )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_marker_lookup" ),
                                     QStringLiteral( "未接线地震标注查询器" ) );
  for ( SourceFeature &s : m_doc.sources )
  {
    if ( s.id != sourceId )
      continue;
    if ( !s.origin.isSeismicMarker() )
      return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_seismic_origin" ),
                                       QStringLiteral( "该源点未关联地震标注点" ) );
    const auto opt = lookup( s.origin.sectionId, s.origin.markerId );
    if ( !opt )
      return paleo::VoidResult::error( QStringLiteral( "sourcesink.origin_marker_missing" ),
                                       QStringLiteral( "上游地震标注点已不存在，无法对齐" ) );
    const auto ptRes = markerSeedToLocalPoint( *opt );
    if ( !ptRes )
      return paleo::VoidResult::error( ptRes.code(), ptRes.message() );
    const SourceFeature backup = s;
    SourceSink::realignSourceToOrigin( &s, ptRes.value(), opt->sectionTitle, opt->markerLabel );
    const paleo::VoidResult pr = ( m_autoSyncLayers && m_nativeSession &&
                                   m_nativeSession->isAttached() &&
                                   m_nativeSession->hasProvenanceFields() )
        ? m_nativeSession->updateSourceGeometryAndProvenance( s )
        : persistWorkingCopy();
    if ( !pr )
    {
      s = backup;
      return pr;
    }
    setDirty( true );
    emit documentChanged();
    emit statusMessage( QStringLiteral( "已将源点 %1 对齐到上游地震标注「%2」" )
                            .arg( s.name, s.origin.markerLabel ) );
    return paleo::VoidResult::ok( {} );
  }
  return paleo::VoidResult::error( QStringLiteral( "sourcesink.feature_not_found" ),
                                   QStringLiteral( "未找到源点：%1" ).arg( sourceId ) );
}

paleo::VoidResult SourceSinkWorkflow::requestJumpToSourceOrigin( const QString &sourceId )
{
  if ( !m_hasDocument )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_document" ),
                                     QStringLiteral( "没有已打开的源汇系统" ) );
  for ( const SourceFeature &s : m_doc.sources )
  {
    if ( s.id != sourceId )
      continue;
    if ( !s.origin.isSeismicMarker() )
      return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_seismic_origin" ),
                                       QStringLiteral( "该源点未关联地震标注点" ) );
    emit originJumpRequested( s.origin.sectionId, s.origin.markerId, s.point, s.origin.twtMs );
    return paleo::VoidResult::ok( {} );
  }
  return paleo::VoidResult::error( QStringLiteral( "sourcesink.feature_not_found" ),
                                   QStringLiteral( "未找到源点：%1" ).arg( sourceId ) );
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
      const paleo::VoidResult pr = ( m_autoSyncLayers && m_nativeSession && m_nativeSession->isAttached() )
          ? m_nativeSession->updateSourceAzimuth( sourceId, norm )
          : persistWorkingCopy();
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
      const paleo::VoidResult pr = ( m_autoSyncLayers && m_nativeSession && m_nativeSession->isAttached() )
          ? m_nativeSession->updateSourceAttributes( s )
          : persistWorkingCopy();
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
  return addSinkParts( { SinkPolygonPart{ closedRing( localPolygon ), {} } },
                       name, {}, linkId, note );
}

paleo::Result<QString> SourceSinkWorkflow::addSinkParts( const QVector<SinkPolygonPart> &localParts,
                                                         const QString &name,
                                                         const SinkOriginProvenance &origin,
                                                         const QString &linkId,
                                                         const QString &note )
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
  setSinkParts( &k, localParts );
  k.origin = origin;
  k.linkId = linkId.trimmed();
  k.note = note.trimmed();

  const paleo::VoidResult vr = validateSink( k );
  if ( !vr )
    return paleo::Result<QString>::error( vr.code(), vr.message() );

  m_doc.sinks.append( k );
  const bool needSchemaUpgrade =
      origin.isPaleogeographicMap() && m_nativeSession && m_nativeSession->isAttached() &&
      !m_nativeSession->hasSinkProvenanceFields();
  if ( needSchemaUpgrade )
    m_nativeSession->detach( false );
  const paleo::VoidResult pr = ( m_autoSyncLayers && m_nativeSession && m_nativeSession->isAttached() )
      ? m_nativeSession->addSinkFeature( k )
      : persistWorkingCopy();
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

paleo::Result<QStringList> SourceSinkWorkflow::importSinksFromSelectedFacies()
{
  const paleo::VoidResult wr = ensureWritable();
  if ( !wr )
    return paleo::Result<QStringList>::error( wr.code(), wr.message() );
  if ( !m_hasDocument )
    return paleo::Result<QStringList>::error( QStringLiteral( "sourcesink.no_document" ),
                                              QStringLiteral( "请先新建或打开一个源汇系统" ) );
  const QString dstCrs = m_doc.crsWkt.trimmed().isEmpty()
                             ? DataCatalog::localGridCrsWkt()
                             : m_doc.crsWkt;
  const auto seedsRes = extractSinksFromSelectedFacies( m_canvasCtl, m_catalog, m_projectDir, dstCrs );
  if ( !seedsRes )
    return paleo::Result<QStringList>::error( seedsRes.code(), seedsRes.message() );
  QStringList ids;
  for ( const SelectedFaciesSinkSeed &seed : seedsRes.value() )
  {
    const auto addRes = addSinkParts( seed.parts, seed.name, seed.origin );
    if ( !addRes )
      return paleo::Result<QStringList>::error( addRes.code(), addRes.message() );
    ids.append( addRes.value() );
  }
  emit statusMessage( QStringLiteral( "已从古地理图生成 %1 个汇" ).arg( ids.size() ) );
  return paleo::Result<QStringList>::ok( std::move( ids ) );
}

int SourceSinkWorkflow::refreshSinkOriginStaleStates()
{
  if ( !m_hasDocument || !m_catalog || !m_catalog->isOpen() )
    return 0;
  QSet<QString> removedIds;
  bool readable = false;
  const auto recycled = paleo::readJsonFile(
      paleo::dataopsSidecarPath( m_catalog, QStringLiteral( "recycle_bin.json" ) ),
      "sourcesink recycle", &readable ).object();
  if ( readable )
  {
    for ( const auto &v : recycled.value( QStringLiteral( "removed" ) ).toArray() )
      removedIds.insert( v.toObject().value( QStringLiteral( "assetId" ) ).toString() );
  }
  bool anyChanged = false;
  int staleCount = 0;
  for ( SinkFeature &k : m_doc.sinks )
  {
    if ( !k.origin.isPaleogeographicMap() )
      continue;
    const CatalogAsset asset = m_catalog->assetById( k.origin.mapAssetId );
    const CatalogVersion cur = asset.id.isEmpty() ? CatalogVersion() : m_catalog->currentVersion( asset.id );
    const bool exists = !asset.id.isEmpty() && !removedIds.contains( asset.id ) && !cur.id.isEmpty();
    const QString curTitle = cur.extra.value( QStringLiteral( "title" ), asset.displayName ).toString();
    if ( refreshSinkOrigin( &k, cur.id, curTitle, exists ) )
    {
      anyChanged = true;
      if ( !isReadOnly() && m_autoSyncLayers && m_nativeSession &&
           m_nativeSession->isAttached() && m_nativeSession->hasSinkProvenanceFields() )
        (void)m_nativeSession->updateSinkProvenance( k.id, k.origin );
    }
    if ( k.origin.originStale )
      ++staleCount;
  }
  if ( anyChanged )
    emit documentChanged();
  return staleCount;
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
      const paleo::VoidResult pr = ( m_autoSyncLayers && m_nativeSession && m_nativeSession->isAttached() )
          ? m_nativeSession->removeFeature( featureId )
          : persistWorkingCopy();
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
      const paleo::VoidResult pr = ( m_autoSyncLayers && m_nativeSession && m_nativeSession->isAttached() )
          ? m_nativeSession->removeFeature( featureId )
          : persistWorkingCopy();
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

  if ( m_nativeSession && m_nativeSession->isAttached() )
  {
    const paleo::VoidResult fl = flushWorkingCopy();
    if ( !fl )
      return paleo::Result<CommitResult>::error( fl.code(), fl.message() );
  }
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
    QVariantMap context;
    if ( !m_doc.binding.topHorizon.isEmpty() )
      context.insert( QStringLiteral( "horizon" ), m_doc.binding.topHorizon );
    if ( !m_doc.binding.unitPath.isEmpty() )
      context.insert( QStringLiteral( "unitPath" ), m_doc.binding.unitPath );
    QVariantMap entry;
    entry.insert( QStringLiteral( "kind" ), QStringLiteral( "source_sink_system" ) );
    entry.insert( QStringLiteral( "title" ), m_doc.title );
    entry.insert( QStringLiteral( "unitPath" ), m_doc.binding.unitPath );
    entry.insert( QStringLiteral( "format" ), QStringLiteral( "gpkg" ) );
    entry.insert( QStringLiteral( "context" ), context );
    mapExports.append( entry );
  }

  if ( m_nativeSession && m_nativeSession->isAttached() )
  {
    const paleo::VoidResult fl = flushWorkingCopy();
    if ( !fl )
      return paleo::Result<CommitResult>::error( fl.code(), fl.message() );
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
