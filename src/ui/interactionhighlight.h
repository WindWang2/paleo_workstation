// 层：视图
#pragma once

#include "paleotheme_tokens.h"

#include <QColor>

// 交互高亮（闪烁定位、剖面路径橡皮筋）只取主题 primary，不写死 #1B73D0。
// 填充沿用约 24% 透明度（alpha 60）。地质数据色不走这里。
namespace paleo::ui
{

inline QColor interactionStroke()
{
  return PaleoTheme::tokens().primary;
}

inline QColor interactionFill()
{
  QColor color = interactionStroke();
  color.setAlpha(60);
  return color;
}

} // namespace paleo::ui
