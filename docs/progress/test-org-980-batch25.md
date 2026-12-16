# #980 第二十五批：dataops workflow 测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch25`
基线：`origin/master` `70f096ed`（#1332 合入后）

## 范围

迁移 2 个 dataops 命令/回执 workflow QTest 到 `tests/workflow/`，新建 `tst_dataops_workflow_batch`：

- `tst_dataops_commands`
- `tst_dataops_receipts`

逻辑测试仍逐项一个进程。

## 合并资格

- 测试类名唯一：`TestDataOpsCommands`、`TestDataOpsReceipts`。
- helper 均在类内、函数局部或 anonymous namespace；合并编译未发现跨 TU 符号冲突。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖，无 target compile definitions、perf/RUN_SERIAL 属性或自定义 main。
- UI receipt 交互测试不进本批。
- 原独立注册全部移除：2 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 2 条独立 `add_paleo_test` 移除、恰 2 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**590 → 588**；模块子目录测试源：**140 → 142**。
- 独立测试链接 edge：**2 → 1**。两项各自是较大的 workflow/store 静态闭包，本批收益主要是消除重复链接；runner 基础设施 TU 数在 ledger 中不虚报节省。
- Linux 本地 runner 二进制：17,708,120 bytes。未伪造 before 体积对照——迁移前 2 个独立 exe
  未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`3d8ff544`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_dataops_workflow_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_dataops_workflow_batch` 未注册，2 个逻辑测试均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：2 项合计 **25 passed / 0 failed / 0 skipped**。

| 逻辑测试 | 结果 |
|---|---|
| `tst_dataops_commands` | 12 passed / 0 failed / 0 skipped |
| `tst_dataops_receipts` | 13 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；本批只重组织既有测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
