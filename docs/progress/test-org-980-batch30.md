# #980 第三十批：agent 会话/能力编排 workflow 测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch30`
基线：`origin/master` `53222865`（#1339 合入后；#1338 已恢复稳定 master）

## 范围

迁移 7 个 agent 会话/能力编排 workflow QTest 到 `tests/workflow/`，新建 `tst_agent_workflow_batch`：

- `tst_g2_piterminal`
- `tst_g5_conversation_projection`
- `tst_geostat_atom_contract`
- `tst_chatinvocationbinding`
- `tst_pichatbridge`
- `tst_pigeneratedoperations`
- `tst_evidenceruntime`

逻辑测试仍逐项一个进程。

## 合并资格

- 测试类名唯一：`TestG2PiTerminal`、`TestG5ConversationProjection`、`GeostatAtomContractTests`、`TestChatInvocationBinding`、`TestPiChatBridge`、`TestPiGeneratedOperations`、`TestEvidenceRuntime`。
- helper 均在类内、函数局部或 anonymous namespace；两个 fake model helper 虽同名但分别位于各自 TU 的 anonymous namespace，合并编译未发现跨 TU 符号冲突。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖、target compile definitions、perf/RUN_SERIAL 属性或自定义 main。
- 迁移后仅修正 `../src` 与 `fixtures` 两类相对包含层级，语义不变；`tst_pigeneratedoperations` 的 Windows registry hive 属性仍按同名逻辑 ctest 原样保留。
- 原独立注册全部移除：7 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 7 条独立 `add_paleo_test` 移除、恰 7 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**569 → 562**；模块子目录测试源：**161 → 168**。
- 编译单元形状：7 个独立 exe 的 14 个 test/moc TU → 1 个 runner 的 10 个 TU
  （7 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**7 → 1**。
- Linux 本地 runner 二进制：166,658,112 bytes。该值偏大是 paleo_workflow 静态闭包的现状成本；
  未伪造 before 体积对照——迁移前 7 个独立 exe 未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`60eb5283`（修复后 master 上 rebase 的 ledger 提交；rebase 仅解决 `extra-capability-host.cmake` 中模块化遗留注释冲突，保留稳定 master 的 `paleo_workflow` 源归属并移除独立测试注册）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_agent_workflow_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_agent_workflow_batch` 未注册，7 个逻辑测试均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：7 项合计 **91 passed / 0 failed / 0 skipped**。

| 逻辑测试 | 结果 |
|---|---|
| `tst_g2_piterminal` | 15 passed / 0 failed / 0 skipped |
| `tst_g5_conversation_projection` | 17 passed / 0 failed / 0 skipped |
| `tst_geostat_atom_contract` | 14 passed / 0 failed / 0 skipped |
| `tst_chatinvocationbinding` | 8 passed / 0 failed / 0 skipped |
| `tst_pichatbridge` | 29 passed / 0 failed / 0 skipped |
| `tst_pigeneratedoperations` | 5 passed / 0 failed / 0 skipped |
| `tst_evidenceruntime` | 3 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；本批只重组织既有测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
