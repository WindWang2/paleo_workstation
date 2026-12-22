# #982 批 9：QGIS 图层/约束/版面边界结构化错误与源码闸清零

日期：2026-12-22
分支：`codex/issue-982-error-ratchet-and-gates`（基线 `origin/master` = `49bbb382`）

## 范围

1. 迁移 `src/qgis` 本次超冻结面的 15 个头至 **0 个** mutable `QString*` 错误出参（返回 `paleo::Result<T>` / `paleo::VoidResult` 或保留枚举多路分流的结构化字段），`horizonlayoutbatch::applyHorizon` 改为 `paleo::Result<ApplyStatus>`（1 点 → 0），`layoutexport.h` 收敛至其既有 **7 个**冻结 legacy 点位（不新增、不改其基线行）。
2. `docs/ERROR_CODES.md` 登记 12 个稳定宽分类 code（`mapping_invalid_argument` / `mapping_layer_unavailable` / `mapping_io_failed` / `mapping_edit_failed` / `mapping_spatial_query_failed` / `constraint_invalid_argument` / `constraint_io_failed` / `constraint_edit_failed` / `geostat_sample_failed` / `layout_snapshot_failed` / `layout_template_failed` / `mapping_operation_failed`）并说明复用 `mapping_polygonize_failed`；`errorKeyOut` 业务分流键移入 `Result.context["errorKey"]`（`need_raster`/`crs_mismatch`/`grid_mismatch`/`grid_too_large`/`cancelled`），调用方不再解析 message。
3. 迁移全部同步调用方（`compositionworkflow`、`constraintimport`、`constraintwellfactors`、`registration`、`wellfaciesworkflow`、`wellsitingworkflow`、`constraintfactorjobs_factor`、`constraintworkflow`、`mappinghierarchy`、`wellpredictionreview`、`constraintfactorjobs_geostat`、`evidenceinteraction`、`faciesmappingworkflow`、`mappingworkbench_consistency`、`mapversioncontroller`、`mapversioncontroller_async`、`mappingevidencereview`、`mappingworkbench_impact`、`mappingworkbench`、`mappingworkbench_compose`、`mappingworkbench_polygonize`、`mappingworkbench_predict`、`constraintfactorjobs_contours`、`mapexport`、`layouttemplatelibrary`、`horizonbatchexport` 等）；需要兼容旧 `bool`/`QString*` 门面处用局部 `toLegacyBool` 桥接，`EditCopySourceInfo` 保留 `valid=true` + `topologyFailedOut=true` 契约，`BoundaryImportOutcome` 以 `{status, message}` 值承载。
4. 源码闸与测试归属收口：
   - `signal_ownership`：`DataListPanel` 新增薄包装 `notifyOpenAssetWithViewRequested` 发射信号，菜单 lambda 改调成员方法。
   - `qskip`：14 条因目录迁移失效的基线路径重定位到子目录新路径，`:sha16:count` 逐字不变；`tests/services/tst_areainventory.cpp` 的真实 D 盘数据校验跳过补 `[data]` 原因类别。
   - `command_view_routing`：`docs/progress/ui-ia-u3-cmd-routing-20261208.md` 修正 10 条路由证据并补 `map.drawSeismicSection` 行（真实 snippet 取自 `src/app/plugins/seismicfeatureplugin_datalist_draw.cpp`），计数同步。
   - `--transitive` / `ui_qtwidgets_notes`：给 `src/qgis/factorcontour.cpp`、`src/qgis/mappingjobops.cpp`、`src/workflow/inversionnativestream.cpp`、`src/workflow/faultsurfaceworkflow.cpp` 补直接 include 消间接重头链；把 `m_sectionCaptureTool` 析构段从 `paleomainwindow.cpp` 移入 `src/ui/paleomainwindow_sections.cpp` 新方法 `teardownSectionCaptureTool()`，删去 `paleomainwindow.cpp` 的 `qgis/seismicsectiontool.h` include。
   - `giant_lib`：12 个 `src/ui/workspace` 文件（6 `.cpp` + 6 `.h`）从 `paleo_ui_shell_obj` 迁到具名域子库：`datatableview`/`imagerefview`/`map2dview` → `paleo_ui_common_obj`（`paleo_domain_ui_wells.dll`），`officedocumentview`/`workspaceviewloaders` → `paleo_ui_preview_obj`（`paleo_domain_ui_workspace.dll`），`stratigraphycorrview` → `paleo_ui_stratigraphy_obj`（`paleo_domain_ui_wells.dll`）；同步导出宏（`PALEO_DOMAIN_UI_WELLS_EXPORT` / `PALEO_DOMAIN_UI_WORKSPACE_EXPORT`）并给 4 个跨 DLL loader 自由函数补导出宏。`paleo_ui_shell_obj` 链接三个接收目标，既有 `paleo_ui_shell` 调用方经传递闭包零改动。
   - `test_modules`：更新 `tests/test-modules.json`（47 模块 / 747 条唯一逻辑测试，5 项随 CMake 归属变化的 owner 同步），ctest `test_modules` 由红转绿。
   - `i18n` / `l10n` / `ts_stale`：lupdate 补齐新增源串（仅插入新块，不重排旧块），zh/en 键集一致（各 14,726 distinct keys，en 新块补英文翻译，zh 0 unfinished），`Map2DView` 译文「同步视野」按禁用词表改为「同步显示范围」（与相邻源串「与同频道二维地图同步显示范围」一致；`<source>` 不变）。
   - 测试：`tests/tst_layoutexport.cpp` 新增 `qgisWrapperResultCodesSeparateErrorsFromBusinessStatuses`；`tests/domain/tst_result.cpp` 新增 `workerFailureCodeIndependentOfMessage`（用 `QPromise` + `takeFutureResult` 实测 worker 异常 message 改变而 `code` 不变）。

## #982 验收对账

| 验收标准 | 代码与测试证据 | 本地实测结果 |
|---|---|---|
| 代表性 DS 失败保留稳定错误码和原因链 | `DataCatalog::addVersionResult` 等 DS 边界返回 `Result`：`code`（`catalog_conflict`/`catalog_not_found`/`catalog_invalid_argument`）+ `context`（`versionId`/`assetId`/`fileName`），既有 `tests/catalog/tst_catalog.cpp:3175` 起断言 | `tst_catalog` Passed 25.82s |
| 代表性 worker 失败保留稳定错误码且不抛入 GUI 回调 | `paleo::jobs::takeFutureResult`（`src/services/jobrunner_types.h`）把 `QUnhandledException`/`std::exception`/未知异常全部归一为 `code()=="job_future_exception"`；`JobRunner` worker 异常走失败态上 UI | `tst_jobrunner` Passed 1.42s（含 `exceptionCrossesWorkerToCommit`）；`tst_result` Passed 0.54s（含新槽） |
| 代表性 workflow / QGIS 封装边界错误码与原因链、异常不进 GUI 回调 | 批 9 迁移函数返回 `Result` code + `context["operation"]`/`layerId`/`path`/`errorKey`；`horizonlayoutbatch::applyHorizon` 把异常捕获转 `layout_snapshot_failed` error，业务状态 `LayoutGone` 走 `ok`（`hasValue()==true`） | `tst_layoutexport` Passed 12.64s（含新槽 `qgisWrapperResultCodesSeparateErrorsFromBusinessStatuses`）；`tst_mappingworkbench` Passed 359.88s；`tst_mappingimpactanalyzer` Passed 1.92s（`errorKey` 分支消费方） |
| 展示文案变化不改变流程分类 | `tst_result::workerFailureCodeIndependentOfMessage` 实测两种不同 `what()` 文案返回同一 `code`；`mappingworkbench_impact.cpp:453` 按 `context["errorKey"]` 而非 `message` 分支 | 上述新槽与影响分析测试通过 |

**遗留说明（不夸大）**：`tools/error-api-baseline.txt` 的存量冻结基线仍为 **1094 点 / 293 文件**（本批未动该文件），初冻只缩不涨——`新增文件 0、超冻结 0、可收紧 0、可收缩 0`。历史存量点位的彻底清零仍按后续批次推进，本 PR 收口的 #982 三条行为验收与 ratchet 防新增闸均已达成。

## 基线变化（全部只缩不涨 / 纯路径对齐）

- `tools/error-api-baseline.txt`：未改（1094 == baseline）。
- `tools/giant-lib-sources-baseline.json`：未改（`paleo_ui_shell` 61 源与基线一致、无新增）。
- `tools/transitive-baseline.txt`：`heavy_edges` 45→43、`heavy_tus` 36→35（只下调；`ui_qtwidgets_notes` 4 不变）。
- `tools/file-budget-baseline.txt`：仅 4 处下调 `generateCartographicWork` 330→328、`constraintwellfactors.cpp` 1381→1380、`registerEditingVersion` 269→268、`wellsitingworkflow.cpp` 1529→1527；阈值 1000/200/180 未动，311 项总数不变，`新增 0 / 回升 0 / 可收紧 0 / 可收缩 0`。
- `tools/qskip-reason-baseline.txt`：14 行仅路径迁移（哈希与计数不变），现 90 == baseline 90。
- 未改 `docs/ci/known-reds.json`、`tools/env_redset.json`、`tools/documented_redset.json`、`layering-baseline.txt`、`qgs-audit` / `qgis-spread` 基线。

## 本地验证（实际执行命令与结果）

环境：Windows 11 / MSVC 2022 (`14.38.33130`)，warm 模块化 `.build/win-dev`（RelWithDebInfo `/MD /Z7`）。因本机中文 MSVC `cl` 默认按 GBK 输出 `/showIncludes` 而 `rules.ninja` `msvc_deps_prefix` 为 UTF-8，构建脚本内调用 `SetConsoleOutputCP(65001)` 使 Ninja 正常记录头依赖（重编后实测 `datatableview.cpp.obj` `#deps` 0→249）；并用 `CCACHE_DISABLE=1` 规避 WinGet MinGW ccache 崩溃；改头后按传递 include 闭包清理受影响旧 `.obj` 再增量重编。

- 源码闸（ci.yml `Source gates` 全量脚本 + 附加闸）：
  - `python -B tools/check_error_api.py --strict` 与 `--selftest`、`--symbol-audit`、`--link-audit`、`--qgs-audit --strict`（13 == baseline）、`check_qgis_spread.py --strict`（14 == baseline）等：rc=0。
  - `python -B tools/check_giant_lib_sources.py --strict`：rc=0（`paleo_ui_shell` 61 源与基线一致）。
  - `python -B tools/check_layering.py --transitive --strict --qgis-include <QGIS include>`：rc=0。
  - `python -B tools/check_file_budget.py --strict`：rc=0（阈值未放宽）。
  - `python -B tools/check_l10n.py` 与 `--selftest`、`check_ts_stale.py`、`sync_en_ts_skeleton.py --check`（zh=14726 en=14726）、`check_i18n.py`、`check_qskip_reasons.py --strict`、`check_command_view_routing.py`、`check_signal_ownership.py`：全部 rc=0。
- ctest 脚本闸（非 `tst_` 项，真 `ctest` 串行 `-j1`）：
  - `ctest --test-dir .build/win-dev -R "<97 个非 tst_ 名称正则>" -j1 --output-on-failure --timeout 300`（跑前 `ctest -N -R` 核实 `Total Tests: 97`）：**100% tests passed, 0 tests failed out of 97**，wall 164.62s（含 `error_api*`、`qgs_audit`、`qgis_spread*`、`qskip*`、`test_modules`、`signal_ownership`、`command_view_routing`、`l10n`、`check_ts_stale`、`file_budget*`、`layering*`、`composition_root*`、`test_manifest*`、`paleo_dev_ps1_selftest`/`_windows_compat` 等）。注：`paleo_dev_ps1_*` 两项在 PATH 中 Anaconda Python 排于 OSGeo4W `python.exe` 之前时通过（本机已知驱动口径），脚本内私有 `TEMP`。
- 编译：
  - 受影响物理目标增量构建 `cmake --build .build/win-dev --parallel 8 --target <65 个物理测试目标 + paleo + 接收方 obj/DLL>`：最终增量 rc=0，wall 34.0s；此前全量受影响构建 `[292/292]` 链接完成 rc=0（含 `paleo.exe`、`paleo_shell.dll`、`paleo_domain_ui_wells.dll`、`paleo_domain_ui_workspace.dll`）。并行度 8 ≤ `-j8`。
  - 若缺失头依赖 `.ninja_deps` 条目，需先删受影响 `.obj` 再编（本批已做，避免陈旧 `.obj` 与新 DLL 混链）。
- C++ 逻辑测试（非 `perf` 标签，`-j1` 串行）：
  - 选集：按 `CTestTestfile.cmake` `LABELS` 排除 `perf` 标签（遵循 ci.yml `-LE perf` 口径），按 layout/mapping/constraint/facies/factor/geostat/evidence/mapversion/registration/wellfacies/wellsiting/panels/dataquery/viewregistry 正则加 shell/workspace/`tst_result`/`tst_catalog`/`tst_jobrunner`/`tst_taskservice` 精确项共 **118 个逻辑测试**（`ctest -N -LE perf -R` 实测匹配 **118**，`ctest` 逐项进程，沙箱由 CTest 属性提供）。
  - 合并跑结果：`ctest -R <正则> -LE perf --output-on-failure -j1 --timeout 300` wall 1130.24s → **112 passed / 6 failed**。
  - 无负载串行复跑 6 红：其中 `tst_singlefactor_store` 复跑 **Passed 6.92s**（首跑为外部 `osgeo4w/bin/sqlite3.exe` 子进程尚未写完 WAL 即断言的进程时序抖动，stderr 含 `QProcess: Destroyed while process ... sqlite3.exe is still running`；`tests/io/tst_singlefactor_store.cpp` 与 store 代码在 PR1 diff 中零改动）。其余 5 个在安静串行下确定性复现，均为**本机/master 既有失败、不在 PR1 改动面**：
    - `tst_taskservice`（1 红：`parallelForInSaturatedPoolCompletesWithinBudget` `poolContextMatches` false，PR1 对 `tests/ui/tst_taskservice.cpp` / `parallelfor.h` / `paleotaskservice.cpp` diff 为空）。根因已查明：`src/services/parallelfor.h` 普通 `inline` 函数内 `static thread_local` 在 MSVC 多 DLL 下每个二进制模块各一份，`TaskRunner`（`paleo_runtime.dll`）写的 TLS 槽与测试 exe 内联读的 TLS 槽不是同一个——master 模块化构建缺陷，归 #976 在 PR2 修复并实测转绿。
    - `tst_panels`（2 红：`mainWindow_catalogOpenFailureSurfacesInStatusbar` 找不到 `statusCatalogError`、`dataPage_columnWidthPreservesFilenameOnShrink` `col1W=0`）。`statusCatalogError` 所在 `paleomainwindow_attach*.cpp`、`dataTree` 所在 `datalist.cpp`、`tests/tst_panels.cpp` 在 PR1 diff 中均为空；且 pre-PR1 的 CI run `50587591650` 与 `50589306112`（无 PR1 代码）Linux 车道同样报 `tst_panels` 失败。
    - `tst_nativeevidenceguard`、`tst_composeattribution`（各槽位后 `0xc0000409` fail-fast 退出；stderr 有 `QFontDatabase: Cannot find font directory .../qt6/lib/fonts`、GDAL `dfMax should be strictly greater than dfMin` 等；`*nativeevidence*`/`*composeattribution*` 及对应测试文件在 PR1 diff 中均为空）。
    - `tst_wellfaciesagent`（首槽 `processCrashAfterJoblessSuccessRestoresCachedResultWithoutHttp` 子进程 `exitCode()=-1073740791 (0xc0000409)` 而非预期 73 后退出；`tests/tst_wellfaciesagent.cpp` 与 `*wellfaciesagent*` 在 PR1 diff 中为空；pre-PR1 CI 两次 Linux run 同样报 `tst_wellfaciesagent` 失败）。

## 未覆盖项

- 未在本机跑全部 839 个 ctest 项（`-j1` 全量耗时过长）；覆盖为 97/97 非 `tst_` 脚本闸 + 118 个受影响非 perf 逻辑测试及其中失败项的独立复跑。5 个确定性基线/环境红的处置不依赖扩大任何豁免名单。
- `perf` 标签测试按 CI `-LE perf` 口径未纳入功能回归集（本仓 `tst_panels` 非 perf 已如上说明）。
- worktree 未配置 `vendor/ranuts-document`（`PALEO_OFFICE_EDITOR` 为空，configure 提示 `office-editor` 缺失）：6 个迁移视图文件（含 `OfficeDocumentView`）正常编译链接并随 `paleo.exe` 链接通过，但未跑 Office WASM 运行时预览测试。
- 托管 CI 未作为本 PR 验收依据（#955 另行按用户授权的只读 CI 权限排障）。本机全局未新建 junction；`module-sources.json` 与 `test-modules.json` 已用仓库脚本重生成并通过 `--check`。
