# 视图统一管理与标签页实施方案

> **给执行者：** 按工作包逐个执行，每个步骤用 `- [ ]` 复选框跟踪；可以用
> `subagent-driven-development` 或 `executing-plans` 的方式推进。
>
> **目标：** 把全部视图收进同一个中央标签条，由一个类管理；功能区按钮、联动定位和
> Agent 适配器共用一个打开入口。
>
> **架构：** 扩展现有的 `WorkspaceDockDocuments`，让它管中央标签条上的全部文档。数据预览的
> 页内标签在最后一个增量之前不动。先做一个可以单独合入的前置修复，再分五个增量交付，
> 每个增量可以独立停下。
>
> **技术栈：** C++20；Qt Widgets（`QTabBar`、`QStackedWidget`、`QDockWidget`、`QSettings`）；
> QTest；仓库现有的 `add_paleo_test` 测试布线和 Python 源码闸门。

日期：2026-12-05。Paleo 基线：master `c2a4fce8`。状态：**实施中；前置修复与 W0–W2 已交付，W3 已评估，W4 已交付。**
文中的代码是给实施者对照用的；实际实现与验证结果见 §12 和 `docs/progress/view-document-tabs-20261205.md`。

**v3 修订（2026-12-05，工程评审后）：** 相对初版的变化：
不新建登记表类，并入现有的 `WorkspaceDockDocuments`（D1）；W0 不引入类型表，停靠文档按面板打开（D9）；
关工程时栅状图一并关闭、重开工程时由会话恢复，并接受它不再是独立窗口（D2、D7）；
会话恢复排在“自动打开工区看板”之后，恢复的文档标签成为当前标签，回调里核对会话编号和工程路径（D3、D6）；
三维探针加浮动面板的情形，抓图前不调 `fitToBounds()`（D4）；会话只保留最近 10 个工程（D5）；
地震剖面 Agent 适配器的可见性疑点作为前置修复单独做（D8）。评审提出、尚未裁决的事项见 §11.1。
评审报告见文末。

设计依据是已有的[工作区改版方案](../designs/WORKSPACE_FIRST_UI_PLAN.md)（2026-11-26 评审稿）：
地图、井道、剖面、对比图和数据表各自占用同一个中央文档区；QGIS 视图常驻；同一井或
图件版本重复打开时激活已有标签。本方案是它的续篇，不另起设计。

遵循[主架构](../PALEO_QGIS_PLAN.md)、[分层契约](../UI_LAYER_PLAN.md)、[DESIGN.md](../../DESIGN.md)
与[仓库规则](../../AGENTS.md)。视觉决策以 DESIGN.md「工具页与可视化标签」一节为准；
本方案不新增界面元素，不新增样式。

## 0. 目标、范围与成功条件

### 0.1 要解决什么

现状有四个缺口（依据见 §1）：

1. 中央区域有三套标签并存：工作流标签、中央文档标签、数据预览的页内标签，各有各的规则。
2. 三维地震只在右侧面板里，栅状图是独立窗口；同样是“看一个视图”，打开方式不一样。
3. “现在有哪些视图”分散在几处：主窗口标签条，加上 Agent 的五个适配器
   （导航、井显示、地震显示、三维显示、连井显示）各自登记自己那一类，互不相通。
4. 打开了哪些标签不保存，关工程时全部退回面板。

目标：

1. 一个类回答“有哪些视图文档、内容在哪、怎么打开、能不能关”。
2. 一个打开入口。功能区按钮、联动定位、Agent 适配器都走它。
3. 能进标签的视图都进标签。
4. 已打开的标签按工程保存和恢复。

### 0.2 成功条件

- 现有行为不回归：`tst_ui`、`tst_shell_chrome`、`tst_dockmanager` 等现有用例不改断言、全部通过。
- 标签的增删只发生在 `workspacedockuments.cpp` 里。检查方法：在 `src/ui` 里搜带
  `m_visualizationTabs` 的 `addTab`、`removeTab`，结果为空。
- 三维地震和栅状图能从功能区打开为中央标签，关闭后回到原状态。
- 重开工程时恢复上次打开的标签，恢复出的文档标签是当前标签；切换工程不串。
- 不新增界面元素。标签条仍是现有的原生 `QTabBar`，工作流标签栏仍是唯一的签名元素。
- 每一项新行为都有无头测试覆盖；每批本地编译、测试和源码闸门通过。

### 0.3 范围

| 纳入 | 暂不纳入 | 为什么不纳入 |
|---|---|---|
| 前置修复：地震剖面 Agent 适配器对“已提升”剖面的可见性 | 版面设计器收进标签 | 它基于非模态对话框、每个版面一个实例，要单独设计；决策 V5 保持独立窗口 |
| 扩展现有类，统一打开入口 | 底栏和右栏的工具面板 | 它们是工具，不是文档视图，进标签没有收益 |
| 三维地震、栅状图进标签 | 标签拖拽排序、拖出成窗口、分屏 | 没有提出这个需求；要新增界面行为，得重读 DESIGN.md |
| 已打开标签按工程保存与恢复 | Agent 工具契约和回执格式的变更 | 增量 3 只改适配器内部；改回执格式要动五个契约测试，收益不明确 |
| Agent 适配器改读文档类（先评估） | 栅状图的独立窗口、副屏并排用法 | D7：进标签后接受失去；补救是上面那条“拖出成窗口”的递延项 |
| 数据预览的页内标签升级为中央文档（需先决策，最后一个增量） | | |

## 1. 现状

### 1.1 全部视图清单

“在标签条里”一栏说的是中央标签条 `m_visualizationTabs`。

| # | 视图 | 现在的宿主 | 怎么打开 | 在标签条里吗 | 本方案的处理 |
|---|---|---|---|---|---|
| 1 | QGIS 地图画布 | 中央堆叠面板第 0 页 | 常驻 | 是，「QGIS 视图」，不可关闭 | 不变 |
| 2 | 数据可视化（数据预览的宿主面） | 中央堆叠面板第 1 页 | 进入数据管理页 | 是，「数据可视化」 | 不变；增量 4 并入后消失 |
| 3 | 地层对比页（含井道图） | 中央堆叠面板第 2 页 | 进入地层对比页 | 是，「地层对比」 | 不变 |
| 4 | 资料预览页：井道图、测线、曲线、层位、图像、GeoJSON、图件、测区全景、工区看板、资料图谱 | 数据预览的页内标签 | 在数据列表里选一条数据 | 否 | 增量 4：升级为中央文档，需先决策 |
| 5 | 连井剖面 | 底栏停靠面板 | 功能区「连井剖面」；三向定位请求底部标签 | 可以，已有 | 行为不变 |
| 6 | 栅状图（连井剖面网） | 独立窗口，单实例 | 连井剖面面板上的入口 | 否 | 增量 1：改为标签 |
| 7 | 地震剖面 | 底栏停靠面板 | 功能区二维地震按钮 | 可以，已有 | 行为不变 |
| 8 | 剖面提取工作台（「连井 / 时深对齐」） | 弹出设置面板 | 功能区「井震剖面」 | 不适用，它是操作流程 | 不纳入 |
| 9 | 三维地震 | 右侧停靠面板 | 功能区三维地震按钮 | 否 | 增量 1：可进标签，以探针通过为前提 |
| 10 | 版面设计器 | 每个版面一个非模态对话框窗口 | 在编图页打开版面 | 否 | 保持独立窗口（V5） |
| 11 | 底栏工具面板：日志、任务、属性表、发布、测井计算、Python 脚本 | 底栏停靠面板的页内标签 | 功能区对应按钮 | 否 | 不纳入 |
| 12 | 页面参数面板：预测、单因素、编图、验证、布井辅助 | 右侧停靠面板 | 随页面切换 | 否 | 不纳入 |

### 1.2 支撑事实

| 事实 | 位置 |
|---|---|
| 中央标签条建在中央堆叠面板之上；堆叠面板 0 是地图画布，1 是数据预览，2 是地层对比页 | `src/ui/paleomainwindow_docks.cpp:757-764`、`:391-396`；`src/ui/paleomainwindow.h:580` |
| 标签条的关闭和切换处理写在主窗口的两个 lambda 里 | `src/ui/paleomainwindow_docks.cpp:765-770`、`:773-786` |
| `showPage()` 把六个页面 id 映射到三个固定的面，并负责补出标签 | `src/ui/paleomainwindow_pages.cpp:140`，标签部分在 `:169-199` |
| 现有文档类：按面板对象名登记文档，一个面板一个标签，关闭时退回面板；头文件 41 行，实现 158 行 | `src/ui/workspacedockdocuments.h:14-41`、`.cpp:48-58`、`:60-98`、`:114-125` |
| 标签条为空时，静态 `open()` 退回成“显示面板” | `src/ui/workspacedockdocuments.cpp:52-57` |
| 布局管理器通过 `findChild` 找到文档类，用它的两个方法记住和恢复被提升面板的可见状态 | `src/ui/paleodockmanager.cpp:168`、`:184` |
| 静态 `open()` 就是停靠文档的统一入口，用在连井剖面和地震剖面上，连同一个三向定位入口，共三处调用 | `src/ui/ribbonpanels.cpp:166`、`:432`；`src/ui/paleomainwindow_attach_validate.cpp:54` |
| 三个停靠面板的对象名 | `src/ui/paleomainwindow_docks.cpp:628`、`:676`、`:686` |
| 三维地震的入口只显示并抬起右侧面板 | `src/ui/ribbonpanels.cpp:419-429` |
| 带大体积数据的三维体同步只出现在两个功能区处理器里 | `src/ui/ribbonpanels.cpp:420`、`:431` |
| 三维视口是 `QOpenGLWidget`；浮动和回停时图形上下文重建，它已经处理：释放旧资源，把内容标记待重放 | `src/ui/seismic3d/seismic3dviewportwidget.h:25`、`.cpp:99-118` |
| 三维的 Agent 适配器在视口每次 Hide 时还原 Agent 接管的状态并换句柄 | `src/ui/agentseismic3ddisplayadapter.cpp:174-200` |
| 栅状图是单实例独立窗口 | `src/ui/paleomainwindow_wellsection.cpp:486-521` |
| 栅状图今天跨工程保留：清库时改绑为空，新工程绑定后改绑回去 | `src/ui/paleomainwindow_wellsection.cpp:90`、`:133` |
| 栅状图入口所在的 `attachWellSection` 是规模闸里冻结长度的函数（419 行） | `src/ui/paleomainwindow_wellsection.cpp:145`；`tools/file-budget-baseline.txt:95` |
| 栅状图到主面板的反向联动是三个连接，现有测试只验证栅状图自己发了信号 | `src/ui/paleomainwindow_wellsection.cpp:509-519`；`tests/tst_wellsection_ui.cpp:963-981` |
| 地震剖面的 Agent 适配器按停靠面板的可见性判断；面板内容提升后面板是隐藏的 | `src/ui/agentseismicdisplayadapter.cpp:299`、`:334`、`:368`；`src/ui/workspacedockdocuments.cpp:69` |
| 标题按“面”存在标签条的属性里，中间省略 | `src/ui/workspacefocus.cpp:246-275` |
| 数据预览按资料一页一个标签，只在数据页出现 | `src/ui/datapreview/datapreviewtabs.h:36-47`、`:84`；`docs/PROJECT_AREA_PLAN.md` §4 |
| 资料预览页在六个文件里有九处创建 | `src/ui/datapreview/datapreviewtab{geojson,image,mapproduct,horizon}.cpp`、`datapreviewtabs_{survey,well}.cpp` |
| 工程打开后有一个延后动作：切到数据页并打开工区看板；已有预览标签或页面已变时放弃。它用会话编号和工程路径做校验 | `src/ui/paleomainwindow_attach_data.cpp:411-424` |
| 工程打开的同步处理器末尾会切到数据页，所以标签条不会是空的 | `src/ui/paleomainwindow.cpp:498` |
| 版面设计器是每个版面一个非模态窗口 | `src/ui/paleomainwindow_attach_compose.cpp:534-544` |
| 关工程时释放全部停靠文档并清空标签 | `src/ui/paleomainwindow_docks.cpp:822-831` |
| 关工程是先发 `projectAboutToClose`、后清工程路径，所以关工程的处理器里还取得到正在关的工程；会话编号只在打开成功和失败回退时递增 | `src/qgis/qgisprojectservice.cpp:203-205`、`:174-182`、`:188-195` |
| 三维入口所在的 `bindSeismicViewCommands()` 不在冻结长度的 `buildRibbonPanels` 里 | `src/ui/ribbonpanels.cpp:417-434`；`tools/file-budget-baseline.txt:98` |
| 标签标题存在标签条的属性里，不只写在标签上；两个标题函数声明在 `workspacefocus.h` | `src/ui/workspacefocus.cpp:246-275`；`src/ui/workspacefocus.h:13-15` |
| 只保存窗口几何、停靠布局和面板可见意愿；启动恢复在构造函数里，关闭保存在 `closeEvent` | `src/ui/paleomainwindow_docks.cpp:836-861`；`src/ui/paleomainwindow.cpp:217`、`:572` |
| 主窗口有“最近工程”列表，上限 10 个 | `src/ui/paleomainwindow.cpp:456` |
| 按工程分组的设置键有现成做法：工程路径的 SHA-1 摘要做段名 | `src/ui/wellsection/wellsectionpanel_preferences.cpp:13-22` |
| 经 ctest 跑的测试有注册表沙箱；直接运行测试程序时没有 | `cmake/paleo-tests.cmake:375-378`；`tests/tst_ui.cpp:3102-3103` |
| Ctrl+Tab 只切换标签，不增删 | `src/ui/paleomainwindow_shortcuts.cpp:29-34` |
| Agent 的五个适配器各自登记视图 | `src/ui/agent{navigation,welldisplay,seismicdisplay,seismic3ddisplay,wellsectiondisplay}adapter.h` |
| 现有集成测试覆盖：功能区打开、重复打开不新增、关闭回面板、在地层对比页打开、数据页点回文档标签、菜单调回面板、布局保存恢复 | `tests/tst_ui.cpp:2960-3016`、`:3053-3085` |

标签条的全部操作点，W0 的边界由此确定：

| 文件 | 做什么 |
|---|---|
| `src/ui/paleomainwindow_pages.cpp:179`、`:190` | 增标签 |
| `src/ui/paleomainwindow_docks.cpp:768`、`:830` | 删标签；两个处理 lambda |
| `src/ui/workspacedockdocuments.cpp:76`、`:92-96` | 增、删、切换 |
| `src/ui/paleomainwindow_shortcuts.cpp:34` | 只切换 |
| `src/ui/paleomainwindow_workbench.cpp:661`、`src/ui/workspacefocus.cpp` | 只改标题 |

### 1.3 硬约束

- `src/ui/paleomainwindow.cpp` 现有 988 行，上限 1000 行，不能再加逻辑。
- `src/ui/paleomainwindow_workbench.cpp` 正好 1000 行。
- `src/ui/paleomainwindow_attach.cpp` 的 `attachWorkflows` 是规模闸里冻结长度的函数
  （395 行，`tools/file-budget-baseline.txt:89`），不能加行。它由组装根 `src/app/main.cpp:392` 调用。
- `src/ui/paleomainwindow_wellsection.cpp` 的 `attachWellSection` 也是冻结长度的函数
  （419 行，`tools/file-budget-baseline.txt:95`），栅状图入口就在它里面。改它只能净减行。
- `src/ui/paleomainwindow_docks.cpp` 现有 940 行，其中 `buildVisualizationWorkspace()` 82 行（`:753-834`）。
  本方案全文件净行数下降。
- 同一个文件现有 1 条超过 180 字符的行（`:702`，基线 `tools/file-budget-baseline.txt:298` 的 `long:1`）。
  它不在本方案要改的段落里，改动不要再添长行，条数保持 1。
- `src/ui/wellsection/wellsectionpanel.cpp` 有 1,502 行，已冻结（`tools/file-budget-baseline.txt:108`）。
- 本方案不新增 `paleomainwindow_*.cpp`，主窗家族仍是 40 个文件，文档漂移闸不受影响
  （它按这个通配符精确比对文件数，`tools/check_docs_drift.py:50`、`:118`）。
- 翻译文件有过期闸（`tools/check_ts_stale.py`）。新增 `tr()` 文案必须同步更新 `.ts`。

### 1.4 已有代码与复用方式

| 已有 | 现在解决什么 | 本方案怎么用 |
|---|---|---|
| `WorkspaceDockDocuments` | 登记停靠面板来的文档，内容在面板和中央区之间搬运，关闭退回 | 直接扩展，不另建类 |
| 它的静态 `open(window, dock)` | 停靠文档的统一入口 | 不改调用方；内部转调新的 `openDock()` |
| 主窗口里的两个标签条处理 lambda | 关闭、切换 | 逻辑原样搬进类里 |
| `showPage()` 里的标签段 | 三个固定的面的补出和切换 | 逻辑原样搬进 `showSurface()`，标题仍由 `showPage()` 翻译好传入 |
| `PaleoDockManager` 的可见意愿捕获 | 保存恢复布局时记住被提升面板原来的可见状态 | 不动；它调用的两个方法签名不变 |
| `WellSectionPanel::projectPreferenceKey` | 按工程分组的设置键 | 照它的做法生成会话键 |
| 主窗口的最近工程列表 | 最近 10 个工程 | 会话清理按它来 |
| 工区看板的延后动作 | 工程打开后自动打开看板 | 会话恢复接在它后面执行，不另排定时器 |
| 三维视口的上下文重建处理 | 浮动、回停时重建图形资源 | 不动；探针验证提升走的是同一条路径 |
| `tests/tst_ui.cpp` 的两个用例 | 标签条的打开、关闭、切页、布局保存恢复 | 不改断言，作为回归集 |

## 2. 目标模型

### 2.1 视图文档

中央标签条上的每一项是一个**视图文档**，由四个属性描述：

| 属性 | 含义 | 例 |
|---|---|---|
| 标识 | 这一个文档是谁。停靠文档用原面板的对象名，没有原宿主的文档用登记名 | `seismicSectionDock`、`fence` |
| 内容 | 画面的控件 | 地震剖面面板里的内容控件 |
| 宿主 | 内容此刻在哪 | 中央堆叠面板、原停靠面板 |
| 能不能关 | 由文档种类决定 | 地图不可关闭 |

不另起一套类型名。面板对象名本来就是稳定标识，`QMainWindow::saveState()` 靠它恢复布局。

### 2.2 标识规则

- 没有原宿主的文档（增量 1 起）按登记名区分，一个名字一个标签；重复打开激活已有标签。
- 停靠面板来的文档一个面板一个标签。
- 标签的顺序和下标不是身份。代码只按标识找文档。

### 2.3 宿主与生命周期

- 内容控件只有一个实例。进标签和退回面板只是换父对象，不重建，撤销模型、选择和
  滚动位置随之保留。这是 `WorkspaceDockDocuments` 现在的做法，原样保留。
- 关闭标签的含义由原宿主决定：
  - 原宿主是停靠面板：内容退回面板，面板恢复到提升前的可见状态。
  - 没有原宿主（栅状图）：内容销毁，下次打开重建。
  - 固定的面（地图、数据预览、地层对比）：只移除标签，控件保留在堆叠面板里，下次进入页面再补出标签。
- 关工程：先保存会话（§6），再按上表规则关闭全部文档。栅状图也在内，这一点和今天不同：
  今天的栅状图窗口跨工程保留，改后随工程关闭，重开工程时由会话恢复（D2）。
- 栅状图不再是独立窗口，不能放到副屏、不能和任意视图并排（D7，接受）。

### 2.4 每类视图

| 视图 | 标识 | 现宿主 → 目标 | 可关闭 | 从哪个增量起 |
|---|---|---|---|---|
| QGIS 视图 | 固定的面 `compose` | 中央固定面，不变 | 否 | 0 |
| 数据可视化 | 固定的面 `data` | 中央固定面，不变；增量 4 并入后消失 | 是 | 0 |
| 地层对比 | 固定的面 `correlation` | 中央固定面，不变 | 是 | 0 |
| 连井剖面 | 面板 `wellSectionDock` | 可进标签，不变 | 是 | 0 |
| 地震剖面 | 面板 `seismicSectionDock` | 可进标签，不变 | 是 | 0 |
| 三维地震 | 面板 `seismic3dDock` | 右侧面板 → 可进标签 | 是 | 1 |
| 栅状图 | 登记名 `fence` | 独立窗口 → 标签，关闭即销毁 | 是 | 1 |
| 资料预览 | 资料的 `assetId` | 页内标签 → 中央文档 | 是，关闭前问未保存编辑 | 4，需先决策 |
| 版面设计器 | 版面名 | 独立窗口，保持 | 是 | 递延（V5） |

### 2.5 状态与顺序

文档的三种状态：

```
 固定的面        showSurface()        面标签：内容留在堆叠面板，map 不可关闭
 (map / data / stratigraphy)

 停靠面板内容    open() → promote()   内容搬进堆叠面板 + 标签，原面板隐藏
     ▲                                   │
     └──── 关闭标签 或菜单勾选面板 ◀──────┘   内容搬回面板，恢复原可见状态

 没有原宿主      openDocument()       新建内容 + 标签   ── 关闭 ──▶ 内容销毁
 (栅状图，增量 1)
```

工程打开（增量 2 的恢复排在最后，D6）：

```
projectOpened（同步，按连接顺序）
  ├─ 主窗 onProjectOpened：showPage("data")
  ├─ attachProjectDashboard：记下当前页，排一个零定时器 D
  └─ 其余同步槽，例如连井编辑库绑定
事件循环的下一轮
  └─ D：没有预览标签、页面也没变，才切到数据页并打开工区看板
       └─ 不论 D 有没有开工区看板，接着执行 R
          R（会话恢复）：核对会话编号和工程路径，对不上就放弃；
                        地震类文档先做体同步；按保存的顺序打开；最后激活保存的活动文档
```

看板照常自动打开（#565），恢复出的文档标签成为当前标签。恢复写在 D 的回调末尾，
不靠定时器先后，所以连接顺序不影响结果。

工程关闭：

```
projectAboutToClose（同步；此时工程路径还在，可以保存会话）
  ├─ 构建中央区时连接的处理器（docks.cpp）：地层对比工作流解绑工程
  │     → 保存会话 → closeAll()（停靠文档回面板，栅状图销毁，标签清空）
  └─ attachWellSection 里连接的处理器：取消取数、清空面板、清空连井编辑库
```

前一个处理器在 `buildVisualizationWorkspace()` 里连接，后一个随 `attachWellSection` 连接
（它由 `attachWorkflows` 调用，`src/ui/paleomainwindow_attach.cpp:558`），而 `attachWorkflows`
由组装根在主窗构造完成后调用，所以栅状图先于编辑库销毁。
两处对栅状图指针都判空（`src/ui/paleomainwindow_wellsection.cpp:90`），先后本来也不会出错。

## 3. 架构与落点

### 3.1 分层

| 层 | 落点 | 职责 |
|---|---|---|
| 视图 | `src/ui/workspacedockdocuments.{h,cpp}`（现有，扩展） | 管中央标签条上的全部文档：固定的面、停靠文档、没有原宿主的文档。只管标签和宿主，不取数、不画像素，自己不含用户可见文案 |
| 视图 | `src/ui/workspacedockdocuments_session.{h,cpp}`（新，增量 2） | 会话的读写。按工程路径分组写应用设置，只留最近 10 个工程 |
| 视图 | `src/ui/paleomainwindow_docks.cpp`、`_pages.cpp`、`_attach_data.cpp`（现有） | 构造时提供页面回调；`showPage()` 改为一次调用；会话恢复接在看板动作后面 |
| 视图 | `src/ui/agentseismicdisplayadapter.cpp`（现有，前置修复） | 已提升的剖面按内容判断可见 |
| 功能、数据 | 不改 | 取数、任务、取消仍在 `src/workflow`、`src/services` |

文档类属于视图层。新文件头一行写 `// 层：视图`，不 include `io/` 和 `algorithms/`。

### 3.2 与现有机制的关系

| 现有 | 处理 |
|---|---|
| `WorkspaceDockDocuments` | 扩展。`PaleoDockManager` 用到的 `promotedDockVisibility()`、`restoreDockVisibility()` 签名不变；静态 `open(window, dock)` 签名不变，调用方不动；`clear()` 只有主窗一个调用点，并入 `closeAll()` |
| 三处 `WorkspaceDockDocuments::open` 调用 | W0 不动。它们已经在走这个类 |
| 标签条数据键 `surface`、`page`、`dockDocument` | 保留。停靠布局保存恢复和现有测试都依赖它们 |
| 标题函数 `setWorkspaceDocumentCaption`、`refreshWorkspaceDocumentCaptions` | 保留，签名不变 |
| 三个固定标签的标题 | 仍由 `showPage()` 用自己的 `tr()` 翻译后传给 `showSurface()`。翻译上下文不变，`.ts` 不动 |
| Ctrl+Tab | 不动。它只切换，不增删 |
| 专注模式（F8） | 不动。它不连接标签条的切换和关闭信号，只接按钮和快捷键（`src/ui/workspacefocus.cpp:71-84`），所以搬动两个处理 lambda 不影响调用顺序 |
| 工区看板的延后动作 | 它的回调末尾加一次恢复调用，守卫条件不变 |
| `DataPreviewTabs` | 增量 0–3 完全不动 |
| Agent 适配器的类型化接缝 | 接缝不变。地震剖面的可见性判断是前置修复；其余在增量 3 先评估 |
| 停靠布局保存恢复、面板可见意愿 | 不动 |

### 3.3 新增与修改的文件

```text
前置修复（独立分支，先于 W0 合入）
src/ui/agentseismicdisplayadapter.cpp  # 改：已提升的剖面按内容判断可见
tests/tst_l2_seismic_display_lifecycle.cpp  # 改：加复现用例
增量 0
src/ui/workspacedockdocuments.h        # 改：Host、openDock、showSurface、closeAll、两个处理函数；约 41 → 80 行
src/ui/workspacedockdocuments.cpp      # 改：同上；158 → 约 290 行
src/ui/paleomainwindow.h               # 改：前置声明、成员 m_workspaceDocuments
src/ui/paleomainwindow_docks.cpp       # 改：构造时传回调；两个 lambda 和关工程处理改为调用
src/ui/paleomainwindow_pages.cpp       # 改：showPage() 的标签部分改为一次调用
tests/tst_workspacedocuments.cpp       # 新：单元测试
cmake/extra-ux.cmake                   # 改：登记新测试
增量 1
src/ui/workspacedockdocuments.{h,cpp}  # 改：没有原宿主的文档
src/ui/paleomainwindow_wellsection.cpp # 改：栅状图入口，工厂函数体移到冻结函数之外
src/ui/ribbonpanels.cpp                # 改：三维入口
tests/tst_ui.cpp                       # 改：探针和集成用例
增量 2
src/ui/workspacedockuments_session.h   # 新：会话读写
src/ui/workspacedockuments_session.cpp # 新：同上
src/ui/paleomainwindow_docks.cpp       # 改：保存的挂钩
src/ui/paleomainwindow_attach_data.cpp # 改：恢复接在看板动作后面
src/ui/paleomainwindow.h               # 改：声明 restoreViewSession()
cmake/paleo-modules-ui.cmake           # 改：登记会话源文件
tests/tst_shell_projectlifecycle.cpp   # 改：加两例
```

## 4. 类接口

接口分几次长全，每次只加当期增量用得上的成员：

| 成员 | 增量 |
|---|---|
| `Host`、`openDock`、`showSurface`、`closeAll`；静态 `open()` 改为转调 `openDock()` | 0 |
| `registerDocument`、`openDocument`、`isDocumentOpen`；信号 `openFailed` | 1 |
| `saveSession`、`restoreSession` | 2 |
| `isVisible(dock)`：回答“现在在屏幕上吗”，不只是“有没有标签” | 3 |
| 按文档的标识、`restore`、`mayClose`、`content`、`setTitle` | 4 |

增量 0 落地后的头文件，和现有文件的差异：构造函数多一个参数，`clear()` 从公开接口收成私有、
由新增的 `closeAll()` 调用，新增 `Host`、`openDock`、`showSurface` 和两个私有处理函数。其余逐行不变。

```cpp
// 层：视图
#pragma once

#include <QHash>
#include <QObject>
#include <QPointer>
#include <QVariantMap>
#include <functional>

class QDockWidget;
class QStackedWidget;
class QTabBar;
class QWidget;

// 中央标签条上的文档，管开、关、激活。只管标签和宿主，不取数、不画像素，
// 自己不含用户可见文案。
//
//   固定的面     showSurface   → 面标签（内容留在堆叠面板；地图不可关闭）
//   停靠面板     open/promote  → 内容搬进堆叠面板 + 标签；关闭退回面板
//   没有原宿主   登记名 + create → 新建内容 + 标签；关闭销毁（增量 1 起）
class WorkspaceDockDocuments final : public QObject
{
  Q_OBJECT
public:
  // 向主窗口要的三样东西；单元测试给空白实现。
  struct Host {
    std::function<QString()> currentPage;
    std::function<void(const QString &pageId)> showPage;
    std::function<void()> showStartup;
  };

  WorkspaceDockDocuments(QTabBar *tabs, QStackedWidget *stack, const Host &host);
  static void open(QWidget *window, QDockWidget *dock);
  // 标签条为空时显示并抬起面板（同静态 open() 的退路），否则提升。提升成功返回真。
  bool openDock(QDockWidget *dock);

  // 固定的面：保证标签存在、指向这个面并成为当前标签。标题由调用方翻译好传入。
  // 标签条的信号在此期间被阻断，和搬入前的行为一致。
  void showSurface(const QString &surface, const QString &pageId, const QString &title,
                   const QString &mapTitle, bool projectOpen);

  bool activate(int index);
  void release(int index, bool restoreVisibility);
  // 关工程用：关闭全部文档、清空标签条。不保存会话。
  void closeAll();
  QVariantMap promotedDockVisibility() const;
  void restoreDockVisibility(QWidget *window, const QVariantMap &visibility);

private:
  void promote(QDockWidget *dock);
  void onCloseRequested(int index);
  void onCurrentChanged(int index);
  void clear();  // 只释放停靠文档，不动标签条；关工程走 closeAll()
  QString key(int index) const;
  int indexOf(const QString &name) const;
  struct Document {
    QPointer<QDockWidget> dock;
    QPointer<QWidget> content;
    QPointer<QWidget> lastFocus;
    bool wasShown = false;
    QMetaObject::Connection requestedDock;
    QMetaObject::Connection visibility;
  };
  QTabBar *m_tabs;
  QStackedWidget *m_stack;
  Host m_host;
  QHash<QString, Document> m_documents;
};
```

约定：

- 标签条的 `tabCloseRequested`、`currentChanged` 由文档类连接；主窗口不再连接这两个信号。
- 搬进来的两个处理函数逐句对应原来的 lambda，没有别的改写。

**评审提出、尚未裁决的一条。** 正文保持上面的写法，实施前请先定：
`Host` 的三个回调要不要换成信号 `pageRequested`、`lastDocumentClosed`。
评审的理由：分层契约写的是“视图只发信号不干活”；换成信号后构造函数签名可以不变，
`PaleoDockManager` 和现有创建点都不用动，头文件少一个结构体。

## 5. 行为契约

| 行为 | 规定 |
|---|---|
| 打开停靠文档 | 一个面板一个标签；重复打开激活已有标签。面板不存在时返回假，不加标签 |
| 打开时标签条还是空的 | 沿用现行行为：显示并抬起面板，不建标签 |
| 激活 | 不改变已选的功能区工具；已打开文档的缩放、滚动、选择不变 |
| 激活停靠文档时 | 如果当前在数据页、地层对比页或起始页，先切到地图所在的面。这是现行行为，原样搬入 |
| 关闭 | 地图标签不可关闭。关闭最后一个标签回起始页，也是现行行为 |
| 标题 | 标签文字是文档标题，经现有函数中间省略；悬停显示标题和详情 |
| 键盘 | Ctrl+Tab 沿用现有实现 |
| 页面联动 | `applyPageDockPolicy` 和地层对比页收起面板的策略不动 |
| 切工程 | 先保存会话，再按 §2.3 关闭全部文档，栅状图也在内 |
| 会话清理 | 保存时只保留最近 10 个工程的会话，按“最近工程”列表来 |
| Agent | 前置修复和增量 0–2 不改变任何 Agent 工具的回执格式；地震剖面的可见性判断在前置修复里改对 |

## 6. 持久化契约（增量 2）

- 保存什么：可关闭文档的标识，按打开顺序排列；另存活动文档的标识。
  停靠文档记面板对象名，没有原宿主的文档记登记名。三个固定的面不进会话。
- 存在哪：应用设置 `QSettings("paleo", "paleo")`，键
  `viewDocuments/project/<摘要>/session`，摘要是工程路径的 SHA-1 十六进制，
  照 `WellSectionPanel::projectPreferenceKey` 的现行做法。
  Qt 的 `saveState()` 只存布局、不存打开的文档，自己存一份是通常做法。
- 设置对象由调用方传入，会话函数不自己构造 `QSettings`。单元测试用临时目录里的 INI 文件，
  不碰注册表；经 ctest 跑的集成测试另有注册表沙箱（`cmake/paleo-tests.cmake:375-378`）。
- 清理：每次保存时，不在“最近工程”列表里的工程会话删掉。列表由调用方传入。
- 何时保存：主窗口关闭时的 `saveWindowState()` 里，以及工程关闭处理里清空标签之前。
  那一刻还取得到正在关的工程，因为服务是先发信号、后清路径
  （`src/qgis/qgisprojectservice.cpp:203-205`）。
- 何时恢复：工区看板的延后动作执行完之后，同一个回调里接着做，顺序见 §2.5。
  回调触发时先核对会话编号和工程路径，对不上就什么都不做。
- 恢复规则：
  - 打开地震剖面或三维地震之前先做一次带大体积数据的体同步，和功能区入口一致。
    否则大体会恢复出一个空视口。
  - 标签条为空时先补出地图面。实际流程里不会出现，这里是防御。
  - 栅状图：重开工程后由工厂重建，排在连井编辑库绑定之后。能不能恢复以测试为准：
    井位晚到时栅状图要能填上；填不上就不恢复它，下次手动打开。
  - 标识对应的文档找不到、条目格式不对的，跳过。
  - 恢复不了的文档不阻断其余文档。
  - 最后激活会话记下的活动文档；它恢复不了就停在看板。

## 7. 增量与工作包

### 7.1 增量

| 增量 | 内容 | 出口 |
|---|---|---|
| 前置修复 | 地震剖面 Agent 适配器对已提升剖面的可见性 | 复现用例由红转绿 |
| 0 统一管理 | 扩展现有类，包住现有行为 | §0.2 前两条 |
| 1 游离视图 | 三维地震、栅状图进标签 | §0.2 第三条 |
| 2 会话恢复 | 按工程保存和恢复 | §0.2 第四条 |
| 3 入口收口 | Agent 适配器改读这个类，先评估再实施 | 评估记录；实施时契约测试全绿 |
| 4 数据预览并入 | 页内标签升级为中央文档 | 前置是决策 V6 |

### 7.2 前置修复：已提升的地震剖面被 Agent 报成隐藏

和本方案其余部分没有依赖，单独一个分支，先于 W0 合入（D8）。

**问题。** `src/ui/agentseismicdisplayadapter.cpp` 按停靠面板判断可见：
`:299` `view->lastVisible = dock->isVisible();`，`:334` `const bool visible = view.dock->isVisible();`，
`:368` `return view.dock->isVisible() ? QStringLiteral("pending") : QStringLiteral("hidden");`。
面板内容提升进中央标签后，面板本身被隐藏（`src/ui/workspacedockdocuments.cpp:69`），
剖面正在显示，Agent 却拿到“隐藏”。L2 的四个测试文件没有覆盖这种情形。
读代码即可确认，但**先用用例复现**。

- [ ] **步骤 1：** `tests/tst_l2_seismic_display_lifecycle.cpp` 加 `promotedSectionIsReportedVisible`：
  提升地震剖面（`WorkspaceDockDocuments::open`），断言适配器报可见；关标签回面板，仍可见；
  把面板藏起来，才报隐藏。先跑，确认它红
- [ ] **步骤 2：** 适配器登记时同时记下内容控件（`registerDock`，`:288-302`），
  给内容控件也装事件过滤器；可见性统一成一处判断：
  面板被提升时看内容控件，否则看面板。`:299`、`:334`、`:368` 和事件过滤器（`:304-318`）都走它
- [ ] **步骤 3：** 跑 L2 的四个测试和 `tst_ui::sectionCommandsReuseNativeViewsInCentralDocuments`，
  全绿。实施时以适配器头注的契约为准；如果头注写明“可见”只指面板，先停下来问
- [ ] **步骤 4：** 提交 `fix(ai): report promoted seismic section as visible to the agent`，单独开 PR

### 7.3 W0 扩展现有类（增量 0）

原则：用户看不到任何变化，现有测试不改断言。

开工前：按 AGENTS.md 建独立 worktree 和分支 `codex/view-document-tabs`，基线取当时的 `origin/master`。
构建环境按 [BUILDING.md](../../BUILDING.md)「独立 worktree 开发」接好。

**W0-1 骨架**

文件：修改 `src/ui/workspacedockdocuments.h`、`.cpp`，`src/ui/paleomainwindow_docks.cpp`（只改一行）；
新建 `tests/tst_workspacedocuments.cpp`；修改 `cmake/extra-ux.cmake`（`:92` 之后）。

- [ ] **步骤 1：写测试文件，全文如下。** 此时只有第一个用例。

```cpp
#include "../src/ui/workspacedockdocuments.h"

#include <QDockWidget>
#include <QLabel>
#include <QMainWindow>
#include <QStackedWidget>
#include <QTabBar>
#include <QVBoxLayout>

namespace {
// 空白宿主：只记当前页面 id，不碰真正的页面。
WorkspaceDockDocuments::Host blankHost(QString *page)
{
  return WorkspaceDockDocuments::Host{
      [page] { return *page; },
      [page](const QString &id) { *page = id; },
      [page] { *page = QStringLiteral("startup"); }};
}

struct Fixture {
  QMainWindow window;
  QTabBar *tabs = new QTabBar;
  QStackedWidget *stack = new QStackedWidget;
  QString page = QStringLiteral("data");
  WorkspaceDockDocuments docs{tabs, stack, blankHost(&page)};
  Fixture() {
    tabs->setTabsClosable(true);
    auto *central = new QWidget;
    auto *layout = new QVBoxLayout(central);
    layout->addWidget(tabs);
    layout->addWidget(stack);
    window.setCentralWidget(central);
  }
  // 应用里固定的面由 showSurface 补出；这里直接摆一个，让单元测试互不依赖。
  void addSurface(const QString &surface) {
    const int index = tabs->addTab(QStringLiteral("面"));
    tabs->setTabData(index, QVariantMap{{QStringLiteral("surface"), surface},
                                        {QStringLiteral("page"), QStringLiteral("data")}});
  }
  QDockWidget *addDock(const QString &name) {
    auto *dock = new QDockWidget(QStringLiteral("面板"));
    dock->setObjectName(name);
    dock->setWidget(new QLabel(QStringLiteral("内容")));
    window.addDockWidget(Qt::BottomDockWidgetArea, dock);
    return dock;
  }
};
} // namespace

class tst_WorkspaceDockDocuments final : public QObject {
  Q_OBJECT
private slots:
  void openPromotesDockContentOnceAndActivatesExisting();
};

void tst_WorkspaceDockDocuments::openPromotesDockContentOnceAndActivatesExisting()
{
  Fixture f;
  auto *dock = f.addDock(QStringLiteral("wellSectionDock"));
  QWidget *content = dock->widget();
  f.addSurface(QStringLiteral("data"));

  QVERIFY(f.docs.openDock(dock));
  QCOMPARE(f.tabs->count(), 2);
  QVERIFY(dock->widget() == nullptr);  // 内容搬进了中央堆叠面板
  QVERIFY(f.stack->indexOf(content) >= 0);

  f.tabs->setCurrentIndex(0);
  QVERIFY(f.docs.openDock(dock));
  QCOMPARE(f.tabs->count(), 2);         // 再开一次不新增标签
  QCOMPARE(f.tabs->currentIndex(), 1);  // 激活已有标签
}

QTEST_MAIN(tst_WorkspaceDockDocuments)
#include "tst_workspacedocuments.moc"
```

- [ ] **步骤 2：登记测试**

```cmake
# cmake/extra-ux.cmake，:92 之后
add_paleo_test(tst_workspacedocuments LIBS paleo_ui)
```

- [ ] **步骤 3：构建，确认测试编译失败**，报错指向 `WorkspaceDockDocuments::Host` 不存在、`openDock` 不存在

```bash
cmake --build <build> -j8
```

- [ ] **步骤 4：把 `src/ui/workspacedockdocuments.h` 改成 §4 的全文。**
  `promote()`、`release()`、两个可见性方法和 `Document` 结构原样保留。
- [ ] **步骤 5：改 `src/ui/workspacedockdocuments.cpp`，外加主窗的一行。**
  只写这一个用例走到的路径；`showSurface` 和两个处理函数到 W0-2、W0-3 再写。
  `clear()` 的实现先留着不动，只是不再公开。

  构造函数的初始化列表多一项，函数体里原来那个 `focusChanged` 连接不变：

```cpp
WorkspaceDockDocuments::WorkspaceDockDocuments(QTabBar *tabs, QStackedWidget *stack, const Host &host)
    : QObject(tabs), m_tabs(tabs), m_stack(stack), m_host(host)
{
  // 原有的 focusChanged 连接保持不变
}
```

  静态 `open()` 改成转调，新建的 `openDock()` 是唯一的实现：

```cpp
void WorkspaceDockDocuments::open(QWidget *window, QDockWidget *dock)
{
  if (!dock) return;
  if (auto *documents = window->findChild<WorkspaceDockDocuments *>())
    documents->openDock(dock);
  else {
    dock->show();
    dock->raise();
  }
}

bool WorkspaceDockDocuments::openDock(QDockWidget *dock)
{
  if (!dock) return false;
  if (m_tabs->count() == 0) {  // 标签条为空：沿用旧行为，显示面板
    dock->show();
    dock->raise();
    return true;
  }
  promote(*dock);
  return indexOf(dock->objectName()) >= 0;
}
```

  构造函数的签名变了，`src/ui/paleomainwindow_docks.cpp:764` 这一步就要跟着改，否则主窗编不过。
  这里只改这一行，局部变量名不变，所以两个处理 lambda 和关工程处理此时都不用动：

```cpp
  WorkspaceDockDocuments::Host host;
  host.currentPage = [this] { return m_currentPage; };
  host.showPage = [this](const QString &pageId) { showPage(pageId); };
  host.showStartup = [this] { showStartup(); };
  auto *documents = new WorkspaceDockDocuments(m_visualizationTabs, m_workspaceStack, host);
```

- [ ] **步骤 6：构建并运行，用例通过**

```bash
cmake --build <build> -j8
ctest --test-dir <build> --output-on-failure -R '^tst_workspacedocuments$'
```

预期输出里有 `tst_workspacedocuments ... Passed` 和 `100% tests passed`。
确认选中的测试确实跑了，没有 `Not Run`。

- [ ] **步骤 7：提交** `refactor(ui): add Host and openDock to WorkspaceDockDocuments with first test`

**W0-2 标签条的处理逻辑搬进类里**

文件：修改 `src/ui/workspacedockdocuments.{h,cpp}`、`src/ui/paleomainwindow_docks.cpp`、
`src/ui/paleomainwindow.h`、`tests/tst_workspacedocuments.cpp`。

- [ ] **步骤 1：补六个用例**，进同一个测试文件。触发关闭用现有用例的写法：
  `QMetaObject::invokeMethod(tabs, "tabCloseRequested", Q_ARG(int, index))`（`tests/tst_ui.cpp:1583`）。

  | 用例 | 准备 | 动作 | 断言 |
  |---|---|---|---|
  | `activatingDockDocumentLeavesDataPage` | 宿主页面是 `data` | `openDock` | 宿主页面变成 `compose` |
  | `closingDockDocumentReturnsContentToItsDock` | 已打开 | 对下标 1 触发 `tabCloseRequested` | `dock->widget() == content`；标签少一个 |
  | `closingLastTabReturnsToStartup` | 只有一个固定的面 | 对下标 0 触发 `tabCloseRequested` | 标签数为 0；宿主页面是 `startup` |
  | `closeAllClearsStripAndReturnsDockContent` | 已打开 | `closeAll()` | 标签数为 0；`dock->widget() == content` |
  | `openWithEmptyStripShowsDock` | 标签条为空 | `openDock` | 返回真；标签数仍为 0；面板不处于隐藏状态 |
  | `closingSurfaceTabRemovesOnlyTheTab` | 只有一个固定的面 | 对下标 0 触发 `tabCloseRequested` | 标签数为 0；堆叠面板里的控件还在 |

- [ ] **步骤 2：运行，测试程序因为 `closeAll` 没有定义而链接失败。** 这就是这一步的红。
  六个用例里 `openWithEmptyStripShowsDock` 其实已经成立，其余五个要等下一步
- [ ] **步骤 3：实现，逐句对应原来的两个 lambda，没有改写。**

```cpp
void WorkspaceDockDocuments::onCloseRequested(int index)
{
  if (m_tabs->tabData(index).toMap().value(QStringLiteral("surface")) == QStringLiteral("compose")) return;
  release(index, true);  // 不是停靠文档时这一句什么都不做
  m_tabs->removeTab(index);
  if (m_tabs->count() == 0) m_host.showStartup();
}

void WorkspaceDockDocuments::onCurrentChanged(int index)
{
  if (index < 0) return;
  const auto data = m_tabs->tabData(index).toMap();
  if (data.contains(QStringLiteral("dockDocument"))) {
    const QString page = m_host.currentPage();
    if (page == QLatin1String("correlation") || page == QLatin1String("data") ||
        page == QLatin1String("startup")) {
      m_host.showPage(QStringLiteral("compose"));
      const QSignalBlocker block(m_tabs);
      m_tabs->setCurrentIndex(index);
    }
    activate(index);
  } else {
    m_host.showPage(data.value(QStringLiteral("page")).toString());
  }
}

void WorkspaceDockDocuments::closeAll()
{
  const QSignalBlocker blocker(m_tabs);
  clear();
  setWorkspaceDocumentCaption(m_tabs, QStringLiteral("data"), {});
  setWorkspaceDocumentCaption(m_tabs, QStringLiteral("compose"), {});
  while (m_tabs->count()) m_tabs->removeTab(0);
}
```

  `closeAll()` 是关工程处理器里那五行原封不动搬进来的，顺序不变。构造函数的函数体里补两行连接：

```cpp
  connect(tabs, &QTabBar::tabCloseRequested, this, &WorkspaceDockDocuments::onCloseRequested);
  connect(tabs, &QTabBar::currentChanged, this, &WorkspaceDockDocuments::onCurrentChanged);
```

- [ ] **步骤 4：主窗口接线**，`src/ui/paleomainwindow_docks.cpp` 三处：
  - `:764` 的 `auto *documents = new …` 换成一行
    `m_workspaceDocuments = new WorkspaceDockDocuments(m_visualizationTabs, m_workspaceStack, host);`
    （上面四行 `Host` 的赋值是 W0-1 写好的，不动）；
  - `:765-786` 的两个 `connect` 整段删除（中间的 `installWorkspaceFocus` 和 `addWidget` 两行保留）；
  - `:822-831` 的关工程处理里，`QSignalBlocker`、`documents->clear()`、两行标题复位和 `while` 循环
    这五行换成一行 `m_workspaceDocuments->closeAll();`，捕获列表里的 `documents` 去掉。
    那五行已经原样搬进了 `closeAll()`，顺序一样
- [ ] **步骤 5：`src/ui/paleomainwindow.h` 加两样**：前置声明 `class WorkspaceDockDocuments;`
  （如果还没有）、成员 `WorkspaceDockDocuments *m_workspaceDocuments = nullptr;`。
  用到它的都是主窗的成员函数，不需要访问函数。
- [ ] **步骤 6：构建，跑文档类用例和三个回归用例**

```bash
cmake --build <build> -j8
ctest --test-dir <build> --output-on-failure -R '^(tst_workspacedocuments|tst_ui|tst_shell_chrome|tst_dockmanager)$'
```

  预期全部通过，`tst_ui` 等三个现有用例一行没改。Windows 下这一组保持串行。
- [ ] **步骤 7：提交** `refactor(ui): move central tab strip handling into WorkspaceDockDocuments`

**W0-3 `showSurface()` 接入 `showPage()`**

文件：修改 `src/ui/workspacedockdocuments.cpp`、`src/ui/paleomainwindow_pages.cpp`、`tests/tst_workspacedocuments.cpp`。

- [ ] **步骤 1：补三个用例。** 标题直接传字符串。

  | 用例 | 动作 | 断言 |
  |---|---|---|
  | `showSurfaceKeepsMapFirstAndTracksPage` | 先 `showSurface("data","data","数据","地图",true)`，再 `showSurface("compose","predict","地图","地图",true)` | 标签顺序是 `compose`、`data`；地图标签的 `page` 变成 `predict`；当前标签是地图 |
  | `mapSurfaceIsNotClosable` | `showSurface("compose",…,true)`；对下标 0 触发 `tabCloseRequested` | 标签数不变 |
  | `showSurfaceWithoutProjectAddsNoMap` | `showSurface("data","data","数据","地图",false)` | 只有 `data` 一个标签 |

- [ ] **步骤 2：运行，三个用例失败**（`showSurface` 链接不到）
- [ ] **步骤 3：实现 `showSurface()`**，逐句对应 `src/ui/paleomainwindow_pages.cpp:169-199`，
  只有标题从参数来。`workspacedockdocuments.cpp` 再 include `"workspacefocus.h"`。

```cpp
void WorkspaceDockDocuments::showSurface(const QString &surface, const QString &pageId,
                                         const QString &title, const QString &mapTitle, bool projectOpen)
{
  const QSignalBlocker blocker(m_tabs);
  const auto surfaceOf = [this](int index) {
    return m_tabs->tabData(index).toMap().value(QStringLiteral("surface")).toString();
  };
  const auto find = [&](const QString &which) {
    for (int index = 0; index < m_tabs->count(); ++index)
      if (surfaceOf(index) == which) return index;
    return -1;
  };
  const auto add = [&](const QString &which, const QString &text) {
    const int index = m_tabs->addTab(text);
    m_tabs->setTabData(index, QVariantMap{{QStringLiteral("surface"), which},
                                          {QStringLiteral("page"), QStringLiteral("compose")}});
    if (which == QLatin1String("compose")) {
      m_tabs->setTabButton(index, QTabBar::LeftSide, nullptr);
      m_tabs->setTabButton(index, QTabBar::RightSide, nullptr);
    }
    return index;
  };
  // 地图画布属于工程，打开了工程才补出它的标签。
  if (projectOpen && surface != QStringLiteral("compose") && find(QStringLiteral("compose")) < 0)
    add(QStringLiteral("compose"), mapTitle);
  int tab = find(surface);
  if (tab < 0) tab = add(surface, title);
  m_tabs->setTabData(tab, QVariantMap{{QStringLiteral("surface"), surface},
                                      {QStringLiteral("page"), pageId}});
  refreshWorkspaceDocumentCaptions(m_tabs);
  m_tabs->setCurrentIndex(tab);
}
```

- [ ] **步骤 4：`showPage()` 把 `:169-199` 换成**

```cpp
  if (m_workspaceDocuments) {
    const QString surface = pageId == QLatin1String("data") ? QStringLiteral("data") :
                            pageId == QLatin1String("correlation") ? QStringLiteral("correlation") : QStringLiteral("compose");
    const QString title = surface == QLatin1String("data") ? tr("数据可视化") :
                          surface == QLatin1String("correlation") ? tr("地层对比") : tr("QGIS 视图");
    m_workspaceDocuments->showSurface(surface, pageId, title, tr("QGIS 视图"),
                                      m_projectSvc && !m_projectSvc->projectPath().isEmpty());
  }
```

- [ ] **步骤 5：构建，跑 W0-2 第 6 步的同一组测试**，预期全部通过
- [ ] **步骤 6：提交** `refactor(ui): route surface tabs through WorkspaceDockDocuments`

**W0-4 补两条集成用例**

三处 `WorkspaceDockDocuments::open` 调用不改，它们已经在走这个类。下面两条路径此前没有测试。

- [ ] **步骤 1：`tests/tst_ui.cpp` 加两条**
  - `closedDataTabReturnsWhenReenteringDataPage`，**关键回归**（`showSurface()` 是搬动过的代码）：
    对「数据可视化」标签触发关闭，再 `showPage("data")`，断言标签重新出现并且是当前标签；
  - `locatorBottomTabOpensWellSectionDocument`：让三向定位发出 `bottomTabFocusRequested("correlation")`，
    断言连井剖面成为当前文档，原面板隐藏
- [ ] **步骤 2：** 构建，跑 W0-2 第 6 步的同一组测试，再加 `tst_shortcuts_shell`、`tst_seismic_sectionui`
- [ ] **步骤 3：提交** `test(ui): cover surface tab re-entry and locator document opening`

**W0-5 收口**

- [ ] 源码闸门，逐条跑，全部退出码 0（`--transitive` 一项要给 `QGIS_PREFIX`，见 AGENTS.md）：

```bash
python tools/check_layering.py --strict
python tools/check_layering.py --symbol-audit
python tools/check_layering.py --transitive
python tools/check_layering.py --qgs-audit --strict
python tools/check_layering.py --link-audit
python tools/check_qgis_spread.py --strict
python tools/check_ui_invariants.py --strict
python tools/check_ui_size.py --strict
python tools/check_ui_tokens.py --strict
python tools/check_file_budget.py --strict
python tools/check_i18n.py
python tools/check_ts_stale.py
python tools/check_docs_drift.py
```

- [ ] 核对 §0.2 第二条：在 `src/ui` 里搜带 `m_visualizationTabs` 的 `addTab`、`removeTab`，结果为空
- [ ] 桌面验收：Windows 原生窗口下走一遍。进入数据页、地层对比页、编图页，看三个固定标签的出现和顺序；
  关掉「数据可视化」再回数据页；从功能区打开连井剖面和地震剖面，关闭标签，确认内容回到面板；
  三向定位请求底部标签；Ctrl+Tab；F8 专注；关工程再打开。浅色、深色各一遍
- [ ] 写 `docs/progress/view-document-tabs-<日期>.md`：分支、提交、实际命令、结果、未覆盖项
- [ ] 开 PR。按 AGENTS.md，先 fetch 和 rebase，再重跑上面的闸门

### 7.4 W1 游离视图进标签（增量 1）

- [ ] **W1-1 三维视口探针，先写先跑。** 在 `tests/tst_ui.cpp` 加
  `seismic3dDocumentSurvivesReparent`，两个情形都要测：
  1. 面板停靠在主窗里：把内容控件搬进一个 `QStackedWidget`，退回，再搬进；
  2. 先把面板设成浮动窗口，再搬进主窗的堆叠面板，再退回。
  每一步之后抓一帧，断言抓图不是整帧同一颜色。**抓图前不要调 `fitToBounds()`**，
  那会把相机复位，掩盖状态丢失；改为断言视口的相机参数在提升、退回前后不变。
  记下情形 2 的耗时，它走的是上下文重建（`seismic3dviewportwidget.cpp:99-118`），
  大体积数据会重新上传。无头平台下通过不算数，这条用例还要在 Windows 原生窗口下手动跑一遍。
  **情形 2 不过，三维地震在浮动状态下不提供提升，只交付停靠状态；两个都不过，三维地震保持面板。**
- [ ] **W1-2 三维入口改走文档类。** `bindSeismicViewCommands()` 里的三维入口
  （`src/ui/ribbonpanels.cpp:419-428`，不在冻结长度的 `buildRibbonPanels` 里）改为：
  体同步照旧，然后 `WorkspaceDockDocuments::open(this, m_seismic3dDock)`，
  再对视口 `fitToBounds()` 和 `update()`。显示并抬起面板的两行删掉。
  面板本身还在，用户仍能从窗口菜单把它当面板打开，和地图并排
- [ ] **W1-3 支持没有原宿主的文档。** 类里加 `registerDocument(name, create)`、
  `openDocument(name)`、`isDocumentOpen(name)`：创建、入堆叠面板、加标签，标签数据键加 `document`；
  关闭时从堆叠面板移除并销毁内容；创建失败发 `openFailed`，不加标签。
  补单元用例 `failedCreateLeavesNoTab`、`closingFreeDocumentDestroysContent`
- [ ] **W1-4 栅状图入口改走文档类，并且不给冻结函数加行。** `attachWellSection` 冻结在 419 行，
  入口的 36 行（`src/ui/paleomainwindow_wellsection.cpp:486-521`）就在它里面。做法：
  - 在这个文件里、`attachWellSection` 之前，加一个文件内的自由函数，把 `:494-500` 的参数组装
    和 `:509-517` 的两个连接搬进去；删掉 `:502-504` 的关闭即销毁、窗口标志和按屏幕限尺寸，以及 `:520` 的 `show()`；
  - `attachWellSection` 里只留：`fenceRequested` 接到 `m_workspaceDocuments->openDocument("fence")`，
    再用一条 `registerDocument("fence", …)` 登记工厂。工厂里调那个自由函数，
    赋值 `m_wellSectionFence`，接 `destroyed` 把指针置空（原 `:518-519`）。
  这样函数净减约 25 行。`m_wellSectionFence` 的四条同步路径（`:90`、`:133`、`:182-188`、`:356-357`）照旧。
  关工程时栅状图随 `closeAll()` 销毁
- [ ] **W1-5 `tests/tst_ui.cpp` 加三条用例**
  - `fenceTabReverseSyncReachesPanel`，**关键回归**：从面板入口打开栅状图，在栅状图里改深度域和井距，
    断言连井剖面主面板跟着变。那几个连接是从主窗口搬出去的，现有测试只验证栅状图自己发了信号；
  - `fenceClosesWithProject`：打开栅状图，关工程，断言标签消失、`m_wellSectionFence` 为空、再开工程不崩；
  - `restoredFenceFillsWhenWellsArrive`：井位在栅状图创建之后才到，断言栅状图最终显示井。
    这条不过，§6 里“栅状图由会话恢复”改为不恢复
- [ ] **W1-6 回归。** W0 的回归集，加 `tst_seismic_3dui`、`tst_m5_seismic3d_native`、
  `tst_m5_seismic3d_contract`、`tst_l2_seismic_display_contract`、`tst_m2_wellsection_display_contract`、
  `tst_wellsection_ui`
- [ ] **W1-7** 桌面验收、进度记录、PR，同 W0-5。桌面验收加：三维面板浮动时点功能区按钮

### 7.5 W2 会话恢复（增量 2）

- [ ] **W2-1 单元用例先行**，进 `tests/tst_workspacedocuments.cpp`：

  | 用例 | 断言 |
  |---|---|
  | `sessionRoundTripRestoresOrderAndActive` | 打开连井剖面、地震剖面，活动是地震剖面；`saveSession()`；`closeAll()`；`restoreSession()` 之后顺序和活动标签一致 |
  | `unknownDocumentIsSkipped` | 会话里有找不到的标识；其余文档照常恢复，返回值只数恢复成功的 |
  | `malformedSessionEntryIsSkipped` | 会话里夹着不是字典的条目、缺标识的条目；跳过，不中断 |
  | `unrestorableActiveLeavesDefault` | 活动文档恢复不了；保持默认，不崩溃 |
  | `restoreWithEmptyStripAddsMapFirst` | 标签条为空时恢复；先补出地图面，停靠文档成为标签 |
  | `restoreCallsPrepareBeforeOpening` | 恢复回调在每个文档打开前被调用一次，拿到它的标识 |
  | `viewSessionSettingsRoundTrip` | 用临时目录里的 INI 设置对象写一次、读一次，内容一致；空的工程路径不写 |
  | `sessionPrunedToRecentProjects` | 设置里有 12 个工程的会话；保存时只留列表里的 10 个 |
  | `emptySessionOpensNothing` | 会话是空的；恢复之后没有新增标签，返回 0 |

- [ ] **W2-2** 新建 `src/ui/workspacedockuments_session.{h,cpp}`，两个自由函数，设置对象由调用方传入：
  `QVariantList loadViewSession(QSettings &settings, const QString &projectPath)`、
  `void saveViewSession(QSettings &settings, const QString &projectPath, const QVariantList &session, const QStringList &recentProjects)`。
  登记到 `cmake/paleo-modules-ui.cmake`
- [ ] **W2-3 保存**，`src/ui/paleomainwindow_docks.cpp`：`saveWindowState()` 里加一次保存；
  关工程处理里 `closeAll()` 之前加一次保存
- [ ] **W2-4 恢复接在看板动作后面**（D6），改 `src/ui/paleomainwindow_attach_data.cpp:415-421`
  的延后回调，守卫条件不变，末尾加一行：

```cpp
    QTimer::singleShot(0, this, [this, dataPage, preview, session, page] {
      if (!m_projectSvc || m_projectSvc->sessionId() != session || m_projectSvc->projectPath().isEmpty()) return;
      if (preview->tabCount() == 0 && currentPage() == page) { // 保留显式导航。
        showPage(QStringLiteral("data"));
        preview->openProjectDashboard();
        dataPage->selectAsset(QStringLiteral("project_dashboard"));
      }
      restoreViewSession(session); // D6：看板动作之后，不论看板有没有开
    });
```

  `restoreViewSession()` 放在 `paleomainwindow_docks.cpp`，声明加进 `paleomainwindow.h`：

```cpp
void PaleoMainWindow::restoreViewSession(const QString &openedSession)
{
  if (!m_workspaceDocuments || !m_projectSvc) return;
  const QString path = m_projectSvc->projectPath();
  // 工程已经切走或关掉：什么都不做。
  if (m_projectSvc->sessionId() != openedSession || path.isEmpty()) return;
  QSettings s(QStringLiteral("paleo"), QStringLiteral("paleo"));
  const auto session = loadViewSession(s, path);
  // 地震类文档先做体同步，否则大体积数据不在，视口是空的。
  m_workspaceDocuments->restoreSession(session, [this](const QString &id) {
    if (id == QLatin1String("seismicSectionDock") || id == QLatin1String("seismic3dDock"))
      syncSeismicVolumeToDocks();
  });
}
```

  `restoreSession(session, prepare)` 的第二个参数在每个文档打开前调用一次。
- [ ] **W2-5 集成用例**：
  - `tests/tst_ui.cpp` 加四条：
    `openViewsRestoreAfterProjectReopen`（打开两个文档、关工程、重开，等事件循环走空后断言标签和活动标签）；
    `restoredDocumentStaysActiveWhileDashboardOpen`，**关键回归**（改了看板的回调）：
    工区看板打开了，恢复出的文档标签是当前标签；
    `restoreSkippedWhenProjectChangedBeforeItRan`，**关键回归**：看板的延后回调还没执行时工程已经关掉或切走，
    断言没有出现任何恢复的标签；
    `restored3dDocumentHasVolume`，回归：带大体积数据的工程重开后，三维文档里有体数据；
  - `tests/tst_shell_chrome.cpp` 加 `openViewsSurviveWindowClose`，**关键回归**（改了 `saveWindowState()`）：
    调 `saveWindowState()`，新建主窗、打开同一工程，断言标签恢复。写法照同文件里
    现有的 `saveWindowState()`、`restoreWindowState()` 往返用例；
  - `tests/tst_shell_projectlifecycle.cpp` 加两例：打开另一个工程时不带入上一个工程的标签；
    只读工程照常恢复，工程文件不被修改。
  工程路径用临时目录下的唯一路径，设置键按路径摘要分组，用例之间不串
- [ ] **W2-6** 回归加 `tst_shell_projectlifecycle`；桌面验收加“关工程再打开”“关窗口再启动”“打开后立刻切走”三条；PR

### 7.6 W3 入口收口（增量 3，先评估）

交付一份评估记录，写入 `docs/progress/`。评估回答四个问题：

1. **三维的 Agent 适配器把切标签当成隐藏。** `src/ui/agentseismic3ddisplayadapter.cpp:174-200`：
   视口每次 Hide 都还原 Agent 接管的状态、清空归属、换句柄。作为右侧面板时 Hide 很少发生；
   作为标签，每切一次标签就是一次 Hide。要不要让它区分“切到别的标签”和“真的隐藏”，怎么区分。
2. 其余三个显示适配器现在各自怎么判断“视图可见”，改成读文档类之后回执会不会变。
   文档类到这一步要有 `isVisible(dock)`：答“现在在屏幕上吗”，不只是“有没有标签”。
3. 对应的契约测试（`tst_i4_navigation_atoms`、`tst_k2_well_display_contract`、
   `tst_l2_seismic_display_contract`、`tst_m2_wellsection_display_contract`、`tst_m5_seismic3d_contract`）
   哪些要改。
4. 不改的话，维持现状的代价是什么。

实施时只改适配器内部，不改 Agent 工具声明和回执格式。

### 7.7 W4 数据预览并入（增量 4，V6 已决策：并入）

前置条件是决策 V6 明确为“并入”，并且先更新 `docs/PROJECT_AREA_PLAN.md` §4 和 DESIGN.md 的相应条款。
2026-12-05 决策 V6 为“并入”；详细方案见 `VIEW_DOCUMENT_TABS_W4_PLAN.md`（登记名 `preview:<页键>`、`data` 面消失、关闭否决钩子、看板与恢复先后）。本方案只定方向：

- 每个预览页登记为按文档的文档，标识是 `assetId`，由 `DataPreviewTabs` 现有的建页逻辑充当工厂。
- `data` 这一固定的面随之消失。
- 关闭标签前询问未保存的分层编辑，接到 `mayClose`。
- 会话恢复照旧接在看板动作后面（§2.5），届时看板和预览标签的先后要重新定。
- `src/ui/datapreview/datapreviewtabs.cpp` 现有 887 行，改动要在 1000 行以内。

### 7.8 工期量级

| 工作包 | 人工团队 | 有 AI 辅助 |
|---|---|---|
| 前置修复 | 1 天 | 1 小时 |
| W0 扩展现有类 | 1 周 | 2–3 个工作日 |
| W1 游离视图 | 1 周 | 2–4 个工作日 |
| W2 会话恢复 | 1 周 | 2–3 个工作日 |
| W3 入口收口 | 1–2 周 | 3–5 个工作日 |
| W4 数据预览并入 | 3–4 周 | 2–3 周 |

这是量级估计，不是承诺。W0 结束时按实际情况重估后面几包。

## 8. 测试与验收

W0 的回归集：

```bash
cmake --build <build> -j8
ctest --test-dir <build> --output-on-failure -R '^(tst_workspacedocuments|tst_ui|tst_shell_chrome|tst_dockmanager|tst_shortcuts_shell|tst_seismic_sectionui)$'
```

前置修复另跑 L2 的四个测试；增量 1 另跑 `tst_seismic_3dui`、`tst_m5_seismic3d_native`、
`tst_m5_seismic3d_contract`、`tst_l2_seismic_display_contract`、`tst_m2_wellsection_display_contract`、
`tst_wellsection_ui`；增量 2 另跑 `tst_shell_projectlifecycle`；增量 3 如实施，另跑
`tst_i4_navigation_atoms` 和 `tst_k2_well_display_contract`。Windows 下测试保持串行。

覆盖图（评审时逐条对的，★★★ 连边界和错误路径都测，★★ 只测正常路径）：

```
代码路径                                                 现在         本方案
W0（13 条）
  open 提升 / 重复打开 / 关闭回面板 / 地层对比页打开 / 数据页点回   ★★★ tst_ui:2960（5 条）
  菜单把面板调回                                              ★★★ tst_ui:3012
  地图标签不可关闭                                            ★★★ tst_ui:2832
  showSurface 地图在前                                        ★★  部分   单元 W0-3
  open 标签条为空退回显示面板                                            单元 W0-2
  关闭固定的面后重进页面再补出                                            单元 W0-2 + 集成 W0-4（关键回归）
  showSurface 没开工程                                                    单元 W0-3
  三向定位底部标签的接线                                                   集成 W0-4
  关闭最后一个标签回起始页                                                单元 W0-2
W1（6 条）
  三维停靠状态提升退回，相机不变                                          探针 W1-1
  三维从浮动窗口提升，上下文重建                                          探针 W1-1
  没有原宿主的文档创建成功、失败、关闭销毁                                单元 W1-3
  栅状图反向联动到主面板                                                  集成 W1-5（关键回归）
  关工程时栅状图销毁                                                      集成 W1-5
  重开后恢复栅状图，井位晚到也能填上                                      集成 W1-5
W2（14 条）
  保存顺序和活动文档 / 跳过无效和格式不对的条目                            单元 W2-1
  关工程先保存 / 切工程不串                                               集成 W2-5
  活动文档恢复不了 / 设置读写往返 / 只留 10 个工程                        单元 W2-1
  关窗口时保存                                                            集成 W2-5（关键回归）
  工程打开后立刻切走，恢复放弃                                            集成 W2-5（关键回归）
  看板照常开，恢复的标签在前                                              集成 W2-5（关键回归）
  恢复地震类文档前先做体同步                                              单元 W2-1 + 集成 W2-5
  标签条为空时恢复先补地图面                                              单元 W2-1
  会话为空时什么都不开                                                    单元 W2-1
  只读工程恢复且不写工程                                                  集成 W2-5
```

合计 33 条路径：现在有测试的 7 条，本方案补 26 条，其中 5 条标为关键回归。
回归的意思是现有行为被改动而现有测试没有覆盖：固定的面关闭后重新补出、栅状图反向联动、
关窗口时的会话保存、看板的延后回调、工程打开后立刻切走。

每批退出条件：

- 目标编译通过，上述测试通过；确认选中的测试确实跑了。
- §7.3 W0-5 列的源码闸门全部通过。基线只缩不涨；确因结构性增长要调整的，在基线头注写明归因。
- 桌面验收在 Windows 原生窗口下逐条走 §0.2 的成功条件，浅色、深色各一遍。
- 实际命令、结果和未覆盖项写入 `docs/progress/`。

可选：把 `tst_workspacedocuments` 加进 `tools/test-manifest-baseline.json` 的 `required_tests`，
以后它被误删时清单闸会报红。

最终完成定义：前置修复、增量 0–2 全部交付并通过验收；W3 有评估结论；W4 有明确决策。

## 9. 构建、登记与闸门

- 增量 0 不新增源文件，`cmake/paleo-modules-ui.cmake` 不动；增量 2 的会话源文件登记到那里（`:150` 之后），不用 glob。
- 新测试用 `add_paleo_test(tst_workspacedocuments LIBS paleo_ui)`，登记在 `cmake/extra-ux.cmake:92` 旁边。
- 主窗家族文件数不变，不需要改 `docs/UI_LAYER_PLAN.md` 的实测行。
- **规模闸**：`paleomainwindow.cpp` 不改；`paleomainwindow_docks.cpp` 净行数只减不增，
  超过 180 字符的行保持 1 条（基线 `long:1`）；
  `attachWorkflows`（395 行）和 `attachWellSection`（419 行）是冻结长度的函数，前者一行不加，后者只减不增；
  `workspacedockuments.cpp` 控制在 400 行以内；
  函数体不超过 200 行，单行不超过 180 个字符。
- **翻译**：文档类自己不含文案。其他文件如果新增 `tr()`，用 `tools/update_translations.sh`
  更新 `.ts` 并一起提交，否则 `check_ts_stale` 会红。
- **设置**：会话函数不自己构造 `QSettings`，由调用方传入。直接运行测试程序时没有注册表沙箱，
  单元测试必须用临时目录里的 INI 设置对象。
- 开 PR 或请求合入前，按 AGENTS.md 先 fetch 和 rebase，再重跑源码闸门；并行度不超过 8。
- 分支前缀 `codex/`，独立 worktree；只推工作分支和提 PR，不自行合并。

## 10. 风险与缓解

| 风险 | 影响 | 缓解 |
|---|---|---|
| W0 搬动主窗口逻辑引入回归 | 页面策略、专注模式、布局恢复出问题 | W0 不改可见行为，两个处理函数逐句对应；现有用例不改断言；每一步先写用例再搬 |
| 方案里的代码没编译过，照抄可能有小错 | 实施时多绕几步 | 每一步都是先写用例、看它失败、再写实现；编译或断言不对就以现有代码的行为为准 |
| 看板和恢复抢活动标签 | 重开工程后落点不对 | 恢复写进看板回调的末尾，不靠定时器先后；关键回归用例 |
| 工程打开后立刻切走，恢复照样执行 | 上一个工程的标签开进新工程 | 回调里的会话编号和工程路径校验；关键回归用例 |
| 恢复地震类文档时大体积数据没同步 | 三维视口是空的 | 恢复前先做体同步，和功能区入口一致；集成用例 |
| 三维从浮动窗口提升时重建图形资源，大体积数据卡几秒 | 用户点按钮后停顿 | 和今天“浮动再回停”的代价相同；探针记录耗时；不过就不提供浮动状态下的提升 |
| 三维的 Agent 适配器把切标签当成隐藏 | Agent 对三维视图的接管在每次切标签时结束 | 增量 3 的第一个评估问题；探针不再用 `fitToBounds()` 掩盖它 |
| 给 `attachWellSection` 加了行，规模闸变红 | 合入被挡 | 工厂函数体移到冻结函数之外，函数内只留登记，净减约 25 行 |
| 测试直接运行时读写真实注册表 | 开发者机器上的会话被测试清掉 | 会话函数接收设置对象，单元测试用 INI 文件；集成用例经 ctest 跑 |
| 栅状图入口搬动时漏掉反向联动 | 栅状图里改深度域或井距，主面板不跟 | 几个连接原样搬，逐条对照 `:509-519`；关键回归用例 |
| 栅状图从“跨工程保留、独立窗口”变成“随工程关闭、标签” | 习惯副屏并排的用户不适应 | D7 已接受；重开工程时由会话恢复；“拖出成窗口”是递延项 |
| 数据预览并入牵动数据页的既有裁定 | 行为变化超出预期 | 设为决策门槛，先改文档再动代码 |

## 11. 决策与待确认

### 11.1 决策

**工程评审中你已确认的（2026-12-05）：**

| # | 事项 | 结论 |
|---|---|---|
| D1 | W0 的结构 | 并入现有的 `WorkspaceDockDocuments`，不新建类 |
| D2 | 关工程时的栅状图 | 随文档一起关闭，重开工程时由会话恢复 |
| D3 | 会话恢复的回调 | 核对会话编号和工程路径，并补测试 |
| D4 | 三维探针 | 加浮动面板的情形，记录重建资源的耗时 |
| D6 | 看板和恢复谁在前 | 看板照常自动打开，恢复出的文档标签成为当前标签 |
| D7 | 栅状图失去独立窗口 | 进标签，接受；副屏并排留给“拖出成窗口”的递延项 |
| D8 | 地震剖面 Agent 适配器的疑点 | 作为前置修复单独做，先于 W0 |
| D9 | W0 的接口 | 不引入类型表；停靠文档按面板打开，登记名留给没有原宿主的文档 |

**评审提出、你没有作答的：**

- §4 末尾：`Host` 的三个回调要不要换成信号。正文保持回调写法。
- 要不要把三件事记进 `TODOS.md`：`WorkspaceDockDocuments` 改名、版面设计器进标签、
  标签拖拽分屏。这些都没有替你默认，`TODOS.md` 没有改动。

评审早先提的“查找写了三遍”和“接口里有当期用不到的成员”两条，被 D9 取代：
W0 不再有按类型的接口，查找逻辑回到原来的一处。

**写方案时按建议写入的：**

| # | 事项 | 本方案的取法 | 状态 |
|---|---|---|---|
| V1 | 标签粒度 | 有文档的按文档，一个文档一个标签；没有文档的单例 | 设计稿已规定，直接沿用 |
| V2 | 三维地震 | 进标签，以探针通过为前提；面板仍可从窗口菜单打开 | 评审 D4 确认了探针的做法，方向本身未单独确认 |
| V5 | 版面设计器 | 保持独立窗口，本方案不做 | 按建议写入，未逐项确认 |
| V6 | 数据预览页内标签 | 最后一个增量，并入之前先决策并改文档 | 已决策（2026-12-05）：并入；见 `VIEW_DOCUMENT_TABS_W4_PLAN.md` |
| V7 | “数据可视化”“地层对比”两个固定标签 | 保持现状：可关闭，地图不可关闭。V6 并入后“数据可视化”自然消失 | 按建议写入，未逐项确认 |
| V8 | Agent 适配器 | 先评估，再决定是否改读这个类 | 未决策 |

（V3 栅状图、V4 会话保存位置已由 D2、D7 和 D5 确认，不再单列。）

### 11.2 写方案和评审时已经核对的

读代码得出的结论，实施时不必重查：

1. **栅状图控件不依赖窗口身份。** `src/ui/wellsection/fencewidget.cpp` 里和窗口有关的只有
   一处 `setWindowTitle`（`:183`）。依赖窗口的是主窗口侧的入口。
2. **Agent 适配器的可见性判断各不相同。** 连井（`src/ui/agentwellsectiondisplayadapter.cpp:148`、`:190-191`）
   看内容面板，提升进中央标签后仍然正确。地震剖面看停靠面板，是前置修复的对象。
   三维（`src/ui/agentseismic3ddisplayadapter.cpp:174-200`）虽然也看内容面板，
   但每次 Hide 都会结束 Agent 的接管，是增量 3 的第一个评估问题。
3. **数据预览的页内标签现在没有任何恢复机制。** `src/ui/datapreview/datapreviewtabs.cpp` 不读写设置，
   `DocumentSession`（`src/workflow/documentsession.h`）管的是文档来源和关系，不是界面标签。
4. **大体积的三维体数据只在功能区入口同步**（`src/ui/ribbonpanels.cpp:420`、`:431`），
   所以会话恢复要自己先同步，不能指望“现成的数据就绪路径”。
5. **专注模式不连标签条的信号。** 所以 W0 搬动两个处理 lambda 不影响调用顺序。
6. **三维视口只在上层窗口变化时重建图形上下文。** 停靠状态下提升为标签，上层窗口不变；
   从浮动窗口提升才重建，视口已经处理（PW-098）。
7. **栅状图今天跨工程保留并自动改绑**（`src/ui/paleomainwindow_wellsection.cpp:90`、`:133`），
   所以“随工程关闭”是一个行为变化，不是现状。
8. **工程打开的同步处理器会切到数据页**（`src/ui/paleomainwindow.cpp:498`），
   所以恢复时标签条不是空的；§6 里的防御只是保险。

仍然要运行才能知道的只有三件：三维从浮动窗口提升的表现和耗时（W1 探针）；
地震剖面适配器的缺陷是否如读代码推断的那样（前置修复的复现用例）；
井位晚到时恢复出来的栅状图能不能填上（W1-5）。

### 11.3 递延项

- 版面设计器收进标签（V5）。
- 标签拖拽排序、拖出成独立窗口、分屏。拖出成窗口是栅状图并排用法的补救办法。
- 把文档类的快照提供给 Agent 的工作区简报。
- `WorkspaceDockDocuments` 改名：并入之后它管的不只是停靠面板来的文档，名字里的 Dock 不再准确。
  要不要记进 `TODOS.md` 你没有作答。

## 12. 实施记录

实现开始后，每批在本节追加：分支、提交、实际命令、编译、测试和门禁结果、未覆盖项和 PR 状态。

### 2026-12-05：前置修复与 W0

- 分支：`codex/view-document-tabs`（独立 worktree）。
- 前置修复：`950aa1ea`，新增提升剖面可见性红→绿用例；L2 contract/native/lifecycle 3/3 通过。L2 PI 仍被既有 `declaration_budget_exceeded` 阻塞。
- W0：`05cfe2ae`、`3c3ae993`、`1f846fd2`、`52305097`。
- `tst_workspacedocuments`、`tst_ui`、`tst_dockmanager`：3/3 通过。
- `tst_shortcuts_shell`、`tst_seismic_sectionui`：2/2 通过。
- W0 列出的 layering/qgis-spread/UI/file-budget/i18n/docs 闸门全部通过。
- `tst_shell_chrome::pagePolicyHidesLayerTreeOnDataOnly` 仍在既有基线失败点 `SEGFAULT`；原生桌面浅色/深色人工验收未执行。
- 详细命令与证据：`docs/progress/view-document-tabs-20261205.md`。

## GSTACK REVIEW REPORT

| Review | Trigger | Why | Runs | Status | Findings |
|---|---|---|---|---|---|
| CEO Review | `/plan-ceo-review` | 范围与策略 | 0 | — | — |
| Codex Review | `/codex review` | 独立第二意见 | 0 | — | 本机没有 Codex；外部意见由 Claude 子代理完成 |
| Eng Review | `/plan-eng-review` | 架构与测试（必需） | 1 | ISSUES_OPEN | 23 项：范围 1、架构 4、代码质量 3、测试缺口 16，其中 1 个关键缺口；另有外部意见 10 条 |
| Design Review | `/plan-design-review` | 界面与交互缺口 | 0 | — | — |
| DX Review | `/plan-devex-review` | 开发者体验缺口 | 0 | — | — |

- **范围缩小（Scope reduced）：** 初版要新建 `ViewDocumentRegistry` 类，超过复杂度闸。改为扩展现有的
  `WorkspaceDockDocuments`（D1）。W0 不引入类型表（D9）之后，改动面是 7 个文件，
  三处现有的 `WorkspaceDockDocuments::open` 调用一行不动。
- **已做的决策（Decisions made）：** D1 并入现有类；D2 栅状图随工程关闭、由会话恢复；
  D3 恢复回调核对会话编号和工程路径；D4 三维探针加浮动情形；D5 会话只留最近 10 个工程；
  D6 看板照常开，恢复的标签在前；D7 接受栅状图失去独立窗口；D8 地震剖面适配器现在单独修；
  D9 W0 不引入类型表。
- **不在范围内（NOT in scope）：** 版面设计器、底栏和右栏的工具面板、标签拖拽排序和分屏、
  Agent 回执格式变更、栅状图的独立窗口用法，理由见 §0.3。数据预览并入是最后一个增量，
  动手前要先决策（V6）。
- **已有的东西（What already exists）：** 停靠文档类和它的静态 `open()` 入口、两个标签条处理 lambda、
  `showPage()` 的标签段、按工程分组的设置键做法、最近工程列表、工区看板的延后动作、
  三维视口的上下文重建处理、两个现成的集成用例。逐项复用方式见 §1.4。
- **覆盖到的故障模式（Failure modes covered）：**
  - 看板和恢复抢当前标签：恢复写进看板回调的末尾，不靠定时器先后（D6）；关键回归用例。
  - 工程打开后立刻切走，恢复照样执行：回调核对会话编号和工程路径（D3）；关键回归用例。
  - 恢复地震类文档时大体积数据没同步：每个文档打开前先调一次准备回调（§6）。
  - 给冻结长度的 `attachWellSection` 加行：栅状图的工厂函数体移到函数之外，净减约 25 行。
  - 测试直接运行时写真实注册表：设置对象由调用方传入，单元测试用 INI 文件。
  - 栅状图入口搬动时漏掉反向联动：三个连接原样搬；关键回归用例。
  - 三维的 Agent 适配器把切标签当成隐藏：W3 的第一个评估问题；探针抓图前不再调 `fitToBounds()`。
  - 已提升的地震剖面被 Agent 报成隐藏：前置修复，先用用例复现（D8）。
  - 没覆盖到的：三维从浮动窗口提升的真实耗时，只有跑过探针才知道；数据预览并入之后看板和预览标签的先后，留给 W4。
- **并行（Parallelization）：** 前置修复和 W0 没有依赖，可以两个人同时做，但前置修复先合。
  W0、W1、W2 依次进行，它们改同一个类，用同一个 worktree。W3 的评估只读代码，可以和 W2 并行。
- **实施任务（Implementation Tasks）：** `~/.gstack/projects/WindWang2-paleo_workstation/tasks-eng-review-20261205-220252.jsonl`，
  7 项：P1 五项（前置修复、W0、W0 的测试、W1、W2），P2 一项（W2 的测试），P3 一项（W3 的评估记录）。
- **完成度摘要（Completion summary）：**
  - 第 0 步范围：缩小 1 处，新建类改成扩展现有类。
  - W1 已交付：三维停靠状态可提升，浮动状态按探针结论禁止提升；无原宿主文档 API、栅状图文档化、反向联动、关工程销毁和晚到井位测试已落地。
  - W2 已交付：按工程路径保存/恢复标签会话，最近 10 工程清理，关工程/关窗口保存，看板后恢复，地震体同步，切工程不串，只读工程不写文件。
  - W3 已评估（只读）：三维适配器把每次 Hide 当成真隐藏，切标签也撤销接管并换句柄；建议文档类补 `isVisible(dock)`，三个显示适配器按“文档仍打开”区分切标签与真隐藏，五个契约测试不用改。记录见 docs/progress/view-document-tabs-20261205.md。
  - W4 已交付：预览页按 preview:<页键> 进中央标签，data 固定面消失，关标签前问未保存 TOP，看板让位给会话恢复，预览文档随工程保存/恢复；契约测试与回执格式未动。记录见 docs/progress/view-document-tabs-20261205.md。
  - 架构：4 个问题，4 个已裁决（D2、D3、D4、D5）。
  - 代码质量：3 个问题。2 个被 D9 取代（查找重复、当期用不到的接口），1 个未裁决（`Host` 回调改信号）。
  - 测试：16 个缺口，全部写进方案。加上外部意见和裁决带来的路径，覆盖图最终 33 条：
    现有测试 7 条，方案补 26 条，其中 5 条标为关键回归。
  - 性能：0 个问题。唯一的未知数是三维从浮动窗口提升的重建耗时，由探针测量。
  - 关键缺口 1 个：会话恢复的回调没有工程校验，已由 D3 补上。
  - 外部意见：10 条，逐条核对后 6 条直接改进了正文，4 条成为 D6、D7、D8、D9。
  - TODOS：提议 4 条，1 条由 D8 定了（现在修），3 条未裁决；`TODOS.md` 没有改动。
  - 本轮未裁决合计 4 项，另有 5 项按建议写入的默认取法没有逐项确认，见文末。
- **Lake Score：** 一共提了 16 个问题，你作答 9 个，全部选了完整方案（9/9）。
  当时没有作答的是代码质量 3 条和 TODOS 4 条；其中 1 条后来由 D8 定了，2 条被 D9 取代，剩下 4 条未裁决。

**VERDICT:** eng review required。没有哪一项评审处于通过状态：工程评审有 4 项未裁决，
CEO 评审、设计评审、DX 评审和 Codex 评审都没有运行。

本轮未裁决的 4 项，另有 5 项默认取法没有逐项确认。它们不改变方案的走向：
`Host` 那一条只影响 W0 里的写法，三条 TODOS 提议只影响要不要往 `TODOS.md` 记三笔，
默认取法里 V2、V5、V7 影响的是 W1 以后的做法，V6、V8 是对应增量动手前的决策门槛。
你定了之后重跑 `/plan-eng-review`，它只核对这几项，不用重做评审。

**UNRESOLVED DECISIONS:**
- 代码质量第 6 条：`Host` 的三个回调（`currentPage`、`showPage`、`showStartup`）要不要换成信号。换成信号更贴合“视图只发信号不干活”，但主窗要连接的信号从一个变成两三个。正文按回调写。
- TODOS 提议，未裁决，`TODOS.md` 未改动：`WorkspaceDockDocuments` 并入之后名字里的 Dock 不再准确，要不要改名。
- TODOS 提议，未裁决，`TODOS.md` 未改动：版面设计器要不要收进标签（V5 现在是保持独立窗口）。
- TODOS 提议，未裁决，`TODOS.md` 未改动：标签拖拽排序、拖出成窗口、分屏。
- 按建议写入、未逐项确认的默认取法（§11.1）：V2 三维地震进标签、V5 版面设计器保持独立窗口、V7 两个固定标签保持可关闭；V6 数据预览并入、V8 Agent 适配器改读文档类是后续增量动手前的决策门槛。
- + 8 unresolved from prior reviews（都属于 `STRATIGRAPHY_WEB_REPRODUCTION_PLAN.md`，记录在那份方案自己的评审报告里）
