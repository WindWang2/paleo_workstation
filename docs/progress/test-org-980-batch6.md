# #980 第六批：geostat/algorithms 测试模块化与合并 QTest runner

日期：2026-12-14
分支：`codex/issue-980-batch6`（第六批）
最终基线：`origin/master` `07563150`（#1244）

## 范围

第六批只动 10 个同质 geostat 数值核 QTest：

- `tst_geostat_barrier_partition`
- `tst_geostat_cokriging`
- `tst_geostat_faultpath`
- `tst_geostat_kriging`
- `tst_geostat_linsolve`
- `tst_geostat_neighborhood`
- `tst_geostat_sgs`
- `tst_geostat_sgs3`
- `tst_geostat_variogram`
- `tst_geostat_variogram_barrier`

它们原来都是 `add_paleo_test(<name> LIBS paleo_algorithms)`，各自静态链接一份相同的
`paleo_algorithms` 闭包。第六批把源码迁到 `tests/algorithms/`，改用一个
`tst_geostat_algorithms_batch` runner 链接生产库闭包；ctest 仍逐项注册同名测试，且
**一个进程一次只运行一个逻辑测试类**。没有删除测试、删除断言或扩大基线，也没有
改生产代码。

rebase 到 `07563150` 后另有一项环境接续：上游 #1244 引入 `cmake/extra-vdb.cmake`，
要求 `vendor/Data_service` 子模块含 `Paleo::vdb_exchange`（gitlink `6913167d`）；
本 worktree 子模块检出停在旁支提交上，按 gitlink 对齐后 configure 转绿。该对齐是
rebase 后的既定环境步骤，不属于本批结构改动。

## 结构改动

- `cmake/paleo-tests.cmake` 新增
  `add_paleo_test_batch(tst_geostat_algorithms_batch MODULE algorithms LIBS paleo_algorithms ...)`：
  10 个逻辑测试名逐项保留，runner 本身不注册为 ctest。集中登记处在前五批 batch 附近。
- 旧的 10 条独立注册从 `cmake/extra-geostat.cmake`（5 条）、
  `cmake/extra-p3-geostat-inputs.cmake`（1 条）、`cmake/extra-sf-completion.cmake`（2 条）、
  `cmake/extra-test-deepening.cmake`（2 条）移除；原位只留注释指向集中登记处。
  `tst_geostat_perf` / `tst_geostat_realarea` / `tst_geostat_workflow` /
  `tst_geostat_covariate_sampling` / `tst_geostat_atom_*` 与本批无关，仍独立注册。
- 10 个测试源迁到 `tests/algorithms/`（对应被测生产目录 `src/algorithms`，与第三批
  singlefactor 同目录）；git rename 相似度 96%–99%。实现 diff（不含本记录）为 16 文件、
  +80/−31。
- 迁移后 `tst_geostat_barrier_partition` / `tst_geostat_linsolve` /
  `tst_geostat_neighborhood` 的 `../src/algorithms/...` include 调整为
  `../../src/algorithms/...`，并新增 `../support/paleo_qtest_batch.h`；其余 7 件使用
  `algorithms/...` target include 面，不受目录迁移影响。没有用更宽的 include path
  掩盖路径漂移。
- 10 个入口原来 8 个 `QTEST_MAIN` + 2 个 `QTEST_GUILESS_MAIN`（linsolve/neighborhood），
  迁移后逐字改为同形 `PALEO_QTEST_MAIN` / `PALEO_QTEST_GUILESS_MAIN`；非 batch 编译时
  宏仍回退原 Qt 单测入口，application 形态不变。
- `MODULE algorithms` 与 `tests/test-modules.json` 的现有 owner/label 口径一致
  （10 件原属 algorithms 模块），因此本批不需要手工改 `tests/test-modules.json`。
- 迁移引发的一处必需一致性同步：`tools/native-perf/CMakeLists.txt`（方向21 独立原生
  性能工程，`native-perf.yml` 专用车道）按旧路径引用 `tests/tst_geostat_<name>.cpp`
  编译 7 个 geostat 测试源；其中 6 个已迁 `tests/algorithms/`，`tst_geostat_perf`
  未进本批 batch、源仍在 `tests/` 根。改为按测试名选目录。这是迁移必需的路径同步
  （与批5 test-modules 补登同类），不是生产代码改动。独立编译形态不变：迁移源在非
  batch 编译时 `PALEO_QTEST_*` 逐字回退原 `QTEST_*` 入口，autogen moc 文件名不变。

## 合并资格审计

### 全量盘点（675 个独立 add_paleo_test 注册，按精确 LIBS 分组 + 源码扫描）

扫描口径：custom_main / QProcess / applicationFilePath / QFINDTESTDATA / `__FILE__` /
QSettings / QStandardPaths / qputenv / RUN_SERIAL / compile definitions / target_sources
额外源，逐项命中后按族裁决：

| 族（精确链接集） | 数量 | 裁决 | 理由 |
|---|---:|---|---|
| paleo_ui | 96 | 排除 | #973 批5 在制相邻（壳/面板编排显式注入重构进行中）；域横跨 notifications/ribbon/layout/dataops/petrophys/AI dialog，批5 已裁决硬凑破坏批次目标单一 |
| paleo_workflow | 79 | 排除 | 含 mapping 热区成员（mapping\*/faciesmapping 等）、inversion 系、welllog 系；残余 evidence 子族仅 4-5 件且喂 mapping 属相邻热区 |
| **paleo_algorithms geostat 子族** | **10** | **入选** | 见逐项审计表 |
| paleo_algorithms inversion 子族 | 6 | 排除 | inversion 系热区硬排除 |
| paleo_algorithms singlefactor 残余（kernel/corridor/partition/kriging/acquisition） | 5 | 递延 | 批3 明示「单 TU/链接体积更大，留后续批次单独审计」（单源 9-52 KiB）；收益口径需单独裁决 |
| paleo_algorithms 其余零散（seismicattr/dsp_fft/objectmodel 等） | ~20 | 排除 | 语义杂烩，无单一家族面 |
| paleo_services | 36 | 排除 | 批5 裁决复核成立：scripting QProcess/Python env、errorhub 文件作用域状态、storm/sequenceframework 自定义 main、seismic_engine PROJECT_FIXTURE_DIR 编译定义、seismic_index qputenv+文件态；干净同族不足 |
| paleo_qgis | 25 | 排除 | 21/25 自定义 main（QgsApplication init 前缀），结构性不合 batch 宏形态；previewmap/layerplatform 余部 mapping 相邻 |
| paleo_domain | 25 | 递延 | 大多干净但语义散布 deviation/facies/evidence/seismic/wellsection 五域以上，单族仅 3-4 件；paleo_domain 闭包小，收益不成比例；tst_test_sandbox 有 QProcess/applicationFilePath 硬排除项 |
| paleo_io | 23 | 排除 | 井表系热区（wellfileparsers 等）；segy 系 compile-def 夹具/custom_main；perf 项；残余干净件不足成族 |
| paleo_io_parse | 14 | 递延 | 批4 裁决复核成立：dlisparser/lisparser 共享 `tests/welllogfixturewriters.h` 非 inline 外部符号互撞（至多进一）；outsource/sfpkg 用 `__FILE__`；welllogtext 用 QFINDTESTDATA；workbook_edges 热区；las/dlis/lis 是 welllog io 层，petrophys 相邻沉淀期谨慎；净干净件 boundedread/import_geoaffine/io_laswriter/io_ziparchive_unit/io_sfpkg_write 仅 5 且多为 2-16 KiB 小件 |
| (umbrella) 伞式 | 17 | 排除 | ui 壳测试族热区（#973 批5 在制：tst_panels/tst_sectionlifecycle/tst_shell_\* 等） |
| paleo_workflow+paleo_ai（G/H agent 族） | 15 | 排除 | AI agent 多轨活跃区；k1 系 inversion 相邻 |
| paleo_ui_seismic | 15 | 排除 | 多起 custom_main/fixture 编译定义（seismic_3d/section 带 SEGY_FIXTURE_PATH），非单一家族可拆度低 |
| paleo_data_service Qt6::Sql | 10 | 排除 | 批5 已裁决：vendor 源自定义 main + snapshot 等 QProcess/applicationFilePath 语义漂移 |
| paleo_stratigraphy_service Qt6::Core | 7 | 递延（下批首选候选） | 族内聚度高、数量合适；但 12/05、12/08 stratigraphy web 工作流大 feature 刚落地，同域活跃；需逐源审计确认无 custom_main/状态后下批优先评估 |
| paleo_app+paleo_ai+ds+Sql（L/M agent atoms） | 12 | 排除 | AI agent 多轨活跃区；k1 inversion 相邻 |
| paleo_services_pythonruntime/pythonanalysis | 12+6 | 排除 | python 进程/QProcess 环境依赖族 |
| 其余 2-5 件小族 | — | 排除 | 数量不足或跨域杂烩 |

### 10 个入选测试逐项审计

- QObject 测试类名唯一：`GeostatBarrierPartitionTests`、`CoKrigingTests`、
  `GeostatFaultPathTests`、`GeostatKrigingTests`、`TestGeostatLinSolve`、
  `TestGeostatNeighborhood`、`GeostatSgsTests`、`GeostatSgs3Tests`、
  `GeostatVariogramTests`、`BarrierVariogramTests`。
- 跨 TU 符号：初扫发现 `makeGrid`×4、`gaussianModel`×3、`samplesPastFactorCap`×2
  同名 helper，人工逐行复核**全部位于 anonymous namespace 内**（如
  `tst_geostat_sgs3.cpp` line 15-60 `namespace { ... } // namespace`）；行级扫描确认
  10 件均无 namespace 外部自由函数；runner 链接成功（无 LNK2005）为最终硬证。
- 10 件均无 `QFINDTESTDATA` / `__FILE__` / `PROJECT_FIXTURE_DIR` /
  `applicationFilePath()` / `applicationDirPath()` / `argv[0]` / `QSettings` /
  `QStandardPaths` / `QProcess` / `qputenv` / custom main 依赖；文件作用域可变状态
  扫描为零（`tst_geostat_variogram` 初扫命中系 `static_cast` 误报，人工复核无文件态）。
- 无 RUN_SERIAL/TIMEOUT/特殊 ENVIRONMENT 属性登记（`paleo-test-labels.cmake` 仅
  `tst_geostat_perf` 挂 perf——不进族）；qskip 基线 10 件均无条目（仅
  `tst_geostat_realarea` 有条目，不进族不动它），无批5 式路径漂移同步项。
- 热区复核：非 mapping/ui壳/welllog/io井表/inversion/已五合族；最近改动 12-03/12-04
  （#1159/#1166 已落地 10+ 天）；i1-agent-geostat 工作在 workflow 层不碰核测试。
- 明确不进本批：`tst_geostat_perf`（perf 比率门 + RUN_SERIAL）、
  `tst_geostat_realarea`（链接集多 paleo_io + PALEO_REAL_PROJECT_AREA 门控）、
  `tst_geostat_workflow`（链接 paleo_workflow）、`tst_geostat_covariate_sampling`
  （链接 paleo_qgis + 自定义 main）、`tst_geostat_atom_contract/operation`
  （workflow 层 agent 原子）。

## 对账与测量

### CTest 与模块清单

- 迁移前后注册数 delta 静态核对（`git diff origin/master HEAD`）：恰 10 条独立
  `add_paleo_test(tst_geostat...)` 移除、恰 10 个 `tst_geostat` 项进 batch TESTS、
  其他注册零改动、runner 不注册为 ctest——逻辑测试净 delta 为 0。
- pre-rebase 基线（`fb757649`）after 注册总数 **799**，10 个逻辑测试名一个不少；
  rebase 到 `07563150` 后注册总数 **802**（增量 +3 来自上游 #1244 vdb 测试，
  不是本批新增）。before/after 对账：after JSON 10/10 `command_shape OK`，
  命令形只从独立 exe 变为 `tst_geostat_algorithms_batch.exe <逻辑测试名> -o <原输出路径>,txt`。
- 10 个迁移测试的 `LABELS=[algorithms]`、`ENVIRONMENT`（13 项沙箱条目，按逻辑测试名
   keyed 的独立 ctest-home）、`TIMEOUT=300` 与 `WORKING_DIRECTORY` 逐项不变——与未迁移
  的 `tst_geostat_perf` 同构对拍一致。ctest 序号迁移前后有变化属预期（注册位置从
  分散 extra 文件收拢到集中登记处），序号不是语义。
- `tools/check_test_modules.py --check`：迁移后 pre-rebase（`fb757649`）**35 个模块 /
  713 个逻辑测试**——与未迁移基线同数，本批净 delta 为 0；rebase 到 `07563150` 后最终
  **36 个模块 / 716 个逻辑测试**（+3 全为上游 #1244 vdb 测试、+1 个 vdb 模块，均由上游
  登记，本批零手工清单改动）。清单一致且归属唯一。G2 链接政策按 716 个逻辑测试展开统计，
  新增重链为 0。
- `tools/check_test_manifest.py --build build`：registered=**802** ≥ floor 690
  （超出下限 +112），perf=35。

### 体积与 ninja 时间

同一 Windows/MSVC 2022/Ninja/RelWithDebInfo/OSGeo4W Qt 6.11.3 机器。受多轨并行内存约束，
本批全程 `-j2`（前批为 `-j4`）——serial ms 求和口径与并行度无关，体积为确定性产物，
跨批比较仍成立；wall-clock span 受 -j2 影响不可与前批直接比，本批不引用。
前后都先删除目标自身的 test object、exe、PDB、ILK，再只重建这些测试目标，并取
`.ninja_log` 中每个输出的最新 edge 求和（串行成本口径，不是 wall-clock）。
before 是 10 个独立测试 exe，after 是一个 batch runner；两侧均在同一 pre-rebase
基线（`fb757649`）上受控测量，rebase 后另复查二进制与测试。

| 指标 | before（10 个 exe） | after（1 个 batch runner，同基线） | 变化 |
|---|---:|---:|---:|
| compile serial ms | 116,851 | 118,914 | **+1.8%** |
| link serial ms | 12,886 | 1,263 | **−90.2%** |
| compile+link serial ms | 129,737 | 120,177 | **−7.4%** |
| exe+PDB bytes | 91,038,720（86.82 MiB） | 23,387,136（22.30 MiB） | **−74.3%** |
| exe+PDB+ILK bytes | 115,462,808（110.11 MiB） | 33,422,544（31.87 MiB） | **−71.1%** |

拆分看，exe 合计 3.31→1.43 MiB、PDB 合计 83.52→20.87 MiB、ILK 合计 23.29→9.57 MiB；
PDB/ILK 是去重收益主体。compile TU 从 20 个（10 个测试 + 10 个独立 autogen moc）降为
13 个（10 个测试 + runner/registry + 1 个聚合 moc），链接 edge 从 10 次降为 1 次。
compile serial 基本持平（+1.8%）是预期：10 个大测试 TU 仍是同一批源，runner/registry
增加的小 TU 大致抵消独立 moc 的减少；本批不把 compile 差值解释为收益。最可靠的收益
口径是**链接次数 10→1 的串行链接成本**（−90.2%）与 exe/PDB/ILK 体积去重（少写约
64.5 MiB exe+PDB，含 ILK 少写约 78.2 MiB——每个全量构建循环都省）。收益剖面与第三批
singlefactor（同 paleo_algorithms 闭包：exe+PDB −78.6%）相互印证。

rebase 到 `07563150` 后，因该 master 带来 extra-vdb 新注册面且要求 Data_service 子模块
对齐，configure 重跑 rc 0，受影响 runner 闭包构建 **22/22，rc 0**，10/10 逻辑测试在
rebase 后二进制上复跑全绿（见下节）。

### 实跑

构建验证（MSVC 2022/Ninja/RelWithDebInfo，全程 -j2）：

- 迁移前 10 个独立测试目标受控重建 **30/30，rc 0**（每目标 测试 TU + moc + link）。
- 迁移后 `tst_geostat_algorithms_batch` 首轮构建 **18/18，rc 0**，无符号冲突（LNK2005
  缺席即跨 TU 外部符号审计的硬证）、moc/include 或 batch 宏错误。
- 同基线受控 after 重建（删除 runner 自身 object/exe/PDB/ILK 后只构建该目标）
  **14/14，rc 0**（13 compile + 1 link）。
- rebase 到 `07563150` 后 configure rc 0，runner 闭包重建 **22/22，rc 0**。
- native-perf 独立工程实证（`PALEO_DEPENDENCY_PREFIX=vendor/osgeo4w`、geostat-only）：
  configure rc 0（7 个源路径全部解析——6 个迁移件在 `tests/algorithms/`、`perf` 在
  `tests/` 根），构建 **37/37，rc 0**，ctest **7/7 通过**——迁移源在非 batch 独立
  编译形态下端到端全绿。

迁移前同一分组 ctest（`paleo-dev.ps1 test`，精确 regex，Windows 串行）**10/10 通过，
rc 0**，总耗时 13.03 s。rebase 后最终二进制分组 ctest **10/10 通过，rc 0**，总耗时
10.30 s（algorithms label time 10.05 s*proc）。QTest totals（after 终态逐件；before
同为全过零跳过——测试逻辑未改，计数不变）：

| ctest | before 秒 | after/final 秒 | QTest totals（after） |
|---|---:|---:|---|
| `tst_geostat_barrier_partition` | 1.69 | 0.61 | 12 passed / 0 failed / 0 skipped |
| `tst_geostat_cokriging` | 1.16 | 0.53 | 16 passed / 0 failed / 0 skipped |
| `tst_geostat_faultpath` | 0.57 | 0.37 | 11 passed / 0 failed / 0 skipped |
| `tst_geostat_kriging` | 1.50 | 0.38 | 18 passed / 0 failed / 0 skipped |
| `tst_geostat_linsolve` | 0.90 | 0.28 | 9 passed / 0 failed / 0 skipped |
| `tst_geostat_neighborhood` | 0.62 | 0.38 | 13 passed / 0 failed / 0 skipped |
| `tst_geostat_sgs` | 0.97 | 0.73 | 16 passed / 0 failed / 0 skipped |
| `tst_geostat_sgs3` | 3.33 | 2.34 | 12 passed / 0 failed / 0 skipped |
| `tst_geostat_variogram` | （首屏滚出，同批次全过） | 0.60 | 9 passed / 0 failed / 0 skipped |
| `tst_geostat_variogram_barrier` | 0.91 | 0.49 | 10 passed / 0 failed / 0 skipped |

墙钟差只作无回归证据，不作为收益指标；终态可能受本机多轨负载噪声影响。

runner 行为（迁移后首轮二进制，`build/batch6-runner-probe.txt`）：

- 无参数与 `--list`：列出 10 个逻辑测试，exit 0；
- 未知名 `no_such_test`：exit 2，并列出可用测试；
- `tst_geostat_kriging -functions`：只列该逻辑测试的 16 个测试函数，exit 0；
- `tst_geostat_kriging nonsense`：exit 1，并保持 QTest unknown test function 语义；
- `tst_geostat_kriging -o batch6-kriging-out.txt,txt`：exit 0，生成该逻辑测试 QTest
  文本报告（18 passed / 0 failed / 0 skipped）。

## Source gates 与拓扑闸

rebase 到 `origin/master`（`07563150`，#1244）后的实现树上已重跑；除特别说明外均 rc 0：

- `python tools/check_file_budget.py --strict`：322 项，baseline 322，新增 0；
- `python tools/check_layering.py --strict`：无层违规；paleo-data-include 92/92，新增 0；
- `python tools/check_layering.py --qgs-audit --strict`：131/131，新增 0；
- `python tools/check_layering.py --transitive --strict --qgis-include vendor/osgeo4w/apps/qgis/include`：
  功能层 QtWidgets 0、视图层记录 4、重头出闸黄牌 45（33 个重头 × 36 个受染 TU），不超基线；
- `python tools/check_qgis_spread.py`：168/168，新增 0；
- `python tools/check_module_sources.py --check`：41 模块 / 1385 模块源，清单一致；
- `python tools/check_test_modules.py --check`：36 模块 / 716 逻辑测试（增量全为上游登记）；
- `python tools/check_test_link_policy.py`：G2 baseline `0756315015ab`，新增重链 0；
- `python tools/check_env_redset.py --validate`：14 项，3 个例外；
- `python tools/check_docs_drift.py`：三项检查绿；
- `python tools/check_test_manifest.py --build build`：registered=802；
- `python tools/check_qskip_reasons.py`：113/113，新增 0、文本变化 0（10 件迁移源无
  qskip 基线条目，无批5 式路径漂移同步项）；
- `python tools/check_i18n.py`、`check_ts_stale.py`、`sync_en_ts_skeleton.py --check`：
  zh=en=13105，缺译 0；
- `python tools/check_ui_target_sources.py`：G1 新增/改挂 ui 源 0；
- `python tools/check_layering.py --link-audit`：无环、跨模块 include 均有显式链接边；
- `cmake -P cmake/verify-cpp-mainline.cmake` 与 selftest：OK / 13/13；
- extra manifest selftest：unregistered/duplicate passed；
- `git diff --check`：干净。

## 已知边界

- 第六批仍只迁移 geostat 数值核精确同链接族中这 10 个测试；`tst_geostat_perf`（perf）、
  `tst_geostat_realarea`（链接集不同 + env 门控）、`tst_geostat_workflow` /
  `tst_geostat_covariate_sampling` / `tst_geostat_atom_*`（链接集不同或自定义 main）
  继续独立。
- singlefactor 残余 5 件（kernel/corridor/partition/kriging/acquisition）与 geostat 同
  闭包且同目录，理论上可进同一 runner 进一步去重；批3 明示其单 TU 体积更大需单独审计，
  本批不混入。stratigraphy 7 件族（`Paleo::paleo_stratigraphy_service Qt6::Core`）是
  下批首选候选，需先确认同域 feature 工作沉淀并完成逐源审计。paleo_io_parse 净干净件
  仅 5 且受 fixture-writer 符号互撞与 welllog 相邻双重约束，收益边际。
- 合并 runner 解决「同模块测试重复链接同一静态闭包」的结构成本，不改变 `paleo_ui` /
  `paleo_core` 重库测试的链接政策；G2 仍按逻辑测试逐项归因。
- 本批全程 -j2（多轨内存约束），serial ms/体积口径不受影响，wall-clock 不与 -j4 前批
  直接比。未跑完整 800+ 测试套件；Linux/macOS 未本地验证；受影响 runner target、
  10/10 逻辑测试与源码闸门均已按上节验证。
- 既有红 `tst_mappingworkbench::newMapStartsContinuousPainting(sidebar-preserves-existing-view)`
  不在本批分组内；上游 #1267（本批 rebase 带入）恰是该族 oracle 修复，本批未触发也未
  试图解释该项。
