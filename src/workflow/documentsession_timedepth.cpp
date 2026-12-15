// 层：功能
// workflow/documentsession_timedepth.cpp — W3 有界只读 typed time_depth 候选页。
//
// 仅在 owner 线程复用 DocumentSession 已构建的派生槽位索引 m_wellTimeDepthSlots
// （按 wellEntityId → scopeKey 有序键集），不调用全量 bindings() / sources() /
// interpretationRelationOptions()，也不创建、切换或解析任何关系选择。
#include "documentsession.h"
#include "../catalog/datacatalog_api.h"

#include <QHash>
#include <QThread>

#include <algorithm>

namespace paleo::document
{

QStringList DocumentSession::timeDepthSlotBindings( const QString &wellEntityId, const QString &scopeKey ) const
{
  if( QThread::currentThread() != thread() || !isOpen() || wellEntityId.isEmpty() || scopeKey.isEmpty() )
    return {};
  project();
  if( !m_projection.error.isEmpty() )
    return {};
  return m_wellTimeDepthSlots.value( wellEntityId ).value( scopeKey );
}

TimeDepthCandidatePage DocumentSession::timeDepthCandidates( const QString &wellEntityId, qlonglong modelWellId,
                                                             const QString &afterScopeKey, int pageSize,
                                                             int maxSlotsScan, int maxBindingsScan ) const
{
  TimeDepthCandidatePage out;
  const auto fail = [&out]( const QString &code ) {
    out.ok = false;
    out.code = code;
    return out;
  };
  if( QThread::currentThread() != thread() || !isOpen() || !m_catalog || !m_catalog->isOpen() )
    return fail( QStringLiteral( "document_unavailable" ) );
  if( wellEntityId.isEmpty() || modelWellId <= 0 || pageSize < 1 || maxSlotsScan < 1 || maxBindingsScan < 1 )
    return fail( QStringLiteral( "invalid_page_budget" ) );

  project();
  if( !m_projection.error.isEmpty() )
    return fail( QStringLiteral( "source_metadata_invalid" ) );

  out.documentEpoch = m_epoch;
  out.catalogRevision = m_catalog->catalogRevision();

  const auto slotsIt = m_wellTimeDepthSlots.constFind( wellEntityId );
  if( slotsIt == m_wellTimeDepthSlots.cend() )
  {
    out.ok = true;
    out.code = QStringLiteral( "ok" );
    return out;
  }

  const QMap<QString, QStringList> &slotsMap = *slotsIt;
  auto it = afterScopeKey.isEmpty() ? slotsMap.cbegin() : slotsMap.upperBound( afterScopeKey );

  while( it != slotsMap.cend() )
  {
    if( out.items.size() >= pageSize || out.slotsScanned >= maxSlotsScan || out.bindingsScanned >= maxBindingsScan )
    {
      out.hasMore = true;
      break;
    }
    const QString &scopeKey = it.key();
    const QStringList &bindingIds = it.value();
    if( bindingIds.size() > maxBindingsScan )
      return fail( QStringLiteral( "td_slot_scan_budget_exceeded" ) );
    if( out.bindingsScanned + bindingIds.size() > maxBindingsScan )
    {
      out.hasMore = true;
      break;
    }

    ++out.slotsScanned;
    out.lastScopeKey = scopeKey;

    struct UseGroup
    {
      RelationUseSpec use;
      int confirmedPrimaryCount = 0;
      QString bindingId;
      ModelObjectRef objectRef;
    };
    QVector<UseGroup> groups;

    for( const QString &bindingId : bindingIds )
    {
      if( out.bindingsScanned >= maxBindingsScan )
      {
        out.hasMore = true;
        break;
      }
      ++out.bindingsScanned;

      const auto bIt = m_effectiveBindings.constFind( bindingId );
      if( bIt == m_effectiveBindings.cend() )
        continue;
      const SourceBinding &binding = bIt.value();
      if( binding.decision == BindingDecision::Rejected || !hasRelationBinding( binding ) )
        continue;

      RelationUseSpec actualUse;
      ModelObjectRef objectRef;
      if( !relationBinding( binding, actualUse, objectRef ) )
        continue;
      if( !actualUse.valid() || !objectRef.valid() || actualUse.wellEntityId != wellEntityId ||
          actualUse.modelWellId != modelWellId || actualUse.relation != RelationKind::TimeDepth ||
          actualUse.context.documentId != m_documentId || actualUse.context.modelStoreId != QLatin1String( "area-model" ) ||
          objectRef.kind != ObjectKind::TimeDepth || objectRef.source.documentId != m_documentId )
        continue;

      int groupIdx = -1;
      for( int g = 0; g < groups.size(); ++g )
      {
        if( groups.at( g ).use == actualUse )
        {
          groupIdx = g;
          break;
        }
      }
      if( groupIdx < 0 )
      {
        groups.append( UseGroup{ actualUse, 0, {}, {} } );
        groupIdx = groups.size() - 1;
      }

      if( binding.decision == BindingDecision::Confirmed && binding.primary )
      {
        UseGroup &grp = groups[groupIdx];
        ++grp.confirmedPrimaryCount;
        grp.bindingId = binding.id;
        grp.objectRef = objectRef;
      }
    }

    for( const UseGroup &grp : groups )
    {
      if( grp.confirmedPrimaryCount != 1 )
        continue;
      if( out.items.size() >= pageSize )
      {
        out.hasMore = true;
        break;
      }
      TimeDepthCandidate cand;
      cand.bindingId = grp.bindingId;
      cand.use = grp.use;
      cand.objectRef = grp.objectRef;
      cand.source = m_projection.records.value( grp.objectRef.source.key() );
      // 原有选择语义：Confirmed+primary+唯一仅代表元数据选中，不代表物理单位/轴/基准已验证。
      cand.selectionCode = QStringLiteral( "selection_unvalidated" );
      out.items.append( std::move( cand ) );
    }

    ++it;
  }

  if( it != slotsMap.cend() )
    out.hasMore = true;

  out.ok = true;
  out.code = QStringLiteral( "ok" );
  return out;
}

} // namespace paleo::document
