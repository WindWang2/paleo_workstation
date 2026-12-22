// 层：功能
#include "mappinganalysisunitstate.h"

bool MappingAnalysisUnitState::setUnitValue(const paleo::strat::UnitSelection &unit)
{
  if (m_unit == unit)
    return false;
  m_unit = unit;
  ++m_unitRevision;
  return true;
}

void MappingAnalysisUnitState::resetForProject()
{
  m_catalogSyncQueued = false;
  ++m_generation;
}
