// 层：组装根
#pragma once

class AgentWellSectionDisplayAdapter;
class AiChatToolRunner;
class PaleoMainWindow;
class QObject;

namespace paleo::agent::wellsectiondisplay {
class AgentWellSectionDisplay;
}

// app/agentwellsectiondisplaywiring — M2：主连井图件显示与检查原子装配。
paleo::agent::wellsectiondisplay::AgentWellSectionDisplay *installAgentWellSectionDisplayAccess(
    AiChatToolRunner *runner, QObject *owner, ::AgentWellSectionDisplayAdapter *adapter);

paleo::agent::wellsectiondisplay::AgentWellSectionDisplay *installAgentWellSectionDisplay(
    AiChatToolRunner *runner, QObject *owner, PaleoMainWindow *window);
