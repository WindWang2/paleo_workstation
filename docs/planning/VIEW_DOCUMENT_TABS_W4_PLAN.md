# 视图文档标签 W4：数据预览并入中央标签（详细方案）

日期：2026-12-05。父方案：`VIEW_DOCUMENT_TABS_PLAN.md` §7.7。基线：`codex/view-document-tabs`（W3 `3248b055`）。
决策 V6（2026-12-05）：**并入**。本文件是这一包的详细方案；实施按 TDD，小步提交。

## 1. 目标

- 每个预览页成为中央标签条上的一个文档，标识是页键（资料页就是 `assetId`），由 `DataPreviewTabs` 现有的建页逻辑充当工厂。
- 「数据可视化」固定面（`data`）消失；数据管理页只剩数据列表和中央文档。
- 关闭预览标签前询问未保存的 TOP 编辑，接到文档类的关闭否决钩子。
- 预览文档随工程保存与恢复，恢复仍接在看板延后动作之后。
- 不新增界面元素，不改 Agent 工具声明与回执格式。

## 2. 现状（行号以 `3248b055` 为准）

| 事实 | 位置 |
|---|---|
| `DataPreviewTabs` 自带 `QTabWidget`，页表 `m_pageOfAsset`；关标签走 `closeAssetTab(assetId, promptEdits)`，询问是 `WellCompositePanel::resolveUnsavedEdits()` | `src/ui/datapreview/datapreviewtabs.cpp:145-184`、`:453-498` |
| 工作区页（看板 `project_dashboard`、测区全景 `survey_area`、资料图谱）带 `paleo.workspacePage` 属性，关闭只摘标签、隐藏、收回自己名下，重开复用 | `datapreviewtabs.cpp:171-174`、`:433-440`、`:512` |
| 资料页关闭即销毁并释放服务侧缓存；关工程 `closeAllTabs()` 不再询问 | `datapreviewtabs.cpp:480-491`、`:500-525` |
| 标题由 `updateTabTitle` 写内标签，并经 `activePreviewCaptionChanged` 写到 `data` 面标签 | `datapreviewtabs.cpp:628-662`；`paleomainwindow_docks.cpp:398-401` |
| `showPage("data")` 补出固定面 `data`（“数据可视化”），堆叠面板切到索引 1，预览组件随页显隐 | `src/ui/paleomainwindow_pages.cpp:169-177`、`:203-207` |
| 文档类按 `dockDocument`/`document`/`surface` 三种 tabData 管理；关标签直接 `release`；无宿主文档关闭即销毁 | `src/ui/workspacedockdocuments.cpp:222-238`、`:273-297` |
| 会话只存文档标识，恢复时找不到工厂的条目静默跳过 | `workspacedockdocuments.cpp:124-166` |
| 工程打开的延后动作：没有预览标签且页面没变就开看板，然后恢复会话 | `src/ui/paleomainwindow_attach_data.cpp:405-427` |
| 井曲线视图的 `focused` 按内标签当前页算 | `datapreviewtabs_welldisplay.cpp:170` |
| 资料图谱经 `openWorkspace` 进预览，并把堆叠面板切到预览组件 | `paleomainwindow_attach_data.cpp:366-373` |
| 规模闸：`attachDataPage` 冻结 220 行不能加；`datapreviewtabs.cpp` 文件长度未冻结 | `tools/file-budget-baseline.txt:92` |

## 3. 裁决

| # | 裁决 |
|---|---|
| D1 | 预览文档的登记名是 `preview:<页键>`。资料页的页键就是 `assetId`；看板、测区全景、资料图谱用现有页键（`project_dashboard`、`survey_area`、`graph`）。前缀把预览和停靠面板对象名、`fence` 分开，宿主按前缀路由，不另建登记表。 |
| D2 | `DataPreviewTabs` 双模式：不接文档类时保持自带 `QTabWidget`（独立测试环境不变）；接了文档类后页进中央区，自带标签条不再用。主窗始终接。 |
| D3 | 文档类加四样东西：`adoptDocument(name, content, title, owned)` 把建好的控件登记为文档；`Host::openDocument(id)` 让未知标识由宿主开；`Host::mayClose(id)` 关标签前否决；`renameDocument` / `isDocumentVisible` / `currentSurface` / `count` 查询。 |
| D4 | 资料页归中央区所有，关闭即销毁，销毁时 `DataPreviewTabs` 做今天的清理（导航回执收口、释放服务侧缓存、视图代次作废）。工作区页不归中央区所有，关闭只摘标签并收回 `DataPreviewTabs` 名下隐藏，重开复用。 |
| D5 | 关闭询问：`onCloseRequested` 先问 `Host::mayClose(id)`，主窗把 `preview:` 交给 `DataPreviewTabs::mayCloseDocument(id)`，复用 `resolveUnsavedEdits()` 询问；被否决则标签保留。关工程走 `closeAll()`，不问（`maybeSaveProject` 已问）。 |
| D6 | 数据管理页没有固定面：`showPage("data")` 不再补“数据可视化”标签，中央区保持当前文档；当前是地层对比面或标签条为空时退回地图。预览文档被激活时切到数据管理页（数据列表随页出现）；停靠文档激活规则不变。 |
| D7 | 看板与恢复的先后：延后动作先恢复会话，恢复出 0 个文档且页面没变才开看板。看板本身是预览文档，在会话里，重开工程按会话恢复。 |
| D8 | 跨进程恢复：会话里的 `preview:` 标识经 `Host::openDocument` 回到 `DataPreviewTabs::openDocumentById`，按 `assetId` 重开到资产当前版本。不恢复上次手选的版本，记为已知限制。 |
| D9 | 行数：中央模式代码放新文件 `src/ui/datapreview/datapreviewtabs_documents.cpp`；`datapreviewtabs.cpp` 只做接缝，不超过 1000 行。不新增 `paleomainwindow_*.cpp`（文档漂移闸按通配符数文件）。接线放 `attachProjectDashboard`，`attachDataPage` 不动。 |

## 4. 设计

### 4.1 文档类（`WorkspaceDockDocuments`）

- `Document` 增加 `bool owned = true`。`release()`：`owned` 为真且无原宿主时销毁内容；为假时只从堆叠面板摘下并隐藏，并发 `documentClosed(name)`。
- `adoptDocument(name, content, title, owned)`：已有同名文档则激活；否则插入堆叠面板和标签条（tabData `document=name`），`content->setWindowTitle(title)`，设为当前。
- `openDocument(name)`：无工厂时调 `Host::openDocument(name)`，成功即返回真；仍失败才 `openFailed`。
- `restoreSession`：没有停靠面板也没有工厂的标识，只要宿主有 opener 就交给 `openDocument`。
- `onCloseRequested`：地图面不可关；先 `Host::mayClose(id)`，否决即返回；再 `release` + 删标签；空了就 `showStartup`。
- `onCurrentChanged`：`preview:` 文档切到 `data` 页；其余文档沿用今天规则。
- `renameDocument(name, title)`、`isDocumentVisible(name)`（当前标签的标识等于它）、`currentSurface()`、`count()`。

### 4.2 预览组件（`DataPreviewTabs`）

- `setWorkspaceDocuments(WorkspaceDockDocuments *)`；`static QString documentIdForAsset(key)`；`openDocumentById(id)`；`mayCloseDocument(id)`；`tabCount()` 在中央模式返回文档数。
- `openAsset`：中央模式下已有页 → `openDocument(id)`；新页 → 建页（现有代码）→ `adoptDocument(id, page, 标题, owned=true)` → 页 `destroyed` 时做清理。为该标识登记工厂，重建走同一条建页路径。
- `openWorkspace`/看板/测区全景：`adoptDocument(id, widget, title, owned=false)`，`documentClosed` 时收回自己名下隐藏。
- `updateTabTitle`：中央模式调 `renameDocument(id, 标题)`，`workspaceCaption` 属性照写。
- `wellDisplayPages().focused`、导航快照：中央模式按 `isDocumentVisible(id)`。
- 关工程：`closeAll()` 销毁资料页触发清理；`closeAllTabs()` 保持幂等。

### 4.3 主窗

- `showPage`：`data` 不再 `showSurface("data")`；按 D6 处理；堆叠面板索引只在 `correlation`/画布页显式设置，`data` 页交给文档类。
- 延后回调：先 `restoreViewSession`，返回 0 才开看板（D7）。
- 资料图谱入口：`openWorkspace` 后不再 `setCurrentWidget(m_previewTabs)`，改为 `showPage("data")` 让文档成为当前。
- 宿主回调：`openDocument` 路由 `preview:`；`mayClose` 路由 `preview:`；其余标识返回默认。

## 5. TDD 步骤

| 步 | 红 | 绿 | 提交 |
|---|---|---|---|
| W4-1 | `tst_workspacedocuments`：`adoptDocumentActivatesAndClosesOnce`、`mayCloseVetoKeepsTab`、`openDocumentFallsBackToHostOpener`、`restoreSessionUsesHostOpener`、`renameAndVisibilityQueries`、`unownedDocumentIsHiddenNotDeleted` | 文档类四样扩展 | `feat(ui): let workspace documents adopt pages, veto closes and defer to host` |
| W4-2 | `tst_datapreview`（或新 `tst_datapreview_documents`）：`assetPageBecomesCentralDocument`、`closingPreviewWithUnsavedTopIsVetoed`、`titleRenameReachesCentralTab`、`workspacePageIsReusedNotDeleted`、`focusedFollowsDocumentVisibility` | `datapreviewtabs_documents.cpp` + 接缝 | `feat(ui): host data preview pages as workspace documents` |
| W4-3 | `tst_ui`：`dataPageHasNoFixedTab`、`previewDocumentActivationSwitchesToDataPage`、`dashboardOpensOnlyWhenNothingRestored`、`enteringDataPageKeepsCurrentDocument`；改 `closedDataTabReturnsWhenReenteringDataPage` | `showPage`、延后回调、图谱入口 | `feat(ui): drop the data surface for central preview documents` |
| W4-4 | `tst_ui`/`tst_shell_projectlifecycle`：`restoredPreviewDocumentReopens`、`switchingProjectDropsPreviewDocuments`、`readOnlyProjectRestoresPreviewsWithoutTouchingProjectFile` | 会话走 opener | `test(ui): cover preview documents in per-project sessions` |
| W4-5 | 回归与闸门 | 见 §6 | — |
| W4-6 | 记录 | 进度文档、父方案摘要 | `docs(ui): record view document tabs W4 delivery` |

## 6. 回归与闸门

- 回归集：W1 集（`tst_workspacedocuments|tst_ui|tst_dockmanager|tst_shortcuts_shell|tst_seismic_sectionui|tst_seismic_3dui|tst_m5_seismic3d_native|tst_m5_seismic3d_contract|tst_l2_seismic_display_contract|tst_m2_wellsection_display_contract|tst_wellsection_ui`）+ `tst_datapreview`、`tst_shell_projectlifecycle`、`tst_shell_chrome`、`tst_l2_seismic_display_lifecycle`、`tst_k2_well_display_views`、`tst_i4_navigation_atoms`。
- 源码闸门：layering 族、qgis_spread、ui_invariants、ui_size、ui_tokens、file_budget、i18n、ts_stale、docs_drift、transitive（QGIS 头路径）。
- 行数：`datapreviewtabs.cpp` ≤ 1000（目标不超过 887+30）；新文件登记到 `cmake/paleo-modules-ui.cmake`；`attachDataPage` 不动。
- 桌面验收（原生 Windows）：数据管理页选资产出中央标签；带未保存 TOP 的井道图关标签弹询问、取消则标签保留；切到编图页再点预览标签回数据管理页；关工程重开恢复预览；切工程不串；看板在无会话时打开、有会话时按会话。

## 7. 风险

| 风险 | 对策 |
|---|---|
| `showPage` 与标签 `currentChanged` 互相触发 | `showSurface` 已屏蔽标签信号；`onCurrentChanged` 只在页面确实不同才调 `showPage` |
| `release()` 在 `tabCloseRequested` 栈内销毁页面 | 沿用今天 `closeAssetTab` 的做法：先摘出父子树再 `deleteLater` |
| 资料图谱页归 `DataPage` 所有，不能被文档类销毁 | 工作区页 `owned=false`，关闭只摘标签 |
| `tst_shell_chrome::pagePolicyHidesLayerTreeOnDataOnly` 既有 SEGFAULT | 记为基线，不混入本包；只跑新增用例并如实记录 |
| 数据页不再有固定面后，无工程时进入数据管理页中央区为空 | 启动页仍盖在中央区（`m_centerStack` 索引 0），与今天一致 |
