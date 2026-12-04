# issue 批次 2026-12-04（workflow 正确性）

分支 `codex/issues-workflow-correctness`。基线 `62730382`（`origin/master`）。本地验收，不看托管 CI。

构建目录是短路径 `C:\pwbuild\wf-correctness`（工作树路径会让 MSVC 对象路径超过 250）。配置使用 Qt 自带 CMake 3.29 与 `QGIS_PREFIX=C:/Users/wangj.KEVIN/projects/paleo_workstation/vendor/osgeo4w`。`QgsProcessingException` 在这份 QGIS 里声明于 `qgsexception.h`，不存在 `qgsprocessingexception.h`。

## 命令

```
cmake --build C:\pwbuild\wf-correctness -j8 --target tst_perf tst_factorworkflow tst_singlefactor_structural tst_p6_mapsave
```

结束后再次构建同一组目标，只重跑 Pi 校验，退出码 0。

运行时 PATH 前置 `vendor/osgeo4w/bin`、`apps/Qt6/bin`、`apps/qgis/bin`，`QT_QPA_PLATFORM=offscreen`：

```
ctest --test-dir C:\pwbuild\wf-correctness -j1 -R "^(tst_perf|tst_factorworkflow|tst_singlefactor_structural|tst_p6_mapsave)$" --output-on-failure
```

`tst_singlefactor_structural` 2.42s、`tst_factorworkflow` 46.27s、`tst_p6_mapsave` 10.46s 通过。`tst_perf` 第一次在 `futureResultBecomesTaskError` 失败：测试槽先调用 `QFuture::waitForFinished()`，Qt 6.11 在这里把 worker 异常抛出辅助函数。去掉槽外等待后重编 `tst_perf`，该测试 2.47s 通过。

Python 闸（工作树根，测试修正后再跑，退出码都是 0）：

- `python tools/check_file_budget.py --strict` → 超标 48（file 6 / fn 42），baseline 48，新增 0，回升 0，可收紧 0，可收缩 0
- `python tools/check_layering.py --strict` → 无层违规

`attachConstraintPage` 冻结值 646→640，与函数变短一致。#1166 会重写同一份 baseline 并扩到整个 `src`。合入顺序上先收 #1166，再把这一行的下调接到新基线上，不要把冻结值调高。

## 本分支写了 Fixes 的 issue

### #1012 约束 IDW 与单因素入口共用 400 万格预算

`PaleoAlgoGuards::kSharedMaxCellCount` 仍是 1 亿。新增 `kConstraintIdwMaxCells = 4*1024*1024`。`gridDimsForExtent` 增加可选上限。约束 IDW 的 `processAlgorithm`、`generateFactor`、`runConstraintIDW`、`runFrozenConstraintIdw` 都用这个上限，超限在分配 barrier mask 之前失败。冻结路径写 `grid_budget_exceeded` 并删临时层。`tst_perf::defaultCellSize` 同时断言 1 亿默认和 400 万约束上限。

### #1010 QtConcurrent 结果读取不再把异常抛进界面线程

`paleo::jobs::takeFutureResult` 把 `QFuture::result()` 的 `QUnhandledException` 拆回原始 `std::exception` 文案，否则记「未命名异常」。用在约束因素的 `QtConcurrent` 收尾、图件删除的清理 future，以及预测聚类/值域 future。`tst_perf` 抛 `std::runtime_error("boom")`，期望错误文案 `boom`。没有改完仓库里每一个 `QtConcurrent::run`；点名的三处调用已经走这个边界。

### #1018 结构样点 sidecar 写失败不再当成因素成功

`writeStructuralSamples` 失败或任务结果里的 `_structural_samples_ok` 为假时，`setError` 并 `return false`，不再只 `qWarning` 后继续成功。

### #1022 取消只看标志

`FrozenIdwResult::cancelled`。`executeConstraint` 用 `idw.cancelled`，不再用 code 是否包含「Canceled」或「取消」。`runFrozenConstraintIdw` 在开工前和空输出后若 `job.cancelled()` 则置该标志。

### #1101 等值线临时目录在结束时再读路径

`runContourTaskJob` 不再在 prepare 之前按值捕获 `workPath` / `contourPath` / `outputPath`。签名改为 `std::function<QStringList()>`，结束时经 `factorTempPathsAtCleanup` 读取。取消、失败和发布失败共用清理，仍只删 `paleo-sf-` 前缀。

## 本分支改了代码、但不写 Fixes

### #975 地图快照不再在没有任务服务时同步降级

`startSaveVersion` / `startPublish` 在 `!m_tasks` 时走同一组忙、声明、只读预检，然后拒绝，文案是「地图快照需要任务服务，已拒绝在界面线程降级保存/发布」。`previewdoc.cpp` 和其他可空任务服务入口没动，issue 保持打开。

### #976 只钉了两处会话

地震属性时间切片和体属性完成时，若 `task->session()` 与任务服务当前会话不同，丢弃结果。`InversionWorkflow::publishInversionJob` 在工程目录与登记器当前目录不一致时拒绝发布。不是统一的代次令牌模型。

### #1098 保存快照不再在界面线程克隆整层可编辑要素

`launchSaveSnapshot` 用 `QgsVectorLayerFeatureSource` 把迭代留在已有后台 `computeSnapshot`。可编辑层丢掉大小写不敏感的 `fid` 字段后再 `addFeature`。issue 要求的 `tst_mapsnapshot_scale` 10k/100k 准备阶段耗时与内存基线没有补，所以不写 Fixes。

### #1108 影响分析先看已见身份再读要素

`computeImpactWith` 在 `layer->getFeature` 之前用已建索引的身份判断 `seen`。没有补「同一图斑只读一次」的断言，也没有重跑 `tst_impactrecompute`，issue 保持打开。

### #1016 预测写井与编辑写井共用一个辅助函数

`paleo::workflow_detail::wellAttributeUpdates` 收到 `workflows_internal.h`，编辑和预测两处调用改过去。缺 `method` / `jobId` 时编辑路径不写预测字段。分片里其他重复辅助逻辑还在，不写 Fixes。

`capabilitygateway.cpp` 与 `mappingworkbench.cpp` 里还有注释级改动，不单独关闭 issue。

## 当前 master 上已经成立、本分支未改、已关闭

关闭时写了代码位置，reason 是 completed：

- #1006 异步保存不再在版本行形成前 `commitChanges` 清撤销
- #1007 预测先 `publishArtifacts`，成功后才 `declare`
- #1008 父版本只来自实际输入路径，不再 `displayName.contains(horizon)`
- #1009 闭包撤销/重做使用 `ModifyOrigin::ClosureReplay`，不会 `ensureConstraintSession`
- #1017 约束新增在持久成功之后才进入内存列表；内存路径声明失败会 `removeLast`

## 分配到工作流、本分支没有收口

#972 预测入口在带 `unitSelection` 时会冻结单元，但 Processing 引擎仍允许无单元的旧合同，因子和地图产物没有全部强制绑定稳定子层。#1004 单因素已经走 `publishMappingEvidence`，证据失败仍追加消息并返回成功。#978、#982、#986、#989、#1011、#1013、#1014、#1015 这次没有改对应结构。
