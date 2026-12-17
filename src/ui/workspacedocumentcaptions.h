// 层：视图
#pragma once

#include <QString>

class QTabBar;

// 工作区「数据/构图」文档标题的统一截断与提示刷新。放在 ui_common：
// 文档标签控制器和壳两侧共用，避免 common 反向依赖主窗实现。
void setWorkspaceDocumentCaption(QTabBar *tabs, const QString &surface, const QString &title,
                                 const QString &detail = {});
void refreshWorkspaceDocumentCaptions(QTabBar *tabs);
