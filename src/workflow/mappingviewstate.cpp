// 层：功能
#include "mappingviewstate.h"

void MappingViewState::resetForProject()
{
  m_propertyEdits.clear();
  ++m_generation;
}
