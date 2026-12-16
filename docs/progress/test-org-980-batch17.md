# #980 第十七批：属性建模数值核测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch17`
基线：`origin/master` `c25f0522`（#1324 合入后）

## 范围

迁移 5 个 stratgrid 属性建模纯数值核 QTest 到 `tests/algorithms/`，新建 `tst_property_algorithms_batch`：

- `tst_stratgrid`
- `tst_propfill`
- `tst_faultoffset`
- `tst_sgsfill`
- `tst_objectmodel`

`tst_stratgrid` / `tst_propfill` 保持 `GUILESS` 形态，其余 3 项保持 `QTEST_MAIN` 形态。逻辑测试仍逐项一个进程。

## 合并资格

- 测试类名唯一：`TestStratGrid`、`TestPropFill`、`FaultOffsetTests`、`SgsFillTests`、`ObjectModelTests`。
- helper 均在类内、函数局部或 anonymous namespace；无跨 TU 符号共用需求。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖，无 target compile definitions、perf/RUN_SERIAL 属性或自定义 main。
- `tst_upscale` 因 fixture/link 集含 `paleo_io` 不进本批；workflow/perf 项不进本批。
- 原独立注册全部在 `extra-property-modeling.cmake` 移除；5 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 5 条独立 `add_paleo_test` 移除、恰 5 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**631 → 626**；模块子目录测试源：**99 → 104**。
- 编译单元形状：5 个独立 exe 的 10 个 test/moc TU → 1 个 runner 的 8 个 TU
  （5 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**5 → 1**。
- Linux 本地 runner 二进制：5,222,104 bytes。未伪造 before 体积对照——迁移前 5 个独立 exe
  未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`a0499a15`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_property_algorithms_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_property_algorithms_batch` 未注册，5 个逻辑测试均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：5 项合计 **52 passed / 0 failed / 0 skipped**。

| 逻辑测试 | 结果 |
|---|---|
| `tst_stratgrid` | 10 passed / 0 failed / 0 skipped |
| `tst_propfill` | 16 passed / 0 failed / 0 skipped |
| `tst_faultoffset` | 8 passed / 0 failed / 0 skipped |
| `tst_sgsfill` | 10 passed / 0 failed / 0 skipped |
| `tst_objectmodel` | 8 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；本批只重组织既有测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
