# #980 第三十五批：Data_service-backed workflow 测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch35`
基线：`origin/master` `6050dcda`（#1345 合入后）

## 范围

迁移 5 个 Data_service-backed workflow QTest 到 `tests/workflow/`，新建 `tst_dataworkflow_batch`：

- `tst_sectiontopsexchange`
- `tst_commanddispatcher`
- `tst_inversion_native`
- `tst_capability_gateway`
- `tst_analysisresultsync`

逻辑测试仍逐项一个进程。

## 合并资格

- 测试类名唯一：`TestSectionTopsExchange`、`TestCommandDispatcher`、`NativeInversionTest`、`TestCapabilityGateway`、`AnalysisResultSyncTest`。
- helper 均在类内、函数局部或 anonymous namespace；合并编译未发现跨 TU 符号冲突。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖、target compile definitions、perf/RUN_SERIAL 属性或自定义 main。
- 迁移后只改入口宏为 `PALEO_QTEST_*` 并接入 batch support，include 语义不变；独立编译语义由该宏回退保持。
- 原独立注册全部移除：5 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。
- `tools/qskip-reason-baseline.txt` 仅同步 `tst_inversion_native.cpp` 的迁移路径；哈希与条数不变，不放松跳过纪律。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 5 条独立 `add_paleo_test` 移除、恰 5 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**550 → 545**；模块子目录测试源：**180 → 185**。
- 编译单元形状：5 个独立 exe 的 10 个 test/moc TU → 1 个 runner 的 8 个 TU
  （5 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**5 → 1**。
- Linux 本地 runner 二进制：165,859,048 bytes。该值偏大是 paleo_workflow 静态闭包的现状成本；
  未伪造 before 体积对照——迁移前 5 个独立 exe 未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`b0ae648c`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_dataworkflow_batch -j8` rc=0。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：5 项合计 **62 passed / 0 failed / 1 skipped**。

| 逻辑测试 | 结果 |
|---|---|
| `tst_sectiontopsexchange` | 5 passed / 0 failed / 0 skipped |
| `tst_commanddispatcher` | 11 passed / 0 failed / 0 skipped |
| `tst_inversion_native` | 18 passed / 0 failed / 1 skipped（`PALEO_REAL_TRAJECTORY_PROJECT` 未设置的既有 env gate） |
| `tst_capability_gateway` | 18 passed / 0 failed / 0 skipped |
| `tst_analysisresultsync` | 10 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；本批只重组织既有测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
