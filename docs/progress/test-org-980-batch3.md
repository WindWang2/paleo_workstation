# #980 第三批：singlefactor/algorithms 测试模块化与合并 QTest runner

日期：2026-12-13
分支：`codex/issue-980-batch3`（第三批）

## 范围

第三批只动 8 个同质 singlefactor/algorithms 小 QTest：

- `tst_singlefactor_variogram_barrier`
- `tst_singlefactor_cartographicsmooth`
- `tst_singlefactor_samples`
- `tst_singlefactor_structural_unit`
- `tst_singlefactor_buffer`
- `tst_singlefactor_avoidance`
- `tst_singlefactor_faultpath`
- `tst_singlefactor_regional`

它们原来都是 `add_paleo_test(<name> LIBS paleo_algorithms)`，各自静态链接一份相同的
`paleo_algorithms` 闭包。第三批把源码迁到 `tests/algorithms/`，改用一个
`tst_singlefactor_algorithms_batch` runner 链接生产库闭包；ctest 仍逐项注册同名测试，且
**一个进程一次只运行一个逻辑测试类**。没有删除测试、删除断言或扩大基线，也没有
改生产代码。

## 结构改动

- `cmake/paleo-tests.cmake` 新增
  `add_paleo_test_batch(tst_singlefactor_algorithms_batch MODULE algorithms LIBS paleo_algorithms ...)`：
  8 个逻辑测试名逐项保留，runner 本身不注册为 ctest。
- 旧的 8 条独立注册从 `cmake/paleo-tests.cmake`、
  `cmake/extra-test-deepening.cmake` 与 `cmake/extra-sf-kriging.cmake` 移除；原位只留
  注释指向集中登记处。`tst_singlefactor_samples` 的独立注册位于
  `tst_singlefactor_contract` 附近，不在前四条连续登记块内；configure 首轮以
  「test NAME already exists」抓出该漏删项后已补齐，最终 CMake 无重复注册。
- 8 个测试源迁到 `tests/algorithms/`（对应被测生产目录 `src/algorithms`）。迁移后新增
  `../support/paleo_qtest_batch.h`；`tst_singlefactor_cartographicsmooth` 与
  `tst_singlefactor_structural_unit` 的 `../src/algorithms/...` include 调整为
  `../../src/algorithms/...`，其余测试使用的 `algorithms/singlefactor/...` include 不受
  目录迁移影响。
- 测试入口改为同形 `PALEO_QTEST_*` 宏。`tst_singlefactor_cartographicsmooth` 与
  `tst_singlefactor_structural_unit` 保持原来的 GUILESS application 形态，其余 6 个保持
  `QTEST_MAIN` 同等的 application 形态；非 batch 编译时宏仍回退原 Qt 单测入口。
- `MODULE algorithms` 与 `tests/test-modules.json` 的现有 owner/label 口径一致，
  因此本批不需要手工改 `tests/test-modules.json`。`tests/algorithms/` 是源码镜像目录，
  不是新造一个与 `paleo_algorithms` 分歧的测试 owner。
- 实现 diff（不含本记录文档）为 11 文件、+49/−18；8 个迁移文件 rename 相似度 95%–98%。

## 合并资格审计

选定理由：8 个测试同属 singlefactor 数值核/算法面，原链接集都精确为
`paleo_algorithms`，单个体积小且数量与前两批相同，能用同一口径量化收益。

排除项：

- `tst_singlefactor_parity` 与 `tst_singlefactor_parity_completion`：用 `__FILE__`
  定位 `tests/fixtures/singlefactor/*.json`，迁移目录会改变路径语义，需单独处理；
- `tst_singlefactor_perf`：perf/RUN_SERIAL/TIMEOUT 场景，不进普通小测试 batch；
- `tst_singlefactor_kernel`、`corridor`、`partition`、`kriging`、`acquisition` 等：
  单个 TU/链接体积更大或依赖面更宽，留后续批次单独审计；
- `tst_singlefactor_contours`、`fieldcontours`、`contourbudget`、`guilatency`、
  `faults`、`asynccontour`、`structural` 等：链接集不是精确 `paleo_algorithms`，
  并入会把额外 qgis/services/workflow 闭包拉进 runner；
- mapping 系、`tst_wellattachmentops`、`tst_factorworkflow`、`tst_geostat_workflow`、
  `tst_shell_projectlifecycle`、`tst_appcontext_drain`、`tst_workflow_registration`：
  按并行任务纪律硬排除，且多数不属于本批精确链接集。

迁移前/后逐项审计结果：

- QObject 测试类名唯一：`SingleFactorVariogramBarrierTests`、
  `TestSingleFactorCartographicSmooth`、`SingleFactorSampleTests`、
  `TestSingleFactorStructuralUnit`、`SingleFactorBufferTests`、`SingleFactorAvoidanceTests`、
  `SingleFactorFaultPathTests`、`SingleFactorRegionalTests`。
- helper 均在 anonymous namespace、类/函数局部或名称唯一；未发现跨编译单元同名非 static
  helper。runner 链接成功也验证无强外部符号冲突。
- 没有 `QFINDTESTDATA` / `__FILE__` 数据夹具解析，没有依赖
  `applicationFilePath()` / `applicationDirPath()` / `argv[0]` 精确 exe 路径。
- 含 application 的入口仍按 batch 基础设施在 app 创建前把 `applicationName` 恢复为
  逻辑测试名；沙箱、输出文件与 QTest 参数语义不变。

## 对账与测量

### CTest 与模块清单

- 迁移前 CTest 总数 **793**；迁移后同基线 CTest 总数 **793**。rebase 到
  `2d9e4e32` 后 CTest 总数仍为 **793**（#1027 批3未改变注册数）。8 个逻辑测试名一个不少，
  `tst_singlefactor_algorithms_batch` 自身不注册为 ctest。
- 8 个迁移测试的 `LABELS=[algorithms]`、`ENVIRONMENT`、`TIMEOUT=300` 与
  `WORKING_DIRECTORY` 逐项不变；命令形只从独立 exe 变为
  `tst_singlefactor_algorithms_batch.exe <逻辑测试名> -o <原输出路径>,txt`。
  before/after JSON 对账 `property_diffs=[]`、8/8 `command_shape OK`。
- `tools/check_test_modules.py --check`：**35 个模块 / 710 个逻辑测试**，
  清单一致且归属唯一。G2 链接政策同样按 710 个逻辑测试展开统计，新增重链为 0。
- `tools/check_test_manifest.py --build build`：registered=**793** ≥ floor 690
  （超出下限 +103），perf=35。

### 体积与 ninja 时间

同一 Windows/MSVC 2022/Ninja/RelWithDebInfo/OSGeo4W Qt 6.11.3 机器、同一 `-j4` 口径。为避免整树并发
噪声与增量 PDB 追加污染，前后都先删除目标自身的 test object、exe、PDB、ILK，再只重建
这些测试目标，并取 `.ninja_log` 中每个输出的最新 edge 求和（串行成本口径，不是
wall-clock）。before 是 8 个独立测试 exe，after 是一个 batch runner。主表采用迁移前后
同一 pre-rebase 基线（`c081efd9`）的受控测量；rebase 后最终 runner 复查值另列，避免把
master 前移混入结构收益判断。

| 指标 | before（8 个 exe） | after（1 个 batch runner） | 变化 |
|---|---:|---:|---:|
| compile serial ms | 153,536 | 84,036 | **−45.3%** |
| link serial ms | 17,266 | 1,643 | **−90.5%** |
| compile+link serial ms | 170,802 | 85,679 | **−49.8%** |
| exe+PDB bytes | 111,222,272（106.07 MiB） | 23,849,472（22.74 MiB） | **−78.6%** |
| exe+PDB+ILK bytes | 144,396,816（137.71 MiB） | 34,909,040（33.29 MiB） | **−75.8%** |

拆分看，exe 合计 4.39→1.35 MiB、PDB 合计 101.68→21.39 MiB、ILK 合计
31.64→10.55 MiB；PDB/ILK 是去重收益主体。受控 `.ninja_log` 同一次 `-j4` 重建内
24/12 个目标 edge 的首尾跨度为 42.88 s→24.36 s（−43.2%），但该 span 与 compile serial
都受本机其他 worktree 编译负载影响；before 的两条测试 TU compile edge 有明显离群高值。
因此本批最可靠的收益口径仍是**链接次数 8→1 的串行链接成本**（−90.5%）与
exe/PDB/ILK 体积去重，不把 compile 差值全部解释为结构收益。结构上 compile TU 也从
16 个（8 个测试 + 8 个独立 autogen moc）降为 11 个（8 个测试 + runner/registry +
1 个聚合 moc），方向正确，但幅度应以无负载机器复测为准。

rebase 到 `2d9e4e32`（#1027 批3）后，对最终 runner 再按同一「删 object/exe/PDB/ILK 后
只重建 runner」流程复查：12/12 个受测 object/link edge 全部命中 `.ninja_log` 本回合，
compile serial 165,598 ms、link serial 2,555 ms、compile+link 168,153 ms；runner exe
1,415,680 bytes（1.35 MiB）、PDB 22,466,560 bytes（21.43 MiB）、ILK 11,059,568 bytes
（10.55 MiB），exe+PDB 23,882,240 bytes（22.78 MiB）、exe+PDB+ILK 34,941,808 bytes
（33.32 MiB）。该复查时本机其他 worktree 构建负载更高，compile/link 时长噪声明显
（例如同一批测试 TU compile serial 反而高于 pre-rebase 测量）；因此上表变化率仍以
pre-rebase 同基线受控测量为准。体积是同一输入对象重写产物，受 wall-clock 噪声影响小，
可与主表相互印证：最终 exe+PDB / exe+PDB+ILK 相对 before 分别下降 **78.5% / 75.8%**。

### 实跑

构建验证（MSVC 2022/Ninja/RelWithDebInfo）：

- 迁移后 pre-rebase configure rc 0（configure 10.5 s / generate 47.4 s）；随后
  `tst_singlefactor_algorithms_batch` 目标首轮构建 **16/16，rc 0**，无符号冲突、
  moc/include 或 batch 宏错误。
- rebase 到 `2d9e4e32` 后重新 configure rc 0（configure 29.3 s / generate 59.2 s）；
  最终 runner 受控重建（删除自身 object/exe/PDB/ILK 后只构建该目标）**16/16，rc 0**，
  其中 12 个 object/link edge 纳入测量。
- 该 worktree 之前因 MSVC dependency-prefix 修复被 clean，全量构建尚有约 3930 个
  与本批无关的既有缓存 edge；为避免在本机其他 worktree 编译并发下进行小时级
  全量缓存重建，一次 pre-rebase `paleo-dev.ps1 build` 在 configure 绿后于 208/3930
  手动停止，**不作为本批验收证据**。本批验收编译面以上述受影响 runner 目标的完整构建
  与下方测试/源码闸门为准。

rebase 后最终分组 ctest（正确 OSGeo4W/QGIS/Qt DLL 环境，`paleo-dev.ps1 test`，精确 regex）
**8/8 通过，rc 0**，总耗时 6.87 s（algorithms label time 6.66 s*proc）：

| ctest | 结果 | 秒 | QTest totals |
|---|---:|---:|---|
| `tst_singlefactor_variogram_barrier` | PASS | 1.41 | 4 passed / 0 failed / 0 skipped |
| `tst_singlefactor_cartographicsmooth` | PASS | 0.62 | 10 passed / 0 failed / 0 skipped |
| `tst_singlefactor_samples` | PASS | 0.80 | 6 passed / 0 failed / 0 skipped |
| `tst_singlefactor_structural_unit` | PASS | 0.78 | 8 passed / 0 failed / 0 skipped |
| `tst_singlefactor_buffer` | PASS | 0.81 | 6 passed / 0 failed / 0 skipped |
| `tst_singlefactor_avoidance` | PASS | 0.71 | 7 passed / 0 failed / 0 skipped |
| `tst_singlefactor_faultpath` | PASS | 0.71 | 9 passed / 0 failed / 0 skipped |
| `tst_singlefactor_regional` | PASS | 0.81 | 7 passed / 0 failed / 0 skipped |

迁移前同一分组 ctest 为 8/8 通过、6.65 s；after 6.87 s 只作为无回归证据，
不把运行墙钟差当收益指标（本机并行负载有噪声）。

runner 行为（rebase 后最终二进制，`build/batch3-runner-probe-postrebase.txt`）：

- 无参数与 `--list`：列出 8 个逻辑测试，exit 0；
- 未知名 `no_such_test`：exit 2，并列出可用测试；
- `tst_singlefactor_samples -functions`：只列该逻辑测试的 4 个测试函数，exit 0；
- `tst_singlefactor_samples nonsense`：exit 1，并保持 QTest unknown test function 语义；
- `tst_singlefactor_samples -o batch3-runner-qtest-output.txt,txt`：exit 0，生成该逻辑测试
  QTest 文本报告（6 passed / 0 failed / 0 skipped）。

## Source gates 与拓扑闸

rebase 到 `origin/master`（`2d9e4e32`，#1027 批3）后的最终提交上已重跑；除特别说明外均 rc 0：

- `python tools/check_file_budget.py --strict`：323 项，baseline 323，新增 0；
- `python tools/check_layering.py --strict`：无层违规；paleo-data-include 92/92，新增 0；
- `python tools/check_layering.py --qgs-audit --strict`：131/131，新增 0；
- `python tools/check_layering.py --transitive --strict --qgis-include vendor/osgeo4w/apps/qgis/include`：
  QGIS 头目录定位成功；功能层 QtWidgets 0、视图层记录 4、重头出闸黄牌 45
  （33 个重头 × 36 个受染 TU），不超基线；
- `python tools/check_qgis_spread.py`：168/168，新增 0；
- `python tools/check_module_sources.py --check`：40 模块 / 1368 模块源；
- `python tools/check_test_modules.py --check`：35 模块 / 710 逻辑测试；
- `python tools/check_test_link_policy.py`：G2 baseline `2d9e4e32a36d`，新增重链 0；
- `python tools/check_env_redset.py --validate`：14 项，3 个例外；
- `python tools/check_docs_drift.py`：三项检查绿；
- `python tools/check_test_manifest.py --build build`：registered=793；
- `python tools/check_i18n.py`、`check_ts_stale.py`、`sync_en_ts_skeleton.py --check`：
  zh=en=13075，缺译 0；
- `python tools/check_ui_target_sources.py`：G1 新增/改挂 ui 源 0；
- `python tools/check_layering.py --link-audit`：无环、跨模块 include 均有显式链接边；
- `cmake -P cmake/verify-cpp-mainline.cmake` 与 selftest：OK / 13/13；
- extra manifest selftest：5/5；
- `git diff --check origin/master...HEAD`：干净。

注：第一轮曾按 `QGIS_PREFIX=<.../apps/qgis>` 环境变量跑 `--transitive`，但 OSGeo4W
的 include 布局是 `apps/qgis/include/qgs*.h`，不是 Debian 式 `include/qgis/`；该轮
输出明确提示「QGIS 头目录未定位」，只作为降级提示保留。最终验收采用上面显式
`--qgis-include vendor/osgeo4w/apps/qgis/include` 的全量口径。

## 已知边界

- 第三批仍只迁移 singlefactor/algorithms 族 8 个测试，不试图一次迁移 700+ 扁平测试；
  `tests/algorithms/` 是后续同族迁移的落点。
- 合并 runner 解决「同模块小测试重复链接同一闭包」的结构成本，不改变
  `paleo_ui` / `paleo_core` 重库测试的链接政策；G2 仍按逻辑测试逐项归因。
- 本批未采用共享库化生产模块；那属于更大构建语义变化，需要单独评估。
- 未跑完整 700+ 测试套件；Linux/macOS 未本地验证。全量 Windows build 因该 worktree
  先前被 dependency-prefix 修复 clean、缓存缺 3930 个 edge，未在本机并发负载下完成；
  受影响 runner target、8/8 逻辑测试与源码闸门均已按上节验证。
