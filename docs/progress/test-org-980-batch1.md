# #980 第一批：cache/io 测试模块化与合并 QTest runner

日期：2026-12-11
分支：`codex/issue-980-test-batching`（第一批）

## 范围

第一批只动 8 个同质 cache/io QTest：

- `tst_cache_core`
- `tst_cache_io`
- `tst_cache_pyramid`
- `tst_cache_pyramid_perf`
- `tst_cache_las`
- `tst_cache_segyindex`
- `tst_perf_las`
- `tst_perf_segyindex`

它们原来都是 `add_paleo_test(<name> LIBS paleo_io)`，各自静态链接一份相同的
`paleo_io` 闭包。第一批把源码迁到 `tests/io/`，改用一个
`tst_cache_io_batch` runner 链接生产库闭包；ctest 仍逐项注册同名测试，且
**一个进程一次只运行一个逻辑测试类**。没有删除测试、删除断言或扩大基线。

## 结构改动

- `add_paleo_test_batch(batch_name MODULE ... LIBS ... TESTS ... SOURCES ...)`
  进入 `cmake/paleo-test-infra.cmake`：
  - `MODULE` / `LIBS` / `TESTS` 必填；
  - `TESTS` 与 `SOURCES` 数量一致、无重复；
  - 每个源文件名必须对应一个 `TESTS` 项；
  - 源文件必须使用 `PALEO_QTEST_MAIN` / `PALEO_QTEST_GUILESS_MAIN` /
    `PALEO_QTEST_APPLESS_MAIN`；
  - 每个 `TESTS` 项注册同名独立 ctest，输出文件、沙箱、label 和后续
    `paleo-test-labels.cmake` 属性登记路径不变。
- `tests/support/paleo_qtest_batch.{h,cpp}` 与
  `tests/support/paleo_qtest_batch_runner.cpp` 提供 constructor-time 注册和
  第一个参数选择逻辑测试的 runner。runner 不在一个进程内串跑多个测试类。
- 8 个迁移源从 `QTEST_MAIN` 改为同形 `PALEO_QTEST_MAIN`；非 batch 编译时
  宏仍回退原 Qt 单测入口，batch 编译时只注册入口函数。含 application 的
  batch 入口在 app 创建前把 `applicationName` 恢复为逻辑测试名，
  避免 QSettings/QStandardPaths/QTemporaryFile 默认路径随 runner exe 名漂移。
- `tools/check_test_modules.py` 改为显式 `MODULE` 优先，解析
  `add_paleo_test_batch` 的 `TESTS`，排除注释和 `verify-*.cmake` 合成文本，
  并要求跨模块 owner 唯一。
- `tools/build_gate_common.py` / `check_env_redset.py` 同步理解 batch
  `TESTS`，避免 Gate 把合并 runner 误算成测试数减少或注册缺失。

## 合并资格审计

本批 8 个测试的 QTest 类名均不同。迁移前审计了跨编译单元符号与文件作用域
状态：没有发现同名非 static helper、跨 TU 重复外部符号、文件作用域可变
fixture，也没有 `QFINDTESTDATA` / `__FILE__` 依赖源码路径的数据夹具解析；8 个源也
不使用 `QSettings` / `QStandardPaths` / `applicationFilePath()` / `applicationDirPath()` /
`argv[0]` 精确可执行路径（QTemporaryDir 路径已按 applicationName 恢复验证）。
`tst_cache_las.cpp` 与 `tst_cache_segyindex.cpp` 内部仍有少量
外部 helper（如 `writeIssueLas` / `patchTraceNs`），但名称全 batch 唯一；
后续批次加入新测试前必须重复同样审计。

迁入 `tests/io/` 后，测试 helper 头文件改为显式相对 include（例如
`../perfbudget_relax.h`），不给 runner 加宽泛 include 目录掩盖路径漂移。

## 对账与测量

### CTest 与模块清单

- prep 分支基于 master（不含 #979 的 `module_sources_selftest`）对比迁移前
  #979 build 与迁移后 prep build：CTest 总数均为 **787**。唯一差异是分支各自
  新增的 selftest 名称（`module_sources_selftest` ↔ `test_modules_selftest`），
  8 个迁移测试的逻辑测试名一个不少。
- 8 个迁移测试的 `LABELS`、`ENVIRONMENT`、`TIMEOUT`、`RUN_SERIAL` 和
  `WORKING_DIRECTORY` 在路径归一后逐项一致；只有可执行文件从八个独立 exe
  变为 `tst_cache_io_batch.exe <logical-test>`。
- `tests/test-modules.json` 静态清单：迁移前 708 个唯一名字、迁移后 707 个；
  唯一消失的条目是旧解析器从函数签名误吞的伪测试名 `name`，没有真实测试
  丢失。旧清单中 `tst_pythonconsole` / `tst_pythonenv` / `tst_pythonrepl` /
  `tst_scriptprotocol` / `tst_scriptrunner` / `tst_agent_tool_readiness`
  的多 owner/重复条目也已被解析修正为唯一 owner。
- `tools/build_gate_common.py` 以 merge-base `198272a37d2f` 对账：
  baseline/current 的逻辑测试注册名集合均为 707 个且完全相同
  （added=[]、removed=[]）；合并 runner 只改变物理 exe，不改变测试面。

### 体积与 ninja 时间

同一 Windows/MSVC 2022/RelWithDebInfo 机器、同一 `-j4` 口径。为避免整树
并发噪声与增量 PDB 追加污染，前后都先删除目标自身的 test object、exe、pdb、ilk，
再只重建这些测试目标，并取 `.ninja_log` 中每个输出的最新 edge 求和（串行成本口径，
不是 wall-clock）。before 是 8 个独立测试 exe，after 是一个 batch runner。

| 指标 | before | after | 变化 |
|---|---:|---:|---:|
| compile serial ms | 51,814 | 53,000 | +2.3% |
| link serial ms | 9,350 | 1,688 | **−81.9%** |
| compile+link serial ms | 61,164 | 54,688 | **−10.6%** |
| exe+PDB bytes | 368,638,464（351.56 MiB） | 84,636,672（80.72 MiB） | **−77.0%** |
| exe+PDB+ILK bytes | 604,747,528（576.73 MiB） | 142,194,328（135.61 MiB） | **−76.5%** |

compile 基本持平（同一批测试 TU 仍要编译，另加约 3.2 s runner/registry 编译；
2.3% 属噪声级），收益主要来自**只链接一份生产库闭包**：链接串行成本与
PDB/ILK 磁盘体积显著下降。拆分看，exe 合计 38.79→9.05 MiB、PDB 合计
312.77→71.67 MiB、ILK 合计 225.17→54.89 MiB；PDB 是去重收益的主体。
受控 `.ninja_log` 同一次 `-j4` 重建内 24/12 个目标 edge 的首尾跨度为
baseline 15.45 s、batch 15.58 s（+0.9%，噪声级）：baseline 的 8 个链接能与
其他测试编译并行隐藏，因此第一批的可证明收益主要是串行链接成本与磁盘体积，
不应把 compile time 或单次目标 wall-clock 当主要收益指标。

### 实跑

构建验证：rebase 前完整 Ninja 全量构建 **1803/1803，rc 0**；随后 rebase 到
`198272a37d2f`（upstream 增量只有 `AGENTS.md` 文档）后，重新 configure 并完成
`tst_cache_io_batch` 目标重建（最终 batch 源码/头文件，rc 0）。

runner 行为实测：

- 无逻辑测试参数或 `--list`：列出 8 个测试，exit 0；
- 未知测试名：exit 2，并列出可用测试；
- `tst_cache_core -functions`：只输出该测试类函数，exit 0；
- `tst_cache_core nonsense`：exit 1，并按 QTest 原语义提示 unknown test function；
- `tst_cache_core -o <file>,txt`：exit 0，输出文件是该逻辑测试的 QTest 文本报告；
- 最终二进制实跑 `tst_perf_segyindex` 期间观察到 QTemporaryDir 目录名
  `tst_perf_segyindex-fVpZIh`（不是 `tst_cache_io_batch-*`），验证 applicationName
  已恢复为逻辑测试名。

最终分组 ctest（8 个迁移测试，`-j1`）**8/8 通过**，总耗时 20.22 s；
`tst_perf_segyindex` 12/12 通过，其中 `cacheHitWithinBudget` 为
hit/rebuild 0.1531（gate 0.4200）。最终二进制单独执行该函数的另一次复跑为
0.2085，同样通过。没有放宽该断言。

该指标此前曾在本机门限附近间歇失败。为判断是否合并引入，做过原独立 exe 与
batch runner 的交替复跑：11 对样本中 baseline/batch 均值分别为
0.4024/0.4041、中位数 0.3987/0.3936，两侧都出现过超门限
（baseline 3/11、batch 5/11）。原始交替对（baseline, batch）为
(0.4199, 0.4257)、(0.4150, 0.4705)、(0.3987, 0.3717)、(0.4356, 0.4219)、
(0.3794, 0.4384)、(0.3594, 0.3738)、(0.3945, 0.3795)、(0.4381, 0.3806)、
(0.3733, 0.3498)、(0.3377, 0.4397)、(0.4747, 0.3936)。该指标本身对 Windows 首次磁盘打开/重建
分母抖动敏感；当前样本不能支持「batch 造成系统性性能回退」的结论。最终
grouped 结果以本节开头 8/8 通过为准，间歇史保留为门限抖动证据。

## 已知边界

- 第一批不试图一次迁移 700+ 扁平测试；`tests/<module>/` 只作为新增与后续
  小批迁移方向。
- 合并 runner 解决「同模块小测试重复链接同一闭包」的结构成本，不改变
  `paleo_ui` / `paleo_core` 重库测试的链接政策；G2 仍按逻辑测试逐项归因。
- 本批未采用共享库化生产模块；那属于更大构建语义变化，需要单独评估。
