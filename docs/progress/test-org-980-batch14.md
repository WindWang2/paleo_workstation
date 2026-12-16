# #980 第十四批：inversion 数值核测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch14`
基线：`origin/master` `bb017377`（#1321 合入后）

## 范围

迁移 6 个 inversion 纯数值/体积/时深核 QTest 到 `tests/algorithms/`，新建 `tst_inversion_algorithms_batch`：

- `tst_inversion_volume`
- `tst_inversion_wavelet`
- `tst_inversion_lowfreq`
- `tst_inversion_bandlimit`
- `tst_inversion_sparse`
- `tst_inversion_welltd`

`tst_inversion_volume` 保持 `GUILESS` 形态，其余 5 项保持 `QTEST_MAIN` 形态。逻辑测试仍逐项一个进程。

## 合并资格

- 测试类名唯一：`TestInversionVolume`、`TestInversionWavelet`、`TestInversionLowFreq`、`TestInversionBandlimit`、`TestInversionSparse`、`TestInversionWellTd`。
- helper 均在类内、函数局部或 anonymous namespace；无跨 TU 符号共用需求。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖，无 target compile definitions、perf/RUN_SERIAL 属性或自定义 main。
- `tst_inversion_welltd` 测的是 header-only 纯数值助手，原独立 target 本就只链 `paleo_algorithms`；编排/Workflow 实例测试不在本批。
- 原独立注册全部移除：5 处在 `extra-seismic-inversion.cmake`，1 处在 `extra-test-deepening.cmake`；6 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 6 条独立 `add_paleo_test` 移除、恰 6 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**645 → 639**；模块子目录测试源：**85 → 91**。
- 编译单元形状：6 个独立 exe 的 12 个 test/moc TU → 1 个 runner 的 9 个 TU
  （6 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**6 → 1**。
- Linux 本地 runner 二进制：2,296,368 bytes。未伪造 before 体积对照——迁移前 6 个独立 exe
  未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`adcbccd5`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_inversion_algorithms_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_inversion_algorithms_batch` 未注册，6 个逻辑测试均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：6 项合计 **58 passed / 0 failed / 0 skipped**。

| 逻辑测试 | 结果 |
|---|---|
| `tst_inversion_volume` | 8 passed / 0 failed / 0 skipped |
| `tst_inversion_wavelet` | 14 passed / 0 failed / 0 skipped |
| `tst_inversion_lowfreq` | 11 passed / 0 failed / 0 skipped |
| `tst_inversion_bandlimit` | 11 passed / 0 failed / 0 skipped |
| `tst_inversion_sparse` | 9 passed / 0 failed / 0 skipped |
| `tst_inversion_welltd` | 5 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；本批只重组织既有测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
