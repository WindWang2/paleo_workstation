# #980 第三十四批：realization/raster workflow 测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch34`
基线：`origin/master` `bcb59671`（#1344 合入后）

## 范围

迁移 2 个 realization/raster workflow QTest 到 `tests/workflow/`，新建 `tst_realization_workflow_batch`：

- `tst_realizationworkflow`
- `tst_rastergeo`

逻辑测试仍逐项一个进程。

## 合并资格

- 测试类名唯一：`RealizationWorkflowTests`、`TestRasterGeo`。
- helper 均在类内、函数局部或 anonymous namespace；合并编译未发现跨 TU 符号冲突。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖、target compile definitions、perf/RUN_SERIAL 属性或自定义 main。
- 迁移后仅修正 `../src` 相对包含层级，语义不变；入口宏改为 `PALEO_QTEST_*`，独立编译语义由该宏回退保持。
- 原独立注册全部移除：2 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 2 条独立 `add_paleo_test` 移除、恰 2 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**552 → 550**；模块子目录测试源：**178 → 180**。
- 编译单元形状：2 个独立 exe 的 4 个 test/moc TU → 1 个 runner 的 5 个 TU
  （2 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**2 → 1**。
- Linux 本地 runner 二进制：162,239,040 bytes。该值偏大是 paleo_workflow 静态闭包的现状成本；
  未伪造 before 体积对照——迁移前 2 个独立 exe 未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`f43c65a8`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_realization_workflow_batch -j8` rc=0。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：2 项合计 **19 passed / 0 failed / 0 skipped**。

| 逻辑测试 | 结果 |
|---|---|
| `tst_realizationworkflow` | 13 passed / 0 failed / 0 skipped |
| `tst_rastergeo` | 6 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；本批只重组织既有测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
