# #980 第二十二批：io 核心格式/容器测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch22`
基线：`origin/master` `3fa60567`（#1329 合入后）

## 范围

迁移 10 个 io 核心格式/容器/并发边界 QTest 到 `tests/io/`，新建 `tst_io_core_batch`：

- `tst_io_atomicwrite`
- `tst_io_pathsegment`
- `tst_io_inflight`
- `tst_sattrio`
- `tst_projectfile_safety`
- `tst_segy_endian`
- `tst_io_importrows_derivation`
- `tst_snapshot_dedup`
- `tst_shacache`
- `tst_arearules`

逻辑测试仍逐项一个进程。

## 合并资格

- 测试类名唯一：`TestIoAtomicWrite`、`TestIoPathSegment`、`TestIoInflight`、`TestSattrIo`、`TestProjectFileSafety`、`TestSegyEndian`、`TestIoImportRowsDerivation`、`TestSnapshotDedup`、`TestShaCache`、`TestAreaRules`。
- helper 均在类内、函数局部或 anonymous namespace；合并编译未发现跨 TU 符号冲突。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖，无 target compile definitions、perf/RUN_SERIAL 属性或自定义 main。
- fixture/perf/UI/编排项不进本批。
- 原独立注册全部移除：10 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 10 条独立 `add_paleo_test` 移除、恰 10 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**608 → 598**；模块子目录测试源：**122 → 132**。
- 编译单元形状：10 个独立 exe 的 20 个 test/moc TU → 1 个 runner 的 13 个 TU
  （10 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**10 → 1**。
- Linux 本地 runner 二进制：35,942,240 bytes。未伪造 before 体积对照——迁移前 10 个独立 exe
  未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`d0115b33`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_io_core_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_io_core_batch` 未注册，10 个逻辑测试均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：10 项合计 **106 passed / 0 failed / 0 skipped**。

| 逻辑测试 | 结果 |
|---|---|
| `tst_io_atomicwrite` | 7 passed / 0 failed / 0 skipped |
| `tst_io_pathsegment` | 16 passed / 0 failed / 0 skipped |
| `tst_io_inflight` | 8 passed / 0 failed / 0 skipped |
| `tst_sattrio` | 12 passed / 0 failed / 0 skipped |
| `tst_projectfile_safety` | 17 passed / 0 failed / 0 skipped |
| `tst_segy_endian` | 23 passed / 0 failed / 0 skipped |
| `tst_io_importrows_derivation` | 4 passed / 0 failed / 0 skipped |
| `tst_snapshot_dedup` | 3 passed / 0 failed / 0 skipped |
| `tst_shacache` | 5 passed / 0 failed / 0 skipped |
| `tst_arearules` | 11 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；本批只重组织既有测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
