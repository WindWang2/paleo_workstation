// 层：组装根
#pragma once

#include "../workflow/agentseismic3ddisplay.h"

class AiChatToolRunner;
class QObject;
class PaleoMainWindow;
class AgentSeismic3DDisplayAdapter;

// app/agentseismic3ddisplaywiring.h — M5：只把主窗 3D typed adapter 与生产
// Runner 的 M5 编排接到既有 Host；不注入模型可选参数，不建第二执行 registry。
paleo::agent::seismic3ddisplay::AgentSeismic3DDisplay *installAgentSeismic3DDisplayAccess(
    AiChatToolRunner *runner, QObject *owner, AgentSeismic3DDisplayAdapter *adapter);
paleo::agent::seismic3ddisplay::AgentSeismic3DDisplay *installAgentSeismic3DDisplay(
    AiChatToolRunner *runner, QObject *owner, PaleoMainWindow *window);
