# #980 第十批：facies/evidence 纯 domain 测试并入既有 runner

日期：2026-12-16
分支：`codex/issue-980-batch10`
基线：`origin/master` `c11dbc12`（#1317 合入后）

## 范围

迁移 6 个 facies/evidence 纯 domain QTest 到 `tests/domain/`，并入第九批已建的 `tst_domain_batch`：

- `tst_faciescatalog`
- `tst_faciesconsistency`
- `tst_predictionevidence`
- `tst_receiptsemantics`
- `tst_evidenceconflict`
- `tst_interpretationevidence`

`tst_faciescatalog` 保持 `QTEST_MAIN` 形态，其余 5 项保持 `GUILESS` 形态；逻辑测试仍逐项一个进程。

## 合并资格

- 测试类名唯一：`TestFaciesCatalog`、`TestFaciesConsistency`、`TestPredictionEvidence`、`TestReceiptSemantics`、`TestEvidenceConflict`、`TestInterpretationEvidence`。
- helper 均在类内、函数局部或 anonymous namespace；无跨 TU 符号共用需求。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖。
- 原独立注册全部移除：1 处在 `cmake/paleo-tests.cmake`，5 处在 `cmake/extra-prediction-facies.cmake`；6 个同名逻辑 ctest 全部由既有 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 6 条独立 `add_paleo_test` 移除、恰 6 个同名项进既有 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**667 → 661**；模块子目录测试源：**63 → 69**。
- 11 个 domain 逻辑测试的编译形状：批前 20 个 TU（第九批 runner 8 + 六独立 exe 12）→ 批后 14 个 TU（11 测试源 + runner/registry + 1 聚合 moc）；本批链接 edge 再减 **6 → 0**（只保留既有 runner 的 1 条）。
- Linux 本地扩展后 runner 二进制：5,439,176 bytes。未伪造 before 体积对照——迁移前 6 个独立 exe 未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`233ab811`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_domain_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_domain_batch` 未注册，11 个逻辑测试均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：

| 逻辑测试 | 结果 |
|---|---|
| `tst_domain` | 12 passed / 0 failed / 0 skipped |
| `tst_domain_faciesclassification` | 9 passed / 0 failed / 0 skipped |
| `tst_domain_importrows` | 4 passed / 0 failed / 0 skipped |
| `tst_domain_sectiontrace` | 8 passed / 0 failed / 0 skipped |
| `tst_domain_wellsitingplan` | 9 passed / 0 failed / 0 skipped |
| `tst_faciescatalog` | 18 passed / 0 failed / 0 skipped |
| `tst_faciesconsistency` | 5 passed / 0 failed / 0 skipped |
| `tst_predictionevidence` | 9 passed / 0 failed / 0 skipped |
| `tst_receiptsemantics` | 13 passed / 0 failed / 0 skipped |
| `tst_evidenceconflict` | 19 passed / 0 failed / 0 skipped |
| `tst_interpretationevidence` | 8 passed / 0 failed / 0 skipped |

合计 **114 passed / 0 failed / 0 skipped**。

## 未覆盖

未跑全量 ctest；本批只重组织既有 domain 小测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
