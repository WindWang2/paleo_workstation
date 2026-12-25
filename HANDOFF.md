# 交接：P0 UI 外壳验证（去 Ribbon 改版）

> **状态更新（2026-12-25）：P0–P6 全部收口完成**。
> - P0 结论与实测报告：[docs/progress/ui-shell-p0-20261225.md](docs/progress/ui-shell-p0-20261225.md)（选定 ADS v5.1.1 + Qlementine v1.6.0 + qlementine-icons v1.16.1 + QWindowKit `60c2f42`）。
> - D4 已更新 [DESIGN.md](DESIGN.md)（移除「Ribbon 为唯一签名 chrome」规定，写入工作台外壳布局与组件契约）并更新 [docs/designs/WORKBENCH_SHELL_PLAN.md](docs/designs/WORKBENCH_SHELL_PLAN.md)。
> - P1 已落地：统一命令位置表 `CommandPlacementRegistry`（104 条 `SurfaceRibbon` 可见入口门禁）、插件契约第 2 版（ABI v2 / `PluginShellDeclaration` / `IPaleoShellHost` 去 `addRibbonLargeAction` 与 `QDockWidget*` 改按 ID 寻址）、`SARibbon` 改读同一张表。
> - P2 已落地（[docs/progress/ui-shell-p2-20261225.md](docs/progress/ui-shell-p2-20261225.md)）：接入 `Qlementine` v1.6.0 与 `qlementine-icons` v1.16.1（`src/ui/paleoqlementine.{h,cpp}` + `PaleoIcons::shellIcon`），全局 `qApp->setStyleSheet()` 归零，`src/ui/` 局部 QSS 由 `370` 降至 `167`（-54.9%，78 个文件），启用 `tools/check_qss_budget.py` 防回升门禁并收紧 `tools/file-budget-baseline.txt`（309 → 308）。
> - P3 已落地（[docs/progress/ui-shell-p3-20261225.md](docs/progress/ui-shell-p3-20261225.md)）：接入 `Qt Advanced Docking System` v5.1.1（`src/ui/docking/dockhost.{h,cpp}` + `shellwidgetregistry.{h,cpp}`），启用 `tools/check_docking_boundary.py` 封装边界门禁；替换 `WorkspaceFloatingWindow` 浮窗 tear-off 与 `CompositeViewTab` 手动 `QSplitter` 树，迁移 19 个跨停靠 `findChild` 为按 ID 查找，打通跨浮窗撤销路由与 Agent 全生命周期可见性，升级旧布局 schema `v2 → v3`（重置停靠位置、保留打开视图），局部 QSS 收紧至 `166`（77 个文件）。
> - P4 已落地（[docs/progress/ui-shell-p4-20261225.md](docs/progress/ui-shell-p4-20261225.md)）：钉版并接入 Windows 专用 `QWindowKit` `60c2f42`（`src/ui/chrome/windowframebridge.{h,cpp}`，`qwindowkit-header-leak` 边界门禁已启用），新建零 QSS `src/ui/chrome/` 完整 5 区域外壳（标题栏 40px、活动栏 48px、侧栏 240px、情境工具行 32px、检查器 320px 默认收起），经 `--workbench-shell` / `PALEO_WORKBENCH_SHELL` / `ui/shell/mode` 与旧 Ribbon 并存（默认旧版）；实测 `104/104` `SurfaceRibbon` 命令全覆盖，`1440×900` 浏览态画布占比 **68.0%**、专注态 **88.9%**，4 张深浅截图修复复审通过。
> - P5 已落地（[docs/progress/ui-shell-p5-20261225.md](docs/progress/ui-shell-p5-20261225.md)）：完成四批视图迁移（编图与数据、地震三维/剖面、单井与地层对比、以及新建 `FenceView`/`CrossplotView`/`DataGraphView`/`DashboardView` 四个 `IPaleoView` 适配器），根治 `dockScrollHost` 未 `takeWidget()` 导致的 320px `ComposePage` 钳制与编辑栏水平滚动条，接入 `kSeismic3D`/`kWellSection` 实时大纲与 `documentViewType` 分类，补齐 50 条翻译使 `check_ts_stale` 归零；16/16 受影响 CTest、25/28 源码门禁通过（3 项既有存量，QSS 维持 `166/77`、file-budget 维持 `308`）。
> - P6 已落地（[docs/progress/ui-shell-p6-20261225.md](docs/progress/ui-shell-p6-20261225.md)）：`WorkbenchShell` 成为唯一默认外壳，移除 `vendor/saribbon/`、`paleoribbon.*`、`ribboncollapse.*`、`ribbonplacement.*`、`ribbontitlefit.*`、`ClassicRibbon` 及旧开关（14 文件 / −44,021 行）；修复 P5 三项遗留细节（`SubIntervalSelectorBar` 单行、暗色 `ComposePage` 空列表、`!m_stratigraphy` 不透明占位页）及 `attachClusterInspector`/`attachAiAssistant`/`setOnlineBasemapMenu`/`workspacefocus`/`applyPageDockPolicy`/`previewMaximizeToggled`；基线进一步收紧（QSS `166→165`、`file-budget 308→307`、`paleo_ui_shell 61→58`、`qskip 90→89`、`signal_ownership 6→5`）；20/20 受影响 CTest 全部通过（0 崩溃），源码门禁通过（3 项既有存量）。
> - P6 后补充（2026-12-25）：4 个实际使用的 UI 外壳依赖（`qt-advanced-docking-system` / `qlementine` / `qlementine-icons` / `qwindowkit`）已裁剪文档与示例后直接 vendored 入库至 `vendor/`（合计 7.40 MB），[cmake/paleo-dependencies.cmake](cmake/paleo-dependencies.cmake) 默认直接读取 `vendor/`（不再依赖 `vendor/cache/ui-shell/src` / `spikes/ui-shell/fetch.sh`）；`kddockwidgets`、`calligra`、`SARibbon` 与 `vdb-simulator`（测试子模块）均未入主仓 `vendor/`。
>
> 以下保留原始交接背景供查阅。

写给接手 agent。日期 2026-12-25。全部工作在本 worktree 内，已在 `codex/ui-shell-p0-spike` 分支提交。

## 0. 30 秒版本

目标：在换掉 Ribbon 之前，用真实视图（QGIS 地图 / 三维地震 GL / WebEngine / 单井综合图）验证三件事——**ADS 还是 KDDockWidgets、Qlementine 能不能用、QWindowKit 自定义标题栏在 Windows 上是否完好**。

现状：原型 `ui_shell_spike` 已能编译运行、8 个场景截图和 6 类 QGIS 原生对话框截图已产出；三个停靠引擎（tabs 对照 / ADS / KDDW）都能跑通探针全程。**但已产出的 probe-\*-smoke.json 数据不可信**（原因见 §4），我已修好探针和 main.cpp 的测量缺陷，**接手第一件事是重编并重跑探针**。

## 1. 铁律（违反过一次的都在 §5）

- 工作目录只用本 worktree `C:\Users\wangj.KEVIN\projects\paleo_workstation-ui-shell-p0`。主 checkout `...\paleo_workstation` 只读，仅可引用其 `vendor\osgeo4w` 作依赖前缀。
- **绝不抓屏幕**。曾经把用户私人桌面截进了 PNG（已删除并重写为 `QWidget::grab()`）。`probe_screen.h` 里的 BitBlt 采样是唯一例外：它只在内存留 48×32 均值、不落盘任何像素，且 `probe.cpp` 现在用 `ownsRect()` 校验采样区中心与四角都属于本进程主窗口，否则整轮作废。
- 不开新 `build*/` 目录；构建只用 `pwsh -File scripts/build.ps1 -Preset win-spike -QgisPrefix C:\Users\wangj.KEVIN\projects\paleo_workstation\vendor\osgeo4w -Targets ui_shell_spike`，并行 ≤8。
- 不改 `probe.cpp` 的测量口径（阈值、流程、观测量）。编译错误可以修，每一处都要记录。阈值语义在 `docs/designs/WORKBENCH_SHELL_PLAN.md` §7。
- 跑探针会让窗口置顶几分钟，放在用户 live 桌面上。一次只跑一个，跑完确认进程退出；**绝不向桌面发输入事件**；`computer` 工具只允许 `app=ui_shell_spike` 截图，禁止全屏截图。
- 运行 spike 用 `pwsh -File spikes/ui-shell/run-spike.ps1 -- ...`（它接好 vendored 运行时环境）。
- 不改库源码。第三方库在 `vendor/cache/ui-shell/`（gitignored，`deps.lock.json` 钉 sha256）。
- 不推远端、不开 PR、不合并；在本分支本地提交即可。

## 2. 用户已裁决的事项（不要再问）

- D1 活动栏按五业务流程分（数据/地层/单井/地震/编图），保留 Ctrl+1..5
- D2 停靠首选 ADS，P0 不过就换 KDDockWidgets，不维护 ADS 补丁
- D3 自定义标题栏先只做 Windows，Linux 用系统标题栏
- D4 同意改 DESIGN.md（Ribbon 不再是签名 chrome），但**要等 P0 有结论后才动手**

## 3. 地形图

```
spikes/ui-shell/
├── CMakeLists.txt        add_subdirectory 五个第三方库 + ui_shell_spike 目标
├── fetch.sh / deps.lock.json   五个库的钉版下载（sha256 校验）
├── run-spike.ps1         运行时环境接线（必须用它启动 spike）
├── summarize.py          探针 JSON 汇总器（只计数，不判通过与否）
├── data/                 geo.js 三角洲生成的 GeoJSON + web.html 替身文档
└── src/
    ├── dockengine.h      IDockEngine 接口（定稿，勿动）
    ├── probe.h/probe.cpp 探针（测量逻辑定稿；刚修过 §4 的缺陷，未重验）
    ├── probe_screen.h    采样器（定稿，勿动）
    ├── engine_{tabs,ads,kddw}.cpp  三引擎
    ├── main.cpp          启动镜像 src/app/main.cpp（GL 3.3/共享上下文/Chromium flags）
    ├── shellwindow.{h,cpp} 外壳原型（1381 行，设计问题集中在 §6）
    ├── theme.{h,cpp}     Qlementine 主题桥接 PaleoTheme tokens
    └── views.{h,cpp}     真实视图装配
docs/designs/WORKBENCH_SHELL_PLAN.md   方案文档（§2 依赖钉版、§3 视觉规格、§7 判定线）
.build/win-spike/p0/      产物：shots-ads/ shots-kddw/ dialogs-*/ probe-*.json
```

构建开关：根 `CMakeLists.txt` 末尾 `PALEO_BUILD_UI_SHELL_SPIKE`（默认 OFF），由 gitignored `CMakeUserPresets.json` 的 `win-spike` 预设打开。主程序构建不受影响。

## 4. 关键：现有 probe JSON 为什么不可信

上一轮 smoke 数据从第 41/42 次切换开始全部失真：`frames` 掉到 0–2、`webState` 恒 timeout、`settledMs=-1`。根因是我在审查中发现的**探针自身缺陷**，不是停靠库的行为：

1. `main.cpp` 里 `QTimer::singleShot(60000, exit(3))` 兜底定时器**从不取消**。探针跑超过 60 秒后，`exit(3)` 发出 quit 请求，之后所有嵌套 `QEventLoop`（probe 的 `spin()`、`webState()` 的 JS 回调循环）立即返回——切换不等落地、JS 全部超时、采样线程刚启动就被 finish。
2. 退出路径另一个坑：正常 quit 会触发某视图的关闭询问模态框，`tryCloseAllWidgetWindows` 死锁（sidekick 用 cdb 抓到栈）。原“修复”是在回调里挂 3 秒看门狗 `_exit`——同样会取消不掉。

已修（**2026-12-25 已编译验证通过**，`CCACHE_DISABLE=1` 下链接出 ui_shell_spike.exe；探针行为验证进行中/见 §7 第 1–2 条是否有 probe-tabs-validate.json）：
- `main.cpp`：兜底改为具名 `startupLimit` 定时器，就绪回调里 `stop()`；探针结束后 `fflush` + `::_exit(rc)` 直接退（JSON 已落盘，跳析构）。
- `probe.cpp`：`spin()` 检测提前返回 → 置 `g_loopBroken` → `healthy()` 判废整轮并写 `aborted` 原因；采样前后 `ownsRect()` 校验遮挡。

**重跑后如果某个引擎在中途 abort**，先怀疑探针环境（窗口被遮挡/用户操作），再看引擎。对照组 tabs 同样 abort 就是环境问题。

### 4.1 修复后的验证结果（2026-12-25，tabs 对照组，probe-tabs-validate.json）

探针管线已端到端验证可信：114 transitions、无 abort、采样帧数最低 29、64/64 切换全部 settled、web 超时仅 1/114（修复前 23/64）。**这份 JSON 是“健康数据长什么样”的参照**。

有效数据暴露的真实观测（待跨引擎对比，勿单独解读为缺陷）：

1. **redock 后画面与参考帧恒有差异但不收敛**：seismic3d final diff 4.9、web 3.3、map 15.2（kNoise=2.0）。强烈怀疑是方法学问题而非缺陷：浮窗 900×640 ↔ 中央区 ~1150×768 的尺寸往返让地图范围/网页排版/GL 宽高比重排，参考帧是在中央区尺寸下拍的。判读时看数值量级和跨引擎对比，别把 redock `never_settled` 直接当失败。
2. **redock web 有最长 262 ms 的纯色中间帧**，颜色 (20,24,31) 是网页自身底色——即 WebEngine 在 reparent 后先合成背景再合成内容。这是真实渲染行为，需对比 ADS/KDDW 是否更差。
3. **内存增长大**：tabs 一轮私有字节 478→1098 MB（+620 MB/8 分钟）。单轮数据，可能是 WebEngine/Chromium 缓存或 GL 资源累积；若三引擎都类似则为探针/视图本身问题，若差异悬殊则是引擎问题。**必须在报告里如实写**。
4. tabs 布局恢复：web 浮窗 y 差 30 px、高反号差 30（边框/标题栏口径差异），其余吻合。

事件循环早退检测（`g_loopBroken`）全程未触发；`ownsRect` 遮挡校验通过。

## 5. 已确认的事实（在前 41 次有效切换内，三引擎一致，可信）

- 切标签：`settled` 45–95 ms；web 切换有 ≤36 ms 的纯色中间帧（颜色 (20,24,31) 是网页自身底色 `#14181f`，不是白闪）；相机不丢、GL 不重建（`gl_rebuilds=0`）、网页不重载不丢滚动。
- 耗时对比：KDDW `op` 中位 2.5 ms < tabs 6–8 ms < ADS 12–17 ms（op 只是 API 调用耗时，参考意义有限）。
- **ADS 会把隐藏标签的控件换父**：`hiddenTabs` 里 ADS `findChild=false, sameWindow=false`；KDDW 和 tabs 都为 true。这对现有代码 236 处 `findChild` 是实打实的影响（P3 要按 id 查找改造，方案里已写）。
- QWK 标题栏命中测试全程正确：caption=CAPTION、最大化钮=MAXBUTTON、顶部=TOP。`left/right/bottom=CLIENT` 是因为窗口 style 0x96000000（WS_POPUP|CLIPCHILDREN|CLIPSIBLINGS）没有 sizing border——**待修**，见 §7 第 4 条。
- 内存：tabs +133 MB / ADS +111 MB / KDDW +279 MB 私有字节增长（单次运行，别过度解读）。
- KDDW 布局恢复有 32px 偏移（web.rect y 116→148、高 440→416）；tabs 布局恢复分屏比例不准（rect 宽 574→610/644）；ADS 恢复完全吻合。都属待查清单。
- sidekick 修过的引擎 bug（已验证）：KDDW MainWindow 嵌入必须 `setWindowFlags(Qt::Widget)`+`show()`；tabs 引擎 `addTab` 会换父须走祖先链；`removeTab`+`delete group` 会销毁内容须先 reparent。
- qlementine 两个坑已绕过：combobox polish 递归（deferred-polish）、ADS repolish 下 unpolish 崩溃（SafeQlementineStyle no-op 掉 unpolish），都在 `theme.cpp`，有注释。

## 6. 视觉/设计问题清单（截图逐张看过，按严重度排）

源图在 `.build/win-spike/p0/shots-ads/` 与 `shots-kddw/`。改 `shellwindow.cpp`/`theme.cpp`/`views.cpp` 后重跑 `--shots` 对比。

1. **情境工具行错位**：左边「界限 D61▾ 层段 C3–C6▾」占据约 250px，把视图工具按钮挤到右边很远，和方案 §3 的「左：界限/层段 | 视图工具 …」不符——实际是工具按钮组前后有大量空白。检查 `buildContextRow()` 的 layout stretch。
2. **ADS/KDDW 停靠区自带的面板标题栏是第二套 chrome**：截图里「侧栏 ✕」「检查器 ✕」「地图 ✕」等行各带一串小图标（▾⌄⧉✕），与设计「侧栏/检查器是我们的 ChromePanel，停靠区只画标签」冲突。需要配置/子类化 ADS 与 KDDW 隐藏 dock widget title bar（标签可见时），或至少裁掉多余按钮。这是 P3 集成前必须解决的拦截项，先在 spike 里验证可行性。
3. **KDDW 四宫格布局错误**：04-quad 里四个格子的分割比例与设计不符（报告文档横跨整行底部、单井在右下通栏），而 ADS 的 04-quad 是正确的 2×2。查 `engine_kddw.cpp` 的 split 方向映射。
4. **3D 面板自带工具条外溢**：三维视图内部自己的按钮行（等轴测/俯视/…/纵测线/横测线/时间）在 KDDW 里被截断成「纵…L」「横…Z」「时…Z」，ADS 里换行成两行。这是真实面板 `Seismic3DViewPanel` 的内嵌工具条——正好暴露了新外壳「工具应该在情境行而不是视图内部」的张力，记录下来供 P5 参考，spike 里不用修。
5. **活动栏图标风格**：KDDW 版（细线图标）比 ADS 版（实心色块）更接近 qlementine-icons 风格——统一用 qlementine-icons 细线风格。
6. **暗色下 web 替身页与外壳融合良好，但 QGIS 原生对话框暗色有问题**：`dialogs-qlementine-dark/` 里符号选择器大面积深色块对比度差、投影选择器列表行斑马纹闪烁感强；亮色的图层属性对话框正常。这些是 QGIS 自己 widget 在 Qlementine 暗色下的适配缺陷，**逐张记录，作为 P2 的验收输入**，不必在 spike 里修。
7. 井综合图视图（05）顶部自带工具行与状态行重复了外壳的职责（缩放/适应/导出/状态），同样记录下来——P5 视图改造项。
8. 状态栏「X — Y —」在浏览态应为空值而非占位（次要）。
9. 地图图例/比例尺/指北针覆盖了地图，位置与设计稿一致，但指北针在左上角偏挤（次要）。

## 7. 接手后的顺序

1. ~~确认/完成重编~~ **已完成**（2026-12-25，`CCACHE_DISABLE=1` 下编译链接通过）。
2. **重跑探针**：tabs 对照组已验证（`probe-tabs-validate.json`，见 §4.1）。**还需各跑一次 ads 和 kddw**：`pwsh -File spikes/ui-shell/run-spike.ps1 --engine ads --probe .build/win-spike/p0/probe-ads-rerun.json`（kddw 同理）。每轮约 8 分钟、窗口置顶、一次只跑一个、跑完确认进程退出。若某轮 abort 先看原因字段再决定是环境还是引擎。
3. **判读**：`python spikes/ui-shell/summarize.py .build/win-spike/p0/probe-*-rerun.json` 输出对比表，按 `WORKBENCH_SHELL_PLAN.md` §7 七条逐项判 ADS/KDDW 通过与否，重点看：camera_lost、web_reloaded/web_scroll_lost、blank（排除对照组也有的）、settled 对比、layout mismatch、hitTest 变化。红ock/切换的 `never_settled` 若仍高，先看 `ownsRect` 是否 abort——不要再信无效数据。
4. **修 QWK 边框**：现在 style 0x96000000（WS_POPUP），四边命中是 CLIENT（不能拖边框缩放）。QWK 的 QtWindowContext 会加 FramelessWindowHint，但缺失 sizing border。查 QWK 文档/examples（`%TEMP%\ui-libs\qwk` 有完整克隆）里 Windows 边框处理方式（`QWINDOWKIT_ENABLE_WINDOWS_BORDERS` 之类），让四边命中 LEFT/RIGHT/BOTTOM/BOTTOMRIGHT。
5. **设计修复**（§6 第 1/2/3 条优先）后重跑 `--shots`（ads 全 8 场景 + kddw 01/04），逐张看图。
6. **写 P0 结论**到 `docs/progress/ui-shell-p0-YYYYMMDD.md`：引擎对比表、ADS/KDDW 裁决建议、Qlementine 可行性（对话框暗色问题清单）、QWK 结论、许可确认（KDDW 是 GPL-2/3——若选它必须向用户明确提示许可影响；项目本体 AGPL-3.0，方向兼容但要在报告里写清楚）、遗留风险。把探针 JSON 关键数字贴进去。
7. **向用户汇报**（中文）：ADS vs KDDW 的建议 + 依据、Qlementine/QWK 结论、截图路径，请用户裁决后进入 P1。不要自行开始 P1。

## 8. 环境杂项

- **`CMakeUserPresets.json` 是 gitignored，不随提交走**。换机/换 agent 必须在 worktree 根重建它：

```json
{
  "version": 6,
  "cmakeMinimumRequired": { "major": 3, "minor": 28, "patch": 0 },
  "configurePresets": [
    { "name": "win-spike", "inherits": "win-dev",
      "cacheVariables": { "PALEO_BUILD_UI_SHELL_SPIKE": "ON" } }
  ],
  "buildPresets": [ { "name": "win-spike", "configurePreset": "win-spike", "jobs": 8 } ]
}
```

- **bash 调 build.ps1 时 `-QgisPrefix` 的路径必须加引号**，否则反斜杠被 shell 吃掉，configure 报 “Missing prepared QGIS_PREFIX 'C:Userswangj...'”。完整冷构建约 15–25 分钟，增量编译 spike 目标几分钟。
- **ccache 4.14.4 编译 spike 的中文注释文件会崩溃**：`std::filesystem::__cxx11::filesystem_error: Cannot convert character sequence: Illegal byte sequence`（崩溃的是 GCC 编的 ccache 本身，不是 cl）。修法：环境变量 `CCACHE_DISABLE=1` 再调 build.ps1。重编全库代价不大（spike 目标几分钟）。
- 有一个杀不掉的僵尸进程 `ui_shell_spike.exe` PID 10568（无窗口、36K 内存、12/25 03:34 起），无害，忽略。
- 主 checkout 曾 flash 过 toast「网络恢复了」等无关内容，与本任务无关。
- 依赖源已下载在 `vendor/cache/ui-shell/`（worktree 内，gitignored）。若被清理，`spikes/ui-shell/fetch.sh` 可重建。
- `%TEMP%\ui-libs\` 下有五个库的普通克隆（`qwk/qlementine/icons/ads/kddw`）供阅读源码，但可能随系统清理消失；重建方法：git clone 对应 repo checkout 到 `deps.lock.json` 的 ref。
- 构建机 150% DPI、双屏（主 2560×1440 + 副屏竖屏），正好覆盖 DPI/多屏验证项。
- 用户 IDE 里开着其他 worktree（paleo_wt_swarm）的文件，与本任务无关。

## 9. 我上轮对探针做的改动明细（备查，在 git 历史里）

`probe.cpp`：+`g_loopBroken`/`healthy()`/`ownsRect()`；`captureSteady`/`observe` 加遮挡校验；阶段循环条件从 `abortReason.isEmpty()` 换成 `healthy()`。`main.cpp`：看门狗线程删除；`startupLimit` 具名定时器；探针结束 `::_exit(rc)`。**这些改动在写本文时刚完成、尚未编译验证。**
