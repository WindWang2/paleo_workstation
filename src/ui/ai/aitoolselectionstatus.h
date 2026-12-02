// 层：视图
#pragma once
#include <QString>

namespace paleo::chat {
struct ToolSelectionStatus;
}

// ui/ai/aitoolselectionstatus — M3 工具声明摘要只读格式化器。
//
// 纯视图辅助：把控制器发布的结构化 ToolSelectionStatus 投成简短的上下文栏
// 附注文本，不自读目录、不修改状态、不含业务判断与硬编码颜色。
class AiToolSelectionStatus {
public:
  static QString formatSummary(const paleo::chat::ToolSelectionStatus &status);
};
