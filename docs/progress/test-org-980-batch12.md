# #980 第十二批：轨迹/时深/地震 domain 模型测试并入既有 runner

日期：2026-12-16
分支：`codex/issue-980-batch12`
基线：`origin/master` `aa55f746`（#1319 合入后）

## 范围

迁移 6 个 domain 模型 QTest 到 `tests/domain/`，并入既有 `tst_domain_batch`：

- `tst_deviation`
- `tst_wellref`
- `tst_timedepthmodel`
- `tst_wellsection`
- `tst_sgycoordmapper`
- `tst_seismic_core`

`tst_deviation` / `tst_seismic_core` 保持 `QTEST_MAIN` 形态，`tst_wellref` / `tst_timedepthmodel` / `tst_sgycoordmapper` 保持 `GUILESS` 形态，`tst_wellsection` 保持 `APPLESS` 形态。逻辑测试仍逐项一个进程。

## 合并资格

- 测试类名唯一：`tst_deviation`、`TestWellRef`、`TimeDepthModelTests`、`TestWellSection`、`TestSgyCoordMapper`、`TestSeismicCore`。
- helper 均在类内、函数局部或 anonymous namespace；无跨 TU 符号共用需求。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖；二进制样例由测试写入 `QTemporaryDir`。
- 原独立注册全部移除：2 处在 `cmake/paleo-tests.cmake`，4 处分别在 time-depth/wellsection/well-trajectory/well-facies extra 清单；6 个同名逻辑 ctest 全部由既有 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 6 条独立 `add_paleo_test` 移除、恰 6 个同名项进既有 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**657 → 651**；模块子目录测试源：**73 → 79**。
- 17 个 domain 逻辑测试的编译形状：批前 26 个 TU（既有 runner 14 + 六独立 exe 12）→ 批后 20 个 TU（17 测试源 + runner/registry + 1 聚合 moc）；本批链接 edge 再减 **6 → 0**（只保留既有 runner 的 1 条）。
- Linux 本地扩展后 runner 二进制：10,486,680 bytes。未伪造 before 体积对照——迁移前 6 个独立 exe 未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`1801c4c9`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_domain_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_domain_batch` 未注册，17 个逻辑测试均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：17 项合计 **200 passed / 0 failed / 0 skipped**；其中本批 6 项合计 **86 passed / 0 failed / 0 skipped**。

| 本批逻辑测试 | 结果 |
|---|---|
| `tst_deviation` | 18 passed / 0 failed / 0 skipped |
| `tst_wellref` | 10 passed / 0 failed / 0 skipped |
| `tst_timedepthmodel` | 8 passed / 0 failed / 0 skipped |
| `tst_wellsection` | 28 passed / 0 failed / 0 skipped |
| `tst_sgycoordmapper` | 12 passed / 0 failed / 0 skipped |
| `tst_seismic_core` | 10 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；本批只重组织既有 domain 测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
