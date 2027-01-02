// 层：视图
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "agentwellsectiondisplayadapter.h"
#include "wellsection/wellsectionpanel.h"
#include "wellsection/wellsectionview.h"

// paleomainwindow_agent_wellsectiondisplay.cpp — M2：主窗侧连井图件显示适配器工厂。
//
// 只做窄接线：把主窗持有的主连井面板及所属视图登记进 AgentWellSectionDisplayAdapter
//（parent=主窗，同寿命）。幂等（objectName 钉死），不扫描 QObject 树，不登记
// WellSectionFenceWidget 子面板，不直连 Qgs*。
AgentWellSectionDisplayAdapter *PaleoMainWindow::attachAgentWellSectionDisplay()
{
  using Adapter = ::AgentWellSectionDisplayAdapter;
  if (auto *existing = findChild<Adapter *>(QStringLiteral("agentWellSectionDisplayAdapter")))
    return existing;
  if (!m_impl->m_wellSectionPanel)
    return nullptr;
  auto *adapter = new Adapter(m_impl->m_wellSectionView, m_impl->m_wellSectionPanel, this);
  adapter->setObjectName(QStringLiteral("agentWellSectionDisplayAdapter"));
  return adapter;
}
