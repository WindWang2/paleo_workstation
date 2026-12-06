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
