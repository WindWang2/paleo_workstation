# L1｜受管井曲线合成地震记录原子实施记录

- **工作分支**：`codex/paleo-l1-agent-synthetic-trace-atoms-20261130`
- **基线提交（`origin/master`）**：`c932d3c50968af8a7bc2cf78dfe5592f5f8d7da6`
- **独立 worktree**：`../paleo-l1-agent-synthetic-trace-atoms`
- **构建挂点**：`cmake/extra-l1-agent-synthetic-trace-atoms.cmake`
- **受控依赖与运行时**：OSGeo4W `vendor/osgeo4w`（lock SHA-256 `0703ddba7c2bd2e59ca5497415185ca7ebd935039324ee84c9defc3810cead37`）、Office 编辑器 `vendor/ranuts-document`、锁定 Pi 运行时（`windows-x86_64` SHA-256 `b5f57e653b4b64a9efda9c66597b704b1be0c8744cd8efc7f8e7aad5c231f102`）、`vendor/Data_service`（`abbc489ef171d49f9a90c60cb0ce8b181c4eba85`）

---

## 1. 交付能力、工具与算法契约

| 组件 | 权威标识 / 版本 | 注册位置 |
|---|---|---|
| Capability | `well.synthetic_trace` @ `contractVersion = 1`（`Callable`） | `src/services/synthetictracecapabilityspec.cpp`、`src/services/capabilityspec.cpp` |
| Algorithm | `native:well_synthetic_trace` @ `contractVersion = 1`（`native_cpp`，`complete = true`，`WholeTrace`，`Deterministic`） | `src/services/synthetictracecapabilityspec.cpp`、`src/services/algorithmspec.cpp` |
| Command | `well.synthetic_trace`（`SurfaceAgent`，Stage `well`） | `src/services/commandspec.cpp` |
| 时深候选发现工具 | `paleo.synthetic_inputs`（`host::Read`，契约 `paleo.synthetic-inputs.v1`） | `src/ai/chat/synthetictools.cpp` |
| 三阶段执行工具 | `paleo.synthetic_trace`（`prepare` / `compute-only` / `publish`；契约 `paleo.operation.v2`） | `src/ai/chat/synthetictools.cpp` |
| 认证成果读取工具 | `paleo.synthetic_trace_read`（`host::Read`，契约 `paleo.synthetic-trace-read.v1`） | `src/ai/chat/synthetictools.cpp` |

### 1.1 参数、默认值与工具路由

- 唯一标量参数：`parameters.ricker_hz`，`Double`，缺省 `25.0` Hz（由 `AlgorithmSpec` 单一真源填充），严格开区间 `0.0 < ricker_hz < 250.0` Hz（固定 `2.0` ms 步长对应 500 Hz 采样率、250 Hz Nyquist 上限）。未知参数返回 `synthetic_param_unknown`；非有限或非法数值返回 `synthetic_param_invalid` / `synthetic_frequency_out_of_range`。
- `binding_mode` 仅支持 `"pinned-value"`（`unsupported_binding_mode`），`contract_version` 仅支持 `1`（`unsupported_version`）。
- 精确工具名路由（`paleo::synthetic_tools::isSyntheticTool`：`paleo.synthetic_inputs`、`paleo.synthetic_trace`、`paleo.synthetic_trace_read`），不使用 `paleo.synthetic_` / `paleo.well_` 前缀，不抢占 K1、J1、K2、I4 路由。
- `forbiddenAuthorityKeys()` 严格拒绝外部传入权限/路径越权键（`approved`, `actor`, `scope`, `caller`, `caller_scope`, `path`, `file_path`, `filePath`, `output_path`, `snapshot_path`, `host`, `sql`, `handler`, `provider`, `epoch`, `document_id`, `parent_version_ids`, `drop_output_port`, `grid_wkt`, `frozen_head`）返回 `untrusted_authority`。

---

## 2. 硬上限与资源推导

所有常数唯一定义于 `src/services/synthetictracecapabilityspec.h`：

- `kMinCurveSamples = 2`，`kMaxCurveSamples = 65536`：单井同轴连续窗样点数上限 `65536`。
- `kMaxCurveReadBytes = 16 MiB`：单次 `prepare` 读取两条曲线共享同一 `ReadMetrics` + 16 MiB 配额；强制 `opts.maxLegacyBytes = 0`，未迁移至 chunk 存储的旧 BLOB 曲线直接拒绝（`synthetic_chunk_storage_required`）而不整文件加载。
- `kMaxTdPoints = 100000` 与 `kTdParseConservativeReserveBytes = 96 MiB`：Data_service `readTimeDepthAtRevision(..., maxPoints = 100000)` 前通过 `BudgetGuard` 向 `ProcessBudgetLedger` 预先申请 `96 MiB`（对应单条 TD payload ≤64 MiB 原文 + JSON DOM + 点列峰值），提取纯数值数组离开作用域即对称归还。
- `kMaxSnapshotBytes = 16 MiB`：内容寻址不可变快照 `snapshot.bin`（`.paleo/capability-ops/synthetic-trace-snapshots/<sha256>/snapshot.bin`）按真实线性编码尺寸上界校核与预留。
- `kMaxOutputSamples = 32768`，`kMaxWorkOps = 200000000`：`retainedInterfaces * outputSamples` 双重限流并按 `preflightSyntheticTrace` 预先估算，与 `kMaxComputeMemoryBytes = 32 MiB` 对齐。
- 三端口上限：`TIME`（`kMaxTimePortBytes = 32768 * 8 = 262144 B`）、`AMPLITUDE`（`kMaxAmplitudePortBytes = 32768 * 4 = 131072 B`）、`QC`（`kMaxQcJsonBytes = 64 KiB`）。
- 发现/读取分页：`paleo.synthetic_inputs` 页大小 `1..32`（缺省 `16`），扫描上限 `kInputsSlotScanCap = 64` 槽位、`kInputsBindingScanCap = 256` 绑定；`paleo.synthetic_trace_read` 每页样点 `1..512`（缺省 `128`），按 `paleo::chat::resultEnvelopeBytes` 动态裁剪至真实 UTF-8 发送信封字节以内；对 4 KiB 级窄配额（如 Pi 每轮配额）自动折叠重复重元数据（仅保留紧凑 `operation: {execution, commitState}` 与科学核心 `axis`/`amplitude`/`parameters`/`currentness`/`page`/`rows`），仍无法容纳 1 条样点对时返回 `page_budget_too_small`。

---

## 3. 科学语义、MD 起算面、单位/符号与支持/拒绝域

### 3.1 共用纯 C++20 算法核与传统口径一致

- 纯核位于 `src/algorithms/synthetictrace.{h,cpp}`（`interpTimeDepthLinear`、`preflightSyntheticTrace`、`computeSyntheticTraceCore`），无 QtWidgets/QGIS/SQLite 依赖。
- `SeismicTaskService::computeSyntheticSeismogram` 两重载均通过该核实现，`strictValidation = false` 保持原有错误文案与波形比特级一致（`tst_l1_synthetic_kernel::twoLayerOracleAndLegacyParity` 与 `tst_seismic_welltie` 验证）。
- `computeSyntheticTraceCore` 在 `max(1e-12f, rawMaxAbs)` 归一化之前真实记录 `diag.rawMaxAbsBeforeNorm`；当 `strictValidation = true` 时强制校验 `rawMaxAbsBeforeNorm > 0.0f`（拒绝全零结果 `ZeroAmplitude`）、`tEnd + dt > tEnd`（防浮点步长停滞 `GridStalled`）、最大输出样点数与工作量。

### 3.2 MD 起算面、轴对齐与质量/数值域门禁

- **MD 起算面闭环**：`query_project(topic='well_curves')` 与 `materializeSyntheticTracePlan` 共同强制要求 `depthOrigins.depthType`、`depthOrigins.depthUnit`、`depthOrigins.mdReference` 均为 `CurveDepthOrigin::Declared`，否则分别拒绝 `synthetic_semantics_required` 或 `synthetic_semantics_inferred`；且要求 AC 曲线、DEN 曲线与所选 `TimeDepth` 对象的 `mdReference` 精确一致（`synthetic_depth_reference_mismatch`）。
- **同井同井支**：`ac` 与 `den` 不能指向同一条 `curve_id`（`synthetic_duplicate_curve`）；若显式给出或来源绑定有多个确认井支，必须在 AC、DEN 与 TD 三者均证明一致，冲突/未确认/歧义返回 `synthetic_wellbore_unconfirmed` / `synthetic_wellbore_conflict` / `synthetic_wellbore_ambiguous`。
- **深度轴严格一致**：AC 与 DEN 按真实 MD（换算为 m 后）逐样点检查严格单调递增且相邻误差不超过 `1e-6` m（`synthetic_axis_invalid` / `synthetic_axis_mismatch`），不做隐式重采样或补间。
- **单位与符号不二次取反**：
  - AC 白名单：`us/m`、`us/ft` 等规范映射至 `us/m`（`1 / 0.3048`）；
  - DEN 白名单：`g/cm3`、`kg/m3`（`0.001`）等规范映射至 `g/cm3`；
  - MD 白名单复用 `paleo::wellnumeric::depthScaleToMetres`（`m`/`ft`）；
  - 时深单位：`ms`/`s` × `TWT`/`OWT`（`s` → `*1000.0`，`OWT` → `*2.0`），未知词（`unknown`/`?`/`n/a` 等）一律拒绝；
  - `Data_service::readTimeDepth`（`vendor/Data_service/src/flow/object_service.cpp`）已在内存中对 `timeSign == "negated"` 表取负，L1 **绝不**二次取负，已在 `tst_l1_synthetic_inputs::unitsAndNegatedSignEquivalence` 用等价对照验证。
- **质量与 float32 量化域**：未知质量位（`quality & ~0x7`）拒为 `synthetic_quality_unknown`；`SourceNull`（位 0）、`NaN`/`Inf` 或 `wellnumeric::isNullCurveValue` 拒为 `synthetic_missing_sample`；AC float32 量化后需满足 `double(f) > 1e-6`（`synthetic_ac_out_of_domain`），DEN 需满足 `f > 0.0f`（`synthetic_den_out_of_domain`）。
- **时深单调与覆盖域**：TD 换算到 (m, ms TWT) 后必须点数在 `2..100000`、MD 与 TWT 均严格递增、全窗口界面中点 MD 均不超出 TD 表端点（不外推，`synthetic_td_coverage_insufficient`）、至少保留 1 个有效反射界面（`|r| >= 1e-10` 且分母 `>= 1e-9`）。

---

## 4. 三阶段状态机、三端口成果与当前性三态

### 4.1 生命周期状态与恢复边界

1. **`prepare`**：在 owner 线程检验 Catalog 版本、`DocumentSession::epoch()`、唯一 `Confirmed + primary` TD `RelationChoiceView` 与模型根目录，worker 线程冻结 AC/DEN/TD 数值并原子落盘 `snapshot.bin`，返回 owner 线程后用 `preparation.validate` 复核 `epoch`/`catalogRevision`/live TD selection/AC+DEN+TD+targetVolume Catalog 版本后再登记持久 `OperationLog` 记录（`execution = "prepared"`, `commitState = "not_requested"`）。
2. **`compute-only`**：通过 `source_operation_id` 继承已持久化 `prepare` 记录，仅读取并校验 `snapshot.bin` 完整性（不再访问原始 LAS 或重写 SQLite），在独立尝试目录生成 3 端口私有成果并写 `artifactManifest`（`execution = "succeeded"`, `commitState = "not_requested"`, Catalog 0 新增版本）。
3. **`publish`**：经 `CapabilityHost::freezeSourcePublication` 继承 `compute-only` 的三端口阶段成果；仅 `publish` 阶段通过 `validateFrozen` 复核父版本存在与 `paleo::document::validateTimeDepthDependencies`（若 TD 主选择或修订变化，拒为 `time_depth_dependency_changed`）。成组提交为 `agent_result`，各成员 `extra` 均附带 `timeDepthDependencies`，绝不触发数值核重算；`priorSyntheticTracePublication` 阻止同作用域下不同 `client_request_id` 重复发布（`synthetic_trace_already_published`）；同 `client_request_id` 重放（含只读模式下）直接返回已提交收据。

### 4.2 三端口成果格式

| Port ID | 文件编码 | 内容与单位 |
|---|---|---|
| `TIME` | `TIME.f64le` | 小端 IEEE-754 float64，`ms` `TWT`，与保留界面最早 TWT 对齐到 `[max(0, minTwt-100), maxTwt+100]` 精确 `2.0 ms` 网格（样点数允许因非整起算起点产生 `[100,101]` 等差 ±1 容差，读取严格对照实测 `qc.sample_count`） |
| `AMPLITUDE` | `AMPLITUDE.f32le` | 小端 IEEE-754 float32，无量纲（`max(|A|)` 归一化且在 `QC` 记录归一化前 `raw_max_abs_before_norm` 与 `normalization_divisor`） |
| `QC` | `QC.json` | 有限 UTF-8 JSON，记录 `schema`, `capability_id`, `contract_version`, `operation_id`, `axis`, `amplitude`, `parameters`, `inputs`, `diagnostics`, `ports`（两二进制端口字节数与 SHA-256，绝不包含自身自哈希），作为正式输出端口（`diagnostic = false`）随 `agent_result` 成组提交 |

### 4.3 认证只读与当前性三态

- `paleo.synthetic_trace_read` 使用纯只读 `lookupSyntheticTraceRecord` 定位并核验 `documentId` + `callerScope` + `well.synthetic_trace@1`（不经过 `CapabilityRecovery::get()`/`results()` 的 reconcile 写入路径），经 `CapabilityRecovery::read()` 分页读回并对照 `artifactManifest` 的 `byteSize`/`sha256`、`QC` 端口一致性与 LE 字节序时间轴连续性。
- `assessSyntheticTdCurrentness` 基于 `validateTimeDepthDependencies` 只读返回三态：`current` / `changed`（选择或 TD 修订已变更）/ `unknown`（Catalog 不可用或元数据缺失）。

---

## 5. 本地实际验证与独立审查记录

### 5.1 独立审查发现与处置

使用只读 `research` 子代理对本 worktree 全部修改与新增文件执行独立审查，结果如下：
- **Critical / High / Medium**：`0` 项。
- **Low 1**：`src/ai/chat/domaintools.cpp:284-289` 中内部表单校验路径 `AiToolSpec::validateParameters` 先做 `parameter.enumValues` 本地化枚举校验，再调用 `validateSyntheticToolArguments`；外包/工具执行路径 `AiToolSpec::validateExternalArguments` 已优先执行严格契约校验并返回机器码（`unsupported_binding_mode` 等）。与 K1/J1 保持同一架构分层，未做破坏性改动。
- **Low 2**：`src/services/synthetictraceinputs.cpp:285-290` 因 `wellnumeric::isNullCurveValue` 将 `>= 1e29` 判为空值，`synthetic_float32_overflow` 在当前尺度下作为防御分支保留。
- **Low 3**：`samePath(root, dir.canonicalFilePath())` 与现有 `traceinversiontools.cpp` 口径一致，`!linkLike(dir)` 已显式排除符号链接与目录联接点。

### 5.2 实际运行命令与实测结果

在工作树 `c:/Users/wangj.KEVIN/projects/paleo-l1-agent-synthetic-trace-atoms` 配置 `build/`（Qt CMake 3.28+ / Ninja Release / MSVC 19.38 x64，`PALEO_OFFICE_EDITOR` 与锁定 `PALEO_PI_INSTALL_ROOT` / `PALEO_TEST_PI_NATIVE=ON` 零配置告警）：

1. 构建受影响目标：
   - `cmake --build build --parallel 2 --target paleo_selfcheck tst_seismic_welltie tst_aichat tst_aichatprojectquery tst_aichatcapability tst_aichatcontroller tst_commandregistry tst_i5_capabilitydescription tst_i5_capabilityinspection tst_i5_capabilityinspection_wire tst_l1_synthetic_kernel tst_l1_synthetic_inputs tst_l1_synthetic_operations tst_l1_synthetic_runner tst_l1_synthetic_pi -- -k 0`（及增量 `--parallel 4` 重建 `tst_aichattoolloop` 与五项 `tst_l1_synthetic_*`）：全部成功退出码 0。
2. `paleo_selfcheck.exe`：
   - `.\build\paleo_selfcheck.exe` → `SELFCHECK OK — 893 ms total`（35 providers、OGR、non-uniform map render）。
3. 受影响与 L1 全量 C++ 测试（`ctest --test-dir build -j1 --output-on-failure --no-tests=error -R "^(tst_seismic_welltie|tst_aichat|tst_aichatprojectquery|tst_aichatcapability|tst_aichatcontroller|tst_aichattoolloop|tst_commandregistry|tst_i5_capabilitydescription|tst_i5_capabilityinspection|tst_i5_capabilityinspection_wire|tst_l1_synthetic_)"`）：
   - **15 / 15（100%）通过，0 失败**，其中五项 L1 套件均 `0 skipped`：
     - `tst_l1_synthetic_kernel`：5 passed, 0 failed, 0 skipped
     - `tst_l1_synthetic_inputs`：6 passed, 0 failed, 0 skipped
     - `tst_l1_synthetic_operations`：5 passed, 0 failed, 0 skipped
     - `tst_l1_synthetic_runner`：6 passed, 0 failed, 0 skipped
     - `tst_l1_synthetic_pi`（真实 `pi-agent` 原生进程 4 轮完整工具闭环）：3 passed, 0 failed, 0 skipped
     - 已有回归：`tst_aichat`、`tst_aichatprojectquery`、`tst_aichatcapability`、`tst_aichatcontroller`、`tst_aichattoolloop`、`tst_seismic_welltie`、`tst_commandregistry`、`tst_i5_capabilitydescription`、`tst_i5_capabilityinspection`、`tst_i5_capabilityinspection_wire` 全部通过。
4. 全量源码闸门与 Qgs 传递闭包检查：
   - `ctest --test-dir build -j1 --output-on-failure --no-tests=error -E "^tst_" -LE "core|perf"` → **68 / 68（100%）通过**（含 `layering*`、`file_budget*`、`qgis_spread*`、`ui_invariants*`、`ui_size*`、`i18n*`、`l10n*`、`check_ts_stale*`、`cpp_mainline*`、`docs_drift*`、`extra_manifest_selftest`、`pi_agent*`）。
   - `python tools/check_layering.py --transitive --qgis-include C:/Users/wangj.KEVIN/projects/paleo-j1-agent-petrophysics-atoms/vendor/osgeo4w/apps/qgis/include` → 退出码 0（功能层 QtWidgets 黄牌 0 处）。
   - `git diff --check` → 退出码 0。

---

## 6. 已知限制与后续事项

- 不执行多井批量合成、井震自动标定、约束自动编辑或三维地震体显示叠加（分别属于独立业务边界）。
- 本机环境全仓未改动模块的存量 `tst_*` 未全量重新编译运行（仅运行受影响回归套件 10 项、5 项 L1 套件、`paleo_selfcheck` 及全部 68 项源码闸门）；所有验收严格依据本地实测结果，不以托管 CI 状态为依据。
