// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QString>

class QAbstractButton;
class QAction;
class QWidget;

// src/ui/actionmirror — 纯 Qt 动作镜像辅助（原 PaleoRibbon 中脱离 SARibbon 的通用部分）。
//
// 命令与状态的分工：页面板的 QPushButton 仍是命令状态源——门控 enabled、reason tooltip
// 与动态文案都写在按钮上；QAction 只做镜像并经 CommandDispatcher 统一触发。
namespace PaleoActionMirror
{
  // 镜像绑定：action 的 enabled / tooltip / checked 跟随 button；syncText 时文案也跟随。
  PALEO_DOMAIN_UI_WELLS_EXPORT void mirror(QAction *action, QAbstractButton *button,
                                           bool syncText = false, bool hideSource = true);

  // 可勾选动作跟随部件的显式显隐（ShowToParent/HideToParent）。
  PALEO_DOMAIN_UI_WELLS_EXPORT void followVisibility(QAction *checkable, QWidget *widget);

  // applyWhatsThis 在镜像建立后才写入按钮——显式重同步全部镜像。
  PALEO_DOMAIN_UI_WELLS_EXPORT void syncMirrors(QWidget *root);

  // 激活镜像源按钮（可用时 click，返回是否激活）。
  PALEO_DOMAIN_UI_WELLS_EXPORT bool activateMirror(QAction *action, int targetChecked = -1);

  // 门控动作：带镜像时写 paleoGateReason 并重同步；非镜像直接写 action（保存原 tooltip）。
  PALEO_DOMAIN_UI_WELLS_EXPORT void applyGate(QAction *action, const QString &reason);
} // namespace PaleoActionMirror
