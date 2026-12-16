# #980 第七批：stratigraphy web 算法测试模块化与合并 QTest runner

日期：2026-12-16
分支：`codex/issue-980-batch7`
最终基线：`origin/master` `c5625dac`（#1309）

## 范围

第七批只动 6 个同质 stratigraphy web 数值核/golden QTest：

- `tst_stratigraphy_web_numeric`
- `tst_stratigraphy_web_cluster`
- `tst_stratigraphy_web_spatial`
- `tst_stratigraphy_web_sequence`
- `tst_stratigraphy_web_crosswell`
- `tst_stratigraphy_web_real`

它们原来都是 `add_paleo_test(<name> LIBS paleo_algorithms Paleo::paleo_stratigraphy_service Qt6::Core)`，
各自静态链接一份相同闭包。第七批把源码迁到 `tests/algorithms/`，改用一个
`tst_stratigraphy_web_algorithms_batch` runner 链接生产库闭包；ctest 仍逐项注册同名测试，且
**一个进程一次只运行一个逻辑测试类**。没有删除测试、删除断言或扩大基线。

本批还修复一个被合并链接确定性暴露的 production ODR 冲突：`crosswell.h` 与
`spatial_partition.h` 在同一 `paleo::stratigraphy_web` namespace 中定义了两个布局不同的
`SpatialWell`（前者 `{id,x,y}`，后者 `{x,y}`）。这不是测试改名问题：同一进程同时链入两类 TU 后，
类型/内联实例混淆会让 `crosswell` 的空间 MST 测试在 `std::string` 复制处确定性 SIGSEGV。
`spatial_partition` 的类型改名为 `PartitionWell`；`crosswell` 的带 id 类型与所有 workflow 消费不变。

## 结构改动

- `cmake/paleo-tests.cmake` 新增
  `add_paleo_test_batch(tst_stratigraphy_web_algorithms_batch MODULE algorithms
  LIBS paleo_algorithms Paleo::paleo_stratigraphy_service Qt6::Core ...)`；
  6 个逻辑测试名逐项保留，runner 本身不注册为 ctest。
- 原 6 条独立注册从 `cmake/extra-stratigraphy-web.cmake` 移除；原位只留注释指向集中登记处。
  `tst_stratigraphy_web_store`（`paleo_store Qt6::Sql`）、
  `tst_stratigraphy_web_adapter`（workflow stratigraphy）与
  `tst_stratigraphy_web_workflow`（workflow/services/DataService 集成）链接集与职责不同，不进本批。
- 6 个测试源迁到 `tests/algorithms/`（对应被测生产目录 `src/algorithms/stratigraphy`）。
  git rename 相似度高；实现 diff（不含本记录文档）为 10 文件、+47/−36。
- 6 个入口原来均为 `QTEST_GUILESS_MAIN`，迁移后逐字改为同形
  `PALEO_QTEST_GUILESS_MAIN`；非 batch 编译时宏仍回退原 Qt 单测入口，application 形态不变。
- 4 个 golden 测试原先各自带同一个 `PALEO_STRATIGRAPHY_WEB_GOLDEN_DIR` 编译定义；
  批次后给 runner 统一定义同一值。`tst_stratigraphy_web_real` 的 `TIMEOUT 600` 逐项保留。
- `MODULE algorithms` 与 `tests/test-modules.json` 既有 owner/label 口径一致，本批不需要手工改清单。

## 合并资格审计

- QObject 测试类名唯一：`TestStratigraphyWebNumeric`、`TestStratigraphyWebCluster`、
  `TestStratigraphyWebSpatial`、`TestStratigraphyWebSequence`、`TestStratigraphyWebCrosswell`、
  `TestStratigraphyWebReal`。
- 6 件的 helper 均在 anonymous namespace 或类/函数局部；`nm -C --defined-only` 对迁移后的
  test object 逐件核对，无跨 TU 同名非 static helper 或测试类符号。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath()` / `applicationDirPath()` /
  `argv[0]` / `QSettings` / `QStandardPaths` / `QProcess` / `qputenv` / custom main 依赖。
  `tst_stratigraphy_web_real` 只读 `PALEO_STRATIGRAPHY_WEB_REAL_*` 环境变量；未设时沿用原
  env 门控 QSKIP 语义，不作为 batch 排除项。
- `tst_stratigraphy_web_numeric/cluster/sequence/crosswell` 使用同一个 compile definition
  指向 `tests/fixtures/stratigraphy-web`；batch 后值不变。`spatial/real` 不读取该宏。
- 无 RUN_SERIAL/perf label；`real` 是唯一非默认 timeout（600s），已保留。
- 7 个 `paleo_stratigraphy_service Qt6::Core` vendor wrapper 不是本批对象：`core/workflow/
  endpoint/template` 虽为 QTest 壳，但 `quick/storage/time_depth_selection` 是自定义 main 且内部
  自行构造 `QCoreApplication`，不能安全并入 QTest runner；为该族整批改 vendor 测试入口超出本批范围。

## 合并暴露的 ODR 证据链

1. 初次 6 项合跑：5 项通过，`tst_stratigraphy_web_crosswell` 在
   `spatialMstIsDeterministic` 确定性 SIGSEGV（repeat 3/3，栈落在
   `crosswell.cpp:171` 的 `std::string` 复制）。
2. 同一源码临时改回独立 exe：8/8 通过；只含 crosswell 的 batch runner：8/8 通过。
   说明不是 QTest 宏或 batch runner 入口本身。
3. subset 对分：`crosswell + numeric/cluster/sequence/real` 均通过，
   `crosswell + spatial` 即崩溃，定位触发 TU 为 `tst_stratigraphy_web_spatial.cpp`。
4. 头文件复核确认两个不同布局的 `paleo::stratigraphy_web::SpatialWell`；
   改名 `PartitionWell` 后，全 6 项 batch 通过。该修复是 batch 正确性的前置，不是为变绿而放宽测试。

## 对账与测量

- 迁移前后逻辑测试净 delta 为 0：恰 6 条独立 `add_paleo_test` 移除、恰 6 个同名项进 batch TESTS；
  runner 不注册为 ctest。
- `tests/` 根目录独立 `tst_*.cpp`：**682 → 676**；模块子目录测试源：**48 → 54**。
- 编译单元形状：6 个独立 exe 的 12 个 test/moc TU → 1 个 runner 的 9 个 TU
  （6 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**6 → 1**。
- Linux 本地 runner 二进制：6,709,600 bytes。未伪造 before 体积对照——迁移前 6 个独立 exe
  未在同一依赖闭包下全部构建过。
- ctest 对账（Linux configure 后）：注册总数 **815**；6 个逻辑测试名均在，
  `tst_stratigraphy_web_algorithms_batch` 未注册。5 个默认 timeout 为 300，
  `tst_stratigraphy_web_real` timeout 为 600；6 项 label 均为 `algorithms`，
  命令形均为 `tst_stratigraphy_web_algorithms_batch <逻辑测试名> -o <原输出路径>,txt`。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=**815** ≥ floor 691
  （超出下限 +124），perf=35。
- `python3 tools/check_test_modules.py --check`：**38 个模块 / 729 个逻辑测试**，清单一致且归属唯一；
  与迁移前数量一致。

## 本地验证

> 验证在 rebase 前同一 `origin/master c5625dac` 基底完成；本批并行 master 未前移。

- 本机 CachyOS/glibc 2.44、项目 deb 闭包：
  `cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 定向构建：
  `cmake --build --preset linux-dev --target tst_stratigraphy_web_algorithms_batch` rc=0。
- 直接 QtTest（系统 `ctest` 不能带 vendor `LD_LIBRARY_PATH`；沿用前批沙箱直跑口径；
  并行 6 个进程，低于 `-j8` 上限）合计 **48 passed / 0 failed / 1 skipped**：
  - `tst_stratigraphy_web_numeric` 15/15 passed
  - `tst_stratigraphy_web_cluster` 10/10 passed
  - `tst_stratigraphy_web_spatial` 4/4 passed
  - `tst_stratigraphy_web_sequence` 9/9 passed
  - `tst_stratigraphy_web_crosswell` 8/8 passed
  - `tst_stratigraphy_web_real` 2 passed / 1 skipped（真实数据 env 未设，沿用原 QSKIP 语义）
- VM 源码闸门均 exit 0：`check_module_sources.py --check`、`check_test_modules.py --check`、
  `check_layering.py --strict`、`check_file_budget.py --strict`、`check_i18n.py`、
  `check_docs_drift.py`、`check_layering.py --link-audit`、
  `check_ui_target_sources.py --seismic-enforce`、`check_test_link_policy.py --level error`、
  `check_error_api.py`、`check_signal_ownership.py`。
- `git diff --check`：通过。

未覆盖：未跑全量 815 个 ctest；未跑 Windows/MSVC；`tst_stratigraphy_web_real` 的真实数据正片因 env 未设未执行。
按仓库纪律未等待/查询托管 CI。
