// 层：组装根
#include "agentseismicdisplaywiring.h"
#include "../ui/agentseismicdisplayadapter.h"
#include "../ui/paleomainwindow.h"
#include "../workflow/aichattoolrunner.h"
#include "../workflow/agentseismicdisplay.h"

// app/agentseismicdisplaywiring.cpp — L2：组装根装配。
//
// 依赖全部来自既有宿主：主窗的地震主剖面 dock（视图适配）与 runner 的受信
// catalog/documentId 上下文（沿用既有 setContext 路径）。本装配不注入任何模型
// 可设参数；效果门（Read / Read|Presentation）仍在 runner 用 live context 复核。
paleo::agent::seismicdisplay::AgentSeismicDisplay *installAgentSeismicDisplayAccess(
    AiChatToolRunner *runner, QObject *owner,
    paleo::agent::seismicdisplay::AgentSeismicDisplayAdapter *adapter)
{
    namespace display = paleo::agent::seismicdisplay;
    if (!runner || !owner || !adapter)
        return nullptr;
    auto *orchestrator =
        owner->findChild<display::AgentSeismicDisplay *>(QStringLiteral("agentSeismicDisplayOrchestrator"));
    if (!orchestrator)
    {
        orchestrator = new display::AgentSeismicDisplay(owner);
        orchestrator->setObjectName(QStringLiteral("agentSeismicDisplayOrchestrator"));
    }
    // 视图适配器自身即 owner（QPointer 守卫；与主窗/主剖面同寿命）。
    orchestrator->setAccess(adapter, adapter);
    runner->setSeismicDisplay(orchestrator, owner);
    return orchestrator;
}

paleo::agent::seismicdisplay::AgentSeismicDisplay *installAgentSeismicDisplay(
    AiChatToolRunner *runner, QObject *owner, PaleoMainWindow *window)
{
    if (!window)
        return nullptr;
    return installAgentSeismicDisplayAccess(runner, owner, window->attachAgentSeismicDisplay());
}
