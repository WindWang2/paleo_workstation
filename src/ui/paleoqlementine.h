// 层：视图
#pragma once

#include "paleotheme.h"

namespace PaleoTheme::detail
{
  // 安装或切换 SafeQlementineStyle（封装所有 <oclero/qlementine/...> 依赖）。
  // 重复调用复用现有 SafeQlementineStyle 实例，仅刷新 Qlementine Theme。
  void installQlementineStyle(Theme theme, Density density);
  bool isQlementineStyleActive();

  // 对通过 PaleoTheme::style* 注册的控件在主题/密度切换时重算 palette/font。
  void reapplyWidgetRoles();

  void registerMutedCaption(QLabel *label);
  void registerSectionTitle(QLabel *label);
  void registerTextRole(QWidget *widget, TextRole role);
  void registerToolButton(QToolButton *button, bool compact);
  void registerSurfaceContainer(QWidget *widget, SurfaceRole role, bool bordered);
} // namespace PaleoTheme::detail
