// 层：视图
#pragma once
#include "paleotheme_tokens.h"
#include "domain/paleoexport.h"
#include <QColor>
#include <QString>
#include <QVariant>

#include <functional>

class QFont;
class QTreeWidgetItem;
class QTableWidgetItem;
class QListWidgetItem;
class QLabel;
class QPalette;
class QPushButton;
class QAbstractButton;
class QProgressBar;
class QScrollArea;
class QStatusBar;
class QToolButton;
class QWidget;

// ui/paleotheme — DESIGN.md token 的唯一代码出口（wave3/ux-consistency T32）。
// 字体注册、焦点环、状态胶囊、mono 数字面都从这里取；面板代码不得再各写
// 一份颜色字面量。找不到 vendor 字体时如实降级（日志说明），不阻止启动。
//
// 暗色翻案（DESIGN.md 决策日志 2026-09-29）：Theme::Dark 全套 token 与
// 浅色同构——UI chrome 跟随主题，数据符号色（DESIGN.md「地图域配色」：
// 相色标/物源线/井曲线/相名色）不属 UI token，暗色下保持不变。

namespace PaleoTheme
{

  // QSS 几何模板用 {spacing.xs}/{rounded.md}/{typography.label} 等名称，
  // 在颜色 .arg() 前解析；数值只取上述 DESIGN.md token。
  PALEO_UI_KIT_EXPORT QString metricStyleSheet(QString sheet, Theme theme = currentTheme());

  // 项文字只保存语义角色；换主题重着色，不改复选状态或发业务信号。
  enum class ItemTextColor { Normal, Muted, Primary, Success, Warning, Error };
  PALEO_UI_KIT_EXPORT void setItemTextColor(QTreeWidgetItem *item, int column, ItemTextColor role);
  PALEO_UI_KIT_EXPORT void setItemTextColor(QTableWidgetItem *item, ItemTextColor role);
  PALEO_UI_KIT_EXPORT void setItemTextColor(QListWidgetItem *item, ItemTextColor role);

  // 启动时注册 vendor 字体（resources/fonts，qrc 前缀 :/paleo/fonts）。
  // 返回是否全部注册成功；单个失败记 qWarning 并继续（降级到系统字体，
  // DESIGN.md：Windows→Microsoft YaHei UI，Linux→Noto Sans CJK SC）。
  PALEO_UI_KIT_EXPORT bool ensureApplicationFonts();

  // 全局 2px 键盘焦点环（DESIGN.md focus-ring token）——覆盖可聚焦
  // 控件的 :focus 边框，替代 Fusion 虚线框。拼进主窗/应用样式表。
  PALEO_UI_KIT_EXPORT QString focusRingStyleSheet(Theme theme = currentTheme());

  // 状态胶囊（DESIGN.md status-tag）：浅色底 + 深色语义字 + 圆角，永远配
  // 文字（暗色为深底 + 提亮语义字）。Neutral = 中性「未计算」类
  // （surface-alt 底 + text-muted 字）。
  enum class CapsuleKind { Success, Warning, Error, Neutral };
  PALEO_UI_KIT_EXPORT QString capsuleStyleSheet(CapsuleKind kind, Theme theme = currentTheme());
  // 造一个胶囊 QLabel：objectName "statusCapsule"，property "capsuleKind"
  // 存枚举 int（测试可断言），居中对齐，样式走 capsuleStyleSheet。
  // nativeRow：原生固定行高拥有纵向留白，胶囊只保留水平 padding。
  PALEO_UI_KIT_EXPORT void setCapsuleKind(QLabel *label, CapsuleKind kind);
  PALEO_UI_KIT_EXPORT QLabel *capsuleLabel(const QString &text, CapsuleKind kind, QWidget *parent,
                                           bool nativeRow = false);

  // 应用主题（DESIGN.md 双主题规范）：Fusion + 显式 palette + vendor 字体
  // + body 字体——不跟随系统深色模式（SA::setEnableSystemDarkModeAutoSwitch
  // 同语义：主题只由 PaleoTheme 显式驱动），平台差异全部钉死。
  // main() 在窗口创建前调用一次；PaleoMainWindow 构造时按用户设置再钉一次。
  // 换 palette 会给所有 widget 发 ApplicationPaletteChange——注册在
  // applyThemedStyleSheet 里的活体样式随事件重算。
  PALEO_UI_KIT_EXPORT void applyTheme(Theme theme);
  PALEO_UI_KIT_EXPORT void applyLightTheme(); // 兼容旧调用 = applyTheme(Theme::Light)
  PALEO_UI_KIT_EXPORT void applyDarkTheme();
  PALEO_UI_KIT_EXPORT bool isQlementineActive();

  // 无 QSS 的原生控件角色出口（由 Qlementine + palette/font 承载，切主题自动重算）。
  enum class SurfaceRole { Surface, SurfaceAlt, SurfaceAltRaised };
  enum class TextRole { Normal, Muted, Disabled, Primary, Success, Warning, Error };
  PALEO_UI_KIT_EXPORT void styleMutedCaption(QLabel *label);
  PALEO_UI_KIT_EXPORT void styleSectionTitle(QLabel *label);
  PALEO_UI_KIT_EXPORT void styleTextRole(QWidget *widget, TextRole role);
  PALEO_UI_KIT_EXPORT void styleToolButton(QToolButton *button, bool compact = false);
  PALEO_UI_KIT_EXPORT void styleSurfaceContainer(QWidget *widget,
                                                 SurfaceRole role = SurfaceRole::Surface,
                                                 bool bordered = false);

  // DESIGN.md token 的 palette 落地（Active+Inactive+Disabled 三组显式写齐，
  // 不允许系统 palette 泄漏）。
  PALEO_UI_KIT_EXPORT QPalette palette(Theme theme);

  // 渲染回归稳定化（TODOS P1）：vendor 字体 + Fusion + 主题 palette 钉死，
  // 消除跨平台字体替换/平台样式差异带来的截图噪点。测试 initTestCase 调用。
  PALEO_UI_KIT_EXPORT void pinRenderEnvironment();

  // QSettings 持久化（缺省 = Light；读是自由的，写只在用户显式切换主题时
  // 发生——测试路径不得经此写盘，沿用 setPath 隔离惯例）。
  PALEO_UI_KIT_EXPORT Theme themeFromSettings();
  PALEO_UI_KIT_EXPORT void writeThemeToSettings(Theme theme);

  // ---- 局部样式表辅助（Qlementine 接管全局 chrome 后的轻量出口）----
  // 紧凑工具按钮（剖面、断层、井道导航）：正文 9pt、4px 圆角，完整
  // hover/pressed/checked/disabled/focus 状态，不使用装饰性蓝色。
  PALEO_UI_KIT_EXPORT QString toolButtonStyleSheet(Theme theme = currentTheme());
  // 次级说明文字统一出口（“color: text-muted”），替代各面板字面量。
  PALEO_UI_KIT_EXPORT QString mutedCaptionStyleSheet(Theme theme = currentTheme());
  // 区块标题统一出口（12pt + font-weight 600 + text 色）——datapreview 各页
  // 原各自字面量，goal/ui-experience-polish 收敛。
  PALEO_UI_KIT_EXPORT QString sectionTitleStyleSheet(Theme theme = currentTheme());

  // ---- 界面密度（goal/ui-experience-polish 新基建）----
  // DESIGN.md「密度对齐专业 GIS 工具」：Comfort = 现行规格；Compact =
  // 树/列表 item padding 收紧一档 + 表缺省行高收紧。持久化 ui/density
  //（缺省 comfort，写只在用户显式切换时——同 theme 口径）。
  PALEO_UI_KIT_EXPORT Density densityFromSettings();
  PALEO_UI_KIT_EXPORT void writeDensityToSettings(Density density);
  // 密度切换：落 current + 活体样式全量重算（shell QSS 里的条目 padding
  // 档随之变化）。表行高不走 QSS——由 applyDensityToViewTree 落。
  PALEO_UI_KIT_EXPORT void applyDensity(Density density);
  // root 下全部 QTableView/QTableWidget 的缺省行高按密度落一档；树/列表
  // 行高由 itemViewStyleSheet 的 padding 承担。主窗装配后与切密度时各调
  // 一次（后建的表不自动跟，reapplyThemeChrome 会补扫）。
  PALEO_UI_KIT_EXPORT void applyDensityToViewTree(QWidget *root, Density density = currentDensity());

  // 条目视图统一 QSS（三类列表控件选中态/hover 一致化的唯一出口）：
  // 选中 = primary 底 + onPrimary 字（palette 同款，QGIS 惯例——收敛各
  // 面板自写 ::item:selected）；hover = surfaceAltRaised；斑马纹底 =
  // surfaceAltRaised token；树/列表 item 纵向 padding 随密度。随主题与
  // 密度活体重算（树/列表条目 padding 随密度更新）。
  PALEO_UI_KIT_EXPORT QString itemViewStyleSheet(Theme theme = currentTheme(),
                                                 Density density = currentDensity());

  // 活体主题样式：builder 现在跑一次 setStyleSheet；之后每次换主题
  // （ApplicationPaletteChange）自动重算重设。builder 里按
  // tokens(currentTheme()) 取色。widget 销毁自动出注册表。
  PALEO_UI_KIT_EXPORT void applyThemedStyleSheet(QWidget *widget,
                                                 const std::function<QString()> &builder);

  // ---- docking（ADS v5.1.1 停靠区样式单一出口）----
  PALEO_UI_KIT_EXPORT QString dockingStyleSheet(Theme theme = currentTheme());
  PALEO_UI_KIT_EXPORT void applyDockingStyleSheet(QWidget *dockManager,
                                                  Theme theme = currentTheme());
  // 统一主按钮入口（UI 优化 P0）：设为默认键，由 SafeQlementineStyle 画成 primary 底。
  // pagesinternal::markPrimaryButton 与 paleo::vdb::vdbMarkPrimaryButton 都转发到这里。
  PALEO_UI_KIT_EXPORT void markPrimaryButton(QPushButton *button);

  // ---- 共享活体组件样式出口（收敛各面板重复 inline QSS，随主题切换自动重算）----
  PALEO_UI_KIT_EXPORT void styleCompactBorderedButton(QWidget *button, bool pill = false,
                                                      bool tightPadding = true);
  PALEO_UI_KIT_EXPORT void styleCardFrame(QWidget *card, const QString &objectName);
  PALEO_UI_KIT_EXPORT void styleSegmentedTabBar(QWidget *bar, const QString &objectName);
  PALEO_UI_KIT_EXPORT void styleSubtleHoverSplitter(QWidget *splitter, const QString &objectName);
  PALEO_UI_KIT_EXPORT void styleInteractionBanner(QWidget *banner,
                                                  const QString &bannerObjectName,
                                                  const QString &stopObjectName);
  PALEO_UI_KIT_EXPORT void styleDropZoneOverlay(QWidget *overlay);
  PALEO_UI_KIT_EXPORT void styleStatusBar(QStatusBar *bar);

  // ---- 工区看板共享样式出口（随主题切换自动重算，零散落 inline QSS）----
  PALEO_UI_KIT_EXPORT void styleDashboardScrollArea(QScrollArea *scroll, QWidget *body);
  PALEO_UI_KIT_EXPORT void styleDashboardHeroCard(QWidget *card, const QString &objectName);
  PALEO_UI_KIT_EXPORT void styleDashboardCard(QWidget *card, bool clickable = false);
  PALEO_UI_KIT_EXPORT void styleDashboardProgressBar(QProgressBar *bar);
  PALEO_UI_KIT_EXPORT void styleDashboardTitle(QLabel *label, bool hero = false);
  PALEO_UI_KIT_EXPORT void styleDashboardActionTile(QAbstractButton *button);
  PALEO_UI_KIT_EXPORT void styleDashboardEmptyCard(QWidget *card, const QString &objectName);
} // namespace PaleoTheme
