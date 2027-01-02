// 层：功能
#include "sourcesinkworkflow.h"

#include "../catalog/datacatalog.h"
#include "../catalog/sourcesinkstore.h"
#include "../qgis/sourcesinkbridge.h"

#include <QFileInfo>

namespace SourceSink
{

paleo::VoidResult SourceSinkWorkflow::createOrOpenForStratigraphicUnit(
    const paleo::strat::UnitSelection &unit )
{
  if ( !m_catalog || m_projectDir.isEmpty() )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_project" ),
                                     QStringLiteral( "请先打开工程" ) );
  const auto bindRes = bindToStratigraphicUnit( unit );
  if ( !bindRes )
    return paleo::VoidResult::error( bindRes.code(), bindRes.message() );

  const FrameworkBinding &binding = bindRes.value();
  const QString unitKey = binding.unitId;
  SourceSinkStore store( m_catalog, m_projectDir );
  const QString existingId = store.assetIdForUnit( unitKey );
  if ( !existingId.isEmpty() )
    return openAsset( existingId );

  const paleo::VoidResult wr = ensureWritable();
  if ( !wr )
    return wr;

  const QString workingPath = store.workingCopyPath( unitKey );
  SystemDocument doc;
  bool recoveredDraft = false;
  if ( QFileInfo::exists( workingPath ) )
  {
    const auto draftRes = SourceSinkStore::readGpkg( workingPath );
    if ( draftRes && ( draftRes.value().binding.unitId.isEmpty() ||
                       draftRes.value().binding.unitId == unitKey ) )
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

  const auto saveRes = store.saveVersion( QString(), doc, QStringLiteral( "DERIVED" ) );
  if ( !saveRes )
    return paleo::VoidResult::error( saveRes.code(), saveRes.message() );

  if ( m_nativeSession && m_nativeSession->isAttached() &&
       m_nativeSession->unitId() != unitKey )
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
                          : QStringLiteral( "已新建并绑定地层源汇系统：%1" ).arg( m_doc.title ) );
  return paleo::VoidResult::ok( {} );
}

void SourceSinkWorkflow::closeActiveDocumentIfClean()
{
  if ( !m_hasDocument || m_dirty )
    return;
  discardAndCloseActiveDocument();
}

void SourceSinkWorkflow::discardAndCloseActiveDocument()
{
  if ( !m_hasDocument )
    return;
  if ( m_nativeSession && m_nativeSession->isAttached() )
    (void)m_nativeSession->detach( false );
  m_hasDocument = false;
  m_activeAssetId.clear();
  m_workingCopyPath.clear();
  m_doc = SystemDocument();
  setDirty( false );
  emit documentChanged();
}

paleo::VoidResult SourceSinkWorkflow::updateSourcePosition( const QString &sourceId,
                                                            const QPointF &localPoint )
{
  const paleo::VoidResult wr = ensureWritable();
  if ( !wr )
    return wr;
  if ( !m_hasDocument )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.no_document" ),
                                     QStringLiteral( "没有已打开的源汇系统" ) );
  if ( !std::isfinite( localPoint.x() ) || !std::isfinite( localPoint.y() ) )
    return paleo::VoidResult::error( QStringLiteral( "sourcesink.invalid_point" ),
                                     QStringLiteral( "源点坐标无效" ) );
  for ( auto &s : m_doc.sources )
  {
    if ( s.id == sourceId )
    {
      const SourceFeature backup = s;
      s.point = localPoint;
      if ( m_nativeSession && m_nativeSession->isAttached() )
      {
        const paleo::VoidResult r = m_nativeSession->updateSourceGeometryAndProvenance( s );
        if ( !r )
        {
          s = backup;
          return r;
        }
      }
      else
      {
        const paleo::VoidResult pr = persistWorkingCopy();
        if ( !pr )
        {
          s = backup;
          return pr;
        }
      }
      setDirty( true );
      emit documentChanged();
      return paleo::VoidResult::ok( {} );
    }
  }
  return paleo::VoidResult::error( QStringLiteral( "sourcesink.source_not_found" ),
                                   QStringLiteral( "未找到指定源点" ) );
}

paleo::VoidResult SourceSinkWorkflow::checkFaciesSinkUnitCompatibility(
    const SystemDocument &doc, const SelectedFaciesSinkSeed &seed )
{
  const bool hasSourceUnit = seed.sourceUnit.isValid();
  const QString srcHorizon = seed.sourceHorizon.trimmed();
  if ( !hasSourceUnit && srcHorizon.isEmpty() )
    return paleo::VoidResult::ok( {} );

  const QString docLabel = doc.binding.unitPath.isEmpty() ? doc.binding.unitId : doc.binding.unitPath;
  const QString srcLabel = hasSourceUnit ? stratigraphicDisplayPath( seed.sourceUnit ) : srcHorizon;

  if ( doc.binding.isStratigraphicUnit() )
  {
    if ( hasSourceUnit )
    {
      const bool same = seed.sourceUnit.schemeId == doc.binding.schemeId &&
                        seed.sourceUnit.intervalId == doc.binding.intervalId &&
                        seed.sourceUnit.secondaryTop == doc.binding.secondaryTop &&
                        seed.sourceUnit.secondaryBottom == doc.binding.secondaryBottom;
      if ( !same )
      {
        return paleo::VoidResult::error(
            QStringLiteral( "sourcesink.facies_unit_mismatch" ),
            QStringLiteral( "跨地层取汇已拒绝：选中古地理图属于「%1」，当前源汇系统绑定于「%2」" )
                .arg( srcLabel, docLabel ) );
      }
      return paleo::VoidResult::ok( {} );
    }
    const bool matchesKey = srcHorizon == doc.binding.analysisKey();
    const bool matchesL1Fallback = !doc.binding.isSecondaryStratUnit() &&
                                   ( srcHorizon == doc.binding.topHorizon ||
                                     srcHorizon == doc.binding.unitPath );
    if ( !matchesKey && !matchesL1Fallback )
    {
      return paleo::VoidResult::error(
          QStringLiteral( "sourcesink.facies_unit_mismatch" ),
          QStringLiteral( "跨地层取汇已拒绝：选中古地理图属于「%1」，当前源汇系统绑定于「%2」" )
              .arg( srcLabel, docLabel ) );
    }
    return paleo::VoidResult::ok( {} );
  }

  // Legacy SequenceFramework 绑定
  if ( hasSourceUnit && seed.sourceUnit.isSecondaryInterval() )
  {
    return paleo::VoidResult::error(
        QStringLiteral( "sourcesink.facies_unit_mismatch" ),
        QStringLiteral( "跨地层取汇已拒绝：二级古地理图「%1」不能导入一级格架源汇「%2」" )
            .arg( srcLabel, docLabel ) );
  }
  if ( !doc.binding.topHorizon.isEmpty() && !srcHorizon.isEmpty() )
  {
    const bool allowed = srcHorizon == doc.binding.topHorizon ||
                         srcHorizon == doc.binding.baseHorizon ||
                         srcHorizon == doc.binding.unitId ||
                         srcHorizon == doc.binding.unitPath;
    if ( !allowed )
    {
      return paleo::VoidResult::error(
          QStringLiteral( "sourcesink.facies_unit_mismatch" ),
          QStringLiteral( "跨地层取汇已拒绝：选中古地理图属于「%1」，当前源汇系统绑定于「%2」" )
              .arg( srcLabel, docLabel ) );
    }
  }
  return paleo::VoidResult::ok( {} );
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
  const auto seedsRes = extractSinksFromSelectedFaciesHeadless( m_canvasCtl, m_catalog, m_projectDir, dstCrs );
  if ( !seedsRes )
    return paleo::Result<QStringList>::error( seedsRes.code(), seedsRes.message() );
  for ( const SelectedFaciesSinkSeed &seed : seedsRes.value() )
  {
    const paleo::VoidResult compat = checkFaciesSinkUnitCompatibility( m_doc, seed );
    if ( !compat )
      return paleo::Result<QStringList>::error( compat.code(), compat.message() );
    // 落盘前先对整批 seed 做几何/属性预校验：任一要素不合格就整批拒绝，不留半批已写入的汇。
    SinkFeature probe;
    probe.id = nextSinkId( m_doc );
    setSinkParts( &probe, seed.parts );
    const paleo::VoidResult valid = validateSink( probe );
    if ( !valid )
    {
      const QString label = seed.origin.featureUid.isEmpty()
                                ? seed.name
                                : QStringLiteral( "%1（要素 %2）" ).arg( seed.name, seed.origin.featureUid );
      return paleo::Result<QStringList>::error(
          valid.code(), QStringLiteral( "汇预校验失败：%1：%2" ).arg( label, valid.message() ) );
    }
  }
  QStringList ids;
  for ( const SelectedFaciesSinkSeed &seed : seedsRes.value() )
  {
    const auto addRes = addSinkParts( seed.parts, seed.name, seed.origin );
    if ( !addRes )
    {
      for ( const QString &addedId : ids )
        (void)removeFeature( addedId );
      return paleo::Result<QStringList>::error( addRes.code(), addRes.message() );
    }
    ids.append( addRes.value() );
  }
  emit statusMessage( QStringLiteral( "已从古地理图生成 %1 个汇" ).arg( ids.size() ) );
  return paleo::Result<QStringList>::ok( std::move( ids ) );
}

} // namespace SourceSink
