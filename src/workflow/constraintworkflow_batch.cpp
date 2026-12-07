// 层：功能
#include "workflows.h"

#include <QStringList>

void ConstraintWorkflow::beginBatchUpdate()
{
  ++m_batchDepth;
}

void ConstraintWorkflow::endBatchUpdate(bool flush)
{
  if (m_batchDepth > 0)
    --m_batchDepth;
  if (m_batchDepth)
    return;
  const auto updates = flush ? m_pendingConstraintUpdates : QStringList{};
  const auto added = flush ? m_pendingConstraintAdded : QStringList{};
  m_pendingConstraintUpdates.clear();
  m_pendingConstraintAdded.clear();
  for (const auto &id : added)
    emit constraintAdded(id);
  for (const auto &id : updates)
    emit constraintLineUpdated(id);
}

void ConstraintWorkflow::notifyConstraintAdded(const QString &constraintId)
{
  if (m_batchDepth > 0) {
    if (!m_pendingConstraintAdded.contains(constraintId))
      m_pendingConstraintAdded.append(constraintId);
    return;
  }
  emit constraintAdded(constraintId);
}

void ConstraintWorkflow::notifyConstraintLineUpdated(const QString &constraintId)
{
  if (m_batchDepth > 0) {
    if (!m_pendingConstraintUpdates.contains(constraintId))
      m_pendingConstraintUpdates.append(constraintId);
    return;
  }
  emit constraintLineUpdated(constraintId);
}
