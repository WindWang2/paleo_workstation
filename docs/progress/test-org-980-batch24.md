# #980 第二十四批：io 核心 runner 扩展

日期：2026-12-16
分支：`codex/issue-980-batch24`
基线：`origin/master` `2e09409b`（#1331 合入后）

## 范围

在既有 `tst_io_core_batch` 中追加 4 个 io 核心 QTest，并迁移到 `tests/io/`：

- `tst_deviation_import`
- `tst_coldstart`
- `tst_constraintevidence`
- `tst_singlefactor_store`

逻辑测试仍逐项一个进程；批次 runner 总计 14 个逻辑测试。

## 合并资格

- 测试类名唯一：`tst_deviation_import`、`ColdStartTests`、`TestConstraintEvidence`、`SingleFactorStoreTests`。
- helper 均在类内、函数局部或 anonymous namespace；合并编译未发现跨 TU 符号冲突。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖，无 target compile definitions、perf/RUN_SERIAL 属性或自定义 main。
- 原独立注册全部移除：4 个同名逻辑 ctest 全部由既有 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 4 条独立 `add_paleo_test` 移除、恰 4 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**594 → 590**；模块子目录测试源：**136 → 140**。
- 相对 #1330 后的 runner：独立 exe 链接 edge **4 → 0**（runner 已存在，本批不新增链接 edge）；独立 test/moc TU 8 个收进既有 runner。
- Linux 本地 runner 二进制：38,685,680 bytes。未伪造 before 体积对照——迁移前 4 个独立 exe
  未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`1279b97e`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_io_core_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_io_core_batch` 未注册，14 个逻辑测试均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：14 项合计 **138 passed / 0 failed / 0 skipped**。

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
| `tst_deviation_import` | 8 passed / 0 failed / 0 skipped |
| `tst_coldstart` | 3 passed / 0 failed / 0 skipped |
| `tst_constraintevidence` | 9 passed / 0 failed / 0 skipped |
| `tst_singlefactor_store` | 12 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；本批只重组织既有测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
