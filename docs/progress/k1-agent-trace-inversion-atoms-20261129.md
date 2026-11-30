# K1｜受管单道相对阻抗反演原子（2026-11-29）

## 1. 任务与基线信息

| 项目 | 记录值 |
|---|---|
| 任务 | K1：受管单道相对阻抗反演原子（`seismic.trace_relative_inversion` @ `1`） |
| 分支 | `codex/paleo-k1-agent-trace-inversion-atoms-20261129` |
| 独立 worktree | `../paleo-k1-agent-trace-inversion-atoms` |
| 起点 / 基线 | `origin/master` @ `7a5b4cf7e914e2559d513a4e9e26aa7157db759f` |
| `vendor/Data_service` gitlink | `abbc489ef171d49f9a90c60cb0ce8b181c4eba85`（只读初始化，未改动） |
| 受控依赖前缀 | `vendor/osgeo4w`（junction 自受控前缀；QGIS 4.2.x / Qt 6.11.3）、`vendor/onnxruntime`、`vendor/ranuts-document`（`office-editor` 零警告就绪） |
| Bundled Pi runtime generation | `b5f57e653b4b64a9efda9c66597b704b1be0c8744cd8efc7f8e7aad5c231f102` |
| 构建挂点 | `cmake/extra-k1-agent-trace-inversion-atoms.cmake` |

## 2. 公开能力、算法与工具契约

- **能力声明**：`seismic.trace_relative_inversion`（`contractVersion = 1`，`CapabilityExposure::Callable`，声明于 `src/services/traceinversioncapabilityspec.{h,cpp}`，登记入 `src/services/capabilityspec.cpp`）。
- **算法契约**：`native:trace_relative_inversion`（`contractVersion = 1`，`implementationVersion = "1"`，`AlgorithmExecutionShape::WholeTrace`，登记入 `src/services/algorithmspec.cpp`）。
- **命令注册表**：`seismic.trace_relative_inversion` 在 `src/services/commandspec.cpp` 注册为 `CommandKind::Compute`、`stage = "seismic"`、`surfaces = SurfaceAgent`（无 `SurfaceRibbon`）。
- **三只精确工具**（均在 `src/ai/chat/traceinversiontools.{h,cpp}` 定义，经 `src/ai/chat/domaintools.cpp` 与 `src/workflow/aichattoolrunner.cpp` 按精确名称集合路由，不抢占旧工具前缀）：
  1. `paleo.trace_inversion_inputs`（`host::Read`）：按已有 `asset_id` + `version_id` 分页扫描 `CatalogIndex::assetLinkPage("seismic_volume")` 与 `Data_service` 只读元数据，输出候选列表与可计算 `input_ref`（合同 `paleo.trace-inversion-inputs.v1`）。不读取地震振幅、不修改模型或关联。
  2. `paleo.trace_relative_inversion`（`computeEffects`：`prepare` / `compute-only` / `publish`）：
     - `prepare`：核验 `input_ref`（含 `documentId`、`catalog` 版本与 `areaModelGeneration`、`SegyQuickV1` 来源指纹、采样轴），读取整条完整 TWT 道与生成显式 Ricker 子波，写出内容寻址不可变快照 `.paleo/capability-ops/trace-inversion-snapshots/<sha256>/snapshot.bin` 并回读验证，返回持久 `operationId` 与无路径冻结事实（不跑数值核，不建 catalog 版本）。
     - `compute-only`：支持继承 `prepare` 的 `source_operation_id`（断源库、重启宿主后仍可凭私有快照计算）或直接传 `{input_ref, trace_index}` + `parameters`；执行既定核函数并写出且回读验证四成员私有成果集（不发布 catalog 版本）。
     - `publish`：继承 `compute-only` 的 `source_operation_id`，通过 `CapabilityHost` / `freezeSourcePublication` 成组提交四成员至 `agent_result`，统一挂接 `parentVersionIds = {sourceVersionId}`，不重算数值核；同 `client_request_id` 幂等重放返回原已提交记录，不同 `client_request_id` 对已提交/提交中源操作重复发布被拒绝（`trace_inversion_already_published`）。
  3. `paleo.trace_inversion_read`（`host::Read`）：认证读取已计算或已发布四端口成果（先读并校 `QC.json` 清单摘要/样本数，再按样点窗口经 `CapabilityRecovery::read` 精确字节区间读取 `REFLECTIVITY.f32` 与 `RELATIVE.f32`），返回 `paleo.trace-inversion-read.v1` 响应（含真实 `twt_ms`、反射系数、相对阻抗、显式语义字段与游标分页）。支持独立脱离源 `data.sqlite` 与源资产版本可读；任意产物或游标篡改均被哈希校验拒绝。

## 3. 受支持源子集与科学数学语义

- **源范围与轴校验**：
  - 仅接收 `TWT` 时间域地震体（`OWT` 明确拒绝为 `owt_unsupported`；未确认或其它 `timeType` 拒绝为 `time_type_unknown`）。
  - 支持 `time_unit` 为 `ms`（尺度 `1.0`）和 `s`（尺度 `1000.0`），内部 `QC.json` 与 read 页统一换算为 `twt_ms = first_time_ms + sample_index * sample_interval_ms`。
  - 允许负起始时间（`first_time < 0`，如 `-16 ms`、`delrt < 0`），严禁静默夹零。
  - `trace_index` 为 `0`-based 文件道序号（`< trace_count`），不与 SEG-Y `traceNumber` 或 `inline/xline` 混用。
  - `Data_service::SegyReader` 将 SEG-Y 中非有限值规范化为 `NaN`；快照与读取阶段对额外注入的 `±Inf` 均拦截为 `seismic_trace_inf_unsupported` / `trace_inversion_result_invalid`。
- **双内核与相对阻抗不可混同语义**：
  - 两个原核始终固定传 `lowFreq = nullptr`：
    1. `bandlimited`（`paleo::inversion::bandlimitedInversion`）：`relative_semantics = "log_relative_demeaned"`，`low_freq_merged = false`，`low_cut_applied = false`，`relative_unit = "1"`；参数闭集中**不暴露且严格拒绝 `LOW_CUT_HZ`**（传即报 `trace_inversion_param_unknown`）。
    2. `sparse_spike`（`paleo::inversion::sparseSpikeInversion`）：`relative_semantics = "seed_one_recursive_ratio"`（递推种子 `1.0`），`low_freq_merged = false`，`low_cut_applied = false`，`relative_unit = "1"`；要求显式 `LAMBDA_MODE`（`fixed` 时 `LAMBDA > 0` 必填，`auto_existing` 按现有规则 `0.05 * max|A^T s|` 计算且禁止同时传 `LAMBDA`）。`bandlimited` 禁止出现任何稀疏参数。
  - **显式子波与显式振幅标定**：仅允许 `WAVELET_TYPE = "ricker"`，要求 `WAVELET_FREQ_HZ > 0`（须严格低于道 Nyquist 频率）与 `WAVELET_LENGTH_MS > 0`（吸附为 `[3, 513]` 奇数样点数且不超过道长）；快照中的 `Wavelet::amplitudeScale` 恒置 `0.0`，不重复叠加子波振幅权重。`AMPLITUDE_SCALE > 0` 必填且无默认值，产物显式标注 `physical_well_tie_calibrated = false` 与 `amplitude_scale_basis`（默认 `caller_supplied_scale`）。
  - **缺测与数值溢出处理**：源 `NaN` 样点在四端口二进制输出中写为规范 IEEE-754 little-endian qNaN (`0x7fc00000`)，在 JSON 读取页序列化为 `null` + `"status": "missing"`（绝不输出 `"NaN"`/`"Infinity"`）；若有限输入在内核输出产生非有限值，立即以 `trace_inversion_numeric_overflow` 失败并清理无效产出。

## 4. 资源硬上限与文件格式

| 约束 / 上限 | 取值 |
|---|---|
| 道样点数 `[kMinTraceSamples, kMaxTraceSamples]` | `[16, 65536]`（`float32` 单端口上限 `256 KiB`） |
| Ricker 子波样点数 `[kMinWaveletSamples, kMaxWaveletSamples]` | `[3, 513]` 奇数样点，且 `<= traceSamples` |
| FISTA 迭代上限 `[kMinSparseIterations, kMaxSparseIterations]` | `[8, 2000]`（缺省 `200`）；`RELATIVE_TOLERANCE` in `[1e-9, 1e-1]`（缺省 `1e-4`） |
| 工作量硬上限 `kMaxSparseWorkOps` | `250,000,000`（估算公式溢出与超限均在分配前拒绝） |
| 内存预算上限 | Prepare `16 MiB`，Compute `32 MiB`（接入 `ProcessBudgetLedger` `BudgetCallbacks`/`BudgetGuard`） |
| 工件大小上限 | `snapshot.bin <= 512 KiB`；`WAVELET.json <= 64 KiB`；`QC.json <= 128 KiB`；`REFLECTIVITY.f32`/`RELATIVE.f32 <= 256 KiB` |
| 分页边界 | `paleo.trace_inversion_inputs`：`page_size` 1–32（缺省 16），`maxScan = 256`；`paleo.trace_inversion_read`：`sample_count` 1–256（缺省 64） |
| 四成员输出端口集 | `REFLECTIVITY` (`REFLECTIVITY.f32`), `RELATIVE` (`RELATIVE.f32`), `WAVELET` (`WAVELET.json`), `QC` (`QC.json`) |

## 5. 共享瘦接缝与模块分层

- **`src/catalog/catalogindex.{h,cpp}` & `src/catalog/catalogindex_pages.cpp` & `src/catalog/datacatalog.{h,cpp}`/`datacatalog_pages.cpp`**：新增 `assetLinkPage(assetId, role, after, limit, maxScan, cursorValid)`，直接切片索引 `m_linksByAsset`；`lastKey` 按每个被扫描的候选行推进（而非仅按匹配 `role`），防止稀疏角色页游标停滞。
- **`src/algorithms/inversion/sparse.{h,cpp}`**：`SparseSpikeResult` 增加 `bool cancelled = false`，新增 7 参 `sparseSpikeInversion(..., isCancelled)` 重载，在幂迭代与 FISTA 主循环逐轮协作检查取消；既有 6 参重载保持原签名与零行为变化。
- **层契约与基线零变动**：所有新增与修改 `src/` 文件前三行均标注正确 `// 层：<数据|功能|组装根|测试壳>`；`src/services/` 与 `src/catalog/` 无任何 `QtWidgets`、`ui/` 或 `workflow/` 引用；未修改任何 `tools/*-baseline.txt` 或 `tools/ts_stale_baseline.json`。

## 6. 真实抓包请求/响应样例（取自本地测试实跑）

以下 JSON 均采自 `tst_k1_trace_inversion_operations`（`RelWithDebInfo`，`PALEO_K1_CAPTURE_SAMPLES_PATH` 实跑落盘）：

### 6.1 输入发现（`paleo.trace_inversion_inputs`）
```json
// request
{"asset_id":"ast-1","version_id":"ver-1"}
// response
{"asset_id":"ast-1","candidates":[{"amplitude_unit":"arbitrary","input_ref":{"amplitude_unit":"arbitrary","asset_id":"ast-1","contract_version":1,"model_generation":"0ab090d2-4c24-4d78-a06a-3e2e789fe3e9","sampling":{"first_time":-16,"sample_count":64,"sample_interval":2,"time_reference":"SRD","time_type":"TWT","time_unit":"ms"},"survey_entity_id":"survey-synth","trace_count":"2","version_id":"ver-1","volume":{"id":"1","kind":"volumes","revision":"f258dd86-1a2f-4ae9-a65a-192ef8729f39:2","source":{"documentId":"fixture-document","fileRevisionId":"quick:f0230150dfb4ad9218b28b79471314803120488f90462f4852816d093b24d417","modelStoreId":"area-model","sourceId":"1"}}},"link_primary":true,"link_role":"seismic_volume","reason":"supported","sampling":{"first_time":-16,"sample_count":64,"sample_interval":2,"time_reference":"SRD","time_type":"TWT","time_unit":"ms"},"supported":true,"survey_entity_id":"survey-synth","survey_name":"synth","trace_count":"2","volume_id":"1"}],"catalog_revision":2,"code":"ok","contract":"paleo.trace-inversion-inputs.v1","model_generation":"0ab090d2-4c24-4d78-a06a-3e2e789fe3e9","ok":true,"page":{"has_more":false,"returned_count":1,"rows_visited":1,"total_links":1},"version_id":"ver-1"}
```

### 6.2 `prepare` → `compute-only` → `publish` 链（`paleo.trace_relative_inversion`）
```json
// prepare response (truncated summary highlights; computeCount=0, execution="prepared")
{"cancelRequested":false,"code":"prepared","commitState":"not_requested","computeCount":0,"contract":"paleo.operation.v2","execution":"prepared","frozen":{"asset_id":"ast-1","axis":{"first_time_ms":-16,"sample_count":64,"sample_interval_ms":2,"time_reference":"SRD","time_type":"TWT","time_unit":"ms"},"calibration":{"amplitude_scale":2,"amplitude_scale_basis":"caller_supplied_scale","input_amplitude_unit":"arbitrary","physical_well_tie_calibrated":false},"low_cut_applied":false,"low_freq_merged":false,"materialized":true,"method":"bandlimited","missing_count":0,"relative_semantics":"log_relative_demeaned","relative_unit":"1","schema":"paleo.trace-relative-inversion-plan.v1","snapshot_bytes":1269,"snapshot_sha256":"152eea2ac3f9c1bb901c9811960e6bf3d29e35964768213ce5c69070167fdf6c"},"ok":true,"operationId":"op-105cd62a-3f16-4304-b393-8d0a7bf68ea0","presentation":"not_requested"}

// compute-only request & response (inherits prepare operationId)
{"binding_mode":"pinned-value","client_request_id":"chain-comp-1","contract_version":1,"inputs":{"source_operation_id":"op-105cd62a-3f16-4304-b393-8d0a7bf68ea0"},"publish_intent":"compute-only"}
{"amplitude_scale_used":2,"clamped_fraction":0,"code":"computed","commitState":"not_requested","computeCount":1,"contract":"paleo.operation.v2","converged":true,"execution":"succeeded","low_cut_applied":false,"low_freq_merged":false,"method":"bandlimited","missing_count":0,"ok":true,"operationId":"op-68892d5c-b34b-4453-aef1-f7ae5a24a7c3","physical_well_tie_calibrated":false,"qc_sha256":"63a1c7e2811c66eccc687ffda639077ebab852b3e9a53f8c764867afbab6ca06","reflectivity_sha256":"dc2a6bf7a7934de8af52dcb2c186557f5b6a25f7e75ba7c64e024641b65aad98","relative_semantics":"log_relative_demeaned","relative_sha256":"1911032708de17922d19b32db925678758ec1c4360baa54f11f60be269caafcc","relative_unit":"1","sample_count":64,"stop_reason":"completed","valid_count":64,"wavelet_sha256":"a0d8a4bd70ab1c4c2a6ec7e6a28761dc56962249e20aef9abc199d42ce93b9c8"}

// publish request & receipt (4-port group commit, parentVersionIds=["ver-1"])
{"binding_mode":"pinned-value","client_request_id":"chain-pub-1","contract_version":1,"inputs":{"source_operation_id":"op-68892d5c-b34b-4453-aef1-f7ae5a24a7c3"},"publish_intent":"publish"}
{"code":"committed","commitReceiptRef":"746e3866-2bcc-4bda-bb4c-d8689713084c","commitState":"committed","computeCount":0,"execution":"succeeded","ok":true,"operationId":"op-c9d7cf59-dad5-4381-b557-840ae4f2afa2","receipt":{"algorithmContractVersion":1,"algorithmId":"native:trace_relative_inversion","code":"committed","implementationVersion":"1","members":[{"portId":"REFLECTIVITY","byteSize":"256"},{"portId":"RELATIVE","byteSize":"256"},{"portId":"WAVELET","byteSize":"756"},{"portId":"QC","byteSize":"3116"}],"parentVersionIds":["ver-1"]}}
```

### 6.3 认证数值读取（`paleo.trace_inversion_read`，`sparse_spike` + `auto_existing`）
```json
// request
{"operation_id":"op-17034975-0b82-450b-a5cc-1e728b220156","sample_count":8}
// response
{"axis":{"first_time":-16,"first_time_ms":-16,"sample_count":64,"sample_interval":2,"sample_interval_ms":2,"time_reference":"SRD","time_scale_to_ms":1,"time_type":"TWT","time_unit":"ms"},"calibration":{"amplitude_calibrated":true,"amplitude_scale_basis":"caller_supplied_scale","amplitude_scale_requested":1,"amplitude_scale_used":1,"input_amplitude_unit":"arbitrary","physical_well_tie_calibrated":false},"code":"ok","computed_by_operation_id":"op-17034975-0b82-450b-a5cc-1e728b220156","contract":"paleo.trace-inversion-read.v1","diagnostics":{"clamped_fraction":0,"converged":true,"iterations":145,"lambda_mode":"auto_existing","lambda_rule":"0.05*max|A^T s|","lambda_used":0.04933058009298685,"max_clamped_fraction":0.1,"max_iterations":250,"relative_tolerance":0.0001,"residual_energy_ratio":0.003004994149182968,"source_missing_count":0,"stop_reason":"tolerance","valid_count":64},"low_cut_applied":false,"low_freq_merged":false,"method":"sparse_spike","ok":true,"operation":{"commitState":"not_requested","computeCount":1,"execution":"succeeded"},"operation_id":"op-17034975-0b82-450b-a5cc-1e728b220156","page":{"first_sample":0,"has_more":true,"next_sample":8,"returned_count":8,"sample_count":8,"total_samples":64},"relative_semantics":"seed_one_recursive_ratio","rows":[{"reflectivity":0,"relative_impedance":1,"sample_index":0,"status":"ok","twt_ms":-16},{"reflectivity":0,"relative_impedance":1,"sample_index":1,"status":"ok","twt_ms":-14},{"reflectivity":0,"relative_impedance":1,"sample_index":2,"status":"ok","twt_ms":-12},{"reflectivity":0,"relative_impedance":1,"sample_index":3,"status":"ok","twt_ms":-10},{"reflectivity":0,"relative_impedance":1,"sample_index":4,"status":"ok","twt_ms":-8},{"reflectivity":0,"relative_impedance":1,"sample_index":5,"status":"ok","twt_ms":-6},{"reflectivity":0,"relative_impedance":1,"sample_index":6,"status":"ok","twt_ms":-4},{"reflectivity":0,"relative_impedance":1,"sample_index":7,"status":"ok","twt_ms":-2}],"units":{"reflectivity":"1","relative_impedance":"1","time":"ms"}}
```

## 7. 独立审查与修复记录

- 委派只读 `research` subagent 对全部新增/修改文件（29 个 K1 相关源文件及装配点/基线文件）进行逐项合同审查：**0 CRITICAL / 0 MAJOR**，发现 **1 项 MINOR** 与 **1 项 INFO**：
  1. **[MINOR，已修复]** `src/workflow/traceinversionoperation.cpp` `priorTraceInversionPublication()`：此前仅检查 `owner.frozenRequest.phase == "publish"` 与 `sourceOperationId`，若初次 `publish` 在 `prepareAlgorithmOutputSet` 写出 `artifactManifest` 之后但在 `commitSet()` 失败（`commitState` 仍为 `not_requested`/`failed`），后续以新 `client_request_id` 重试会被误拒为 `trace_inversion_already_published`。现已增加 `owner.commitState == "committed" || owner.commitState == "publishing"` 判定，修复后已重编并重跑全部测试。
  2. **[INFO]** `src/workflow/aichattoolrunner_readiness.cpp`：共享 `readinessForSpecInContext()` 对已知幂等重放键降级检查 `Read`（与 H4/J1 共口径），而 `runTraceRelativeInversion()` 在执行期仍按 `catalog->refusesWrites()` 拒绝 `project_read_only`；保持既有平台语义不改共享文件。

## 8. 本地验证结果与限制说明

### 8.1 构建与 K1 专项测试（最终代码提交上实跑）
- `cmake --build build --parallel 4 --target paleo tst_k1_trace_inversion_contract tst_k1_trace_inversion_inputs tst_k1_trace_inversion_numeric tst_k1_trace_inversion_operations tst_k1_trace_inversion_read tst_k1_trace_inversion_pi`：编译与链接通过（`/utf-8 /W4`，bundled Pi generation 验证通过，`office-editor` 零警告）。
- `ctest --test-dir build -j1 --output-on-failure --no-tests=error -R "^tst_k1_trace_inversion_"`：**6 / 6 通过（0 failed，0 skipped）**：
  - `tst_k1_trace_inversion_contract`：Passed (0.12s)
  - `tst_k1_trace_inversion_inputs`：Passed (3.88s)
  - `tst_k1_trace_inversion_numeric`：Passed (0.25s)
  - `tst_k1_trace_inversion_operations`：Passed (15.80s)
  - `tst_k1_trace_inversion_read`：Passed (6.85s)
  - `tst_k1_trace_inversion_pi`：Passed (15.38s，真 bundled Pi 进程 + loopback 模型端到端四轮闭环 + H7 `chat-result-v1:` / `paleo.read_result` 分页 + 线上工具表与私有路径零泄漏校验，**0 skipped**)

### 8.2 受影响回归测试
- `ctest --test-dir build -j1 --output-on-failure --no-tests=error -R "^(tst_capability_seismic_input|tst_aichat|tst_aichatprojectquery|tst_aichatcapability|tst_aichatcontroller|tst_aichattoolloop|tst_agent_readiness|tst_datacatalog_sqlite|tst_chatinvocationbinding|tst_pichatbridge|tst_h7_resultbudget|tst_h7_resultwire|tst_inversion_native|tst_inversion_wavelet|tst_inversion_lowfreq|tst_inversion_bandlimit|tst_inversion_sparse|tst_inversion_welltd|tst_inversion_workflow|tst_inversion_panel|tst_inversion_realarea|tst_inversion_volume|tst_commandregistry|tst_agent_tool_contracts|tst_agent_tool_readiness|tst_agent_operation_namespace|tst_agent_operation_integrity|tst_h4_operation_discovery|tst_h4_operation_list_tool|tst_i5_capabilitydescription|tst_i5_capabilityinspection|tst_i5_capabilityinspection_wire)$"`：**32 / 32 通过**。

### 8.3 源码门禁（显式 `QGIS_PREFIX`）
- `tools/check_layering.py --strict` / `--selftest` / `--symbol-audit` / `--qgs-audit --strict` / `--link-audit` / `--transitive --strict --qgis-include vendor/osgeo4w/apps/qgis/include`：全部通过（0 层违规，0 新增直连，0 传递债回升）。
- `tools/check_qgis_spread.py --strict`、`tools/check_file_budget.py --strict`、`tools/check_qgis_versions.py`、`tools/check_ci_scripts.py`、`tools/check_docs_drift.py`、`tools/check_i18n.py`、`tools/check_ts_stale.py`（missing=0）、`tools/sync_en_ts_skeleton.py --check`（`zh=12357 en=12357 missing=0 extra=0`）、`tools/check_ui_invariants.py`、`tools/check_ui_size.py`、`tools/check_ui_tokens.py`、`tools/check_pi_agent.py`、`tools/check_test_manifest.py --build build --require-ort`、`cmake -P cmake/verify-cpp-mainline.cmake`、`cmake -P cmake/verify-extra-manifest-selftest.cmake`、`git diff --check`：全部通过。

### 8.4 已知边界与非目标
- 不支持 `OWT` 或未确认 `timeType` 地震体；不自动修复未投影/未链接目录。
- 不暴露无物理标定的 `LOW_CUT_HZ`，也不执行低频模型拼合或绝对声阻抗反演（K1 专注受控相对阻抗核 `log_relative_demeaned` / `seed_one_recursive_ratio`）。
- 仅本地 Windows `RelWithDebInfo` 构建与测试；未改动 GUI/单井视图（属 K2 范围）与地震属性族。
