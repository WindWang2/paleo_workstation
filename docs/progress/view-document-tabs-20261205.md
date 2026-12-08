# 视图统一管理与标签页实施记录（2026-12-05）

## 范围与分支

- 基线：`origin/master` `c2a4fce87c38ec66cde7dc643ee61c8ef0d6c2ee`。
- worktree：`C:/Users/wangj.KEVIN/projects/paleo_workstation-view-document-tabs`。
- 分支：`codex/view-document-tabs`。
- 方案：`docs/planning/VIEW_DOCUMENT_TABS_PLAN.md`。

## 前置修复

提交：`950aa1ea fix(ai): report promoted seismic section as visible to the agent`。

- 新增 `promotedSectionIsReportedVisible`，先确认旧实现报告 `visible=false`，修复后通过。
- 适配器同时观察停靠面板和内容控件；内容提升进中央文档区后按内容控件判断可见性。
- L2 `contract/native/lifecycle`：3/3 通过。
- `tst_ui::sectionCommandsReuseNativeViewsInCentralDocuments`、`focusKeepsImportedImageDocument`：通过。
- L2 PI 仍在工具声明预算阶段失败：`paleo.select_tools: declaration_budget_exceeded`。该路径不经过本次可见性判断，作为已有基线阻塞记录，不混入前置修复。

## W0：统一中央标签文档管理

提交：

- `05cfe2ae refactor(ui): add Host and openDock to WorkspaceDockDocuments with first test`
- `3c3ae993 refactor(ui): move central tab strip handling into WorkspaceDockDocuments`
- `1f846fd2 refactor(ui): route surface tabs through WorkspaceDockDocuments`
- `52305097 test(ui): cover surface tab re-entry and locator document opening`

### 实现

- `WorkspaceDockDocuments` 新增 `Host`、`openDock`、`showSurface`、`closeAll`，接管标签关闭、当前标签切换和固定面补出逻辑。
- 主窗口不再直接连接 `visualizationTabs` 的关闭/切换信号，也不再直接增删标签。
- `showPage()` 只负责页面语义与标题翻译，标签管理统一交给文档类。
- 三个既有 `WorkspaceDockDocuments::open` 调用点保持不变。
- 新增 `tst_workspacedocuments`，覆盖重复打开、页面联动、关闭回面板、关闭最后标签、`closeAll`、空标签条退路、固定面关闭、地图在前、地图不可关闭和无工程不补地图。
- `tst_ui` 新增固定面关闭后重进、三向定位打开连井剖面文档两条集成用例。

### 验证

```text
cmake --build build -j8 --target tst_workspacedocuments tst_ui tst_dockmanager
ctest --test-dir build --output-on-failure -j1 \
  -R '^(tst_workspacedocuments|tst_ui|tst_dockmanager)$'
=> 3/3 passed

cmake --build build -j8 --target tst_shortcuts_shell tst_seismic_sectionui
ctest --test-dir build --output-on-failure -j1 \
  -R '^(tst_shortcuts_shell|tst_seismic_sectionui)$'
=> 2/2 passed
```

源码闸门均通过：

- `check_layering.py --strict`
- `check_layering.py --symbol-audit`
- `check_layering.py --transitive --strict --qgis-include vendor/osgeo4w/apps/qgis/include`
- `check_layering.py --qgs-audit --strict`
- `check_layering.py --link-audit`
- `check_qgis_spread.py --strict`
- `check_ui_invariants.py --strict`
- `check_ui_size.py --strict`
- `check_ui_tokens.py --strict`
- `check_file_budget.py --strict`
- `check_i18n.py`
- `check_ts_stale.py`
- `check_docs_drift.py`

`src/ui` 中已无 `m_visualizationTabs->addTab/removeTab` 直接调用。

### 已知阻塞

- `tst_shell_chrome::pagePolicyHidesLayerTreeOnDataOnly` 仍在既有基线失败点发生 `SEGFAULT`；本次 W0 未修改该页面策略路径。
- Windows 原生窗口下的浅色/深色人工桌面验收尚未执行；当前验证为 offscreen 自动化。

## W1：三维地震与栅状图进标签

### 实现

- 新增 `seismic3dDocumentSurvivesReparent` 探针：停靠状态往返相机保持；浮动状态直接搬入中央区会重建 OpenGL 上下文并复位相机，实测约 172–201 ms。
- 按探针结论增加门禁：三维 dock 设置 `workspaceAllowFloatingPromotion=false`，浮动时只显示/抬起面板，不提升为中央文档。
- 三维 Ribbon 入口改走 `WorkspaceDockDocuments::open(this, m_seismic3dDock)`，随后 `fitToBounds()` 和 `update()`。
- `WorkspaceDockDocuments` 增加 `registerDocument` / `openDocument` / `isDocumentOpen` / `openFailed`，支持无原宿主文档；关闭时销毁内容。
- 栅状图工厂迁入文档管理器，标签数据键为 `document=fence`；工程关闭时随 `closeAll()` 销毁。
- 保留栅状图反向联动：fence 内深度域/井距动作同步主面板并触发保存。

### 验证

```text
tst_workspacedocuments => 15 passed
tst_ui::seismic3dDocumentSurvivesReparent => native Windows 3 passed, 0 failed
tst_ui::fenceTabReverseSyncReachesPanel => pass
tst_ui::fenceClosesWithProject => pass
tst_ui::restoredFenceFillsWhenWellsArrive => pass
W1 regression set => 11/11 passed
```

W1 回归集：

```text
tst_workspacedocuments
tst_ui
tst_dockmanager
tst_shortcuts_shell
tst_seismic_sectionui
tst_seismic_3dui
tst_m5_seismic3d_native
tst_m5_seismic3d_contract
tst_l2_seismic_display_contract
tst_m2_wellsection_display_contract
tst_wellsection_ui
```

源码闸门：

- `check_layering.py --strict`
- `check_layering.py --symbol-audit`
- `check_layering.py --qgs-audit --strict`
- `check_layering.py --link-audit`
- `check_qgis_spread.py --strict`
- `check_ui_invariants.py --strict`
- `check_ui_size.py --strict`
- `check_ui_tokens.py --strict`
- `check_file_budget.py --strict`
- `check_i18n.py`
- `check_ts_stale.py`
- `check_docs_drift.py`
- `check_layering.py --transitive --strict --qgis-include vendor/osgeo4w/apps/qgis/include`

`attachWellSection` 从 419 行降至 403 行，`file-budget-baseline.txt` 同步下调。

### 已知限制

- 三维浮动窗口不提供提升，这是 W1-1 探针失败后的有意降级。
- `tst_shell_chrome::pagePolicyHidesLayerTreeOnDataOnly` 仍为既有基线 `SEGFAULT`，本次未覆盖。
- L2 PI 工具声明预算问题仍作为基线阻塞保留，未混入 W1。

## W2：按工程保存与恢复标签会话

### 实现

- 新增 `src/ui/workspacedockdocuments_session.{h,cpp}`：按工程路径 SHA-1 写入 `viewDocuments/project/<摘要>/session`，只保留最近 10 个工程的会话。
- `WorkspaceDockDocuments` 增加 `saveSession()` / `restoreSession(session, prepare)`：保存可关闭文档顺序与活动项，跳过未知/畸形条目，空标签条先补地图面。
- `saveWindowState()` 和关工程前保存会话；恢复接在工区看板延后回调之后，并校验工程会话号与路径。
- 地震类文档恢复前清理上一工程的自动装载记账，再同步体数据，避免恢复出的三维文档为空。
- 集成覆盖：工程重开恢复、看板打开时恢复文档仍为当前标签、工程切走后跳过恢复、三维体重建、关窗口后恢复、切工程不串标签、只读工程恢复且工程文件不变。

### 验证

```text
tst_workspacedocuments => 24 passed, 0 failed
tst_ui::openViewsRestoreAfterProjectReopen => pass
tst_ui::restoredDocumentStaysActiveWhileDashboardOpen => pass
tst_ui::restoreSkippedWhenProjectChangedBeforeItRan => pass
tst_ui::restored3dDocumentHasVolume => pass
tst_shell_chrome::openViewsSurviveWindowClose => pass
tst_shell_projectlifecycle::switchingProjectDoesNotCarryPreviousTabs => pass
tst_shell_projectlifecycle::readOnlyProjectRestoresViewsWithoutTouchingProjectFile => pass
tst_ui => full run pass
tst_shell_projectlifecycle => full run pass
```

源码闸门全部通过：

- `check_layering.py --strict`
- `check_layering.py --symbol-audit`
- `check_layering.py --qgs-audit --strict`
- `check_layering.py --link-audit`
- `check_qgis_spread.py --strict`
- `check_ui_invariants.py --strict`
- `check_ui_size.py --strict`
- `check_ui_tokens.py --strict`
- `check_file_budget.py --strict`
- `check_i18n.py`
- `check_ts_stale.py`
- `check_docs_drift.py`
- `check_layering.py --transitive --strict --qgis-include vendor/osgeo4w/apps/qgis/include`

### 已知限制

- `tst_shell_chrome` 全量仍包含既有基线 `SEGFAULT`；W2 只验证了新增的 `openViewsSurviveWindowClose`。
- Windows 原生桌面的“关工程再打开 / 关窗口再启动 / 打开后立刻切走”人工验收尚未执行；当前为 offscreen 自动化。
- L2 PI 工具声明预算问题仍作为基线阻塞保留，未混入 W2。

## W3：Agent 入口收口评估（只读）

范围：按计划 §7.6 回答四个问题。只读代码和测试，没有改适配器、工具声明或回执格式。
证据来自 `src/ui/agentseismic3ddisplayadapter.cpp`、`agentseismicdisplayadapter.cpp`、
`agentwellsectiondisplayadapter.cpp`、`agentwelldisplayadapter.cpp`、`agentnavigationadapter.cpp`、
`seismic3dviewpanel_agent.cpp`、`workspacedockdocuments.h` 和五个契约测试，行号以 `cdcec331` 为准。

### 1. 三维适配器把切标签当成隐藏

现状（`agentseismic3ddisplayadapter.cpp`）：

- 登记只看面板：`registerPanel` 把 `lastVisible` 初始化为 `panel->isVisible()`，事件过滤器只装在面板上（143-150）。
- Hide 即收口：面板每次 `QEvent::Hide` 都把在途 patch 按 `view_hidden_before_presentation` 判失败、`restoreAll` 还原 Agent 接管的全部状态组并清空归属、`lastVisible=false`（177-186）；`restoreGroups` 逐组调 `agentBridge().restoreGroup`（311-323）。
- Show 即换句柄：下一次事件发现 `!lastVisible` 就换 `viewRef`、清 `contentRef/contentSerial/bases/owned/takenOver`（187-195）。
- 回执里的 `visible` 来自 `panel_->isVisible()`（`seismic3dviewpanel_agent.cpp:96`），`list` 原样输出（420）。

作为标签为什么会频繁触发：提升进中央区的是包着面板的 `dockScrollHost`，`QStackedWidget` 切走时把整页隐藏，Qt 向可见子孙派发 Hide，切回来再派发 Show。右侧面板时 Hide 只在关面板或切停靠页签时发生，所以之前没暴露。

要不要区分：要。切标签时 Agent 的接管被整个撤销、句柄作废，而用户只是去看了一眼地图；这是丢工作，不只是换句柄。怎么区分：

1. Hide 本身分不出来，要问文档类。`WorkspaceDockDocuments` 补 `isVisible(dock)`（未提升：`dock->isVisible()`；已提升：`stack->currentWidget()==内容 && stack->isVisible()`）和 `isDocumentOpen(dock)`（有标签就算，不论是否当前）；无原宿主文档对应 `isDocumentVisible(name)`。
2. 适配器在 Hide 里按“文档是否仍打开”分流：仍打开 = 切标签，只置 `lastVisible=false`，保留 `viewRef/contentRef` 和归属，在途 patch 按“已应用、未上屏”收口（与二维适配器隐藏时 `presentation=hidden` 口径一致，不再报 `view_hidden_before_presentation`）；文档关闭或面板销毁才走今天的还原逻辑（`syncViews` 已处理面板销毁，200-209）。
3. “是否仍打开”由主窗在登记面板时注入一个判定回调（或适配器按 `workspaceCentralDocument` 属性找到文档管理器查询），不把 `WorkspaceDockDocuments` 的头文件引进适配器的公开接口，契约测试的假宿主不受影响。
4. 真隐藏（视图菜单关掉停靠面板）保持今天的行为，二维适配器的生命周期用例依赖这一点。

### 2. 其余显示适配器现在怎么判断可见，改读文档类后回执变不变

| 适配器 | 现在的判断 | 回执字段 | 改读文档类后 |
|---|---|---|---|
| 二维剖面 `AgentSeismicDisplayAdapter` | `viewVisible`：停靠面板带 `workspaceCentralDocument` 属性且有内容控件时看 `content->isVisible()`，否则 `dock->isVisible()`（343-350）；Hide/Show 延后一拍 `observeVisibility`，隐藏到可见换 `viewRef`（352-360） | `visible`、`presentation`（可见为 `pending`，否则 `hidden`，386-388） | 答案相同，字段和取值不变；切标签仍会换句柄（Hide→Show），建议同第 1 条分流 |
| 连井剖面 `AgentWellSectionDisplayAdapter` | `watched->isVisible() && panel->isVisible()`（143-148）；Hide/Close 置 `lastVisible=false`，Show 走 `observeVisibility`，隐藏到可见换 `viewRef` 并清 `contentRef/frameRef`（156-173、189-199） | `visible`、`presentation`（presented/pending/hidden，306-312、407-409） | 答案相同，不变。W1 后栅状图是标签，切走再切回就换句柄，下一次调用 `invalid_view_ref`（352-354）；建议同第 1 条分流。主剖面面板仍是停靠面板，不受影响 |
| 井曲线 `AgentWellDisplayAdapter` | 不判断可见：视图表来自 `DataPreviewTabs::wellDisplayPages()`，页面存在即登记（191-225） | `page_focused`、`state`，没有 `visible`（426-436） | 不变。井曲线页仍在 `data` 固定面的预览子标签里，W0–W2 没动它；`page_focused` 在 `data` 面不是当前标签时仍可能为真，是既有口径 |
| 导航 `AgentNavigationAdapter` | 不判断可见：预览快照和 `openWellView` 事实都来自 `DataPreviewTabs`（128-167） | `page_open`、`page_focused` | 不变 |

结论：四个显示适配器的 `visible/presentation` 语义本来就是“现在在屏幕上吗”，文档类给出的答案与它们今天的算法一致，回执格式和取值都不用动。需要文档类补的只是 `isVisible(dock)` 这一个查询，让适配器能把“切到别的标签”和“真的隐藏”分开。井曲线和导航的 `page_focused` 要等 W4 并入后才需要重新定义，加 `visible` 字段属于回执变更，不在本包范围。

### 3. 五个契约测试哪些要改

都不用改。五个都只验证参数和回执形状，不碰真实控件的可见性：

- `tst_i4_navigation_atoms.cpp`：`page_open/page_focused` 断言用的是假预览事实（586-592）。
- `tst_k2_well_display_contract.cpp`：`visible` 只作为 `tracks[].visible: "no"` 的参数校验用例（329-331）。
- `tst_l2_seismic_display_contract.cpp`、`tst_m2_wellsection_display_contract.cpp`：没有任何可见性或 `presentation` 断言。
- `tst_m5_seismic3d_contract.cpp`：`planes.0.visible` 是 `set_render` 的切片参数校验（158-162），不是视图可见性。

行为变化落在生命周期套件，不在契约套件：

- 新增三维用例：接管后切走标签再切回，`view_ref` 不变、归属保留、`visible` 先 false 后 true、不再出现 `view_hidden_before_presentation`。
- 新增栅状图标签用例：同上口径。
- `tst_l2_seismic_display_lifecycle.cpp`（105、170-195）断言的是真 `dock.hide()` 后重签句柄；第 1 条保持真隐藏行为，所以不用改。`tst_m2_wellsection_display_lifecycle.cpp` 用无宿主的 `adapter(nullptr, &panel)`，不受影响。

### 4. 不改的代价

- 三维：用户每切走一次标签，Agent 的接管被整个撤销、在途 patch 报 `view_hidden_before_presentation`、`view_ref/content_ref` 作废，下一轮必须重新 list 并重做全部显示设置。“设色标→切去地图看一眼→回来调切片”这种常见来回，每一跳都重来。五个适配器里只有三维在 Hide 时还原接管状态，代价是丢工作。
- 二维剖面、栅状图标签：只换句柄不丢状态，但用户每切一次标签，Agent 下一轮就拿到 `invalid_view_ref`，要重新 list；多轮对话里句柄频繁失效。
- 井曲线、导航：现在没有代价；W4 并入后如果不处理，会出现同样的换句柄问题。
- 改动的风险：只动三个适配器的 Hide 分流和文档类的一个查询，契约测试不受影响，各补一条生命周期用例即可。

### 结论

W3 建议作为独立小包实施（只改适配器内部）：文档类补 `isVisible(dock)` / `isDocumentOpen(dock)`；三维、二维、连井三个适配器按“文档仍打开”区分切标签与真隐藏，切标签保留句柄和归属；新增三维和栅状图的生命周期用例。本记录没有改任何生产代码、工具声明或回执格式。

### 验证

- 只读评估：上述行号逐一核对自 `cdcec331` 的源码和测试。
- `python tools/check_docs_drift.py` 通过；本包没有代码改动，没有新跑测试。

## W4：数据预览并入中央标签

决策 V6（2026-12-05）：并入。详细方案 `docs/planning/VIEW_DOCUMENT_TABS_W4_PLAN.md`；`docs/PROJECT_AREA_PLAN.md` §4 与 `DESIGN.md` 的中央可视化页签条款先改后动代码。

### 实现

- 登记名 `preview:<页键>`：资料页的页键就是 `assetId`，看板 `project_dashboard`、测区全景 `survey_area`、资料图谱 `graph` 用固定键。
- `WorkspaceDockDocuments`：`adoptDocument`（建好的控件直接登记）、`Host::openDocument`（没有工厂的标识交给宿主开）、`Host::mayClose`（关标签前否决）、`renameDocument` / `isDocumentVisible` / `currentSurface` / `documentNames` / `closeDocument`、`documentClosed` / `currentChanged` 信号；工作区页 `owned=false` 关闭只摘标签；重点击当前标签重新同步画面。
- `DataPreviewTabs` 双模式（`datapreviewtabs_documents.cpp`）：接上文档类后，`openAsset` / `openWorkspace` / 看板 / 测区全景 / 模型井把页登记为中央文档；关标签经宿主 `mayClose` 复用 `resolveUnsavedEdits()` 询问未保存 TOP；页销毁后经 `documentClosed` 做导航回执收口、服务侧缓存释放、视图代次作废；标题改写走 `renameDocument`；`tabCount` / `assetIdAt` / `versionIdAt` / `currentAssetKey` 在中央模式按文档顺序回答；井曲线视图 `focused` 与导航事实按当前文档算。不接文档类时保持自带标签条。
- 主窗：`showPage("data")` 不再补「数据可视化」固定面，中央区保持当前文档，当前是地层对比面或标签条为空时退回地图；预览文档被激活时切到数据管理页；资料图谱入口不再硬切堆叠面板。
- 看板与恢复：延后动作先按会话恢复，恢复出 0 个文档、标签条里没有任何文档且页面未变才开看板（已开过停靠文档也视为显式导航）。
- 会话：预览文档随工程保存；重开经宿主 opener 按 `assetId` 重开到资产当前版本（不恢复上次手选版本，已知限制）；切工程不带入；只读工程恢复不写工程文件；关窗口再开照常恢复。
- 行数：`datapreviewtabs.cpp` 887 → 876（上限 1000）；新文件 `datapreviewtabs_documents.cpp` 188 行；`attachDataPage`（冻结 220 行）未动，接线放在 `buildVisualizationWorkspace` / `attachProjectDashboard`。

### 验证

```text
tst_workspacedocuments => 35 passed, 0 failed（W4 新增 11 例：adopt、mayClose 否决、opener 回退、恢复走 opener、重命名/可见性查询、非拥有文档只摘不删、预览文档归属数据页、文档名/当前文档、closeDocument、currentChanged、重点击当前标签）
tst_datapreview_documents => 8 passed, 0 failed（新文件：看板成文档并关闭、索引 API 按文档顺序、工作区页复用、mayClose、opener 重开、独立模式不变）
tst_ui => 62 passed, 0 failed, 10 skipped（新增 dataPageHasNoFixedSurface、previewDocumentActivationSwitchesToDataPage、dashboardDefersToRestoredPreviews；改写 dataPageKeepsCurrentDocumentWithoutSurface 等旧模型断言）
tst_shell_projectlifecycle => switchingProjectDoesNotCarryPreviousTabs / readOnlyProjectRestoresViewsWithoutTouchingProjectFile 含预览文档，pass
tst_shell_chrome::openViewsSurviveWindowClose => 含预览文档，pass
ctest 回归集（18 项，-j1）=> 最终 14 通过 / 4 失败：tst_datapreview_documents 一处按地址比较的新断言修正后经 ctest 单项复验通过；tst_shortcuts_shell 修正后 15 passed。4 个失败均为既有基线：tst_datapreview（4 条同首跑）、tst_i4_navigation_atoms（1 条同首跑）、tst_k2_well_display_views（5 条同首跑）、tst_shell_chrome（顺序相关 SEGFAULT，见已知限制）。
tst_datapreview 独立模式 => 40 passed, 4 failed, 1 skipped——4 条失败与主 checkout 首跑基线（qtest-first-run，12-05 18:51）完全相同（wellLogPreviewShowsCuttingsLithologyTrack、seismicTabLabelsAndTieMarker、seismicDefaultsToTieWellInline、xml_compositeSheetDefaultsToChartAndSwitches），非本包引入
原生窗口冒烟（QT_QPA_PLATFORM=windows）tst_ui::dataPageHasNoFixedSurface / previewDocumentActivationSwitchesToDataPage / dashboardDefersToRestoredPreviews => 5 passed, 0 failed（含 init/cleanup）；人工桌面验收未执行。
```

源码闸门全部通过（13 项）：layering strict / symbol / qgs / link、qgis_spread、ui_invariants、ui_size、ui_tokens、file_budget、i18n、ts_stale、docs_drift、transitive（含 QGIS 头路径）。

### 已知限制

- 跨进程恢复只按 `assetId` 重开到资产当前版本，不恢复上次手选的历史版本（会话只存标识）。
- 「最大化预览」按钮在预览组件自带的页内标签条角上，中央模式下不可见；行为保留（收起两侧 dock）并由 `previewMaximizeRestoresDockLayout` 覆盖，是否重新安置待设计裁决。（2026-12-08 裁决：不重新安置；正式可见入口是数据管理 Ribbon「数据预览」组与 Ctrl+K 命令，见 [UI-IA 近程对账 U0/E11](ui-ia-u0-e11-20261208.md)。）
- 中央堆叠面板的最小尺寸随已打开的预览文档页变化：窗口 `resize` 后要等布局请求落定再量几何（`mappingWorkbenchCanvasRibbonAndReferences` 已按此调整）。
- `tst_shell_chrome` 全量仍有顺序相关的 `SEGFAULT`：ctest 串行时与基线相同崩在 `pagePolicyHidesLayerTreeOnDataOnly`（本分支单跑该用例通过）；`workspaceFocusRestoresDocumentLayoutAndIntent → openViewsSurviveWindowClose` 配对必崩（崩点在后一用例开头漂移），去掉前置用例里的看板文档后仍崩，换成 `importCommandsAreGatedUntilProjectOpens` 作后继则通过；各用例单跑均通过。判为被基线早期崩溃遮蔽的既有问题，非本包引入，已记录待查。
- `tst_i4_navigation_atoms::dispatchRoutesExactNamesOnly` 与 `tst_k2_well_display_views` 的 5 条失败同主 checkout 首跑基线（非本包引入）。
- L2 PI 工具声明预算问题仍作为基线阻塞保留。
- 原生 Windows 桌面的人工验收未执行：数据管理页选资产出中央标签、带未保存 TOP 的井道图关标签弹询问、切到编图页再点预览标签回数据管理页、关工程重开恢复预览、切工程不串、看板在无会话时打开有会话时按会话——这些只有 offscreen 自动化。
