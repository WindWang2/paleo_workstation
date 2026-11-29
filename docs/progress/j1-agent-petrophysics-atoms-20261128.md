# J1：原生测井岩石物理计算与成果原子（实施记录）

- 分支：`codex/paleo-j1-agent-petrophysics-atoms-20261128`（worktree `../paleo-j1-agent-petrophysics-atoms`）
- 基线：`63450a95c1fe56be36501ecd77843e04e29f7c8d`（= 刷新后的 `origin/master`）
- 构建挂点：`cmake/extra-j1-agent-petrophysics-atoms.cmake`（根 `_paleo_extra_manifest` 仅追加一行，无 GLOB）
- 日期：2026-11-28 / 29

## 1. 交付范围

把八个**既有** C++ 岩石物理核（`src/algorithms/petrophys.*`：`vshGrLinear` /
`vshGrLarionovYoung` / `vshGrLarionovOld` / `vshGrClavier` / `phiDensity` / `phiNeutron` /
`phiSonicWyllie` / `swArchie`）开放为 Agent 可调用的持久操作原子。不复制任何公式，不引入
Expression / 脚本 / 新 DAG / 地层截窗；`algorithms/petrophys.*`、PetroPhysTaskService/Batch、
WellLogSet、LAS cache/reader、`Data_service` gitlink 均未改动。

| 身份 | 值 |
|---|---|
| capabilityId | `well.petrophysics_curve`（contractVersion 1，Callable） |
| algorithmId | `native:petrophysics_curve`（contractVersion 1） |
| 实现版本 | `1` |
| 工具 | `paleo.petrophysics_curve`（compute，三阶段）、`paleo.petrophysics_curve_read`（只读 typed 读取） |
| 端口 | `OUTPUT`（file / las / `agent_result/las` / ≤ 8 MiB）、`QC`（file / json / `agent_result/json` / ≤ 256 KiB） |
| 内部 schema | 计划 `paleo.petrophysics-curve-plan.v1`、快照 `paleo.petrophysics-snapshot.v1`、QC `paleo.petrophysics-curve-qc.v1`、读取页 `paleo.petrophysics-curve-read.v1` |
| 命令表 | `well.petrophysics_curve`（Agent-only 行，`src/services/commandspec.cpp`） |

业务单元：一口明确的井（+ 可核对的井筒/来源范围）、一个显式有限的 MD 样本窗、一个命名公式。
整条链路走生产路径：Pi → `AiChatToolRunner` → `CapabilityHost` prepare/start → Recovery / TaskService。

### 三段语义

- **prepare**：严格解码（实参不可信）→ 井实体映射与逐角色来源解析（catalog + 宿主 source
  resolver，核对 source/version/指纹/模型目录）→ worker 线程经 Data_service SDK 有界读窗
  （`maxLegacyBytes = 0`，前后核对 ModelChangeHead / SourceIndex / 曲线归属 / 井支 / 实际返回的
  单位与深度语义）→ 对齐归一化 → 窗口极值基线解析 → 内容寻址二进制快照
  （`.paleo/capability-ops/petrophys-snapshots/<sha256>/curves.bin`）→ 冻结计划入持久
  FrozenOperation，返回 operationId 与有界冻结事实（`frozen`，无路径）。
- **compute-only**：只接受 prepare 的 `source_operation_id`；立项前在工作线程核对私有快照，
  worker 只消费冻结快照调既有核，写 `OUTPUT.las`（既有 `LasWriter`）与 `QC.json` 到 attempt
  私有目录；写出后用既有 `LasParser` 做内存读回复核。私有成果，不发布。
- **publish**：只接受已计算的 `source_operation_id`；走宿主既有 copySource 路径成组提交
  LAS + QC 为 catalog 受管 `agent_result` 版本（receipt），不重算。

**成果是受管计算曲线，不写回 Data_service well_log 模型；publish 不设主曲线、不编辑地层、
不改变显示**（presentation = `not_requested`）。

### 公式 → 角色 → 参数 → 单位

| FORMULA | 角色（端口） | 必填参数 | 曲线 / 常数单位 |
|---|---|---|---|
| `vsh_linear` `vsh_larionov_young` `vsh_larionov_old` `vsh_clavier` | `GR` | `GR_BASELINE_MODE`；`fixed` 时 `GR_MIN` `GR_MAX` `GR_BASELINE_UNIT` | GR 响应单位原样（如 `API`/`GAPI`）；基线单位须与 GR 曲线声明单位一致 |
| `phi_density` | `RHOB` | `RHO_MA` `RHO_FLUID` `DENSITY_UNIT` | `G/CC` 或 `KG/M3` |
| `phi_neutron` | `NPHI` | `NEUTRON_UNIT` | `%`/`PERCENT`/`PCT`/`PU` 或 `V/V`/`DEC`/`DECIMAL`/`FRACTION` |
| `phi_sonic_wyllie` | `DT` | `DT_MA` `DT_FLUID` `SONIC_UNIT`，`CP`（≥1，默认 1） | `US/M` 或 `US/FT` |
| `sw_archie` | `RT` + `PHI` 或 `RT` + `RHOB` | `ARCHIE_POROSITY_SOURCE`；`phi_curve` → `POROSITY_UNIT`；`density_inline` → 密度三参；`ARCHIE_A` `ARCHIE_M` `ARCHIE_N` `RW`（均 > 0）`RW_UNIT` | RT/RW 同族：`OHM.M`/`OHMM`/`OHM-M` 或 `OHM.FT`/`OHMFT`/`OHM-FT` |

通用：`OUTPUT_MNEMONIC`（`[A-Za-z0-9_]{1,16}`，`DEPT` 保留）、可选 `OUTPUT_DESCRIPTION`
`QC_BAND_ENABLED`（默认 true）`QC_LO`/`QC_HI`（默认 0/1，显式默认而非专家阈值）、Archie 专属
`SW_CLAMP_TO_ONE`（默认 true）。所有地质常数显式给出且带单位；单位只按 `wellnumeric` 已知词表
换算，**空单位/未知单位一律拒绝**（不沿用遗留“空单位 = 标准单位”）；核前提在归一化到规范单位
之后判定（ρma > ρf、Δtf > Δtma、Cp ≥ 1、GR_MAX > GR_MIN、a/m/n/Rw > 0），单位族冲突拒绝不换算。

输入：`well_ref`（`wells`/`well_details` 的 WellRef 原样对象）、`roles`（角色 → `well_curves` 的
`metadataReady=true` input_ref）、`window{first_sample, sample_count}`（各角色同一索引窗）、
`processed`（raw/processed，都保留质量位）、两角色公式必填 `driver_role`。深度语义：只接受确实
Declared 的 MD、已知米/英尺、各角色同一基准；TVD/时间轴、非单调或重复轴、推断/未知类型与基准
一律拒绝。对齐：精确同轴（且同深度单位族）直接复用，否则确定换算后走既有 `resampleLinear`
（不外推、不跨缺失插值），未覆盖样本如实计缺测。

### 预算与硬上限

每角色 ≤ 8192 样本、≤ 2 角色；SDK 读预算 8 MiB（payload + metadata 文本 + legacy + blocks，
`maxLegacyBytes = 0`，计量进冻结事实 `read_metrics`）；快照 ≤ 512 KiB；输出 ≤ 8 MiB；
QC ≤ 256 KiB、越界区间 ≤ 256 段；typed 读取每页 ≤ 256 行（默认 64），每端口 ≤ 64 × 24 KiB。

窗口极值基线只取**选中窗口**内非空 GR 的极值（随计划摘要冻结，compute 只消费）；全缺失或常数
窗口在 prepare 即失败（`petrophysics_baseline_degenerate`），compute 全缺失失败
（`petrophysics_all_missing`），都不发布“成功”的空曲线。

### typed 读取

`paleo.petrophysics_curve_read{operation_id, first_row | cursor, row_count}`：记录准入（同文档、
同调用方作用域的本能力 schema-v2 记录）→ 端口字节/摘要取自持久 manifest → 链式复用
`Recovery::read`（当前授权、manifest 复核、AuthenticatedArtifactReader 返回范围认证）→ 纯内存
有界解析成行页（缺测 = `null` + `status: missing`，NaN 不进 JSON），并带回 operation 的真实
`execution / commitState / computeCount`。不 get/reconcile、不保存裸路径、不触发计算/发布/显示。

## 2. 文件对应

| 任务书建议 | 实际 |
|---|---|
| `src/services/petrophyscapabilityspec.{h,cpp}` | 身份常量 + 公式合同 + AlgorithmSpec/CapabilitySpec（单源） |
| `src/services/petrophysatomcontract.{h,cpp}`、`petrophysatom_internal.h` | 单位词表、严格解码、规范常数与核前提、`finalizeCurvePlan` |
| `src/services/petrophysatomplan.cpp` | 冻结计划 JSON 往返 / 摘要 / 事实 / 资源估算 / 校验 |
| `src/services/petrophysatominputs.{h,cpp}` | SDK 有界读窗、对齐归一化、内容寻址快照、`materializePetrophysPlan` |
| `src/services/petrophysatomresult.{h,cpp}` | 核编排、QC.json、LAS 写出与读回复核、读取页 |
| `src/workflow/petrophysatomoperation.{h,cpp}` | `CapabilityExecutionAdapter`（capture / inherit / validateFrozen / restore）、记录准入、二次发布前置核对 |
| `src/ai/chat/petrophystools.{h,cpp}` | 工具表、由合同投影的 schema、实参校验、分相 readiness |
| `src/app/petrophysatomwiring.{h,cpp}` | `installPetrophysCurveCapability`（受控 provider 由组装根注入） |
| `cmake/extra-j1-agent-petrophysics-atoms.cmake` | target_sources + 5 个 `add_paleo_test(... LIBS ...)` |
| 测试 | `tests/j1_petrophys_model.h`、`tests/j1_petrophys_fixture.h`、`tests/tst_j1_petrophys_{contract,inputs,operations,result_read,pi}.cpp` |

### 共享文件增量（均为最小追加）

- `CMakeLists.txt`：manifest +1 行。
- `src/services/algorithmspec.cpp`：`allSpecs()` +1 工厂调用。
- `src/services/capabilityspec.cpp`：table() +1 项。
- `src/services/commandspec.cpp`：+2 条 Agent-only 行。`well.petrophysics_curve` 为本能力所需；
  `unit.onnx_predict` 是基线既有缺口（I2 的能力已是 Callable 但缺该行，
  `tst_commandregistry::agentSurfaceIsExactlyCallableCapabilities` 在基线即红），按 I1 同款补齐。
- `src/ai/chat/domaintools.cpp`：schema / 校验 / 工具表各 +1 委托，`isAiCapabilityTool` +1 名，
  typed 读取 +1 条精确名路由；未知键分支对 J1 工具先交严格解码器（自授权限键给机器码）。
- `src/workflow/aichattoolrunner.{h,cpp}`、`aichattoolrunner_readiness.cpp`：两只工具的精确名分支
  与分相 readiness（仅新 prepare 依赖数值 provider）。
- `src/app/aiwiring.cpp`：`bindChatToolRunner` +1 安装调用。
- `tests/tst_aichat.cpp`、`tests/tst_aichatprojectquery.cpp`：工具表精确清单 / 计数配套更新。
- `translations/paleo_zh_CN.ts`、`translations/paleo_en.ts`：+50 条（源串与英文译文）。

## 3. 本地验证

全部为本地验证；未查询、未等待、未重跑托管 CI。构建/测试经 worktree 本地驱动执行：环境函数
（MSVC 环境、vendor 环境、Ninja 前缀修复）从 `paleo-dev.ps1` 原样取出，configure 指向仓库
管理的 `vendor/osgeo4w` 锁定前缀，`cmake --build --parallel 4`，`ctest -j1 --output-on-failure`
（offscreen）；并行重活经共享 mkdir 互斥锁串行（`.git/paleo-parallel-20261128-j/heavy-build.lock`）。
依赖一律仓库管理：OSGeo4W 锁定前缀、`vendor/onnxruntime`、`vendor/ranuts-document`（configure
无 office-editor 警告）、随构建交付的锁定 Pi/Node 运行时
（generation `b5f57e653b4b64a9efda9c66597b704b1be0c8744cd8efc7f8e7aad5c231f102`，Pi core 1.5.2 /
Node 22.23.5 / upstream `c3cc916…`）、`Data_service` @ `abbc489e`。未升级任何依赖锁。

### 编译

`paleo` 主程序链接通过（`build/paleo.exe`）；受影响测试 target 全部编出（见下）。

### J1 测试（`ctest -j1`，最终提交内容）

| 测试 | 结果 | 覆盖 |
|---|---|---|
| `tst_j1_petrophys_contract` | 120 passed | 注册表精确版本与八公式闭合性、单位词表、严格解码（权限键/版本/绑定/窗口/引用/参数）、核前提与单位冲突、深度语义、井支策略、计划往返/防篡改/摘要/事实、资源估算、schema 单源投影、readiness 分相 |
| `tst_j1_petrophys_inputs` | 22 passed | 真实 LAS 导入 → SDK 读窗 → 快照 → 计算；九条调用对拍手算 oracle 与原核；窗口极值基线；混合单位等价；英尺源重采样无外推；数值相同的米/英尺轴不算精确同轴；非均匀源网格节点间缺测；跨来源井支；读窗复核；快照内容寻址与修复；LAS/QC；深度精度；读取页 |
| `tst_j1_petrophys_operations` | 13 passed | 生产装配可见可路由；prepare→compute→typed 读取→publish→重放；幂等重放与冲突；宿主重启/来源变化后仍按冻结快照；provider 离线；父版本缺失；取消/过期/故障；readiness 分相；只读工程；被改快照经生产路径拒绝并修复；伪造引用物化前拒绝 || `tst_j1_petrophys_result_read` | 6 passed | 行窗/游标分页有界且合法 JSON；记录准入（未知/旧 schema/外域/尚无成果）；认证链（OUTPUT/QC 被改即拒）；provider 离线与父版本删除后仍可读 |
| `tst_j1_petrophys_pi` | 3 passed（0 skipped） | 真实 Pi 进程 + 回环受控模型端点：`well_details → well_curves → prepare(256 样本) → compute-only`；typed 读取 160 行超出内联预算 → H7 `chat-result-v1` 引用 → `paleo.read_result(/rows)` 3 页游标连续；publish；三次非法调用（遗留空单位 / 自带 `approved` / 伪造 source id）被拒且无副作用。所有 id/引用取自宿主回包。最终内容连跑 6 次稳定；显式 `PALEO_TEST_PI_NATIVE_ROOT/SHA256` 指向同一 generation 时同样真跑通过 |

### 受影响回归（44 个 C++ 测试，`ctest -j1`；与 J1 五测合计 49 个有实跑结果）

通过 41：`tst_aichat` `tst_aichatcapability` `tst_aichatcontroller` `tst_aichatprojectquery`
`tst_aichattoolloop` `tst_agent_operation_integrity` `tst_agent_readiness` `tst_agent_tool_contracts`
`tst_agent_tool_readiness` `tst_algorithm_*`(5) `tst_capability_*`(6) `tst_chatinvocationbinding`
`tst_commandregistry` `tst_g5_operation_presentation` `tst_geostat_atom_*`(2) `tst_h1_*`(2)
`tst_h3_plan_publication` `tst_h4_*`(2) `tst_h5_plan_preview` `tst_h7_*`(2) `tst_i5_*`(3)
`tst_operation_control` `tst_pichatbridge` `tst_tile_agent` `tst_unit_onnx_*`(2)。
（含 I1 地统计、I2 ONNX、I3/I4/I5 三个 H 系列等同用共享接缝的原子测试。）

未通过 3，均为基线既有、与本任务无关（未在本 PR 修改）：

- `tst_aitoolresultview::dockIntegrationAttachesStructuredView`：临时去掉 J1 工具登记后同样失败
  （基线实验），与本改动无关。
- `tst_i3_map_display_atoms::registryAndDispatchIsolation` / `tst_i4_navigation_atoms::dispatchRoutesExactNamesOnly`：
  两个并行 PR（#1076 I3、#1078 I4，均 2026-11-24）互相断言对方工具“未登记”，合并后即红。

### Source gates（与 `.github/workflows/ci.yml` Source gates 步同一批脚本，`QGIS_PREFIX=<worktree>/vendor/osgeo4w`）

44 条命令全部通过：`check_layering.py --strict / --selftest / --symbol-audit / --transitive /
--qgs-audit --strict / --link-audit`（qgs-audit 直连 134 = 基线 134，新增 0；功能层 QtWidgets 黄牌 0）、
`check_qgis_spread.py --strict`（169 = 基线，新增 0）、`check_ui_invariants` / `check_ui_size` /
`check_ui_tokens`（含 selftest）、`check_file_budget.py --strict`（49 = 基线，新增 0）、
`check_i18n` / `check_ts_stale`（缺失 0 = 基线 0）/ `sync_en_ts_skeleton --check` /
`check_qgis_versions` / `check_ci_scripts` / `check_env_redset` / `check_test_manifest --require-ort` /
`test_package_portable` / `test_make_appimage` / `check_docs_drift` / `check_agent_python_*` /
`check_pi_agent`、`cmake -P cmake/verify-cpp-mainline.cmake`（含 selftest）、
`cmake -P cmake/verify-extra-manifest-selftest.cmake`。所有基线文件未改动（只缩不涨）。
`git diff --check` 干净。

**clang-tidy 门禁**（`python3 tools/check_tidy.py`，BUILDING.md 本地门禁表所列；本地 clang-tidy
18.1.7，CI 钉 20）：相对基线改动的 16 个 src/ TU 全部通过。首跑有 1 处
`performance-unnecessary-copy-initialization`（`petrophysatom_internal.h` 的 `scalarMapJson` 从
QMap 迭代器的 const 引用拷贝构造 `const QVariant`），已改为 const 引用；修后重跑 J1 五测仍全绿。

`ctest` 侧另有 `paleo_dev_ps1_selftest` / `paleo_dev_ps1_windows_compat` 两项在本驱动下红：
原因是测试驱动把 OSGeo4W 的 `python`（无标准库）放在 PATH 前面；把可用 python 放到前面直接运行
两份自检均 PASS。与代码无关。

### 未覆盖

- 未跑全量 645 个测试，只跑了上面点名的受影响集合 + Source gates。
- 未跑 Linux 车道、ASan/UBSan、性能档；托管 CI 未查询、未等待。
- Pi 测试用回环脚本模型（非真实 LLM）；脚本模型只按宿主回灌的工具结果决定下一步。

## 4. 环境记录（供后续任务）

- 主 checkout 的 `vendor/osgeo4w`、`vendor/onnxruntime` 符号链接指向已删除目录；worktree 内按
  `BUILDING.md` 用 `./paleo-dev.ps1 bootstrap fetch-only` 重建了锁定前缀。
- `vendor/osgeo4w-setup.exe` 钉住的 URL 上游已漂移（重新下载的安装包 size/SHA 与锁不符）；用主
  checkout 里逐字节相同的已锁安装包（1032336 B，`6746638d…`）播种缓存后，仓库工具复核通过。
- Office 编辑组件须用工程钉住的 pnpm 11.4.0 构建（`corepack pnpm@11.4.0 -C <src> install
  --frozen-lockfile && run build`），未改任何锁。

## 5. 独立审查记录

由未参与实现的 Agent 只读审查完整 diff（对照任务书契约与宿主契约），结论 APPROVE WITH FIXES，
无 BLOCKER。逐条处置：

| 级别 | 发现 | 处置 | 验证 |
|---|---|---|---|
| M1 | 精确同轴判定只比数值不比单位：数值相同的米/英尺轴会被直接复用 | 精确同轴须深度单位同族，否则走换算 + `resampleLinear` | `numericallyEqualFootAxisIsNotAnExactAxis` |
| M2 | 重采样角色 `sourceNull ≤ missing` 不成立（节点间缺测不进入对齐结果），会误判计划无效 | 该不变量只对未重采样角色生效 | `sourceNullBetweenDriverNodesIsNotAPlanError` |
| M3 | 能力目录 describe 把会发布的 compute 工具报成只读 | 工具声明面取三阶段并集；逐次调用仍按 `publish_intent` 派生 | 合同测试 effects 断言；I5 三个测试通过 |
| m1 | 越界 double→int 转换（`1e300`）是 UB | 转换前先限域 | 合同测试窗口越界行 |
| m2 | typed 读取递归 lambda 与持有者互引，每次读取泄漏状态 | 每个出口延后清空 step，打断互引 | result_read / pi 测试 |
| m3 | 快照写路径在写之后才查链接；修复分支 `readAll` 无界 | 写前解析整条受管路径，rename 失败后再解析；读有界 | inputs 快照测试、operations 被改快照测试 |
| m4 | schema 把 `well_ref` 标成 string，解码器要 object | 改为对象 schema（九键必填、类型固定） | 合同测试 schema 投影 |
| m5 | 助记符可为 `DEPT`，与 LAS 深度道重名 | 保留 `DEPT`（大小写不敏感） | 合同测试 `mnemonic-depth` |
| m6 | 读取页每页重复整张越界区间表 | 读取页只带 QC 摘要，全表留在 QC.json | result_read / inputs |
| m7 | 只读工程下 readiness 说重放可用、runner 直接拒 | 实测宿主恢复层在只读下同样拒绝重放（与 readiness 的 Read 放行不同口径，属共享 readiness 既有行为，未改）；runner 保留与宿主一致的拒绝 | `readOnlyProjectRejectsEveryPhaseButStillReads` |
| n1 | 读取工具的权限键返回泛化码 | 改为 `untrusted_authority` | 合同测试 |
| n2 | schema 宣传 v1 会拒的绑定模式；`> 0` 的下界投影成含端点 | 枚举只留 `pinned-value`；严格正数投影成 `exclusiveMinimum`（词表在合同里） | 合同测试 |
| n5 | 资产名不含窗口，不同窗口成了同一资产的版本 | 资产名带 MD 窗口 | operations 测试 |
| m8 | 缺操作级被改快照测试 | 新增经生产路径的测试 | `tamperedSnapshotRefusesComputeThroughProductionPath` |

未处置（记录）：n3 井名/曲线名含控制字符时以泛化码 `petrophysics_invalid_plan` 拒绝；n4
`modelRoot` 等受管路径小工具有重复；n5 `.prepare-*` 临时目录在进程崩溃时可能残留；n6 单来源
无确认井支的请求如实记为 `unconfirmed`（设计如此）；无子进程崩溃级重启测试。

## 6. 已知限制

- **窗口是各角色同一索引窗**：采样率不同的角色，同一索引窗对应的深度范围不同，未覆盖的驱动
  节点如实计为缺测（`uncovered` 进冻结事实与 QC），不外推。
- **聊天路径的幂等键由宿主派生**（`chatinvocationbinding`：`pi-<sha256(session, turn, call,
  document)>`），模型给的 `client_request_id` 不直达日志；同键重放只在直接调用（非 Pi）路径成立。
- **typed 读取页超出内联预算时按 H7 结果引用送达**，模型需用 `paleo.read_result` 分页；宿主每轮
  回复预算有限（实测一个用户轮读到约 174 行后拒后续分页），大窗口逐行阅读需多轮，LAS 成果才是
  完整产物。
- 工具表面实参错误的文案沿用既有“本构建不可用：<机器码>”形态（所有工具同款），机器码保留。
- 同一 compute 操作只对应一组预留发布目标：换请求号再次发布同一成果返回
  `petrophysics_already_published` 并指回已有发布记录。
- typed 读取每页都经 Recovery 重新认证读取整份 QC/OUTPUT（不缓存），大成果分页读取偏重。

## 7. 可重放样例（真实 Pi 进程运行捕获，ID 来自临时测试工程）

井引用与 input_ref 取自生产查询回包（节选）：

```json
{"topic":"well_curves","well_ref":{"catalog_entity_id":"well-1","contract_version":1,
 "document_id":"fixture-document","model_available":true,
 "model_generation":"731a5214-938d-4147-8425-bf86d1fa12a9","model_head":"3",
 "model_store_id":"area-model","model_well_id":"1"}}
```

```json
{"code":"ok","curve_id":"1","depth_reference":"KB","depth_type":"MD","depth_unit":"M","name":"GR",
 "input_ref":{"curve_id":"1","depth_reference":"KB","depth_type":"MD","depth_unit":"M","log_set_id":"1",
   "source_ref":{"documentId":"fixture-document","fileRevisionId":"2f0149755bc1895ebd639d32b69165f3203bd7320b237430566c1274aff5763e",
                 "modelStoreId":"area-model","sourceId":"1"},
   "source_version_id":"ver-1","total_samples":"256","unit":"API","well_id":"1"},
 "log_set_id":"1","metadataReady":true,"total_samples":"256","unit":"API"}
```

prepare（线上幂等键已是宿主派生值）：

```json
{"client_request_id":"pi-7f9c87d1…","publish_intent":"prepare",
 "inputs":{"well_ref":{…},"roles":{"GR":{…input_ref…}},"window":{"first_sample":0,"sample_count":256},"processed":true},
 "parameters":{"FORMULA":"vsh_linear","OUTPUT_MNEMONIC":"VSH","GR_BASELINE_MODE":"fixed","GR_MIN":20,"GR_MAX":100,"GR_BASELINE_UNIT":"API"}}
```

```json
{"code":"prepared","execution":"prepared","commitState":"not_requested","computeCount":0,
 "operationId":"op-503bf2b4-b42d-491c-ba00-fb67acf47dc2",
 "frozen":{"formula":"vsh_linear","window":{"first_sample":"0","sample_count":256,"md_first":100,"md_last":107.96875,
   "depth_unit":"M","depth_reference":"KB","processed":true},
  "roles":[{"role":"GR","curve":"GR","curve_id":"1","unit":"API","canonical_unit":"API","unit_scale":1,
            "resampled":false,"samples":256,"missing":1,"uncovered":0}],
  "canonical_constants":{"GR_BASELINE_MODE":"fixed","GR_MIN":20,"GR_MAX":100,"GR_UNIT":"API","OUTPUT_UNIT":"v/v"},
  "gr_baseline":{"mode":"fixed","min":20,"max":100,"unit":"API","scope":"explicit_fixed"},
  "read_metrics":{"windows":1,"payload_bytes":6400,"metadata_text_bytes":524,"legacy_bytes":0,
                  "charged_bytes":6924,"read_byte_budget":8388608,"legacy_policy":"maxLegacyBytes=0"},
  "materialized":true,"kind":"agent_result_computed_curve"}}
```

compute-only：

```json
{"client_request_id":"pi-a58a5c09…","publish_intent":"compute-only",
 "inputs":{"source_operation_id":"op-503bf2b4-b42d-491c-ba00-fb67acf47dc2"}}
```

```json
{"code":"computed","execution":"succeeded","commitState":"not_requested",
 "operationId":"op-bd84ee89-3ade-4acf-b633-f348739b6fa4",
 "result":{"mnemonic":"VSH","unit":"v/v","samples":256,"valid":255,"missing":1,"min":0,"max":1,"mean":0.50185},
 "output":{"port":"OUTPUT","file":"OUTPUT.las","rows":256,"byte_size":5716,
           "sha256":"2372180c71420ceb4e66bc62d76b2b515891b3b5f7394b5ab1f608d3c830bfd8"},
 "qc":{"port":"QC","byte_size":3587}}
```

typed 读取（160 行超出内联预算 → 引用 → 分页）：

```json
{"operation_id":"op-bd84ee89-3ade-4acf-b633-f348739b6fa4","row_count":160}
→ {"payloadContract":"paleo.petrophysics-curve-read.v1","status":"succeeded",
   "transport":{"code":"result_referenced","maxBytes":8192,"status":"incomplete"},
   "resultRefs":[{"kind":"chat-result-v1","ref":"chat-result-v1:af811494…:88f4bc9c…"}],
   "retryAdvice":"do_not_repeat_execution"}
paleo.read_result {"result_ref":"chat-result-v1:af811494…:88f4bc9c…","selector":"/rows","page_size":128,"max_bytes":8192}
→ {"code":"ok","kind":"array","offset":0,"totalCount":160,"returnedCount":108,"hasMore":true,"nextCursor":"…",
   "entries":[{"index":0,"value":{"md":100,"value":0,"status":"ok"}},
              {"index":7,"value":{"md":100.21875,"value":null,"status":"missing"}} …]}
```

publish：

```json
{"client_request_id":"pi-7c2efbf2…","publish_intent":"publish",
 "inputs":{"source_operation_id":"op-bd84ee89-3ade-4acf-b633-f348739b6fa4"}}
→ {"code":"committed","execution":"succeeded","commitState":"committed",
   "operationId":"op-e1f0a296-807d-49c7-ba5a-0040453aa68d",
   "commitReceiptRef":"73610ecc-9d98-4598-82b1-cc0fe2da3abd",
   "receipt":{"algorithmId":"native:petrophysics_curve","algorithmContractVersion":1,"implementationVersion":"1",
     "members":[{"portId":"OUTPUT","assetId":"ast-465086d5-…","versionId":"ver-3665705e-…","path":"artifacts/derived/…/OUTPUT.las","byteSize":"5716","sha256":"2372180c…"},
                {"portId":"QC","assetId":"ast-24c935f8-…","versionId":"ver-77cccd37-…","path":"artifacts/derived/…/QC.json","byteSize":"3587","sha256":"de19b596…"}]}}
```

失败验收（同一 Pi 回路，均无副作用）：

| 请求 | 机器码 |
|---|---|
| GR 引用单位清空（遗留“空单位 = 标准”） | `petrophysics_unit_unsupported` |
| 参数里自带 `approved: true` | `untrusted_authority` |
| `compute-only` 带不存在的 `source_operation_id` | `untrusted_result_ref` |
