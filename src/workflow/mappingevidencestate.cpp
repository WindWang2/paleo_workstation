// 层：功能
#include "mappingevidencestate.h"

#include <utility>

void MappingEvidenceState::clearBasis()
{
  if (m_draftEvidence.isEmpty() && m_editEvidence.isEmpty())
    return;
  m_draftEvidence.clear();
  m_editEvidence.clear();
  ++m_basisRevision;
}

void MappingEvidenceState::clearCaches()
{
  for (const auto &adapter : std::as_const(m_evidenceSpatialAdapters))
    delete adapter.data();
  m_evidenceSpatialAdapters.clear();
  m_attributionLayers.clear();
  m_attributionLru.clear();
}

void MappingEvidenceState::resetForProject()
{
  m_draftEvidence.clear();
  m_editEvidence.clear();
  m_manualEvidenceRequired = false;
  clearCaches();
  ++m_generation;
  ++m_basisRevision;
}
