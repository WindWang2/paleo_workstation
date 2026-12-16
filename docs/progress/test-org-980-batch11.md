# #980 第十一批：LAS/DLIS/LIS 格式测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch11`
基线：`origin/master` `b9f108cd`（#1318 合入后）

## 范围

迁移 4 个井日志格式 QTest 到 `tests/io/`，新增 `tst_welllog_format_batch`：

- `tst_las`
- `tst_dlisparser`
- `tst_lisparser`
- `tst_io_laswriter`

`MODULE io_parse` 与原 ctest label 保持一致；`tst_las`/`tst_dlisparser`/`tst_lisparser` 保持 `QTEST_MAIN` 形态，`tst_io_laswriter` 保持 `GUILESS` 形态。逻辑测试仍逐项一个进程。

## 合并资格与 ODR 修正

- 测试类名唯一：`TestLas`、`TestDlisParser`、`TestLisParser`、`TestIoLasWriter`。
- fixture 均写入 `QTemporaryDir`；无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖。
- `tst_dlisparser` / `tst_lisparser` 共用 `tests/welllogfixturewriters.h`。该头把 namespace 级函数直接定义在 header 中，独立 exe 时代不发生碰撞；合并进同一 runner 会构成多重定义。本批把 47 个 header-only 定义统一补 `inline`（仅链接属性，无行为变化），并保留独立消费方回归。
- 原独立注册全部移除：3 处在 `cmake/paleo-tests.cmake`，1 处在 `cmake/extra-test-deepening.cmake`；4 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 4 条独立 `add_paleo_test` 移除、恰 4 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**661 → 657**；模块子目录测试源：**69 → 73**。
- 编译单元形状：4 个独立 exe 的 8 个 test/moc TU → 1 个 runner 的 7 个 TU
  （4 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**4 → 1**。
- Linux 本地 runner 二进制：4,750,464 bytes。未伪造 before 体积对照——迁移前 4 个独立 exe
  未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`1971cd1d`（rebase 后最终实现提交；ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_welllog_format_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_welllog_format_batch` 未注册，4 个逻辑测试均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：

| 逻辑测试 | 结果 |
|---|---|
| `tst_las` | 28 passed / 0 failed / 0 skipped |
| `tst_dlisparser` | 25 passed / 0 failed / 0 skipped |
| `tst_lisparser` | 23 passed / 0 failed / 0 skipped |
| `tst_io_laswriter` | 9 passed / 0 failed / 0 skipped |

合计 **85 passed / 0 failed / 0 skipped**。

- header fixture 独立消费方回归：`tst_welllog_multiformat` 编译 rc=0，测试 **8 passed / 0 failed / 0 skipped**。

## 未覆盖

未编译/运行同样包含 fixture header 的 `tst_import`、`tst_projectsetup` 全量套件；`inline` 只改链接属性且 `tst_welllog_multiformat` 已覆盖独立消费链。未跑全量 ctest；本批不修改生产代码、fixture 生成值、断言或测试选择。未等待、查询或重跑托管 CI。
