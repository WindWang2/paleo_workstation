# #980 第二十九批：Python 执行/环境 workflow 测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch29`
基线：`origin/master` `8c110eed`（#1336 合入后）

## 范围

迁移 4 个 Python 执行/环境 workflow QTest 到 `tests/workflow/`，新建 `tst_python_workflow_batch`：

- `tst_pythonanalysisoperations`
- `tst_pythonpreparation`
- `tst_pythonenvironment`
- `tst_pythonoperations`

逻辑测试仍逐项一个进程。`tst_pythonenv` 保持独立：其 `createVenv` 子进程对本机 loader/Python 环境敏感；本批先不扩大 blast radius。

## 合并资格

- 测试类名唯一：`PythonAnalysisOperationTests`、`TestPythonPreparation`、`TestPythonEnvironment`、`PythonOperationTests`。
- helper 均在类内、函数局部或 anonymous namespace；合并编译未发现跨 TU 符号冲突。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖、perf/RUN_SERIAL 属性或自定义 main。
- 两个模板根 compile definition（`PALEO_TEST_PYTHON_ANALYSIS_TEMPLATES`、`PALEO_AGENT_PYTHON_TEMPLATE_ROOT`）原样挂到 runner，保持消费测试的 vendor 模板判定不变。
- 原独立注册全部移除：4 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 4 条独立 `add_paleo_test` 移除、恰 4 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**573 → 569**；模块子目录测试源：**157 → 161**。
- 编译单元形状：4 个独立 exe 的 8 个 test/moc TU → 1 个 runner 的 7 个 TU
  （4 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**4 → 1**。
- Linux 本地 runner 二进制：165,511,728 bytes。该值偏大是 paleo_workflow 静态闭包的现状成本；
  未伪造 before 体积对照——迁移前 4 个独立 exe 未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`77242d4b`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_python_workflow_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_python_workflow_batch` 未注册，4 个逻辑测试及保留独立的 `tst_pythonenv` 均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：4 项合计 **76 passed / 0 failed / 0 skipped**。

| 逻辑测试 | 结果 |
|---|---|
| `tst_pythonanalysisoperations` | 15 passed / 0 failed / 0 skipped |
| `tst_pythonpreparation` | 38 passed / 0 failed / 0 skipped |
| `tst_pythonenvironment` | 6 passed / 0 failed / 0 skipped |
| `tst_pythonoperations` | 17 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；未验证保留独立的 `tst_pythonenv`（该测试在本机 vendor loader 环境下的失败为迁移前环境问题，非本批引入）。本批只重组织既有测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
