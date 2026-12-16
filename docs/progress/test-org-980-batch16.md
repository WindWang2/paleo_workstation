# #980 第十六批：面运算/剖面轴数值核测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch16`
基线：`origin/master` `36f8bd11`（#1323 合入后）

## 范围

迁移 4 个网格化/栅格代数/面体积/剖面轴纯数值核 QTest 到 `tests/algorithms/`，新建 `tst_surface_algorithms_batch`：

- `tst_gridsolver`
- `tst_rasteralgebra`
- `tst_surfacevolumes`
- `tst_sectionaxis`

四项均保持 `QTEST_MAIN` 形态。逻辑测试仍逐项一个进程。

## 合并资格

- 测试类名唯一：`TestGridSolver`、`TestRasterAlgebra`、`TestSurfaceVolumes`、`TestSectionAxis`。
- helper 均在类内、函数局部或 anonymous namespace；无跨 TU 符号共用需求。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖，无 target compile definitions、perf/RUN_SERIAL 属性或自定义 main。
- `tst_sectionaxis` 测的是 header-only 剖面轴换算，原独立 target 本就只链 `paleo_algorithms`；workflow/QGIS 编排测试不在本批。
- 原独立注册全部移除：3 处在 `extra-surfaceops.cmake`，1 处在 `extra-seismic.cmake`；4 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 4 条独立 `add_paleo_test` 移除、恰 4 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**635 → 631**；模块子目录测试源：**95 → 99**。
- 编译单元形状：4 个独立 exe 的 8 个 test/moc TU → 1 个 runner 的 7 个 TU
  （4 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**4 → 1**。
- Linux 本地 runner 二进制：1,755,328 bytes。未伪造 before 体积对照——迁移前 4 个独立 exe
  未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`ef4b9e6b`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_surface_algorithms_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_surface_algorithms_batch` 未注册，4 个逻辑测试均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：4 项合计 **54 passed / 0 failed / 0 skipped**。

| 逻辑测试 | 结果 |
|---|---|
| `tst_gridsolver` | 27 passed / 0 failed / 0 skipped |
| `tst_rasteralgebra` | 10 passed / 0 failed / 0 skipped |
| `tst_surfacevolumes` | 12 passed / 0 failed / 0 skipped |
| `tst_sectionaxis` | 5 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；本批只重组织既有测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
