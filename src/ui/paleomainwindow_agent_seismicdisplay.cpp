// 层：视图
#include "paleomainwindow.h"
#include "agentseismicdisplayadapter.h"
#include "seismicsection/seismicsectiondockwidget.h"

// paleomainwindow_agent_seismicdisplay.cpp — L2：主窗侧地震剖面显示适配器工厂。
//
// 只做窄接线：把主窗持有的地震主剖面 dock 登记进 AgentSeismicDisplayAdapter
//（parent=主窗，同寿命）。幂等（objectName 钉死），不开放任意 QWidget 查询，
// 也不改既有成员。主剖面 dock 未建的小环境返回 nullptr——组装根按未安装处理并
// 让工具如实报不可用。
paleo::agent::seismicdisplay::AgentSeismicDisplayAdapter *
PaleoMainWindow::attachAgentSeismicDisplay()
{
    using Adapter = paleo::agent::seismicdisplay::AgentSeismicDisplayAdapter;
    if (auto *existing = findChild<Adapter *>(QStringLiteral("agentSeismicDisplayAdapter")))
        return existing;
    if (!m_seismicSectionDock)
        return nullptr;
    auto *adapter = new Adapter(m_seismicSectionDock, this);
    adapter->setObjectName(QStringLiteral("agentSeismicDisplayAdapter"));
    return adapter;
}
