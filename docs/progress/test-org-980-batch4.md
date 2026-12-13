# #980 第四批：metadata/catalog store 残余测试模块化与合并 QTest runner

日期：2026-12-14
分支：`codex/issue-980-batch4`（第四批）

## 范围

第四批只动 8 个同质 metadata/catalog 持久化 QTest：

- `tst_metadata_atomicfile`
- `tst_release`
- `tst_layermanifest`
- `tst_roles`
- `tst_commitcoord`
- `tst_entityview`
- `tst_realizationset`
- `tst_faultsetstore`

它们原来都是 `add_paleo_test(<name> LIBS paleo_store)`，各自静态链接一份相同的
`paleo_store` 闭包，也是第二批 catalog/store 账本明确递延的 store 残余族。第四批把源码迁到
`tests/store/`，改用一个 `tst_metadata_store_batch` runner 链接生产库闭包；ctest 仍逐项注册同名测试，且
**一个进程一次只运行一个逻辑测试类**。没有删除测试、删除断言或扩大基线，也没有改生产代码。

## 结构改动

- `cmake/paleo-tests.cmake` 新增
  `add_paleo_test_batch(tst_metadata_store_batch MODULE store LIBS paleo_store ...)`：
  8 个逻辑测试名逐项保留，runner 本身不注册为 ctest。集中登记处在前批 batch 附近，避免继续在
  四个 extra/root 注册面分散维护同一批次。
- 旧的 8 条独立注册从 `cmake/paleo-tests.cmake`、`cmake/extra-test-deepening.cmake`、
  `cmake/extra-realization.cmake` 与 `cmake/extra-faultinterp.cmake` 移除；原位只留注释指向集中登记处。
- 8 个测试源迁到 `tests/store/`。这些测试覆盖 `src/metadata` 与少量 `src/catalog` 持久化对象，
  共同 owner/label 都是 `store`；`tests/store/` 是测试模块目录，而不是假装存在一个 `src/store` 生产目录。
- 迁移后 include 改为显式相对路径：`../src/...` → `../../src/...`，并新增
  `../support/paleo_qtest_batch.h`；没有用更宽的 include path 掩盖路径漂移。
- 测试入口改为同形 `PALEO_QTEST_*` 宏。`tst_release` 保持原来的 GUILESS application 形态，其余 7 个保持
  `QTEST_MAIN` 同等的 application 形态；非 batch 编译时宏仍回退原 Qt 单测入口。
- `MODULE store` 与 `tests/test-modules.json` 的现有 owner/label 口径一致，因此本批不需要手工改
  `tests/test-modules.json`。
- 实现 diff（不含本记录文档）为 12 文件、+68/−30；8 个迁移文件 rename 相似度 97%–99%。

## 合并资格审计

选定前先按精确链接集盘点 workflow/services/io/store 残余候选：

- workflow 侧最像样的同族候选是 document source/relation 7 件（精确链接
  `paleo_workflow Paleo::paleo_data_service Qt6::Sql`），但单源 14–37 KiB，集成面覆盖
  DataService/SQLite/多 workflow；`tst_document_relation_reader` 还直接消费
  `workflow/mappingworkflow.h`。用户纪律要求 mapping 系沉淀期一律避让，是否能把该件视作非 mapping
  需要单独裁决，本批不拿边界件冒险。其余 workflow 小测试分散在 Python operation、evidence/inversion、
  realization/surface/agent 等域，合并会把「批目标单一」变成杂烩。
- services 精确链接集虽大，但分成 seismic、python scripting、shortcut/command、welllog、runtime/task 等
  多个子族。scripting 子族含 `QProcess`/Python 环境依赖，`tst_errorhub` 有文件作用域可变时钟状态，
  `tst_errorhub_storm` 等有自定义 main；seismic 与 perf 项按避让/perf 语义不进普通批。干净同族项不足或
  进程语义风险更高。
- io 残余 `paleo_io_parse` 族初看可凑 parser/writer 小簇，但 `tst_dlisparser` 与 `tst_lisparser`
  同进 runner 会把 `tests/welllogfixturewriters.h` 中非 inline 外部函数定义重复链接（该头当前靠
  「一测试一 exe」隔离）；`tst_io_outsource*`、`tst_io_sfpkg` 使用 `__FILE__` 定位 fixtures，
  `tst_welllogtext` 使用 `QFINDTESTDATA`，`tst_io_workbook_edges` 是 #1027 批4 刚改硬排除项。剩余无冲突项
  不足 8，且 las/dlis/lis 单源 24–40 KiB。
- `paleo_store` 精确链接集剩 11 项，其中本批 8 个形成单一 metadata/catalog 持久化小簇，源码审计最干净，
  数量与前批一致，能用同一口径量化收益。

`paleo_store` 残余中明确不进本批的 3 项：

- `tst_metastore`：用 `QProcess` 加 `QCoreApplication::applicationFilePath()` 自举子进程
  （`-functions`、`holdProjectLockChild`），合并后 `applicationFilePath()` 变为 runner 路径，语义会漂移；
- `tst_agent_operation_namespace`：自定义 `int main`，不是同形 `QTEST_*` 入口；
- `tst_dataopssidecar`：虽精确链接 `paleo_store`，但测试中心是 services/jsonsidecar 行为，不属于本批
  metadata/catalog 持久化族。

迁移前/后逐项审计结果：

- QObject 测试类名唯一：`TestMetadataAtomicFile`、`TestReleaseStore`、`TestLayerManifest`、`TestRoles`、
  `TestCommitCoord`、`TestEntityView`、`RealizationSetTests`、`TestFaultSetStore`。
- helper 均在类内 private static member、anonymous namespace 或函数局部 lambda/对象内；未发现跨编译单元同名
  非 static helper。runner 链接成功也验证无强外部符号冲突。
- 没有 `QFINDTESTDATA` / `__FILE__` 数据夹具解析，没有依赖 `applicationFilePath()` /
  `applicationDirPath()` / `argv[0]` 精确 exe 路径，也没有直接 `QSettings` / `QStandardPaths` 依赖。
- `tst_release` 的固定 SQLite 连接名（`corrupt_fixture` / `corrupt_fixture2`）、`tst_layermanifest` 的
  连接泄漏检查、`tst_faultsetstore` 的 `legacy_fault_set` 都是进程内显式连接名语义。batch 仍是一进程一个逻辑
  测试类，因此这些状态不会跨逻辑测试共享；与独立 exe 语义等价。
- 含 application 的入口仍按 batch 基础设施在 app 创建前把 `applicationName` 恢复为逻辑测试名；
  `QTemporaryDir`、QTest `-o`、`-functions` 与沙箱语义不变。

## 对账与测量

### CTest 与模块清单

- 迁移前同基线 CTest 总数 **794**；迁移后 CTest 总数 **794**。8 个逻辑测试名一个不少，
  `tst_metadata_store_batch` 自身不注册为 ctest。最终 rebase 基线为 `8d828ae6`（#976 批4），注册数仍为 **794**。
- 8 个迁移测试的 `LABELS=[store]`、`ENVIRONMENT`、`TIMEOUT=300` 与 `WORKING_DIRECTORY` 逐项不变；
  命令形只从独立 exe 变为 `tst_metadata_store_batch.exe <逻辑测试名> -o <原输出路径>,txt`。
  before/after JSON 对账 `property_diffs=[]`、8/8 `command_shape OK`。
- `tools/check_test_modules.py --check`：**35 个模块 / 711 个逻辑测试**，清单一致且归属唯一。G2 链接政策同样按
  711 个逻辑测试展开统计，新增重链为 0。
- `tools/check_test_manifest.py --build build`：registered=**794** ≥ floor 690（超出下限 +104），perf=35。

### 体积与 ninja 时间

同一 Windows/MSVC 2022/Ninja/RelWithDebInfo/OSGeo4W Qt 6.11.3 机器、同一 `-j4` 口径。为避免整树并发噪声与增量
PDB 追加污染，前后都先删除目标自身的 test object、exe、PDB、ILK，再只重建这些测试目标，并取 `.ninja_log`
中每个输出的最新 edge 求和（串行成本口径，不是 wall-clock）。before 是 8 个独立测试 exe，after 是一个 batch runner。
主表采用迁移前后同一 pre-rebase 基线（`2149b772`）的受控测量；#976 批4随后前移 master，最终二进制/测试在
`8d828ae6` 上另行复查，避免把 master 前移混入结构收益判断。

| 指标 | before（8 个 exe） | after（1 个 batch runner，同基线） | 变化 |
|---|---:|---:|---:|
| compile serial ms | 169,869 | 138,163 | **−18.7%** |
| link serial ms | 44,208 | 2,762 | **−93.8%** |
| compile+link serial ms | 214,077 | 140,925 | **−34.2%** |
| exe+PDB bytes | 319,717,376（304.91 MiB） | 58,877,440（56.15 MiB） | **−81.6%** |
| exe+PDB+ILK bytes | 530,691,968（506.11 MiB） | 98,731,992（94.16 MiB） | **−81.4%** |

拆分看，exe 合计 34.37→6.56 MiB、PDB 合计 270.54→49.59 MiB、ILK 合计 201.20→38.01 MiB；PDB/ILK 是去重收益主体。
compile TU 从 16 个（8 个测试 + 8 个独立 autogen moc）降为 11 个（8 个测试 + runner/registry + 1 个聚合 moc），
链接 edge 从 8 次降为 1 次。受控 `.ninja_log` 同一次 `-j4` 重建内 24/12 个目标 edge 的首尾跨度为
54.11 s→40.25 s（−25.6%），但该 span 与 compile serial 都受本机其他 worktree 编译负载影响；本批最可靠的收益口径仍是
**链接次数 8→1 的串行链接成本**（−93.8%）与 exe/PDB/ILK 体积去重，不把 compile 差值全部解释为结构收益。

rebase 到 `8d828ae6` 后，对最终 runner 再按同一「删 object/exe/PDB/ILK 后只重建 runner」流程复查：12/12 个
object/link edge 全部命中 `.ninja_log` 本回合，compile serial 105,057 ms、link serial 1,917 ms、compile+link
106,974 ms；runner exe 6,878,720 bytes（6.56 MiB）、PDB 51,982,336 bytes（49.58 MiB）、ILK 39,854,304 bytes
（38.01 MiB），exe+PDB 58,861,056 bytes（56.13 MiB）、exe+PDB+ILK 98,715,360 bytes（94.14 MiB）。该复查的
compile/link 时长受本机负载影响，不与 pre-rebase 表直接比较；体积是同一输入对象重写产物，受 wall-clock 噪声影响小，
相对 before 分别下降 **81.6% / 81.4%**，与同基线测量相互印证。

### 实跑

构建验证（MSVC 2022/Ninja/RelWithDebInfo）：

- 迁移前 8 个独立测试目标在本机并发清理后重建完成（最后一次 targeted build 76/76，rc 0），随后受控 before 重建
  24/24 rc 0。
- 迁移后首轮 configure rc 0（configure 50.2 s / generate 77.9 s）；`tst_metadata_store_batch` 首轮构建
  **16/16，rc 0**，无符号冲突、moc/include 或 batch 宏错误。
- 同基线受控 after 重建（删除 runner 自身 object/exe/PDB/ILK 后只构建该目标）**12/12，rc 0**。
- rebase 到 `8d828ae6` 后，因该 master 提交更新了 `src/metadata/atomicfile.h`，先重建受影响 runner 闭包
  **17/17，rc 0**；随后最终受控 runner 复查重建 **12/12，rc 0**，并复跑下方 runner 探针与 8/8 ctest。
  该 worktree 之前因 MSVC dependency-prefix 修复被 clean，全量构建仍有数千个与本批无关的缓存 edge；为避免在本机其他
  worktree 编译并发下进行小时级全量缓存重建，本批验收编译面以上述受影响 runner target 的完整构建为准。

迁移前同一分组 ctest（`paleo-dev.ps1 test`，精确 regex，Windows 串行）**8/8 通过，rc 0**，总耗时 16.44 s。
rebase 后最终受控重建二进制分组 ctest **8/8 通过，rc 0**，总耗时 7.06 s（store label time 6.90 s*proc）：

| ctest | before 秒 | after/final 秒 | QTest totals（before/after 相同） |
|---|---:|---:|---|
| `tst_metadata_atomicfile` | 1.78 | 0.92 | 18 passed / 0 failed / 0 skipped |
| `tst_release` | 2.20 | 0.61 | 12 passed / 0 failed / 0 skipped |
| `tst_layermanifest` | 2.48 | 0.67 | 10 passed / 0 failed / 0 skipped |
| `tst_roles` | 1.34 | 0.47 | 9 passed / 0 failed / 0 skipped |
| `tst_commitcoord` | 1.86 | 0.98 | 13 passed / 0 failed / 0 skipped |
| `tst_entityview` | 2.56 | 1.85 | 12 passed / 0 failed / 0 skipped |
| `tst_realizationset` | 2.65 | 0.96 | 10 passed / 0 failed / 0 skipped |
| `tst_faultsetstore` | 1.31 | 0.44 | 9 passed / 0 failed / 0 skipped |

墙钟差只作无回归证据，不作为收益指标（本机并行负载有噪声）。

runner 行为（rebase 后最终受控重建二进制，`build/batch4-runner-probe-final.txt`）：

- 无参数与 `--list`：列出 8 个逻辑测试，exit 0；
- 未知名 `no_such_test`：exit 2，并列出可用测试；
- `tst_roles -functions`：只列该逻辑测试的 7 个测试函数，exit 0；
- `tst_roles nonsense`：exit 1，并保持 QTest unknown test function 语义；
- `tst_roles -o batch4-runner-qtest-output.txt,txt`：exit 0，生成该逻辑测试 QTest 文本报告
  （9 passed / 0 failed / 0 skipped；QTest totals 含 init/cleanup 计数）。

## Source gates 与拓扑闸

rebase 到 `origin/master`（`8d828ae6`，#976 批4）后的实现树上已重跑；除特别说明外均 rc 0：

- `python tools/check_file_budget.py --strict`：323 项，baseline 323，新增 0；
- `python tools/check_layering.py --strict`：无层违规；paleo-data-include 92/92，新增 0；
- `python tools/check_layering.py --qgs-audit --strict`：131/131，新增 0；
- `python tools/check_layering.py --transitive --strict --qgis-include vendor/osgeo4w/apps/qgis/include`：
  功能层 QtWidgets 0、视图层记录 4、重头出闸黄牌 45（33 个重头 × 36 个受染 TU），不超基线；
- `python tools/check_qgis_spread.py`：168/168，新增 0；
- `python tools/check_module_sources.py --check`：40 模块 / 1375 模块源，清单一致；
- `python tools/check_test_modules.py --check`：35 模块 / 711 逻辑测试；
- `python tools/check_test_link_policy.py`：G2 baseline `8d828ae61cd7`，新增重链 0；
- `python tools/check_env_redset.py --validate`：14 项，3 个例外；
- `python tools/check_docs_drift.py`：三项检查绿；
- `python tools/check_test_manifest.py --build build`：registered=794；
- `python tools/check_i18n.py`、`check_ts_stale.py`、`sync_en_ts_skeleton.py --check`：zh=en=13077，缺译 0；
- `python tools/check_ui_target_sources.py`：G1 新增/改挂 ui 源 0；
- `python tools/check_layering.py --link-audit`：无环、跨模块 include 均有显式链接边；
- `cmake -P cmake/verify-cpp-mainline.cmake` 与 selftest：OK / 13/13；
- extra manifest selftest：5/5；
- `git diff --check origin/master...HEAD`：干净。

## 已知边界

- 第四批仍只迁移 store 残余中这 8 个 metadata/catalog 持久化测试；`tst_metastore`、
  `tst_agent_operation_namespace`、`tst_dataopssidecar` 按上节原因继续独立。
- 合并 runner 解决「同模块小测试重复链接同一闭包」的结构成本，不改变 `paleo_ui` / `paleo_core`
  重库测试的链接政策；G2 仍按逻辑测试逐项归因。
- 本批未采用共享库化生产模块；那属于更大构建语义变化，需要单独评估。
- 未跑完整 700+ 测试套件；Linux/macOS 未本地验证。全量 Windows build 因该 worktree 先前被
  dependency-prefix 修复 clean、缓存缺数千个 edge，未在本机并发负载下完成；受影响 runner target、
  8/8 逻辑测试与源码闸门均已按上节验证。
