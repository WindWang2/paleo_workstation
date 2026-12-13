# 算法原子契约（Algorithm Atom Contract）

2026-11-06 配套目标设计：[原子能力、算法组合与 Agent](../architecture/ATOMIC_CAPABILITIES_AND_AGENT.md)。
扩展现有 Spec/Adapter/JobRunner，与统一文档模型的版本引用、状态、预算、多输出和持久
提交配套。下文保留已交付实现记录；路径输入可留内部兼容 adapter，新增公开入口使用
文档引用。新能力未实施，不由下文 P0–P4 完成状态推定为已支持 Agent 或多输出原子发布。

> 状态：P0 12/12 Spec + P1 发布收口 + **P2 Adapter 扩展（Processing 多路径 + Native OK）** + P4 Spec 起步 + P3 ANISO + **#986 单一 Processing 元数据源（12/12 spec-driven）**
> 日期：2026-12-12（Asia/Shanghai）
> 切片：`algo-atom-p0-spec-constraint-idw`  
> 相关：`docs/DATA_FABRIC_ADOPTION.md`（typed RunPort **defer**）→ 本契约是该递延项的 Paleo 裁剪落地，**不**引入对方整套 data-fabric。

## 1. 目标

把每个登记算法钉成机器可读的 **AlgorithmSpec**：显式 inputs / outputs / params / engine，与数据管理协调一致——

- **算法核**只认路径/缓冲 + `AlgorithmRunContext`，**零** `DataCatalog` / UI。
- **workflow** 只做：选 Spec → 解析 EntityView/Facade 到 bindings → 执行 → `publishArtifacts` → 图层声明。
- **产出唯一推荐登记口**：`DerivedAssetRegistrar`（DERIVED 版本 + `parentVersionIds` + sha256）。

P0 当时**不改运行时**：本文件与 `src/services/algorithmspec.*` / `tests/tst_algorithm_spec.cpp` 只钉契约；`QgisProcessingService`、workflow、`processAlgorithm` 本体不动。#986 起该历史边界结束：12 个 Processing 算法的 `initAlgorithm` 全部由同一份 `AlgorithmSpec` 投影生成，数值 `processAlgorithm` 与 workflow 仍不动。

## 2. 类型（概念 = 代码）

落点（#986 后）：契约类型在 `src/domain/algorithmspeccontract.h` 与 `src/domain/algorithmparamcontract.h`；`src/services/algorithmspec.h` 只 re-export 契约并声明 `AlgorithmSpecRegistry`。12 个 Processing spec 与 provider 注册/实现工厂同住在 `src/algorithms/processingspecs.cpp` 单一绑定表；native/python/onnx spec 仍由 services 各工厂追加。契约依赖方向保持 `algorithms/services → domain`；实现消费仍是 `services → algorithms`，不再 algorithms→services。

| 类型 | 职责 |
|------|------|
| `AlgoPort` | 端口：`id`（Processing 参数名）、`kind`（raster/vector/table/scalar/file/string）、`role`（可选，对齐 RoleRegistry）、`required`、`hidden`、`constraints` |
| `AlgorithmSpec` | `id`、`displayName`、`engine`（processing \| native_cpp \| onnx）、`inputs`、`outputs`、`params`（`QVector<AlgorithmParamField>`）、`complete` |
| `AlgorithmRunContext` | `projectDir`、`localGridWkt`、`cancelled`、`progress`（P1+ 执行面使用；P0 只声明形状） |
| `AlgorithmOutputArtifact` | `portId`、`absolutePath`、`suggestedAssetType`、`suggestedDisplayName`、`extra` |
| `AlgorithmRunResult` | `ok`、`error`、`artifacts`、`diagnostics`（P1 `publishArtifacts` 入参） |

`AlgorithmSpecRegistry::spec(id)` / `knownIds()`：静态表；P0 至少完整登记 `paleo:paleo_constraint_idw`。

### 2.1 与 AlgorithmParamSchema 的关系

- `AlgorithmParamSchema`：PredictPage 动态表单用的 **标量**词表（刻意排除图层型 INPUT/OUTPUT）。
- `AlgorithmSpec.params`：同一套 `AlgorithmParamField`，但以 **完整契约**为目标——可含 schema 尚未登记的标量（例如 `ANISO_RATIO`）。
- P3 目标：schema 从 Spec 生成或与 Spec 合并为单一事实源。当前测试断言：**schema 字段 ⊆ Spec.params**；12 个 Processing 算法都直接反射 spec 生成的运行时定义，四个第二批复杂算法另保留冻结参数名/顺序兼容 oracle。

### 2.2 `LOCAL_GRID_WKT`（隐藏约定）

`initAlgorithm` **不**登记该参数；workflow 注入 `DataCatalog::localGridCrsWkt()`，算法经 `PaleoRasterOut::canonicalWktFromParameters` 读取（见 `rasterout.h`）。Spec 把它列为 **hidden** 输入端口，**不**进入「params ⊆ initAlgorithm」集合。

## 3. 原则（与数据管理协调）

1. **无工程不落盘**：catalog 未 open / `refusesWrites()` → 不登记。
2. **产出 = DERIVED**：`artifacts/derived/...`，经 `DerivedAssetRegistrar::stage` → compute 写盘 → `commit` / `commitExternal`。
3. **CRS 由编排注入**：`LOCAL_GRID_WKT`；核不查 catalog。
4. **图层对象不跨线程**：prepare 冻 URI；compute 自建层（PredictionJob / Constraint 同纪律）。
5. **bindings 优先 `CatalogVersion.id`**：禁止私自约定「某子目录文件名即输入」。
6. **失败/取消无幽灵资产**：延迟 `addAsset` 纪律保持（现有 registrar 行为）。

P1 已提供（`src/workflow/algorithmpublish.h`）：

```cpp
AlgorithmRunResult runResultFromProcessingOutput(const QVariantMap &results,
                                                 const QString &portId = "OUTPUT");

bool publishArtifacts(DerivedAssetRegistrar &reg,
                      const DerivedStaging &staging,
                      const AlgorithmRunResult &result,
                      const QStringList &parentVersionIds,
                      const QString &sourceUri,
                      const QVariantMap &extra,
                      QString *error = nullptr,
                      const DerivedFileFingerprint *fingerprint = nullptr);
```

相对概念草案多了 `staging` / `sourceUri` / `extra` / `fingerprint`——与现网
`DerivedAssetRegistrar::commitExternal` 对齐（prepare 已 stage，publish 只登记）。
行为等价于对主 `OUTPUT` 工件调用 `commitExternal`。constraint_idw 两条路径
（`generateFactor` 默认 IDW、`runConstraintIDW`）已改走此单函数。

**多 OUTPUT 限制（刻意）**：`publishArtifacts` 只登记单一主工件（优先 `OUTPUT`
port，否则 `artifacts` 首项）。Spec 上的次级端口（如 kriging `VARIANCE`、SGS
`MEMBER_*`）与 `AlgorithmOutputArtifact::suggestedAssetType` /
`suggestedDisplayName` **尚未**经此函数消费——次级产物仍由既有旁路
（`support_path`、`RealizationWorkflow::publishSet` 等）发布。多端口原子发布是
后续 backlog，不是本 PR 范围。

## 4. 执行样板：PredictionJob 三段式

`src/workflow/workflows.h` 中 `PredictionJob`（#277）是事实标准原子作业：

```
prepare  (catalog/GUI 线程)  → stage + 冻 INPUT URI + parentVersionIds + params
compute  (worker)            → 只写 staging.absolutePath；不碰 catalog / GUI 图层*
publish  (owner 线程)        → commitExternal → addVersion → 图层声明 → 信号
```

约束单因素（`constraintfactorjobs_factor.cpp`）与此同构，只是尚未抽成共享 `AtomicJob<Spec>`（P2）。

## 5. 序列：`paleo:paleo_constraint_idw`（现网路径）

对照 `ConstraintWorkflow` / `constraintfactorjobs_factor.cpp`（如 `runConstraintIDW` / factor 生成路径）：

```mermaid
sequenceDiagram
  participant UI as ConstraintPage / Factor UI
  participant WF as ConstraintWorkflow
  participant Cat as DataCatalog
  participant Reg as DerivedAssetRegistrar
  participant Proc as QgisProcessingService
  participant Alg as paleo_constraint_idw
  participant Man as LayerManifest

  UI->>WF: run factor / constraint IDW
  WF->>Cat: localGridCrsWkt()（只读）
  WF->>Reg: stage(single_factor_raster, …)
  Reg-->>WF: DerivedStaging(absolutePath)
  WF->>WF: 组装 runParams<br/>INPUT / FIELD / CELL_SIZE / CONSTRAINTS?<br/>LOCAL_GRID_WKT / OUTPUT=staging
  WF->>Proc: run("paleo:paleo_constraint_idw", params)
  Proc->>Alg: processAlgorithm
  Alg-->>Proc: OUTPUT 路径 + receipts
  Proc-->>WF: QVariantMap
  WF->>Reg: commit / commitExternal(+ parentVersionIds, fingerprint)
  Reg->>Cat: DERIVED CatalogVersion
  WF->>Man: declareFactorResult / 图层声明
```

P0 Spec 端口与现网参数名对齐：

| 端口 / 参数 | 种类 | 必填 | 备注 |
|-------------|------|------|------|
| `INPUT` | vector (point) | 是 | 输入点层 |
| `CONSTRAINTS` | vector (line) | 否 | 约束线 |
| `FIELD` | scalar string | 是 | Z 字段（schema 有） |
| `FACIES_CODE` | scalar int | 否 | 元数据（schema 有） |
| `CELL_SIZE` | scalar double | 是 | 网格单元（schema 有） |
| `ANISO_RATIO` | scalar double | 否 | 各向异性比；initAlgorithm + Spec + **AlgorithmParamSchema（P3 已补）** |
| `OUTPUT` | raster | 是 | 插值栅格目的地 |
| `LOCAL_GRID_WKT` | string / hidden | 否 | 编排注入；不在 initAlgorithm |
| `CONSTRAINT_RECEIPTS` | string out | — | 诊断 JSON |
| `SAMPLE_RECEIPTS` | string out | — | 诊断 JSON |

## 6. 阶段与验收

| 阶段 | 内容 | 本切片 |
|------|------|--------|
| **P0** | Spec 静态表 + 文档 + `tst_algorithm_spec` | ✅ **12/12 Processing complete** |
| **P1** | `publishArtifacts`；单因素 + 编图 fusion/polygonize/prediction/workbench.record | ✅ |
| **P2** | Processing / NativeCpp adapter；AtomicJob | ✅ Processing/NativeCpp 接线；AtomicJob 薄助手 `runProcessingAndPublish`（fusion 试点） |
| **P3** | Schema ← Spec；UI 只读 Spec | ✅ uiReady allowlist（5）内 `fieldsFor`←Spec.params；其余 Spec 仍登记但不进 PredictPage |
| **P4** | horizon/inversion/wellsiting Spec；任务中心 port 摘要 | ✅ native Spec + 运行时；TaskPanel tooltip 经 `portSummaryText` + `navigationContext.algorithm_id` |

P0 验收：

- `AlgorithmSpecRegistry` 对 `paleo:paleo_constraint_idw` 返回 `complete == true`。
- `tst_algorithm_spec` 直接实例化 12 个运行时算法并比对 spec 生成的参数顺序/关键构造事实；第二批 4 个算法的历史参数名/顺序继续由冻结兼容 oracle 钉住。
- `AlgorithmParamSchema::fieldsFor(id)` 的 key ⊆ Spec.params。
- 层闸门通过；**不**改 `processAlgorithm` / workflow 运行时。

P1 验收：

- `paleo::publishArtifacts` 存在且层闸门允许（功能层，链 DerivedAssetRegistrar）。
- 单因素链 + 编图链（fusion / polygonize / PredictionWorkflow / MappingWorkbench::record）
  算法类产出改经 `publishArtifacts`（见 §6.1 白名单）。
- **不**改 `processAlgorithm` 本体；catalog 指纹/只读纪律与直调 `commitExternal` 一致。
- `tst_algorithm_spec`（12/12）+ `tst_derivedassets`（含 publish 用例）绿。
- P3 小步：`ANISO_RATIO` 已写入 `AlgorithmParamSchema`（与 Spec / initAlgorithm 对齐）。

## 6.1 发布白名单 / 未迁路径（诚实）

**非 catalog**（永久不经 `publishArtifacts`）：

| 位置 | 原因 |
|------|------|
| `QFile::commit` / SQLite 事务 | 非 catalog DERIVED 登记 |

**仍直调 `commitExternal` / `commit` 的算法相邻 DERIVED**（backlog，非「已空」）：

| 位置 | 说明 |
|------|------|
| `surfacegridding.cpp` | 网格 / isopach 旁路落盘 |
| `realizationworkflow.cpp` | SGS member 集发布（geostat 仍依赖） |
| `aiassistworkflow.cpp` | AI 辅助产物 |
| `evolutionworkflow.cpp` | 矢量 + metrics |
| `inversionworkflow.cpp` | **体**发布（逐道核已走 NativeCppAdapter；volume `commitExternal` 未迁） |

已迁出（经 `publishArtifacts`）：
- `faciesmappingworkflow` draft/report
- `mappingworkflow` thickness wells/fallback/main
- `mappingworkbench` facies-schema（元数据 JSON）
- `mappingworkbench_predict` horizon.dat 输入快照
- 单因素 / fusion / polygonize / PredictionWorkflow / MappingWorkbench::record

## 6.2 P2 适配器

- `ProcessingAlgorithmAdapter`：`run` / `runById` → `AlgorithmRunResult`；`processingResultsFromRunResult` 回桥旧 publish 回调。
- **Processing 已接线**：`runFactorAlgorithm`（constraint_idw 等）、`PredictionWorkflow`、`facies_polygonize`、`cartographic_work`、`local_direction`/`surfer`、geostat 降级 IDW、fusion。
- `NativeCppAdapter` 类型化：geostat×3、facies synthesize、inversion×2、wellsiting diagnose、
  hztrack track + propagate（委托 `services/nativerunners`）。
- 运行时接线：上表全部 ✅；thickness / facies draft publishArtifacts。
- AtomicJob：`runProcessingAndPublish` / `ById` 薄助手（fusion 已用）；不重写 JobRunner/约束三段式 job。
- P3：`AlgorithmParamSchema` ← Spec.params，**仅 uiReady allowlist**（smoothing / constraint_idw / fusion / isopach / polygonize）；PredictPage 仍读 `knows`/`fieldsFor`。
- #986：12 个 Processing 算法的 `initAlgorithm` 全部由 `PaleoSpecDrivenAlgorithm` 从同一份 `AlgorithmSpec.processingOrder` / 端口 / 标量构造事实投影生成；算法类不再散写构造注册代码。
- 验收：`tst_algorithm_adapters`、`tst_algorithm_spec`（含 schema←Spec）。

## 6.3 P4 Spec 起步（native_cpp）

| Spec id | 入口 | 运行时 |
|---------|------|--------|
| `geostat:ordinary_kriging` | `NativeCppAdapter::runOrdinaryKriging` | ✅ geostat 任务 |
| `geostat:ordinary_cokriging` | `NativeCppAdapter::runOrdinaryCoKriging` | ✅ geostat 任务 |
| `geostat:sgs` | `NativeCppAdapter::runSgs` | ✅ geostat 任务 |
| `hztrack:track_section` | `native_runners` / `NativeCppAdapter::runTrackSection` | ✅ seismictaskservice_interp |
| `hztrack:propagate_volume` | `native_runners` / `NativeCppAdapter::runPropagateVolume` | ✅ seismictaskservice_interp |
| `inversion:bandlimited` | `NativeCppAdapter::runBandlimited` | ✅ inversionworkflow 逐道 |
| `inversion:sparse_spike` | `NativeCppAdapter::runSparseSpike` | ✅ inversionworkflow 逐道 |
| `faciesmapping:synthesize` | `NativeCppAdapter::runSynthesizeFacies` | ✅ faciesmappingworkflow |
| `wellsiting:diagnose_coverage` | `NativeCppAdapter::runDiagnoseCoverage` | ✅ WellSitingWorkflow::runDiagnosis |

## 6.4 原子化完成度（诚实状态）

| 类别 | 内容 |
|------|------|
| **生产接线** | 12 Processing Spec + Adapter（12/12 initAlgorithm 已由 spec 投影）；Native 全表（含 hztrack 3D propagate）；publishArtifacts 覆盖单因素/编图/fusion/prediction/thickness/facies draft；AtomicJob 薄助手（fusion） |
| **Spec 派生 UI** | AlgorithmParamSchema ← Spec.params，**仅 5 个 uiReady**（见 §6.2）；structural/local_direction/surfer/cartographic/welldist 等 Spec 已登记但 **不**进 PredictPage，直至 UI 授权与分型审查完成 |
| **仍直调 commitExternal/commit** | surfacegridding、realization（SGS members）、aiassist、evolution、inversion volume（§6.1） |
| **刻意延期** | AtomicJob 全面替换约束三段式 job/PredictionJob；`publishArtifacts` 多 OUTPUT；Native Spec 与 typed Inputs 全对齐 |
| **结论** | **P0–P4 主线已落地，backlog 未空**：剩 DERIVED 旁路迁移、UI allowlist 扩容（先分型）、多端口 publish、Job 结构保持三段式 |

### AtomicJob vs 约束三段式 job/PredictionJob（诚实跳过）

- `runProcessingAndPublish` 适合 **同步** Adapter.run→publish（fusion 已用）。
- **PredictionJob**：publish 前有图层 declare 与失败回滚顺序；compute 与 publish 分属 worker/owner 线程——不可整段换成 AtomicJob 而不改 JobRunner 契约。
- **约束三段式 job**：payload（geostat/local_direction/contours…）仍是三段式；workflow 内已收口路径经
  `runFactorWork` 进 JobRunner（单因素数值算法经 Adapter/publishArtifacts；等值线仍走现有 contour 服务/发布链），
  约束页 contour 的既有手工任务链尚未收口。#976 批2 删除仅测试消费的 `startConstraintJob` variant 适配栈，
  不再维护该死面。
- **结论**：保留三段式 Job；AtomicJob 薄助手作为同步胶合即可，不做巨型重写。

## 6.5 #986 单一 Processing 元数据源（12/12）

#986 的目标是把「spec 表 / provider 注册清单 / 手写 initAlgorithm / 1:1 capability 行」
四处平行事实收成一个绑定表，而不是重写算法核。第一批迁移 8 个良类型算法；第二批
逐个检查后确认，剩余 4 个复杂算法的手写注册也都是静态 `addParameter` 序列——
`METHOD=kriging`、`FACTOR_MODE=ratio` 等只改变运行时解释，不造成条件端口或动态注册。
因此 12 个 Processing 算法现在全部由同一份 spec 投影：

- 单一表：`src/algorithms/processingspecs.cpp`（`AlgorithmSpec + create factory`）。
  `PaleoProvider::loadAlgorithms()` 只遍历该表；`AlgorithmSpecRegistry` 的
  processing 条目也从同一表投影。表序保持 provider 注册顺序；registry 投影另保留
  既有 processing 目录顺序（仅排序 overlay，不复制契约字段），两个历史可见顺序都不变。
- 第一批：`paleo_welldist`、`paleo_distance_transform`、`paleo_constraint_idw`、
  `paleo_facies_fusion`、`paleo_geological_smoothing`、`paleo_isopach`、
  `paleo_min_curvature`、`paleo_facies_polygonize`。
- 第二批：`paleo_cartographic_work`、`paleo_surfer_idw`、
  `paleo_local_direction_idw`、`paleo_structural_idw`。四者类继承
  `PaleoSpecDrivenAlgorithm`，手写 `initAlgorithm` 已删除；数值
  `processAlgorithm`、workflow 与 PredictPage allowlist 不变。
- 投影词表只按真实构造事实扩展：首批补 label、optional/multiline、field 父参数
  与数据类型、显式默认覆盖、显式 numeric min/max；第二批补
  `QgsProcessingParameterExtent` 与 `QgsProcessingParameterEnum`。没有发现需要
  `QgsProcessingParameterExpression` 的静态注册。
- `EXTENT` 仍建模为非 hidden 的 scalar input port，`processingType="extent"`；
  它不伪造成普通标量 param，也不进入 `AlgorithmParamSchema`。
- enum 的通用 `options` 记录 Processing token（本批 label/value 相同，投影取
  `value`，因为 QGIS enum token 同时是 `parameterAsEnumString()` 返回值）；
  `processingDefaultValue` 记录 QGIS enum 构造函数需要的整数 index。运行时调用方
  仍传 `"direct"` / `"ratio_0_1"` 等 token，`parameterAsEnumString()` 语义不变。
  legacy `usesStaticStrings=false` 也原样保留：QGIS 4.2 的校验层按 index 解释，
  缺省读取会回落为 index 字符串（`"0"`），而 workflow 传入的显式 token 仍被
  `parameterAsEnumString()` 原样返回；这些既有怪异性只钉住、不在本批修正。
- `COVERAGE` / `METHOD` / `VARIAGRAM_MODEL` 在历史构造中是自由 string，不是
  QGIS enum；spec 仍投影成 string，同时用通用 options 为 schema/agent 钉住合法词表。
  `processAlgorithm` 既有入口校验不在本批重写。
- 1:1 capability 行也挂在 `AlgorithmSpec.capability`：`depth.convert_batch`、
  `seismic.attributes.compute`、`constraint.idw`、`facies.draft.publish`、
  `singlefactor.contours` 由 `CapabilityRegistry` 派生；编排/外部适配器行仍手写。
  `CapabilityRegistry` 只保留前五条 id 的历史目录排序 overlay（排序外不复制
  契约字段），确保 agent/UI 可见顺序不变；新增 1:1 绑定无需再复制 capability 行。
- 兼容纪律：Processing 构造默认值/optional/min/max 按旧 `initAlgorithm` 逐参数
  登记；schema/UI 的通用 `defaultValue/hasMin/hasMax` 可与 Processing 构造事实
  分开（例如 `FIELD` schema 推荐 `z`、legacy Processing 默认仍为空；`TENSION` /
  `MAX_SWEEPS` 的 schema/agent 旧默认值保持 0，Processing 投影仍用 0.25 / 500）。
  第二批四个算法的冻结参数名/顺序 oracle 只作为测试兼容契约保留，不再是生产注册
  元数据的第二来源。

`processingOrder` 保持 Processing 对话框可见顺序；诊断 string 输出不计入该顺序。
`processingspecs.h` 的 spec 读取面保持 QGIS-free；实现工厂绑定声明复用既有
QGIS 面向头 `paleoalgorithms.h`。`specdrivenalgorithm.cpp` 是唯一的 QgsProcessing
投影实现，已作为手写 `initAlgorithm` 的归并面登记进 `qgs_audit_whitelist`；后续迁移
应继续收敛到该投影，而不是让每个算法重新散写构造代码。

## 7. 回链

- 调研：`/workspace/algo-atom-survey.md`（§6.6 首切片）
- DATA_FABRIC RunPort defer：`docs/DATA_FABRIC_ADOPTION.md` 表行「working-copy / trash / typed RunPort」
- 派生产出契约：`src/workflow/derivedassets.h`
- 统一发布面：`src/workflow/algorithmpublish.h`
- 单因素原生集成：`docs/designs/single-factor-native-integration-plan.md`
