// 层：组装根
#include "agentwelldisplaywiring.h"
#include "../ui/agentwelldisplayadapter.h"
#include "../ui/paleomainwindow_fwd.h"
#include "../workflow/aichattoolrunner.h"
#include "../workflow/agentwelldisplay.h"

// app/agentwelldisplaywiring.cpp — K2：组装根装配。
//
// 依赖全部来自既有宿主：主窗预览标签宿主（视图适配）与 runner 的受信
// catalog/documentId 上下文（沿用既有 setContext 路径）。本装配不注入任何模型
// 可设参数；效果门（Read / Read|Presentation）仍在 runner 用 live context 复核。
paleo::agent::welldisplay::AgentWellDisplay *installAgentWellDisplayAccess(
    AiChatToolRunner *runner, QObject *owner, AgentWellDisplayAdapter *adapter)
{
  if (!runner || !owner || !adapter)
    return nullptr;
  auto *display = owner->findChild<paleo::agent::welldisplay::AgentWellDisplay *>(
      QStringLiteral("agentWellDisplayOrchestrator"));
  if (!display)
  {
    display = new paleo::agent::welldisplay::AgentWellDisplay(owner);
    display->setObjectName(QStringLiteral("agentWellDisplayOrchestrator"));
  }
  // 视图适配器自身即 owner（QPointer 守卫；与主窗/预览面同寿命）。
  display->setAccess(adapter, adapter);
  runner->setWellDisplay(display, owner);
  return display;
}

paleo::agent::welldisplay::AgentWellDisplay *installAgentWellDisplay(
    AiChatToolRunner *runner, QObject *owner, PaleoMainWindow *window)
{
  if (!window)
    return nullptr;
  return installAgentWellDisplayAccess(runner, owner, window->attachAgentWellDisplay());
}
