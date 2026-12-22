# #978 收口台账：MappingWorkbench 散落状态抽取为 5 个窄依赖组件（2026-12-22）

- 分支：`codex/issue-978-state-components`
- 基线 commit：`15feff407c011be979ccb0b3c270512b018d125a`
- 关闭 issue：#978（`[审查][P2] 拆分 MappingWorkbench 多职责状态与跨层依赖`，原 A11 / E-08）

## 1. 验收标准逐条对应

| 验收项 | 本次落实与证据 |
|--------|----------------|
| 组件可通过窄依赖独立测试 | 新增 5 个纯状态组件头/实现（全部 `// 层：功能`、`PALEO_DOMAIN_MAPPING_WF_EXPORT`、非 QObject 普通导出类、0 `QString*`、不含 `mappingworkbench.h` / `<qgs` / `QtWidgets`），各配 1 个独立窄测试类（直接栈上实例化组件测试，不实例化 `MappingWorkbench`；窄边界槽位机械读取组件头断言无 `mappingworkbench.h`/`<qgs`/`QtWidgets`/`QString *`） |
| 一项业务改动不再要求触及所有工作台状态 | 门面私有散落的 30 个独立字段名（视图缩放/属性撤销栈、分析单元与同步/一致性队列标志、证据草稿/编辑依据/归因图层缓存、解释队列与缓存、预测会话与就绪态）全部归入 5 个内聚状态组件，每个组件拥有自己的 `generation()`（适用处另有修订计数）；切换工程或层位只推进相关组件代次。已退役层位过滤集归入既有 `MappingReadCache` |
| 行为回归和分层预算无放宽 | 71 项静态源码门禁（含 `layering` `--strict` / `--link-audit` / `--transitive --strict`、`file_budget --strict`、`error_api --strict`、`giant_lib`、`module_sources`、`test_modules`、`test_manifest`、`qskip --strict` 等）rc=0；全部脚本 ctest 项 rc=0；所有基线与 redset 文件 `git diff` 为空 |
| 不删测试、不放松断言、不扩大基线、不破坏性 schema | 零删除测试（`test-modules.json` 749→754 纯增量）；零 `QSKIP` 新增（`qskip-reason-baseline.txt` 零 diff）；既有测试断言零修改（`tst_mappingreadcache.cpp` 仅纯追加 2 个新槽位）；无 schema 变更 |

## 2. 门面收敛量化

- `src/workflow/mappingworkbench.h` 行数：**616 → 567**（-49 行）。
- 头文件私有段出现的 distinct `m_*` 标识符集合大小：**44 → 19**（减少 25 个）。
- 剩余 19 个私有成员全部为上下文/服务指针或组件持有者，**不再有任何散落业务容器/标量/会话裸字段**：
  - 工程与外部上下文（7 个）：`m_layers`、`m_processing`、`m_project`、`m_constraints`、`m_catalog`、`m_taskSvc`、`m_dir`；
  - 既有读缓存（1 个）：`m_readCache`（承接 `retiredHorizons`）；
  - 既有已抽取服务 `unique_ptr`（6 个，**复用既有组件不重复造轮子**）：`m_composeService`、`m_constraintImportJob`、`m_editingVersionService`、`m_evidenceIndexSync`、`m_impactAnalyzer`、`m_polygonizeService`；
  - 本次新增状态组件 `unique_ptr` 持有者（5 个）：`m_vs`、`m_as`、`m_es`、`m_xs`、`m_ps`（默认成员初始化器在构造期生成，不增加 `.cpp` 行数）。
- 关于原报告 E-08 点名的 5 类组件：`EditingVersionService`、`ImpactAnalyzer`、`ComposeService`、`ConstraintImportJob` 在现行代码中**已经抽取为独立服务成员**（见上 6 个既有 `unique_ptr`），按「复用既有代码、不另起平行实现」原则直接复用；`PredictionSession` 结构体（`MappingPredictionSession`）**逐字节保留其字段与方法定义**迁移至 `mappingpredictionstate.h`（全局名与内存布局不变，`mappingworkbench.h` 经 include 继续提供，`MappingPredictionState` 持有并管理其代次、取消令牌与就绪状态），既有 `tst_mappingpredictionmetadata` 等引用方零改动。

## 3. 30 个散落字段归属对照表

| 原门面字段 | 归属组件（门面持有者） | 原使用处等价表达式 |
|------------|------------------------|--------------------|
| `m_analysisUnit` | MappingAnalysisUnitState (`m_as`) | `m_as->unit()` |
| `m_attributionLayers` | MappingEvidenceState (`m_es`) | `m_es->layers()` |
| `m_attributionLru` | MappingEvidenceState (`m_es`) | `m_es->lru()` |
| `m_catalogSyncQueued` | MappingAnalysisUnitState (`m_as`) | `m_as->syncFlag()` |
| `m_clusterPreview` | MappingPredictionState (`m_ps`) | `m_ps->cluster()` |
| `m_consistencyQueued` | MappingAnalysisUnitState (`m_as`) | `m_as->consFlag()` |
| `m_displayScale` | MappingViewState (`m_vs`) | `m_vs->scale()` |
| `m_draftEvidence` | MappingEvidenceState (`m_es`) | `m_es->draft()` |
| `m_editEvidence` | MappingEvidenceState (`m_es`) | `m_es->edit()` |
| `m_evidenceSpatialAdapters` | MappingEvidenceState (`m_es`) | `m_es->adapters()` |
| `m_explainFlushQueued` | MappingExplanationState (`m_xs`) | `m_xs->flushFlag()` |
| `m_explanationSvc` | MappingExplanationState (`m_xs`) | `m_xs->service()` |
| `m_generatedExplanations` | MappingExplanationState (`m_xs`) | `m_xs->generated()` |
| `m_lastAutoExplanations` | MappingExplanationState (`m_xs`) | `m_xs->lastAuto()` |
| `m_loadedDraftExplanations` | MappingExplanationState (`m_xs`) | `m_xs->loaded()` |
| `m_manualEvidenceRequired` | MappingEvidenceState (`m_es`) | `m_es->manual()` |
| `m_pendingExplanations` | MappingExplanationState (`m_xs`) | `m_xs->pending()` |
| `m_pendingMaterializedUids` | MappingExplanationState (`m_xs`) | `m_xs->pendingUids()` |
| `m_predictionHint` | MappingPredictionState (`m_ps`) | `m_ps->hint()` |
| `m_predictionSession` | MappingPredictionState (`m_ps`) | `m_ps->session()` |
| `m_preserveEditingView` | MappingViewState (`m_vs`) | `m_vs->presFlag()` |
| `m_propertyEdits` | MappingViewState (`m_vs`) | `m_vs->edits()` |
| `m_readinessHorizon` | MappingPredictionState (`m_ps`) | `m_ps->readyHor()` |
| `m_readinessId` | MappingPredictionState (`m_ps`) | `m_ps->readyId()` |
| `m_readinessMissing` | MappingPredictionState (`m_ps`) | `m_ps->missing()` |
| `m_remote` | MappingPredictionState (`m_ps`) | `m_ps->remote()` |
| `m_suppressNextProductZoom` | MappingViewState (`m_vs`) | `m_vs->supFlag()` |
| `m_task` | MappingPredictionState (`m_ps`) | `m_ps->task()` |
| `m_wellRemote` | MappingPredictionState (`m_ps`) | `m_ps->wellRemote()` |
| `m_retiredAnalysisHorizons` | `MappingReadCache`（既有缓存组件扩展） | `m_readCache->setRetiredHorizons()` / `isProductHorizonRetired()` / `retiredHorizons()` |

顺带修复一处被本机清理闭包重编暴露的 **master 现存编译破坏**（与本状态抽取无关、零跳过零放松）：`tests/tst_mockseismicunit.cpp` 的槽 `factorCoordinatesUseNativeWellIdentityAndKeepMissingUnlocated` 仍在调用已被 #1524（`439d629d`）删除的 `FactorWellCoordinates::crs`/`resolve()` 成员（该 commit 已将其改为 `crsAuthId`/`crsWkt`/`resolvePoint` 纯结构体接口，但该独立测试漏改且此后 CI 未跑绿）。本次将该槽迁移到新 `FactorWellPoint`（`valid`/`x`/`y`）与 `crsAuthId`/`crsWkt` 断言（原 native 身份优先、W0 缺坐标不回退、异基准未定位判据强度等价或更强），槽名与 `QSKIP`/`QEXPECT_FAIL` 计数完全不变。

配套类型调整：门面内嵌 `struct PendingExplainItem` 原样提升为 `mappingexplanationstate.h` 中的全局 `MappingPendingExplainItem`，门面保留 `using PendingExplainItem = MappingPendingExplainItem;` 别名，签名与调用点完全兼容。

### 语义保持的关键不变量

1. `m_readCache->setRetiredHorizons(h)`：集合不变则返回 `false` 且不推进代次；变化时赋值并调用 `invalidateProducts()` 推进代次并失效产品缓存（与原 `if (m_retiredAnalysisHorizons == horizons) return; ... m_readCache->invalidateProducts();` 完全等价）。`resetAll()` **有意不清** `m_retiredHorizons`，与原 `bindCatalog` 不清该集合的行为一致（`TestMappingReadCache` 新增 2 个槽位钉死这两点）。
2. `bindCatalog` 工程切换：`m_vs->resetForProject()` 替代单独 `edits().clear()`（同属工程切换作废视图撤销状态，并推进 ViewState 代次）；`m_as->resetForProject()` 替代单独 `syncFlag() = false`（同属新工程目录绑定后重置分析单元同步/排队标记，并推进 AnalysisUnitState 代次）。各组件代次独立单调递增，不复用全局单一计数器。
3. 所有被替换的 12 个含 `MappingWorkbench::` 定义的 `.cpp` 中，除 `mappingeditcontext.cpp` 将显式 3 行判断+失效合并为 1 行委托（净 -2 行）外，**其余文件行数变化均为 0**，超长行（>180 字符）计数不增（`mappingevidencereview.cpp` 的 `file-budget :long:1` 冻结值原样保持不变），因此 `file-budget-baseline.txt` 零改动。

## 4. 窄依赖独立测试结果（QtTest 实测 Totals）

| CTest 逻辑测试 | QtTest Totals |
|----------------|---------------|
| `tst_mappinganalysisunitstate` | 7 passed, 0 failed, 0 skipped |
| `tst_mappingevidencestate` | 7 passed, 0 failed, 0 skipped |
| `tst_mappingexplanationstate` | 7 passed, 0 failed, 0 skipped |
| `tst_mappingpredictionstate` | 7 passed, 0 failed, 0 skipped |
| `tst_mappingviewstate` | 7 passed, 0 failed, 0 skipped |

5 个窄测试均包含「组件头窄边界」槽位（直接读源码头断言不含 `mappingworkbench.h`、`<qgs`、`QtWidgets`、`QString *`）及组件独立代次/状态语义槽位，不实例化 `MappingWorkbench`。

## 5. 回归与门禁实测汇总

- 构建（本地 warm worktree `c0-1`）：闭包 `.obj` 清理后首轮 `-j8` 构建完成 237 步（218.33s，因 master 既有 `tst_mockseismicunit` 编译破坏中止，该测试修复后增量完成链接；末次增量 `cmake --build --parallel 8` 27.14s rc=0，窄测试批目标最终重编 8.89s rc=0；全程无并发构建）
- 所选逻辑测试共 **51** 个 = 5 个新窄测试 + **全部 46 个非 `perf` 的 MappingWorkbench 消费者测试**（按 `build.ninja` 精确 `.exe→.obj→.cpp` 映射统计全部引用 `mappingworkbench.h`/`MappingWorkbench` 的已注册逻辑测试；含 `heavy` 标签的 `tst_mappingworkbench`——只排除 `perf`，绝不排除 `heavy`），通过 **51/51**（ctest 汇总：`100% tests passed, 0 tests failed out of 51（46 个既有 MappingWorkbench 消费者逻辑测试全部来自同一次完整串行运行；5 个新窄测试在窄测试自身注释剥离断言修正后重编批目标并同批一次串行复跑全过，结果取新鲜 Totals）`）。
- 测试槽位新鲜度与总数核验：所有 51 个测试的 `Testing/qtest-first-run/<name>.txt` mtime 均落在本轮测试运行时间窗内（测试起点之后写入），无陈旧 txt 冒充通过；5 个窄测试每个均满足 `passed == 用户声明槽位数 + 2`（QtTest 内置 initTestCase/cleanupTestCase 各计 1 槽）、`failed == 0`、`skipped == 0`（槽位数实测 {'tst_mappinganalysisunitstate': 5, 'tst_mappingevidencestate': 5, 'tst_mappingexplanationstate': 5, 'tst_mappingpredictionstate': 5, 'tst_mappingviewstate': 5}），`tst_mappingreadcache` 槽位覆盖与 `failed == 0` 断言通过。
- 静态源码门禁：**71/71 通过**（`pr978-static-result.json` rc 全 0）。
- 非 `tst_` 脚本 ctest 项：**全部通过**（`script_ctests_rc = 0`）。
- 基线与 redset 零改动：`known-reds.json` / `env_redset.json` / `documented_redset.json` / `file-budget` / `error-api` / `transitive` / `layering` / `qgs-audit` / `qgis-spread` / `giant-lib` / `test-manifest` / `build-gate` / `qskip` 全部 `git diff` 为空。


