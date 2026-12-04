# issue 批次 2026-12-04（io / 闸门）

分支 `codex/issues-io-gates`。基线 `62730382`（`origin/master`）。未 push，未开 PR，未合并。

本仓验收不看托管 CI。下面的「通过」只指本工作树里实际跑过的命令。

## 命令

工作树内 `-B build` 的对象目录达到 246 字符，超过 `CMAKE_OBJECT_PATH_MAX` 250，`cl` 报 C1083。随后改到短路径 `C:\b-io1126`。

```
cmake -S . -B C:\b-io1126 -G Ninja -DCMAKE_BUILD_TYPE=Release -DQGIS_PREFIX=C:/Users/wangj.KEVIN/projects/paleo_workstation/vendor/osgeo4w
```

配置成功（约 62.6s）。`cmake --build C:\b-io1126 -j8 --target tst_import` 第一次停在 `paleo_pi_supply`：`find_program` 选中 OSGeo4W `bin/python3.exe`，工作目录被当成 prefix，`ModuleNotFoundError: No module named 'encodings'`。`cmake/extra-seismic.cmake` 已写明该解释器单独启动找不到标准库。用宿主 `C:/ProgramData/anaconda3/python.exe` 作为 `-DPALEO_PYTHON3` 重新配置后，`cmake --build C:\b-io1126 -j8 --target tst_import` 结束时打印 `BUILD_OK`（674 步，链出 `C:\b-io1126\tst_import.exe`）。

Python 闸（工作树根，2026-12-04 复跑，退出码都是 0）：

- `python tools/check_file_budget.py --selftest` → PASS（22 夹具）
- `python tools/check_file_budget.py --strict` → 超标 330（file 53 / fn 161 / long 116），baseline 330，新增 0，回升 0，可收紧 0，可收缩 0
- `python tools/check_qskip_reasons.py --selftest` → PASS（7 夹具）
- `python tools/check_qskip_reasons.py --strict` → 未分类文件 113，baseline 113，新增 0，回升 0，文本变化 0，可收紧 0，可收缩 0
- `python tools/check_notice_coverage.py --selftest` → PASS（4 夹具）
- `python tools/check_notice_coverage.py` → 随包组件 10，缺条目 0
- `python tools/check_layering.py --selftest` → 通过（含 io 角色与 3 个 paleo_data 夹具；夹具自身的 FAIL 行是预期输出）
- `python tools/check_layering.py --strict` → 无层违规；paleo-data-include 直连 93（baseline 93，新增 0，可收缩 0）

## 各 issue

### #1126 shp 族成员复制失败不得仍报 Imported — Fixes

改 `src/io/dataimport_folder.cpp` 的 `copyBundleMembersIntoVersion`：源侧存在的 `.shx` / `.dbf` / `.prj` 复制失败返回 false，并在 message 里写上失败文件名。跳过、幂等、以及新建 Imported 三条路径都改成失败结果。新建行且检查点有效时走已有 `rollbackFailedRow`，不删已在库的版本。同字节命中的外链版本没有受管目录时仍按原 dedup 成功返回。`linkExternal` 不要求拷贝。

测试 `tests/tst_import.cpp` 槽 `shapefileRequiredMemberCopyFailureIsNotImported`：计划建成后删掉 `f.shx`，期望 `Failed`、message 含「族成员复制失败」和 `f.shx`、目录里没有半套 `f.shp`。成功路径槽 `shapefileFamilyGroupsIntoOneItem` 未改语义。

运行（`QGIS_PREFIX_PATH` 指向 vendor OSGeo4W 的 `apps/qgis`，`QT_QPA_PLATFORM=offscreen`）：

```
C:\b-io1126\tst_import.exe shapefileRequiredMemberCopyFailureIsNotImported -o tst-import-slot.txt,txt
```

结果：`PASS   : TestImport::shapefileRequiredMemberCopyFailureIsNotImported()`，`Totals: 3 passed`，进程退出码 0。Qt 在槽结束后警告临时目录里有只读文件没删掉；断言已经确认工程目录没有 `f.shp` / `f.shx` / `f.dbf` / `f.prj`。该可执行文件是 WIN32 子系统，控制台看不到 QTest 横幅，结果写在 `-o` 文件里。

### #1125 SetFromUserInput 必须带 LIMITATIONS — Fixes

点名的 `nativereference.cpp`、`unitraster.cpp`、`seismicunitinput.cpp`、`wellpathpositions.cpp` 已经带 `SET_FROM_USER_INPUT_LIMITATIONS`，没有再改。生产代码里剩下的裸调用在 `src/io/wellsitinglayerstore.cpp`，已改为 `OSRSetFromUserInputEx(..., OGRSpatialReference::SET_FROM_USER_INPUT_LIMITATIONS_get())`，并包含 `ogr_spatialref.h`。全仓 `src` 检索后，生产调用（含未改动的 `src/workflow`）都带该限制。测试里的裸调用未改。

### #1027 解析 / 持久化 / 导入编排 — 不写 Fixes

没有搬迁 `src/io`。`tools/layering_vocab.json` 增加 `io_role_forbidden_includes`。文件头 8 行内出现 `// io 角色：解析|持久化|导入编排` 时，`check_layering.py` 按角色拒绝跨界 include；未标注的文件保持原样。已标注：解析（las/dlis/lis/segy/zip/encoding/welllogtext/sourceprobe/wellfileparsers/lasdoc），持久化（constraintstore），导入编排（dataimportservice）。`areamodel.h` 对 `lasdoc.h` 是 DTO 门面，未标注。`DataImportService` 已不再直接包含 `PaleoProjectStore`。编排器对 catalog/layermanifest、以及 constraintstore 对 paleoprojectstore 的包含是现有边界，没有移动。做不到全部分离，不写 Fixes #1027。

### #1122 规模闸扩到 src 各顶层 — Fixes

`tools/check_file_budget.py` 扫描 `src` 下每个直接子目录（不扫 `src` 根上的散文件）。文件 ≤1000、函数 ≤200 与原来的 ui 闸相同，没有放宽。当前超限文件写入 `tools/file-budget-baseline.txt`。新超限或超过冻结值变红；冻结值下降在 `--strict` 下也变红，以便下调。没有为了变绿去拆大文件。历史 `src/ui` 的 file/fn 冻结值没有上调。selftest 已更新。

### #981 超长物理行 — Fixes

同一检查器增加 kind `long`：物理行长度 > 180 的条数。先量过仓库：超过 180 的存量约 313 行 / 116 个文件，最长在 `src/services/pythonprocess_linux_lock.h`（约 4799）和 `src/services/pythongenerated.cpp`（约 950）。阈值 180 能挡住把函数压成一两百字符的单行规避，又把更长的表格/字符串存量冻进 baseline，而不是一次打红。新增超长行或条数回升变红，条数下降可收缩。selftest 含 (g)(h)。

### #1128 永久跳过必须带原因类别 — Fixes

没有把跳过测试记成通过，也没有删掉 3D/离屏 QSKIP 或断言。`docs/ci/known-reds.json` 只有性能项，不适合放 QSKIP 政策。新增 `tools/check_qskip_reasons.py`：`QSKIP` / `QEXPECT_FAIL` 调用文本须含 `[env]`、`[data]`、`[platform]`、`[gl]`、`[optional]`、`[known]` 之一。存量未分类调用按「文件 + 空白折叠后的 sha256 前 16 位 + 条数」冻进 `tools/qskip-reason-baseline.txt`（113 个文件）。新文件、条数回升、同条数改写变红；条数下降或文件消失是可收缩。`cmake/paleo-test-infra.cmake` 注册 `qskip_reasons`、`qskip_reasons_strict`、`qskip_reasons_selftest`。

### #1145 空壳 / 自证 / 完全重复 — Fixes

只删 issue 点名、且能对上当前源码的空壳或完全重复断言。没有删有独立生产断言的测试，没有做全仓审计（issue 自己也写了 253 个文件未读）。受影响的 Qt 目标没有在本工作树编译。

已处理：

- `tst_attrpanel` / `tst_chips` 的 `captureEvidence`；`tst_panels::uipolish_captureEvidence`（补了 `paleotheme.h`，键盘槽保留）
- `tst_correlation_full::nullImageTracksStillDrawChrome`
- `tst_sanitizer_budget` 的 `strictBuildKeepsBudgetsUntouched`、`sanitizerBuildRelaxesEveryBudget`（保留 `factorMatchesBuildMode`、`relaxIsLinearForEveryBudget`）
- `tst_domain_faciesclassification`：去掉容器自证赋值和与 `mutationDemonstration_paletteCycle` 重复的 12/13 色比较；默认契约和调色板循环保留
- `tst_wellsiting_workflow` 空 `cleanupTestCase`
- `tst_predict_challenger_r2::challenge5_remotePredictTransportNullHandling`（保留同文件其余 challenge5 与 `tst_remotepredictrouter`）
- `tst_fspath` 里 `std::filesystem::path(p) == p` 一行
- `tst_horizontrack` 里 `maxAlive <= 2` 一行（字段写入还在）
- `tst_wellcomposite` 空 `initTestCase`（`captureEvidence` 保留）
- `tst_h3_plan_outputs`：重复的 noVersion 重建，以及第二条相同的 `checkPlan(nodes, forkEdges())`（代码在 outputs，不在 publication）
- `tst_geostat_barrier_partition` 里抓错对象的 `expectReject(conflict, ...)` 一行
- `tst_batchjobqueue` 里对 `execBeforeCrash` 的第二次 `>= 1`
- `FactorPageTests::constructsWithNullServices`（Predict / Compose 的同名槽保留）
- `tst_decorations::disabledDecorationPaintsNothing`
- `tst_workflow_registration` 的 `initialState`、`nullLayerServiceFails`、`emptyParamsHandled`
- `tst_singlefactor_structural_unit` 的 `structuralBarrierAndDirectionProperties`、`mutationDemonstration_distinctModes`
- `tst_cache_io::writeGuardWaitSucceedsWhenReleased`
- `tst_datagraphpage` 的 `run2` 数据行
- `tst_g1_configcommit::restartCombinationNeverAutoEnablesUnverifiedPair`
- `tst_domain_importrows::mutationDemonstration_defaultOutcome`（`!= Imported` 挪到保留槽）
- `tst_catalog_catalogindex::mutationDemonstration_shaNormalization`
- `tst_dataopssidecar::missingSidecarIsNormalEmptyState`
- `tst_commitcoord` 内联 `catalogCommitPrecedesQgzWrite`
- `tst_aichat` 在精确列表比较之后的三条 contains
- `tst_evidencegraph` 连续两条相同的 `QVERIFY(!g.workTruncated)` 去掉一条
- `tst_metastore` 的恒真三元改为 `(void)m.all();`
- `tst_p4_onnx_prediction` 空 `cleanup()`

明确保留：`tst_previewmap_page::captureEvidence`，其他仍有断言的 `captureEvidence`，`tools/test_diag.ps1`、`probe_tests.py`、`test_qgis.ps1`，vendor Data_service 薄包装。

### #979 / #980 CMake 归位 — 不写 Fixes

#979 的「清单缺失被 EXISTS 静默跳过」已由 #942 收口。剩下的是 100 多个 `extra-*.cmake` 用 `target_sources` 把源文件挂到多个模块。把清单挪到模块 CMakeLists 会改变「并行分支只改 extra」的汇合方式，也可能改变链接集合，不能保证构建产物不变。#980 要求按模块合并测试可执行文件并给出链接体积对账；那会改变测试产物，本次不做。两处都没有改构建清单。

### #970 Data Service 宿主边界 — Fixes

没有改写其余会话。`src/ui/pages/datalist_modelnav.cpp` 已经走 `paleo::inventory::readAreaInventory`，且不包含 `paleo_data/service.h`，未改。`src/ui/pages/stratigraphyresultplot.h` 改为包含 `src/services/stratigraphyexport.h`。`check_layering.py` 在默认 / `--strict` 路径上另跑 paleo_data 直连审计，基线是 `tools/paleo-data-include-baseline.txt`（93 条），不写入已归零的 `layering-baseline.txt`。`stratigraphyresultplot.h` 不在冻结表里。词表白名单 `paleo_data_include_whitelist` 为空。新的直连 include 变红，收缩也可下调。没有把初冻改成归零后立刻全红。

### #955 依赖锁 — 不写 Fixes

`paleo-dev.ps1` 的 `Install-Osgeo4wPayload` 在安装后调用 `tools/osgeo4w_offline.py check-installed`，失败即 throw；前缀戳 `.paleo-osgeo4w-lock.sha256` 必须等于锁文件哈希。没有把锁改成某次 CI 的浮动版本，也没有改 `vendor/manifest.json`。代码侧已经失败关闭。托管 CI 是否全绿不在本次验收范围，不声称它是绿的。

### #967 NOTICE — 不写 Fixes

没有新增 `LICENSE`，项目自身仍是 NOTICE 里的「保留所有权利 / 尚未定稿」。给 vendor 树里已经能对上许可文本的随包组件补了条目：FreeXL（本树有 `LGPL-2.1.txt`，没有上游 COPYING）、delaunator-cpp MIT、字体 OFL、可选 agent-python、OnlyOffice WASM 的 AGPL-3.0（编辑器本体仍待定）、ONNX / Qt / PDAL Arrow / ca-certificates 的打包路径。`tools/check_notice_coverage.py` 对照 `package_portable.py` 与 `package_runtime_linux.py` 里的 `share/paleo/licenses/<组件>`，缺条目即失败。sbm、mamcl 仍待定。不写 Fixes #967。

## 未纳入提交

vendor 目录联接、`vendor/onnxruntime-stale-20261122`、`build/`、`C:\b-io1126`、`tests/fixtures/singlefactor/kernel_parity_completion.json`（开工前就脏）、`artifacts/`、`.zcode/`、`docs/progress/holistic-review-20261023.md`、`docs/progress/holistic-visual-review-20261023.md`、`issue-verify-panels-err.txt`、`paleo-ds-whole-intervals-merge/`。未改 `src/workflow`、`src/ai`、`src/app`。
