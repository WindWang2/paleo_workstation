# catalog 写链 Result 化（#982 第二批）

日期：2026-12-13。目标基线：master `c9158051`（开 PR 前按 #863 rebase）。
工作分支：`codex/issue-982-batch2`。上一批：
`error-policy-inventory-20261212.md`。

本批交付：把 #982 盘点裁决的「catalog 写链」从纯设计落成 Result 接缝、
错误码种子登记、失败分类测试与防绕过源闸门。**本批不迁移 workflow/ui
调用面**；调用面迁移与 depth anchor 透传是下一接续点（见 §6）。

## 1. 范围与刻意不做

Result 化的 catalog 写面：

- entity：`addEntityResult`、`updateEntityResult`
- asset：`addAssetResult`、`renameAssetResult`
- version：`addVersionResult`、`updateVersionExtraResult`（单键与 map 两个
  重载）、`updateAssetExtraResult`
- link：`addLinkResult`、`updateLinkResult`

旧 `bool + QString* error` API 全部保留为薄 shim：失败只翻译 Result 的
`message`，不把 code/context 序列化进旧出参。单一失败输入下旧 API 的校验
优先级、文案、内存回滚与 no-op 成功语义不变；新分支恢复能力只在
`*Result` 面提供。

明确不在本批：

- workflow/ui/algorithms/cmake 调用面迁移；`WellAttachmentOps` 仍消费
  catalog 旧 shim，因此 depth anchor 仍包成批1的 `depth_write_failed`；
- 删除族（`removeAsset(s)`、`removeStaleVersions`）、链接状态机
  （`attachLink`、`setLinkPrimary` 等）、staleness/projection/publication/
  open/applyJournal；
- `beginBatch`/`endBatch` 事务边界 Result 化；
- `error-api-baseline` 新增防回升闸（按盘点建议，等本批落地后再开）；
- projectquery/python/onnx/AI 等既有码制飞地的全量补登。

## 2. 落点与模块边界

`paleo::Result<T>`、`Unit`、`VoidResult` 的 canonical 位置移到
`src/domain/result.h`。原因：catalog 是数据层叶子，不能反向 include
services；若 canonical 留在 services，catalog Result 化会制造
catalog→services 模块环。`src/services/result.h` 现在只是兼容转发头，
#1176 已落地的 workflow/test include 面不需要在本批翻动。

catalog 内部错误构造集中在 `src/catalog/catalogresult_internal.h`：
成功值、通用错误、写拒绝、save 失败与 legacy shim 翻译只有一个实现点。
`DataCatalog` 增加两个私有 helper：

- `writePrecheckFailure(...)`：统一 owner-thread/purge lease/not-open 前置门；
- `saveWriteFailure(...)`：统一 save 点失败分类，保留 locked-read-only
  与真实 commit 失败的区别。

这避免了 10 个 Result 实现各自复制写门与 save 失败拼装，也使后续增加
mutator 时分类语义不易漂移。

## 3. 错误契约

种子登记真源是 `docs/ERROR_CODES.md`（`docs/README.md` 已索引）。本批
新增的 catalog 写链码全部是 `internal` 稳定性：

- `catalog_write_rejected`
- `catalog_not_open`
- `catalog_invalid_argument`
- `catalog_not_found`
- `catalog_conflict`
- `catalog_unsupported`
- `catalog_save_failed`

关键裁决：

1. **写拒绝 ≠ save I/O 失败**。跨 owner 线程、文件回收 lease、实例因
   工程写锁降级只读，都是 `catalog_write_rejected`；可行动事实放
   `context.rejection`：`off_owner_thread` / `purge_in_progress` /
   `locked_read_only`。`catalog_save_failed` 只表示校验已经通过、内存
   变更已经尝试之后的真实 save/commit 失败。
2. **校验优先级不颠倒**。输入形错误、not-found、conflict、staging
   unsupported 仍在 mutator 本体先返回；locked-read-only 只在真正到达
   save 点时分类，不能把参数错误误报成锁拒绝。
3. **重载共享操作名**。两个 `updateVersionExtra` 重载的
   `context.operation` 都是 `updateVersionExtra`，不发明
   `updateVersionExtraMap`；重载是 C++ 接缝事实，不是恢复策略事实。
4. **委托操作重写操作名**。`updateAssetExtraResult` 委托当前版本的
   `updateVersionExtraResult`；失败时保留底层 code/message/context，但把
   `operation` 改为 `updateAssetExtra` 并补 `assetId`，调用方看见的是
   自己调用的公有操作。
5. **message 不是分类机制**。message 继续原样随行给旧 shim/用户诊断；
   测试只钉 code 与结构化 context，不解析 message。

## 4. 防绕过闸门

`tools/check_catalog_writes.py` 的 mutator 词表补入全部 `*Result` 写方法。
否则新接缝会成为视图层绕过 `catalog-writes` 闸门的后门。主检查与
`--selftest` 均通过；这是本批对 tools 的唯一改动。

## 5. 验证

最终源码树本地验证（Windows / MSVC / vendored OSGeo4W；不等待 CI）：

```powershell
cmake --build build -j4 --target tst_catalog tst_result tst_wellattachmentops
cmake --build build -j4 --target tst_catalogstore tst_catalog_integrity tst_assetassociation tst_analysisresultsync tst_artifact_version_capability tst_algorithm_output_set
$env:PALEO_CTEST_ARGS='-R ^(tst_catalog|tst_result|tst_wellattachmentops|tst_catalogstore|tst_catalog_integrity|tst_assetassociation|tst_analysisresultsync|tst_artifact_version_capability|tst_algorithm_output_set)$'
.\paleo-dev.ps1 test
```

结果（rebase 到 `c9158051` 后重跑）：test-manifest
`registered=792 >= floor 690`；9/9 通过，0 失败，总时长 39.13s：

- `tst_catalog` 22.26s（新增 Result 成功/失败/写拒绝/真实 SQLite busy
  save-failure 注入测试）
- `tst_result` 0.16s
- `tst_wellattachmentops` 0.34s（批1 depth 边界回归）
- `tst_catalogstore` 3.04s、`tst_catalog_integrity` 1.19s、
  `tst_assetassociation` 0.71s
- `tst_analysisresultsync` 7.59s、
  `tst_artifact_version_capability` 1.26s、
  `tst_algorithm_output_set` 2.44s

源闸门（rebase 后按 #863 重跑）：

- `tools/check_file_budget.py --strict`：325 项与 baseline 相同，新增/超限/可收紧/可收缩 0；
- `tools/check_module_sources.py --check`：40 个模块 / 5 个可执行目标，模块源 1367、清单一致、无跨模块重复；
- `tools/check_ts_stale.py`：0 个缺失翻译 literal；
- `tools/check_i18n.py`：通过；
- `tools/check_docs_drift.py`：通过；
- `tools/check_catalog_writes.py` 与 `--selftest`：通过；
- `tools/check_layering.py --strict --transitive --qgis-include vendor/osgeo4w/apps/qgis/include`：通过（功能层 QtWidgets 黄牌 0；既有重头出闸黄牌 45 条出闸边，不超基线）；
- `tools/check_ui_target_sources.py` / `tools/check_test_link_policy.py`：相对基线新增/改挂 ui 源 0、新增测试 0；
- `git diff origin/master...HEAD --check`：通过。

编译警告方面没有新增 catalog/Result 相关警告；`tests/tst_catalog.cpp:1930`
的既有 `[[nodiscard]]` 丢弃警告仍存在，本批未扩大。

## 6. 下一接续点

推荐顺序：

1. **depth anchor 调用链迁移**：把 `WellAttachmentOps` 从 catalog 旧 shim
   迁到 `updateVersionExtraResult`，明确是透传 catalog code/context 还是
   继续翻译为 depth 域码；这是本批最初的动力链，但因「不碰 workflow」
   范围约束刻意递延。
2. **workflow 写调用面迁移**：先迁返回值直接决定恢复/重试/回属主线程的
   调用点，再迁只展示 message 的调用点；workflow 巨型文件遵守冻结文件
   「收口换空间」纪律。
3. **services/io 数据域调用面迁移**：按功能批随做随改，不一次大扫荡。
4. 开 `error-api-baseline` 初冻闸（盘点 §5.5 已写明：等本批落地后开）。
5. 补登 projectquery/python/onnx/AI 既有码制飞地；登记时只登事实，
   不改名、不统一语义。
6. 之后再评估删除族、链接状态机、batch commit 边界的 Result 化。

## 7. 未覆盖与风险

- 绝大多数生产调用方仍走 legacy bool shim；本批建立的是可迁移接缝与
  契约，不宣称主流程已获得结构化恢复能力。
- `catalog_save_failed` 用第二连接 `BEGIN IMMEDIATE` 注入验证；没有逐
  mutator 重放所有 save 失败组合，但内存回滚路径沿用既有实现并由共享
  分类出口收口。
- projectquery 等飞地尚未全量登记，`ERROR_CODES.md` 目前是治理种子而
  非全仓完备字典。
- error-api-baseline 尚未接闸，存量 `QString* error` 面仍靠批次纪律
  收敛。
