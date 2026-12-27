# 交接：QGIS 原版矢量编辑 + 源汇 + 古地理图数据接口

日期：2026-12-27（批 1–4 全部完成并提交后更新）。接手者：先读 §0 和 §3.3 总验收表。

---

## §0. 三十秒版本

- **任务**：编图与源汇的矢量编辑改用 QGIS 桌面版原版工具（尽量还原），编辑成果存回工程内古地理图库并登记到 Data_service 图件接口。
- **权威计划**：`docs/designs/QGIS_NATIVE_EDITING_PLAN.md`（119 行，通读，按它执行）。本文件只补充执行状态、上游行为陷阱和环境坑；**冲突时以设计文档为准**。
- **当前进度**：四批**已全部完成并提交**（分支 `codex/qgis-native-editing`）：批 1（`83f90e78`）、批 2（`52641662` + `f6798dc2`）、批 3（`c4fa80ab`）、批 4（`3fd50379`）。未推送、未开 PR；提 PR 前按 `AGENTS.md` 执行 `git fetch && git rebase origin/master` 并重跑源码门禁。
- 用户沟通用中文。commit/代码注释风格随仓库。

## §1. 已裁决事项（不用再问用户）

1. "古地理图数据接口" = **工程内古地理图库（PaleoMapLibrary）+ Data_service 的 GeologicalMap 图件登记接口**。VDB 沉积相（VDB_504）文件格式未确认，**本次明确不做**（设计文档 §5 末行）。
2. 工具引入方式：vendor QGIS `final-4_2_3`（`b041a18904`，GPL-2.0-or-later）的 `src/app` 原文件进 `vendor/qgis_editing/`，沿用 `vendor/qgis_attribute_table` 先例。原文件改动逐条记录在 `vendor/qgis_editing/README.md`。
3. 编辑会话语义见设计文档 §2.3：普通图层和源汇图层可同时编辑，工具条跟随当前图层；约束图层和相面副本仍独占。
4. 撤销：跨图层手势台账（§2.2），按撤销栈观察分组，不包装写入点。
5. 源汇 schema 升 v3：汇改 MultiPolygon 带内环多部件（§3）；`feature_id` 在编辑命令内补号。
6. 许可证：GPL vendor 代码已在 `tools/check_release_licenses.py` 登记。

## §2. 仓库地形

- **worktree**：`C:\Users\wangj.KEVIN\projects\paleo_workstation-map-edit`，分支 `codex/qgis-native-editing`。
- **主仓**：`C:\Users\wangj.KEVIN\projects\paleo_workstation`。主 checkout 有与本任务无关的脏状态（`M vendor/Data_service` 等），**不要动、不要清理**。
- worktree 内 `vendor/Data_service` 子模块在 `26e34f28`，不要碰。
- 基线 SHA：`3ea840c9`；批 1：`83f90e78`；批 2：`52641662`；批 3：`c4fa80ab`；批 4：`3fd50379`。

## §3. 批 1 完成状态（已提交 `83f90e78`）

**测试结果**（`.build/win-dev`，vendor PATH + `QT_QPA_PLATFORM=offscreen` + `QGIS_PREFIX_PATH`）：

| 套件 | 结果 |
|---|---|
| `tst_native_editing` | **28 过 / 0 败 / 1 跳过**（跳过的是 trim/extend，原因见 §4） |
| `tst_edit_gesture_journal` | **12/12 过**，含 undo-limit 截断、非连续块等边界测试 |
| 变异检查 | 禁掉 `closeGesture` 的 marker 创建 → 恰好 5 个台账测试失败；恢复后 12/12——台账机制确实承重 |
| `tst_attributetablehost` / `tst_faciespartition` / `tst_edittools` | 全部 Pass（基线回归无破坏） |

**源码门禁**：layering（含 --strict）、qgis_spread（14=baseline）、file_budget --strict（306=baseline）、i18n、release_licenses 全绿；`module_sources` 已重新生成（顺手修了 master 上 5 个存量过时条目）。`layering_transitive` 的 44>43 / 36>35 与 pristine master 完全相同，是预存红，未恶化。

**交付内容**：`vendor/qgis_editing/`（原版工具 + COPYING + README）；`src/qgis/` 新增 `nativeeditinghost`（QgisApp 替身单例）、`editgesturejournal`（跨层手势台账）、`nativeedittools`（工具工厂 + §2.4 图层策略表）、`nativelayertools`；新静态库 `paleo_qgis_editing`；测试 `tests/qgis/{nativeeditingtestharness.h,tst_native_editing.cpp,tst_edit_gesture_journal.cpp}`。

**已修复的评审问题**（实施报告 + 抽查确认，供了解设计意图）：stopEditing 不再静默丢未保存缓冲；userInputBar/messageBar 用 QPointer 持有、宿主析构时仅删仍无父对象者；status hint 驱动 userInputBar 可见性（监听 QgsStatusBar 内部 QLineEdit 的 textChanged，因 QgsStatusBar 无消息变化信号）；台账收口时按图层给[首条命令槽位→栈顶]整段打标（抗非连续块）；undo-limit 截断按"到达栈底即完整"处理（`effectiveRun`/`undoneRun`）；describe 仅多图层时追加图层数；中文串全过 tr；watchProject 切工程时 unwatchAll 断连清场；图层在手势中途被删导致悬垂 command 指针的崩溃已修。

## §3.1 批 2 完成状态（已提交 `52641662`）

**交付内容**（44 个文件，+2872 / -6306，净减 3434 行）：

- `PaleoEditingToolbar`（拆出 `src/ui/edittools/editingtoolbar_native.cpp`）接入 `QgisNativeEditingHost`、`QgisEditGestureJournal` 与 `paleo::nativeedit` 工具工厂/操作；支持多普通图层同时编辑并接管服务会话（独占约束/相面图层仍锁定）。
- `PaleoAddFeatureTool` 改以 `QgsMapToolDigitizeFeature` 为基类，支持直线/圆弧/流式/贝塞尔/NURBS/参数化形状绘制与「绘制后填写属性」开关；删除手写 `PaleoVertexTool` / `PaleoMoveTool` / `PaleoReshapeTool` / `PaleoSplitFeatureTool` / `PaleoRingTool` 及 `src/ui/edittools/vertexeditortools.{h,cpp}`、`vertexpartitionvalidation.cpp`。
- 壳层迁移：`WorkbenchContextToolbar` 编辑态工具组（`保存/放弃 · 添加▾ · 节点▾ · 移动▾ · 删除▾ · 分割▾ · 合并▾ · 几何▾ · 剪贴板▾ · CAD · 相面▾ · 源汇▾`）、`WorkbenchShell` 右侧停靠分栏承载 CAD（`F4`）与 `QgsVertexEditor` 节点表、`EditingSnappingStrip` 右端接入 `userInputBar`；新增 27 条 `edit.*` 命令（`commandspec.cpp`/`commandplacement.cpp`/`ribbonpanels.cpp`/`paleo_en.ts`）。
- 同步收紧基线：`tools/file-budget-baseline.txt` -2 条，`tools/ui-token-baseline.txt` `318 436` → `316 434`（删 `vertexeditortools.cpp` 死例外）。

**批 2 关键修复**：

- `src/qgis/editgesturejournal.{h,cpp}`：修复 `commitChanges()`/`rollBack()` 销毁 `editBuffer` 前清空 `undoStack` 触发 `flush → closeGesture` 时的 `QUndoCommand` 悬垂 UAF（缓存 `Pending::title` 并校验 `stackContains`）；新增非冲刷查询 `peek()` 供 `PaleoEditingToolbar::describeCanvasUndo()` 在 `QUndoStack::indexChanged`/嵌套宏活跃期使用，避免提前拆散跨层手势或触发 `cannot undo in the middle of a macro`（`describe()` 保持隐式 flush 语义）。
- `src/qgis/nativeeditinghost.cpp`：`userInputBar` 改为构造期传入 `Qt::ToolTip` + `Qt::NoFocus` + `WA_ShowWithoutActivating`，避免未挂父时抢焦点或后续 `setWindowFlag` 触发 `setParent` 清焦点。
- `src/ui/edittools/editingtoolbar.cpp`：`startEditing()` 预登记 `mManagedSessions.insert(target)`，防止同步 `editingStarted` 信号把刚开启的会话误判为外部编辑而重置绘制方式。
- `src/ui/edittools/editingtoolbar.cpp`：`mRetiredTools` 列表保证旧 native map tool 先于 `mNativeHost`/`mCadDock` 析构（消除 `tst_snapping_topology_tools` 退出堆损坏）。
- `src/ui/edittools/editingtools.cpp`：`digitizingCanceled` 与 `cancelClick` 均检查 `targetLayer() && targetLayer()->isEditable()`，锁定图层拒绝不误发 `editAborted`。
- `src/ui/chrome/workbenchcontexttoolbar.{h,cpp}` & `chromeprimitives.cpp`：编辑态折叠 `edit.mode` 为图标、隐藏 `map.drawSeismicSection`/`view.attributeTable`、修复 `edit.cad` 图标（`cadtools/cad.svg` + `misc/tool`）并在 `syncLeftHostSize()` 刷新子布局，解决 `tst_workbench_p5_views` 溢出。

**验证结果**（`win-dev`，`CCACHE_DISABLE=1`，`QT_QPA_PLATFORM=offscreen`）：

- **13/13 ctest 套件全部通过**（`Total Test time = 448.71 sec`）：`tst_snapping_topology_tools` (6.80s)、`tst_mappingworkbench` (311.12s)、`tst_composeworkflow` (13.27s)、`tst_constraintediting` (46.20s)、`tst_native_editing` (17.21s，保留 `trimExtendLine` `QSKIP`)、`tst_edit_gesture_journal` (5.48s)、`tst_edittools` (21.73s)、`tst_shortcuts_shell` (4.34s)、`tst_commandregistry` (0.50s)、`tst_shortcutregistry` (0.31s)、`tst_workbench_chrome` (7.47s)、`tst_workbench_p5_views` (8.94s)、`tst_commandshell` (5.20s)。
- **11/11 严格源码闸门全部通过**（`TOTAL_FAILED=0`）：`file_budget --strict` (304/304)、`layering --strict` (0 违规 / 92)、`layering --qgs-audit --strict` (13/13)、`qgis_spread --strict` (14/14)、`i18n`、`ui_tokens --strict` (434/434, 0 违规)、`ui_invariants --strict` (0/0)、`giant_lib_sources --strict`、`ui_target_sources --level error`、`test_link_policy --level error`、`module_sources --check` (95 模块 / 2109 源)。

## §3.2 批 3 完成状态（已提交 `c4fa80ab`）

**交付内容**（35 个文件，+3334 / -478）：

- **域与存储**：`src/domain/sourcesink/sourcesinksystem.{h,cpp}` 升至 `kSchemaVersion = 3`，汇升级为 `MultiPolygon` 多部件带内环并带 `SinkOriginKind`/`SinkOriginProvenance`，兼容 v1/v2 自动升级；`src/catalog/sourcesinkstore.{h,cpp}` + `sourcesinkstore_export.cpp` 写入 `wkbMultiPolygon` 与 `origin_*` 列并支持 `needsWorkingCopyUpgrade()`。
- **QGIS 原生会话与取汇**：`src/qgis/sourcesinknativesession.{h,cpp}` 接入 `QgisEditingService *` 实现延迟 `startEditing`、编辑命令内嵌套宏 `feature_id` 补号（撤销/重做期不补号、保存前补齐）、provider 直写 provenance；`src/qgis/sourcesinkrotationedit.{h,cpp}` 接入 `setLayerEditStarter`；新增 `src/qgis/sourcesinkfaciesimport.{h,cpp}` 支持从选中相面要素取汇（保留内环、多部件、CRS 转换与 SHP 10 字符截断字段别名 `facies_cod`/`microfac`/`facies_nam`/`facies_lab`）。
- **工作流 / UI / 命令**：`compose.sourcesink.importSinkFromFacies` 接入 `SourceSinkInspectorWidget`（`ssInspectorImportFaciesBtn`、`N部/M孔`、`来源已更新`/`来源已缺失`）及 `"源汇▾"` 菜单；补充英文译文 `translations/paleo_en.ts`。
- **验证**：18/18 ctest 套件通过（含 `tst_sourcesink_model/store/qgis/workflow/ui`、`tst_mappingworkbench`、`tst_edittools`、`tst_native_editing` 等）；11/11 严格源码门禁 `TOTAL_FAILED=0`。

## §3.3 批 4 完成状态与 §6 总验收表（已提交 `3fd50379`）

**交付内容**（20 个文件，+1727 / -86）：

- **底座图件接口**：新增 `src/io/areamodelmaps.{h,cpp}` + `areamodelmaps_internal.h`（底层调用落在既有 `src/io/areamodel.cpp`，不改 `vendor/Data_service` 子模块，`paleo-data-include` 基线保持 92）；路径统一相对 `artifacts/metadata/area-model`；支持按资产 ID 幂等更新（`mapId` 不变）与外部图件筛选。
- **预览渲染与幂等修复**：`src/qgis/paleomapsource.{h,cpp}` 新增 `renderPreviewPng(..., overwrite)`（默认 `true`，同步传 `false`：预览 PNG 已存在时跳过重绘但仍读取一致的图层名与短 CRS，修复二次同步因短 CRS vs 完整 WKT 差异重复写入的缺陷）。
- **图库回存与 UI**：`src/workflow/paleomaplibrary.{h,cpp}` 新增 `storeEdited()`、`findSourceMapAsset()`、`versionHasManualEdits()`、`syncAreaModelMaps()`、`hasAreaModelMaps()`、`listExternalAreaMaps()`；`src/workflow/paleomapimport.cpp` 拒绝覆盖含人工编辑的当前版本并支持 `titleOverride`；拆分 `resolveExistingVersion()` 与 `paleomainwindow_paleomaps.cpp` 对话框辅助函数，`tools/file-budget-baseline.txt` **收缩 304 → 303**。注册 `compose.library.store` 至 `"输出▾"`；导入古地理图对话框新增 `"从数据底座选取…"`。
- **视觉检查修复**：`src/services/commandplacement.cpp` 将 `compose.sourcesink.importSinkFromFacies` 的 `editModeOnly` 设为 `true`（与同组 `drawSource`/`drawSink`/`editAzimuth` 一致），修复其被 `workbenchcontexttoolbar.cpp` 过滤未出现在 `"源汇▾"` 菜单中的问题；已在 `batch4_light_sourcesink_menu.png` / `batch4_dark_sourcesink_menu.png` 复核确认。
- **验收测试**：`tests/io/tst_areamodel.cpp` 新增 `geologicalMapSyncFindIdempotencyAndRelativePathPortability`；`tests/qgis/tst_paleomaplibrary.cpp` 新增 `storeEditedUpdatesSourcePreservesRawRefBlocksNormalizeAndRealD61`（使用真实 `D61_historical_facies_map.shp`，校验编辑中/待登记拒存、更新来源版本不增资产、重复导入原件判“内容未变”、拒绝重整理三级相、另存新图件及底座同步幂等）。

**§6 总验收矩阵**：

| 验收项 | 状态 | 证据 / 说明 |
|---|---|---|
| 原版工具 | 通过（1 跳过） | 批 1/2：`tst_native_editing` 28 过 / 1 `QSKIP`（`trimExtendLine`）；`tst_edittools` 全过 |
| 拓扑 | 通过 | 批 1/2：`tst_edit_gesture_journal` 12/12、`tst_snapping_topology_tools` 全过 |
| 相面 | 通过 | 批 2/3/4：`tst_mappingworkbench` (350.29s)、`tst_composeworkflow` (14.71s) 全过；真实 D61 拓扑守卫拦截破坏无缝分区的平移编辑 |
| 源汇 | 通过 | 批 3：`tst_sourcesink_*` 全过；`tst_sourcesink_ui` 5.39s 复跑通过 |
| 图库 | 通过 | 批 4：`storeEditedUpdatesSourcePreservesRawRefBlocksNormalizeAndRealD61` 使用真实 `D61_historical_facies_map.shp` 通过 |
| 底座 | 通过 | 批 4：`tst_areamodel`（含 `geologicalMapSyncFindIdempotencyAndRelativePathPortability`）9.18s 通过 |
| 旧数据 | 通过 | 批 3：v1/v2 自动升级及工作副本升级测试通过 |
| 门禁与截图 | 通过（注记见下） | 11/11 严格源码门禁 `TOTAL_FAILED=0`（`file_budget` 基线 304 → 303）；`tst_commandregistry` / `tst_commandshell` / `tst_workbench_chrome` / `tst_workbench_p5_views` / `tst_project_paleomaps` 全过；浅深色截图已核查（编辑工具条、`源汇▾`、`输出▾`、源汇检查器、古地理图导入对话框） |

**已知预存/环境注记（与批 4 改动无关）**：

1. `tst_paleomaplibrary` 在 Windows 下全量运行为 37 过 / 3 败：`existingMapMissingCompanionDoesNotPublish` 与 `schemaChangeRegeneratesFromRawAndAmbiguousNamesRequireParents` 均因 `QFile::remove` 命中 Windows 共享锁（`另一个程序正在使用此文件`），未改动相关生产路径（`inspect`/`normalizeFacies`/`declareMaps`）；`existingMapNormalizationDialogRunsTheRegisteredMapFlow:409` 仅在设 `PALEO_PALEOMAP_QA_DIR` 时断言旧按钮 `panelsMenuButton` 失败。
2. `tst_native_editing::trimExtendLine` 保留 `QSKIP`（见 §4.5 与 §10.1）。
3. configure 仍提示 worktree 缺失 `office-editor`（`vendor/ranuts-document`），未动主仓、未建 junction；发版前按 `BUILDING.md` 补齐。

## §4. 上游行为陷阱（批 2 接线必须知道）

这些是批 1 实测得出的原版工具行为，**与直觉不符，写集成代码和测试前必读**：

1. **节点工具交互是 按下-松开-移动-点击**（click-release-move-click），不是 press-drag-release。测试 harness 的 `vertexDragTo` 已按此写。
2. **形状工具在第二点用右键完成**，不是第二次左键：左键定中心/角点 → 移动生成橡皮筋 → **右键完成**（capture 随即 finalize，不需额外右键）。且 `setCurrentCaptureTechnique`/`setCurrentShapeMapTool` 必须在 `canvas.setMapTool` **之前**设置，激活钩子要接上形状工具。
3. **`QgsMapToolDigitizeFeature` 自己不加要素**——只发 `digitizingCompleted` 信号，在编辑命令内加要素是调用方的责任（QgisApp 里就是这么接的）。**外壳/工具条迁移时必须自己接这个信号进编辑命令**，批 1 测试里是显式接线的范例。
4. **偏移曲线**：第二次点击按点击位置算偏移，可能吸回源线（offset 0 = 静默取消）；测试里提交点击要关捕捉。
5. **修剪延伸无法用合成事件驱动**：`QgsMapToolTrimExtendFeature` 硬编码 `snapToMap(…, relaxed=true)`，relaxed 路径走异步 `QgsPointLocatorInitTask`，在测试 harness 里永远匹配不上（非 relaxed 的同坐标捕捉正常）。根因未完全定位，可能是任务管理器完成握手需要真实事件循环。**测试带详细 QSKIP——这是唯一跳过的测试**。待决：投入真实事件循环 harness，或接受跳过（见 §10）。
6. **`QUndoStack::setUndoLimit` 只在空栈上有效**（Qt 限制）——测试设计受其约束。
7. 旋转可用鼠标和输入框两路提交；缩放/简化/偏移目前各测一路。剩余鼠标提交排列是否补测，批 2 时判断。

## §5. 批 2/3/4 补充上下文（设计文档之外的审计事实）

**批 2（工具条迁移）要注意的现有机制**：

- `PaleoEditingToolbar`（`src/ui/edittools/editingtoolbar.cpp`）现在管：工具生命周期、图层选择、保存/放弃、撤销重做、捕捉控件、拓扑开关、业务门控。
- **证据门**：mutation guard 会打开证据/依据面板，未启用手工解释依据前阻止编辑——迁移后必须保留。
- **层位范围**：编图层位是 `AreaRules::active().sequenceBoundaries` 的界线名；地层单元是相邻界线对，不是界线名本身。
- 相面分区图层要求拓扑编辑，走专用 split/paint/merge facies 操作——§2.4 策略表已体现，普通几何工具对相面只放开"当前图层节点编辑（强制拓扑）"。
- 约束图层走 typed constraint 工作流 + store-aware 会话。
- `PaleoUndoStack` 包装被监视图层的原生 undo 栈，强制单编辑图层模型，存在未保存命令时拒绝切图层——与 §2.3 新多图层语义的关系是批 2 的核心改造点。
- 现有自写工具按 §2.4 末段处理：`PaleoAddFeatureTool` 改以 `QgsMapToolDigitizeFeature` 为基类 + 新增"绘制后填写属性"开关（默认关）；`PaleoVertexTool`/`PaleoMoveTool`/`PaleoReshapeTool`/`PaleoSplitFeatureTool`/`PaleoRingTool` 和节点编辑占位件删除；单击删除及候选菜单保留。
- CAD 停靠窗已创建但一直隐藏无入口（`editingtoolbar.cpp` `sharedCadDock`）——§2.5 给它 F4 入口；面板和节点表进右侧停靠区；数值输入框放捕捉条右端。
- 界面布局（§2.5）：`编辑 · 选择 · 添加▾ · 节点▾ · 移动▾ · 删除▾ · 分割▾ · 合并▾ · 几何▾ · 剪贴板▾ · CAD`，其后是现有相面和源汇菜单。图标用 QGIS 主题图标，菜单文字用中文源串。

**编图版本 provenance 已有机制**：`MappingWorkbench::record` 发布 artifact 前附 evidence record（输入版本、方法/模型/参数指纹、支撑输入、软件版本）。编辑产生的版本登记继续走这条路，别另起炉灶。

**批 3（源汇）现状关键事实**：

- 域契约 `src/domain/sourcesink/sourcesinksystem.h`：asset type `source_sink_system`，schema v2；源=点 + 属性 `azimuthDeg`∈[0,360) 顺时针自北；汇=闭合多边形；绑定 SequenceFramework unit。
- 持久化 `src/catalog/sourcesinkstore.cpp`：受管 GPKG，层 `sources`/`sinks`/`source_sink_meta`；工作副本在 `artifacts/working/source_sink/{draftId}/source_sink.gpkg`；导出 GPKG/SHP/GeoJSON。
- `SourceSinkNativeSession` 已直接挂源/汇 `QgsVectorLayer` 写原生编辑缓冲；Windows 上原子替换 GPKG 前可能要 unload 同步图层（文件句柄阻塞 rename/delete）。
- 现有自定义旋转手柄编辑源方位——§2.1"不引入点符号旋转"即因此；注意 §2.4 表中"旋转"对源汇图层是"是"：旋转工具作用于几何，方位角语义在属性，别混。
- 已知 bug（§1 事实 5）：`stampMissingExternalMetadata` 在编辑命令外补 `feature_id`，撤销循环——§3 修法：编辑命令内补号，撤销/重做期间不补，保存前补齐。
- 源汇会话目前打开后直接对两层 startEditing，工具条视其为"外部会话"全部禁用编辑工具（§1 事实 3）——§2.3 修法：改为首次写入时才进编辑，工具条可接管服务开启的会话。
- D61/D62/D63 三张真实图各有 1 个带内环的相面——v3 升级和"从古地理图取汇"的测试素材。

**批 4（图库 + Data_service）关键事实**：

- 导入管线：asset type `paleogeographic_map`；RAW bundle 保留完整 SHP sidecar + hash；矢量微相多边形可整理为受管 DERIVED `facies.gpkg`；normalized 元数据含 `kind=existing_paleomap`、`paleomap=true`、`group=05_PaleoMap`、`mapping_product=true`、horizon、源 RAW 版本、bundle SHA、method `existing-paleomap-hierarchy-v2`。非空间图片/PDF 只是参考材料。
- 可编辑人工解译是独立目录产品：`edited_facies`、`composed_facies`、`facies_polygons`——导入的 `paleogeographic_map` 别与可编辑工作副本混为一谈。
- Data_service `GeologicalMap` 字段：`mapId/mapName/mapType/areaName/stratigraphicNames/imagePath/sourceFile/coordinateSystem/georeferenceStatus/georeferenceFile/description`；`georeferenceStatus`：-1 未验证 / 0 无有效配准 / 1 已验证；服务方法 `findMaps/readMap/saveMap`。主程序目前**完全没有调用**这三个方法（§1 事实 8）。
- **矢量几何的权威存储永远是 QGIS/GPKG/受管版本**；Data_service 只带身份、元数据、来源引用。别把多边形语义塞进无类型字符串，别假装图片配准记录是矢量几何。
- §5 登记口径：预览 PNG + 受管矢量文件作 sourceFile + georeferenceStatus=1；按资产标识找已有记录更新、`mapId` 不变；时机为导入/存图库/开工程后后台比对补齐；无底座库或工程只读时跳过；失败写日志并提示，不影响图库。
- §4 `storeEdited()`：能从版本链找到来源图件时默认存为该图件新 DERIVED 版本，也可另存新图件；沿用来源原件引用和整理策略标记（重复导入同一原件判"内容未变"）；当前版本含人工编辑时"整理三级相"拒绝执行；副本在编辑或有未完成登记时先提示保存；命令 `compose.library.store` 位于"输出▾"。

## §6. 后续收尾（如需提 PR）

1. 如用户要求提 PR：先 `git fetch && git rebase origin/master`，rebase 后重跑 11 项源码门禁与受影响测试。
2. 未经用户要求不要 push、不要开 PR、不要合并。
3. VDB 沉积相（`VDB_504`）仍按设计文档 §5 明确不做。

## §7. 环境与构建

```powershell
# 配置+构建（worktree 根目录）：
pwsh -NoProfile -File scripts/build.ps1 -Preset win-dev `
  -QgisPrefix "C:\Users\wangj.KEVIN\projects\paleo_workstation\vendor\osgeo4w" `
  -OrtPrefix "C:\Users\wangj.KEVIN\projects\paleo_workstation\vendor\onnxruntime"
```

- **必须 `CCACHE_DISABLE=1`**：ccache 4.14.4 遇中文注释文件崩 `std::filesystem_error: Cannot convert character sequence`。
- 时长：全量冷构 ~68 分钟；noop 增量 ~3.6s；改一个 cpp ~5.8s。批 1 后构建树已是热的，增量编译很快。
- 构建树 `.build/win-dev`；测试环境脚本 `.build/win-dev/testenv.ps1`；增量编译也可 `ninja -C .build/win-dev`（需 MSVC 环境，实施者 source 了 `/tmp/msvc-env.sh`，该文件可能已不存在，优先用 build.ps1）。
- 单跑测试：`./tst_x.exe [fn] -o log,txt`，env 需 `PATH` 含 `osgeo4w/bin;osgeo4w/apps/qgis/bin;osgeo4w/apps/qt6/bin;.build/win-dev/bin`，`QT_QPA_PLATFORM=offscreen`，`QGIS_PREFIX_PATH` 指向 osgeo4w/apps/qgis——或直接用同 env 的 ctest。
- 并行度 ≤ 8。严禁仓内建 `build*` 目录、严禁 worktree 内建 junction（configure 期 `extra-install.cmake` 自动建到本树内 `vendor/ranuts-document` 的那个除外）。
- configure 若警告 office-editor 缺失：把主仓 `vendor/ranuts-document` symlink 过来或指 `PALEO_OFFICE_EDITOR`。不堵批 2/3，但最终交付别带警告。

## §8. 测试与门禁基线

**两处预存红**（pristine master 上就红，与本任务无关，不要替它们改业务代码）：

1. `layering_transitive`：`heavy_edges 44 > baseline 43`，`heavy_tus 36 > baseline 35`（批 1 后数值未变）。
2. `module_sources`：master 上 5 个存量源过时——**批 1 重新生成 module-sources.json 时已顺手修复**，这项在分支上应该已转绿，核验一下。

**测试怪癖**（Windows 本机实测）：

- 直跑测试 exe 即使通过也可能无控制台输出——**用 ctest** 或 `-o file,txt` 后读文件。
- git-bash 快速连发直跑偶发假 `rc=127`/缺 DLL；ctest/pwsh 可靠。
- 批 runner 命名：`tst_edittools` → `tst_edtool_grp_batch.exe`，`tst_commandregistry` → `tst_services_infra_contract_batch.exe`，`tst_layerservice` → `tst_svcqgisapp_grp_batch.exe`。
- Windows NativeFormat 走注册表不受 env 控制，Windows 侧测试保持串行。

**门禁纪律**（AGENTS.md）：本地验证为准，**永远不等待/查询 CI**；开 PR 前先 `git fetch && git rebase origin/master` 再重跑源码门禁；file_budget/layering 基线只缩不涨；新增 ui 源注意 `docs/build-gate.md` 组件归属；`src/qgis` 新文件头三行要 `// 层：QGIS 封装`。

## §9. 红线汇总

- 不动主 checkout 的脏状态；不在 worktree 建 junction；不 `git worktree remove --force`；不推非工作分支；不自行合并 PR；不等 CI。
- vendor 原文件改动只允许设计文档 §2.1 列的两类，逐条记进 `vendor/qgis_editing/README.md`。
- `topologygesture` 在设计文档明确迁移前保持原样。
- 源汇/编图业务门控（证据门、层位范围、只读/忙检查、相面专用操作）迁移中**必须保留**——还原的是工具行为，不是放开业务规则。
- 旧数据兼容：v1/v2 源汇工程必须能打开、编辑、保存（验收表）。
- 台账的 undo/redo 原子性不许退化：一次手势跨多层时，任一参与层栈不匹配就拒绝并指出图层，不许部分撤销。

## §10. 待决项（可问用户，也可按判断先走后报）

1. **trim/extend 测试跳过**：投入真实事件循环 harness 驱动 relaxed snapping，还是接受跳过？工具本身已 vendor 且启用逻辑有覆盖，缺的只是端到端画布事件测试。建议：接受跳过，在验收表中注明人工验证该项。
2. 旋转/缩放/简化/偏移的鼠标+输入框提交排列是否补齐（目前各至少覆盖一路）。
3. 批 2 完成后是否先给用户看一次界面效果再继续批 3（涉及工具条布局变化，§2.5）。
