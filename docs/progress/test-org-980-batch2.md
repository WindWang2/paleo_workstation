# #980 第二批：catalog/store 测试模块化与合并 QTest runner

日期：2026-12-13
分支：`codex/issue-980-batch2`（第二批）

## 范围

第二批只动 8 个同质 catalog/store QTest：

- `tst_catalog`
- `tst_catalog_catalogindex`
- `tst_catalog_integrity`
- `tst_catalogquery`
- `tst_catalogroles`
- `tst_catalogstore`
- `tst_datacatalog_sqlite`
- `tst_publication_receipt`

它们原来都是 `add_paleo_test(<name> LIBS paleo_store)`，各自静态链接一份相同的
`paleo_store` 闭包。第二批把源码迁到 `tests/catalog/`，改用一个
`tst_catalog_store_batch` runner 链接生产库闭包；ctest 仍逐项注册同名测试，且
**一个进程一次只运行一个逻辑测试类**。没有删除测试、删除断言或扩大基线，也没有
改生产代码。

## 结构改动

- `cmake/extra-catalog-sqlite.cmake` 新增
  `add_paleo_test_batch(tst_catalog_store_batch MODULE store LIBS paleo_store ...)`：
  8 个逻辑测试名逐项保留，runner 本身不注册为 ctest。
- 旧的 8 条独立注册从 `cmake/paleo-tests.cmake`、
  `cmake/extra-test-deepening.cmake` 与 `cmake/extra-catalog-sqlite.cmake` 移除；
  前两个文件只留注释指向集中登记处。
- 8 个测试源迁到 `tests/catalog/`（对应被测生产目录 `src/catalog`）。迁移后 include
  改为显式相对路径：`../src/...` → `../../src/...`，`perfbudget_relax.h` →
  `../perfbudget_relax.h`，并新增 `../support/paleo_qtest_batch.h`。
- 测试入口改为同形 `PALEO_QTEST_*` 宏。`tst_catalog_catalogindex` 与
  `tst_publication_receipt` 保持原来的 GUILESS application 形态，其余 6 个保持
  `QTEST_MAIN` 同等的 application 形态；非 batch 编译时宏仍回退原 Qt 单测入口。
- `MODULE store` 与 `tests/test-modules.json` 的现有 owner/label 口径一致，
  因此本批不需要手工改 `tests/test-modules.json`。`tests/catalog/` 是源码镜像目录，
  不是新造一个与 `paleo_store` 分歧的测试 owner。
- 实现 diff（不含本记录文档）为 11 文件、+63/−31；8 个迁移文件 rename 相似度 91%–99%。

## 合并资格审计

选定理由：8 个测试同属 catalog 持久层/查询语义（DataCatalog、CatalogStore、
CatalogIndex、角色词表、publication receipt），原链接集都精确为 `paleo_store`，且
数量与第一批相同，能用同一口径量化收益。

排除项：

- `tst_catalog_scale`：链接集是 `paleo_io paleo_store`，并入会把额外 io 闭包
  拉进 runner，且属于 scale/perf 场景；
- `tst_perf_catalog`：链接 `paleo_io`，perf 属性与依赖域不同；
- `tst_assetassociation`：链接 `paleo_workflow`，属于 workflow 调用面；
- 其他精确链接 `paleo_store` 的 metadata/store 测试（metastore、layermanifest、
  roles、commitcoord、entityview、faultsetstore、realizationset、release、
  metadata_atomicfile 等）：不属于本批 catalog 族单目标，留后续批次；
- workflow/mapping 小测试族：#978 批3 在相邻域活跃，且链接集不同质；
- `tst_wellattachmentops`：按并行任务纪律硬排除。

迁移前/后逐项审计结果：

- QObject 测试类名唯一：`TestCatalog`、`TestCatalogCatalogIndex`、
  `TestCatalogIntegrity`、`TestCatalogQuery`、`TestCatalogRoles`、`TestCatalogStore`、
  `TestDataCatalogSqlite`、`TestPublicationReceipt`。
- 同名 helper（如 `uniqueConn`）都在 anonymous namespace 或函数局部 static counter
  内，没有跨编译单元同名非 static helper；runner 链接成功也验证无强外部符号冲突。
- 文件内确有少数测试局部计数器（如 `tst_catalog` 的 SQLite 连接名计数和告警计数、
  `uniqueConn` 的函数局部 static counter），但都是零初始化 POD、无构造函数副作用，
  且只在当前进程执行的那个逻辑测试内递增。batch 仍是一进程一个逻辑测试类，
  因此这些状态不会跨逻辑测试共享；与独立 exe 语义等价。
- 没有 `QFINDTESTDATA` / `__FILE__` 数据夹具解析，没有依赖
  `applicationFilePath()` / `applicationDirPath()` / `argv[0]` 精确 exe 路径，
  也没有直接 `QSettings` / `QStandardPaths` 依赖。含 application 的入口仍按 batch
  基础设施在 app 创建前把 `applicationName` 恢复为逻辑测试名。
- 临时工程目录使用 `QTemporaryDir`；QSqlDatabase 均用显式唯一连接名。由于 runner
  一个进程只执行一个逻辑测试，进程级连接命名语义与独立 exe 相同。

## 对账与测量

### CTest 与模块清单

- 迁移前 CTest 总数 **792**；迁移后同基线 CTest 总数 **792**。8 个逻辑测试名一个不少，
  `tst_catalog_store_batch` 自身不注册为 ctest。
- rebase 到 `1086d4ea` 后 CTest 总数为 **793**；新增 1 项是 master 已合入的
  `tst_mappingimpactanalyzer`，不是本批新增测试。
- 8 个迁移测试的 `LABELS=[store]`、`ENVIRONMENT`、`TIMEOUT=300` 与
  `WORKING_DIRECTORY` 逐项不变；命令形只从独立 exe 变为
  `tst_catalog_store_batch.exe <逻辑测试名> -o <原输出路径>,txt`。
- `tools/check_test_modules.py --check`：**35 个模块 / 710 个逻辑测试**，
  清单一致且归属唯一。G2 链接政策同样按 710 个逻辑测试展开统计，新增重链为 0。
- `tools/check_test_manifest.py`：registered=**793** ≥ floor 690（超出下限 +103）。

### 体积与 ninja 时间

同一 Windows/MSVC 2022/Ninja/RelWithDebInfo/OSGeo4W Qt 6.11.3 机器、同一 `-j4` 口径。为避免整树并发
噪声与增量 PDB 追加污染，前后都先删除目标自身的 test object、exe、PDB、ILK，再只重建
这些测试目标，并取 `.ninja_log` 中每个输出的最新 edge 求和（串行成本口径，不是
wall-clock）。before 是 8 个独立测试 exe，after 是一个 batch runner。

主表采用迁移前后同一 pre-rebase 基线（`49b7288d`）的受控测量；rebase 后最终 runner
复查值另列，避免把 master 前移混入结构收益判断。

| 指标 | before（8 个 exe） | after（1 个 batch runner，同基线） | 变化 |
|---|---:|---:|---:|
| compile serial ms | 77,288 | 82,183 | +6.3% |
| link serial ms | 9,113 | 3,078 | **−66.2%** |
| compile+link serial ms | 86,401 | 85,261 | **−1.3%** |
| exe+PDB bytes | 366,007,808（349.05 MiB） | 61,294,592（58.46 MiB） | **−83.3%** |
| exe+PDB+ILK bytes | 609,049,376（580.83 MiB） | 101,392,264（96.70 MiB） | **−83.4%** |

compile 略有上升：同一批测试 TU 仍要编译，另加 runner/registry 与一个聚合 moc TU；
本批主要收益是**只链接一份生产库闭包**。拆分看，exe 合计 39.89→6.79 MiB、PDB 合计
309.16→51.66 MiB、ILK 合计 231.78→38.24 MiB；PDB/ILK 是去重收益主体。链接串行成本
下降 66.2%，比第一批的 81.9% 低，原因是基线 8 次链接本身合计只有约 9.1 s，而
runner 单次链接完整 `paleo_store` 闭包仍需约 3.1 s；收益主要体现在链接次数去重与
PDB/ILK 去重，不能把链接率外推成 compile 收益。受控 `.ninja_log` 同一次 `-j4`
重建内 24/12 个目标 edge 的首尾跨度为 24.33 s→25.38 s（+4.3%）：baseline 的多次
小链接可与后续编译并行隐藏，因此本批可证明收益同样是串行链接成本与磁盘体积，
不把单次目标 wall-clock 当主要收益指标。

rebase 到 `1086d4ea` 后，对最终 runner 再按同一「删 object/exe/PDB/ILK 后只重建
runner」流程复查：12/12 个 edge 全部命中 `.ninja_log` 本回合（`batch2-after-measure-logstart`
之后），compile serial 92,513 ms、link serial 1,374 ms、compile+link 93,887 ms；runner
exe 7,124,992 bytes（6.79 MiB）、PDB 53,448,704 bytes（50.97 MiB）、ILK 40,097,608 bytes
（38.24 MiB），exe+PDB 60,573,696 bytes（57.77 MiB）、exe+PDB+ILK 100,671,304 bytes
（96.01 MiB）。该复查时另一个 worktree 的全量构建仍在本机并行运行，compile/link edge
时长受明显负载噪声影响（这也是 compile 高于同基线复查的原因之一）；因此上表变化率仍以
pre-rebase 同基线受控测量为准。体积是同一输入对象重写产物，受 wall-clock 噪声影响小，
可与主表相互印证：最终 exe+PDB 57.77 MiB、exe+PDB+ILK 96.01 MiB，相对 before 分别下降
83.5% / 83.5%。

### 实跑

构建验证（rebase 后最终源码，MSVC 2022/Ninja/RelWithDebInfo）：

- rebase 后首次完整 Ninja 调用在无关目标 `tst_k2_well_display_pi` 的 autogen edge
  失败且子进程无诊断；同一 `cmake_autogen` 命令单独复跑 rc 0。随后一次 `-j8` 续跑
  在本机另一个 worktree 全量构建并发下，若干无关 UI 测试链接报 `LNK1102` 内存不足；
  不再扩大并行，改 `-j4` 续跑，剩余 **306/306，rc 0**（这些链接同轮成功）。
- 随后确认 configure 使用 vendored Python 3.12（`PALEO_PYTHON3` / `PALEO_TEST_PYTHON` /
  `Python3_EXECUTABLE` 均为 `vendor/osgeo4w/bin/python.exe`），重新 configure 并完成受影响
  目标 **26/26，rc 0**；最终再做一次全量 `cmake --build --parallel 4` 为 rc 0，只剩
  Pi runtime generation verification 的 2/2 常跑项。以上失败均是本机并发/工具进程噪声，
  没有源码编译错误或链接错误遗留。
- 最终 `ctest --show-only=json-v1`：总数 **793**；`tst_catalog_store_batch` 未注册为
  ctest；8 个逻辑测试全部存在且 label 均为 `[store]`。与迁移前 792 项对账，唯一新增是
  master 的 `tst_mappingimpactanalyzer`。8 项 `ENVIRONMENT` / `LABELS` / `TIMEOUT` /
  `WORKING_DIRECTORY` property diff 为空；除 before JSON 对 `tst_catalog_catalogindex`
  未展开 command 字段外，其余 7 项命令尾均精确匹配「runner + 逻辑名 + 原 `-o` 参数」，
  该 GUILESS 项在 after JSON 中也为同一命令形。

runner 行为（rebase 后最终二进制，`build/batch2-runner-probe-postrebase.txt`）：

- 无参数与 `--list`：列出 8 个逻辑测试，exit 0；
- 未知名 `no_such_test`：exit 2，并列出可用测试；
- `tst_catalogquery -functions`：只列 `exposesOnlyConstCatalog()` 与
  `tracksCatalogLifetimeWithoutOwningIt()`，exit 0；
- `tst_catalogquery nonsense`：exit 1，并保持 QTest unknown test function 语义；
- `tst_catalogquery -o batch2-runner-qtest-output.txt,txt`：exit 0，生成该逻辑测试
  QTest 文本报告（4 passed / 0 failed / 0 skipped）。

最终分组 ctest（正确 OSGeo4W/QGIS/Qt DLL 环境，`-j1`）**8/8 通过，rc 0**，总耗时
33.89 s（store label time 33.78 s*proc）：

| ctest | 结果 | 秒 |
|---|---:|---:|
| `tst_catalog` | PASS | 21.53 |
| `tst_catalog_catalogindex` | PASS | 0.20 |
| `tst_catalog_integrity` | PASS | 1.00 |
| `tst_catalogquery` | PASS | 0.23 |
| `tst_catalogroles` | PASS | 0.23 |
| `tst_catalogstore` | PASS | 2.53 |
| `tst_datacatalog_sqlite` | PASS | 6.88 |
| `tst_publication_receipt` | PASS | 1.16 |

QTest 报告 totals 分别为：60/10/7/4/7/19/9/10 passed，均 0 failed、0 skipped。
迁移前同一分组 ctest 为 8/8 通过、35.39 s；after 33.89 s 只作为无回归证据，
不把运行墙钟差当收益指标。

## Source gates 与拓扑闸

rebase 到 `1086d4ea` 后已重跑（全部 rc 0）：

- `python tools/check_file_budget.py --strict`：323 项，baseline 323，新增 0；
- `python tools/check_layering.py --strict`：无层违规；paleo-data-include 92/92，新增 0；
- `python tools/check_layering.py --qgs-audit --strict`：132/132，新增 0；
- `QGIS_PREFIX=<locked OSGeo4W> python tools/check_layering.py --transitive`：
  功能层 QtWidgets 0、视图层记录 4、重头出闸黄牌 45（基线口径）；
- `python tools/check_qgis_spread.py`：169/169，新增 0；
- `python tools/check_module_sources.py --check`：40 模块 / 1369 模块源；
- `python tools/check_test_modules.py --check`：35 模块 / 710 逻辑测试；
- `python tools/check_test_link_policy.py`：G2 baseline `1086d4ea6f60`，新增重链 0；
- `python tools/check_env_redset.py --validate`：14 项，3 个例外；
- `python tools/check_docs_drift.py`：三项检查绿；
- `python tools/check_test_manifest.py --build build`：registered=793；
- `python tools/check_i18n.py`、`check_ts_stale.py`、`sync_en_ts_skeleton.py --check`：
  zh=en=13074；
- `python tools/check_ui_target_sources.py`：G1 新增/改挂 ui 源 0；
- `python tools/check_layering.py --link-audit`：无环、跨模块 include 均有显式链接边；
- `cmake -P cmake/verify-cpp-mainline.cmake` 与 extra manifest selftest：OK；
- `git diff --check origin/master...HEAD`：干净。

## 已知边界

- 第二批仍只迁移 catalog/store 族 8 个测试，不试图一次迁移 700+ 扁平测试；
  `tests/catalog/` 是后续同族迁移的落点。
- 合并 runner 解决「同模块小测试重复链接同一闭包」的结构成本，不改变
  `paleo_ui` / `paleo_core` 重库测试的链接政策；G2 仍按逻辑测试逐项归因。
- 本批未采用共享库化生产模块；那属于更大构建语义变化，需要单独评估。
- 未跑完整 700+ 测试套件；Linux/macOS 未本地验证。
