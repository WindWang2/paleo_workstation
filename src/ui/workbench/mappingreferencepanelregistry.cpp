// 层：视图
#include "mappingreferencepanelregistry.h"

#include "../pages/mappingreferencepanel.h"

namespace paleo::workbench {

void MappingReferencePanelRegistry::add(MappingReferencePanel *panel)
{
  if (!panel)
    return;
  m_panels.removeAll(QPointer<MappingReferencePanel>(panel));
  m_panels.append(QPointer<MappingReferencePanel>(panel));
}

void MappingReferencePanelRegistry::remove(MappingReferencePanel *panel)
{
  m_panels.removeAll(QPointer<MappingReferencePanel>(panel));
}

QList<MappingReferencePanel *> MappingReferencePanelRegistry::panels() const
{
  QList<MappingReferencePanel *> out;
  for (const auto &panel : m_panels)
    if (panel)
      out.append(panel.data());
  return out;
}

} // namespace paleo::workbench
