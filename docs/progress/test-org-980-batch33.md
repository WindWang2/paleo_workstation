# #980 第三十三批：算法产物/适配器 workflow 测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch33`
基线：`origin/master` `57d50d44`（#1342 合入后）

## 范围

迁移 3 个算法产物/适配器 workflow QTest 到 `tests/workflow/`，新建 `tst_algorithm_workflow_batch`：

- `tst_algorithm_output_set`
- `tst_artifact_version_capability`
- `tst_algorithm_adapters`

逻辑测试仍逐项一个进程。

## 合并资格

- 测试类名唯一：`AlgorithmOutputSetTests`、`ArtifactVersionCapabilityTests`、`AlgorithmAdapterTests`。
- helper 均在类内、函数局部或 anonymous namespace；合并编译未发现跨 TU 符号冲突。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖、target compile definitions、perf/RUN_SERIAL 属性或自定义 main。
- 迁移后仅修正 `../src` 相对包含层级，语义不变；入口宏改为 `PALEO_QTEST_*`，独立编译语义由该宏回退保持。
- 原独立注册全部移除：3 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 3 条独立 `add_paleo_test` 移除、恰 3 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**555 → 552**；模块子目录测试源：**175 → 178**。
- 编译单元形状：3 个独立 exe 的 6 个 test/moc TU → 1 个 runner 的 6 个 TU
  （3 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**3 → 1**。
- Linux 本地 runner 二进制：162,543,144 bytes。该值偏大是 paleo_workflow 静态闭包的现状成本；
  未伪造 before 体积对照——迁移前 3 个独立 exe 未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`57908827`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_algorithm_workflow_batch -j8` rc=0。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：3 项合计 **39 passed / 0 failed / 0 skipped**。

| 逻辑测试 | 结果 |
|---|---|
| `tst_algorithm_output_set` | 15 passed / 0 failed / 0 skipped |
| `tst_artifact_version_capability` | 9 passed / 0 failed / 0 skipped |
| `tst_algorithm_adapters` | 15 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；本批只重组织既有测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
