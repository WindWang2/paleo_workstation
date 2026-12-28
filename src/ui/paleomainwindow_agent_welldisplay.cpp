// 层：视图
#include "paleomainwindow.h"
#include "paleomainwindow_impl.h"
#include "agentwelldisplayadapter.h"
#include "datapreview/datapreviewtabs.h"

// paleomainwindow_agent_welldisplay.cpp — K2：主窗侧井曲线视图显示适配器工厂。
//
// 只做窄接线：把主窗持有的预览标签宿主交给 AgentWellDisplayAdapter（parent=主窗，
// 同寿命）。幂等（objectName 钉死），不开放任意 QWidget 查询，也不改既有编辑/
// 页面成员。预览面未建的小环境返回 nullptr——组装根按未安装处理并让工具如实报
// 不可用。
AgentWellDisplayAdapter *PaleoMainWindow::attachAgentWellDisplay()
{
  if (auto *existing = findChild<AgentWellDisplayAdapter *>(
          QStringLiteral("agentWellDisplayAdapter")))
    return existing;
  if (!m_impl->m_previewTabs)
    return nullptr;
  auto *adapter = new AgentWellDisplayAdapter(m_impl->m_previewTabs, this);
  adapter->setObjectName(QStringLiteral("agentWellDisplayAdapter"));
  return adapter;
}
