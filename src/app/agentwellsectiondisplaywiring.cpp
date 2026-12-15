// 层：组装根
#include "agentwellsectiondisplaywiring.h"
#include "../ui/agentwellsectiondisplayadapter.h"
#include "../ui/paleomainwindow_fwd.h"
#include "../workflow/agentwellsectiondisplay.h"
#include "../workflow/aichattoolrunner.h"

// app/agentwellsectiondisplaywiring.cpp — M2：组装根装配。
paleo::agent::wellsectiondisplay::AgentWellSectionDisplay *installAgentWellSectionDisplayAccess(
    AiChatToolRunner *runner, QObject *owner, ::AgentWellSectionDisplayAdapter *adapter) {
  namespace display = paleo::agent::wellsectiondisplay;
  if (!runner || !owner || !adapter)
    return nullptr;
  auto *orchestrator = owner->findChild<display::AgentWellSectionDisplay *>(
      QStringLiteral("agentWellSectionDisplayOrchestrator"));
  if (!orchestrator) {
    orchestrator = new display::AgentWellSectionDisplay(owner);
    orchestrator->setObjectName(QStringLiteral("agentWellSectionDisplayOrchestrator"));
  }
  orchestrator->setAccess(adapter, adapter);
  runner->setWellSectionDisplay(orchestrator, owner);
  return orchestrator;
}

paleo::agent::wellsectiondisplay::AgentWellSectionDisplay *installAgentWellSectionDisplay(
    AiChatToolRunner *runner, QObject *owner, PaleoMainWindow *window) {
  if (!window)
    return nullptr;
  return installAgentWellSectionDisplayAccess(runner, owner,
                                              window->attachAgentWellSectionDisplay());
}
