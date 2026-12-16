// 层：组装根
#include "agentseismic3ddisplaywiring.h"
#include "../ui/agentseismic3ddisplayadapter.h"
#include "../ui/paleomainwindow_fwd.h"
#include "../workflow/aichattoolrunner.h"

paleo::agent::seismic3ddisplay::AgentSeismic3DDisplay *
installAgentSeismic3DDisplayAccess(AiChatToolRunner *runner, QObject *owner,
                                   AgentSeismic3DDisplayAdapter *adapter) {
    namespace display = paleo::agent::seismic3ddisplay;
    if (!runner || !owner || !adapter)
        return nullptr;
    auto *orchestrator = owner->findChild<display::AgentSeismic3DDisplay *>(
        QStringLiteral("agentSeismic3DDisplayOrchestrator"));
    if (!orchestrator) {
        orchestrator = new display::AgentSeismic3DDisplay(owner);
        orchestrator->setObjectName(QStringLiteral("agentSeismic3DDisplayOrchestrator"));
    }
    orchestrator->setAccess(adapter, adapter);
    runner->setSeismic3DDisplay(orchestrator, owner);
    return orchestrator;
}

paleo::agent::seismic3ddisplay::AgentSeismic3DDisplay *installAgentSeismic3DDisplay(
    AiChatToolRunner *runner, QObject *owner, PaleoMainWindow *window) {
    if (!window)
        return nullptr;
    return installAgentSeismic3DDisplayAccess(runner, owner,
                                               window->attachAgentSeismic3DDisplay());
}
