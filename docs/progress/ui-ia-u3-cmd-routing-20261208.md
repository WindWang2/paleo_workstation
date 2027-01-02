# UI-IA U3：命令 → 中央「面 / 文档」路由登记（2026-12-08）

基线 `origin/master` @ `9ffd714c`。本记录把 **Ribbon / CommandSpec / Ctrl+K / 文件菜单** 上登记的命令，逐条对到它触发后中央标签条上的**面**或**文档**，形成可维护登记；并用一个窄静态检查钉住「CommandSpec 新增命令必须补登记」。不改行为、不改空条 promote 契约、不把属性表 / 底栏工具搬进中央、不改 cmake。

> 编号说明：近程详案 §4.5.3 把「U3」写作「左栏收敛设计（RFC）」。本切片按 swarm 派工口径，把 **UI-IA U3** 定为「命令 → 视图路由登记」；左栏收敛未在本 PR 处理，仍待单独 RFC。

依据：

- 设计稿 [`docs/designs/WORKSPACE_FIRST_UI_PLAN.md`](../designs/WORKSPACE_FIRST_UI_PLAN.md) §二：「五个工作流始终可找到，点页签只切换可用命令；打开资料或执行明确的『显示』动作才切换中央文档。」
- 近程详案 §4.5.4「对比 Ribbon 四步作范本如何推广」（2026-12-08 方案文档，仓外）：① 稳定命令组 → ② `bindCommand` / `routeCommand` → ③ 先保证中央显示面 → ④ 再调页面 `cmd*`；推广的是**命令面一致性**，不是统一实现类（对比是面标签；连井 / 地震是 dock → open，有条则 promote）。
- 前序对账：[U0 身份文案 + E11 预览最大化](https://github.com/WindWang2/paleo_workstation/pull/1183)、[U2 选中上下文检查器](https://github.com/WindWang2/paleo_workstation/pull/1185)（均为未合并分支上的 `docs/progress/` 记录）。
- [`docs/progress/view-document-tabs-20261205.md`](view-document-tabs-20261205.md)：W0–W4 中央标签文档管理。

## 一、路由链路（代码事实）

```
Ribbon / Ctrl+K / 文件菜单 / 快捷键 上的 QAction
  └─ paleoCommandId ─► CommandDispatcher::trigger(id)        （CommandActionBinder::route）
       └─ bind 的处理器（paleomainwindow_ribbon.cpp / ribbonpanels.cpp / paleomainwindow_commands.cpp …）
            ├─ showPage(pageId)                              → WorkspaceDockDocuments::showSurface(surface)
            │     surface = correlation（pageId=correlation）或 compose（其余页）
            ├─ WorkspaceDockDocuments::open(window, dock)    → openDock：标签条为空 → 只显示 dock；否则 promote 为中央文档
            ├─ WorkspaceDockDocuments::openDocument(name)    → 工厂文档（fence）/ 宿主 opener（preview:*）
            ├─ DataPreviewTabs 预览文档登记                  → adoptDocument("preview:<页键>")
            ├─ ribbonBar()->raiseCategory(...)               → 只切功能区页签
            └─ 停靠面板 / 对话框 / 镜像页面按钮               → 不改中央
```

三个容易混的层级：

| 层级 | 对象 | 谁切它 |
| --- | --- | --- |
| 功能区页签（5 个工作流） | `ribbonCategory.<id>`：data / correlation / predict / seismic / compose | `view.stage.*`（Ctrl+1..5）、鼠标点页签 |
| 页面语义（右栏任务栈） | `kPageIds`：data / correlation / predict / constraint / compose / validate | `showPage(pageId)`（同时决定中央面） |
| 中央标签条（面 / 文档） | 面 `compose`「QGIS 视图」、面 `correlation`「地层对比」；停靠文档 `wellSectionDock` / `seismicSectionDock` / `seismic3dDock`；无宿主文档 `fence`；预览文档 `preview:*` | `showSurface`、`openDock`、`openDocument`、预览登记、Ctrl+Tab |

注意：Ribbon 页签 id 与页面 id 不是一一对应——Ribbon「地震相分析」页签 id 是 `seismic`，但它的「地震相预测」打开的是页面 `predict`；页面 `constraint`（单因素图）和 `validate`（验证）没有独立 Ribbon 页签。

### 停靠文档的打开契约（不改）

`WorkspaceDockDocuments::openDock`：

1. 浮动且 `workspaceAllowFloatingPromotion=false` → 只显示 / 抬起面板，不提升（三维地震视口已放开浮动，现无面板声明此项）；
2. 标签条为空 → 只显示 / 抬起 dock，不升格（`tst_workspacedocuments::openWithEmptyStripShowsDock`）；
3. 否则 `promote`：把 dock 内容搬进中央堆叠，标签数据键 `dockDocument=<objectName>`。

## 二、词表

### 中央落点

<!-- u3-vocab-targets:start -->
| 词条 | 含义 |
| --- | --- |
| `面:QGIS视图` | 中央标签条固定面 `surface=compose`，标题「QGIS 视图」，不可关闭；`m_workspaceStack` 第 0 页（QGIS 主画布） |
| `面:地层对比` | 中央标签条可关闭面 `surface=correlation`，标题「地层对比」；`m_workspaceStack` 第 2 页（`StratigraphyPage` / `StratigraphySectionView`）；进入时收起停靠面板 |
| `数据页中央（当前文档优先）` | `showPage("data")` 的规则：数据管理页没有固定面；标签条为空、或当前是地层对比面时退回「QGIS 视图」面；否则中央保持当前文档（含预览文档） |
| `文档:连井剖面` | 停靠文档 `wellSectionDock`（默认底栏），经 `WorkspaceDockDocuments::open` 打开 |
| `文档:地震剖面` | 停靠文档 `seismicSectionDock`（默认底栏，与 `bottomDock` tabify） |
| `文档:三维地震` | 三维地震主视图文档 `seismic3dDock`（`Seismic3DView`，`IPaleoView`），经 `openDocument("seismic3dDock")` 打开进原生 `DockHost`，支持分屏与独立浮动窗口 |
| `文档:相图合成` | 工作台文档 `faciesMappingDock`（隐藏面板由宿主 opener 按需 adopt） |
| `文档:属性建模` | 工作台文档 `propertyModelDock`（隐藏面板由宿主 opener 按需 adopt） |
| `文档:VDB 数据交换` | 停靠文档 `vdbPanelDock`（默认右区），经 `WorkspaceDockDocuments::open` 打开；功能区入口默认隐藏，经命令（Ctrl+K / 命令壳）打开 |
| `预览文档` | `DataPreviewTabs` 登记的中央文档，标识 `preview:<页键>`（资产预览、`preview:graph` 资料图谱、`preview:project_dashboard` 工区看板等） |
| `文档:栅状图` | 无原宿主文档，工厂登记 `document=fence`，经 `openDocument("fence")` 打开 |
| `起始页` | `m_centerStack` 第 0 页（无工程 / 回到起始页） |
| `底栏` | 底部停靠面板 `bottomDock` 的页签（属性表、发布、日志、任务…）、错误历史 dock、参考证据 dock；不进中央标签 |
| `右栏` | 右侧参数 / 任务 dock 及与之 tabify 的 dock（地图册等）；不进中央标签 |
| `对话框` | 模态 / 非模态对话框或向导 |
| `独立窗口` | 独立的设计器窗口（布局设计器） |
| `仅功能区页签` | 只切换 Ribbon 工作流页签（可用命令集合），中央文档不变 |
| `不切换中央` | 命令作用于当前视图、列表或工程数据，不调用 `showPage` / 文档类 |
| `无 UI 路由` | 只有 Agent / 批处理入口的 Callable 能力，没有命令面 UI 路由 |
| `中央标签条（切换已有标签）` | 在中央标签条已有的面 / 文档之间切换（Ctrl+Tab、点标签、会话恢复），不新建视图 |
<!-- u3-vocab-targets:end -->

### 路由机制

<!-- u3-vocab-routes:start -->
| 词条 | 含义 |
| --- | --- |
| `raiseCategory` | `ribbonBar()->raiseCategory(categoryForPage(page))` |
| `showPage` | `PaleoMainWindow::showPage(pageId)`，按数据页保持规则决定中央 |
| `showPage→showSurface` | `showPage(pageId)` → `WorkspaceDockDocuments::showSurface(surface, …)` 补出 / 激活面标签 |
| `openDock` | `WorkspaceDockDocuments::open(window, dock)` → `openDock`：标签条为空只显示 dock；否则 `promote` 为中央文档标签 |
| `openDocument` | `WorkspaceDockDocuments::openDocument(name)`（工厂或宿主 opener） |
| `预览文档登记` | `DataPreviewTabs` 经 `adoptDocument` / `openDocument` 登记 `preview:*` 中央文档 |
| `showStartup` | `PaleoMainWindow::showStartup()` |
| `停靠面板显隐` | 显示 / 切换停靠面板或其内部页签（底栏、右栏、错误历史、参考） |
| `对话框 / 向导` | 打开对话框、文件对话框或向导 |
| `镜像页面按钮` | `CommandActionBinder::bindMirror`：激活页面板 / 数据页上的源按钮 |
| `原生动作` | `bindNative` 或直接处理：QAction 本身即实现（编辑工具条、地图工具、列表过滤） |
| `原生态 / 外观设置` | 保存、退出、主题、密度、菜单弹出等不涉及中央视图的动作 |
| `无（能力宿主）` | 经能力宿主执行，不经过主窗视图路由 |
| `命令处理器` | `bindCommand` / `bindActionCommand` 在分派器登记的处理器（非镜像、非原生动作） |
<!-- u3-vocab-routes:end -->

## 三、命令登记表（CommandSpec 全量 130 条）

来源：`src/services/commandspec.cpp` 的 `kRows`。按 CommandSpec 自身的分组顺序排列。「命令面入口」写 Ribbon 页签 › 组 › 按钮（或文件菜单 / Ctrl+K / 快捷键）。证据列为 `路径::代码片段`，由 `tools/check_command_view_routing.py` 核对片段仍在该文件中。

<!-- u3-routing-registry:start -->
| 命令 ID | 命令族 | 命令面入口 | 中央落点 | 路由机制 | 条件 / 说明 | 证据 |
| --- | --- | --- | --- | --- | --- | --- |
| `project.new` | 工程 | 文件菜单 / 快速访问 / 起始页 | `不切换中央` | `对话框 / 向导` | 模态向导 `DataServiceImportWizard`；工程打开后 `onProjectOpened` 离开起始页 | `src/ui/paleomainwindow_projectsetup.cpp::DataServiceImportWizard dialog(workflow, this);` `src/ui/paleomainwindow.cpp::m_centerStack->setCurrentIndex(1); // startup -> workspace canvas` |
| `project.open` | 工程 | 文件菜单 / 快速访问 / 起始页 | `不切换中央` | `对话框 / 向导` | 文件对话框；打开后同上离开起始页 | `src/ui/paleomainwindow_commands.cpp::promptOpenProject();` |
| `project.newFromFolder` | 工程 | 文件菜单 | `不切换中央` | `对话框 / 向导` | 目录对话框；已有工程直接打开，否则建工程并导入 | — |
| `project.save` | 工程 | 快速访问（快捷键 `main.project.save`） | `不切换中央` | `原生态 / 外观设置` | 原生保存动作（`bindNative`） | `src/ui/paleomainwindow_attach_shell.cpp::commandBinder()->bindNative(saveAct, QStringLiteral("project.save"));` |
| `project.sources` | 工程 | 文件菜单 | `不切换中央` | `对话框 / 向导` | 补充资料来源向导 | `src/ui/paleomainwindow_commands.cpp::runNewProject({}, true);` |
| `project.copyToDataVolume` | 工程 | 文件菜单 | `不切换中央` | `对话框 / 向导` | 目录对话框 → 复制只读工程 | — |
| `project.mapSettings` | 工程 | 文件菜单 | `对话框` | `对话框 / 向导` | `ProjectMapSettingsDialog` | `src/ui/paleomainwindow_commands.cpp::new ProjectMapSettingsDialog(` |
| `project.coordinateTools` | 工程 | 文件菜单 / 状态栏坐标菜单 | `对话框` | `对话框 / 向导` | `PaleoCoordinateToolsDialog` | `src/ui/paleomainwindow_coordinates.cpp::new PaleoCoordinateToolsDialog(canvas, this);` |
| `project.basemap.online` | 工程 | 文件菜单在线底图预设 | `不切换中央` | `原生态 / 外观设置` | 当前预览地图优先，否则加入工程图层树 | `src/ui/paleomainwindow_commands.cpp::applyOnlineBasemapPreset(` |
| `project.home` | 工程 | 文件菜单 | `起始页` | `showStartup` | `showStartup()`：中央栈回到起始页 | `src/ui/paleomainwindow_commands.cpp::showStartup();` |
| `app.quit` | 工程 | 文件菜单 | `不切换中央` | `原生态 / 外观设置` | 关闭主窗 | — |
| `view.stage.data` | 页签切换（Ctrl+1..5 / Ctrl+K） | 无 Ribbon 按钮 | `仅功能区页签` | `raiseCategory` | `bar->raiseCategory(categoryForPage(page))`，不调 `showPage`，中央不变；紧凑弹层态临时切 `setNormalMode()` 避免 Qt::Popup 抢键盘（#1507） | `src/ui/paleomainwindow_commands.cpp::m_workbenchShell->selectModule(page);` |
| `view.stage.correlation` | 页签切换（Ctrl+1..5 / Ctrl+K） | 无 Ribbon 按钮 | `仅功能区页签` | `raiseCategory` | `bar->raiseCategory(categoryForPage(page))`，不调 `showPage`，中央不变；紧凑弹层态临时切 `setNormalMode()` 避免 Qt::Popup 抢键盘（#1507） | `src/ui/paleomainwindow_commands.cpp::m_workbenchShell->selectModule(page);` |
| `view.stage.predict` | 页签切换（Ctrl+1..5 / Ctrl+K） | 无 Ribbon 按钮 | `仅功能区页签` | `raiseCategory` | `bar->raiseCategory(categoryForPage(page))`，不调 `showPage`，中央不变；紧凑弹层态临时切 `setNormalMode()` 避免 Qt::Popup 抢键盘（#1507） | `src/ui/paleomainwindow_commands.cpp::m_workbenchShell->selectModule(page);` |
| `view.stage.seismic` | 页签切换（Ctrl+1..5 / Ctrl+K） | 无 Ribbon 按钮 | `仅功能区页签` | `raiseCategory` | `bar->raiseCategory(categoryForPage(page))`，不调 `showPage`，中央不变；紧凑弹层态临时切 `setNormalMode()` 避免 Qt::Popup 抢键盘（#1507） | `src/ui/paleomainwindow_commands.cpp::m_workbenchShell->selectModule(page);` |
| `view.stage.compose` | 页签切换（Ctrl+1..5 / Ctrl+K） | 无 Ribbon 按钮 | `仅功能区页签` | `raiseCategory` | `bar->raiseCategory(categoryForPage(page))`，不调 `showPage`，中央不变；紧凑弹层态临时切 `setNormalMode()` 避免 Qt::Popup 抢键盘（#1507） | `src/ui/paleomainwindow_commands.cpp::m_workbenchShell->selectModule(page);` |
| `view.open.data` | 打开任务视图 | 数据管理 › 视图「打开数据视图」 | `数据页中央（当前文档优先）` | `showPage` | `showPage("data")`：标签条为空或当前是地层对比面 → 退回「QGIS 视图」面；否则中央保持当前文档 | `src/ui/paleomainwindow_menus.cpp::showPage(page);` |
| `view.open.vdbDownload` | 打开任务视图 | 数据管理 › 数据导入「VDB 下载」（入口开关默认关着，按钮不露；Ctrl+K / 命令壳可达） | `对话框` | `对话框 / 向导` | 独立非模态下载对话框；首次显示才连平台；入口开关 `vdb/entryEnabled` 随连接设置保存后才露出功能区按钮；没有工程时资源表可看、下载按钮禁用 | `src/app/plugins/vdbhostwiring.cpp::QStringLiteral("view.open.vdbDownload"),` `src/app/plugins/vdbhostwiring.cpp::presentVdbDialog(safeDl);` |
| `view.open.vdbUpload` | 打开任务视图 | 数据管理 › 数据导入「VDB 上传」（入口开关默认关着，按钮不露；Ctrl+K / 命令壳可达） | `对话框` | `对话框 / 向导` | 独立非模态上传对话框；可与下载对话框并行打开，共享目录与传输记录状态 | `src/app/plugins/vdbhostwiring.cpp::QStringLiteral("view.open.vdbUpload"),` `src/app/plugins/vdbhostwiring.cpp::presentVdbDialog(safeUl);` |
| `view.open.vdbTransfers` | 打开任务视图 | Ctrl+K / 命令壳 / 下载与上传对话框顶部「传输记录」按钮 | `对话框` | `对话框 / 向导` | 独立非模态传输记录对话框；展示全部下载与上传历史记录 | `src/app/plugins/vdbhostwiring.cpp::QStringLiteral("view.open.vdbTransfers"),` `src/app/plugins/vdbhostwiring.cpp::presentVdbDialog(safeRec);` |
| `view.open.correlation` | 打开任务视图 | 地层对比 › 视图「打开地层对比」 | `面:地层对比` | `showPage→showSurface` | `showPage("correlation")` → `showSurface("correlation")`；进入时收起停靠面板 | `src/ui/paleomainwindow_menus.cpp::showPage(page);` |
| `view.open.wellPrediction` | 打开任务视图 | 单井相分析 › 分析任务「井预测」 | `面:QGIS视图` | `showPage→showSurface` | `showPage("predict")` → `showSurface("compose")`；退出专注并显示右栏（预测任务页） | `src/ui/paleomainwindow_menus.cpp::showPage(page);` `src/ui/paleomainwindow_menus.cpp::m_rightDock->show();` |
| `view.open.singleFactor` | 打开任务视图 | 单井相分析 › 分析任务「编制单因素图」 | `面:QGIS视图` | `showPage→showSurface` | `showPage("constraint")` → `showSurface("compose")`；退出专注并显示右栏（单因素任务页） | `src/ui/paleomainwindow_menus.cpp::showPage(page);` |
| `view.open.seismicFacies` | 打开任务视图 | 地震相分析 › 分析任务「地震相预测」 | `面:QGIS视图` | `showPage→showSurface` | `showPage("predict")` + 预测类型切到地震相 | `src/ui/paleomainwindow_menus.cpp::showPage(page);` |
| `view.open.validate` | 打开任务视图 | 单井相分析「结果」/ 编图「图件输出」/ 单因素「输出」「送交验证」 | `面:QGIS视图` | `showPage→showSurface` | `showPage("validate")` → `showSurface("compose")` | `src/ui/chrome/contexttoolbaractions.cpp::showPage(QStringLiteral("validate"));` |
| `stratigraphy.cluster` | 地层对比流程 | 地层对比 › 对比流程「①井群聚类」 | `面:地层对比` | `showPage→showSurface` | `pageCmd`：先 `showPage("correlation")`，再调页面 `cmd*` | `src/app/plugins/stratigraphyfeatureplugin.cpp::shellPtr->showPage(QStringLiteral("correlation"));` |
| `stratigraphy.framework` | 地层对比流程 | 地层对比 › 对比流程「②大层框架」 | `面:地层对比` | `showPage→showSurface` | `pageCmd`：先 `showPage("correlation")`，再调页面 `cmd*` | `src/app/plugins/stratigraphyfeatureplugin.cpp::shellPtr->showPage(QStringLiteral("correlation"));` |
| `stratigraphy.sequence` | 地层对比流程 | 地层对比 › 对比流程「③框架内层序」 | `面:地层对比` | `showPage→showSurface` | `pageCmd`：先 `showPage("correlation")`，再调页面 `cmd*` | `src/app/plugins/stratigraphyfeatureplugin.cpp::shellPtr->showPage(QStringLiteral("correlation"));` |
| `stratigraphy.crosswell` | 地层对比流程 | 地层对比 › 对比流程「④多井连井」 | `面:地层对比` | `showPage→showSurface` | `pageCmd`：先 `showPage("correlation")`，再调页面 `cmd*` | `src/app/plugins/stratigraphyfeatureplugin.cpp::shellPtr->showPage(QStringLiteral("correlation"));` |
| `stratigraphy.linkEdit` | 地层对比编辑 | 地层对比 › 改接与编辑「连井编辑」 | `面:地层对比` | `showPage→showSurface` | 先 `showPage("correlation")`，再 `cmdSetLinkEditMode` | `src/app/plugins/stratigraphyfeatureplugin.cpp::QStringLiteral("stratigraphy.linkEdit"),` |
| `stratigraphy.undoEdit` | 地层对比编辑 | 地层对比 › 改接与编辑「撤销」 | `面:地层对比` | `showPage→showSurface` | `pageCmd`：先 `showPage("correlation")`，再调页面 `cmd*` | `src/app/plugins/stratigraphyfeatureplugin.cpp::shellPtr->showPage(QStringLiteral("correlation"));` |
| `stratigraphy.redoEdit` | 地层对比编辑 | 地层对比 › 改接与编辑「重做」 | `面:地层对比` | `showPage→showSurface` | `pageCmd`：先 `showPage("correlation")`，再调页面 `cmd*` | `src/app/plugins/stratigraphyfeatureplugin.cpp::shellPtr->showPage(QStringLiteral("correlation"));` |
| `stratigraphy.saveVersion` | 地层对比编辑 | 地层对比 › 改接与编辑「保存分层版本」 | `面:地层对比` | `showPage→showSurface` | `pageCmd`：先 `showPage("correlation")`，再调页面 `cmd*` | `src/app/plugins/stratigraphyfeatureplugin.cpp::shellPtr->showPage(QStringLiteral("correlation"));` |
| `stratigraphy.loadWells` | 地层对比视图与工具 | 地层对比 › 视图与工具「加载井道图」 | `面:地层对比` | `showPage→showSurface` | `pageCmd`：先 `showPage("correlation")`，再调页面 `cmd*` / `cmdPressButton` | `src/app/plugins/stratigraphyfeatureplugin.cpp::shellPtr->showPage(QStringLiteral("correlation"));` |
| `stratigraphy.fitAll` | 地层对比视图与工具 | 地层对比 › 视图与工具「全图」 | `面:地层对比` | `showPage→showSurface` | `pageCmd`：先 `showPage("correlation")`，再调页面 `cmd*` / `cmdPressButton` | `src/app/plugins/stratigraphyfeatureplugin.cpp::shellPtr->showPage(QStringLiteral("correlation"));` |
| `stratigraphy.resultsTable` | 地层对比视图与工具 | 地层对比 › 视图与工具「界线列表」 | `面:地层对比` | `showPage→showSurface` | `pageCmd`：先 `showPage("correlation")`，再调页面 `cmd*` / `cmdPressButton` | `src/app/plugins/stratigraphyfeatureplugin.cpp::shellPtr->showPage(QStringLiteral("correlation"));` |
| `stratigraphy.advanced` | 地层对比视图与工具 | 地层对比 › 视图与工具「更多设置与历史」 | `面:地层对比` | `showPage→showSurface` | `pageCmd`：先 `showPage("correlation")`，再调页面 `cmd*` / `cmdPressButton` | `src/app/plugins/stratigraphyfeatureplugin.cpp::shellPtr->showPage(QStringLiteral("correlation"));` |
| `stratigraphy.results` | 地层对比视图与工具 | 地层对比 › 视图与工具「计算结果…」 | `面:地层对比` | `showPage→showSurface` | `pageCmd`：先 `showPage("correlation")`，再调页面 `cmd*` / `cmdPressButton` | `src/app/plugins/stratigraphyfeatureplugin.cpp::shellPtr->showPage(QStringLiteral("correlation"));` |
| `view.params` | 窗格 / 面板 | 多页签共享「参数」 | `右栏` | `停靠面板显隐` | 右侧 dock 的 `toggleViewAction`（`bindNative`） | `src/ui/chrome/contexttoolbaractions.cpp::commandBinder()->bindNative(paramsAct, QStringLiteral("view.params"));` |
| `view.attributeTable` | 窗格 / 面板 | 地震相分析 › 地震浏览与对照「属性表」 | `底栏` | `停靠面板显隐` | `bottomAction`：显示底栏并切到属性表页签 | `src/ui/chrome/contexttoolbaractions.cpp::"view.attributeTable",` |
| `view.releases` | 窗格 / 面板 | 验证 › 发布「发布记录」 | `底栏` | `停靠面板显隐` | `bottomAction`：显示底栏并切到发布页签 | `src/ui/chrome/contexttoolbaractions.cpp::"view.releases"` |
| `view.wellSection` | 窗格 / 面板 | 单井相分析 / 古地理编图 › 连井分析「连井剖面」；单因素「更多 › 剖面」 | `文档:连井剖面` | `openDocument` | `m_workspaceDocuments->openDocument("wellSectionDock")`：统一按 `WellSectionView`（`IPaleoView`）打开进原生 `DockHost` | `src/ui/chrome/contexttoolbaractions.cpp::if (m_impl->m_workspaceDocuments) m_impl->m_workspaceDocuments->openDocument(QStringLiteral("wellSectionDock"));` |
| `view.sectionWorkbench` | 窗格 / 面板 | 数据管理 / 单井相分析 / 古地理编图 › 井震剖面「连井 / 时深对齐」；单因素「更多」 | `对话框` | `对话框 / 向导` | `bindNative` → `sectionWorkbenchAction` → `SectionSetupDialog::show()` | `src/ui/chrome/contexttoolbaractions.cpp::QStringLiteral("view.sectionWorkbench")` `src/ui/paleomainwindow_sections.cpp::return [setup,prepare]{setup->show();` |
| `view.seismic3d` | 窗格 / 面板 | 数据管理 › 地震视口「三维视口」；地震相分析 › 地震浏览与对照「三维地震」 | `文档:三维地震` | `openDocument` | `m_workspaceDocuments->openDocument("seismic3dDock")`：统一按 `Seismic3DView`（`IPaleoView`）打开进原生 `DockHost`，浮动与归位保留相机状态 | `src/ui/chrome/contexttoolbaractions.cpp::m_impl->m_workspaceDocuments->openDocument(QStringLiteral("seismic3dDock"));` |
| `view.seismic2d` | 窗格 / 面板 | 数据管理 › 地震视口「地震剖面」；地震相分析 › 地震浏览与对照「地震剖面」 | `文档:地震剖面` | `openDocument` | `m_workspaceDocuments->openDocument("seismicSectionDock")`：统一按 `IPaleoView` 内容控件打开进原生 `DockHost` | `src/ui/chrome/contexttoolbaractions.cpp::if (m_impl->m_workspaceDocuments) m_impl->m_workspaceDocuments->openDocument(QStringLiteral("seismicSectionDock"));` |
| `view.seismicSectionObjects` | 窗格 / 面板 | 地震相分析 › 地震浏览与对照「剖面对象」；Ctrl+K / 命令壳 | `右栏` | `停靠面板显隐` | 显示右区地震剖面对象 dock（与右栏 tabify），管理剖面元数据、地层属性、平面测线与双向点位联动 | `src/app/plugins/seismicfeatureplugin_wiring.cpp::QStringLiteral("view.seismicSectionObjects"),` `src/app/plugins/seismicfeatureplugin_wiring.cpp::shell.setPanelVisible(panelId, true);` |
| `view.errorHistory` | 窗格 / 面板 | 布局右键菜单 | `底栏` | `停靠面板显隐` | `showErrorHistory()`：常规壳切到底栏「错误历史」页签；无 bottomTabs 的精简壳经 `openDocument("errorHistoryDock")` 打开进 DockHost | `src/ui/paleomainwindow_commands.cpp::showErrorHistory();` |
| `view.theme.dark` | 窗格 / 面板 | 布局右键菜单 | `不切换中央` | `原生态 / 外观设置` | 切主题 | — |
| `view.density.compact` | 窗格 / 面板 | 布局右键菜单 | `不切换中央` | `原生态 / 外观设置` | 切密度 | — |
| `view.more.constraint` | 窗格 / 面板 | 单因素图 › 更多 | `不切换中央` | `原生态 / 外观设置` | 弹出「更多」菜单，由用户挑子项 | `src/ui/chrome/contexttoolbaractions.cpp::QStringLiteral("view.more.constraint")` |
| `map.pan` | 地图导航 | 各页签 › 地图（单因素在「更多」）「平移」 | `不切换中央` | `原生动作` | 作用于 QGIS 主画布；若中央正显示停靠/预览文档，不会切回「QGIS 视图」面 | — |
| `map.zoomIn` | 地图导航 | 各页签 › 地图（单因素在「更多」）「放大」 | `不切换中央` | `原生动作` | 作用于 QGIS 主画布；若中央正显示停靠/预览文档，不会切回「QGIS 视图」面 | — |
| `map.zoomOut` | 地图导航 | 各页签 › 地图（单因素在「更多」）「缩小」 | `不切换中央` | `原生动作` | 作用于 QGIS 主画布；若中央正显示停靠/预览文档，不会切回「QGIS 视图」面 | — |
| `map.zoomFull` | 地图导航 | 各页签 › 地图（单因素在「更多」）「全图」 | `不切换中央` | `原生动作` | 作用于 QGIS 主画布；若中央正显示停靠/预览文档，不会切回「QGIS 视图」面 | — |
| `map.identify` | 地图导航 | 各页签 › 地图（单因素在「更多」）「识别」 | `不切换中央` | `原生动作` | 作用于 QGIS 主画布；若中央正显示停靠/预览文档，不会切回「QGIS 视图」面 | — |
| `map.drawSeismicSection` | 地图导航 | 地震相分析 › 地震浏览与对照「绘制剖面」（`ribbonPanel.predict.compare`）；Ctrl+K / 命令壳 | `面:QGIS视图` | `showPage→showSurface` | `shell.showPage("constraint")` → `showSurface("compose")` 切回地图面，再调 `startSectionLineDraw` 开始绘制剖面线 | `src/app/plugins/seismicfeatureplugin_datalist_draw.cpp::shell.showPage(QStringLiteral("constraint"));` `src/app/plugins/seismicfeatureplugin_datalist_draw.cpp::safeOverlay->startSectionLineDraw(snapWells, srcCrs);` |
| `data.import.paleomap` | 资料导入 | 数据管理 › 数据导入（离线底图另在文件菜单） | `不切换中央` | `镜像页面按钮` | 镜像数据页导入按钮 → 导入对话框；导入成功后 `assetImported` → `openAsset` 可开 `preview:<资产>` 预览文档（间接） | — |
| `data.import.offlineBasemap` | 资料导入 | 数据管理 › 数据导入（离线底图另在文件菜单） | `不切换中央` | `镜像页面按钮` | 镜像数据页导入按钮 → 导入对话框；导入成功后 `assetImported` → `openAsset` 可开 `preview:<资产>` 预览文档（间接） | — |
| `data.import.paleomapFolder` | 资料导入 | 数据管理 › 数据导入（离线底图另在文件菜单） | `不切换中央` | `镜像页面按钮` | 镜像数据页导入按钮 → 导入对话框；导入成功后 `assetImported` → `openAsset` 可开 `preview:<资产>` 预览文档（间接） | — |
| `data.import.files` | 资料导入 | 数据管理 › 数据导入（离线底图另在文件菜单） | `不切换中央` | `镜像页面按钮` | 镜像数据页导入按钮 → 导入对话框；导入成功后 `assetImported` → `openAsset` 可开 `preview:<资产>` 预览文档（间接） | — |
| `data.import.folder` | 资料导入 | 数据管理 › 数据导入（离线底图另在文件菜单） | `不切换中央` | `镜像页面按钮` | 镜像数据页导入按钮 → 导入对话框；导入成功后 `assetImported` → `openAsset` 可开 `preview:<资产>` 预览文档（间接） | — |
| `data.import.wells` | 资料导入 | 数据管理 › 数据导入（离线底图另在文件菜单） | `不切换中央` | `镜像页面按钮` | 镜像数据页导入按钮 → 导入对话框；导入成功后 `assetImported` → `openAsset` 可开 `preview:<资产>` 预览文档（间接） | — |
| `data.import.wellLogs` | 资料导入 | 数据管理 › 数据导入（离线底图另在文件菜单） | `不切换中央` | `镜像页面按钮` | 镜像数据页导入按钮 → 导入对话框；导入成功后 `assetImported` → `openAsset` 可开 `preview:<资产>` 预览文档（间接） | — |
| `data.import.seismic` | 资料导入 | 数据管理 › 数据导入（离线底图另在文件菜单） | `不切换中央` | `镜像页面按钮` | 镜像数据页导入按钮 → 导入对话框；导入成功后 `assetImported` → `openAsset` 可开 `preview:<资产>` 预览文档（间接） | — |
| `data.import.boundary` | 资料导入 | 数据管理 › 数据导入（离线底图另在文件菜单） | `不切换中央` | `镜像页面按钮` | 镜像数据页导入按钮 → 导入对话框；导入成功后 `assetImported` → `openAsset` 可开 `preview:<资产>` 预览文档（间接） | — |
| `data.list.unresolved` | 资料列表 | 数据管理 › 数据列表「只看未决」 | `不切换中央` | `原生动作` | 左栏数据列表过滤 | — |
| `data.list.refresh` | 资料列表 | 数据管理 › 数据列表「刷新列表」 | `不切换中央` | `原生动作` | 重建数据列表 | — |
| `data.graph.open` | 资料列表 | 数据管理 › 数据列表「资料图谱」 | `预览文档` | `预览文档登记` | `openDataGraph` → `showPage("data")` + `openWorkspace(graph)` → `adoptDocument("preview:graph")` | `src/ui/paleomainwindow_attach_data.cpp::m_previewTabs->openWorkspace(graph, tr("资料图谱"));` `src/ui/datapreview/datapreviewtabs.cpp::showPageAsDocument(QStringLiteral("graph"), widget, title, false);` |
| `data.preview.maximize` | 资料预览 | 数据管理 › 数据预览「最大化预览」 | `预览文档` | `预览文档登记` | 有预览时先 `activateLastPreview()` → `openDocument(preview:<最后一个预览>)`，再切最大化 | `src/ui/chrome/contexttoolbaractions.cpp::preview->activateLastPreview();` `src/ui/datapreview/datapreviewtabs_documents.cpp::return m_documents->openDocument(documentIdForAsset(keys.last()));` |
| `predict.run` | 预测 / 单因素 | 单井相分析 › 预测运行「运行预测」 | `不切换中央` | `镜像页面按钮` | `bindMirror` 镜像右栏任务页按钮；成果落到地图图层，不切中央 | — |
| `singlefactor.acquire` | 预测 / 单因素 | 单因素图 › 1. 获取单因素「获取单因素」 | `不切换中央` | `镜像页面按钮` | `bindMirror` 镜像右栏任务页按钮；成果落到地图图层，不切中央 | — |
| `singlefactor.oneclick` | 预测 / 单因素 | 单因素图 › 3. 生成等值图「生成等值图」 | `不切换中央` | `镜像页面按钮` | `bindMirror` 镜像右栏任务页按钮；成果落到地图图层，不切中央 | — |
| `constraint.idw` | 预测 / 单因素 | 单因素图 › 3. 生成等值图「生成单因素图」 | `不切换中央` | `镜像页面按钮` | `bindMirror` 镜像右栏任务页按钮；成果落到地图图层，不切中央 | — |
| `constraint.draw` | 预测 / 单因素 | 单因素图 › 2. 约束线「绘制约束」 | `不切换中央` | `镜像页面按钮` | `bindMirror` 镜像右栏任务页按钮；成果落到地图图层，不切中央 | — |
| `constraint.breakLine` | 预测 / 单因素 | 单因素图 › 2. 约束线「间隔线」 | `不切换中央` | `镜像页面按钮` | `bindMirror` 镜像右栏任务页按钮；成果落到地图图层，不切中央 | — |
| `constraint.direction` | 预测 / 单因素 | 单因素图 › 2. 约束线「方向线」 | `不切换中央` | `镜像页面按钮` | `bindMirror` 镜像右栏任务页按钮；成果落到地图图层，不切中央 | — |
| `constraint.importBarrier` | 预测 / 单因素 | 单因素图 › 2. 约束线「导入间隔线」 | `不切换中央` | `镜像页面按钮` | `bindMirror` 镜像右栏任务页按钮；成果落到地图图层，不切中央 | — |
| `constraint.importDirection` | 预测 / 单因素 | 单因素图 › 2. 约束线「导入方向线」 | `不切换中央` | `镜像页面按钮` | `bindMirror` 镜像右栏任务页按钮；成果落到地图图层，不切中央 | — |
| `singlefactor.contours` | 预测 / 单因素 | 单因素图 › 4. 等值线「提取等值线」 | `不切换中央` | `镜像页面按钮` | `bindMirror` 镜像右栏任务页按钮；成果落到地图图层，不切中央 | — |
| `compose.sourcesink.new` | 源汇 | 古地理编图 › 源汇「新建源汇系统」 | `不切换中央` | `命令处理器` | `MappingFeaturePlugin::attachWindow` 绑定 → `SourceSinkDrawController::promptNewOrOpen`（需先选格架单元） | `src/app/plugins/mappingfeatureplugin.cpp` |
| `compose.sourcesink.drawSource` | 源汇 | 古地理编图 › 源汇「绘制源」 | `不切换中央` | `命令处理器` | `MappingFeaturePlugin::attachWindow` 绑定 → `SourceSinkDrawController::startDrawSource`（点 + `azimuthDeg` 属性） | `src/app/plugins/mappingfeatureplugin.cpp` |
| `compose.sourcesink.drawSink` | 源汇 | 古地理编图 › 源汇「绘制汇」 | `不切换中央` | `命令处理器` | `MappingFeaturePlugin::attachWindow` 绑定 → `SourceSinkDrawController::startDrawSink`（汇多边形） | `src/app/plugins/mappingfeatureplugin.cpp` |
| `compose.sourcesink.open` | 源汇 | 古地理编图 › 源汇「打开 / 编辑」 | `不切换中央` | `命令处理器` | `MappingFeaturePlugin::attachWindow` 绑定 → `SourceSinkDrawController::promptOpenExisting` | `src/app/plugins/mappingfeatureplugin.cpp` |
| `compose.sourcesink.editAzimuth` | 源汇 | 古地理编图 › 源汇「编辑源方位」 | `不切换中央` | `命令处理器` | `MappingFeaturePlugin::attachWindow` 绑定 → `SourceSinkDrawController::promptEditSourceAzimuth`（修改 `azimuthDeg` 属性） | `src/app/plugins/mappingfeatureplugin.cpp` |
| `compose.sourcesink.saveVersion` | 源汇 | 古地理编图 › 源汇「保存版本」 | `不切换中央` | `命令处理器` | `MappingFeaturePlugin::attachWindow` 绑定 → `SourceSinkDrawController::promptCommitVersion`（提交 DERIVED 版本） | `src/app/plugins/mappingfeatureplugin.cpp` |
| `compose.sourcesink.publish` | 源汇 | 古地理编图 › 源汇「发布成果」 | `不切换中央` | `命令处理器` | `MappingFeaturePlugin::attachWindow` 绑定 → `SourceSinkDrawController::promptPublishVersion`（发布 OUTPUT + `map_exports`） | `src/app/plugins/mappingfeatureplugin.cpp` |
| `compose.sourcesink.exportVector` | 源汇 | 古地理编图 › 源汇「导出矢量」 | `不切换中央` | `命令处理器` | `MappingFeaturePlugin::attachWindow` 绑定 → `SourceSinkDrawController::promptExportVector`（导出 GPKG/SHP/GeoJSON） | `src/app/plugins/mappingfeatureplugin.cpp` |
| `compose.sourcesink.importFromSeismic` | 源汇 | 古地理编图 › 源汇「从地震导入」 | `不切换中央` | `命令处理器` | `MappingFeaturePlugin` 绑定 → `promptImportFromSeismicMarkers` | `src/app/plugins/mappingfeatureplugin.cpp::promptImportFromSeismicMarkers` |
| `compose.sourcesink.importSinkFromFacies` | 源汇 | 古地理编图 › 源汇「从沉积相导入汇」 | `不切换中央` | `命令处理器` | `MappingFeaturePlugin::attachWindow` 绑定 → 从选中沉积相面导入 MultiPolygon 汇 | `src/app/plugins/mappingfeatureplugin.cpp::shell.bindCommand(QStringLiteral("compose.sourcesink.importSinkFromFacies"),` |
| `compose.newMap` | 编图链 | 古地理编图 › 编图链「新建空白相图」 | `不切换中央` | `命令处理器` | `bindActionCommand`：发出 `commandRequested("newMap")`，交编图工作台命令控制器；不切中央 | — |
| `compose.thicknessChain` | 编图链 | 古地理编图 › 编图链「生成等厚图」 | `不切换中央` | `镜像页面按钮` | `bindActionCommand`：发出 `commandRequested("newMap")`，交编图工作台命令控制器；不切中央 | — |
| `compose.fuse` | 编图链 | 古地理编图 › 编图链「合成编图」 | `不切换中央` | `镜像页面按钮` | `bindActionCommand`：发出 `commandRequested("newMap")`，交编图工作台命令控制器；不切中央 | — |
| `compose.polygonize` | 编图链 | 古地理编图 › 编图链「转为相多边形」 | `不切换中央` | `镜像页面按钮` | `bindActionCommand`：发出 `commandRequested("newMap")`，交编图工作台命令控制器；不切中央 | — |
| `compose.export.pdf` | 图件输出 | 古地理编图 › 图件输出「导出地质图」；文件菜单 | `不切换中央` | `镜像页面按钮` | 镜像导出按钮 → 导出流程 | — |
| `compose.designer` | 图件输出 | 古地理编图 › 图件输出「图件设计」 | `独立窗口` | `对话框 / 向导` | `bindNative` → 新建布局并打开 `PaleoLayoutDesignerShell`（独立对话框窗口） | `src/ui/paleomainwindow_attach_shell.cpp::auto *shell = newLayoutShell(layout);` |
| `compose.mapbook` | 图件输出 | 古地理编图 › 图件输出「地图册」 | `右栏` | `停靠面板显隐` | `bindNative` → 经 WorkspaceDockDocuments::open 作为工作台标签打开（UI 优化 P1） | `src/ui/paleomainwindow_attach_shell.cpp::m_impl->m_workspaceDocuments->openDocument(QStringLiteral("mapBookDock"));` |
| `compose.saveVersion` | 图件输出 | 古地理编图 › 图件输出「保存版本」 | `不切换中央` | `镜像页面按钮` | 镜像保存版本按钮 | — |
| `compose.publish` | 图件输出 | 古地理编图 › 图件输出「发布」 | `不切换中央` | `镜像页面按钮` | 镜像发布按钮 | — |
| `compose.library.store` | 图件输出 | 古地理编图 › 图件输出「存入图库」 | `不切换中央` | `命令处理器` | `PaleoMainWindow` 绑定 → 保存编辑后相图并同步 `Data_service` 图库 | `src/ui/paleomainwindow_paleomaps.cpp::bindCommand(QStringLiteral("compose.library.store"),` |
| `compose.editBasis` | 编图上下文 | 古地理编图 › 编图链「解释依据…」 | `面:QGIS视图` | `showPage→showSurface` | `activateMappingCanvas`：当前页不是编图或中央不是地图内容时 `showPage("compose")`；再开右栏依据 | `src/ui/paleomainwindow_workbench.cpp::showPage(QStringLiteral("compose"));` |
| `compose.references` | 编图上下文 | 古地理编图 › 编图链「参考证据」 | `底栏` | `停靠面板显隐` | 镜像 `referencePanel` → 参考证据 dock（默认底部独立行），不提升 | `src/ui/paleomainwindow_workbench.cpp::commandBinder()->bindMirror(reference, QStringLiteral("compose.references"));` |
| `validate.run` | 验证 | 验证 › 验证「运行验证」 | `不切换中央` | `镜像页面按钮` | 镜像验证页运行按钮 | — |
| `validate.openSection` | 验证 | 验证 › 联动定位「看这条剖面」 | `预览文档` | `预览文档登记` | 镜像「在数据页看这条剖面」→ `seismicSectionRequested` → `showPage("data")` + `openSeismicLine` → `openAsset` 预览文档 | `src/ui/paleomainwindow_attach_validate.cpp::m_previewTabs->openSeismicLine(` |
| `edit.select` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.addFeature` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.addPoint` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.addLine` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.addPolygon` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.splitFeature` | 矢量编辑 | 编图链三页 › 编辑工具条「分割要素」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionSplitFeature` | `src/ui/chrome/contexttoolbaractions.cpp::actionSplitFeature(), "edit.splitFeature"` |
| `edit.addRing` | 矢量编辑 | 编图链三页 › 编辑工具条「添加环」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionAddRing` | `src/ui/chrome/contexttoolbaractions.cpp::actionAddRing(), "edit.addRing"` |
| `edit.reshape` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.move` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.deleteFeatures` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.deleteSelection` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.vertex` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.faciesOperations` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.facies.split` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.facies.paint` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.facies.merge` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.topological` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.crossLayerTopo` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.mode` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.save` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.cancel` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.undo` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.redo` | 矢量编辑 | 编图链三页 › 编辑 / 相面分区 | `不切换中央` | `原生动作` | `bindNative`：编辑工具条共享动作即实现，作用于 QGIS 主画布 | — |
| `edit.capture.straight` | 矢量编辑 | 编图上下文条 › 绘制技术「直线绘制」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionCaptureStraight` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionCaptureStraight(), "edit.capture.straight"},` |
| `edit.capture.circular` | 矢量编辑 | 编图上下文条 › 绘制技术「圆弧绘制」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionCaptureCircular` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionCaptureCircular(), "edit.capture.circular"},` |
| `edit.capture.streaming` | 矢量编辑 | 编图上下文条 › 绘制技术「流式绘制」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionCaptureStreaming` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionCaptureStreaming(), "edit.capture.streaming"},` |
| `edit.capture.bezier` | 矢量编辑 | 编图上下文条 › 绘制技术「贝塞尔曲线绘制」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionCaptureBezier` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionCaptureBezier(), "edit.capture.bezier"},` |
| `edit.capture.nurbs` | 矢量编辑 | 编图上下文条 › 绘制技术「NURBS 曲线绘制」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionCaptureNurbs` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionCaptureNurbs(), "edit.capture.nurbs"},` |
| `edit.capture.shape` | 矢量编辑 | 编图上下文条 › 绘制技术「形状绘制」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionCaptureShape` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionCaptureShape(), "edit.capture.shape"},` |
| `edit.addOpenForm` | 矢量编辑 | 编图上下文条 › 绘制技术「绘制后填写属性」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionOpenFormAfterAdd` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionOpenFormAfterAdd(), "edit.addOpenForm"},` |
| `edit.vertexAllLayers` | 矢量编辑 | 编图上下文条 › 节点「节点（所有图层）」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionVertexAllLayers` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionVertexAllLayers(), "edit.vertexAllLayers"},` |
| `edit.vertexEditor` | 矢量编辑 | 编图上下文条 › 节点「节点表」 | `右栏` | `停靠面板显隐` | `bindEditingCommands` 原生动作 → `actionVertexEditorPanel` 显隐节点表停靠面板 | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionVertexEditorPanel(), "edit.vertexEditor"},` |
| `edit.copyMove` | 矢量编辑 | 编图上下文条 › 移动「复制并移动要素」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionCopyMove` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionCopyMove(), "edit.copyMove"},` |
| `edit.splitParts` | 矢量编辑 | 编图上下文条 › 分割「分割部件」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionSplitParts` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionSplitParts(), "edit.splitParts"},` |
| `edit.mergeFeatures` | 矢量编辑 | 编图上下文条 › 合并「合并所选要素」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionMergeFeatures` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionMergeFeatures(), "edit.mergeFeatures"},` |
| `edit.mergeAttributes` | 矢量编辑 | 编图上下文条 › 合并「合并所选要素属性」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionMergeAttributes` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionMergeAttributes(), "edit.mergeAttributes"},` |
| `edit.rotate` | 矢量编辑 | 编图上下文条 › 变形「旋转要素」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionRotate` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionRotate(), "edit.rotate"},` |
| `edit.scale` | 矢量编辑 | 编图上下文条 › 变形「缩放要素」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionScale` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionScale(), "edit.scale"},` |
| `edit.simplify` | 矢量编辑 | 编图上下文条 › 变形「简化要素」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionSimplify` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionSimplify(), "edit.simplify"},` |
| `edit.offsetCurve` | 矢量编辑 | 编图上下文条 › 变形「偏移曲线」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionOffsetCurve` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionOffsetCurve(), "edit.offsetCurve"},` |
| `edit.reverseLine` | 矢量编辑 | 编图上下文条 › 变形「反转线方向」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionReverseLine` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionReverseLine(), "edit.reverseLine"},` |
| `edit.trimExtend` | 矢量编辑 | 编图上下文条 › 变形「修剪/延伸要素」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionTrimExtend` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionTrimExtend(), "edit.trimExtend"},` |
| `edit.fillRing` | 矢量编辑 | 编图上下文条 › 环与部件「填充环」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionFillRing` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionFillRing(), "edit.fillRing"},` |
| `edit.deleteRing` | 矢量编辑 | 编图上下文条 › 环与部件「删除环」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionDeleteRing` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionDeleteRing(), "edit.deleteRing"},` |
| `edit.addPart` | 矢量编辑 | 编图上下文条 › 环与部件「添加部件」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionAddPart` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionAddPart(), "edit.addPart"},` |
| `edit.deletePart` | 矢量编辑 | 编图上下文条 › 环与部件「删除部件」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionDeletePart` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionDeletePart(), "edit.deletePart"},` |
| `edit.cut` | 矢量编辑 | 编图上下文条 › 剪贴板「剪切要素」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionCutFeatures` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionCutFeatures(), "edit.cut"},` |
| `edit.copy` | 矢量编辑 | 编图上下文条 › 剪贴板「复制要素」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionCopyFeatures` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionCopyFeatures(), "edit.copy"},` |
| `edit.paste` | 矢量编辑 | 编图上下文条 › 剪贴板「粘贴要素」 | `不切换中央` | `原生动作` | `bindEditingCommands` 原生动作 → `actionPasteFeatures` | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionPasteFeatures(), "edit.paste"},` |
| `edit.cad` | 矢量编辑 | 编图上下文条 › 辅助「高级数字化 (CAD)」；快捷键 `F4` | `右栏` | `停靠面板显隐` | `bindEditingCommands` 原生动作 → `actionCad` 显隐 CAD 辅助停靠面板 | `src/ui/chrome/contexttoolbaractions.cpp::{editTb->actionCad(), "edit.cad"}};` |
| `depth.convert_batch` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `seismic.attributes.compute` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `geostat.kriging` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `geostat.sgs` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `well.petrophysics_curve` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `seismic.trace_relative_inversion` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `well.synthetic_trace` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `well.curve_expression` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `well.cluster_model` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `unit.onnx_predict` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `python.generated_outputs` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `python.numeric_table_outputs` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `python.seismic_trace_compute` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `python.numeric_table_compute` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `python.well_curve_quality` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `python.attribute_correlation` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
| `compose.editPaleomap` | 编图上下文 | 古地理编图上下文条 / 工区数据右键「在地图上编辑此古地理图」 | `面:QGIS视图` | `showPage→showSurface` | `openPaleogeographicMapForEditing` 切回编图面并解锁/引导新建相图，进入编辑模式 | `src/ui/paleomainwindow_commands.cpp::bindCommand(QStringLiteral("compose.editPaleomap"),` `src/ui/paleomainwindow_attach_data.cpp::openPaleogeographicMapForEditing(` |
| `compose.overlayLayer` | 编图上下文 | 古地理编图上下文条「参考 / 同屏 ▾」 | `对话框` | `对话框 / 向导` | `openReferenceOverlayDialog` 打开 `LayerTreeAddDialog` 叠加只读辅助参考图层 | `src/ui/paleomainwindow_commands.cpp::bindCommand(QStringLiteral("compose.overlayLayer"),` `src/ui/paleomainwindow_attach_data.cpp::LayerTreeAddDialog::promptAndAddLayers(` |
| `compose.splitMap2D` | 编图上下文 | 古地理编图上下文条「参考 / 同屏 ▾」 | `中央标签条（切换已有标签）` | `openDocument` | `openSplitMap2DView` 经 `openWorkspaceView` 新建联动 `map2d:compare:*` 视图并向右分屏打开 | `src/ui/paleomainwindow_commands.cpp::bindCommand(QStringLiteral("compose.splitMap2D"),` `src/ui/paleomainwindow_attach_data.cpp::openWorkspaceView(req, docId, tabTitle, paleo::docking::DockSide::Right);` |
| `compose.splitReferenceView` | 编图上下文 | 古地理编图上下文条「参考 / 同屏 ▾」 | `对话框` | `对话框 / 向导` | `openReferenceSplitPicker` 打开同屏对比与参考图层选择对话框 | `src/ui/paleomainwindow_commands.cpp::bindCommand(QStringLiteral("compose.splitReferenceView"),` `src/ui/paleomainwindow_attach_data.cpp::openReferenceSplitPicker()` |
| `view.openSeismicSectionTab` | 窗格 / 面板 | 工区数据 / 剖面联动 / Ctrl+K | `中央标签条（切换已有标签）` | `openDocument` | 按 `sectionId` 激活已有或新建 `seismic_section:<id>` 中央标签页 | `src/ui/paleomainwindow_undogroup.cpp::bindCommand(QStringLiteral("view.openSeismicSectionTab"),` `src/ui/paleomainwindow_undogroup.cpp::m_impl->m_workspaceDocuments->openDocument(docId);` |
| `view.openSeismicSectionSplit` | 窗格 / 面板 | 剖面联动 / Ctrl+K | `中央标签条（切换已有标签）` | `openDocument` | 调用 `openCompositePreset(kMapSeismicSplit)` 并绑定 `sectionId` 到地震剖面叶视图 | `src/ui/paleomainwindow_undogroup.cpp::bindCommand(QStringLiteral("view.openSeismicSectionSplit"),` `src/ui/paleomainwindow_undogroup.cpp::openCompositePreset(QString::fromLatin1(CompositePresetIds::kMapSeismicSplit));` |
| `view.focusOpenSeismicSectionTab` | 窗格 / 面板 | 剖面联动 / Ctrl+K | `中央标签条（切换已有标签）` | `openDocument` | 若 `seismic_section:<id>` 已打开则切换激活，否则无操作 | `src/ui/paleomainwindow_undogroup.cpp::bindCommand(QStringLiteral("view.focusOpenSeismicSectionTab"),` `src/ui/paleomainwindow_undogroup.cpp::if (m_impl->m_workspaceDocuments->isDocumentOpen(docId)) m_impl->m_workspaceDocuments->openDocument(docId);` |
| `view.openWellSectionTab` | 窗格 / 面板 | 工区数据 / 连井联动 / Ctrl+K | `中央标签条（切换已有标签）` | `openDocument` | 按 `sectionId` 调用 `openWellSectionTab` 打开或激活连井剖面页签 | `src/ui/paleomainwindow_wellsection.cpp::bindCommand(QStringLiteral("view.openWellSectionTab"),` |
| `view.focusOpenWellSectionTab` | 窗格 / 面板 | 连井联动 / Ctrl+K | `中央标签条（切换已有标签）` | `openDocument` | 按 `sectionId` 调用 `focusOpenWellSectionTab` 聚焦已打开的连井剖面页签 | `src/ui/paleomainwindow_wellsection.cpp::bindCommand(QStringLiteral("view.focusOpenWellSectionTab"),` |
| `view.projectSectionTo3D` | 窗格 / 面板 | 地震剖面对象右键 / Ctrl+K | `文档:三维地震` | `命令处理器` | 将指定/当前剖面投影到三维地震视图 | `src/app/plugins/seismicfeatureplugin_commands.cpp::QStringLiteral("view.projectSectionTo3D"),` |
| `seismicSection.setActive` | 窗格 / 面板 | 剖面联动 / Ctrl+K | `不切换中央` | `命令处理器` | 调用 `setActiveSection(id)` 更新当前活动地震剖面 | `src/app/plugins/seismicfeatureplugin_wiring.cpp::QStringLiteral("seismicSection.setActive"),` |
| `seismic.exportGeoJsonCsv` | 地震剖面 | 地震剖面对象右键 / Ctrl+K | `不切换中央` | `对话框 / 向导` | 选择导出文件并写出 GeoJSON 或点位/地层/区间 CSV | `src/app/plugins/seismicfeatureplugin_commands.cpp::QStringLiteral("seismic.exportGeoJsonCsv"),` |
| `seismic.exportPresentation` | 地震剖面 | 地震剖面对象右键 / Ctrl+K | `对话框` | `对话框 / 向导` | 导出当前剖面汇报展示图 | `src/app/plugins/seismicfeatureplugin_commands.cpp::QStringLiteral("seismic.exportPresentation"),` |
| `seismic.linkMarkerAsEvidence` | 地震剖面 | 地震剖面标注右键 / Ctrl+K | `不切换中央` | `命令处理器` | 将剖面标注点关联为解释证据 | `src/app/plugins/seismicfeatureplugin_commands.cpp::QStringLiteral("seismic.linkMarkerAsEvidence"),` |
| `seismic.publishGisLayer` | 地震剖面 | 地震剖面对象右键 / Ctrl+K | `不切换中央` | `命令处理器` | 将当前地震剖面发布为受管 GIS 图层 | `src/app/plugins/seismicfeatureplugin_commands.cpp::QStringLiteral("seismic.publishGisLayer"),` |
| `compose.sourcesink.addFromSeismicMarker` | 源汇 | 地震剖面标注右键 / Ctrl+K | `面:QGIS视图` | `showPage→showSurface` | 从地震标注点添加源点，成功后 `shellPtr->showPage("compose")` 切回地图面 | `src/app/plugins/mappingfeatureplugin.cpp::shell.bindCommand(QStringLiteral("compose.sourcesink.addFromSeismicMarker"),` `src/app/plugins/mappingfeatureplugin.cpp::if (res) shellPtr->showPage(QStringLiteral("compose"));` |
| `compose.sourcesink.jumpToOrigin` | 源汇 | 源汇检查器 / Ctrl+K | `不切换中央` | `命令处理器` | 跳转到源汇要素对应的来源对象位置 | `src/app/plugins/mappingfeatureplugin.cpp::shell.bindCommand(QStringLiteral("compose.sourcesink.jumpToOrigin"),` |
| `compose.sourcesink.realignOrigin` | 源汇 | 源汇检查器 / Ctrl+K | `不切换中央` | `命令处理器` | 将源汇要素位置重新对齐到来源对象 | `src/app/plugins/mappingfeatureplugin.cpp::shell.bindCommand(QStringLiteral("compose.sourcesink.realignOrigin"),` |
| `view.open.faciesMapping` | 窗格 / 面板 | 布局面板菜单 / 编图任务列表 / Ctrl+K | `文档:相图合成` | `openDocument` | `showPage("compose")` 后 `openDocument("faciesMappingDock")` 打开相图合成面板文档（PR-0.4 退场 dock 后补真实入口） | `src/ui/chrome/contexttoolbaractions.cpp::m_impl->m_workspaceDocuments->openDocument(QStringLiteral("faciesMappingDock"));` |
| `view.open.propertyModel` | 窗格 / 面板 | 布局面板菜单 / 地震任务列表 / Ctrl+K | `文档:属性建模` | `openDocument` | `showPage("compose")` 后 `openDocument("propertyModelDock")` 打开属性建模面板文档（PR-0.4 退场 dock 后补真实入口） | `src/ui/chrome/contexttoolbaractions.cpp::m_impl->m_workspaceDocuments->openDocument(QStringLiteral("propertyModelDock"));` |
| `shell.onClassificationChanged` | 内部编排 | 无命令面入口（地层分类应用后由插件触发） | `不切换中央` | `命令处理器` | 刷新层位 chip / 层段选择器 / horizonCombo / ConstraintPage 层位列表 | `src/ui/paleomainwindow_docks.cpp::bindCommand(QStringLiteral("shell.onClassificationChanged"),` |
| `ai.openConfiguration` | AI 助手 | AI 助手 dock「配置…」 | `对话框` | `命令处理器` | 打开 AI 助手模型与接口配置对话框 | `src/app/plugins/aiagentfeatureplugin.cpp::QStringLiteral("ai.openConfiguration"),` `src/ui/paleomainwindow_attach_shell.cpp::triggerCommand(QStringLiteral("ai.openConfiguration"))` |
| `python.generated_compute` | Agent / 批处理能力 | 无 Ribbon 入口（Agent / 批处理） | `无 UI 路由` | `无（能力宿主）` | 能力宿主执行计算，成果经任务 / 目录登记；不经 `showPage` / 文档类 | — |
<!-- u3-routing-registry:end -->

## 四、非命令入口（不在 CommandSpec，但会改中央）

这些入口不经命令分派器，登记在此以免误以为「只有命令能开文档」。本表不参与 CommandSpec 覆盖对账，只校验词表与证据。

<!-- u3-noncommand-registry:start -->
| 入口 | 触发方式 | 中央落点 | 路由机制 | 证据 |
| --- | --- | --- | --- | --- |
| 连井剖面面板「栅状图」按钮 `wellSectionFenceButton` | 面板内按钮 → `fenceRequested` | `文档:栅状图` | `openDocument` | `src/ui/paleomainwindow_wellsection.cpp::m_workspaceDocuments->openDocument(QStringLiteral("fence"));` |
| 左侧数据列表双击 / 激活资产 | `DataPage::assetActivated` → `DataPreviewTabs::openAsset` | `预览文档` | `预览文档登记` | `src/ui/datapreview/datapreviewtabs.cpp::showPageAsDocument(assetId, page, displayName.isEmpty() ? assetId : displayName);` |
| 导入确认「预览」/ 导入成功 | `hooks.previewAsset`、`PreviewDocService::assetImported` | `预览文档` | `预览文档登记` | `src/ui/paleomainwindow_attach_data.cpp::previewForImport->openAsset(assetId);` |
| 工程打开后的延后动作 | 先按会话恢复文档；恢复 0 个且无文档才开工区看板 | `预览文档` | `预览文档登记` | `src/ui/paleomainwindow_attach_data.cpp::preview->openProjectDashboard();` |
| 验证三向定位的连井滚动意图 | `ThreeWayLocator::bottomTabFocusRequested("correlation")` | `文档:连井剖面` | `openDocument` | `src/ui/paleomainwindow_attach_validate.cpp::m_impl->m_workspaceDocuments->openDocument(QStringLiteral("wellSectionDock"));` |
| 版本 / 图层的「资料图谱」请求 | 任务、图层树、实体面板 → `openDataGraph` | `预览文档` | `预览文档登记` | `src/ui/paleomainwindow_attach_data.cpp::m_previewTabs->openWorkspace(graph, tr("资料图谱"));` |
| Ctrl+Tab / Ctrl+Shift+Tab | `main.page.next` 循环 `m_visualizationTabs` | `中央标签条（切换已有标签）` | `原生动作` | `src/ui/paleomainwindow_shortcuts.cpp::m_workspaceDocuments->userActivateCurrent();` |
| 中央标签条点击 | `tabBarClicked` / `currentChanged` → `routeCurrent` | `中央标签条（切换已有标签）` | `原生动作` | `src/ui/workspacedockdocuments.cpp::connect(m_tabs, &QTabBar::currentChanged, this, &WorkspaceDockDocuments::onCurrentChanged);` |
| 会话恢复 | `WorkspaceDockDocuments::restoreSession` | `中央标签条（切换已有标签）` | `openDock` / `openDocument` | `src/ui/workspacedockdocuments.cpp::const bool opened = dock ? openDock(dock) : openDocument(entry.id);` |
<!-- u3-noncommand-registry:end -->

## 五、命令族覆盖小结

| 命令族 | 条数 | 中央落点分布 |
| --- | --- | --- |
| 工程（文件菜单 / 快速访问） | 11 | 不切换中央；`project.home` → 起始页；坐标 / 地图设置 → 对话框 |
| 页签切换 `view.stage.*` | 5 | 仅功能区页签（不切中央） |
| 打开任务视图 `view.open.*` | 7 | 面「地层对比」1；面「QGIS 视图」4（predict / constraint / seismicFacies / validate）；数据页中央（当前文档优先）1；停靠文档 1（VDB 数据交换） |
| 地层对比流程 / 编辑 / 视图与工具 `stratigraphy.*` | 13 | 全部面「地层对比」（先 `showPage("correlation")`） |
| 窗格 / 面板 `view.*`（params / attributeTable / releases / wellSection / sectionWorkbench / seismic3d / seismic2d / errorHistory / theme / density / more） | 11 | 停靠文档 3（连井剖面、地震剖面、三维地震）；底栏 3（属性表、发布记录、错误历史）；右栏 1（参数）；对话框 1（井震剖面设置）；不切换中央 3（深色模式、紧凑密度、更多菜单） |
| 地图导航 `map.*` | 6 | 不切换中央 5；面「QGIS 视图」1（`map.drawSeismicSection` 先 `showPage("constraint")` 再画剖面） |
| 资料导入 / 列表 / 预览 `data.*` | 13 | 预览文档 2（资料图谱、最大化预览）；其余不切换中央（导入成功后可间接开预览文档） |
| 预测 / 单因素 | 10 | 不切换中央（镜像右栏任务页按钮） |
| 编图 / 图件输出 | 11 | `compose.editBasis` → 面「QGIS 视图」；设计器独立窗口；地图册右栏；参考证据底栏；其余不切换中央 |
| 验证 | 2 | `validate.openSection` → 预览文档；`validate.run` 不切换中央 |
| 矢量编辑 `edit.*` | 21 | 不切换中央（编辑工具条原动作，作用于 QGIS 主画布） |
| Agent / 批处理能力 | 17 | 无 UI 路由 |

## 六、对账发现（只记录，不改行为）

| # | 发现 | 说明 | 建议 |
| --- | --- | --- | --- |
| 1 | **功能区页签 ≠ 中央文档** | `view.stage.*`（Ctrl+1..5）只 `raiseCategory`；Ctrl+Tab 才循环中央标签。快捷键注释已写明二者不是同一对象 | 保持；命令面板里 `view.stage.*` 标题已是「切到…页签」 |
| 2 | **打开任务视图会把中央切回「QGIS 视图」面** | `view.open.wellPrediction` / `singleFactor` / `seismicFacies` / `validate` 调 `showPage(predict/constraint/validate)` → `showSurface("compose")`。若用户中央正看着连井 / 地震文档，会被切回地图面 | 与设计稿「执行明确的显示动作才切换中央文档」一致（这些是明确显示动作）；若产品希望保留当前文档，另立项 |
| 3 | **停靠文档空条契约** | `view.wellSection` / `view.seismic2d` / `view.seismic3d` 在标签条为空时只显示 dock，不进中央（P1 选项，近程不做） | 保持契约 |
| 4 | **地图 / 编辑命令一般不回地图面** | `map.pan/zoomIn/zoomOut/zoomFull/identify` 与 `edit.*` 作用于 QGIS 主画布（例外：`map.drawSeismicSection` 显式 `showPage("constraint")` 切回地图面）；中央若是停靠 / 预览文档，工具激活但画面不可见 | 后续可评估是否在激活地图工具时切回「QGIS 视图」面；本 PR 不改 |
| 5 | **镜像命令不切中央** | 预测 / 单因素 / 编图链镜像右栏任务页按钮；从 Ctrl+K 触发时也不保证右栏可见 | 仅记录 |
| 6 | **预览最大化跳到最后一个预览** | `data.preview.maximize` 先 `activateLastPreview()`（U0/E11 跟进项 1） | 沿用 U0 建议，另议 |
| 7 | **Agent 显示适配器不在本登记** | Agent 通过显示适配器观察 / 应用已打开的停靠文档（`WorkspaceDockDocuments::stateFor`），不以 CommandSpec 命令开中央文档 | 未覆盖项，见第七节 |

## 七、未覆盖项

1. **Agent 显示 / 导航适配器**（`agentseismicdisplayadapter`、`agentwellsectiondisplayadapter`、`agentnavigationadapter` 等）：不经 CommandSpec 命令 id 打开中央文档，本表只在非命令入口表之外提及，未逐条登记。
2. **页面内按钮 / 右键菜单**：数据列表、图层树、连井面板内部按钮等非命令面入口，只登记了会改中央的主要几条（第四节）。
3. **Ribbon 页签点击本身**：鼠标点 Ribbon 页签只写 `paleo.ribbonPage` 属性，不切中央；未单列。
4. **Windows 原生走查**：盒子无 GUI，本记录为静态源码对账；未在 Windows 上逐条点命令核对中央落点。
5. **右栏内容随中央文档变化**（U2 后续）：本登记只到「中央落点」，不登记右栏栈。

## 八、维护方式与静态检查

- 登记表的机器可读部分由 HTML 注释标记圈定：`<!-- u3-routing-registry:start -->` … `<!-- u3-routing-registry:end -->`；非命令入口表与两张词表同理。
- `tools/check_command_view_routing.py`：
  1. **覆盖**：`src/services/commandspec.cpp` 每个 `{"id", CommandKind::…}` 在命令登记表恰好一行；登记表不得有 CommandSpec 外的 id；
  2. **词表**：「中央落点」「路由机制」列只能取第二节词表中的词条；
  3. **证据**：「证据」列每个 `路径::代码片段` 必须仍存在于该文件。
- 新增命令的步骤：在 `commandspec.cpp` 登记 → 在本表补一行（命令族 / 入口 / 中央落点 / 路由机制 / 证据）→ 跑 `python3 tools/check_command_view_routing.py`。
- 接入：CI lint「Source gates」步与 ctest `command_view_routing` / `command_view_routing_selftest`（与 `docs_drift` 同口径，纯 Python、无 Qt 依赖）。

## 九、验证

- `python3 tools/check_command_view_routing.py`：通过（初版：CommandSpec 125 条 = 登记 125 行；此后随命令增减，见下面带日期的记录）。
- 2026-12-12（PR-C，VDB 数据交换）：登记表新增 `view.open.vdbExchange` 一行、词表新增 `文档:VDB 数据交换`；CommandSpec 126 条 = 登记表 126 行，`python tools/check_command_view_routing.py` 通过（本地）。
- 2026-12-15（VDB 分体独立对话框）：登记表将 `view.open.vdbExchange` 拆分为 `view.open.vdbDownload`、`view.open.vdbUpload`、`view.open.vdbTransfers` 三条（落点 `对话框` / 路由 `对话框 / 向导`），对应独立下载、上传与传输记录对话框。
- `python3 tools/check_command_view_routing.py --selftest`：通过（合成夹具：缺登记 / 多余 id / 重复 / 词表外落点 / 词表外路由 / 证据失效均能打红）。
- 反向验证：临时从登记表删去 `view.wellSection` 一行 → 报「CommandSpec 有而登记表缺」；临时把证据片段改名 → 报证据找不到（验证后已还原）。
- `tools/check_docs_drift.py`、`tools/check_ci_scripts.py`：见 PR 说明。
- 未编译 Qt 目标、未跑 Qt 测试：本 PR 不改 C++ 源码。
