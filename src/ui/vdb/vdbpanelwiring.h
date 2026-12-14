// 层：视图
#pragma once

#include <functional>

#include "../../workflow/vdbexchangeworkflow.h"

namespace paleo::vdb {

class VdbExchangePanel;
class VdbExchangeWorkflow;

// 宿主要做的事，经回调交出去（主窗在 Task 6 接；测试里换成假宿主）。都可以为空。
struct VdbPanelHost {
  std::function<void(const QVector<VdbDownloadResult> &results)> finished; // 一轮下载的结果通知
  std::function<void(const QString &assetId)> locate;                      // 结果行的“定位” → 数据列表
  std::function<void(const VdbLastSelection &last)> remember;              // 记住这轮筛选（设计 §4.6）；为空时经编排写应用设置
};

// 面板 ⇄ 编排的接线（设计 §5.2、§5.3、§8）。面板只发意图，这里把意图转成编排调用、把编排状态推进面板：
// 首次显示才读目录、按对象类型查询并合并、下载结果与传输记录回填状态列、工程开合后重设面板。
// 不画像素、不做业务判断。回调都带存活检查：面板或编排任一销毁后不再回调另一方。
// 接线对象挂在 panel 下、与它同寿命。
void connectVdbPanel(VdbExchangePanel *panel, VdbExchangeWorkflow *workflow, const VdbPanelHost &host = {});

} // namespace paleo::vdb
