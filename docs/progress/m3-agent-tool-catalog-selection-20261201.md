# M3｜有预算的工具目录与按需声明 实施记录（2026-12-01）

- 分支：`codex/paleo-m3-agent-tool-catalog-selection-20261201`
- Worktree：`../paleo-m3-agent-tool-catalog-selection`
- 起点 SHA：`2bc76905c472965892be7741870698b238080107`（核验时 `origin/master` 最新提交，开放 PR 数：0）
- 本地构建：`cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release`（`-DPALEO_TEST_PI_NATIVE=ON`、共享 `vendor/*`、`office-editor` 就绪无告警）

## 1. 基线复核（`2bc76905`，改动前实测）

- `ctest --test-dir build -V -j1 -R "^(tst_h1_contextprojection|tst_aitoolresultview)$"`：
  - `tst_h1_contextprojection`：21 passed, **1 failed** — `toolDeclarationByteGuard()` 在第 441 行失败：`内置工具表序列化 146912 字节超过默认声明闸，复核 maxToolDeclarationsBytes 依据`（146,912 B > 默认 128 KiB = 131,072 B）。
  - `tst_aitoolresultview`：13 passed, **1 failed**, 1 skipped — `dockIntegrationAttachesStructuredView()` 在第 501 行失败（既有基线失败，与 M3 无关，保持不触碰）；`captureLedgerScreenshots()` 因未设 `PALEO_AI_RESULT_SHOT_DIR` 跳过。
- `python tools/check_pi_agent.py --selftest`：14 tests in 0.871s — OK（275 pinned source files, 48 retained inputs）。
- `python tools/check_i18n.py` / `check_l10n.py` / `sync_en_ts_skeleton.py --check`：基线全部通过（`sync_en_ts_skeleton`: zh=12479, en=12479, missing=0, extra=0）。

## 2. M3 实现摘要

### 2.1 声明选择工具与核心快照（`src/ai` + `src/workflow`）

- 新增第 68 个内置工具 `paleo.select_tools`（`src/ai/chat/toolselectiontools.{h,cpp}`，经 `src/ai/chat/domaintools.cpp` 注册），参数协议为 `paleo.tool-selection.v1`，支持按 `capabilities`、`tools`（与 `query_topics`、`include_deferred` 配合）按需声明工具；拒绝伪全选或无界声明。
- 在 `src/workflow/chattoolselection.{h,cpp}` 实现可解释声明规划器与账本：
  - 基于 `src/workflow/aichatcontextprojection.{h,cpp}` 导出的单点真源序列化辅助（`serializeToolDeclarations` / `toolDeclarationBytes` / `singleToolDeclarationBytes`）精确核算工具字节，**保持 H1 默认预算上限（128 KiB 工具声明 / 256 KiB 总请求体 / 6000 tokens）及 Pi 侧限额不变**。
  - 回合开局仅装配最小核心快照（`paleo.capability_inspect`、`paleo.read_result`、`paleo.select_tools`，以及在开局就绪时附带 `paleo.query_project`），全量 68 工具表不经筛选直接投影仍由 H1 预算闸拒收（`tool_declarations_exceed_budget`）。
  - 计算跨语言一致的规范预映像与二进制 SHA-256 摘要（`buildToolSnapshotDigestPreimage` / `computeToolSnapshotDigest`）。
  - 执行 W8 实时就绪门控与 `query_project` 主题交集计算（`intersectQueryTopics` / `buildSelectedWireEntry`）；交集为空时以 `tool_unavailable`（`query_topic_intersection_empty`）明确拒收，不放行空主题工具。
  - 在 `commitTimeVerifySelection` 复核提交时预算与摘要一致性，仅在组提交成功后写入账本与待生效快照。

### 2.2 协议升级、Pi 供货与控制器执行循环（`src/services` + `vendor/pi` + `src/workflow`）

- 在 `src/services/piconversation.{h,cpp}` 与 `src/services/piconversation_channel.cpp` 将默认会话协议升级为 `paleo.pi-conversation.v2`（同时保留 V1 向后兼容）。
- 在 `vendor/pi/{conversation.mjs,sidecar.mjs,CONVERSATION.md}` 实现 V2 回合边界快照切换（`prepareNextTurnWithContext` 返回 `{ context: { ...turnContext.context, tools: nextTools } }`）、纯同步 JS SHA-256 校验、以及兼容 0 工具开局会话；重新生成并锁定 `vendor/pi/{bundle-graph.lock.json,source.lock.json,runtime-manifests.lock.json}`（`windows-x86_64`: `2ce57f086a012db96edf0019dbc24c6baaf7752ddae8630401b2819d2e4262e5`，`linux-x86_64`: `36a7f8a01443ba288c68be259859e48d0851b7ca013d926935b02928a815c358`）。
- 在 `src/workflow/pichatbridge.{h,cpp}` 新增 `startWithSnapshot`、V2 快照状态机、`reuseActiveSnapshot()`、`stageSnapshot()`、`isSwitchingTools()` 及 `turnBoundaryReached` / `snapshotActivated` 信号。
- 在 `src/workflow/aichattoolrunner.{h,cpp}`、`src/workflow/aichattoolrunner_readiness.cpp`、`src/workflow/aichattoolrunner_selection.cpp` 区分工具清单发现（`listing=true`）与执行准入（`listing=false`）路由，按精确工具名集合分派 `paleo.select_tools`。
- 在 `src/workflow/aichatcontroller.{h,cpp}`、`src/workflow/aichatcontroller_pi.cpp`、`src/workflow/aichatcontroller_toolloop.cpp` 接通生产回合循环：
  - 开局装配核心 rev-1 快照；若初始规划失败（`!initPlan.ok`），清空 `m_turnTools` 并格式化本地化 H1 超预算提示。
  - 实现 W4.1 整组预检拒绝：同一工具响应内出现多于 1 次 `paleo.select_tools` 调用时整组拒收（`multiple_selections_in_tool_group`），以及协商异常（`negotiatedToolError`）。
  - 仅在 `deliveredOk` 且会话检查点保存成功后才提交暂存快照；投递失败或保存失败（`session_save_failed`）时丢弃暂存选择，保持账本与活动快照一致。

### 2.3 UI 状态摘要、多语言与构建清单（`src/ui` + `translations` + `cmake`）

- 新增只读工具声明状态格式化器 `src/ui/ai/aitoolselectionstatus.{h,cpp}` 并接入 `src/ui/ai/aicontextbar.{h,cpp}` 与 `src/ui/ai/aiassistdock.cpp`（空闲状态 `revision == 0 && activeCount == 0` 且非切换/拒收时返回空串，避免打扰无选择会话）。
- 在 `translations/paleo_zh_CN.ts` 与 `translations/paleo_en.ts` 既有 `QObject` 与 `AiChatController` 上下文内对称补充 12 条 M3 文案（各 +62 行，零删除/重排，共 12491 对活跃消息 + 12520 条目录消息 100% 完备）。
- 在 `CMakeLists.txt` `_paleo_extra_manifest` 追加一行挂载 `cmake/extra-m3-agent-tool-catalog-selection.cmake`，注册 4 个 M3 CTest 目标（`tst_m3_tool_selection_planner`、`tst_m3_tool_selection_controller`、`tst_m3_tool_selection_pi_protocol`、`tst_m3_tool_selection_pi_e2e`）。

## 3. 独立审查与修复记录

委派独立只读 `research` 子代理审查全部 M3 改动：结果 **0 Critical / 0 Major**，提出 3 项 Minor 与 2 项 Nit，全部在本分支修复并重新验证：

1. **Minor — `query_project` 空主题交集未拦截**（`src/workflow/chattoolselection.cpp`）：修复 `intersectQueryTopics` / `buildSelectedWireEntry`，当请求的 `query_topics` 与项目实际允许主题交集为空时拒绝选择并返回 `tool_unavailable`（`query_topic_intersection_empty`）。
2. **Minor — `.ts` 目录改动洁净度**（`translations/paleo_{zh_CN,en}.ts`）：确认仅在既有上下文末尾最小增量插入 12 条词条，零死串回归或上下文漂移。
3. **Minor — 空闲状态 UI 噪音**（`src/ui/ai/aitoolselectionstatus.cpp`）：`revision == 0 && activeCount == 0` 且未处于切换或拒绝态时返回空文本 `{}`，仅在按需激活/切换/拒绝后显示摘要。
4. **Nit — 开局失败清理 `m_turnTools`**（`src/workflow/aichatcontroller_pi.cpp`）：`!initPlan.ok` 分支显式清空 `m_turnTools`，避免残留上轮工具声明集合。
5. **Nit — 冗余循环守卫与状态覆写**（`src/workflow/pichatbridge.cpp` / `aichatcontroller_toolloop.cpp`）：清理死循环守卫并修正 `stageSnapshot` 状态流转时机。

## 4. 本地验证实测结果（最终代码，未改 H1/Pi 全局预算或既有无关基线）

### 4.1 构建、CTest（30/30 通过）与启动自检

- 构建与测试环境：`cmake --build build --parallel 4` + 串行 `ctest --test-dir build --output-on-failure --no-tests=error -j1`：
  - 全量 30 个 M3 / AI / Pi 相关测试 **100% 通过（30 passed, 0 failed，总耗时 569.64 sec）**：
    - M3 新测试：`tst_m3_tool_selection_planner`（0.16s）、`tst_m3_tool_selection_controller`（14.07s）、`tst_m3_tool_selection_pi_protocol`（0.51s）、`tst_m3_tool_selection_pi_e2e`（5.39s）。
    - 核心 AI / Pi / H1 / G2 / I5 / 命令壳：`tst_aichat`（0.33s）、`tst_aichatprojectquery`（1.83s）、`tst_aichatcontroller`（68.08s）、`tst_aiassistdock`（28.52s）、`tst_aichattoolloop`（43.13s）、`tst_agent_readiness`（0.80s）、`tst_wellfaciesagent`（20.30s）、`tst_piconversation`（0.25s）、`tst_pichatbridge`（59.40s）、`tst_pigeneratedoperations`（0.43s）、`tst_g2_turncheckpoint`（32.71s）、`tst_g2_piterminal`（48.61s）、`tst_h7_resultwire`（12.59s）、`tst_capability_host`（58.66s）、`tst_commandshell`（4.01s）、`tst_h1_contextprojection`（0.17s）、`tst_h1_requestassembly`（15.73s）、`tst_i5_capabilityinspection`（0.43s）、`tst_i5_capabilityinspection_wire`（4.25s）、`tst_unit_onnx_agent`（22.04s）。
    - 上游生产 Pi 端到端族：`tst_j1_petrophys_pi`（21.86s）、`tst_j2_map_observation_pi_wire`（5.28s）、`tst_k1_trace_inversion_pi`（25.81s）、`tst_k2_well_display_pi`（21.12s）、`tst_l1_synthetic_pi`（25.51s）、`tst_l2_seismic_display_pi`（27.49s）。
- `.\build\paleo_selfcheck.exe`：**PASS**（`SELFCHECK OK — 877 ms total`，QGIS providers 35，fixture.gpkg 2 要素非均匀渲染通过；测试后已清理生成的临时 `vendor/logs/`）。

### 4.2 全量源码门禁与供货探针

- 分层、传递与 QGIS 散布门禁：
  - `check_layering.py --strict`（无层违规）、`--selftest`（全部夹具通过）、`--symbol-audit`（零基线维持）、`--qgs-audit --strict`（baseline 134，新增 0，可收缩 0）、`--link-audit`（#984 通过）、`--transitive --qgis-include .../vendor/osgeo4w/apps/qgis/include`（功能层 QtWidgets 黄牌 0 处）。
  - `check_qgis_spread.py --strict`（baseline 169，新增 0，可收缩 0）。
- 规模与 UI / 本地化门禁：
  - `check_file_budget.py --strict`（48 == baseline 48，新增 0）及 `--selftest`（13 夹具通过）。
  - `check_ui_invariants.py --strict` / `--selftest`（0 违规）、`check_ui_size.py --strict` / `--selftest`（592 文件，6 == baseline 6）、`check_ui_tokens.py --strict` / `--selftest`（462/462 例外，0 违规）。
  - `check_i18n.py` / `--selftest`、`check_l10n.py`（340 上下文 / 12520 消息 / 2771 占位符 / 229 术语，0 unfinished/empty）、`check_ts_stale.py` / `--selftest`（0 缺失）、`sync_en_ts_skeleton.py --check` / `--selftest`（zh=12491, en=12491, missing=0, extra=0）。
- Pi 供货、脚本/清单与 CMake 主线护栏：
  - `check_pi_agent.py` 及 `--selftest`（14 tests OK，275 钉选源码文件，48 保留输入，零外部导入）。
  - `probe_pi_agent.py --runtime-root .../build/libexec/pi-agent/generations/2ce57f... --manifest-sha256 2ce57f...`（`windows-x86_64` / Node `22.23.5`，7 项 wire 探针全部返回预期退出码：`fragmented-hello-close-uint64`=0、`eof`=0、5 项畸形帧=2）。
  - `check_test_manifest.py --build build --require-ort`（registered=732 >= floor 690）及 `--selftest`。
  - `check_docs_drift.py` / `--selftest`、`check_qgis_versions.py` / `--selftest`、`check_ci_scripts.py` / `--selftest`、`check_env_redset.py --validate` / `--selftest`、`test_package_portable.py`、`test_make_appimage.py`、`check_agent_python_{runtime,scripts,delivery}.py` + `--selftest`。
  - `cmake -DCPP_MAINLINE_SOURCE_DIR=. -P cmake/verify-cpp-mainline.cmake` + `--selftest`（13/13 通过）、`cmake -DPALEO_EXTRA_MANIFEST_SELFTEST_DIR=... -P cmake/verify-extra-manifest-selftest.cmake`（5/5 通过）、`git diff --check`（无错误）。

## 5. 既有基线失败与未覆盖范围声明

- **既有无关基线失败（保持不触碰）**：
  - `tst_aitoolresultview::dockIntegrationAttachesStructuredView`：第 501 行在未修改起点 `2bc76905` 即已失败。
  - `tst_g5_conversation_workbench`（`enterSendsShiftEnterBreaks`、`sentQuestionsKeepTheirOwnWorkspace`）：在未修改 `origin/master` 上因测试未绑定 `PaleoTaskService` 报 `pi_worker_capacity_unavailable` 而失败。
- **未覆盖项**：本任务面向 Agent 工具选择、声明预算、Pi 协议与受影响交互/端到端链，未重跑全部 732 项中的无关地图绘图、地震反演核、数据库/导入及性能基准套；验收严格以本地构建、测试与源码门禁为准，不依赖托管 CI 结果。

