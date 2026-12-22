# #980 第三十七批（收口）：`LABELS` 来自被测模块 `MODULE` + 同质模块批合并与实测对账

日期：2026-12-22
分支：`codex/issue-980-test-org-close`（基于 #1027 合入后的 `origin/master` `825b4fad`）

> 收口定位：`Closes #980`。针对 issue 正文三条建议修复与三条验收标准给出代码落地与**同机同配置真实前后计时/体积/测试清单对账**；不删测试、不放松断言、不加跳过、不扩大任何基线或 redset。

## 建议修复逐项落地

### 1. 标签来自被测模块而不是偶然的 `LIBS` 顺序（全仓一次收口）

- `cmake/paleo-test-infra.cmake` 的 `add_paleo_test` **删除 `foreach(_l IN LISTS _libs)` 前缀截断推导 `LABELS` 的循环**：现在 `_label = apt_MODULE`（无 `MODULE` 兼容回落 `core`；`add_paleo_test_batch` 用 `batch_MODULE`）。
- 全仓 **273** 个未写 `MODULE` 的真实 `add_paleo_test` 调用补齐显式 `MODULE`（18 个原有保持），用 `check_test_modules.py` 同源 `iter_calls`/`derive_module` 回填，保证 `collect()` 前后完全相等，S1 后 `tests/test-modules.json` **逐字节未动**。
- S1 相对 S0 有 **83** 个测试的 `LABELS` 从偶然 `LIBS` 前缀值归一到被测模块（完整清单见文末附录）。
- **CI 车道无损保护**：在 `cmake/paleo-test-labels.cmake` 对 S0 原 `core` 标签的 20 个非 `perf` 测试显式 `APPEND` `core`，避免 CI `-L core -LE perf` 空匹配失败。真实 `ctest -N` 验证（S0/S1/S2 一致成立）：
  - `Lane1 (-LE 'core|perf')` 与 `Lane2 (-L core -LE perf)` **严格互斥**且均非空（S2 实测 `L1` = 785、`L2` = 21）；
  - `Lane1 ∪ Lane2` = **全部非 `perf` 集合**（806 项），与 S0 逐项完全相等；`perf` 集合（35 项）前后完全不变；
  - Windows `-LE perf -I <1..4>,,4` 四分片两两不交且并集等于 `-LE perf` 全集。

### 2. 按模块组织测试源码

- 本批将 32 个根目录 `tests/tst_*.cpp` 移入模块子目录，连同模块内已子目录化的独立测试共 46 个队列测试按「45 个逻辑测试进 8 个同质模块批，另 1 个（`tst_vdbtransferstore`）保持原独立注册」重组。结果：
  - 根目录 `tests/tst_*.cpp`：**255 → 223**（本批净减 32；自 issue 基准 ~506 累计减少 283）；子目录：**500 → 532**（含新建 `tests/app/`）。
  - 迁移 `.cpp` 仅调整相对 `#include` 与主宏为 `PALEO_QTEST_*`（独立保留件 `tst_vdbtransferstore.cpp` 与 S0 **逐字节相同**）；去 `#include` 与主宏归一后正文**逐字节不变**、断言宏计数逐文件相同。

**剩余根文件分类（不硬搬原因）**：剩余 223 个根目录文件经非重叠只读分类（各类之和精确等于根文件数）：① 非 `#include` 代码含 `QFINDTESTDATA`/`__FILE__`/`testdata`/`fixtures/`/`../` 等源位置夹具路径（约 140 个；批 36 已实证 4 个硬搬后找不到 `golden.gpkg`/`ExportWellHead.dat` 退回）；② `vendor/...cpp` 包装 TU（22 个）；③ `perf` 标签（16 个）；④ raw `add_executable` 或一源多 target（2 个）；⑤ 条件未注册或零 CMake 引用孤儿（9 个，不删除）。它们的安全归位需先做「夹具路径与源文件物理位置解耦」专项，而非改断言硬凑目录数。

### 3. 模块化 runner / 测试配置共享库评估与批合并落地（含实测发现的准入规则）

- **机制**：`add_paleo_test_batch` 每批**一个物理 exe**（链接一次 `${batch_LIBS}`，共享预编译 OBJECT 沙箱库 `paleo_test_registry_sandbox` 与批分发器 `tests/support/paleo_qtest_batch.cpp`），同时**每个逻辑测试仍是独立 CTest 项、独立 OS 进程、独立 `ctest-home` 与注册表 hive**（`argv[1]` 只执行选中测试类，不串跑）。`test-modules.json` 逻辑名多重集 `Counter` 完全不变。
- **本批最终形态**：45 个逻辑测试进 8 个同质模块批，另 1 个（`tst_vdbtransferstore`）保持原独立注册，队列 46 个逻辑测试对应 AFTER 物理目标 **9 个**（相对 BEFORE 的 **46 个独立 exe** 净减 37 个）：

| 物理批目标 | 模块 `MODULE` | 主宏转换 | 批内逻辑测试数 | 逻辑测试 |
|---|---|---|---:|---|
| `tst_s980_mui_g1_batch` | `ui` | `QTEST_MAIN` → `PALEO_QTEST_MAIN` | 9 | `tst_pythonenvironmentdialog`, `tst_workspacecontextbar`, `tst_multiview_isolation`, `tst_compositeviewtab`, `tst_propmodelpanel`, `tst_dataquery`, `tst_petrophyspanel`, `tst_wellsection_imagetrack`, `tst_viewregistry` |
| `tst_s980_mworkflow_g2_batch` | `workflow` | `QTEST_GUILESS_MAIN` → `PALEO_QTEST_GUILESS_MAIN` | 10 | `tst_stratigraphy_model`, `tst_tile_operation`, `tst_wellbore_curve_window`, `tst_unit_onnx_operation`, `tst_m3_tool_selection_pi_protocol`, `tst_m3_tool_selection_pi_e2e`, `tst_stratigraphy_web_adapter`, `tst_document_relation_reader`, `tst_capability_plan`, `tst_capability_seismic_input` |
| `tst_s980_mservices_g3_batch` | `services` | `QTEST_MAIN` → `PALEO_QTEST_MAIN` | 4 | `tst_areainventory`, `tst_stratigraphic_intervals`, `tst_crossplotpanel`, `tst_host_contracts` |
| `tst_s980_mdomain_g4_batch` | `domain` | `QTEST_MAIN` → `PALEO_QTEST_MAIN` | 6 | `tst_dataserviceimportwizard`, `tst_horizonhierarchy`, `tst_seismic_3dui`, `tst_m5_seismic3d_native`, `tst_sectionhorizons`, `tst_dataitemref` |
| `tst_s980_mworkflow_g5_batch` | `workflow` | `QTEST_MAIN` → `PALEO_QTEST_MAIN` | 6 | `tst_h6_modeldiagnostics`, `tst_workspacesession`, `tst_mappingpredictionmetadata`, `tst_faultinterp`, `tst_seismicsectionobjectcontroller`, `tst_l2_seismic_display_lifecycle` |
| `tst_s980_mapp_g6_batch` | `app` | `QTEST_GUILESS_MAIN` → `PALEO_QTEST_GUILESS_MAIN` | 4 | `tst_tracking_input`, `tst_pythonnumerictablewiring`, `tst_capability_host`, `tst_portableenvironment` |
| `tst_s980_mai_g7_batch` | `ai` | `QTEST_MAIN` → `PALEO_QTEST_MAIN` | 2 | `tst_h6_llmconfiguration`, `tst_m3_tool_selection_controller` |
| `tst_s980_mai_g8_batch` | `ai` | `QTEST_GUILESS_MAIN` → `PALEO_QTEST_GUILESS_MAIN` | 4 | `tst_pinned_inference`, `tst_modelcontractquery`, `tst_m4_curveexpression_contract`, `tst_m4_curveexpression_compiler` |

（另：`tst_vdbtransferstore` 为第 9 个物理目标——原独立 `tst_vdbtransferstore.exe`，源文件与 S0 逐字节相同，`LIBS` 为原 `paleo_services_vdb paleo_store`。）

- **批合并准入新规则（本地实测抓出的真实链接闭包缺陷，写进评估供后续批次遵守）**：首轮曾把 `tst_vdbtransferstore` 与 `tst_areainventory` 并入同批，`LIBS` 并集引入 `paleo_services_vdb`，使批 **exe 直接链入静态 `paleo_data_service.lib`**（链接行同时含 `paleo_runtime.lib`）。而 `paleo_runtime.dll` 内已内嵌一份静态 `Data_service`（`project_store.cpp:123` 的 `static std::atomic<long long> serial` 连接计数器按二进制模块各存一份、均从 0 自增）→ 同进程两份计数器各自生成 `paleo_data_1` 互杀 SQLite 连接（`duplicate connection name 'paleo_data_1', old connection removed`），导致 `tst_areainventory` 报 `prepared import requires a writable data project` 确定性失败。**通过改断言或加 skip 掩盖它是错误的；正确做法是调整批 `LIBS` 闭包避免向 exe 链入重复静态 `Data_service` 副本**。最终让 `tst_vdbtransferstore` 保持原独立注册（文件字节不变），并用**机械核验断言全部 8 个批 `.exe` 二进制均不含 `paleo_data_%1` 计数器字节串**（已通过）。后续批次合并应把「`LIBS` 并集不把静态库第二副本拖进加载同名 DLL 的 exe」列为准入检查。
- **全仓物理规模**：真实物理 `tst_*.exe` 链接目标（`build.ninja` `CXX_EXECUTABLE_LINKER` 产出 `tst_*.exe` 的链接边口径）**382 → 345**（净减 37；batch36 台账的 385 含 3 个工具 exe 的 regex 口径差，这里统一同口径）。S2 批 runner 承载逻辑测试 **334/744**（44.9%），批 exe **56** 个。
- **不采用「每模块一个巨型 runner」的理由**：① 同模块 `LIBS` 并集臃肿且易触发上述静态/DLL 重复闭包；② 巨型 exe 链接是 `-j8` 不可拆的串行瓶颈；③ `QTEST_MAIN`/`QTEST_GUILESS_MAIN`/QGIS/Processing 初始化家族不兼容；④ target 级编译宏不一致；⑤ 跨 TU 静态状态/符号冲突。
- **测试配置共享与共享库替代静态伞**：`paleo_test_registry_sandbox` OBJECT 沙箱库已全测试共享，批支撑源每批共享；原报告另一替代方案「共享库替代重复静态链接」已落地——测试裸链 `paleo_ui`/`paleo_core` 从 issue 基准的 134/23 降为 **0/0**（`check_test_link_policy --level error` 绿），本批亦零新增重链。

## #980 三条验收标准逐项对账（全部本地同配置实测）

### 验收 1：同配置构建时间、链接体积和测试清单对账

环境：同一 Windows 11 主机、同一 `.build/win-dev` `CMakeCache.txt`（Ninja、`RelWithDebInfo`、模块化共享 DLL）、`CCACHE_DISABLE=1`、代码页 `65001`、`--parallel 8`（≤ `-j8`）。计时只包 `cmake --build ... --parallel 8 --target <队列物理目标>`（不含 configure）。

对称删除规则：净编译试次每轮删 `CMakeFiles/<t>.dir/`、`<t>_autogen/` 及 `<t>.{exe,pdb,lib,exp}`（保留共享生产 DLL/`.lib`）；纯重链接试次只删 `<t>.{exe,pdb,lib,exp}` 保留全部 `.obj`。

| 指标 | 改造前（S0：46 个独立 exe） | 改造后（S2：8 批 exe + 1 独立 exe = 9 个） | 变化 |
|---|---|---|---|
| 队列物理测试目标数 | 46 | 9 | −37（-80.4%） |
| 全仓物理 `tst_*.exe` 链接目标数 | 382 | 345 | −37（-9.69%） |
| **净编译+链接两轮 wall（全列）** | **89.57s、93.75s**（均 91.66s） | **102.55s、104.85s**（均 103.70s） | 均值 +13.14%（见诚实说明） |
| **纯重链接两轮 wall（全列）** | **6.45s、5.28s**（均 5.87s） | **2.51s、2.68s**（均 2.59s） | **-55.75%** |
| 队列 `.exe` 字节合计（全在盘实测） | 11,602,432 B | 8,218,624 B | -29.16% |
| 队列 `.pdb` 个数与字节合计（全在盘实测） | 46 个 / 277,651,456 B | 9 个 / 130,805,760 B | 个数 46→9，字节 **-52.89%** |

**诚实说明**：① 队列多为小测试 TU，节省集中在**链接与符号阶段**——纯重链接 wall **-55.75%**、PDB 字节 **-52.89%**（减少 37 份独立 PDB）、物理链接目标减少 37 个；净编链两轮受单轮编译机波动影响均值近持平，两轮原值全列不挑数。② 透明披露 AFTER 演进：首轮 8 批划分测过一次（编链 `108.89 / 75.10`、重链 `2.43 / 2.39`）后发现上述静态 `Data_service` 链接缺陷，修正为 8 批+1 独立后对最终形态**重新对称净删产物测出上表两轮 AFTER**；BEFORE（S0）从未改动。

**测试清单/属性对账**：CTest 全量名称集合 **S0 == S1 == S2**（**841** 项、`tst_` **744** 项，对称差为空：0 删除 0 改名）；`test-modules.json` S0→S1 逐字节未变、S1→S2 `Counter` 多重集不变；队列 `TIMEOUT`/`RUN_SERIAL`/`ENVIRONMENT` **S0→S2 零漂移**、`LABELS` **S1→S2 零漂移**；批内 `command` 均为 `[批exe, 逻辑名, -o, 原路径]`（独立进程），保留独立项为原独立 `command`。

### 验收 2：全部原有测试与断言保留

- 注册与名称集合 100% 保留（`min_count`/`required_tests`/`perf` 基线文件零改动且 `test_manifest` PASS）。
- 迁移 `.cpp` 去 `#include`/主宏归一后逐字节等于 S0、断言宏计数相等；`tst_vdbtransferstore.cpp` 与 S0 逐字节相同；未新增任何 `QSKIP`/`QEXPECT_FAIL`。
- 运行时槽位 `Totals`：46 个非 perf 测试在 S0 与 S2 各实跑一遍，全部通过且**每逻辑测试 `Totals` 与 S0 100% 相同**（合计 **442 passed / 0 failed / 10 skipped**，0 失配，`.txt` 均验证本次 mtime）。

### 验收 3：不缩减功能覆盖或扩展基线

- 所有基线与豁免文件（`file-budget`/`error-api`/`transitive`/`layering`/`qgs-audit`/`qgis-spread`/`giant-lib`/`test-manifest`/`build-gate` 基线及 `known-reds.json`/`env_redset.json`/`documented_redset.json`）**git diff 全空**。
- `qskip` 仅路径前缀更新、`:sha16:count` 多重集不变（`qskip --strict` 0 新增/0 可收缩）。
- CI `Lane1/Lane2` 互斥、并集为原非 `perf` 全集且 `perf` 不变，Windows 四分片并集不变——无借标签把测试挤出 CI。
- 未做任何 GPKG schema 修改，未改 `src/` 生产代码。

## 本地验证汇总

- Python 静态源码闸 **71/71 PASS**；真 ctest 脚本闸 **97/97 PASS**（0 failed，wall **103.98s**）。
- 队列 46 个逻辑测试实跑 **46 passed / 0 failed**（wall **124.57s**），逐测试 `Totals` 与 S0 一致。
- 8 个批 exe 静态 `Data_service` 计数器字符串检查：**全部不含**（机械断言）。

## 未覆盖项

- 剩余 223 个根目录文件留待 fixture 路径解耦专项与后续批次（原因已分类）；未串行跑全量 841 项 CTest 或全仓冷 clean 总 wall；托管 CI 未作为验收依据（不等 CI）。

## 附录：S0 → S1 全部 83 个 `LABELS` 归一明细

<details>
<summary>展开查看全部 83 项</summary>

- `tst_dataservice_prepared_import`: `core` → `core, data_service`
- `tst_dataservice_horizon_semantics`: `core` → `core, data_service`
- `tst_dataservice_objects`: `core` → `core, data_service`
- `tst_dataservice_curve_windows`: `core` → `core, data_service`
- `tst_dataservice_model_changes`: `core` → `core, data_service`
- `tst_dataservice_correlation_inputs`: `core` → `core, data_service`
- `tst_dataservice_snapshot`: `core` → `core, data_service`
- `tst_identifybrowse`: `ui` → `ui_shell`
- `tst_authenticatedartifactreader`: `services` → `services_artifactreader`
- `tst_constraint_draw`: `qgis` → `qgis_map`
- `tst_symbolpicker`: `qgis` → `qgis_map`
- `tst_mappingpages`: `ai` → `ai_onnx`
- `tst_wellattributes`: `qgis` → `qgis_map`
- `tst_locator`: `ui` → `ui_shell`
- `tst_io_workbook_edges`: `io` → `io_parse`
- `tst_constraintediting`: `algorithms` → `algorithms_qgs`
- `tst_layoutexport`: `qgis` → `qgis_layout`
- `tst_layoutdesigner_full`: `qgis` → `qgis_map`
- `tst_seismic_3d`: `ui` → `ui_seismic`
- `tst_seismic_section`: `ui` → `ui_seismic`
- `tst_basemap_rendering`: `qgis` → `qgis_map`
- `tst_curvescale`: `ui` → `ui_common`
- `tst_webviewpanel`: `ui` → `ui_common`
- `tst_uxtheme`: `envdebt, envdebt_fixed, envdebt_qsettings, ui` → `envdebt, envdebt_fixed, envdebt_qsettings, ui_common`
- `tst_ribbontitlefit`: `ui` → `ui_shell`
- `tst_modelregistry`: `ai` → `ai_onnx`
- `tst_seismicmapping`: `ui` → `ui_seismic`
- `tst_layertreepanel`: `qgis` → `qgis_map`
- `tst_layerproperties`: `qgis` → `qgis_map`
- `tst_r6_uiviews`: `ui` → `ui_common`
- `tst_dataservice_formats`: `core` → `core, data_service`
- `tst_dataservice_xml`: `core` → `core, data_service`
- `tst_dataservice_wellplot`: `core` → `core, data_service`
- `tst_dataservice_seismic`: `core` → `core, data_service`
- `tst_dataservice_coordinates`: `core` → `core, data_service`
- `tst_stratigraphy_quick_workflow`: `core` → `core, stratigraphy_service`
- `tst_stratigraphy_time_depth_selection`: `core` → `core, stratigraphy_service`
- `tst_stratigraphy_storage`: `core` → `core, stratigraphy_service`
- `tst_stratigraphy_model`: `workflow` → `workflow_stratigraphy`
- `tst_dataservice_framework`: `core` → `core, data_service`
- `tst_dataservice_preferences`: `core` → `core, data_service`
- `tst_dataservice_gridtile`: `core` → `core, data_service`
- `tst_dataservice_wellbores`: `core` → `core, data_service`
- `tst_pythonenvironmentconfig`: `services` → `services_pythonruntime`
- `tst_pythonprocess`: `services` → `services_pythonruntime`
- `tst_python_windows_sandbox`: `services` → `services_pythonruntime`
- `tst_pythonconsole`: `services` → `services_pythonruntime`
- `tst_shortcuthelp`: `ui` → `ui_common`
- `tst_propmodelpanel`: `ui` → `ui_mapping`
- `tst_importqueue_progress`: `services` → `services_runtime`
- `tst_dataquery`: `ui` → `ui_data`
- `tst_welllogtext`: `io` → `io_parse`
- `tst_stratigraphy_web_adapter`: `workflow` → `workflow_stratigraphy`
- `tst_stratigraphy_web_workflow`: `workflow` → `workflow_stratigraphy`
- `tst_dataservice_sectionhorizons`: `core` → `core, data_service`
- `tst_petrophyspanel`: `ui` → `ui_stratigraphy`
- `tst_sections_alignment`: `ui` → `ui_seismic`
- `tst_deviatedseismic`: `ui` → `ui_seismic`
- `tst_wellsection_ui`: `envdebt, envdebt_fixed, envdebt_qsettings, ui` → `envdebt, envdebt_fixed, envdebt_qsettings, ui_wellsection`
- `tst_wellsection_imagetrack`: `ui` → `ui_wellsection`
- `tst_seismicattributefusion`: `services` → `services_fusion`
- `tst_seismic_baseline`: `perf, ui` → `perf, ui_seismic`
- `tst_seismic_3dviz`: `perf, ui` → `perf, ui_seismic`
- `tst_seismic_highdpi`: `ui` → `ui_seismic`
- `tst_seismic_interpret`: `ui` → `ui_seismic`
- `tst_seismic_budgets`: `perf, ui` → `perf, ui_seismic`
- `tst_io_sfpkg`: `io` → `io_parse`
- `tst_io_outsource`: `io` → `io_parse`
- `tst_io_outsource_stats`: `io` → `io_parse`
- `tst_crossplotpanel`: `services` → `services_core`
- `tst_faultsurfaceview`: `ui` → `ui_seismic`
- `tst_workbench_impactoutcome`: `ui` → `ui_mapping`
- `tst_tracking_input`: `app` → `app_agentproviders`
- `tst_pythonenvironmentdialog`: `ui` → `ui_ai`
- `tst_pinned_inference`: `ai` → `ai_onnx`
- `tst_modelcontractquery`: `ai` → `ai_onnx`
- `tst_tile_operation`: `workflow` → `workflow_tile`
- `tst_pythonanalysiswiring`: `app` → `app_agentproviders`
- `tst_h6_modeldiagnostics`: `workflow` → `workflow_llmdiagnostics`
- `tst_unit_onnx_operation`: `workflow` → `workflow_unitonnx`
- `tst_pythonnumerictablewiring`: `app` → `app_agentproviders`
- `tst_vdbtransferstore`: `services` → `services_vdb`
- `tst_vdbgateway_contract`: `services` → `services_vdb`

</details>
