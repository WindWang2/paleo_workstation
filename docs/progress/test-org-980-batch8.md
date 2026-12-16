# #980 第八批：stratigraphy service reference wrapper 模块化与合并 QTest runner

日期：2026-12-16
分支：`codex/issue-980-batch8`
基线：`origin/master` `e181bb75`（#1312 合入后）

## 范围

第八批只动 4 个纯数值/文档契约的 Data_service stratigraphy vendor QTest wrapper：

- `tst_stratigraphy_core`
- `tst_stratigraphy_workflow`
- `tst_stratigraphy_endpoint_extrapolation`
- `tst_stratigraphy_template_guidance`

它们原来都是 `add_paleo_test(<name> LIBS Paleo::paleo_stratigraphy_service Qt6::Core)`，
各自静态链接一份相同闭包。本批把 wrapper 迁到 `tests/stratigraphy_service/`，改用一个
`tst_stratigraphy_service_batch` runner 链接闭包；ctest 仍逐项注册同名测试，且
**一个进程一次只运行一个逻辑测试类**。没有删除测试、删除断言或扩大基线。

## 结构改动

- `cmake/paleo-tests.cmake` 新增
  `add_paleo_test_batch(tst_stratigraphy_service_batch MODULE stratigraphy_service
  LIBS Paleo::paleo_stratigraphy_service Qt6::Core ...)`；4 个逻辑测试名逐项保留，
  runner 本身不注册为 ctest。
- 原 4 条独立注册从 `cmake/extra-data-service.cmake` 移除；原位留注释指向集中登记处。
- 4 个 wrapper 源迁到 `tests/stratigraphy_service/`。入口原来均为 `QTEST_GUILESS_MAIN`，
  迁移后逐字改为同形 `PALEO_QTEST_GUILESS_MAIN`；非 batch 编译时宏仍回退原 Qt 单测入口。
- QTest 槽位名仍逐项保留为原 `zipCompatibility`；唯一必要符号改动是 QObject 类名和
  vendor `main` 改名宏（见下节）。

## 合并资格审计

- 原 4 个 wrapper 都使用同名 QObject 类 `ReferenceRegression`，也都用
  `#define main referenceChecks` 包住 vendor test。独立 exe 时代这些同名外部符号互不可见；
  同一 runner 会直接冲突。迁入后分别改为唯一类名：
  `TestStratigraphyCore`、`TestStratigraphyWorkflow`、
  `TestStratigraphyEndpointExtrapolation`、`TestStratigraphyTemplateGuidance`；
  vendor main 分别改名为 `stratigraphyCoreReferenceMain`、
  `stratigraphyWorkflowReferenceMain`、`stratigraphyEndpointReferenceMain`、
  `stratigraphyTemplateReferenceMain`。
- 4 个 vendor test 的 helper 均在各自 anonymous namespace；`nm -C --defined-only`
  对迁移后的 4 个 test object 核对，无跨 TU 同名非 static helper 或测试类符号。
- 4 件 vendor main 都是无参纯函数，不自行构造 `QCoreApplication`；无 `QFINDTESTDATA` /
  `__FILE__` / `applicationFilePath` / `applicationDirPath` / `argv[0]` / `QSettings` /
  `QStandardPaths` / `QProcess` / `qputenv` / custom runner 状态依赖。
- `tst_stratigraphy_quick_workflow`、`tst_stratigraphy_time_depth_selection`、
  `tst_stratigraphy_storage` 不进本批：它们的 vendor main 内部自行构造 `QCoreApplication`，
  放进已有 QTest application 的 runner 会改变 Qt application 所有权语义；其中 storage 还额外链
  `Qt6::Sql` 并直接 include vendor `src`。三者继续独立注册。
- 无 RUN_SERIAL/perf label，无特殊 timeout；4 项默认 timeout 均为 300。

## 对账与测量

- 迁移前后逻辑测试净 delta 为 0：恰 4 条独立 `add_paleo_test` 移除、恰 4 个同名项进 batch TESTS；
  runner 不注册为 ctest。
- `tests/` 根目录独立 `tst_*.cpp`：**676 → 672**；模块子目录测试源：**54 → 58**。
- 编译单元形状：4 个独立 exe 的 8 个 test/moc TU → 1 个 runner 的 7 个 TU
  （4 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**4 → 1**。
- Linux 本地 runner 二进制：5,691,304 bytes。未伪造 before 体积对照——迁移前 4 个独立 exe
  未在同一依赖闭包下全部构建过。
- ctest 对账（Linux configure 后）：注册总数 **815**；4 个逻辑测试名均在，
  `tst_stratigraphy_service_batch` 未注册。4 项 timeout 均为 300，label 均为
  `stratigraphy_service`，命令形均为 `tst_stratigraphy_service_batch <逻辑测试名> -o <原输出路径>,txt`。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=**815** ≥ floor 691
  （超出下限 +124），perf=35。
- `python3 tools/check_test_modules.py --check`：**38 个模块 / 729 个逻辑测试**，清单一致且归属唯一；
  与迁移前数量一致。

## 本地验证

- 本机 CachyOS/glibc 2.44、项目 deb 闭包：
  `cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 定向构建：
  `cmake --build --preset linux-dev --target tst_stratigraphy_service_batch` rc=0。
- 直接 QtTest（系统 `ctest` 不能带 vendor `LD_LIBRARY_PATH`；沿用前批沙箱直跑口径；
  并行 4 个进程，低于 `-j8` 上限）合计 **12 passed / 0 failed / 0 skipped**：
  - `tst_stratigraphy_core` 3/3 passed
  - `tst_stratigraphy_workflow` 3/3 passed
  - `tst_stratigraphy_endpoint_extrapolation` 3/3 passed
  - `tst_stratigraphy_template_guidance` 3/3 passed
- VM 源码闸门均 exit 0：`check_module_sources.py --check`、`check_test_modules.py --check`、
  `check_layering.py --strict`、`check_file_budget.py --strict`、`check_i18n.py`、
  `check_docs_drift.py`、`check_layering.py --link-audit`、
  `check_ui_target_sources.py --seismic-enforce`、`check_test_link_policy.py --level error`、
  `check_error_api.py`、`check_signal_ownership.py`。
- `git diff --check`：通过。

未覆盖：未跑全量 815 个 ctest；未跑 Windows/MSVC；3 个自建 `QCoreApplication` 的 stratigraphy vendor
测试仍按原独立入口运行，未在本批验证范围外改变。按仓库纪律未等待/查询托管 CI。
