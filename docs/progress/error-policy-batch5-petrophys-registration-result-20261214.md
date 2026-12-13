# petrophys 产物登记链 Result 契约（#982 第五批）

日期：2026-12-14。开工基线：master `ca8f55f2`；开 PR 前已按 #863 rebase 到
`5d7dc9df` 并在最终树重跑验证。
工作分支：`codex/issue-982-batch5`。上一批：批4 `cff43665`（catalog 删除链
Result 化，PR #1248）；设计笔记先存于 `build/design-notes.md`，本 ledger 为
最终裁定与验证记录。

本批交付：为 services 层产物登记链
`PetroPhysTaskService::registerComputedCurveAsset` 立起外层结构化 Result
契约——新增 `registerComputedCurveAssetResult`，catalog 写失败的
code/context 原样透传并补服务输入事实 `wellId`；旧 QString* 面降为
message-only 薄 shim。这是批3「在没有设计外层结构化契约前，机械替换不构成
有效迁移」裁决的正向落地：先立契约，后继批次才谈 workflow 调用方迁移。

## 1. 范围裁定与刻意不做

批1六批路线总原则「缝优先、叶优先、绝不一次性翻烧饼」。本批候选复核：

1. `assetassociation`：位于 `src/workflow`，本轨纪律不碰 workflow；且批3
   已指出其外层尚无 Result 契约。排除。
2. io 外层：本轨纪律不碰 io。排除。
3. stratigraphy 走廊：跨 services/workflow/algorithms，正撞禁令与并行面。
   排除。
4. DS gateway 收口：横跨 services+workflow，42 文件级收口不是单一批次
   目标；只做 services 内一部分会留下第二种翻译 helper 并存。排除。
5. services 内 catalog 写调用方：符合 catalog/services/数据域边界，且能
   落实「先设计外层结构化契约，再迁内部 catalog 调用」的正确顺序。

选定单一目标：`PetroPhysTaskService::registerComputedCurveAsset`——
services 对外公开的三步 catalog 写编排（addAsset/addVersion/addLink），
迁移前失败阶段只能靠 `addAsset: / addVersion: / addLink:` 文案前缀分辨，
正是 #982 要消除的「文案即分类」。其依赖的三个 catalog 写接口在批2已
全部 Result 化，迁移不必先扩 catalog API。

刻意不做：

- 不碰 `src/workflow/petrophysbatch.cpp`（唯一生产调用方，仍消费 legacy
  shim）或任何 workflow/ui/app/io/algorithms 文件；
- 不改 `assetassociation`、io 外层、stratigraphy 走廊、DS gateway；
- 不改 catalog API/删除链/link 状态机/BatchSave；
- 不改产物文件写、版本号单调、资产 id 幂等、链接去重、非事务恢复语义——
  asset/version/link 仍是三步编排，不是单个 BatchSave 事务；
- 不开 `error-api-baseline` 闸（仍在真实调用面进一步迁移后评估）。

## 2. 错误契约裁决

1. catalog 写失败**透传** `DataCatalog::{addAsset,addVersion,addLink}Result`
   的原始 code/context，不重包成 services 宽码。`operation` 仍表示实际
   失败的 catalog 写操作，不改写为服务操作名——与批3 depth anchor 同例。
2. context 补一个服务输入事实 `wellId`（即使底层链接因未决而尚无
   `entityId`）。`assetId`/`versionId`/`rejection` 等键按 catalog 写链表
   随行。
3. `message` 加 `addAsset: / addVersion: / addLink: ` 前缀**只为 legacy
   shim 文案兼容**（旧实现即此前缀格式，且 catalog legacy shim 的 error
   文案就是 `result.message()`，前后逐字一致）；message 不是分类机制，
   恢复分支必须读 code/context。
4. `catalog == nullptr` 在旧实现是未定义行为（直接解引用崩溃）；新 Result
   面如实返回既有共享码 `catalog_not_open`，
   `operation=registerComputedCurveAsset` + `wellId` 随行。这是把崩溃
   点收敛为可诊断前置错误，不是行为回归。
5. 不新增错误码；`docs/ERROR_CODES.md` 新增 petrophys 登记边界小节登记
   上述透传语义与 `wellId` context 键。

## 3. 实施形态（file-budget 驱动，收口换空间）

`src/services/petrophyscomputeservice.cpp` 冻结于 1371 行，任何净增即红。
按批1验证过的「收口换空间」纪律：

- 新增 `src/services/petrophyscomputeservice_registration.cpp`：产物登记
  函数（Result 面 + legacy shim）、sha256/params/stats 登记辅助一并迁入；
- 新增 `src/services/petrophyscomputeservice_internal.h`：两个 TU 共享的
  `detail::sanitizeToken` inline helper（产物文件名与资产 id 字符面不得
  分岔）；
- 原文件 1371→1188 行，`tools/file-budget-baseline.txt` 对应 file 行按
  实际收缩下调并加批注（只缩不涨）；
- `cmake/extra-petrophys.cmake` 把新 cpp 编入 `paleo_services`；
  `cmake/module-sources.json` 同步登记。

## 4. 测试钉点

并行现场在改 `tests/tst_petrophysbatch.cpp`，为避让不改该文件；新增独立
`tests/tst_petrophysregistration.cpp`，最小链接集 `paleo_services`（其
PUBLIC 传递 paleo_store，DataCatalog 符号齐备）：

1. `successRegistersComputedCurve`：Result 返回资产 id
   `petrophys_vsh_lin_vsh_well-A`；catalog 中 DERIVED 版本（sha256 非空、
   `origin=petrophysics`）与 well_log 链接存在；
2. `lockedReadOnlyFailureKeepsCatalogClassification`：locked read-only →
   `catalog_write_rejected` + `rejection=locked_read_only` +
   `operation=addAsset` + `assetId` 原样穿透，`wellId` 随行；legacy shim
   返回空串且 `error` 文案与 Result message 逐字一致；
3. `preexistingAssetShiftsFailureToAddVersion`：预置资产后 lock，失败推进
   到 `operation=addVersion` 且 `versionId` 非空——证明失败阶段由结构化
   context 分辨，不依赖文案前缀；
4. `nullCatalogReturnsNotOpen`：`catalog_not_open` +
   `operation=registerComputedCurveAsset` + `wellId`。

## 5. 本地验证（Windows / MSVC / vendored OSGeo4W；不等待 CI）

开 PR 前已 `git fetch && git rebase origin/master`：`ca8f55f2` → `5d7dc9df`
（#1257 ui 组装根批，与本批文件面只在 `file-budget-baseline.txt` 注释区相邻，
rebase 自动合并无冲突）。下列闸门与受影响测试均在 **rebase 后的最终树** 重跑。

受影响目标编译（MSVC 环境，并行度 4）：

```powershell
cmake --build build --parallel 4 --target tst_petrophysregistration tst_petrophysbatch tst_petrophysperf tst_welllog_consumers tst_welllog_multiformat tst_catalog_store_batch tst_result
```

结果：绿（118/118 edges；`paleo_services`/`paleo_workflow`/`paleo_app` 与上述
测试目标编译/链接成功；`tst_catalog` 在 `tst_catalog_store_batch` 批量 runner
内）。无新增 petrophys/catalog Result 警告；仍为既有 QGIS deprecated 警告。

受影响测试：

```powershell
$env:PALEO_CTEST_ARGS='-R ^(tst_petrophysregistration|tst_petrophysbatch|tst_petrophysperf|tst_welllog_consumers|tst_welllog_multiformat|tst_catalog|tst_result)$'
.\paleo-dev.ps1 test
```

结果：test-manifest `registered=795 >= floor 690`；**6/7 通过，总时长 33.27s**：

- `tst_result` 0.16s
- `tst_catalog` 25.41s
- `tst_petrophysbatch` 2.47s
- `tst_petrophysregistration` 0.57s（本批新增 4 用例全绿）
- `tst_petrophysperf` 1.58s
- `tst_welllog_consumers` 2.23s
- `tst_welllog_multiformat` **失败——既有 master 红，与本批无关**（证据见 §7）

源闸门（rebase 后全部本地实跑，全绿）：

- `tools/check_file_budget.py --strict`：绿；322 项与 baseline 相同，新增/超限/可收紧/可收缩 0；
- `tools/check_module_sources.py --check`：绿；40 模块 / 5 可执行目标，模块源 1378、清单一致、无跨模块重复；
- `tools/check_catalog_writes.py`：绿；`--selftest`：绿；
- `tools/check_layering.py --strict --transitive --qgis-include vendor/osgeo4w/apps/qgis/include`：绿；功能层 QtWidgets 黄牌 0；重头出闸黄牌 45 条出闸边，不超基线；
- `tools/check_ts_stale.py`：绿；0 个缺失翻译 literal（28 个 free-tr 提示仍为既有 note）；
- `tools/check_i18n.py`：绿；
- `tools/check_docs_drift.py`：绿；
- `tools/check_ui_target_sources.py` / `tools/check_test_link_policy.py`：绿；相对基线新增/改挂 ui 源 0、新增测试 1 个（`paleo_services` 最小链接集，无重链）；
- `git diff origin/master...HEAD --check`：净。

## 6. 下一接续点

1. workflow 调用面迁移设计时，`petrophysbatch.cpp` 的登记 caller 是第一批
   候选：它已能零成本接续 `registerComputedCurveAssetResult`，把
   `catalog_write_rejected` 的 `rejection` 分类用于重试/回属主线程决策；
   不得取出 code/context 后丢弃回 message-only。
2. `assetassociation` 迁移仍需先设计其外层结构化契约（批3裁决不变）。
3. services/io 数据域其余 catalog 写调用方按功能批随做随改。
4. 第一批真实 workflow caller 迁移完成后，开 `error-api-baseline` 初冻闸。
5. 之后再评估链接状态机、batch commit 边界的 Result 化，以及登记三步
   编排是否需要显式事务/补偿语义（本批刻意不动）。

## 7. 未覆盖与风险

- workflow 生产 caller 仍消费 legacy shim；本批打通的是 services 外层契约
  与结构化边界，不宣称编排层已按码恢复。message/控制流不变，是刻意兼容。
- `operation` 保持底层 catalog 写操作名，没有新增
  `registerComputedCurveAsset` 包装层（nullptr 前置错误除外——那里没有
  底层操作可言）；未来若需标准 cause chain，应先登记通用 context 键，
  不得用 message 拼接或暗改 `operation` 语义（批3裁决同）。
- 三步编排的部分登记状态（asset 已建/version 失败等）语义不变；调用方
  现在能凭 `operation`+id 事实定位失败步，但补偿/清理策略本批不定义。
- locked read-only 透传由实例锁直接覆盖；off-owner-thread 与 purge lease
  的底层分类由批2 `tst_catalog` 覆盖，本批不重复造矩阵。
- 未跑全量无标签 `ctest -LE 'core|perf'`；按批2/批3同口径跑受影响测试
  并逐条运行源闸门。

### 既有红证据链：`tst_welllog_multiformat::timeBasisWithoutTdTableLabeledLinear`

受影响测试轮中该用例失败，但与本批无关，是 master 既有红：

1. 该用例 `writeProduct=false`，执行路径根本不经过登记链——本批唯一改动的
   生产代码不会被调用；
2. 本批对 `petrophyscomputeservice.cpp` 计算路径字节级零改动（diff 只删除
   登记函数/辅助、产品文件名处 `sanitizeToken` 换命名空间，函数体逐字相同）；
3. 失败是测试 oracle 与刻意行为变更的脱节：#1160（`20ad2ede`）按
   #1121/#1123/#1124 数据正确性要求，把无时深表 TIME 副文件从软 note
   `线性重采样（TIME→…无时深表）` **硬化为报错**「时间域副文件在无时深表时
   不能按深度线性重采样」，master 源码中已不存在任何能产生该 note 的路径
   （`git show origin/master` 检索为零）；而测试自 `03d5793a` 引入后未同步，
   仍期待旧软 note。#1160 未触碰该测试文件。
4. rebase 前后两轮失败模式逐字相同，单独重跑稳定复现，非并行/环境抖动。

处置：不在本批修复（时深语义属 io/services 另一车道，且涉及「测试 oracle 旧
意图 vs #1160 新意图」的裁决，应单开 issue 同步 oracle 或复核行为）；在此
登记为既有红，供后续批次与主人裁决。
