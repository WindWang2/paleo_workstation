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
