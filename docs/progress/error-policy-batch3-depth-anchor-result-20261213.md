# depth anchor 生产链迁移到 catalog Result（#982 第三批）

日期：2026-12-13。目标基线：master `df609b5d`（批2 merge commit；开 PR 前按
#863 rebase）。工作分支：`codex/issue-982-batch3`。上一批：
`error-policy-batch2-catalog-write-result-20261213.md`。

本批交付：把批2 §6 的第一接续点落成——`WellAttachmentOps::setDepthAnchorResult`
不再消费 catalog 旧 shim，而是直接消费 `DataCatalog::updateVersionExtraResult`，
并把 catalog 写失败的可恢复分类透传到 depth anchor 结构化边界。

## 1. 范围裁定与刻意不做

批3任务同时给出「迁移生产调用方，预计 WellAttachmentOps/depth-anchor 链为先」
与「不碰 workflow（#978批3 在制）」两条约束；`WellAttachmentOps` 本身位于
`src/workflow`，两者表面冲突。执行前只读核查并行现场
`paleo_wt_swarm/chainb-wf`：#978批3 未提交改动集中在
`mappingworkbench*` / `mappingimpactanalyzer*` / cmake / tests / translations /
file-budget，**未触碰 `wellattachmentops*`**。

因此本批采用窄口径：

- 允许：只修改批2文档点名、且与 #978 现场零重叠的
  `src/workflow/wellattachmentops.{h,cpp}`；
- 不做：workflow 写调用面大扫荡，尤其不碰 mappingworkbench/mappingimpact 族；
- 不做：`assetassociation` Result 化。它只是本批回归测试之一（批2写链旁路），
  其外层生产 API 仍是 legacy bool/message；在没有设计外层结构化契约前，把内部
  调用机械换成 Result 再立刻丢弃 code/context 不构成有效迁移；
- 不做：io/services/catalog projection 的 legacy caller 大扫荡。批2文档明确
  「按功能批随做随改，不一次大扫荡」；
- 不做：ui 迁移。ui 仍消费 `setDepthAnchor` legacy shim 的 message，本批用户
  可见控制流不变；
- 不开 `error-api-baseline` 闸；它仍排在 workflow 调用面迁移之后。

这也是「批次目标单一」的落地边界：完成第一条端到端生产链，而不是在尚无
Result 外层契约的 caller 上制造形式迁移。

## 2. 错误契约裁决

写失败**透传 catalog code/context**，不再重包为 `depth_write_failed`：

1. 输入解析失败仍使用 depth 域码：`depth_not_finite` /
   `depth_non_positive` / `depth_bad_unit`。
2. `m_catalog == nullptr` 仍返回 `catalog_not_open`，语义同批1。
3. catalog 写失败保留 catalog 原始 code/message/context，并补两个 depth
   边界事实：`versionId` 与 `inputStatus`。catalog 原本已携带
   `operation=updateVersionExtra`、`key=depthMd` 等写操作事实；`operation`
   不改写为 depth 操作名——它描述的是产生失败的 catalog 写操作，code 本身
   已标明 catalog 域。
4. `message` 仍不是分类机制。仅当底层 save 通道给出空 message 时保留批1
   legacy 兜底 `depth write failed`，避免旧 shim 把空字符串呈现给用户；非空
   诊断逐字随行。
5. `depth_write_failed` 是批1引入的 internal 临时宽码。当前生产代码无一处
   按该码分支，ui 仍只消费 legacy message；因此按 `ERROR_CODES.md` 治理规则
   在同批退役。文档保留迁移史说明，但不再列为现役码。

该裁决使调用方可以按 `catalog_write_rejected` 的
`rejection=off_owner_thread/purge_in_progress/locked_read_only`、
`catalog_not_found`、`catalog_conflict`、`catalog_save_failed` 做恢复，
而不是看到一个不可行动的 depth 宽包装码。

## 3. 实现与测试钉点

实现：

- `src/workflow/wellattachmentops.cpp`：`setDepthAnchorResult` 直接调用
  `updateVersionExtraResult`；失败时复制底层 context、补 depth 边界事实后
  原样返回底层 code/message（空 message 兜底如上）。
- `src/workflow/wellattachmentops.h`：更新结构化边界注释。
- `docs/ERROR_CODES.md`：更新 depth anchor 节，登记批3透传语义与
  `depth_write_failed` 退役事实。

测试：

- `tests/tst_wellattachmentops.cpp` 新增
  `resultBoundaryPassesCatalogWriteFailureThrough`：
  - unknown version → `catalog_not_found`，并钉住
    `operation=updateVersionExtra`、`versionId`、`key=depthMd`、
    `inputStatus=Ok`；
  - legacy `setDepthAnchor` shim 的 bool/message/status 行为保真；
  - locked read-only → `catalog_write_rejected` 且
    `rejection=locked_read_only` 原样穿透，内存中不写 `depthMd`。
- 既有成功写入/清锚、输入分类、`catalog_not_open` 测试不变。

file-budget：触碰文件未冻结，实现仍按「收口换空间」纪律避免双实现——
Result 是唯一写入实现，legacy shim 仍只做 message 翻译；本批不需要调整任何
基线。

## 4. 本地验证（Windows / MSVC / vendored OSGeo4W；不等待 CI）

开 PR 前已 `git fetch && git rebase origin/master`；`origin/master` 仍为
`df609b5d`，rebase 为 no-op。下列源闸门在 rebase 后重跑；受影响测试在
同一最终源码树上保持 9/9 绿。

环境注意：宿主 `python` 是 Python 3.13；按任务要求把 `PYTHONHOME` 指到
vendored Python312 后，必须同时让 `PALEO_PYTHON` 指到
`vendor/osgeo4w/bin/python.exe`，否则宿主 3.13 会混用 3.12 stdlib 并在
test-manifest 检查前崩溃。这不是代码失败；以下测试命令使用该修正。

受影响目标编译（进入 MSVC 环境后；并行度 4）：

```powershell
cmake --build build --parallel 4 --target tst_wellattachmentops tst_catalog tst_assetassociation tst_result tst_catalogstore tst_catalog_integrity tst_analysisresultsync tst_algorithm_output_set tst_artifact_version_capability
```

结果：绿（20/20 edges；`paleo_workflow`、受影响 ui 对象与上述测试目标编译/链接成功）。
编译警告无新增 depth/catalog Result 警告；仍为既有 QGIS deprecated、`tst_catalog.cpp:1930`
`[[nodiscard]]`、ui `CatalogAsset` struct/class 一致性警告。

受影响测试：

```powershell
$env:PALEO_CTEST_ARGS='-R ^(tst_catalog|tst_result|tst_wellattachmentops|tst_assetassociation|tst_catalogstore|tst_catalog_integrity|tst_analysisresultsync|tst_artifact_version_capability|tst_algorithm_output_set)$'
.\paleo-dev.ps1 test
```

结果：test-manifest `registered=792 >= floor 690`；**9/9 通过，0 失败，总时长
40.07s**：

- `tst_algorithm_output_set` 2.55s
- `tst_artifact_version_capability` 1.49s
- `tst_result` 0.16s
- `tst_wellattachmentops` 0.48s（含本批新增透传/锁只读用例）
- `tst_assetassociation` 0.72s
- `tst_catalog` 22.61s
- `tst_catalog_integrity` 1.07s
- `tst_catalogstore` 2.70s
- `tst_analysisresultsync` 8.11s

源闸门（全部本地实跑）：

- `tools/check_file_budget.py --strict`：绿；325 项与 baseline 相同，新增/超限/可收紧/可收缩 0；
- `tools/check_module_sources.py --check`：绿；40 模块 / 5 可执行目标，模块源 1367、清单一致、无跨模块重复；
- `tools/check_catalog_writes.py`：绿；视图/编排未发现绕过直写 DataCatalog；
- `tools/check_catalog_writes.py --selftest`：绿；
- `tools/check_layering.py --strict --transitive --qgis-include vendor/osgeo4w/apps/qgis/include`：绿；功能层 QtWidgets 黄牌 0；既有重头出闸黄牌 45 条出闸边，不超基线；
- `tools/check_ts_stale.py`：绿；0 个缺失翻译 literal（28 个 free-tr 提示仍为既有 note）；
- `tools/check_i18n.py`：绿；
- `tools/check_docs_drift.py`：绿；
- `tools/check_ui_target_sources.py` / `tools/check_test_link_policy.py`：绿；相对基线新增/改挂 ui 源 0、新增测试 0；
- `git diff origin/master...HEAD --check`：净。

## 5. 下一接续点

1. #978批3 落地/冲突面清空后，再做 workflow 写调用面迁移设计：优先返回值
   会驱动恢复、重试、回属主线程的 caller；不要把 legacy caller 机械换成
   Result 后又立刻丢弃 code/context。
2. `assetassociation` 若要迁移，应先设计其外层结构化契约（至少 apply/addEntity
   的 Result 面与 ui shim 边界），再迁内部 catalog 调用。
3. services/io 数据域仍按功能批随做随改，不一次大扫荡。
4. 当第一批真实 workflow caller 迁移完成后，开 `error-api-baseline` 初冻闸。
5. 之后再评估删除族、链接状态机、batch commit 边界的 Result 化。

## 6. 未覆盖与风险

- ui 仍消费 legacy `setDepthAnchor`；本批打通的是 workflow 内部生产链和
  结构化边界，不宣称视图层已经按码恢复。这是刻意兼容：message/控制流不变。
- `operation` 保持底层 `updateVersionExtra`，没有新增 `setDepthAnchor`
  operation 包装层；若未来消费方需要标准 cause chain，应先登记通用 context
  键，不要用 message 拼接或暗改现有 `operation` 语义。
- locked read-only 透传由直接实例锁测试覆盖；off-owner-thread 与 purge lease
  的底层分类由批2 `tst_catalog` 覆盖，本批不重复造跨线程/lease 矩阵。
- 未跑全量无标签 `ctest -LE 'core|perf'`；按批2同口径跑了受影响 9 个逻辑/store/
  workflow 测试并逐条运行源闸门。
