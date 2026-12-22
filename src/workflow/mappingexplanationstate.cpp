// 层：功能
#include "mappingexplanationstate.h"

void MappingExplanationState::stagePendingMaterialized(const QString &layerId, const QStringList &uids)
{
  m_pendingMaterializedUids[layerId] = uids;
}

QStringList MappingExplanationState::takePendingMaterialized(const QString &layerId)
{
  if (!m_pendingMaterializedUids.contains(layerId))
    return {};
  const QStringList out = m_pendingMaterializedUids.value(layerId);
  m_pendingMaterializedUids.remove(layerId);
  return out;
}

void MappingExplanationState::abortPendingMaterialized(const QString &layerId)
{
  m_pendingMaterializedUids.remove(layerId);
}

void MappingExplanationState::resetForProject()
{
  m_generated.clear();
  m_loaded.clear();
  m_lastAuto.clear();
  ++m_generation;
}
