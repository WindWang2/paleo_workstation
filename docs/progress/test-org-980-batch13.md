# #980 第十三批：断层/路径/单因素契约 domain 测试并入既有 runner

日期：2026-12-16
分支：`codex/issue-980-batch13`
基线：`origin/master` `1e2cf573`（#1320 合入后）

## 范围

迁移 6 个 domain 契约/模型 QTest 到 `tests/domain/`，并入既有 `tst_domain_batch`：

- `tst_faultset`
- `tst_fspath`
- `tst_welltracelocate`
- `tst_singlefactor_constraintuse`
- `tst_singlefactor_contract`
- `tst_singlefactor_strategy`

`tst_faultset` / `tst_fspath` / `tst_singlefactor_contract` / `tst_singlefactor_strategy` 保持 `QTEST_MAIN` 形态，`tst_welltracelocate` / `tst_singlefactor_constraintuse` 保持 `GUILESS` 形态。逻辑测试仍逐项一个进程。

## 合并资格

- 测试类名唯一：`TestFaultSet`、`TestFsPath`、`TestWellTraceLocate`、`TestConstraintUse`、`SingleFactorContractTests`、`SingleFactorStrategyTests`。
- helper 均在类内、函数局部或 anonymous namespace；无跨 TU 符号共用需求。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖。`tst_fspath` 的唯一夹具经显式 `SEGY_FIXTURE_PATH` 宏注入；该宏从原独立 target 原值转移到 runner，路径语义不变。
- `tst_singlefactor_constraintuse` 的共享测试头引用随目录迁移改为 `../perfbudget_relax.h`（include 路径修正，无行为变化）。
- 原独立注册全部移除：3 处在 `cmake/paleo-tests.cmake`，3 处分别在 faultinterp/sf-deep/sf-kriging extra 清单；6 个同名逻辑 ctest 全部由既有 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 6 条独立 `add_paleo_test` 移除、恰 6 个同名项进既有 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**651 → 645**；模块子目录测试源：**79 → 85**。
- 23 个 domain 逻辑测试的编译形状：批前 32 个 TU（既有 runner 20 + 六独立 exe 12）→ 批后 26 个 TU（23 测试源 + runner/registry + 1 聚合 moc）；本批链接 edge 再减 **6 → 0**（只保留既有 runner 的 1 条）。
- Linux 本地扩展后 runner 二进制：12,627,424 bytes。未伪造 before 体积对照——迁移前 6 个独立 exe 未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`a0db6626`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_domain_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_domain_batch` 未注册，23 个逻辑测试均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：23 项合计 **273 passed / 0 failed / 0 skipped**；其中本批 6 项合计 **73 passed / 0 failed / 0 skipped**。

| 本批逻辑测试 | 结果 |
|---|---|
| `tst_faultset` | 12 passed / 0 failed / 0 skipped |
| `tst_fspath` | 6 passed / 0 failed / 0 skipped |
| `tst_welltracelocate` | 12 passed / 0 failed / 0 skipped |
| `tst_singlefactor_constraintuse` | 30 passed / 0 failed / 0 skipped |
| `tst_singlefactor_contract` | 6 passed / 0 failed / 0 skipped |
| `tst_singlefactor_strategy` | 7 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；`tst_fspath` 的 Windows 中文路径语义需在 Windows 车道才构成真实回归，本机 Linux 验证路径编码契约不失效。未修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
