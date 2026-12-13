# petrophysbatch workflow 调用面消费登记 Result（#982 第六批）

日期：2026-12-14。开工基线：master/origin-master `4d87e158`；开 PR 前
`git fetch origin` 后确认 `origin/master` 未前进，分支 HEAD 直接落在该基线之上，
无需 rebase 换底。工作分支：`codex/issue-982-batch6`。上一批：批5
`8e10bd31`（petrophys 产物登记链 Result 契约，PR #1258）；设计笔记先存于
`build/design-notes.md`，本 ledger 为最终裁定与验证记录。

本批交付：把第一条真实 workflow 生产调用面
`src/workflow/petrophysbatch.cpp` 从 legacy
`registerComputedCurveAsset(..., QString *)` shim 迁到
`registerComputedCurveAssetResult`；登记失败的稳定 `code/context` 不再在
workflow 边界被丢回 message-only，而是随 `BatchResult::wells[]` 的结构化
出口带出。用户可见 message、控制流、部分登记语义和产物保留行为均不变。

## 1. 范围裁定与刻意不做

批1六批路线总原则是「缝优先、叶优先、绝不一次性翻烧饼」。批5已经把
services 侧 petrophys 产物登记缝 Result 化，并在 §6 点名
`petrophysbatch.cpp` 是第一批 workflow caller 候选。本批复核候选：

1. `petrophysbatch.cpp` 终态登记 caller：已有批5外层 Result 契约，文件面
   与 #976 inversion / #978 mappingworkbench / io 并行现场零重叠，可用
   locked read-only 注入真实 catalog 写失败验证端到端出口。选定。
2. workflow 其它 catalog 写调用面（assetassociation、derivedassets、
   mapexport 等）：多数仍缺外层结构化契约或横跨发布/事务语义；按批3裁决，
   在没有外层契约前机械替换并丢弃 code/context 不构成有效迁移。排除。
3. ui/app 消费面：当前 UI 只消费 `BatchResult` 汇总/井结果，不直接调用
   登记 API。若 workflow 内部只改调 Result 而不扩展结果结构，结构化事实
   仍会在 workflow 边界丢失；因此本批只扩展 workflow 终端数据出口，不迁
   视图呈现或恢复动作。
4. `error-api-baseline` 初冻闸：批5写明「第一批真实 workflow caller 迁移
   完成后」再开。本批明确裁决**不开闸**，原因是该闸是独立工具与全仓基线
   治理面，和本批单一目标「迁移第一条真实 caller」不是同一可验收单元；
   它不是被遗忘，而是列为批7第一接续点。

刻意不做：

- 不碰 `workflow/inversionworkflow*`、`mappingworkbench*`、ui/app 组装根、
  io 域、`tests/tst_welllog_multiformat.cpp`；
- 不改 catalog API、legacy shim、asset/version/link 三步编排、BatchSave、
  链接状态机或补偿/重试语义；
- 不给 parse/compute/product-write legacy 失败编造错误码；这些失败仍以
  message-only 出口表示，`errorCode` 为空是显式事实而不是遗漏；
- 不新增错误码、不改写底层 `operation`、不定义自动恢复策略；
- 不把 UI 改成按 `rejection` 分支；消费结构化字段是后续批次的设计题。

## 2. 错误契约裁决

`PetroPhysTaskService::WellResult` 新增两个可选字段：

- `errorCode`：失败来源的稳定码；空串表示该失败仍来自未结构化 legacy
  通道（解析/计算/产物写等）。调用方不得把空串解释成成功，成功仍以
  `ok` 为准。
- `errorContext`：失败来源随行 context 的原样副本；键值不重命名、不筛
  选、不补 Batch 层臆造事实。

`petrophysbatch.cpp` 终态登记直接调用
`registerComputedCurveAssetResult(destination, well, *request, r)`：

1. 成功：`assetId = registration.value()`，行为与 legacy 面一致。
2. 失败：`r.ok=false`，用户可见 `r.error` 仍保持
   `catalog 登记失败：%1` 的 legacy 汇总文案；同时把
   `registration.code()`/`registration.context()` 原样复制到
   `r.errorCode`/`r.errorContext`。
3. `operation` 仍表示实际失败的底层 catalog 写操作（`addAsset` /
   `addVersion` / `addLink`），不改写为 workflow 或 service 包装名；
   `rejection`、`assetId`、`versionId`、`wellId` 等键按批5契约随行。
4. 不做自动重试、owner-thread 跳跃或补偿清理。产物文件写成功后登记失败
   时产物仍保留，这一既有部分完成语义不变。
5. `catalog == nullptr` 的正常批处理路径仍按 `hadCatalog` 跳过登记；项目
   切换/空指针保护路径不是 `registerComputedCurveAssetResult` 产生的错误，
   不伪造 catalog code，维持既有 message-only 文案。

## 3. 实施形态

实际 diff 只触碰四块：

- `src/services/petrophyscomputeservice.h`：`WellResult` 增
  `errorCode/errorContext` 与契约注释，新增 `QVariantMap` include；
- `src/workflow/petrophysbatch.cpp`：终态登记 caller 迁到 Result API，
  message 兼容 + code/context 透传；
- `tests/tst_petrophysbatch.cpp`：新增
  `catalogRegistrationFailureKeepsStructuredResult` 端到端用例；
- `docs/ERROR_CODES.md`：petrophys 登记边界补批6消费面说明。

未改 `petrophyscomputeservice_registration.cpp`、legacy shim、catalog API、
ui/io/algorithms/mapping/inversion。未新增源文件或模块归属；既有
`file-budget`/`module-sources` 闸门无需调基线且保持绿色。

## 4. 测试钉点

新增用例在批处理启动前 `catalog.setLockedReadOnly(true)`。计算与产物写
不碰 catalog，终态登记第一步 `addAsset` 才因 locked read-only 失败；因此
它钉住的是 workflow 终端批结果出口，而不是重复底层 catalog 分类矩阵。断言：

- 井失败、`assetId` 为空、产物文件仍存在；
- legacy `error` 仍含「catalog 登记失败」（用户可见文案兼容）；
- `errorCode == catalog_write_rejected`；
- `errorContext[rejection] == locked_read_only`；
- `errorContext[operation] == addAsset`；
- `errorContext[wellId] == well-A`；
- 批汇总 `failed == 1` 且 batch 不 ok。

批5的 `tst_petrophysregistration` 继续钉 services Result 面：locked
read-only、预先存在资产时失败移到 `addVersion`、nullptr catalog 等；本批
不重复造 off-owner-thread / purge lease 矩阵。

## 5. 本地验证（Windows / MSVC / vendored OSGeo4W；不等待 CI）

开 PR 前 `git fetch origin` 后确认 `origin/master` 仍为 `4d87e158`，
分支无需 rebase；下列验证均在该最终代码树上运行。环境按要求设置：

```powershell
$env:PATH = 'C:\Qt\Tools\CMake_64\bin;' + $env:PATH
$env:PYTHONHOME = 'C:\Users\wangj.KEVIN\projects\paleo_wt_swarm\chainb-wf\vendor\osgeo4w\apps\Python312'
$env:PALEO_PYTHON = 'vendor/osgeo4w/bin/python.exe'
```

configure 曾输出 vendored OSGeo4W 解析到主仓
`C:/Users/wangj.KEVIN/projects/paleo_workstation/vendor/osgeo4w`；这是
worktree 共享 vendor 接线（symlink/junction 解析）所致，实际源码与构建均在
`chainb-wf`，不是走错 checkout。Office editor、zstd、Qt WebEngine 均识别。
configure 后 `Repair-NinjaMsvcDependencyPrefix` 调整 Ninja MSVC include
prefix；为排除依赖前缀坏边，先执行 `cmake --build build --target clean`，
再做受影响目标干净重建，并行度 4：

```powershell
cmake --build build --parallel 4 --target tst_petrophysregistration tst_petrophysbatch tst_petrophysperf tst_welllog_consumers tst_welllog_multiformat tst_catalog_store_batch tst_result
```

结果：绿，`1443/1443` edges，`TARGET_BUILD_EXIT:0`。
`paleo_services`、`paleo_workflow`、`paleo_app`、`paleo_ui` 闭包与上述
测试目标编译/链接成功；`src/workflow/petrophysbatch.cpp` 于 `[925/1443]`
编译，`tests/tst_petrophysbatch.cpp` 于 `[1105/1443]` 编译并链接。修改文件
无新增警告；日志中的 QGIS `QVariant::Type` deprecation、`CatalogAsset`
struct/class 一致性等仍为既有噪声。

受影响测试（ctest 串行；`tst_catalog` 是 `tst_catalog_store_batch` runner
内的注册名）：

```powershell
$env:PALEO_CTEST_ARGS = '-R ^(tst_petrophysregistration|tst_petrophysbatch|tst_petrophysperf|tst_welllog_consumers|tst_welllog_multiformat|tst_catalog|tst_result)$'
.\paleo-dev.ps1 test
```

结果：test-manifest `registered=795 >= floor 690`；**6/7 通过，总时长
47.64s**：

- `tst_result` 0.36s，通过；
- `tst_catalog` 31.35s，通过；
- `tst_petrophysbatch` 4.04s，通过；qtest 明细 **18 passed / 0 failed**，
  含本批新增 `catalogRegistrationFailureKeepsStructuredResult`；
- `tst_petrophysregistration` 1.30s，通过；qtest 明细 **6 passed / 0 failed**；
- `tst_petrophysperf` 4.18s，通过；
- `tst_welllog_consumers` 4.54s，通过；
- `tst_welllog_multiformat` 1.68s，**失败——既有 master 红，与本批无关**
  （证据见 §7）。

源闸门（最终代码树逐条本地实跑，全绿）：

- `tools/check_file_budget.py --strict`：绿；322 项与 baseline 相同，
  新增/超限/可收紧/可收缩 0；
- `tools/check_module_sources.py --check`：绿；40 模块 / 5 可执行目标，
  模块源 1380、可执行源 8、直接链接项 211；清单一致且无跨模块重复；
- `tools/check_catalog_writes.py`：绿；`--selftest`：绿；
- `tools/check_ts_stale.py`：绿；0 个缺失翻译 literal（28 个 free-tr 提示
  仍为既有 note）；
- `tools/check_layering.py --strict --transitive --qgis-include vendor/osgeo4w/apps/qgis/include`：绿；
  功能层 QtWidgets 黄牌 0；视图层 QtWidgets 边记录 4 处；重头出闸黄牌
  45 条出闸边，不超基线；
- `tools/check_i18n.py`：绿；
- `tools/check_docs_drift.py`：绿；
- `tools/check_ui_target_sources.py`：绿；相对基线新增/改挂 ui 源 0；
- `tools/check_test_link_policy.py`：绿；相对基线新增测试 0（本批是在既有
  测试文件内加用例），无新增重链；
- `git diff origin/master...HEAD --check`：净。

## 6. 下一接续点

1. **批7第一候选：开 `error-api-baseline` 初冻闸。** 现在第一条真实
   workflow caller 已消费 Result，`docs/ERROR_CODES.md` 已有批1-批6边界
   说明；下一批应独立设计工具、基线文件、CI/本地接线与「只缩不涨」纪律，
   不得在 caller 迁移批里顺手混入。
2. 设计真实恢复消费者：UI/AI/编排层若要按
   `WellResult::errorCode/errorContext` 恢复，应显式处理
   `rejection=locked_read_only/purge_in_progress/off_owner_thread` 等分类，
   包括用户提示、重试时机、owner-thread 调度与补偿边界；不得解析
   `error` 文案。
3. `assetassociation` 迁移仍需先设计其外层结构化契约（批3/批5裁决不变）。
4. services/io 数据域其余 catalog 写调用方按功能批随做随改。
5. 再评估链接状态机、batch commit 边界 Result 化，以及登记三步编排是否
   需要显式事务/补偿语义（本批刻意不动）。

## 7. 未覆盖与风险

- 结构化字段目前只由终态 catalog 登记失败填充；parse/compute/product-write
  失败仍是空 `errorCode` + legacy message。这是显式契约，不假装全链路已
  Result 化。
- UI 尚未消费 `errorCode/errorContext`；本批只把事实带出 workflow 边界，
  用户可见行为和恢复动作不变。
- `operation` 保持底层 catalog 写操作名，没有新增 workflow 包装层；未来
  若需标准 cause chain，应先登记通用 context 键，不得拼接 message 或暗改
  `operation` 语义。
- 三步编排的部分登记状态（asset 已建/version 失败等）语义不变；调用方
  现在能凭 `operation` + id 事实定位失败步，但补偿/清理策略仍未定义。
- 未跑全量默认 target 构建或全量无标签 `ctest -LE 'core|perf'`；按批2/3/5
  同口径跑受影响目标闭包与受影响测试，并逐条运行源闸门。

### 既有红证据链：`tst_welllog_multiformat::timeBasisWithoutTdTableLabeledLinear`

受影响测试轮中该用例失败，但与本批无关，是 master 既有红：

1. 本轮失败逐字为：`'sawLinearNote' returned FALSE. (无时深表必须标「线性重采样」口径)`，
   位置 `tests/tst_welllog_multiformat.cpp(446)`；该用例 `writeProduct=false`，
   执行路径不经过本批迁移的终态登记链；
2. #1160（`20ad2ede`）按 #1121/#1123/#1124 数据正确性要求，把无时深表
   TIME 副文件从软 note `线性重采样（TIME→…无时深表）` 硬化为报错
   「时间域副文件在无时深表时不能按深度线性重采样」；master 源码已不存在
   能产生该 note 的路径，而测试 oracle 自 `03d5793a` 引入后未同步；
3. 批5在 rebase 前后两轮观察到同一失败；本批轮再次稳定复现，且
   `tst_petrophysbatch::timeSecondaryWithoutTdTableFails` /
   `timeDomainLasDriverFailsWithoutTdTable` 等相关硬失败用例全绿；
4. 本批未触碰 `tests/tst_welllog_multiformat.cpp`、io 或时深语义，按并行
   现场纪律不在此修 oracle/行为裁决。

处置：登记为既有红，后续应单开 issue 决定同步 oracle 或复核 #1160 行为；
不以该红阻塞本批 PR。
