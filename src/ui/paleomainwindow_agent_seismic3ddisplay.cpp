// 层：视图
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "agentseismic3ddisplayadapter.h"
#include "seismic3d/seismic3dviewpanel.h"

// paleomainwindow_agent_seismic3ddisplay.cpp — M5：主窗侧三维场景显示适配器
// 工厂。只登记主窗持有的主 3D 面板；不 findChildren 扫全应用、不切换 dock、
// 不打开/创建视图。面板未建返回 nullptr，由组装根按未安装处理。
AgentSeismic3DDisplayAdapter *PaleoMainWindow::attachAgentSeismic3DDisplay()
{
    using Adapter = ::AgentSeismic3DDisplayAdapter;
    if (auto *existing = findChild<Adapter *>(QStringLiteral("agentSeismic3DDisplayAdapter")))
        return existing;
    if (!m_impl->m_seismic3dPanel)
        return nullptr;
    auto *adapter = new Adapter(m_impl->m_seismic3dPanel, this);
    adapter->setObjectName(QStringLiteral("agentSeismic3DDisplayAdapter"));
    return adapter;
}
