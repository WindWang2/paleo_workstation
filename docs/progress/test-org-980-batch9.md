# #980 第九批：domain 纯记录/数值测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch9`
基线：`origin/master` `b00eb76d`（#1316 合入后）

## 范围

迁移 5 个 domain 纯记录/数值 QTest：

- `tests/tst_domain.cpp` → `tests/domain/tst_domain.cpp`
- `tests/tst_domain_faciesclassification.cpp` → `tests/domain/tst_domain_faciesclassification.cpp`
- `tests/tst_domain_importrows.cpp` → `tests/domain/tst_domain_importrows.cpp`
- `tests/tst_domain_sectiontrace.cpp` → `tests/domain/tst_domain_sectiontrace.cpp`
- `tests/tst_domain_wellsitingplan.cpp` → `tests/domain/tst_domain_wellsitingplan.cpp`

新增 `tst_domain_batch`（`MODULE domain`，`LIBS paleo_domain Qt6::Core`）。`tst_domain` 保持 `APPLESS` 形态，其余 4 项保持 `GUILESS` 形态；batch 宏按逻辑测试逐个进程分派，application 形态不合并、不漂移。

## 合并资格

- 测试类名唯一：`TestDomainTypes`、`TestDomainFaciesClassification`、`TestDomainImportRows`、`TestDomainSectionTrace`、`TestDomainWellSitingPlan`。
- helper 均在类内或函数局部；无跨 TU 符号共用需求。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖。
- 原独立注册全部移除：1 处在 `cmake/paleo-tests.cmake`，4 处在 `cmake/extra-test-deepening.cmake`；5 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 5 条独立 `add_paleo_test` 移除、恰 5 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**672 → 667**；模块子目录测试源：**58 → 63**。
- 编译单元形状：5 个独立 exe 的 10 个 test/moc TU → 1 个 runner 的 8 个 TU
  （5 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**5 → 1**。
- Linux 本地 runner 二进制：1,782,656 bytes。未伪造 before 体积对照——迁移前 5 个独立 exe
  未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`a5860307`（rebase 后实现提交；ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_domain_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_domain_batch` 未注册，5 个逻辑测试均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：

| 逻辑测试 | 结果 |
|---|---|
| `tst_domain` | 12 passed / 0 failed / 0 skipped |
| `tst_domain_faciesclassification` | 9 passed / 0 failed / 0 skipped |
| `tst_domain_importrows` | 4 passed / 0 failed / 0 skipped |
| `tst_domain_sectiontrace` | 8 passed / 0 failed / 0 skipped |
| `tst_domain_wellsitingplan` | 9 passed / 0 failed / 0 skipped |

合计 **42 passed / 0 failed / 0 skipped**。

## 未覆盖

未跑全量 ctest；本批只重组织既有 domain 小测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
