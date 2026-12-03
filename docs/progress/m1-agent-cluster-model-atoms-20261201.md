# M1｜受管多曲线原生聚类模型拟合与应用原子实施记录

- **工作分支**：`codex/paleo-m1-agent-cluster-model-atoms-20261201`
- **基线提交（`origin/master`）**：`2bc76905c472965892be7741870698b238080107`
- **独立 worktree**：`../paleo-m1-agent-cluster-model-atoms`
- **构建挂点**：`cmake/extra-m1-agent-cluster-model-atoms.cmake`
- **受控依赖与运行时**：OSGeo4W `vendor/osgeo4w`（目录联接到同主机 J1 worktree 的已验证锁定前缀）、Office 编辑器 `vendor/ranuts-document`（同源联接）、锁定 Pi 运行时（`windows-x86_64` SHA-256 `b5f57e653b4b64a9efda9c66597b704b1be0c8744cd8efc7f8e7aad5c231f102`，Pi core 1.5.2 / Node 22.23.5）、`vendor/Data_service`（`abbc489ef171d49f9a90c60cb0ce8b181c4eba85`）

---

## 1. 交付能力、工具与算法契约

| 组件 | 权威标识 / 版本 | 注册位置 |
|---|---|---|
| Capability | `well.cluster_model` @ `contractVersion = 1`（`Callable`，`Compute`，`publishEffect = optional`，`cancelSupported`，`restartable`） | `src/services/wellclustercapabilityspec.cpp`、`src/services/capabilityspec.cpp` |
| Algorithm | `native:well_cluster_model` @ `contractVersion = 1`（`native_cpp`，`complete = true`，`WholeTrace`，`Deterministic`） | `src/services/wellclustercapabilityspec.cpp`、`src/services/algorithmspec.cpp` |
| Command | `well.cluster_model`（`SurfaceAgent`，Stage `well`） | `src/services/commandspec.cpp` |
| 三阶段执行工具 | `paleo.well_cluster`（`mode=fit\|apply`；`publish_intent=prepare\|compute-only\|publish`；契约 `paleo.operation.v2`） | `src/ai/chat/wellclustertools.cpp` |
| 认证成果读取工具 | `paleo.well_cluster_read`（`view=summary\|model\|samples`；`host::Read`；契约 `paleo.well-cluster-read.v1`） | `src/ai/chat/wellclustertools.cpp` |

没有新增输入发现工具：曲线引用直接复用 `paleo.query_project(topic='well')` / `topic='well_curves'` 的公开 `well_ref` / `input_ref`。工具按**精确名称集合**路由（`paleo::well_cluster_tools::isWellClusterTool`），不使用 `paleo.well_` 前缀；`tst_aichat` / `tst_aichatprojectquery` 的全表断言由 67 增至 69。

### 1.1 参数、默认值与请求合同

- FIT 参数经 `parameters` 传入并由 `AlgorithmSpec` 单一真源填充默认值：`method`（`kmeans` 缺省 / `diag_gmm`）、`k`（1–32，缺省 2）、`seed`（**规范 uint64 十进制字符串**，缺省 `"42"`；拒绝 JSON 数字、前导零、非数字与溢出）、`max_iterations`（1–200，缺省 100）。`tolerance=1e-6` / `varianceFloor=1e-6` 冻结为内核常量，不开放为参数（它们只影响数值迭代，不是地质判据）。
- `inputs`（prepare）：`{mode, well_ref, features, processed[, model_ref]}`；`features` 为 2–8 个 `{slot, curve_name, window{input_ref, first_sample, sample_count}}`，数组顺序必须与 `slot` 一致，同一井、同一窗口、不同 `curve_id`/`curve_name`、同一 `depth_reference` 与井支键。`compute-only` / `publish` 只接受 `{source_operation_id}`。
- `model_ref`（仅 apply）：`{contract_version, implementation_version, operation_id, port_id="MODEL", sha256, byte_size}`，对象形状不代表授权；`apply` 携带任何 FIT 参数即 `cluster_fit_params_not_allowed`，`fit` 携带 `model_ref` 即 `cluster_model_ref_unexpected`。
- `binding_mode` 仅 `pinned-value`；`contract_version` 仅 `1`；越权键（`approved`/`actor`/`scope`/`caller`/`path`/`file_path`/`host`/`sql`/`handler`/`provider`/`epoch`/`document_id`/`parent_version_ids`/`centers`/`mean`/`sd`/`variances`/`weights`/`model_json`/`model_path` 等）在顶层、`inputs`、`parameters`、特征、窗口、`input_ref`、`model_ref` 各层均拒绝为 `untrusted_authority`。

---

## 2. 硬上限与资源推导

所有常数单源定义于 `src/services/wellclustercapabilityspec.h`（工程支持域，不是地学阈值）：

- 每窗 `N ≤ 65,536` 行、`d = 2–8` 特征、`requested K = 1–32`、迭代 `≤ 200`；MODEL `≤ 64 KiB`、QC `≤ 128 KiB`、ROWS `N×40 B`、LAS 文本 `≤ N×130+4096 B`、冻结快照 `≤ N×(8+9d)+8 KiB+64 KiB`。
- 两阶段全部 SDK 读取（payload + metadata + source index）累计 `≤ 64 MiB`，各特征共享同一 `ReadMetrics`；`maxLegacyBytes = 0`（未迁移曲线拒绝 `cluster_chunk_storage_required`）。
- 工作量口径 `n×k×d×passes`（KMeans `passes = it+2`，GMM `3it+3`，APPLY 单遍 `1`），上限 `kMaxWorkOps = 4e9`；乘积越界在 prepare 写快照前预拒 `work_budget_exceeded`（最大窗×最大 K×最大维×最大迭代的 GMM 组合被拒绝）。
- GMM 责任度缓冲 `emChunkBudgetBytes` 永不传 0：额度 `= min(n×k×8, 64 MiB)` 且 `≥ k×8`（至少一行），超出由内核走分块 EM，核的 `max(1, chunkRows)` 不会穿透预留。
- `ProcessBudgetLedger` 预留：prepare 覆盖 SDK 解码窗 + 行表 + 快照编码缓冲 + 认证模型；compute 覆盖快照解码、行表、compact 矩阵（含标准化副本）、内核逐行数组、模型副本、EM 缓冲、输出编码缓冲，合计上限 `kMaxComputeMemoryBytes = 160 MiB`；失败/取消经 `BudgetGuard` 析构对称释放。
- 认证模型分段读取：每页 `≤ 24 KiB`（Recovery 既有上限，不抬高），`≤ 4` 页；QC `≤ 8` 页。读页按最终 H7 envelope 真实 UTF-8 字节动态裁剪，窄配额下折叠重复重元数据，仍放不下 1 项即 `page_budget_too_small`。

---

## 3. 科学语义与支持/拒绝域

### 3.1 数值核与训练变换

- 直接复用既有 `cluster::kmeans` / `cluster::gmm` / `cluster::predict`（`src/algorithms/cluster/cluster.cpp`），不重写种子流、空簇重播、分块 EM 或似然回退。
- 训练变换直接复用 `paleo::crossplot::FaciesClassificationService::standardizeMatrix`（全样本 Welford 总体 mean/sd，常量列 sd=1），不复制另一套统计口径。该函数第二个归一化循环无取消检查，是一段真实有限工作段（O(n×d)），文档如实声明。
- FIT 在 compute 阶段按冻结快照得到 mean/sd 并写入 MODEL；APPLY 只用训练 mean/sd 做同一仿射变换（与 `standardizeMatrix` 第二循环同式），禁止重估新井均值、重排序特征或调用 fit。新井在训练常量列上出现变化仍按已存 sd=1 计算。
- 簇码是模型中心的原始 0-based 顺序，无地质含义；不同 seed 的独立 FIT 允许 label permutation，APPLY 始终保持原模型索引。
- KMeans confidence 为相对平方距离 margin（`k=1` 恒 1），GMM confidence 为最大 posterior；二者均非校准准确率/地质置信度，不套 UI 的 0.5 掩膜阈值。距离为训练标准化空间的 squared Euclidean。
- `cluster::Result` 没有 converged/stop_reason：QC 与读回包报告 `iterations`、`objective_history`、GMM 的 `bic` / `chunked_em` / `likelihood_decreased`，`convergence` 恒为 `unknown`；`ok` 或 `iterations < max` 不被解释为收敛。`requested K > 有效样本/不同值数` 时报告实际 `k_effective`，不补假中心。

### 3.2 行、缺测与轴

- MD 只作行坐标，**不进特征矩阵**，不自动追加深度/井名编码；特征单位原样使用（不换算、不猜同义名）。
- 缺失/NaN/Inf、源 NULL 位（quality bit0）或约定 null 哨兵使该行退出数值矩阵，但保留原行位置、有限真实 MD 与 `VALID=0`；未知 quality 位（`quality & ~7`）整请求拒绝 `cluster_quality_unknown`；阈值异常（bit1）/人工编辑（bit2）标记只记录计数，不删行、不加专家阈值、不插值、不跨缺口生成区间；全部行无效拒绝 `cluster_no_valid_rows`。
- 各特征 MD 换算到 m 后须逐点相同（容许 ≤4 ULP 的单位换算舍入），否则 `cluster_axis_mismatch`；起算面不一致 `cluster_depth_reference_mismatch`；仅 `Declared` 深度语义（`Unknown` → `cluster_semantics_required`，`Inferred` → `cluster_semantics_inferred`）。
- 曲线名是兼容验证（SDK 实际名须等于合同名 `cluster_curve_mismatch`），不是按名找源；声明单位/深度单位/起算面与窗口读回不一致 → `cluster_semantics_changed`。

---

## 4. 三阶段状态机、模型身份与认证读取

1. **prepare**：owner 线程核 current document/caller、Catalog 实体→模型井映射、每特征 source/version/curve/log-set、模型根目录与井支映射；捕获纯值 `SourceRecord` 交 worker。worker 以只读 SDK 按显式 `first_sample/sample_count` 读窗、校验前后模型头、构造 `n×d` compact 矩阵与原始行映射，写内容寻址不可变快照（`.paleo/capability-ops/well-cluster-snapshots/<sha256>/snapshot.bin`，含 `plan_digest` 绑定）；回程 owner 复核 epoch/Catalog 修订/父版本/源 FIT 记录 manifest 未变后登记 `execution="prepared"`。**APPLY 的 prepare 先在 owner 线程按 `model_ref` 解析 FIT 身份**（同 document/caller 的本能力 v1 记录、phase ∈ {compute-only, publish}、`plan.mode == fit`、manifest MODEL 端口 sha/byte_size 精确匹配、`outputsFromManifest` 包含关系与受管目标校验），worker 内经 `AuthenticatedArtifactReader` 分页认证读取（整文件 SHA-256 锚定）后把**实际字节复制进 APPLY 自己的冻结快照**，并严格解码核对特征合同（slot/曲线名/单位/processed）与自述训练 FIT 身份。
2. **compute-only**：只继承同 document/caller/capability/version 的合法 prepared 记录，从冻结快照运行（源井文件离线不影响）；实现版本、输入摘要、参数或模型字节不符即拒绝。
3. **publish**：经 `CapabilityHost::freezeSourcePublication` 继承 compute 的四端口，不重拟合、不重新 apply、不自动显示；`validateFrozen` 在 publish 阶段复核 Catalog 父版本；同作用域同一 compute 已被不同 `client_request_id` 发布即 `cluster_already_published`；同 `client_request_id` 重放（含只读模式）直接返回已提交收据。

模型来源是 operation evidence：未发布的 FIT 不冒充 Catalog version；FIT 已发布时，经 `artifactOwner` 找到持有同一 staging 路径的 publish 记录并核对其 MODEL 目录版本 sha 一致后，把该版本作为 APPLY 的血缘父版本（`parentVersionIds`）。指向 APPLY 记录（compute 或 publish）的 `model_ref` 一律 `cluster_model_mismatch`。

---

## 5. 四端口成果格式

| Port ID | 文件 | 合同 |
|---|---|---|
| `MODEL` | `model.json` | `paleo.well-cluster-model.v1`：method、实际 k/d、centers（k×d）、GMM variances、weights、normalization（kind/mean/sd/population_n/constant_columns）、有序 feature 合同（slot/curve_name/unit）、processed、training 来源（FIT operation、井、rows、sample_matrix_sha256、mask_sha256、k_requested、seed、max_iterations、冻结 tolerance/variance_floor）、diagnostics、confidence/distance/label 语义。全部有限数字可往返；不写自身 hash。APPLY 的 MODEL 与原 FIT MODEL 逐字节一致。 |
| `LABELS` | `labels.las` | `LasWriter` 固定 6 位小数：DEPT(m)、CLUSTER、CONFIDENCE、DIST2、VALID。无效行保留有限真实 MD 与 `VALID=0`，仅三预测列写 LAS NULL `-999.2500`；写后以 `LasParser` 读回逐行核对；MD 舍入折叠 `cluster_las_md_folded`、与 NULL token 冲突 `cluster_las_null_conflict` 拒绝；QC 记录最大量化误差，不称两格式逐字节等值。 |
| `ROWS` | `rows.bin` | 每行 40 B LE：u64 原始行号、f64 MD(m)、i32 cluster、f64 confidence、f64 squaredDistance、u32 validity；无效行 cluster=-1、两数值为 canonical quiet NaN、validity=0；逐字段编码无 native padding。 |
| `QC` | `qc.json` | `paleo.well-cluster-qc.v1`：fit/apply、井/井支/起算面/processed、逐特征窗口与计数、原始/有效/排除行数与策略、MD 轴、模型语义、训练来源、APPLY 的 `apply_source`、快照/计划/矩阵/掩码摘要、LAS 量化、其它三端口长度/hash；不写自身 hash。 |

结果统一为 `agent_result`（`stage=DERIVED`），各成员 `extra` 带 capability/port/mode/井/模型摘要与（apply）`source_fit_operation_id`；不宣称变成"预测岩相"、不修改井解释、不生成 S1–S4 标签。

### 5.1 认证只读

`paleo.well_cluster_read` 以纯只读 `lookupWellClusterRecord` 定位（不触发 reconcile 写入），经 `CapabilityRecovery::read` 分页读回并对照 manifest sha；`summary`（QC）折叠出模式/特征/行统计/模型语义/变换/`model_ref`，`model` 严格解码 MODEL 后按中心分页，`samples` 按原始行号读 ROWS 固定字节窗。cursor 绑定 document/caller 作用域、operation、view 与成果摘要；跨作用域 `cursor_scope_mismatch`、跨视图 `cursor_view_mismatch`、成果变化 `result_changed`。读取 APPLY 记录时 `model_ref` 仍指原 FIT；以 publish 记录读取时 `computed_by_operation_id` 指向 compute 记录。

---

## 6. 本地实际验证与独立审查记录

### 6.1 独立审查

未承担实现的审查代理对 `git diff origin/master..HEAD`（约 10.5k 行）按 11 项清单（真实入口可得性、特征/单位/轴/版本固定、效果门与声明准入、结果来自真实计算、预算与取消诚实、持久/临时状态、迟到/跨文档/重启、行格式与分页、注册增项、层契约、UB/悬垂/移后使用）独立审查：**Critical 0 / High 0 / Medium 1（测试缺口）/ Low 3 / Nit 7**。逐条处置（修复提交 `a39493f5`，针对性验证见 6.2）：

1. Low — `parseCurveInputRef` 的嵌套 `source_ref` 未做精确键集/越权键检查（`document::sourceRefFromJson` 忽略未知键；注入键不会进入冻结计划，仅口径不一致）→ 已修：精确四键 + `hasForbiddenAuthorityKey`，补 5 个拒绝用例（`tst_m1_cluster_contract`）。
2. Low — LABELS DEPT 与 LAS NULL token 的字符串比较不可达（6 位小数文本 ≠ 4 位 token；真实冲突此前由回读 `cluster_las_readback_mismatch` 兜住）→ 已修为数值比较（MD 舍入后恰等于 NULL 数值即 `cluster_las_null_conflict`），补测试 `lasDepthRoundingOntoNullValueIsRejectedBeforeWriting`（在任何端口写出前拒绝，`tst_m1_cluster_model`）。
3. Medium（测试缺口）— 井支准入路径（`verifyWellboreScope`、`resolveCurveSource` 井支分支）无测试 → 已补 `wellboreScopedAdmissionIsConfirmedConflictAndAmbiguous`（`tst_m1_cluster_inputs`）：两份真实 LAS 导入同一井、在模型上声明并确认绑定井支，经公开 `paleo.query_project(well_curves, wellbore_key)` 取带键引用；覆盖受理（计划 `wellbore_scope=wellbore`）、`cluster_wellbore_unconfirmed`（键与来源实际绑定不符、跨井支混装）、`cluster_wellbore_ambiguous`（多井支 + 已确认键的井级请求）、`cluster_wellbore_conflict`（两个来源绑定不同井支的井级请求）与显式键消歧。`wellbore_mapping_unconfirmed` / `wellbore_source_unconfirmed` 是 owner 线程对 Catalog 投影/版本当前性的防御分支，与公开查询同口径（查询会先以同码拒绝并不发 `input_ref`），未单独构造。
4. Low — 以 publish 记录读取而来源 compute 记录不可解析（隔离/丢失）时返回缺 `model_ref`/`valid_rows`/`features` 的降级页 → 已修为明确 `cluster_result_unavailable`。
5–10. Nit — 死字段 `WellClusterRequest::parameters`、`readU64Bits` 纯转发、`compactValidRows` 重复计算、`featureJson` 恒真的 `materialized` 参数、读请求 `view` 非字符串被吞成 summary、`wellClusterToolSchema(name)` 忽略 `name` → 均已处理（删死码/收紧校验/断言工具身份）；`plan_digest` 的组成（特征计数始终参与、与物化状态无关）在 `featureJson` 与调用点加注，防止回改成 `plan.materialized` 导致全部 compute-only 报 `cluster_snapshot_mismatch`；EM 缓冲"至少一行"防御分支加注说明其按推导不可达但保留合同。
11. 文档 — 本记录 §6 占位与工具表字节增量未填 → 已补（§6.2、§7）。

另按任务书 W12 把 Pi 验收补成"重启后继续原 operation"：turn 3 之后新建 CapabilityHost/Runner/Controller（新会话），用持久 `applyId` 在重启后的控制器上显式 publish。

审查确认正确的面（摘要）：两工具各嵌套层的越权键/未知键/版本/非有限与布尔充整数的拒绝；`resolveFitModelArtifact` 的 document/caller/capability/version/phase/模式/manifest sha+byte_size/包含关系链与"APPLY 不得签成 FIT"；APPLY 只用保存的 mean/sd 仿射 + `cluster::predict`、从不调用 `standardizeMatrix`/fit；就绪分阶段、效果位与精确名路由；模型不变量与严格解码；`mulChecked/addChecked`、EM 缓冲、`maxLegacyBytes=0`、共享 64 MiB 读账与三处 RAII 预留无泄漏；快照 `plan_digest` 编码/解码一致、compute-only 只读快照、publish 经 `freezeSourcePublication` 不重算；回调 generation/callId/QPointer 守卫与 owner 线程回程复核；40 B 行记录无 off-by-one、LAS 回读、QC 无自哈希、APPLY MODEL 与 FIT 逐字节一致；注册增项与 TS 上下文；层标与重头 include 口径。

### 6.2 实际运行命令与实测结果

工作树 `C:/Users/wangj.KEVIN/projects/paleo-m1-agent-cluster-model-atoms`，`build/`（Qt CMake 3.29.3 / VS 2022 Ninja / Release / MSVC 19.38 x64；`QGIS_PREFIX=vendor/osgeo4w`；configure 零错误，Office 编辑器就绪；锁定 Pi generation `b5f57e65…` 随构建校验）。构建经同主机重构建锁串行、`-j4`；测试 `ctest -j1`。

1. 构建（`cmake --build build --target <…> --parallel 4 -- -k 0`）：`paleo`、`paleo_selfcheck`、五个 `tst_m1_cluster_*` 与回归集全部成功退出码 0。
2. `build/paleo_selfcheck.exe`（offscreen，cwd=仓库根）：`SELFCHECK OK — 1002 ms total`；`build/paleo.exe --check-runtime`：`ok: true`，`errors: []`。
3. M1 五套件（`ctest --test-dir build -j1 --output-on-failure --no-tests=error -R "^tst_m1_cluster_(contract|model|inputs|operations|pi)$"`）：**5/5 通过，36 用例 0 失败 0 跳过**
   - `tst_m1_cluster_contract` 10 passed（工具表精确两名/效果位、能力·算法·命令登记、uint64 种子、逐层越权键与形状拒绝、读请求/游标、计划往返与摘要、意图规范化、资源估算边界）
   - `tst_m1_cluster_model` 11 passed（k=1 中心=经验均值/保存变换、两簇按中心可分与 label permutation、APPLY 复用训练 mean/sd 的独立 oracle 与"若重标准化则不同"对照、GMM 后验 oracle 与 full/chunked 一致、常量列/退化/无有效行/预算/取消、模型字节合同 25 种篡改拒绝、特征合同、四端口与 40 B 行记录往返、LAS 回读、分页拼接、DEPT 舍入到 NULL 数值拒绝）
   - `tst_m1_cluster_inputs` 7 passed（真实 LAS 冻结行/掩码/内容寻址快照、井支准入确认/不符/歧义/冲突、ft→m 轴换算与逐点相同门、质量/名称/单位/修订/无有效行拒绝、预算门、APPLY prepare 对 FIT MODEL 的认证解析与篡改/错 sha/错记录/冒充/跨作用域/无 Read 拒绝、已发布 FIT 血缘）
   - `tst_m1_cluster_operations` 5 passed（FIT→重启→读→新井 APPLY→读→publish 全链、同键重放/异输入冲突、重复发布、只读重放、游标/篡改/作用域隔离、快照损坏、publish 记录读取、已发布 FIT 版本血缘、GMM 诚实标志）
   - `tst_m1_cluster_pi` 3 passed（真实 Pi 进程 + 受控模型端点：turn1 wells→well_curves→FIT prepare→compute；turn2 model+samples 分页读；turn3 另一井 APPLY prepare→compute；重启后新 Host/Runner/Controller：turn4 显式 publish→4 个 agent_result；turn5 越权键/apply 带拟合参数/数字种子全部拒绝且零新版本；每个模型请求恰好声明两名 M1 工具，线路上无 `.paleo/capability-ops`/`data.sqlite`/`host_tool_bindings`）
4. 回归集（`ctest -j1 -R "^(tst_cluster|tst_gmm_chunked|tst_faciesclassify|tst_crossplot_samples|tst_aichat|tst_aichatprojectquery|tst_aichatcapability|tst_aichatcontroller|tst_aichattoolloop|tst_agent_tool_contracts|tst_agent_tool_readiness|tst_commandshell|tst_commandregistry|tst_commanddispatcher|tst_h1_contextprojection|tst_h1_requestassembly|tst_h4_operation_list_tool|tst_h4_operation_discovery|tst_geostat_atom_contract|tst_i5_capabilitydescription|tst_i5_capabilityinspection|tst_i5_capabilityinspection_wire|tst_i3_map_display_atoms|tst_i4_navigation_atoms|tst_aitoolresultview|tst_l1_synthetic_runner|tst_l1_synthetic_operations|tst_k1_trace_inversion_contract|tst_k2_well_display_contract|tst_l2_seismic_display_contract|tst_j1_petrophys_contract)$"`）：**27/31 通过**；4 红项均为 master 既有（本轮 `tst_aichatcapability` 通过）：`tst_h1_contextprojection::toolDeclarationByteGuard`（153,603 B > 128 KiB，master 自 #1149 起已红）、`tst_aitoolresultview::dockIntegrationAttachesStructuredView`、`tst_i3_map_display_atoms::registryAndDispatchIsolation` 与 `tst_i4_navigation_atoms::dispatchRoutesExactNamesOnly`（I3/I4 互断言过期）；`tst_cluster`、`tst_gmm_chunked`、`tst_faciesclassify`、`tst_crossplot_samples`、`tst_aichat`、`tst_aichatprojectquery`、`tst_commandshell`、`tst_commandregistry`、`tst_commanddispatcher`、邻族 contract/runner 等全部通过。`tst_aichatcapability::projectChangeCannotRunOldQueuedCallsInNewProject` 另为 master 既有竞态（见 §7），同一批运行中约 5–15% 概率出现，在不含本 PR 代码的同基线构建上同样复现。
5. 全量源码闸门（`ctest --test-dir build -j1 -E "^tst_" -LE "core|perf" --output-on-failure --no-tests=error`）：**68/68 通过**（`layering`/`layering_strict`/`layering_symbol_audit`/`layering_transitive`/`layering_qgs_audit`/`layering_link_audit`、`test_manifest`、`qgis_spread*`、`ui_invariants*`、`ui_size*`、`file_budget*`、`i18n*`、`ui_tokens*`、`check_ts_stale*`、`extra_manifest_selftest`、`cpp_mainline*`、`docs_drift*`、`pi_agent*` 等）。
6. `python tools/check_layering.py --transitive --qgis-include vendor/osgeo4w/apps/qgis/include`（AGENTS.md 要求显式受控 QGIS 头目录）：`func_qtwidgets_edges 0`、`heavy_edges 47 == baseline 47`、`heavy_tus 40 == baseline 40`，退出码 0。
7. clang-tidy 增量门禁（`python tools/check_tidy.py --base origin/master --build-dir build --clang-tidy C:/Qt/Tools/QtCreator/bin/clang/bin/clang-tidy.exe`，18.1.7）：**17 个 TU 全部 OK，0 告警**。
8. `git diff --check`：退出码 0。


---

## 7. 已知限制与后续事项

- 不执行多井合并训练、自动选 K、特征加权/PCA/可学习缩放、SOM/监督分类、地震体聚类、自动岩相命名或解释写入；不接收用户模型数组、任意 JSON/路径、外部 ONNX 或其它模型格式。
- 首版不插值、不重采样、不换算特征单位；各特征须显式同窗同轴。
- `standardizeMatrix` 第二循环与内核同步段不可硬抢占；取消在真实检查点生效。
- 全工具表声明预算：master 自 #1149 起 `tst_h1_contextprojection::toolDeclarationByteGuard` 已红（146,912 B > 128 KiB）；本 PR 新增两工具后再增 6,691 B（153,603 B），属 M3 范围，本 PR 不抬限额、不删断言。
- 基线既有红项（均已在本地复核，非本 PR 引入）：`tst_aitoolresultview::dockIntegrationAttachesStructuredView`、`tst_i3_map_display_atoms::registryAndDispatchIsolation`、`tst_i4_navigation_atoms::dispatchRoutesExactNamesOnly`；以及 `tst_aichatcapability::projectChangeCannotRunOldQueuedCallsInNewProject` 的竞态——`PaleoTaskService::beginNewSession()` 逐个中断任务时，若测试的阻塞任务尚未被调度，`cancelQueued` 先认领它（闸门从未合上），池线程随即在主线程中断下一条排队任务之前进入 `capability::execute()`（`OperationLog::accept` 落盘前无取消检查）并创建旧工程的 `operations.json`。临时跟踪确认该机制；在不含本 PR 代码的同基线构建（`2bc76905`，L1 worktree）上以同一断言复现（2/200 次，另 5 次无非零输出退出），与本 PR 的工具族无关；未在本 PR 内修改任务服务或该测试。
- 本机未全量重新编译运行所有无关 `tst_*`（仅运行受影响的回归套件、五项 M1 套件、selfcheck、`--check-runtime` 与全部 68 项源码闸门）；托管 CI 未查询、未等待（AGENTS.md：以本地验证为准）。
