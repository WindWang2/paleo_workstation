# Open Issues 处理记录（2026-12-06）

本次处理 GitHub 当前 16 个 open Issues。所有改动均在 `paleo_workstation-view-document-tabs`
worktree 基于 `origin/master@81c3d36e` 完成。

| Issue | 处理 | 验证 |
|---|---|---|
| #972 | `MappingWorkbench::record()` 发布前解析父版本单元；新增 `resolveDerivedAnalysisUnit()`；空 `unitSelection` 归一化为未声明；地图版本 provenance 写入当前 `unitSelection` | `tst_analysisresultsync` 9 passed；聚类/转面回归通过 |
| #955 | 补 `python3-six` 到 OSGeo4W 直接包、过滤索引、离线锁；新增 `osgeo4w_lock` ctest 校验 manifest/index/lock 三者一致 | `check_osgeo4w_lock.py` 116 包一致；`pin_osgeo4w --selftest`、`test_osgeo4w_offline` 通过 |
| #967 | 新增根 `LICENSE`（AGPL-3.0）；NOTICE/README/安装树/便携包同步；`notice_coverage` 检查根许可与 NOTICE 声明；新增 `check_release_licenses.py` 正式打包闸门，MAMCL 等未授权组件默认阻断，内部构建显式豁免 | `check_notice_coverage.py` 通过（12 个随包组件，0 缺项）；`release_licenses_selftest`、`test_package_portable` 通过 |
| #969 | Linux readiness 增加 `diagnostics.checks` 分项（bwrap/systemd/seccomp/hash/userManager）和支持矩阵；新增 `docs/linux-python-sandbox.md` | `tst_pythonsandboxreadiness` 9 passed |
| #973 | 新增组装根棘轮闸门 `check_composition_root.py`；`StorageGovernanceController` 改为 `AppContext` 持有并注入主窗/数据页；新增 `src/app/README.md` 与无主窗依赖图测试 | `composition_root` 通过；`tst_appcontext_drain::serviceGraphBuildsWithoutMainWindow` 通过 |
| #976 | 新增 `PaleoTask::belongsToSession()`，迁移地震属性与编图编辑提交点；新增会话切换测试 | `tst_synctaskexecutor` 5 passed |
| #977 | UI 直接写 catalog 清零；实体角色走 `assetassociation::apply`，锚深走 `WellAttachmentOps`；新增 `catalog_writes` 闸门 | `catalog_writes` 通过 |
| #978 | 抽出 `MappingPredictionSession`，集中请求/参数/取消令牌；预测路径改用会话组件 | `tst_mappingworkbench` 149 passed，1 条既有画布 extent 基线失败 |
| #979 | 新增 `cmake/module-sources.json` 与 `check_module_sources.py`，从 extra 挂点生成模块源码清单并校验无跨模块重复 | `module_sources` 通过（16 个模块） |
| #980 | `add_paleo_test` 支持 `SOURCES`/`MODULE`；新增 `tests/README.md` 与 `tests/test-modules.json`/`check_test_modules.py` | `test_modules` 通过（30 个模块） |
| #982 | 新增 `paleo::Result<T>`/`VoidResult` 值类型；`WellAttachmentOps::setDepthAnchorResult()` 作为首个真实边界，稳定错误码 + versionId/inputStatus context，旧 bool 包装保留 | `tst_result` 5 passed；`tst_wellattachmentops` 12 passed |
| #986 | provider 注册与 `AlgorithmSpec` processing 条目逐项对账，防止新增算法漏注册 | `tst_services2::paleoAlgorithmIdsFiltered` 通过 |
| #987 | 页面新增 typed API（`showStatus`/`setAnalysisCaptions`/`requestPdfExport`/`appendPublishAdvisory` 等），主窗不再 `findChild<QLabel/QPushButton>` | `tst_ui` 62 passed；`catalog_writes`/UI 闸门通过 |
| #989 | 新增批量通知 API（失败不广播成功）；移除共享服务 `QSignalBlocker` 和外部伪发信号；参考面板改显式注册表 | `tst_mappingworkbench`/`tst_ui` 通过 |
| #1011 | BatchQueue/BatchJobPanel 拆为独立静态库，不进入生产目标；新增 `BATCH_QUEUE_STATUS.md` | `tst_batchjobqueue` 30 passed；`tst_batchjobpanel` 10 passed |
| #1027 | `ConstraintStore` 从 `src/io` 迁到 `src/metadata`；新增 `src/io/README.md` 边界说明；`localGridCrsWkt` 下沉 metadata | `tst_constraintstore` 9 passed；`tst_constraintediting` 39 passed |

## 未扩大的既有基线失败

- `tst_mappingworkbench::newMapStartsContinuousPainting(sidebar-preserves-existing-view)`：基线同样失败（画布 extent）。
- `tst_datapreview`：4 failed，与修复前一致。
- `tst_i4_navigation_atoms::dispatchRoutesExactNamesOnly`：1 failed，与修复前一致。
- `tst_k2_well_display_views`：5 failed，与修复前一致。
- `check_qskip_reasons.py --strict`：11 > baseline 10，既有基线。
