# #980 第二十七批：项目资产/附件治理 workflow 测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch27`
基线：`origin/master` `08427684`（#1334 合入后）

## 范围

迁移 6 个项目资产/附件治理 workflow QTest 到 `tests/workflow/`，新建 `tst_asset_workflow_batch`：

- `tst_assetassociation`
- `tst_assetops`
- `tst_derivedassets`
- `tst_storagegovernance`
- `tst_wellattachmentops`
- `tst_agentattachmentimport`

逻辑测试仍逐项一个进程。

## 合并资格

- 测试类名唯一：`AssetAssociationTests`、`TestAssetOps`、`TestDerivedAssets`、`TestStorageGovernance`、`WellAttachmentOpsTests`、`TestAgentAttachmentImport`。
- helper 均在类内、函数局部或 anonymous namespace；合并编译未发现跨 TU 符号冲突。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖，无 target compile definitions、perf/RUN_SERIAL 属性或自定义 main。
- 原独立注册全部移除：6 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 6 条独立 `add_paleo_test` 移除、恰 6 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**583 → 577**；模块子目录测试源：**147 → 153**。
- 编译单元形状：6 个独立 exe 的 12 个 test/moc TU → 1 个 runner 的 9 个 TU
  （6 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**6 → 1**。
- Linux 本地 runner 二进制：164,753,200 bytes。该值偏大是 paleo_workflow 静态闭包的现状成本；
  未伪造 before 体积对照——迁移前 6 个独立 exe 未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`32301f00`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_asset_workflow_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_asset_workflow_batch` 未注册，6 个逻辑测试均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：6 项合计 **89 passed / 0 failed / 1 skipped**。

| 逻辑测试 | 结果 |
|---|---|
| `tst_assetassociation` | 6 passed / 0 failed / 0 skipped |
| `tst_assetops` | 15 passed / 0 failed / 0 skipped |
| `tst_derivedassets` | 21 passed / 0 failed / 0 skipped |
| `tst_storagegovernance` | 15 passed / 0 failed / 1 skipped |
| `tst_wellattachmentops` | 13 passed / 0 failed / 0 skipped |
| `tst_agentattachmentimport` | 19 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；本批只重组织既有测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
