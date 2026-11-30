// 层：组装根
#pragma once

class AiChatToolRunner;
class QObject;
class PaleoMainWindow;

namespace paleo::agent::seismicdisplay
{
class AgentSeismicDisplay;
class AgentSeismicDisplayAdapter;
}

// app/agentseismicdisplaywiring.h — L2：把原生地震剖面导航与显示原子装配进聊天
// 工具 runner。视图适配器（AgentSeismicDisplayAdapter，经主窗
// attachAgentSeismicDisplay 工厂，或宿主级测试自建）与编排器 AgentSeismicDisplay
// 都归 owner（AppContext）同寿命；幂等（objectName 钉死），重复安装复用既有实例
// 并重挂 access。
paleo::agent::seismicdisplay::AgentSeismicDisplay *installAgentSeismicDisplayAccess(
    AiChatToolRunner *runner, QObject *owner,
    paleo::agent::seismicdisplay::AgentSeismicDisplayAdapter *adapter);
// 生产装配入口：适配器来自主窗工厂；主窗无地震主剖面时按未安装处理。
paleo::agent::seismicdisplay::AgentSeismicDisplay *installAgentSeismicDisplay(
    AiChatToolRunner *runner, QObject *owner, PaleoMainWindow *window);
