# M2｜已加载连井图件显示与结构化检查原子（实施记录）

- **任务标识**：`paleo.wellsection-display.v1`
- **工作分支**：`codex/paleo-m2-agent-wellsection-display-atoms-20261201`
- **独立 worktree**：`../paleo-m2-agent-wellsection-display-atoms`
- **起点基线 SHA**：`2bc76905c472965892be7741870698b238080107`（`origin/master`）
- **Pi 受管供货代数**：`b5f57e653b4b64a9efda9c66597b704b1be0c8744cd8efc7f8e7aad5c231f102`
- **构建挂点**：`cmake/extra-m2-agent-wellsection-display-atoms.cmake`

## 1. 交付范围与架构摘要

本轮仅面向主连井剖面窗口（`WellSectionPanel`）提供 8 个原位显示与结构化检查工具（严禁暴露 `WellSectionFenceWidget` 栅状图子面板，亦不做 QObject 树扫描）：

| 工具名 | 声明效应 | 职责摘要 |
|---|---|---|
| `paleo.section_view_list` | `Read` | 列出主连井图件视图句柄、呈现态、井数与门控阻塞项（支持签名游标分页） |
| `paleo.section_view_get` | `Read` | 读取图件当前显示态、数据快照 provenance、与 `wells` / `tracks` / `datum_candidates` / `gaps` 分页 |
| `paleo.section_view_inspect` | `Read` | 结构化只读检查（`effective_tops` / `gap_links` / `curve_availability`），真实保留 `tvd_status`、`duplicate_name_in_well`、4096 扫描预算与 8 KiB 分页回包 |
| `paleo.section_view_set_layout` | `Read \| Presentation` | 临时调整 `theme_id` / `spacing_mode` / `gap_px`（支持按组记录用户基底） |
| `paleo.section_view_set_tracks` | `Read \| Presentation` | 通过 `m_st.tpl` 临时投影显隐、顺序、轨宽及曲线缩放/对数/配色（零 `dataRequested`，不修改持久 `m_tpl`） |
| `paleo.section_view_set_datum` | `Read \| Presentation` | 切换深度/海拔/拉平基准面，返还新 `frame_ref` 与 `anchor_verification` |
| `paleo.section_view_set_window` | `Read \| Presentation` | 在 `frame_ref` 约束下执行自适应或定量深度/井区视窗定位，诚实上报区间夹取 |
| `paleo.section_view_clear_overrides` | `Read \| Presentation` | 按组或全量幂等归还助手临时覆盖，尊重并保留用户原生接管项 |

### 分层与文件所有权

- **数据层（`// 层：数据`）**：`src/services/agentwellsectiondisplayaccess.h`
- **功能层（`// 层：功能`）**：
  - `src/ai/chat/wellsectiondisplaytools.{h,cpp}`（8 工具闭式 schema、精确路由名表、严格外部入参校验）
  - `src/ai/chat/domaintools.cpp`（精确名称接入，不扩大前缀通配）
  - `src/workflow/agentwellsectiondisplay.{h,cpp}`（`QPointer<QObject>` 生命周期守卫与代次取消编排）
  - `src/workflow/aichattoolrunner.{h,cpp}`, `src/workflow/aichattoolrunner_readiness.cpp`, `src/workflow/aichattoolrunner_wellsectiondisplay.cpp`（`HostCallContext` 效应/只读准入与实时 readiness 门控）
- **视图层（`// 层：视图`）**：
  - `src/ui/wellsection/wellsection_agentdisplay.{h,cpp}`、`wellsection_agentdisplay_ops.cpp`、`wellsection_agentdisplay_inspect.cpp`（分组临时覆盖、用户接管识别、零持久化隔离）
  - `src/ui/wellsection/wellsectionpanel.{h,cpp}`、`wellsectionscene_columns.cpp`（生命周期窄钩子与局部 X 坐标曲线绘制修正；`wellsectionpanel.cpp` 维持 1532 行零净增，构造函数维持 455 行基线）
  - `src/ui/agentwellsectiondisplayadapter.{h,cpp}`、`agentwellsectiondisplayadapter_ops.cpp`（主面板直连登记、随机不透明句柄、HMAC/加盐防篡改游标、`state_token` / `frame_ref` / `content_ref` 校验）
  - `src/ui/paleomainwindow.h`、`src/ui/paleomainwindow_wellsection.cpp`、`src/ui/paleomainwindow_agent_wellsectiondisplay.cpp`
- **组装根（`// 层：组装根`）**：`src/app/agentwellsectiondisplaywiring.{h,cpp}`、`src/app/main.cpp`
- **翻译与文档**：`translations/paleo_zh_CN.ts`、`translations/paleo_en.ts`、`docs/UI_LAYER_PLAN.md`
- **测试套件（`// 层：测试壳`）**：
  - `tests/m2_wellsection_display_fixture.h`
  - `tests/tst_m2_wellsection_display_contract.cpp`
  - `tests/tst_m2_wellsection_display_native.cpp`
  - `tests/tst_m2_wellsection_display_lifecycle.cpp`
  - `tests/tst_m2_wellsection_display_pi.cpp`
  - 回归白名单/断言同步：`tests/tst_aichat.cpp`、`tests/tst_aichatprojectquery.cpp`

## 2. 独立代码审查与修复

由独立 `research` 审查子代理对 `paleo-m2-agent-wellsection-display-atoms` 执行全量 diff 与逐文件审计，发现并修复以下问题（未改全局基线）：

1. **[HIGH] 分页游标摘要未绑定偏移量 `offset`**：`signCursor` 与 `list()` 游标哈希原先未把 `offset` 编入签名摘要。已将 `offset` 与 `m_pepper` 纳入 `signCursor` 与 `list()` 游标摘要计算，并在 `tst_m2_wellsection_display_lifecycle::idempotentClearAndStaleToken` 增加游标后缀篡改回归断言（必须返回 `stale_cursor`）。
2. **[MEDIUM] `m_takenOver` 中跨轮次残余 `GWindow` 接管位阻止 `clear_overrides` 恢复 `autofit`**：当代理拥有集合全部归零（`m_hasBaseViewport` 清零）及重新捕获基底时同步清除残余 `GWindow` 接管位；已在 `coupledViewportTakeoverAndAutofitBaseClear` 增加跨轮次恢复验证。
3. **[MEDIUM] 用户原生 `WellSectionPanel::setDatum` 改基准面未失效 `frame_ref`**：在 `setDatum` 实际改变 `m_datum` 时通知状态变更并对比 `m_lastObservedDatum` 递增 `m_frameSerial`（保持 `wellsectionpanel.cpp` 0 净增行数），并补充 `stale_frame_ref` 回归验证。
4. **[LOW] 原生工具栏 `m_seismicBtn` / `m_faultBtn` 点击与状态/间距同步**：在 `WellSectionAgentDisplay::installHooks()` 中直接连接两按钮 `clicked`，更新 `displayRevision` 并在地震开启夹紧 `gapPx` 时识别 `GGap` 接管。
5. **[LOW] 轨道上限与比例间距退化、底部视窗夹取口径**：检查 `qMax(m_tpl.tracks.size(), m_st.tpl.tracks.size()) > ws::kMaxTracks`；同井位零距情形同步标出 `proportional_fallback_active`；`applyWindow` 对底界超限补标 `clamped = true`；`inspect` 三分支将 `page.items.size() >= limit` 判定置于 `++scanned` 之前，确保 `scanned_count` 精确等于实际扫描行数（64）。
6. **[NIT] 抑制布局复原时主题背景色同步**：`restoreOwnedInternal` 中 `GTheme` 分支始终刷新 `m_scene->setBackgroundBrush` 与 `m_header->update()`。

## 3. 本地验证记录（最终提交前实时复测）

### 3.1 编译链接
- 命令：`cmake --build build -j4 --target paleo tst_m2_wellsection_display_contract tst_m2_wellsection_display_native tst_m2_wellsection_display_lifecycle tst_m2_wellsection_display_pi tst_wellsection_ui tst_wellsection_imagetrack`
- 结果：全部目标 0 错误编译链接通过，bundled Pi 运行时校验通过。

### 3.2 离屏测试集（`QT_QPA_PLATFORM=offscreen`, `ctest -j1`）
- 命令：`ctest --test-dir build -j1 --output-on-failure -R "^(tst_m2_wellsection_display_|tst_wellsection|tst_aichat$|tst_aichatprojectquery|tst_agent_tool_contracts|tst_agent_readiness|tst_commandshell|tst_commandregistry|tst_l2_seismic_display_contract|tst_k2_well_display_contract)"`
- 结果：**16/16 PASSED（57.36s）**：
  - `tst_aichat` (0.20s)、`tst_aichatprojectquery` (1.64s)、`tst_agent_readiness` (0.65s)
  - `tst_wellsection` (0.11s)、`tst_wellsection_workflow` (11.29s)、`tst_wellsection_ui` (8.16s)、`tst_wellsection_imagetrack` (0.94s)
  - `tst_commandregistry` (0.09s)、`tst_commandshell` (4.68s)、`tst_agent_tool_contracts` (0.86s)
  - `tst_k2_well_display_contract` (1.07s)、`tst_l2_seismic_display_contract` (0.67s)
  - `tst_m2_wellsection_display_contract` (0.44s；6 passed, 0 failed, 0 skipped)
  - `tst_m2_wellsection_display_native` (0.90s；7 passed, 0 failed, 0 skipped)
  - `tst_m2_wellsection_display_lifecycle` (0.81s；7 passed, 0 failed, 0 skipped)
  - `tst_m2_wellsection_display_pi` (24.73s；3 passed, 0 failed, 0 skipped)

### 3.3 真实 Windows GUI 实测与可视化截图核查（`QT_QPA_PLATFORM=windows`）
- 命令：`ctest --test-dir build -j1 --output-on-failure -R "^(tst_m2_wellsection_display_native|tst_m2_wellsection_display_pi)$"`
- 结果：**2/2 PASSED（0 failed, 0 skipped）**：
  - `tst_m2_wellsection_display_native`：0.94s（7 passed, 0 failed, 0 skipped）
  - `tst_m2_wellsection_display_pi`：25.64s（3 passed, 0 failed, 0 skipped）
- 并曾以 `PALEO_M2_GUI_EVIDENCE_DIR` 在真实 `windows` 平台采样 `m2-initial.png`、`m2-turn-0.png`..`m2-turn-4.png` 共 6 张渲染截图并目视确认井柱、曲线填色、T2 拉平水平基准、窗口聚焦及用户主题接管/归还渲染效果后清理临时目录。

### 3.4 源码与架构严格门禁（已于 rebase 后终版 `HEAD` 复跑确认）
- `ctest --test-dir build -j1 --output-on-failure -E "^tst_" -LE "core|perf"`（`PYTHONHOME=$wt/vendor/osgeo4w/apps/Python312`）：**68/68 PASSED**
- `python -B tools/check_layering.py --transitive --strict --qgis-include .../vendor/osgeo4w/apps/qgis/include`：PASS
- `python -B tools/check_layering.py --strict` / `--symbol-audit` / `--qgs-audit --strict` / `--link-audit`：PASS
- `python -B tools/check_qgis_spread.py --strict` / `check_file_budget.py --strict` / `check_ui_size.py --strict`：PASS（`wellsectionpanel.cpp` 维持 1532 行、构造函数 455 行，零增长、零回升）
- `python -B tools/check_ui_invariants.py --strict` / `check_ui_tokens.py --strict`：PASS
- `python -B tools/check_i18n.py` / `check_l10n.py` / `check_ts_stale.py` / `sync_en_ts_skeleton.py --check`：PASS（`zh=12521 en=12521 missing=0 extra=0`）
- `python -B tools/check_docs_drift.py` / `check_test_manifest.py --build build --require-ort`：PASS
- `cmake -DSOURCE_DIR=. -P cmake/verify-cpp-mainline.cmake` / `verify-extra-manifest-selftest.cmake` / `git diff --check`：PASS

## 4. 基线既有失败与未覆盖项如实说明

- **基线既有失败（与起点 `2bc76905` 同因，非本任务引入，未修改其阈值/断言）**：
  - `tst_h1_contextprojection::toolDeclarationByteGuard`（21 passed, 1 failed）：全量内置工具表序列化为 146,912 字节，超过 H1 默认 128 KiB 声明预算（属 M3 规划议题）。
  - `tst_aitoolresultview::dockIntegrationAttachesStructuredView`（13 passed, 1 failed, 1 skipped）。
- **未覆盖范围**：未执行全仓库 732 项测试的全量全跑（仅运行 M2 家族、连井家族、AI/Chat 家族、命令壳及 K2/L2 契约回归与全部 68 项源码门禁）。
