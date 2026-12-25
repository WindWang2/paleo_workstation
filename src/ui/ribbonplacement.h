// 层：视图
// ui/ribbonplacement.h — SARibbon 过渡期辅助：从 CommandPlacementRegistry 统一读取
// 命令文案、提示、图标、objectName 与布局模式（P6 随 SARibbon 一并移除）。
#pragma once

#include "../services/commandplacement.h"

#include <QIcon>
#include <QString>

class QAction;
class QObject;
class SARibbonPanel;

namespace paleo::ui::ribbonplacement {

QString resolvedText(const paleo::command::CommandPlacement &placement);
QString resolvedTooltip(const paleo::command::CommandPlacement &placement);
QIcon resolvedIcon(const paleo::command::CommandPlacement &placement);
QAction *createPlacedAction(const QString &commandId, QObject *parent,
                            const QIcon &fallbackIcon = {});
void addPlacedActionToPanel(SARibbonPanel *panel, QAction *action,
                            const paleo::command::CommandPlacement &placement);

} // namespace paleo::ui::ribbonplacement
