---
# gstack: design-md-format=spec
name: Paleo Workbench
description: QGIS-native 专业工具（浅色缺省/深色可选双主题）— 视图中心化全 Tab 工作区；密度与秩序感承载专业性，无装饰。
colors:
  primary: "#1B73D0"          # 工作流当前步 / 主按钮 / 选中 chip —— 仅此三色用途
  on-primary: "#FFFFFF"
  primary-hover: "#1565B8"
  surface: "#FFFFFF"          # 面板、卡片、dock 内容区
  surface-alt: "#EDF1F5"      # 窗口底色、标题栏
  border: "#DFE5EC"           # 面板分割、卡片描边
  text: "#24303E"
  text-muted: "#5D6E80"       # 在 surface-alt 上亦满足 4.5:1 对比度
  text-disabled: "#9AA7B4"    # 禁用文本/图标（非活跃组件，WCAG 豁免）
  focus-ring: "#1B73D0"       # = primary；键盘焦点 2px 描边，不用 Fusion 虚线框
  placeholder: "#5D6E80"      # = text-muted；输入占位与次级说明
  accent: "#1B73D0"           # = primary；交互色不做装饰用
  success: "#43A047"          # 验证通过
  warning: "#F29900"          # 待复核
  error: "#E53935"            # 不一致 / 阻断错误
typography:
  display:
    fontFamily: IBM Plex Sans SC
    fontWeight: 500
    fontSize: 15pt            # 图件标题 chip、页级标题
    letterSpacing: 0
  body:
    fontFamily: IBM Plex Sans SC
    fontSize: 9pt             # Qt pointSize —— 跟随 OS DPI 缩放
    lineHeight: 1.5
  label:
    fontFamily: IBM Plex Sans SC
    fontSize: 8pt             # ribbon 组名、图例、表格次级信息
    letterSpacing: 0.02em
  mono:
    fontFamily: JetBrains Mono
    fontSize: 9pt
    fontFeature: tnum         # 坐标 / 深度 / TWT 数值列等宽对齐
rounded:
  sm: 4px
  md: 8px
  lg: 12px
  full: 9999px                # 层位 chip 胶囊形
spacing:
  xs: 4px                     # 工具栏按钮间距
  sm: 8px                     # 面板内边距、表单项间距
  md: 16px                    # 折叠组间距
  lg: 24px
  xl: 32px
  2xl: 48px
components:
  titlebar:
    height: 40px
    backgroundColor: "{colors.surface-alt}"
    bottomBorder: "{colors.border}"
    systemButtonSize: 46x40px
  context-toolbar:
    height: 32px
    backgroundColor: "{colors.surface}"
    bottomBorder: "{colors.border}"
    toolButtonSize: 24x24px
  activity-bar:
    width: 48px
    itemSize: 48x52px
    backgroundColor: "{colors.surface-alt}"
    activeIndicator: "2px solid {colors.primary}"
    activeText: "{colors.primary}"
    inactiveText: "{colors.text-muted}"
  dock-tab:
    height: 32px
    activeBackground: "{colors.surface}"
    activeTopBorder: "2px solid {colors.primary}"
    activeText: "{colors.text}"
    inactiveBackground: "{colors.surface-alt}"
    inactiveText: "{colors.text-muted}"
  dock-panel:
    backgroundColor: "{colors.surface}"
    borderColor: "{colors.border}"
  ribbon-button: # P1-P5 过渡期遗留；P6 随 SARibbon 一并移除
    style: icon-over-text     # QToolButton.ToolButtonTextUnderIcon
    hoverBackground: "{colors.surface-alt}"
    primaryText: "{colors.primary}"
  dock-panel:
    backgroundColor: "{colors.surface}"
    borderColor: "{colors.border}"
  chip:
    backgroundColor: "{colors.surface}"
    borderColor: "{colors.border}"
    textColor: "{colors.text-muted}"
    rounded: "{rounded.full}"
  chip-active:
    backgroundColor: "{colors.primary}"
    textColor: "{colors.on-primary}"
  status-tag:
    successBg: "#E8F5E9"
    warningBg: "#FFF4E0"
    errorBg: "#FDEBEB"
    successText: "#2E7D32"
    warningText: "#9A5B00"
    errorText: "#C62828"
  dark:
    surface: "#252C36"
    surface-alt: "#1B212A"
    surface-alt-raised: "#2A313B"
    border: "#3B4552"
    text: "#E4EAF2"
    text-muted: "#A3B1BF"
    text-disabled: "#66717E"
    focus-ring: "#5FA5F0"
    primary-text: "#5FA5F0"
    primary-hover: "#2F82DD"
    success: "#5CB860"
    warning: "#FFB74D"
    error: "#F76A61"
    status-tag:
      successBg: "#1F3524"
      warningBg: "#3A2E15"
      errorBg: "#3A1D1D"
      successText: "#5CB860"
      warningText: "#FFB74D"
      errorText: "#F76A61"
    note: primary/on-primary 填充色两主题同值；placeholder=text-muted
---

# Paleo Workbench 设计系统（现行权威版，2026-12-25）

> 历史决议、已替代提案与领域细则全文已归档至 [docs/ledger-archive/design-history-20261220.md](docs/ledger-archive/design-history-20261220.md)。本文件只保留当前生效的视觉令牌、布局契约与硬性不变量，改动须同步 `tools/check_ui_tokens.py` 与 `tools/check_ui_invariants.py`。

## Overview

- **北极星：** 面向石油地质学家的 QGIS-native 桌面工作台（Qt6 Widgets + 嵌入 vendored QGIS）。专业密度与清晰秩序感优先，无营销式装饰。
- **核心架构：** **视图中心化全 Tab 工作区**——每个数据对象（含地图、三维地震体、地震剖面对象、单井柱状、连井对比、文档与表）打开为统一 `IPaleoView` Tab，可组合分屏、拖出副屏并按频道联动。
- **模式：** 全部 Operate 面；浅色为默认主题，深色变体仅随用户显式切换写入 QSettings。

## Colors

- **单一交互主色：** `#1B73D0` 仅用于当前工作流步、主操作按钮、选中态 chip，**禁止**用于装饰背景或混作数据分类色。
- **语义状态色：** 绿=通过、橙=待复核、红=不一致/错误，**必须配文字**（状态胶囊永远带文字/数字），深浅主题均须满足 ≥4.5:1 对比度。
- **数据符号色分离：** 地图相色标、物源/展布线、地震振幅色标、连井层段色及柱状图「纸面」画布属**数据符号**，不入 UI token、不随深色 UI 主题翻转；所有地震视图共享 `seismic::SampleColorMap` 单一色标源。
- **联动频道双通道色：** `A` 主蓝（`#1B73D0` / `#5FA5F0`）、`B` 翠绿（`#2E7D32` / `#66BB6A`）、`C` 琥珀（`#9A5B00` / `#FFB74D`）、`独立` 中性灰（`#5D6E80` / `#A3B1BF`），始终字母 + 色彩双通道。

## Typography & i18n

- **UI / 正文 / 标签：** `IBM Plex Sans SC`（vendor 内置 OTF，400/500/600/700；缺字回退 Noto Sans SC → Microsoft YaHei UI / Noto Sans CJK SC）。
- **数值 / 坐标 / 深度 / TWT：** `JetBrains Mono`（`tnum` 等宽对齐）；混排中文单位时回退正文字体。
- **字阶（`pointSize`，禁止写死 `pixelSize`）：** 正文 `9pt`、次级标签 `8pt`、标题 `12pt`、图件标题 `15pt`（图件规范：指北针左上、比例尺左下）。
- **翻译源语言：** 中文（`tr()` / `QCoreApplication::translate`）；英文补译走 `translations/paleo_en.ts`。

## Layout（视图中心化工作台外壳，2026-12-25 裁决）

> 历史「Ribbon 为唯一签名 chrome」规定已按 D4 正式移除。P1–P5 过渡期内 `SARibbon` 与新外壳按开关并存（统一读取 `CommandPlacementRegistry`）；P6 切换默认并删除 `SARibbon`。风格栈于 P2 迁入 `Qlementine v1.6.0`（`MIT`，由 `PaleoTheme::tokens()` 供色），外壳线性图标采用 `qlementine-icons v1.16.1`（`MIT`），按 `devicePixelRatioF()` 矢量化光栅化并在选中主色底自动反白 `onPrimary`。

1. **标题栏（`40px`）：** Windows 采用 `QWindowKit` 原生自定义标题栏（仅主窗口使用，保留 `WS_THICKFRAME` 原生缩放边框、Aero Snap 与最大化按钮命中区，绝不对主窗设 `Qt::FramelessWindowHint`；上游明确不支持且严禁用于 `QDockWidget`），Linux 采用系统标题栏（D3）。`surfaceAlt` 底，下边 `1px border`。左：应用图标、工程名按钮（`500` 字重，带 `▾` 工程菜单）及未保存文字；中：宽 `360px`、高 `28px` 搜索框（右端显示 `Ctrl+K`）；右：撤销/重做/保存、分隔、视图/检查器/任务/Agent/布局、Windows 系统按钮（各 `46×40px`）。
2. **全局唯一情境工具行（`32px`）：** 紧接标题栏下方，`surface` 底，下边 `1px border`。左：`[界限 ▾][层段 ▾]`（非空间/地层视图自动隐藏）、分隔、聚焦视图工具（`24×24px` 图标按钮，主动作带文字；矢量编辑工具仅在编辑态出现）；右：工作区控制组（`组合 ▾ / 导航 / 选中 / 专注`，不再单独占一行文档条；横向空间紧张如编辑态打开检查器时自动折叠为单个 `24×24px` `工作区控制` 菜单按钮，确保左侧编辑工具不溢出）、分隔、编辑状态文字胶囊、联动频道胶囊、`输出 ▾`（承载导出/设计器/版本/验证/发布）。`F8` 专注模式下隐藏左侧情境工具并保留工具行右侧控制组（含 `退出专注`）。
3. **左侧活动栏（`48px`）+ 常驻可折叠「工区数据」侧栏（`240px`）：** 活动栏 `surfaceAlt` 底，固定 5 个业务流程项（`数据 | 地层 | 单井 | 地震 | 编图`，每项 `48×52px`：`20px` 图标在上、`8pt` 文字在下，保留 `Ctrl+1..5`；选中态左侧 `2px primary` 竖条 + `primaryText`，不填底色；底部放数据栏收起/展开开关、设置与帮助）。侧栏顶行 `32px`（`9pt 600` 固定「工区数据」+ 右端 `data.list` / `导入 ▾` / `收起` 按钮），**在所有业务流程模块下始终可访问且支持一键收起/展开**；不叠第二层面板标题栏/标签框。
4. **中央停靠与分屏区（Qt Advanced Docking System `v5.1.1`，封装于 `src/ui/docking/`）：** 每个数据对象与视图均为统一 `IPaleoView` 标签。「QGIS 视图」为主地图页，「地层对比」与其他数据视图均可关闭、任意分屏与拖出独立浮窗（废除 `hideAllDocksForCorrelation()` 特例，统一由 `F8` 专注模式承担）。**各平面二维视图自带可折叠且与 QGIS 一致的图层管理树**（均基于真实 `QgsLayerTreeView` + `QgsLayerTreeModel` + `QgsLayerTreeViewDefaultActions`，含组、图例、拖拽排序、筛选、工具条与右键菜单；主「QGIS 视图」挂 `LayerTreePanel`，多实例 `Map2DView` 挂 `Map2DViewHost::createLayerTreeWidget()`，预览地图 `PreviewMapPage` 工具条提供 `图层` 开关折叠其 `PreviewTocPanel`；主地图与多实例默认折叠以保留画布占比）。标签条高 `32px`（前置页 `surface` 底 + `text` 字，聚焦组前置页顶边 `2px primary`，其他页 `surfaceAlt` 底 + `textMuted` 字，关闭钮仅前置页/悬停出现）。三维 OpenGL 相机与 WebEngine 视图在切页/分屏/浮窗/收回全程零重建、零重载。尺寸预算（`1440×900`）：浏览态画布占比 ≥65%（P0 实测 ~69%），`F8` 专注态 ≥82%（实测 ~89%），`2×2` 分屏每格 ≥`400×300px`（实测约 `576×370px`）。
5. **右侧检查器（`320px`，默认收起）：** 无外层二次停靠标题框；标题行显示对象名与类型，内设 **`视图 | 任务 | 属性 | 证据`** 页签（非二维视图激活时按需出现 `大纲` 页签承载 `ViewOutlineHost` 实时大纲；`视图` 页签承载 `OpenViewsPanel` 管理已打开视图；`任务` 页签上为随活动栏模块切换的任务列表，下为参数面板与唯一主运行按钮）。
6. **状态栏（`24px`）：** `surfaceAlt` 底，上边 `1px border`。读数用 `JetBrains Mono` `9pt` `tnum`（浏览态无激活指针读数时不显示空占位 `X — Y —`），右侧依次为后台任务、当前撤销对象（`UndoScope`）、只读标记。底栏仅承载 `日志 / 任务 / 错误历史 / 终端`。

## QGIS Native Mapping & Shapes

- 优先直接复用原生控件：`QgsLayerTreeView`、`QgsMapCanvas` / `QgsMapTool*`、`QgsLocator`（`Ctrl+K`）、`QgsMessageLogViewer`、`QgsCollapsibleGroupBox`、`QgsProjectionSelectionWidget` / `QgsExtentWidget`。未知来源 CRS 不猜 EPSG 或轴序；未配准工程显示局部网格。
- **圆角与层级：** 面板直角/`4px`，卡片/对话框 `8px`，层位 chip 全圆角；仅用 `1px` border 与极轻 offset 阴影，**禁止**零偏移彩色光晕。

## Components & Do's / Don'ts

- **启动加载页：** 居中无边框原生窗口，显示产品名与真实加载阶段、不定进度条；不自动弹诊断框/控制台。
- **禁用态与截断：** 所有禁用控件必须带 `reason` tooltip；标签与芯片不得缩到 `sizeHint` 以下（文字不省略）。
- **诚实交互：** `Ctrl+W` 关闭当前 Tab、`Ctrl+Z`/`Ctrl+Y` 严格按聚焦视图路由；只读工程禁用写入口并明确提示。
- **Do / Don't：** 复用 Qt/QGIS 原生控件与主题 token；禁止手写色值/裸 `setStyleSheet` 破坏暗色切换，禁止自建第二套签名 chrome 或堆叠卡片套卡片。

## Motion

- **策略：** `minimal-functional` —— 以即时切换为主，**禁止**编排动画与 `QPropertyAnimation`；由 `tools/check_ui_invariants.py` 机械检查。
- 进度反馈走状态栏或底部任务面板（`>1s` 显示进度条，`>10s` 给预计时间）。

## 错误呈现

统一经 `ErrorHub` 入账、`PaleoNotify` 分流：

| 级别 | 通道 | 规则 |
| --- | --- | --- |
| `info` | 状态栏 `showMessage` | 5s，不去重提示、不入通知卡 |
| `warning` | 右下角非模态通知卡 | 8s，360px 宽，最多叠 4 张，左侧 4px 语义色条 + 文字级别 |
| `error` | 右下角非模态通知卡 | 12s，同键 60s 固定窗口聚合成「×N」 |
| `severe`（critical） | 窗口模态 `QMessageBox::critical` | 同键 60s 仅弹一次 |

需要用户裁决的确认统一走 `PaleoNotify::ask*`；禁止业务/视图代码绕过 `PaleoNotify` 裸调 `QMessageBox`。无全局 `ErrorHub`（纯单测）时自动回落旧模态路径。

## High DPI

- 普通 `QWidget` 的 `QPainter` 绘制使用逻辑坐标，**禁止**手动乘除 `devicePixelRatio`。
- 仅两处显式使用物理像素：
  1. `QOpenGLWidget::resizeGL` 中 `glViewport(0, 0, qRound(w * dpr), qRound(h * dpr))`（由 `check_ui_invariants.py` 的 `gl-dpr` 规则把关）；
  2. 手动生成的屏幕分辨率位图（SVG 图标 pixmap、剖面/井道缓存）须按 `devicePixelRatioF()` 生成并 `setDevicePixelRatio`。
- 数据导出位图与切片按数据分辨率生成；屏幕抓帧按物理像素回读；回归测试使用 `QT_SCALE_FACTOR=2`。
