// 层：视图
#pragma once
#include "domain/paleoexport.h"
#include <QColor>
#include <QFont>
#include <QString>

// ui/paleotheme_tokens — PaleoTheme 的纯值/只读 token 出口（PR-1.2）。
// 只含字号常量、间距/密度度量、双主题颜色 token 与只读颜色/字体取值函数；
// 不含任何控件辅助函数（setItemTextColor / style* / capsuleLabel /
// applyThemedStyleSheet / markPrimaryButton 等仍在 ui/paleotheme.h）。
// 只取颜色/字号/间距的 TU 直接包含本头，避免 paleotheme.h 控件辅助函数
// 变更时被连带重编。paleotheme.h 包含本头，未迁移调用方源码完全兼容。

namespace PaleoTheme
{
  // Geological horizon symbols, stable across sections and UI themes (DESIGN.md).
  PALEO_UI_KIT_EXPORT QColor sectionHorizonColor(const QString &name);
  // 工区看板图表/图标徽章 8 色数据可视化调色板（唯一 token 出口）。
  PALEO_UI_KIT_EXPORT QColor dashboardSeriesColor(int index);
  // Stratigraphy cycle polarity symbols, aligned with Web WorkspaceCycleGlyph (DESIGN.md).
  PALEO_UI_KIT_EXPORT QColor cyclePolarityColor(int direction);
  PALEO_UI_KIT_EXPORT QColor cycleStrokeColor(bool selected);
  // Crosswell correlation link symbols, aligned with Web WorkspaceCorrelation (DESIGN.md).
  PALEO_UI_KIT_EXPORT QColor crosswellDraftColor(const QString &level);
  PALEO_UI_KIT_EXPORT QColor crosswellManualColor();
  // DESIGN.md typography tokens。
  constexpr int kDisplayPt = 15; // 图件标题 chip、页级标题 (15pt)
  constexpr int kTitlePt = 12;   // 标题 (12pt)
  constexpr int kBodyPt = 9;     // 正文基准（IBM Plex Sans SC 9pt）
  constexpr int kLabelPt = 8;    // 次级标签 (8pt)
  constexpr int kMonoPt = 9;     // 数值/坐标/深度（JetBrains Mono 9pt，tnum 等宽）

  // DESIGN.md light color tokens（浅色规范主体，历史常量保留——测试与
  // 既有代码按名引用；新代码优先走 tokens(Theme)）。
  inline const QColor kColorPrimary = QColor(QStringLiteral("#1B73D0"));
  inline const QColor kColorOnPrimary = QColor(QStringLiteral("#FFFFFF"));
  inline const QColor kColorPrimaryHover = QColor(QStringLiteral("#1565B8"));
  inline const QColor kColorSurface = QColor(QStringLiteral("#FFFFFF"));
  inline const QColor kColorSurfaceAlt = QColor(QStringLiteral("#EDF1F5"));
  inline const QColor kColorBorder = QColor(QStringLiteral("#DFE5EC"));
  inline const QColor kColorText = QColor(QStringLiteral("#24303E"));
  inline const QColor kColorTextMuted = QColor(QStringLiteral("#5D6E80"));
  inline const QColor kColorTextDisabled = QColor(QStringLiteral("#9AA7B4"));
  inline const QColor kColorSuccess = QColor(QStringLiteral("#43A047"));
  inline const QColor kColorWarning = QColor(QStringLiteral("#F29900"));
  inline const QColor kColorError = QColor(QStringLiteral("#E53935"));

  enum class Theme { Light, Dark };

  // 当前主题（applyTheme 落的那个；进程初始为 Light）。
  PALEO_UI_KIT_EXPORT Theme currentTheme();

  // 双主题 token 全集（DESIGN.md colors + status-tag）。primary/onPrimary/
  // success/warning/error 语义色两主题同值；surface/border/text 阶与
  // 状态胶囊底色按主题翻转；primaryText = 「文字位用的主色」（浅色 =
  // primary，暗色提亮保证深底对比度，兼 focus-ring）。
  struct ThemeTokens
  {
    QColor primary, onPrimary, primaryHover;
    QColor primaryText;   // 文字位主色（暗色提亮）
    QColor focusRing;     // 键盘焦点环（= primaryText）
    QColor surface, surfaceAlt, surfaceAltRaised;
    QColor border, text, textMuted, textDisabled, placeholder;
    QColor success, warning, error;
    QColor successBg, warningBg, errorBg;     // status-tag 底色（capsule）
    QColor successText, warningText, errorText; // 胶囊文字色（浅色=深色变体保 AA）
    // DESIGN.md spacing / rounded / typography，双主题共享同一几何规格。
    int spacingXs = 4, spacingSm = 8, spacingMd = 16;
    int spacingLg = 24, spacingXl = 32, spacing2xl = 48;
    int radiusSm = 4, radiusMd = 8, radiusLg = 12, radiusFull = 9999;
    int bodyPt = kBodyPt, labelPt = kLabelPt, titlePt = kTitlePt;
    int displayPt = kDisplayPt, monoPt = kMonoPt;
  };
  // theme 省略 = 当前主题（缺省实参在调用点求值，暗色下自动取暗色阶）。
  PALEO_UI_KIT_EXPORT const ThemeTokens &tokens(Theme theme = currentTheme());

  // Qt QSS 不会自动裁剪 rounded.full；按文字、spacing.xs 和 1px 边框
  // 得到胶囊半高，避免过大的半径被 Qt 当作直角。不是新增圆角 token。
  PALEO_UI_KIT_EXPORT int chipRadius(const QFont &font);

  // 数据色不随主题改写；与当前面低于 3:1 时用 text token 描一像素轮廓。
  // 无需轮廓返回无效 QColor。只影响画笔，不修改曲线/符号的存储颜色。
  PALEO_UI_KIT_EXPORT QColor dataHaloColor(const QColor &dataColor, Theme theme = currentTheme());


  // 正文字体：IBM Plex Sans SC 9pt，内置 Noto Sans SC 及平台 CJK 家族回退。
  PALEO_UI_KIT_EXPORT QFont bodyFont(int pointSize = kBodyPt);
  // 数字面字体：JetBrains Mono 9pt（tnum），退化 monospace。
  PALEO_UI_KIT_EXPORT QFont monoFont(int pointSize = kMonoPt);

  enum class Density { Comfort, Compact };
  PALEO_UI_KIT_EXPORT Density currentDensity();

  // 密度度量（QSS/QHeaderView 用）：树/列表 item 纵向 padding、表缺省行高。
  PALEO_UI_KIT_EXPORT int itemViewPaddingY(Density density);
  PALEO_UI_KIT_EXPORT int tableRowHeight(Density density);
} // namespace PaleoTheme
