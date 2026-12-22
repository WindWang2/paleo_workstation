# #980 第三十六批：恢复 `080ef0b3` 目录迁移与物理 runner 收口对账

日期：2026-12-22
分支：`codex/issue-980-test-org-batch36`（栈在 PR5 `719f3079` 之上）

> 里程碑定位：`Refs #980`（非 `Closes`）。#980 的「测试目录镜像 `src/` + 按模块合并物理 runner + 标签来自被测模块而非偶然 `LIBS` 顺序」是全仓级结构目标（本仓当前 CTest 逻辑 `tst_` 测试 **744** 个、物理测试目标 **385** 个）。本批在其线性推进线上完成一批可核账、零逻辑测试损失、零断言改动的收口，并提供同配置链接体积、物理目标数、测试清单与构建 wall 的实测前后对照。

## 范围

本批基于恢复并修正后的既有工作提交 `080ef0b3`（`git cherry-pick -x` 为 `0406a5e5`，保留原提交说明与 `-x` 溯源行，父提交为本栈 PR5 的 `719f3079`），并在其上叠一个独立的清理修正与台账提交（不改写 cherry-pick 提交）：

1. **保留 `080ef0b3` 的核心成果（10 个根目录测试按模块归位并并入既有模块批次）**：10 个文件移入对应子目录，逻辑测试并入既有模块批 runner；不保留 `080ef0b3` 中未使用的死 GUI shell 试验残留（`QGSAPPGUI_MAIN` / `ensureQgsGuiAppShell` 在源码树 0 命中，`cmake/paleo-test-infra.cmake` 与 `tests/support/paleo_qtest_qgsapp_*` 恢复 `HEAD^` 原状）。
2. **属性零漂移守卫**：对 `080ef0b3` 合并的 10 个逻辑测试，在 `cmake/paleo-tests.cmake` 批次块之后显式恢复迁移前的逐测试 `LABELS`/`TIMEOUT`/`RUN_SERIAL`（随后 `paleo-test-labels.cmake` 仍按名 APPEND `perf` 等附加标签，与迁移前一致）；`080ef0b3` 迁移文件的相对引号 include 按新目录归一。
3. **第二批 24 个独立根目录测试纯目录迁移**：移入与标签/`LIBS` 对应的模块子目录，在原 `add_paleo_test(...)` 调用内补显式 `SOURCES tests/<子目录>/<名>.cpp`（CMake 不再按硬编码 `tests/${name}.cpp` 假设根路径），把相对引号 include 换算到新位置可解析的路径；不新增测试、不合并逻辑进程、不删任何槽或断言。`tools/qskip-reason-baseline.txt` 仅按最终迁移清单改路径前缀（共 12 行路径更新，`:sha16:count` 逐行多重集完全一致，0 新增、0 可收缩、0 文本变化）。
4. **筛选纪律与一次透明的候选修正（如实披露）**：
   - 候选过滤掉 `perf` 标签、已知基线红/本机不确定项、`BANNED_NAMES`/前缀与含 `QFINDTESTDATA`/`__FILE__`/`applicationFilePath`/`testdata`/`fixtures/`/`../`（非 `#include` 行）/`SRCDIR` 的路径耦合件，以及被其它 `.cpp`/`.py` 按名引用或 CMake/workflow 显式引用根路径的文件。
   - 首轮第二批移入 24 件后真跑发现其中 **4 件**（tst_linkage、tst_singlefactor_parity_completion、tst_io_outsource_stats、tst_g5_assembly）在源码体内通过辅助函数或 `QFINDTESTDATA` 依赖相对源位置/工作目录的 fixture 路径（`golden.gpkg`、`kernel_parity_completion.json`、`wg1_well.xml`、`ExportWellHead.dat`），搬到子目录后路径差一层失败。**处置方式是把这 4 个 `.cpp` 字节级退回根目录（相对 HEAD 零 diff）、原 `add_paleo_test` 调用逐字还原**——绝不改它们的 fixture 解析或断言硬凑绿；再换入 **4 个在 PR1 本机同环境已通过且纯 `QTemporaryDir` 自造数据的干净候选**（tst_p3_factor_identity、tst_p3_factor_evidence、tst_evidencesourcevalidation、tst_singlefactor_contours）。最终第二批净迁移仍为 24 件，全量 34 个迁移逻辑测试非 perf 项重跑全过。

## #980 验收对账（里程碑口径）

| #980 验收标准 | 本批证据与状态 |
|---|---|
| 提供改造前后同配置构建时间、链接体积和测试清单对账 | 同配置 Windows MSVC RelWithDebInfo（`.build/win-dev`）：物理测试目标 `391 → 385`（净减 6）；`add_paleo_test` 调用 `307 → 297`，`add_paleo_test_batch` 调用 `104 → 108`；`080ef0b3` 合并的 10 个套件由 10 个独立 exe 收敛到 4 个物理批 runner，实测链接体积 `1,790,976 B → 1,494,528 B`（`-16.55%`，10/10 旧 exe 与 4/4 新批 exe 均实测在盘）；受影响物理目标增量构建 wall **51.69s**（`--parallel 8`）。冷缓存全量 clean build 前后 wall 未重测（本机全量冷编需数小时，未伪造冷编对照）。 |
| 全部原有测试与断言保留 | CTest `tst_` 逻辑测试集合前后**完全相等**（`744 == 744`，集合相等脚本断言通过）；`test-modules.json` 逻辑名多重集 `749` 条与基线完全一致；所有迁移测试 `.cpp` 只改 `#include` 相对路径与文件位置，无断言语句删改；34 个迁移逻辑测试的 `LABELS`（集合）/`TIMEOUT`/`RUN_SERIAL` 与迁移前 100% 一致；全量 CTest 注册总数 `841 → 841`（非 `tst_` 项不变）。 |
| 不缩减功能覆盖或扩展基线 | 相对 PR5 `719f3079`，`file-budget-baseline.txt`、`error-api-baseline.txt`、`transitive-baseline.txt`、`qgs-audit-baseline.txt`、`qgis-spread-baseline.txt`、`layering-baseline.txt` 以及 `docs/ci/known-reds.json`、`tools/env_redset.json`、`tools/documented_redset.json` **git diff 全部为空**（生成脚本机械断言强制检查）。`qskip` 基线仅改路径前缀，哈希与计数多重集不变。未删测试、未放松断言。 |

## 改造前后结构指标

| 指标 | 前（PR5 `719f3079`） | 后（本批） | 说明 |
|---|---|---|---|
| 根目录 `tests/tst_*.cpp` | 289 | 255 | 减少 34 个平铺根测试源 |
| 子目录 `tests/<模块>/tst_*.cpp` | 466 | 500 | 增加 34 个按模块归位源 |
| CTest `tst_` 逻辑测试数 | 744 | 744 | 集合 100% 相同 |
| CTest 全部注册测试数 | 841 | 841 | 逻辑项不变，物理目标减少 |
| 物理测试 exe 目标数（按名去重） | 391 | 385 | 净减 6 个物理可执行目标 |
| `add_paleo_test` / `add_paleo_test_batch` 调用 | 307 / 104 | 297 / 108 | 10 个独立注册转批次 |
| 合并 10 套件对应物理 exe 数 | 10（实测在盘 10） | 4（实测在盘 4） | 批 runner：`tst_cplotperf_grp_batch`、`tst_invperf_grp_batch`、`tst_iox_grp_batch`、`tst_qgisp3_grp_batch` |
| 合并 10 套件链接 exe 字节和 | 1,790,976 B | 1,494,528 B | -16.55%（296,448 B 减少） |

## 本地验证（实测命令与结果）

环境：Windows 11 / MSVC 2022 模块化 RelWithDebInfo（`.build/win-dev`），`CCACHE_DISABLE=1`，`SetConsoleOutputCP(65001)`（修本机 GBK `/showIncludes` 与 Ninja UTF-8 `msvc_deps_prefix` 不匹配），构建 `--parallel 8`（≤ `-j8`），测试串行 `-j1`，排除 `perf` 标签。

1. **CMake 复配与属性/逻辑名对账**：显式 `cmake -S <w> -B <w>/.build/win-dev` rc=0（wall **42.7s**）；`pr6_verify_props.py` 核对 34 个迁移逻辑测试的 `LABELS`(集合)/`TIMEOUT`/`RUN_SERIAL` 与 `pr6-before.json` 100% 一致，且全量 `tst_` 逻辑名集合前后相等（通过）。
2. **Python 静态源码闸 71/71 PASS**：`run_all_static_gates.py <w> pr6-static` rc=0（ci.yml Source gates 全量 + `error_api --strict` + `signal_ownership` + `giant_lib --strict` + `module_sources --check` + `test_modules --check` + `ui_target_sources` + `test_link_policy` + `l10n` + `file_budget --strict` + `transitive --strict` + `ci_gate_rules` 等共 71 项，`71/71` 通过）。
3. **真 ctest 脚本闸 97/97 PASS**：`run_script_ctests_generic.py` 跑全部非 `tst_` 脚本闸（`ctest -N` 匹配 97/97，`ctest -j1 --output-on-failure --timeout 300`）→ **100 passed / 0 failed out of 97**（Total Test time **145.70s**），含 `test_manifest`、`test_modules`、`qskip_reasons`（含 `--strict` 0 可收缩）、`layering*`、`file_budget` 等。
4. **增量编译**：受影响物理测试目标（全部移动件所在批次/独立目标与恢复根路径 4 件的物理目标）`cmake --build .build/win-dev --parallel 8` 最终 rc=0，wall **51.69s**（日志 `artifacts/cleanup-20261215/pr6-build.log`）。
5. **移动逻辑测试实跑（`ctest -j1 -LE perf`）**：31 个非 perf 迁移逻辑测试（`ctest -N` 核实匹配数 == 请求数）→ **31 passed / 0 failed**（rc=0，wall **263.32s**，100% tests passed, 0 tests failed out of 31）：
   - `080ef0b3` 10 个迁移件中非 perf 的 **7 个全部通过**（另 3 个 `perf` 标签测试 tst_inversion_perf、tst_petrophysperf、tst_welllogset_perf 按 CI `-LE perf` 口径不混入功能测试批）；
   - 第二批 24 个非 perf 迁移件 **24/24 全部通过**。
6. **退回根目录 4 件复跑证明原状完好**：tst_linkage、tst_singlefactor_parity_completion、tst_io_outsource_stats、tst_g5_assembly 在恢复原根路径后实跑 `ctest -j1` → **4 passed / 0 failed**（rc=0，wall **43.82s**）。

### 非 perf 迁移逻辑测试逐项结果

| 逻辑测试 | CTest 结果（含耗时） |
|---|---|
| `tst_area_model_publication` | Passed    7.26 sec |
| `tst_authenticatedartifactreader` | Passed    4.01 sec |
| `tst_faciescoverage` | Passed    2.74 sec |
| `tst_constraint_draw` | Passed    7.72 sec |
| `tst_singlefactor_contours` | Passed    1.15 sec |
| `tst_attributetablehost` | Passed    0.98 sec |
| `tst_basemap_rendering` | Passed    1.22 sec |
| `tst_exportpipeline` | Passed   19.24 sec |
| `tst_curvescale` | Passed    0.06 sec |
| `tst_aiassistworkflow` | Passed   10.62 sec |
| `tst_chips` | Passed    2.96 sec |
| `tst_inversion_workflow` | Passed    0.98 sec |
| `tst_crossplot_perf` | Passed    0.75 sec |
| `tst_folderimport` | Passed   43.62 sec |
| `tst_i4_navigation_atoms` | Passed   57.07 sec |
| `tst_dataquery_ui` | Passed   16.16 sec |
| `tst_horizonbinner` | Passed    0.94 sec |
| `tst_projectparsers` | Passed    0.32 sec |
| `tst_dataserviceimportwizard` | Passed   11.57 sec |
| `tst_upscale` | Passed    0.21 sec |
| `tst_catalog_scale` | Passed    0.21 sec |
| `tst_deviatedseismic` | Passed    4.13 sec |
| `tst_crossplotpanel` | Passed    0.68 sec |
| `tst_faultsectionui` | Passed    1.39 sec |
| `tst_evidenceselection` | Passed   12.34 sec |
| `tst_evidencesourcevalidation` | Passed   29.46 sec |
| `tst_p3_factor_identity` | Passed    9.50 sec |
| `tst_p3_factor_evidence` | Passed    7.27 sec |
| `tst_h6_llmconfiguration` | Passed    0.68 sec |
| `tst_agent_operation_integrity` | Passed    2.95 sec |
| `tst_h5_plan_assembly` | Passed    4.92 sec |

### 退回根目录 4 件复跑结果

| 逻辑测试 | CTest 结果 |
|---|---|
| `tst_linkage` | Passed    1.34 sec |
| `tst_singlefactor_parity_completion` | Passed    0.44 sec |
| `tst_io_outsource_stats` | Passed    0.43 sec |
| `tst_g5_assembly` | Passed   41.46 sec |

## 迁移文件清单（34 件）

| 逻辑测试 | 原路径 | 现路径 | 方式 |
|---|---|---|---|
| `tst_dataquery_ui` | `tests/tst_dataquery_ui.cpp` | `tests/io/tst_dataquery_ui.cpp` | 批次合并入既有模块批（`080ef0b3` 内容） |
| `tst_horizonbinner` | `tests/tst_horizonbinner.cpp` | `tests/io/tst_horizonbinner.cpp` | 批次合并入既有模块批（`080ef0b3` 内容） |
| `tst_projectparsers` | `tests/tst_projectparsers.cpp` | `tests/io/tst_projectparsers.cpp` | 批次合并入既有模块批（`080ef0b3` 内容） |
| `tst_folderimport` | `tests/tst_folderimport.cpp` | `tests/qgis/tst_folderimport.cpp` | 批次合并入既有模块批（`080ef0b3` 内容） |
| `tst_i4_navigation_atoms` | `tests/tst_i4_navigation_atoms.cpp` | `tests/qgis/tst_i4_navigation_atoms.cpp` | 批次合并入既有模块批（`080ef0b3` 内容） |
| `tst_crossplot_perf` | `tests/tst_crossplot_perf.cpp` | `tests/services/tst_crossplot_perf.cpp` | 批次合并入既有模块批（`080ef0b3` 内容） |
| `tst_inversion_perf` | `tests/tst_inversion_perf.cpp` | `tests/services/tst_inversion_perf.cpp` | 批次合并入既有模块批（`080ef0b3` 内容） |
| `tst_inversion_workflow` | `tests/tst_inversion_workflow.cpp` | `tests/services/tst_inversion_workflow.cpp` | 批次合并入既有模块批（`080ef0b3` 内容） |
| `tst_petrophysperf` | `tests/tst_petrophysperf.cpp` | `tests/services/tst_petrophysperf.cpp` | 批次合并入既有模块批（`080ef0b3` 内容） |
| `tst_welllogset_perf` | `tests/tst_welllogset_perf.cpp` | `tests/services/tst_welllogset_perf.cpp` | 批次合并入既有模块批（`080ef0b3` 内容） |
| `tst_h5_plan_assembly` | `tests/tst_h5_plan_assembly.cpp` | `tests/ai/tst_h5_plan_assembly.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_h6_llmconfiguration` | `tests/tst_h6_llmconfiguration.cpp` | `tests/ai/tst_h6_llmconfiguration.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_faciescoverage` | `tests/tst_faciescoverage.cpp` | `tests/algorithms/tst_faciescoverage.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_upscale` | `tests/tst_upscale.cpp` | `tests/algorithms/tst_upscale.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_chips` | `tests/tst_chips.cpp` | `tests/domain/tst_chips.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_dataserviceimportwizard` | `tests/tst_dataserviceimportwizard.cpp` | `tests/domain/tst_dataserviceimportwizard.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_exportpipeline` | `tests/tst_exportpipeline.cpp` | `tests/domain/tst_exportpipeline.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_area_model_publication` | `tests/tst_area_model_publication.cpp` | `tests/io/tst_area_model_publication.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_catalog_scale` | `tests/tst_catalog_scale.cpp` | `tests/io/tst_catalog_scale.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_evidenceselection` | `tests/tst_evidenceselection.cpp` | `tests/linkage/tst_evidenceselection.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_faultsectionui` | `tests/tst_faultsectionui.cpp` | `tests/linkage/tst_faultsectionui.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_attributetablehost` | `tests/tst_attributetablehost.cpp` | `tests/qgis/tst_attributetablehost.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_basemap_rendering` | `tests/tst_basemap_rendering.cpp` | `tests/qgis/tst_basemap_rendering.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_constraint_draw` | `tests/tst_constraint_draw.cpp` | `tests/qgis/tst_constraint_draw.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_singlefactor_contours` | `tests/tst_singlefactor_contours.cpp` | `tests/qgis/tst_singlefactor_contours.cpp` | 换入替换（原第 2 批中 4 个路径耦合件退回根目录后补入） |
| `tst_authenticatedartifactreader` | `tests/tst_authenticatedartifactreader.cpp` | `tests/services/tst_authenticatedartifactreader.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_crossplotpanel` | `tests/tst_crossplotpanel.cpp` | `tests/services/tst_crossplotpanel.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_curvescale` | `tests/tst_curvescale.cpp` | `tests/ui/tst_curvescale.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_deviatedseismic` | `tests/tst_deviatedseismic.cpp` | `tests/ui/tst_deviatedseismic.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_agent_operation_integrity` | `tests/tst_agent_operation_integrity.cpp` | `tests/workflow/tst_agent_operation_integrity.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_aiassistworkflow` | `tests/tst_aiassistworkflow.cpp` | `tests/workflow/tst_aiassistworkflow.cpp` | 纯目录迁移（`SOURCES` 显式指到新子目录） |
| `tst_evidencesourcevalidation` | `tests/tst_evidencesourcevalidation.cpp` | `tests/workflow/tst_evidencesourcevalidation.cpp` | 换入替换（原第 2 批中 4 个路径耦合件退回根目录后补入） |
| `tst_p3_factor_evidence` | `tests/tst_p3_factor_evidence.cpp` | `tests/workflow/tst_p3_factor_evidence.cpp` | 换入替换（原第 2 批中 4 个路径耦合件退回根目录后补入） |
| `tst_p3_factor_identity` | `tests/tst_p3_factor_identity.cpp` | `tests/workflow/tst_p3_factor_identity.cpp` | 换入替换（原第 2 批中 4 个路径耦合件退回根目录后补入） |

## 未覆盖与剩余项（故用 `Refs #980` 而非 `Closes #980`）

- 全仓 `tests/` 根目录仍有 255 个 `tst_*.cpp` 平铺（子目录 500 个），距「`tests/<module>/` 完整镜像 `src/`」仍需后续批次推进；部分根测试因硬编码 fixture 相对路径（`QFINDTESTDATA`/`__FILE__`/`testdata`）需先设计路径无关 fixture 定位，本批不碰。
- 物理测试 exe 目标 385 个（一件一 exe 结构继续收敛但未全部模块合一），「每模块一个 runner」与「标签不再取首个 `LIBS`」的全仓改造属后续里程碑。
- `perf` 标签的 3 个迁移测试与冷缓存全量 clean build 前后 wall 未在本批测量。
- 未跑全量 CTest（Windows `-j1` 全量需数小时）；覆盖了全部 71 项 Python 静态闸、97 项真 ctest 脚本闸、31 个非 perf 移动逻辑测试与 4 个退回件测试。
- 托管 CI 未作为本 PR 本地验收依据；未删除测试、未放松断言、未扩大任何基线或豁免集。

---

**Stacked 说明**：本 PR 基于 `codex/issue-1027-segy-pure-codec`（PR5，`719f3079`）。请按顺序合并 PR1 → … → PR6；前序合入后可 retarget 到 `master`。
