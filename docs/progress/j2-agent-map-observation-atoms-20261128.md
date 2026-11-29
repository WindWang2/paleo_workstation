# J2｜受管地图观测与空间证据原子 — 实施与验证记录

- **分支**: `codex/paleo-j2-agent-map-observation-atoms-20261128`
- **起点 / 调研基线**: `63450a95c1fe56be36501ecd77843e04e29f7c8d`（PR #1137，已核对 `origin/master`）
- **独立 worktree / 构建**: `../paleo-j2-agent-map-observation-atoms` / `build/`（Release, Ninja, `PALEO_TEST_PI_NATIVE=ON`）
- **独立构建挂点**: `cmake/extra-j2-agent-map-observation-atoms.cmake`

## 1. 交付范围与架构契约

本轮把现有原生受管地图与 QGIS/OGR/GDAL 只读空间能力收口为 4 个有界只读 Agent 业务原子，全部采用契约 `"paleo.map-observation.v1"`（`contract_version: 1`），宿主效果恒为 `paleo::host::Read`：

1. `paleo.map_observation_schema`：读取已物化且干净图层的只读结构（CRS 与来源说明、分页矢量字段列表及 `paleo_feature_uid` 字段存在性、显式波段元数据含数据类型/scale/offset/NoData/调色板与支持的 `nearest` 方法）、版本绑定（`paleoVersionId` / `DataCatalog::versionById` 与只读 `MapVersionStore` `map_version_id` / `pdf_sha256`）及当前 `observation_token`。
2. `paleo.map_identify_features`：只读有界空间查询（`point` + `tolerance_meters`、`bbox`、`polygon`、`current_viewport`），按显式 CRS（`current_viewport` 禁传 CRS，直接冻结 `QgsMapCanvas` 当前视域并带入状态令牌缓存键）严格坐标变换，按稳定排序规则返回图斑摘要、`paleo_feature_uid`、编码元数据（如超 $2^{53}$ 的 `int64_string`）、截断信息与有界分页（`limit`/`offset` 与响应字节上限 `49152` 保护）。
3. `paleo.map_feature_get`：按稳定业务身份 `feature_uid`（`paleo_feature_uid`，拒绝数字 QGIS FID）只读读取单个图斑的有界属性与有界几何；不自动合成缺失 UID，严格检查 Unicode 空白重复 UID（`QString::trimmed()`），若扫描受预算截断且未完整证明唯一性则返回 `scan_budget_exceeded`。
4. `paleo.map_sample_raster`：对干净、轴对齐本地 GDAL 栅格执行批量点采样（v1 仅支持 `nearest`），显式 CRS 严格变换并按输入点序与请求波段返回 `raw_value`、`value`（`raw * scale + offset`）、`is_nodata` 与边界状态（保留有效 `0.0`，先于缩放比对 GDAL + `userNoDataValues`）。

### 分层与隔离

| 层 | 新增 / 修改文件 | 职责与隔离边界 |
|---|---|---|
| 数据 | `src/services/mapobservationcontract.h` | 纯 Qt + `DataCatalog` 前向声明，共享精确四工具名（`isMapObservationTool`）、硬预算边界与 `Access` 抽象接口（零 `Qgs*`）。 |
| 功能（Schema / 校验） | `src/ai/chat/mapobservationtools.{h,cpp}`, `src/ai/chat/domaintools.cpp` | 完整 JSON Schema、严格外部参数校验（含 `unsupported_sampling_method` / `invalid_parameter_enum` / `conflicting_geometry_arguments`）与精确分派（不拦截 I3 `paleo.map_layer*` 与 I4 `paleo.map_locate`）。 |
| 功能（编排 / Runner） | `src/workflow/agentmapobservation.{h,cpp}`, `src/workflow/aichattoolrunner_observation.cpp`, `src/workflow/aichattoolrunner.{h,cpp}`, `src/workflow/aichattoolrunner_readiness.cpp` | 宿主 `CapabilityHost` + `checkContext(..., paleo::host::Read)` 门禁、`bindingRevision` / `generation` / `contextGeneration` / `callId` 守卫、在途 `invalidateContext()` 时以 `stale_session` 结算释放 runner 队列。 |
| QGIS 封装 | `src/qgis/agentmapobservationadapter.{h,cpp}`, `src/qgis/agentmapobservation_internal.h`, `src/qgis/agentmapobservation_{vector,raster}.cpp` | 头文件纯 Qt PIMPL（无 `Qgs*`/`qgs*.h`）；零懒加载（只读 `layerSvc->layer(id)` / `canvasCtl->canvasIfCreated()`）；拒绝脏编辑图层；矢量冷路径走 `GDAL_OF_READONLY`（不调 `PreviewIdentifyCore::ensureIndex`、`EvidenceMapAdapter::rebuildIndex`、`MappingFeatureIdentity::ensure`）；完结后回 owner 线程复核快照令牌与清理态；通过 `QCoreApplication::instance()` 派发结果避免跨线程解引用 `QPointer`。 |
| 组装根 | `src/app/agentmapobservationwiring.{h,cpp}`, `src/app/main.cpp` | `installAgentMapObservation(...)` 将 `AgentMapObservationAdapter` 注入 `AiChatToolRunner`。 |
| 本地化与构建 | `translations/paleo_{zh_CN,en}.ts`, `cmake/extra-j2-agent-map-observation-atoms.cmake`, `CMakeLists.txt` | 增补全部 51 条 J2 `tr()` 词条及英文译文，`check_ts_stale` / `check_l10n` / `sync_en_ts_skeleton --check` 全绿。 |

## 2. 独立 Oracle 与端到端验证

- **受控依赖与构建状态**：
  - `vendor/Data_service` 初始化于 `abbc489ef171d49f9a90c60cb0ce8b181c4eba85`。
  - `vendor/osgeo4w`（`.paleo-osgeo4w-lock.sha256 == 0703ddba7c2bd2e59ca5497415185ca7ebd935039324ee84c9defc3810cead37`）、`vendor/onnxruntime`、`vendor/ranuts-document` 经目录 junction 复用受控依赖；configure 输出 `-- office-editor: <build>/office-editor 已就绪`（零警告）；bundled Pi 生成核验通过（`b5f57e653b4b64a9efda9c66597b704b1be0c8744cd8efc7f8e7aad5c231f102`）。
- **独立 Oracle 测试矩阵**（`tests/tst_j2_map_observation_atoms.cpp`）：
  - 工具 Schema 完整性、`effects == paleo::host::Read`、与 I3/I4 精确分派隔离；严格参数校验（含 `unsupported_sampling_method`、`invalid_parameter_enum`、`invalid_parameter_value`）。
  - 未声明图层（`layer_not_declared`）、已声明未物化图层（`layer_not_materialized` 且物化态仍为 false）、脏编辑图层（`layer_dirty_editing`，不提交也不回滚）、缺失/失效/只读降级、宿主未绑定与未授权 `Read`、`stale_session` 在途作废恢复、`observation_token` 过期。
  - 矢量零落盘冷查询：`vec_utm.gpkg` SHA-256 在查询前后字节一致、`catalogRevision()` 不变；地理空间（`EPSG:4326`）米容差与投影空间（`EPSG:32650`）查询对照；确定排序分页；$> 2^{53}$ 的 `int64_string` 无损表达；超长字符串截断标记；敏感列脱敏（`api_key`、`password`）。
  - `paleo_feature_uid` 强约束：缺失 UID 列拒绝、Unicode 空白重复 UID（`"patch-alpha\u00A0"`）拒绝。
  - 栅格采样：`nearest` 数值、有效 `0.0` 非 NoData 保留、GDAL + `userNoDataValues` 先于 `scale + offset` 判别、越界点保序（含 $10^{20}$ 坐标零溢出）、调色板 `categorical` 语义、旋转仿射变换/缺失 CRS 拒绝。
- **真实生产链路与 GUI 证据**（`tests/tst_j2_map_observation_pi_wire.cpp`）：
  - 使用构建目录内真实的 bundled Pi（`node.exe`）与受控局部 SSE stub，完整走通：`Pi 进程 -> PiChatBridge -> AiChatController::dispatchTurnTool -> AiChatToolRunner -> AgentMapObservationAdapter -> paleo.tool-result.v1`（含 4 次 tool call + 一次故意 `method="bilinear"` 拒收并保留会话上下文）。
  - 验证 `paleo.tool-result.v1` 生成的 `resultRefs[0].ref` 经 `paleo.read_result` 离线分页续读，`PaleoTaskService::taskAdded` 计数为 `0`（不重执行空间查询）。
  - 真窗口 GUI 截屏（`PALEO_J2_GUI_EVIDENCE_DIR`）已保存至 `docs/evidence/j2-map-observation-atoms-20261128/`：
    - `01_initial_map_and_layers.png`：初始矢量/栅格渲染画布与图层树
    - `02_identify_current_viewport.png`：执行 `paleo.map_identify_features(current_viewport)` 后的只读回显与未变视图
    - `03_sample_raster_nearest.png`：执行 `paleo.map_sample_raster(nearest)` 后的波段数值回显
    - `04_rejected_bilinear_unchanged_view.png`：拒绝 `bilinear` 后视域与图层树完全未变

## 3. 独立审查发现与修复

独立只读代码审查共提出 4 项 P1 与 2 项 P2 建议，均已在当前提交前完成核实、修复与回归验证：

1. **P1 — 在途 `invalidateContext()` 导致 runner 卡死**：`AiChatToolRunner::invalidateContext()` 取消在途观测后原先未结束当前调用；现已重置 `m_activeIsMapObservation` 并调用 `finishActive(false, observationError("stale_session"))`（补充回归测试验证 `stale_session` 发射且 `!runner.busy()`）。
2. **P1 — `resolveVersionBinding()` 传参路径与只读打开方式**：改用 `<projectDir>/metadata/project.sqlite`（仅当存在时）并显式 `mvStore.setReadOnly(true)`，避免观测路径尝试建库或迁移。
3. **P1 — `tst_j2_map_observation_pi_wire` 中 `read_result` 分页续读键位与会话清理误伤**：改为按 `ChatResultStore::encode` 实际输出的 `resultRefs[0].ref` 强断言提取，移除破坏 `m_resultEpoch` 的 `setMapObservation(nullptr, nullptr)`，并用 `QSignalSpy(&taskSvc, &PaleoTaskService::taskAdded)` 实证零重执行。
4. **P1 — Worker 跨线程 inspect `QPointer`**：参照 `PiChatBridge` 模式将 worker 回调投递给 `QCoreApplication::instance()`，确保 `QPointer<AgentMapObservationAdapter>` 仅在 owner 线程检验。
5. **P2 — `validateParameters()` 提前掩盖 J2 精确机器错误码**：在 `AiToolSpec::validateExternalArguments` 与 `AiChatToolRunner::startNext()`（针对 `isMapObservationTool`）前置调用 `validateMapObservationArguments`，确保无效枚举/必填缺失在 Runner 面输出结构化 `code` + `field`（不退化为 `"本构建不可用"` 文本）。
6. **P2 — 栅格像素整型转换溢出 UB、GPKG 子图层静音回退与单要素超限标记**：栅格在 `static_cast<int>` 之前先校验有限性与边界；指定 `sublayerName` 未命中时直接返回 `layer_source_open_failed` 而不回退至 layer 0；单图斑超出响应上限返回 `response_budget_exceeded` 而非溢出或误标 `budget_truncated`。

## 4. 本地验证命令、结果与范围声明

以下验证均在 Windows 11 + MSVC 2022 + 受控 OSGeo4W / QGIS 4.2 / ORT / bundled Pi 本地真实环境执行：

- **受影响 C++ 测试（10/10 通过）**：
  `ctest --test-dir build -j1 --output-on-failure -R "^(tst_j2_map_observation_atoms|tst_j2_map_observation_pi_wire|tst_aichat|tst_aichatprojectquery|tst_agent_tool_contracts|tst_agent_tool_readiness|tst_i5_capabilityinspection|tst_h7_resultwire|tst_pichatbridge|tst_piprocess_native)$"` → **10/10 Passed**（88.87 sec）。
- **GUI 真实截屏运行**：
  `PALEO_J2_GUI_EVIDENCE_DIR=...\docs\evidence\j2-map-observation-atoms-20261128 build\tst_j2_map_observation_pi_wire.exe` → **Exit 0**（4 张 PNG 已视觉复核）。
- **Source gates（26/26 通过）**：
  `ctest --test-dir build -j1 --output-on-failure -R "^(layering|layering_strict|layering_selftest|layering_symbol_audit|layering_transitive|layering_qgs_audit|layering_link_audit|qgis_spread|qgis_spread_strict|file_budget|file_budget_strict|i18n|ui_invariants_strict|ui_size_strict|ui_tokens_strict|l10n|check_ts_stale|docs_drift|cpp_mainline|paleo_dev_ps1_selftest|paleo_dev_ps1_windows_compat|well_facies_input_audit|atomic_kernel_boundary|ci_known_reds|ci_gate_rules|qgis_versions)$"` → **26/26 Passed**（47.16 sec）。
- **全量 QGIS 传递闭包与差异格式校验**：
  - `python tools/check_layering.py --transitive --strict --qgis-include ".../vendor/osgeo4w/apps/qgis/include"` → **Exit 0**（功能层 QtWidgets 黄牌 0 处）。
  - `python tools/sync_en_ts_skeleton.py --check` → `zh=12256 en=12256 missing=0 extra=0`（Exit 0）。
  - `git diff --check` → **Exit 0**。

### 已知基线 / 显式范围边界

- **主干既有测试交叉断言（与 J2 无关）**：调研确认 `origin/master`（`63450a95`）上 `tst_i3_map_display_atoms` 第 313 行（期望 `dispatchAiTool("paleo.map_locate", {})` 返回 `NotFound`）与 `tst_i4_navigation_atoms` 第 260 行（期望 `dispatchAiTool("paleo.map_layers", {})` 返回 `NotFound`）在 I3/I4 合并后存在既有交叉断言失败；J2 工具已确认不吞并 I3/I4。
- **平台与能力边界**：
  - 本次全部本地编译、测试与 GUI 验证在 Windows 环境完成，Linux CI 环境未在本地实跑。
  - 首版 `paleo.map_sample_raster` 仅支持 `method="nearest"`（`bilinear` 等其他方法按契约显式拒绝为 `unsupported_sampling_method`）。
  - 仅观测 `LayerManifest` 声明且已在宿主物化、非编辑态的干净本地 OGR/GDAL 矢量与轴对齐栅格；不懒加载未物化图层，不修改任何磁盘文件或选区/显示状态。
