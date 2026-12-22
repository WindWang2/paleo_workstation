# #976 收口批：会话守卫回归测试与跨 DLL 并行池上下文修复

日期：2026-12-22
分支：`codex/issue-976-session-guards-and-pool-budget`（栈在 PR1 `730d681e` 之上）

## 基线核对（master `49bbb382` 上 #976 的真实剩余缺口）

2026-12-10 评论列出的三处缺口在核对当前 master 后实际只剩两类代码项 + 一处既有注释已修：

- `paleotaskservice.h` / `.cpp` 中池上限注释已写「夹取 [4,8]」（`grep` `≤4` / `4 工作线程` 0 命中），评论第 2 点已在 master 修掉；
- 反演工程目录不匹配守卫（`inversionworkflow.cpp` `publishInversionJob` 比较 `QDir::cleanPath` 两侧目录）与临时体回收已有回归测试：`projectSwitchDropsInversionPublish`、`reclaimTempVolumeOnlyRemovesPaleoInvDirs`；
- `parallelFor`（`src/services/parallelfor.h`）与专用池 `[4,8]` 已落地，`paleotaskservice.h` 注明任务内并行只经 `paleo::tasks::parallelFor` 借同一池空位，不裸开 `std::thread`；
- `tests/services/tst_seismicattrscan.cpp` 中 0 个会话守卫测试：`seismictaskservice_attr.cpp` 两处 `!task->belongsToSession(taskService_)` 守卫（时间切片、整体属性体扫描）缺直接回归测试（缺口 1）。

本批在核查与本地运行测试时又发现并修复一处真实的 #976 线程预算缺陷（见下）。

## 本批改动

1. **地震属性会话守卫回归测试**（`tests/services/tst_seismicattrscan.cpp` 新增 2 槽）：
   - `timeSliceStaleSessionRejected`、`attributeVolumeStaleSessionRejected`：用真实 `startTimeSliceAttribute` / `startAttributeVolume` 生产入口启动扫描，`tasks->beginNewSession()` 推进会话（不调 `svc.resetForProject()`，避免 `superseded` 顶替守卫先静默 return），断言回调恰好调用 1 次（`callCount == 1`）、`!ok`、载荷 `result.ok == false`、`error == "工程会话已切换，属性结果已丢弃"`；随后验证新会话中的后续扫描正常成功完成（旧任务收尾不干扰新会话）。
2. **跨 DLL worker 池 TLS 上下文断裂修复**（根因实测：`parallelfor.h` 普通 `inline` 函数内 `static thread_local QThreadPool *pool` 在 MSVC 多 DLL 构建下每个二进制模块各生成一份实例，无导出宏统一：`TaskRunner` 在 `paleo_runtime.dll` 内写入它自己的 TLS 槽，而测试 exe / 其它 DLL 内内联调用 `currentWorkerPool()` 读取的是本模块自己的 TLS 槽（恒 `nullptr`）→ `poolContextMatches` 失败、跨模块 `parallelFor(currentWorkerPool(), ...)` 退化为错误预算）。
   - `parallelfor.h`：`currentWorkerPool()` 与 `CurrentWorkerPoolScope`（构造/析构）改为 `PALEO_RUNTIME_EXPORT` 非内联导出符号，删除头内 `detail::currentWorkerPoolSlot()` 内联局部静态；接口函数名与类名、参数列表完全不变（源码兼容）。
   - `paleotaskservice.cpp`：在单一编译单元内定义文件局部 `thread_local QThreadPool *g_currentWorkerPool = nullptr;`（全进程唯一实例），实现上述导出函数与 RAII 构造/析构；`TaskRunner` 原本已使用 `CurrentWorkerPoolScope`，自动共用同一槽。
   - `parallelFor` 借来的 `pool->tryStart` lane 内补 `CurrentWorkerPoolScope laneScope(pool)`（作用域在递增 `sync.finished` 与 notify 前退出）：借来的 lane 做嵌套 `parallelFor(currentWorkerPool(), ...)` 时同样拿到正确池上下文（修复前借来的 lane TLS 为 nullptr，嵌套并行失去池预算上下文）。调度与 `tryStart` 非阻塞 + 调用线程兜底逻辑零改动。
   - `tests/ui/tst_taskservice.cpp` 新增 `parallelForNestedLanesCarryPoolContext`：外层池任务内嵌套 `parallelFor`，断言外层与内层 `fn` 内 `currentWorkerPool() == svc.workerPool()`、内层执行线程均属于 `svc.workerPool()`（`contains(currentThread())`），且分区覆盖恰好一次、内层总覆盖数精确等于外层调用次数 × 内层单元数。
   - 所有改动不新增 `QString*` 出参，不改公共 `PaleoTaskService` 布局，不改测试断言阈值、不碰任何豁免名单或基线文件。

## #976 验收对账

| 验收标准 | 证据测试（本轮全部通过） |
|---|---|
| 工程切换后的过期结果不能发布 | 新增 `timeSliceStaleSessionRejected` / `attributeVolumeStaleSessionRejected`（会话切换后回调明确失败且不发布成功结果）；既有 `sessionResetDropsInFlightJob`（JobRunner）、`sessionGuardRejectsDocumentTaskAfterSessionChange`（SyncTaskExecutor）、`sessionSwitchStopsBatchInsteadOfCrossingProjects`（BatchQueue）、`projectSwitchDropsInversionPublish`（反演跨工程目录守卫） |
| 取消传播到 compute | `beginNewSessionCancelsRunningAndQueued`、`externalTaskReceivesSessionCancel`、`sessionInterruptionIsNotExplicitCancellation`（均在 `tst_taskservice` 全类通过内）、`cancelLeavesNoPartialArtifact`（在 `tst_seismicattrscan` 全类通过内） |
| 嵌套计算不超过全局线程预算 | `parallelForInSaturatedPoolCompletesWithinBudget`（修复前在本机模块化构建红，修复后绿）+ 新增 `parallelForNestedLanesCarryPoolContext` + `parallelForLaneExceptionBecomesTaskFailure`；`seismictaskservice_attr.cpp` / `slice.cpp` 内实际扫描均经 `paleo::tasks::parallelFor` 借池执行 |
| 生产任务入口有真实集成覆盖 | `startTimeSliceAttribute` / `startAttributeVolume` 真实入口 + `PaleoTaskService::start` + JobRunner / SyncTaskExecutor / BatchQueue 集成测试；评论第 3 点其余 L 级历史归并事项（原报告 E-11 `startConstraintJob` 死路径清理等）按 #976 评论本身裁决归 #480，不在本条强行假称完成 |

## 本地验证（命令与实测结果）

1. 修改头闭包 `.obj` 清理后增量构建（`CCACHE_DISABLE=1`、`SetConsoleOutputCP(65001)`、`--parallel 8`）：
   - 目标：`paleo_runtime` / `paleo_domain_services` / `paleo_domain_workflow` / `paleo_domain_mapping_wf` 及 `paleo_services_runtime_obj` / `paleo_services_seismic_obj` / `paleo_workflow_ops_obj` 和 7 个测试物理目标（共 13 个 target）。
   - 结果：rc=0，wall **80.5s**，日志 `artifacts/cleanup-20261215/pr2-build.log`。
2. C++ 逻辑测试（`ctest -N -R <7 名正则> -LE perf` 核实匹配 7/7；`ctest -R ... -LE perf --output-on-failure -j1 --timeout 300`）：
   - 结果：**100% tests passed, 0 tests failed out of 7**，wall **19.05s**（rc=0）。
   - 7 个逻辑测试槽位汇总（`Testing/qtest-first-run/*.txt` 逐文件 `Totals:` 实测相加）：**134 passed / 0 failed / 0 skipped**：
     - `tst_seismicattrscan`：21/21（含新 2 槽与 `cancelLeavesNoPartialArtifact`）
     - `tst_seismicattrsvc`：11/11
     - `tst_taskservice`：40/40（含转绿的 `parallelForInSaturatedPoolCompletesWithinBudget` 与新 `parallelForNestedLanesCarryPoolContext`）
     - `tst_jobrunner`：15/15（含 `sessionResetDropsInFlightJob`、`exceptionCrossesWorkerToCommit`）
     - `tst_synctaskexecutor`：5/5（含 `sessionGuardRejectsDocumentTaskAfterSessionChange`）
     - `tst_batchjobqueue`：30/30（含 2 个会话切换批处理测试）
     - `tst_inversion_workflow`：12/12（含 `projectSwitchDropsInversionPublish`、`reclaimTempVolumeOnlyRemovesPaleoInvDirs`）
3. 静态源码闸：`run_all_static_gates.py` 运行 `ci.yml` `Source gates` 全量脚本 + `error_api`（`1094` 基线不变、0 新增）、`link-audit`、layering 族、`transitive --strict`（基线不变）、`module_sources` / `test_modules --check`、`giant_lib --strict`、`file_budget --strict`（311 基线不变）、`ui_target_sources` / `test_link_policy`（含 selftest）、`l10n`、`qgs-audit` / `qgis-spread --strict`、`release_licenses --selftest`、`ci_gate_rules --check-consistency` 等共 **71/71 PASS（fail=0）**。
4. 语法预检：修改前已在隔离 override 目录用原 `compile_commands.json` 精确 flags 对未修改外部调用方 `inversionworkflow.cpp`、`seismictaskservice_attr.cpp` 及全部改动 `.cpp` 跑 `/Zs`（全部通过），`parallelfor.h` `scan_header` 命中 0。

## 未覆盖项

- 未在本机跑全量 839 项 ctest（Windows `-j1` 串行全量耗时过长）；本批跑完覆盖会话、取消、池预算与地震属性的 7 个完整逻辑测试类（134 槽）与全部 Python 源码闸。
- `ci_ctest_gate.sh` 所在 Linux 车道及 #980 测试组织由后续 PR 处理；托管 CI 未作为本 PR 合并验收依据。
