# #980 第三十二批：Python 生成/输出编排 workflow 测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch32`
基线：`origin/master` `6888b0f4`（#1341 合入后）

## 范围

迁移 3 个 Python 生成/输出编排 workflow QTest 到 `tests/workflow/`，新建 `tst_python_generated_ops_batch`：

- `tst_pythongeneratedoperations`
- `tst_pythongeneratedoutputs`
- `tst_pythontableoutputoperations`

逻辑测试仍逐项一个进程。`tst_pythonnumerictableoperations` 因 `QFINDTESTDATA` 夹具查找暂留独立，本批不扩大 blast radius。

## 合并资格

- 测试类名唯一：`TestPythonGeneratedOperations`、`TestPythonGeneratedOutputs`、`TestPythonTableOutputOperations`。
- helper 均在类内、函数局部或 anonymous namespace；合并编译未发现跨 TU 符号冲突。
- 入选 3 项无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖、target compile definitions、perf/RUN_SERIAL 属性或自定义 main。
- 迁移后仅修正 `fixtures` 相对包含层级，语义不变；入口宏改为 `PALEO_QTEST_GUILESS_MAIN`，独立编译语义由该宏回退保持。
- 原独立注册全部移除：3 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 3 条独立 `add_paleo_test` 移除、恰 3 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**558 → 555**；模块子目录测试源：**172 → 175**。
- 编译单元形状：3 个独立 exe 的 6 个 test/moc TU → 1 个 runner 的 6 个 TU
  （3 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**3 → 1**。
- Linux 本地 runner 二进制：166,409,712 bytes。该值偏大是 paleo_workflow 静态闭包的现状成本；
  未伪造 before 体积对照——迁移前 3 个独立 exe 未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`618798dc`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_python_generated_ops_batch -j8` rc=0。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：3 项合计 **23 passed / 0 failed / 0 skipped**。

| 逻辑测试 | 结果 |
|---|---|
| `tst_pythongeneratedoperations` | 9 passed / 0 failed / 0 skipped |
| `tst_pythongeneratedoutputs` | 7 passed / 0 failed / 0 skipped |
| `tst_pythontableoutputoperations` | 7 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；未迁移或重验保留独立的 `tst_pythonnumerictableoperations`。本批只重组织既有测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
