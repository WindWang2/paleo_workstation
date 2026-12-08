# UI-IA 左栏数据主导航收敛 RFC（详案原「U3 左栏收敛」）

- 状态：**RFC（只文档）**。本文件不改源码、不改测试、不改 CMake；落地另开 PR，方案与时机需用户拍板。
- 进展（2026-12-08）：近程 **方案 A 已由 [#1196](https://github.com/WindWang2/paleo_workstation/pull/1196) 落地**（N2 提示文案 + N3 对账测试；PR 开放中，尚未合入 master）。**近程方案 A 关闭**；方案 B/C 仍按原计划待拍板，本轮不动。详见 §10。
- 取证基线：`origin/master` `9ffd714c`（#1177 合入后）。U0/E11、U2、命令路由的事实取自开放 PR [#1183](https://github.com/WindWang2/paleo_workstation/pull/1183)、[#1185](https://github.com/WindWang2/paleo_workstation/pull/1185)、[#1191](https://github.com/WindWang2/paleo_workstation/pull/1191)（均为未合并分支）。
- 范围来源：近程详案 §4.5.3「U3 — 左栏收敛设计」（仓外 2026-12-08 方案文档）：「目标心智：左边『数据/井震列表』单一主导航；图层树降为地图情境工具」「先出设计 RFC（可放 `docs/planning/`）→ 再小 PR 改 data 页默认」。

> **编号说明**：详案 §4.5.3 把「左栏收敛」编号为 **U3**；swarm 派工把 **UI-IA U3** 给了「命令 → 中央面/文档路由登记」（#1191），#1191 也写明「左栏收敛未在本 PR 处理，仍待单独 RFC」。为避免同号两义，本 RFC 不再使用 U3，统一称 **「左栏收敛」**（详案原 U3）。与 #1191 的分工：#1191 登记的是**命令把中央切到哪个面/文档**；本 RFC 讨论的是**左侧两个 dock 谁是主导航、何时出现**，两者都不改中央标签模型。

## 0. 一句话结论

左侧现在有两个独立 dock——**「数据列表」`dataListDock`** 与 **「图层」`layerTreeDock`**，由**页面语义**（`showPage` 的 `pageId`）二选一：数据管理页只亮数据列表，其余画布页只亮图层树，地层对比页与起始页全收起。两者在页策略下**不会同时出现**，所以「双导航」不是左右并排的视觉重复，而是**心智上有两个“左边”**：用户在不同工作流页看到的左栏内容、标题、搜索框都不同，且文档条「导航」按钮按页面而不是按中央文档挑选 dock。

建议近程走 **方案 A「不改行为，先把入口说清」**（**已由 [#1196](https://github.com/WindWang2/paleo_workstation/pull/1196) 落地，近程关闭**）：文档条「导航」按钮的提示写明当前会开/收哪一个左栏；两个 dock 标题维持不变。中期候选 **方案 B「同一左栏、两个页签（资料 | 图层）」**，需要先验证 QGIS 图层树与数据列表在同一 dock 内的尺寸/意愿交互。详案的**大胆假设（方案 C：数据列表为唯一默认左栏，图层树仅在 QGIS 面需要时浮出）**与设计稿「左侧：地图显示可收起的图层树」相抵触，**近程不采纳**，列为待拍板。

## 1. 现状

### 1.1 两个左 dock

| 项 | 数据列表 `dataListDock` | 图层 `layerTreeDock`（成员 `m_leftDock`） |
| --- | --- | --- |
| 标题 | 「数据列表」（`src/ui/paleomainwindow_docks.cpp:392`） | 「图层」（`src/ui/paleomainwindow_docks.cpp:491`，`buildLayerTreeDock`） |
| 停靠区 | `LeftDockWidgetArea`（`:399`），未与图层 dock tabify | `LeftDockWidgetArea`（`:567`） |
| 内容 | `DataPage` 本体挂进 `m_dataListHost`（`src/ui/paleomainwindow_attach.cpp:528`）；内含 `DataListPanel` | `LayerTreePanel`（原生 `QgsLayerTreeView` + 工具条） |
| 组织方式 | 树形 / 列表两种视图（`treeViewButton` / `listViewButton`，`src/ui/pages/datalist.cpp:140-148`）；树的顶层分支：测井（按井）、地震（Inline / Crossline 剖面）、成果图件、计划井、不确定性集合、标签、辅助资料 | QGIS 图层树：组 / 图层、勾选显隐、绘制顺序（上移 / 下移 / 置顶）；按页面应用的图层档案由 `QgisLayerProfileService` 在切页时重放 |
| 搜索 | 搜索框占位「搜索名称、类型、关联井」（`datalist.cpp:176`）；`Ctrl+F` 聚焦（`data.list.focusSearch`，`src/ui/shortcuts/shortcutcatalog.cpp:224`）；类型筛选、过滤器预设收在「选项」 | 工具条筛选框「筛选图层…」（`src/ui/layers/layertreepanel.cpp:318-320`），只匹配图层标题/名称/id |
| 激活语义 | 激活资产 → `DataPage::assetActivated` → `DataPreviewTabs::openAsset` 打开**中央预览文档**（#1191 非命令入口表） | 勾选 = 改可见性；选中 = 设当前图层；右键：属性…、属性表、资料关联 / 成果追溯、复制图层、样式导入导出、在新页打开所属编图页等 |
| 数据来源 | 工区资料目录（Catalog） | `QgsProject` 图层树 |

两者有交叉入口：图层右键「资料关联 / 成果追溯」→ `graphRequested` → `openDataGraph` 打开中央预览文档「资料图谱」；数据列表右键「查看资料关联图谱」走同类路径。它们**不是同一棵树的两种视图**，一个是资料目录，一个是地图绘制栈。

### 1.2 第三个全局搜索：Ctrl+K 定位器

Ctrl+K 定位器（`src/ui/paleomainwindow_attach_shell.cpp:154-195`）注册了 **井**（`WellLocatorFilter`）、**层位**（`HorizonLocatorFilter`）、**命令**（`CommandLocatorFilter`）三类过滤器；设计稿 §二也写「命令搜索沿用 Ctrl+K」。因此用户找东西时实际有**三个搜索面**：数据列表搜索、图层树筛选、Ctrl+K 定位器，各自覆盖范围不同（资料目录 / 地图图层 / 井·层位·命令）。

### 1.3 页策略：谁在什么时候出现在左边

`applyPageDockPolicy`（`src/ui/paleomainwindow_pages.cpp:61`）：

```cpp
s.dataList->setProgrammaticVisible(pageId == QLatin1String("data") &&
                                   s.dataList->userWantsVisible() && !s.previewMaximized);
if (pageId == QLatin1String("data")) { if (s.left) s.left->setProgrammaticVisible(false); ... }
else { if (s.left && s.left->userWantsVisible()) s.left->setProgrammaticVisible(true); ... }
```

| 页面语义 `pageId` | 左：数据列表 | 左：图层 | 备注 |
| --- | --- | --- | --- |
| `data` 数据管理 | 显示（尊重用户意愿） | **隐藏** | 代码注释：「数据页面纯三栏布局（数据导航树 \| 预览可视化 \| 属性面板）」（`:70`） |
| `predict` / `constraint` / `compose` / `validate` | **隐藏** | 显示（尊重用户意愿） | 画布页 |
| `correlation` 地层对比 | 隐藏 | 隐藏 | `hideAllDocksForCorrelation`（`:107`）收起全部停靠（AI Agent 除外）；离开时 `restoreCorrelationDocks`（`:122`）按意愿恢复 |
| 起始页 | 隐藏 | 隐藏 | `showStartup`（`:280-293`） |

其它遮蔽：

- **最大化预览**：只收起左侧数据列表与右栏（`paleomainwindow_docks.cpp:416-439`；U0/E11 表）。
- **专注（F8）**：收起所有可见停靠面板。
- **用户意愿与程序化显隐分离**：`PaleoDockWidget::setVisible` 只有非程序化调用才记 `userWantsVisible`；程序化隐藏不会把用户意愿改成「不要」。测试已钉住：`tst_shell_chrome::pagePolicyHidesLayerTreeOnDataOnly`、`exitOnDataPageDoesNotPinLayerTreeHidden`、`resetLayoutOnDataPageKeepsPagePolicy`、`userHiddenLayerTreeStaysHiddenAcrossSessions`、`userHiddenPanelDuringCorrelationStaysHidden`、`repeatedPageCyclingKeepsDockPolicy`（「图层树只在数据页/地层对比页隐藏，数据列表只在数据页显示」），以及 `tst_ui::dataNavigationIsManagedDock`（数据列表是受管 dock，出现在「布局与面板」菜单）。

### 1.4 入口

| 入口 | 行为 | 问题 |
| --- | --- | --- |
| 中央文档条「导航」按钮 `workspaceNavigationButton`（`src/ui/workspacefocus.cpp:57`） | `toggleDock(currentPage() == "data" ? "dataListDock" : "layerTreeDock")`（`:72-73`） | 提示写「显示或收起**当前文档**的导航栏」（`:61`），实际按**页面语义**挑选，不看中央当前文档。**此提示已由 [#1196](https://github.com/WindWang2/paleo_workstation/pull/1196) 改为按页面写明左侧『数据列表』/『图层』，见 §10** |
| 「布局」按钮 → 「布局与面板」菜单（`src/ui/paleodockmanager.cpp:234`、`:271`） | 逐个列出所有 dock 的 `toggleViewAction`，含「数据列表」「图层」；「移动面板」可把任一 dock 停到任一侧或浮动 | 两个左 dock 同时列出，用户可手动把两者同时打开（页策略只在切页时重算） |
| 右栏 Ribbon「参数」钮 | 右 dock 的 `toggleViewAction` | 与左栏无关 |

### 1.5 页面语义 vs 中央文档：左栏跟随哪一个

W4 后中央标签条同时承载面（「QGIS 视图」「地层对比」）、停靠文档（连井剖面、地震剖面、三维地震）和预览文档（`preview:*`）。激活标签时 `WorkspaceDockDocuments` 会顺带调页面（`src/ui/workspacedockdocuments.cpp:415-430`）：

> 「预览文档属于数据管理页；停靠文档属于画布页。」预览 → 若不在 `data` 则 `showPage("data")`；停靠文档 → 若在 `correlation`/`data`/`startup` 则 `showPage("compose")`。

所以左栏实际跟随的是**文档所属的页面族**：

| 中央当前内容 | 页面语义 | 左栏 |
| --- | --- | --- |
| 预览文档（井道图、测线、图像、GeoJSON、图件、工区看板、资料图谱…） | `data` | 数据列表 |
| 「QGIS 视图」面 | `predict` / `constraint` / `compose` / `validate`（或 `data` 退回地图时） | `data` 时数据列表；其余图层 |
| 停靠文档（连井剖面、地震剖面、三维地震）提升为中央标签 | 画布页 | 图层 |
| 「地层对比」面 | `correlation` | 无 |

**差距**：在数据管理页、中央却显示「QGIS 视图」面（标签条为空或退回地图）时，左边仍是数据列表而不是图层树；在画布页提升连井/地震文档时，左边是图层树，尽管该文档不是地图。设计稿的说法是「地图显示可收起的图层树，**数据文档**显示资料列表」（`docs/designs/WORKSPACE_FIRST_UI_PLAN.md` §二 左侧行）——设计稿按**中央文档类型**描述，实现按**页面语义**执行，两者大体一致但不等价。

## 2. 目标心智：左边 = 单一「数据/井震」主导航

详案：「左边『数据/井震列表』单一主导航；图层树降为地图情境工具或可发现面板。」

拆成三条可检验的心智：

1. **左边回答「工区里有什么资料」**：井、曲线、地震体/剖面、层位、成果图件、辅助资料——对应数据列表的顶层分支。打开一份资料 = 激活中央文档。
2. **图层树回答「地图上画了什么、怎么叠」**：显隐、顺序、分组、样式——是**地图的情境工具**，只在中央是地图（「QGIS 视图」面）时有意义。
3. **找东西只有一个首选入口**：左栏搜索负责资料目录；Ctrl+K 负责命令 + 井/层位定位。图层树筛选只筛地图图层。

这与设计稿并不矛盾：设计稿允许「地图显示图层树」，只是要求左侧**优先呈现当前层段的图件、版本和显隐**。真正的分歧在详案的大胆假设——「dataList 成为唯一默认左栏，图层树仅在 QGIS 面需要时浮出」：若理解为「地图上也不默认显示图层树」，就与设计稿冲突；若理解为「数据列表是主，图层树在地图情境下作为同一左栏的第二个页签/面板出现」，则两者相容。本 RFC 取后一种理解。

## 3. 方案对比

| 方案 | 做法 | 优点 | 代价 / 风险 | 近程 |
| --- | --- | --- | --- | --- |
| **A 入口说清**（推荐近程） | 不改显隐策略；文档条「导航」按钮提示改为按当前左栏写明「显示或收起左侧『数据列表』/『图层』」；在 DESIGN / 本 RFC 写清两个左 dock 的分工 | 零行为风险；不动 `userWantsVisible` 与布局恢复；测试全保留 | 只解决「说不清」，不解决「两个左边」 | ✅ 已由 [#1196](https://github.com/WindWang2/paleo_workstation/pull/1196) 落地，近程关闭 |
| **B 同一左栏两页签** | 把 `dataListDock` 与 `layerTreeDock` 在左侧 tabify 成一个 dock 组，页签「资料」「图层」；默认页签按页面语义选（`data` → 资料；画布页 → 图层）；用户可手点切换 | 左侧只有一个“槽”，宽度不叠加；图层树仍一键可达；符合「数据主导航 + 地图情境工具」 | 需验证：tabify 后 `userWantsVisible` 与布局保存/恢复、专注/最大化遮蔽、地层对比收起恢复、页策略在切页时是否抢页签；QGIS 图层树尺寸提示（`dockScrollHost` 对两个导航 dock 用 `spacingLg*9`） | 中期候选，先 spike |
| **C 数据列表唯一默认**（详案大胆假设） | 所有非地层对比页默认左栏 = 数据列表；图层树默认收起，仅用户显式打开或仅 QGIS 面 | 心智最单一 | 与设计稿「地图显示可收起的图层树」冲突；编图/预测页用户常用图层显隐与顺序；需改 `repeatedPageCyclingKeepsDockPolicy` 等多个测试；旧布局恢复意愿 | ❌ 近程不做，待拍板 |
| D 合并为一棵树 | 数据目录与图层树合并成同一棵树（资料节点下挂图层） | 物理上一个导航 | 数据模型不同（Catalog 资产/版本 vs `QgsProject` 图层），工作量大，牵动拖放/右键/档案 | ❌ 不做 |

## 4. 近程可做 / 不做

### 可做（小切片，文档或文案级）

| # | 切片 | 内容 | 风险 |
| --- | --- | --- | --- |
| N1 | 本 RFC | 现状 / 目标心智 / 方案 / 与 U2 关系 | 无 |
| N2 | 「导航」按钮提示对齐 | `workspaceNavigationButton` 提示按当前页面语义写成「显示或收起左侧『数据列表』」或「显示或收起左侧『图层』」，不再笼统说「当前文档的导航栏」；同步翻译 | 低：只改 tooltip。**已由 [#1196](https://github.com/WindWang2/paleo_workstation/pull/1196) 落地** |
| N3 | 页策略对账测试补一条（可选） | 在 `tst_shell_chrome` 补：文档条「导航」在 `data` 页切的是 `dataListDock`、在画布页切的是 `layerTreeDock` | 低。**已由 [#1196](https://github.com/WindWang2/paleo_workstation/pull/1196) 落地**（`navigationButtonTipNamesLeftDockForPage`） |
| N4 | 方案 B spike（中期前置） | 只在分支验证左侧 tabify 两个 dock 的布局保存/恢复与意愿，不提 PR 合并 | 中 |

### 不做（近程）

- 不改 `applyPageDockPolicy` 的显隐规则、不改 `userWantsVisible` 语义、不改布局保存/恢复格式。
- 不把图层树从地图页默认移除（方案 C）。
- 不合并数据列表与图层树的数据模型或右键菜单（方案 D）。
- 不统一三个搜索面（数据列表搜索 / 图层树筛选 / Ctrl+K），只在文档里写清各自范围。
- 不改地层对比页收起全部停靠的策略、不改最大化预览 / 专注的遮蔽范围。
- 不改中央标签模型（空条 promote 契约、对比面 vs 可关文档 = 详案 U4，另议）。
- 不改 cmake / 构建分包（C2a / E7 / E8 另线）。

## 5. 与 U2 右栏「选中上下文」的关系

U2（[#1185](https://github.com/WindWang2/paleo_workstation/pull/1185)）把右栏入口说清为「选中上下文」：点选图斑 → 右栏先回答「选中了什么、依据是什么、下一步能做什么」；文档条「属性」改为「选中」。

分工：

| 位置 | 回答的问题 | 选择来源 |
| --- | --- | --- |
| 左栏（本 RFC） | 「工区里有什么、我要打开哪份资料 / 看哪层」 | 导航树节点（资料 / 图层） |
| 中央 | 「我正在看什么」 | 中央文档 / 面 |
| 右栏（U2） | 「当前选中的对象是什么、依据、下一步」 | 地图点选（图斑）、预览详情 |

原则：

1. **左栏导航节点的选中 ≠ 右栏的「选中上下文」**。左栏单击节点只定位对象或查看属性（设计稿左侧行：「选中树节点只定位对象或查看属性」）；右栏检查器以地图点选为源。近程不把左栏节点选中接入 U2 检查器。
2. 数据管理页右栏是「数据属性」（`pageDockTitles()` 第 0 项），承载预览详情（`previewDetailsHost`）与实体视图段（`entityViewSection`），与左栏数据列表同属资料目录视角；U2 的编图检查器在画布页。左栏收敛不应改动右栏栈。
3. 文档条两个按钮成对：左「导航」↔ 左栏；右「选中」↔ 右栏。N2 只改「导航」提示，不动 U2 的「选中」。
4. U2 缺口「非图斑选中」（井点、断层、普通矢量要素）若将来扩展，应先定「左栏选中的井/图层是否算选中对象」，这是左栏收敛与 U2 的唯一交叉点，列为待拍板。

## 6. 建议 PR 切片

| 序 | PR | 类型 | 依赖 |
| --- | --- | --- | --- |
| 0 | 本 RFC：`docs(ui): 左栏数据主导航收敛 RFC` | 文档 | — |
| 1 | N2 「导航」按钮提示对齐（+ N3 测试，可选） | 文案 / 测试 | 本 RFC 认可方案 A。**已开 [#1196](https://github.com/WindWang2/paleo_workstation/pull/1196)** |
| 2 | N4 方案 B spike：左侧 tabify 两 dock 的布局 / 意愿验证 | 实验分支，不合并 | 用户认可方案 B 方向 |
| 3 | 方案 B 落地（若 spike 通过）或维持现状 | UX | 用户拍板 |

## 7. 验收口径（落地 PR 用，本 RFC 不执行）

- 既有左栏测试保持绿：`tst_shell_chrome` 中 `pagePolicyHidesLayerTreeOnDataOnly`、`exitOnDataPageDoesNotPinLayerTreeHidden`、`resetLayoutOnDataPageKeepsPagePolicy`、`userHiddenLayerTreeStaysHiddenAcrossSessions`、`userHiddenPanelDuringCorrelationStaysHidden`、`repeatedPageCyclingKeepsDockPolicy`；`tst_ui::dataNavigationIsManagedDock`。
- 用户主动收起的左栏，跨切页、跨会话、地层对比进出后都不被程序化拉回。
- Windows 本机人工走查：数据管理页 / 编图页 / 地层对比页各看一次左侧；点文档条「导航」确认开/收的是预期左栏。盒子无 GUI，本 RFC 未做。

## 8. 待拍板

1. ~~近程是否只做方案 A（入口说清），还是直接开方案 B spike？~~ 方案 A 已由 [#1196](https://github.com/WindWang2/paleo_workstation/pull/1196) 落地，近程关闭。剩下的是：方案 B 是否开 spike（N4）？
2. 详案大胆假设（方案 C：数据列表唯一默认左栏）是否放弃？本 RFC 建议放弃其「地图上也不默认显示图层树」的读法，保留「数据列表为主、图层树为地图情境工具」的读法。
3. 左栏跟随的是**页面语义**（现状）还是**中央文档类型**（设计稿左侧行的字面意思）？若改为按中央文档，需要让左栏监听 `WorkspaceDockDocuments::currentChanged`，属于中期改动。
4. 左栏选中的井 / 图层，将来是否进入 U2 右栏「选中上下文」？

## 9. 取证索引

- 数据列表 dock：`src/ui/paleomainwindow_docks.cpp:391-399`；`DataPage` 挂载：`src/ui/paleomainwindow_attach.cpp:526-549`
- 图层 dock：`src/ui/paleomainwindow_docks.cpp:488-567`
- 页策略：`src/ui/paleomainwindow_pages.cpp:61-95`、`:107-118`、`:218-227`、`:280-293`
- 文档条「导航」：`src/ui/workspacefocus.cpp:57-75`
- 中央标签激活 → 页面：`src/ui/workspacedockdocuments.cpp:415-430`
- 布局菜单：`src/ui/paleodockmanager.cpp:234`、`:266-271`
- 测试：`tests/tst_shell_chrome.cpp:363-556`、`tests/tst_ui.cpp:1103`
- 设计稿：`docs/designs/WORKSPACE_FIRST_UI_PLAN.md` §二 左侧行、§四 01 数据管理行

## 10. 方案 A 落地对账（[#1196](https://github.com/WindWang2/paleo_workstation/pull/1196)）

[#1196](https://github.com/WindWang2/paleo_workstation/pull/1196)（分支 `ui/left-nav-plan-a-tooltip-20261208`，基于 `origin/master` `9ffd714c`，独立于本 RFC 分支）落地了 §4 的 **N2 + N3**，即近程 **方案 A「不改行为，先把入口说清」**。**近程方案 A 就此关闭**；方案 B（N4 spike）与方案 C 仍待 §8 拍板，本轮不动。

| 切片 | #1196 的做法 | 结论 |
| --- | --- | --- |
| N2 提示对齐 | `src/ui/workspacefocus.cpp` 新增 `navigationTargetsDataList()`（`currentPage() == "data"`），提示与点击共用这一个判断：数据管理页「显示或收起左侧『数据列表』」，其余页面语义「显示或收起左侧『图层』」（该分支 `:152-164`）。悬停 / 键盘聚焦到「导航」时刷新提示（事件过滤，`:109-113`）。`translations/paleo_zh_CN.ts`、`translations/paleo_en.ts` 删旧串「显示或收起当前文档的导航栏」，加两条新串（英文 `Show or hide the left “Data list”` / `Show or hide the left “Layers”`） | 与 §4 N2 一致 |
| N3 对账测试 | `tests/tst_shell_chrome.cpp` 新增 `navigationButtonTipNamesLeftDockForPage`（该分支 `:562`）：`data` 页提示为数据列表文案且点击只翻转 `dataListDock`；`predict` / `compose` / `correlation` 提示为图层文案；`predict` 页点击只翻转 `layerTreeDock`；回到 `data` 页提示复原 | 与 §4 N3 一致，且同时核对了提示与点击目标 |
| 行为不变 | 点击分支只把内联三元换成 `navigationTargetsDataList()`，逻辑等价；不改 `applyPageDockPolicy`、dock 标题、`userWantsVisible`、布局保存/恢复 | 符合 §4「不做」 |

#1196 自述验证（盒子 Linux，RelWithDebInfo）：`tst_shell_chrome`、`l10n`、`check_ts_stale` 3/3 通过；新用例单独 PASS；`tools/sync_en_ts_skeleton.py --check` zh=en=13049。Windows 本机人工走查未做（§7 第三项仍待）。

仍存在的边界（#1196 已知，不改）：

- 地层对比页 / 起始页按页策略两个左 dock 都收起，但「导航」点击仍切换 `layerTreeDock`；提示写「左侧『图层』」，与点击目标一致，与页策略的「全收起」不一致。这是现状行为，留给方案 B / §8 第 3 条一起考虑。
- 提示已弹出期间切页，已弹出的提示不刷新；下次悬停会刷新。

§1、§1.4 的现状描述仍以取证基线 `9ffd714c` 为准，未回写；#1196 合入 master 后再把 §1.4 的旧提示行改为新文案。
