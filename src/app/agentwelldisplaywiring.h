// 层：组装根
#pragma once

class AiChatToolRunner;
class PaleoMainWindow;
class AgentWellDisplayAdapter;
class QObject;
namespace paleo::agent::welldisplay
{
class AgentWellDisplay;
}

// app/agentwelldisplaywiring.h — K2：把原生单井曲线视图显示原子装配进聊天工具
// runner。视图适配器（AgentWellDisplayAdapter，经主窗 attachAgentWellDisplay 工厂，
// 或宿主级测试自建）与编排器 AgentWellDisplay 都归 owner（AppContext）同寿命；
// 幂等（objectName 钉死），重复安装复用既有实例并重挂 access。
paleo::agent::welldisplay::AgentWellDisplay *installAgentWellDisplayAccess(
    AiChatToolRunner *runner, QObject *owner, AgentWellDisplayAdapter *adapter);
// 生产装配入口：适配器来自主窗工厂；主窗无预览面时按未安装处理。
paleo::agent::welldisplay::AgentWellDisplay *installAgentWellDisplay(
    AiChatToolRunner *runner, QObject *owner, PaleoMainWindow *window);
