# #980 第五批：document workflow source/relation 测试模块化与合并 QTest runner

日期：2026-12-14
分支：`codex/issue-980-batch5`（第五批）
最终基线：`origin/master` `8e10bd31`（#1258）

## 范围

第五批只动 6 个同质 DataService-backed document source/relation/session 生命周期 QTest：

- `tst_document_sources`
- `tst_document_relocation`
- `tst_document_sources_hy`
- `tst_document_relations`
- `tst_document_relation_session`
- `tst_welltracksourcesession`

它们原来都是 `add_paleo_test(<name> LIBS paleo_workflow Paleo::paleo_data_service Qt6::Sql)`，
各自静态链接一份相同的 workflow/DataService/SQLite 闭包。第五批把源码迁到 `tests/workflow/`，
改用一个 `tst_document_workflow_batch` runner 链接生产库闭包；ctest 仍逐项注册同名测试，且
**一个进程一次只运行一个逻辑测试类**。没有删除测试、删除断言或扩大基线，也没有改生产代码。

rebase 到 `8e10bd31` 后另有一行测试清单同步：上游该提交新增 `tst_petrophysregistration`
注册但未更新 `tests/test-modules.json`；本批按 `tools/check_test_modules.py` 生成结果把它补登到
`services` 模块，否则 rebase 后无标签源码闸门无法转绿。它不属于本 batch runner。

## 结构改动

- `cmake/paleo-tests.cmake` 新增
  `add_paleo_test_batch(tst_document_workflow_batch MODULE workflow LIBS paleo_workflow Paleo::paleo_data_service Qt6::Sql ...)`：
  6 个逻辑测试名逐项保留，runner 本身不注册为 ctest。集中登记处在前批 batch 附近。
- 旧的 6 条独立注册从 `cmake/paleo-tests.cmake` 移除；原位只留注释指向集中登记处。
  `tst_document_relation_reader` 与 `tst_document_workflow_batch` 无关，仍独立注册。
- 6 个测试源迁到 `tests/workflow/`；git rename 相似度 97%–99%。实现 diff（不含 rebase 清单补登与本记录）
  为 7 文件、+44/−18。
- 迁移后共享夹具 include 由 `fixtures/documentsourcefixture.h` 改为
  `../fixtures/documentsourcefixture.h`，并新增 `../support/paleo_qtest_batch.h`；没有用更宽的 include path
  掩盖路径漂移。
- 6 个入口原来全是 `QTEST_GUILESS_MAIN`，迁移后逐字改为同形 `PALEO_QTEST_GUILESS_MAIN`；非 batch
  编译时宏仍回退原 Qt 单测入口，application 形态不变。
- `MODULE workflow` 与原 ctest label/测试模块 owner 一致，因此本批 6 个测试不需要手工改
  `tests/test-modules.json` 归属。

## 合并资格审计

### 为什么选这一族

精确链接集 `paleo_workflow Paleo::paleo_data_service Qt6::Sql` 原有 7 个测试。第 7 个
`tst_document_relation_reader` 虽然命名属于 relation 族，但测试体直接实例化 `MappingWorkflow`
并调用 `computeThicknessSamples`（`tests/tst_document_relation_reader.cpp:98-107`）。mapping 相邻件仍按
热区纪律保守排除；剩余 6 件正好同属 document source/relation/session 生命周期面，链接集逐字相同，批次目标单一。

相近但不进本批的候选：

- `tst_welltracksource`：名字相近，但注册链接是 `paleo_services Paleo::paleo_data_service`，不是本批精确链接集；
- DataService wrapper 测试：多数只是包 `vendor/Data_service/tests/*.cpp`，vendor 源自己定义 `main`；
  其中 snapshot 等还使用 `QProcess`、`applicationFilePath()` / `applicationDirPath()` 复制或定位 helper，
  合并后进程路径语义会漂移；
- ui 壳/面板小测试：`tst_panels`、`tst_sectionlifecycle` 链接形态不同，`tst_coordinateinputs` 等含自定义
  main、`qputenv` 或 QSettings/QStandardPaths 状态；其余 `paleo_ui` 小测试横跨 notifications、ribbon、dataops、
  petrophys、python/AI dialog 等多个域，硬凑会破坏批次目标单一；
- services/io 残余：services 精确链接集分裂为 scripting/process、seismic、shortcut/command、runtime/task 等子族，
  scripting 有 QProcess/Python 环境依赖，errorhub/task 有状态或自定义 main；`paleo_io_parse` 族虽有若干干净 parser
  项，但同族还含 `__FILE__`、`QFINDTESTDATA`、fixture writer 符号与井表/workbook 热区，且 owner/label 口径需要另行裁决。

### 6 个入选测试逐项审计

- QObject 测试类名唯一：`TestDocumentSources`、`TestDocumentRelocation`、`TestDocumentSourcesHy`、
  `TestDocumentRelations`、`TestDocumentRelationSession`、`TestWellTrackSourceSession`。
- 共享夹具 `tests/fixtures/documentsourcefixture.h` 的自由函数显式 `inline`，`Fixture` 成员函数隐式 inline；
  其余 helper 在类内 private/static member、anonymous namespace 或函数局部对象内。未发现跨编译单元同名非 static
  helper；runner 链接成功也验证无强外部符号冲突。
- 6 个源均无 `QFINDTESTDATA` / `__FILE__` / `PROJECT_FIXTURE_DIR` / `applicationFilePath()` /
  `applicationDirPath()` / `argv[0]` / `QSettings` / `QStandardPaths` / `QProcess` / `qputenv` 依赖。
- 个别测试内部使用固定 SQLite 连接名（如 relocation fault fixture），另一些使用 UUID 连接名；batch 仍是
  一个进程一个逻辑测试类，连接不会跨逻辑测试共享，且测试内显式 remove，语义与独立 exe 等价。
- application 形态全部是 GUILESS。batch 基础设施在 app 创建前把 `applicationName` 恢复为逻辑测试名；
  QTest `-o`、`-functions`、临时目录与 ctest 沙箱语义不变。

## 对账与测量

### CTest 与模块清单

- 迁移前同基线（`5d7dc9df`）CTest 总数 **794**；迁移后同基线 CTest 总数 **794**。6 个逻辑测试名一个不少，
  `tst_document_workflow_batch` 自身不注册为 ctest。
- 最终 rebase 到 `8e10bd31` 后注册总数为 **795**：增量来自上游新增 `tst_petrophysregistration`，不是本批新增；
  6 个迁移逻辑名仍全部存在，runner 仍不注册。before/after 对账 `property_diffs=[]`、6/6 `command_shape OK`。
- 6 个迁移测试的 `LABELS=[workflow]`、`ENVIRONMENT`、`TIMEOUT=300` 与 `WORKING_DIRECTORY` 逐项不变；
  命令形只从独立 exe 变为 `tst_document_workflow_batch.exe <逻辑测试名> -o <原输出路径>,txt`。
- `tools/check_test_modules.py --check`：最终 **35 个模块 / 712 个逻辑测试**，清单一致且归属唯一
  （712 相对批前 711 的增量同样是上游 `tst_petrophysregistration`）。G2 链接政策也按 712 个逻辑测试展开统计，
  新增重链为 0。
- `tools/check_test_manifest.py --build build`：registered=**795** ≥ floor 690（超出下限 +105），perf=35。

### 体积与 ninja 时间

同一 Windows/MSVC 2022/Ninja/RelWithDebInfo/OSGeo4W Qt 6.11.3 机器、同一 `-j4` 口径。为避免整树并发噪声与增量
PDB 追加污染，前后都先删除目标自身的 test object、exe、PDB、ILK，再只重建这些测试目标，并取 `.ninja_log`
中每个输出的最新 edge 求和（串行成本口径，不是 wall-clock）。before 是 6 个独立测试 exe，after 是一个 batch runner。
主表采用迁移前后同一 pre-rebase 基线（`5d7dc9df`）的受控测量；最终 rebase 后的二进制另行复查，避免把 master
前移混入结构收益判断。

| 指标 | before（6 个 exe） | after（1 个 batch runner，同基线） | 变化 |
|---|---:|---:|---:|
| compile serial ms | 77,896 | 77,897 | **+0.0%** |
| link serial ms | 48,149 | 11,681 | **−75.7%** |
| compile+link serial ms | 126,045 | 89,578 | **−28.9%** |
| exe+PDB bytes | 2,499,528,192（2383.74 MiB） | 428,338,176（408.50 MiB） | **−82.9%** |
| exe+PDB+ILK bytes | 4,443,305,400（4237.47 MiB） | 759,902,936（724.70 MiB） | **−82.9%** |

拆分看，exe 合计 266.01→45.03 MiB、PDB 合计 2117.73→363.46 MiB、ILK 合计 1853.73→316.20 MiB；
PDB/ILK 是去重收益主体。编译 TU 从 12 个（6 个测试 + 6 个独立 autogen moc）降为 9 个
（6 个测试 + runner/registry + 1 个聚合 moc），链接 edge 从 6 次降为 1 次。compile serial 基本不变是预期：
6 个大测试 TU 仍是同一批源，runner/registry 增加的小 TU 大致抵消独立 moc 的减少；本批不把 compile 差值解释为收益。
最可靠的收益口径是**链接次数 6→1 的串行链接成本**（−75.7%）与 exe/PDB/ILK 体积去重（少写约 1.93 GiB exe+PDB，
含 ILK 少写约 3.43 GiB）。

rebase 到 `8e10bd31` 后，对最终 runner 再按同一「删 object/exe/PDB/ILK 后只重建 runner」流程复查：10/10 个
object/link edge 全部命中 `.ninja_log` 本回合，compile serial 103,676 ms、link serial 11,432 ms、compile+link
115,108 ms；runner exe 47,217,664 bytes（45.03 MiB）、PDB 375,386,112 bytes（358.00 MiB）、ILK 331,564,696 bytes
（316.20 MiB），exe+PDB 422,603,776 bytes（403.03 MiB）、exe+PDB+ILK 754,168,472 bytes（719.23 MiB）。
该复查的 compile/link 时长可能受本机负载影响，不与 pre-rebase 表直接比较；体积相对 before 仍分别下降约
**83.1% / 83.0%**，与同基线测量相互印证。

### 实跑

构建验证（MSVC 2022/Ninja/RelWithDebInfo）：

- 迁移前 6 个独立测试目标受控重建 **26/26，rc 0**（其中含 Pi runtime 准备/自动 moc 等 ninja 外层 edge；
  测量只取 12 个编译 + 6 个链接目标 edge）。
- 迁移后首轮 configure rc 0；`tst_document_workflow_batch` 首轮构建 **39/39，rc 0**，无符号冲突、moc/include 或
  batch 宏错误。
- rebase 到 `8e10bd31` 后 configure rc 0（configure 10.2 s / generate 51.0 s）；受影响 runner 闭包构建
  **41/41，rc 0**；随后最终受控 runner 复查重建 **12/12，rc 0**。

迁移前同一分组 ctest（`paleo-dev.ps1 test`，精确 regex，Windows 串行）**6/6 通过，rc 0**，总耗时 35.94 s。
最终 rebase/受控重建二进制分组 ctest **6/6 通过，rc 0**，总耗时 39.07 s（workflow label time 38.93 s*proc）：

| ctest | before 秒 | after/final 秒 | QTest totals（before/after count 部分相同） |
|---|---:|---:|---|
| `tst_document_sources` | 9.40 | 10.27 | 25 passed / 0 failed / 0 skipped |
| `tst_document_relocation` | 7.95 | 8.75 | 13 passed / 0 failed / 0 skipped |
| `tst_document_sources_hy` | 0.65 | 0.35 | 0 passed / 0 failed / 1 skipped |
| `tst_document_relations` | 6.39 | 7.30 | 18 passed / 0 failed / 0 skipped |
| `tst_document_relation_session` | 6.97 | 7.68 | 11 passed / 0 failed / 0 skipped |
| `tst_welltracksourcesession` | 4.49 | 4.58 | 3 passed / 0 failed / 0 skipped |

`tst_document_sources_hy` 的 1 个 skipped 在迁移前后相同（环境/数据条件分支），不是本批引入。墙钟差只作无回归证据，
不作为收益指标；最终轮可能受本机负载噪声影响，不能解释为 runner 变慢。

runner 行为（rebase 后最终受控重建二进制，`build/batch5-runner-probe-final.txt`）：

- 无参数与 `--list`：列出 6 个逻辑测试，exit 0；
- 未知名 `no_such_test`：exit 2，并列出可用测试；
- `tst_document_sources -functions`：只列该逻辑测试的 20 个测试函数，exit 0；
- `tst_document_sources nonsense`：exit 1，并保持 QTest unknown test function 语义；
- `tst_document_sources -o batch5-runner-qtest-output-final.txt,txt`：exit 0，生成该逻辑测试 QTest 文本报告
  （25 passed / 0 failed / 0 skipped；QTest totals 含 init/cleanup 计数）。

## Source gates 与拓扑闸

rebase 到 `origin/master`（`8e10bd31`，#1258）后的实现树上已重跑；除特别说明外均 rc 0：

- `python tools/check_file_budget.py --strict`：322 项，baseline 322，新增 0；
- `python tools/check_layering.py --strict`：无层违规；paleo-data-include 92/92，新增 0；
- `python tools/check_layering.py --qgs-audit --strict`：131/131，新增 0；
- `python tools/check_layering.py --transitive --strict --qgis-include vendor/osgeo4w/apps/qgis/include`：
  功能层 QtWidgets 0、视图层记录 4、重头出闸黄牌 45（33 个重头 × 36 个受染 TU），不超基线；
- `python tools/check_qgis_spread.py`：168/168，新增 0；
- `python tools/check_module_sources.py --check`：40 模块 / 1378 模块源，清单一致；
- `python tools/check_test_modules.py --check`：35 模块 / 712 逻辑测试（含上游 petrophysregistration 补登）；
- `python tools/check_test_link_policy.py`：G2 baseline `8e10bd3187dc`，新增重链 0；
- `python tools/check_env_redset.py --validate`：14 项，3 个例外；
- `python tools/check_docs_drift.py`：三项检查绿；
- `python tools/check_test_manifest.py --build build`：registered=795；
- `python tools/check_i18n.py`、`check_ts_stale.py`、`sync_en_ts_skeleton.py --check`：zh=en=13101，缺译 0；
- `python tools/check_ui_target_sources.py`：G1 新增/改挂 ui 源 0；
- `python tools/check_layering.py --link-audit`：无环、跨模块 include 均有显式链接边；
- `cmake -P cmake/verify-cpp-mainline.cmake` 与 selftest：OK / 13/13；
- extra manifest selftest：5/5；
- `git diff --check origin/master...HEAD`：干净。

## 已知边界

- 第五批仍只迁移 document workflow 精确同链接族中这 6 个测试；`tst_document_relation_reader` 因直接消费
  `MappingWorkflow` 继续独立，`tst_welltracksource` 因链接集不同继续独立。
- 合并 runner 解决「同模块测试重复链接同一静态闭包」的结构成本，不改变 `paleo_ui` / `paleo_core` 重库测试的
  链接政策；G2 仍按逻辑测试逐项归因。
- 本批未采用共享库化生产模块；那属于更大构建语义变化，需要单独评估。
- 未跑完整 700+ 测试套件；Linux/macOS 未本地验证。全量 Windows build 未在本机三轨并行负载下进行；受影响 runner
  target、6/6 逻辑测试与源码闸门均已按上节验证。
- 既有红 `tst_mappingworkbench::newMapStartsContinuousPainting(sidebar-preserves-existing-view)` 不在本批分组内，
  本批未触发也未试图解释。
