// 层：功能
#include "mappingpredictionstate.h"
#include "../services/paleotaskservice.h" // PaleoTask 完整定义：QPointer::operator= 需要 QObject* 转换

void MappingPredictionState::beginSessionEpoch()
{
  ++m_generation;
  m_readinessId.clear();
  m_readinessHorizon.clear();
  m_readinessMissing.clear();
}

void MappingPredictionState::invalidateSessionEpoch()
{
  m_session.cancel();
  m_session.reset();
  m_readinessId.clear();
  m_readinessHorizon.clear();
  m_readinessMissing.clear();
  ++m_generation;
}

void MappingPredictionState::resetForProject()
{
  m_session.cancel();
  m_session.reset();
  m_readinessId.clear();
  m_readinessHorizon.clear();
  m_readinessMissing.clear();
  m_clusterPreview.reset();
  m_task = nullptr;
  ++m_generation;
}
