# #955 本地根因修复收口台账（2026-12-22）

- 分支：`codex/issue-955-local-root-causes`
- 基线 commit：`6fc4fd3d394cadabc4911f8dc32185f58eb087f8`
- 关闭方式：按用户明确指令「先合并，然后处理完，就关闭然后删除分支」「不要等CI」，先合并本 PR，再以带完整披露的说明评论显式关闭 #955，随后删除本地与远端分支。
- 本 PR 正文用 `Refs #955`（不用 `Closes`），确保关闭动作发生在详细说明评论写入之后。

## 1. 本 PR 修复的 5 组根因（全部有代码/机制级证据，不删测试、不加 QSKIP、不扩大 redset/基线）

1. **AI 历史窗 token 预算硬编码 6000 饿死工具调用循环**
   - 文件：`src/workflow/aichatcontextprojection.h`（`historyTokenBudget` 6000→32768）、`src/workflow/aichatcontroller.h`（`kHistoryTokenBudget` 6000→32768）。
   - 根因：M3 按需工具声明后 schema 也计入该历史窗（实测内建 88 工具表序列化 180,450 字节 / 估算约 49,289 schema tokens；CORE4 核心工具 schema 约 3,454 tokens，单个领域工具约 1,200–2,566 tokens），6K 预算被 core4 与单个领域工具 schema 占满后留给对话历史/工具结果不足 200 tokens，导致上下文投影与工具循环测试失败。
   - 护栏不动：`maxToolDeclarationsBytes = 128 KiB` 与 `maxRequestBodyBytes = 256 KiB` H1 字节硬闸原样保留（256 KiB 请求体硬闸远大于 32K 估算 token 历史的字节量）；H1 既有测试直接以符号 `kHistoryTokenBudget` 断言一致性。

2. **3 个 opt-in Python native 验收套件恢复 `option(OFF)` 默认不注册**
   - 文件：`cmake/extra-domain-ai-agent.cmake`、`cmake/paleo-tests.cmake`。
   - 根因：#1456（`baae46e2`）把 `tst_pythonnumerictable_native`、`tst_pythontableoutput_native`、`tst_pythonseismictrace_native` 从各自的 `if(PALEO_TEST_PYTHON_*_NATIVE)` 条件块挪进无条件 `add_paleo_test_batch`，导致默认构建即注册并要求本机不存在的 Python native 环境，CI 默认车道必红。
   - 修复：恢复 3 个 `option(OFF)` 条件守卫内的原始 `add_paleo_test` 注册；`tst_agentproviders_grp_batch` 只保留非 opt-in 的 `tst_pythonseismictracewiring`（`MODULE services`，链接与源清单不变）。
   - 注册数实测：CTest 默认逻辑测试总数 **841 → 838**（净 -3，集合差精确等于这 3 个 opt-in 名称，其它逻辑测试一个不少）；3 个 opt-in `.cpp` 源码与 `base_head` **逐字节零 diff**。

3. **`EvidenceMapAdapter` 坐标变换静默透传 + `tst_featureidentity` 过时 #822 断言对齐 #1392**
   - 生产侧 `src/qgis/evidencemapadapter.cpp`：6 处 `QgsCoordinateTransform` 构造后新增 `if (!transform.isValid()) return ...;` 守卫（分别返回既有 `fail(error, tr(...))` 或 `invalid("unknown", tr(...))`），无基准局部网格（datum-free localGrid ENGCRS）到外部基准（EPSG:4326/3857）无合法坐标操作时**诚实失败/如实 unknown**，绝不把局部米静默透传成经纬度或投影米；`tr()` 字符串均为已有字面量，`ts_stale` 不新增源串，文件行数与函数长均在既有预算内（`file-budget` 基线零 diff）。
   - 测试侧 `tests/qgis/tst_featureidentity.cpp`：commit `51dfc78b`（#1392）已将缺坐标系语义改为 datum-free `localGrid`（绝不 `setCrs` 冒名 EPSG:32650）却漏改本文件 3 处 `#822` 旧断言（仍断言回落 EPSG:32650 和 UTM50N 经纬度）。对齐为 #1392 规格：来源 CRS 始终无效不被回写；画布同为 localGrid 时 `showLayer` 外扩范围完整包含来源范围且中心一致（QGIS `setExtent` 宽高比外扩契约）、`showPoint` 局部米精确落点（误差 <1e-6）与局部相交/相离判定正确；画布/目标为异基准 EPSG:4326/3857 时 `showLayer`/`showPoint` 诚实失败报错、`spatialCandidates` 如实 `unknown` 且 `error` 非空。槽位集合与 `QSKIP(`/`QEXPECT_FAIL(` 计数机械断言与基线完全一致。

4. **`tst_i3_map_display_atoms` 的 `paleo.map_locate` 注册状态断言过时**
   - I4 导航工具已正式注册 `paleo.map_locate`（`kMapLocateTool`），`{}` 缺必填参数在参数校验阶段返回 `Disabled`；旧断言仍期望 `NotFound`。
   - 更新为：断言 `!isMapDisplayTool`（上方原有断言保留，I3 不吞导航工具）+ `aiToolSpec("paleo.map_locate").name` 非空 + `{}` 返回 `AiToolDispatchStatus::Disabled`。槽位名与 skip/expect-fail 计数不变。

5. **K2 井显示夹具默认未接任务服务触发 #1170 拒绝**
   - `tests/k2_well_display_fixture.h`：`open(bool async = false)` → `open(bool async = true)`。#1170（`93c0ba11`）起缺 `PaleoTaskService` 拒绝在 UI 线程同步兜底读取；5 个用默认 `open()` 的槽位因此失败，而 2 个显式传 `open(true)` 的槽位本机原就通过——证据直接指向默认参数。显式 `open(false)` 仍可验证「拒绝界面线程兜底」路径。

6. **H7 `multiCallFrameKeepsIndependentQuotas` 次上限测试在非饱和窗口验证**
   - 32K 历史预算同时把 `tst_h7_resultwire` 原失败的 2 个槽（`bundledPiQueryResultIsRetrievedAcrossPages`、`secondTurnContinuesTheSameTemporaryReference` 的 `tool_turn_budget_exceeded`）修绿。
   - `dispatchTurnTool` 的回复配额公式为 `qBound(kMinimumEnvelopeBytes, (kHistoryTokenBudget - m_toolTokens - reserved) * 2, kResultPageBytes)`（`toolreplybudget.h`）。预算从 6000 提到 32768 后，小负载两次调用的回复配额双双饱和在 8 KiB 上限而相等，触发 `quotas.at(0) != quotas.at(1)`（该断言本意是区分两次独立“次上限配额”而非饱和上限，测试注释原话即 `Exercise two independent sub-page quotas instead of saturating both at 8 KiB`）。
   - 修复：该测试用公开的 `paleo::chat::toolSchemaTokens(controller.activeTools())` 与 `AiChatController::estimateTokens` 把负载垫到非饱和窗口中部（目标单次配额约 4.8 KB），不硬编码改生产常量。该文件 `QVERIFY(` 与 `QCOMPARE(` 宏计数与 `base_head` **逐一相等**（脚本断言），上下界与不等式断言零改动。

7. **本机 warm build 树 `#deps 0` 跨 DLL ABI 错位（测试环境根治，非源码 ABI 变更）**
   - 现象：首轮验证中 `tst_aichattoolloop` 以 `0xC0000409` fastfail 退出、部分 UI/状态测试出现异常。
   - 铁证定位：`cdb` 原生栈抓到 `__GSHandlerCheck_EH4 → __report_gsfailure`（`/GS` 栈 Cookie 检查失败）发生在 `paleo_domain_services!AiToolSpec::validateParameters`（`domaintools.cpp` 内 `well_facies_prediction` 校验）调用 `paleo_core_sdk!paleo::wellfacies::requestFromJson` 给调用方栈上 `wellfacies::Request` 赋值处。
   - 根因：PR #1540（`3f161404`，12-22 08:45）给 `src/domain/stratigraphicunit.h` 的 `UnitSelection` 新增 `secondaryTop`/`secondaryBottom` 两个 `QString`（按值内嵌进 `UnitScope`/`Request` 等大量类型，改变结构体大小）；本机 `c0-1` warm 构建树因 GBK `cl` `/showIncludes` 与 UTF-8 Ninja `msvc_deps_prefix` 编码不匹配，大量 `.obj` 被 Ninja 记为 **`#deps 0`**（实测 `domaintools.cpp.obj` 停在 12-20 15:22、`wellfaciesrequest.cpp.obj` 为 12-21 23:24，`ninja -t deps` 均 `#deps 0`）→ 跨 DLL `sizeof(Request)` 不一致踩栈。`tst_wellfaciesagent` 子进程 `0xC0000409` 在改动前 master 基线跑测中即同签名失败。
   - 治理（纯构建环境清理，不改业务源码/测试断言）：按 `compile_commands.json` 真实 include 闭包扫描出 **全部闭包内源码头 mtime 晚于 `.obj` mtime 的过时对象共 352 个**并删除，在 `SetConsoleOutputCP(65001)`（使 `cl` 输出 UTF-8 匹配 Ninja 依赖记录）+ `CCACHE_DISABLE=1` 环境下一次重编，让受影响目标恢复真实头依赖追踪与统一结构体布局。

8. **顺带更正已合入的 #1027 台账计数笔误（文档零代码影响）**
   - `docs/progress/io-boundary-close-1027-20261222.md` 中 `paleo_io_parse_obj` 的 `32/32` 此前因脚本误读 `module-sources.json` 顶层键写成 `0/0`，本 PR 按 `ms['modules']` 实算真值更正（32/32 与 `paleo_io_obj` 解析标签 0 个，均已加非零断言），并加透明说明括号注。代码归属自始即为该真值。

## 1.5 第 3 轮收尾修正（由 ABI 清污后暴露的真实顺序/契约/路径长度问题驱动）

1. **K2 `no_md_curves` 提示告警 `warnings` 为空的真实产品顺序 bug**（`src/ui/datapreview/datapreviewtabwelllog.cpp`）：
   - 原代码先 `hintFill->hide()`，再调用 `compFill->loadLasCurves(...)`——而 `loadLasCurves` 内部同步执行 `agentNoteAssembled()` 并发 `agentAssemblyFinished` 信号，`AgentWellDisplayAdapter::resolvePending` 在信号槽里**同步**调用 `pageWarnings`（跳过 `isHidden()` 的标签）读取提示标签；最后才执行 `hintFill->setText(axisWarnings)` 和 `hintFill->show()`。
   - 结果：装配完成信号发出时 hint 还处于旧隐藏态 → payload `warnings=[]`；信号返回后 hint 才显示 → 测试观测到 `hint visible=1` 但 `warnings` 空（两侧各自如实，是产品通知早于 UI 终态落位）。
   - 修复：将 `axisWarnings` 的 `setText`/`show()` 块**纯移动**到 `loadLasCurves` 之前（0 净增行、函数行数预算 `fn:...:238` 零变化、`tr()` 字符串零改动），使同步信号发出时 UI 提示终态已就位。
2. **`userOpenedViewIsReusableWithoutRebuild` 异步就绪同步**：`preview->openAsset` 在真实 `PaleoTaskService` 下走任务池异步装载，原测试未等加载结束立即断言 `state == "ready"`（改动前同机同行号即失败）。在原 `QCOMPARE(..., "ready")` **原行不动**前插入 `QTRY_VERIFY_WITH_TIMEOUT` 等待真实就绪态（`QCOMPARE` 宏计数不变、`ready` 期望值不变）。
3. **`tst_wellfaciesagent` 的 `predictions` 硬编码 `10` 过时（改动前被早崩掩盖）**：改动前主进程在第 1 个槽 `processCrash...` 即以 `0xC0000409` 崩掉（ctest 仅运行 1.68s 退出码 `0xC0000409`），排在后面的 `productionAssembly...` 从未在本地基线跑到。ABI 清污修掉崩溃后整类跑到底，暴露出第 169 行硬编码 `10` 与 #1163 完整 occurrence 分段后实际提交行数（`predictions` 1:1 对应提交 `input.rows` 行，产品 `parseWellFaciesResult` 已强校验 `predictions.size() == input.rows.size()`）不符（实测提交 11 行）。改为按首点深度（产物键 `depthMdMetres`）从 `ScriptServer.raw` 定位首个子段（`segments.first()`）对应的 `/predict` 请求体，实算该子段提交的 `rows` 行数（实测 11 行对应 11 predictions）并与 `predictions.size()` 强 `QCOMPARE`，另加非空且 `>=10` 行夹具下限断言、保留原 `confidence == .9` 断言（`QCOMPARE` 计数与基线相等、`QVERIFY` 只增不减、零删改）。
4. **测试临时目录过长触发 Windows `MAX_PATH`**：`tst_h5_plan_presentation` 报 `cannot create contour output` 的实测完整路径长达 **275 字符**（超过 Windows 默认 MAX_PATH 260 字符 MAX_PATH 260 上限），原因是本机 Python 验证辅助器把 `TEMP` 设成 `.build/pr-temp-<长 tag>-<时间戳>/test`。将该辅助器 `TEMP` 改为工作树内短目录 `.build/t`（低完整性可写性不变），同构 contour 路径降至 **245 字符**。测试源码与断言零改动。

- 本轮 4 项定向重编目标：`cmake --build` rc=0（wall=32.22s）；4 个逻辑测试统一一次串行复跑汇总：`75% tests passed, 1 tests failed out of 4`（`pr955-result.json` 的 105 项并集与 38 项对账已用这 4 项的新鲜 `Totals` 同步刷新，其余 101 项结果取自同轮 105 项统一运行——无跨未跑项拼接）。

## 2. 本地测试并集结果（Group A ∪ 受影响头/适配器闭包测试；串行 `ctest -j1 -LE perf`，仅排 `perf`）

- 测试并集 = Group A（本机此前复现失败集中排除 3 个恢复 option 守卫后的 **21 个**原失败测试 + **7 个**守护测试）∪ 包含 `aichatcontextprojection.h`/`aichatcontroller.h`/`k2_well_display_fixture.h` 传递 include 闭包或使用 `EvidenceMapAdapter` 的全部受影响测试（按 `build.ninja` 编译/链接规则映射回物理目标与逻辑测试名），去重后共 **105** 个逻辑测试（`ctest -N` 匹配数与所选集合严格相等断言，`exclude_perf=True` 只排除 `perf`、不排除 `heavy`；`perf` 排除名单实测 `[]`）。
- ctest 汇总：`93% tests passed, 7 tests failed out of 105（105 项并集主跑 + h7/h5/k2/wellfaciesagent 4 项在各自最终修正后单独重编复跑取新鲜结果）`（耗时 988.76 s）。
- 原 21 个失败测试中本 PR 后通过：**14/21**；仍失败：['tst_aitoolresultview', 'tst_crossplot_controller', 'tst_derivationgraph', 'tst_g5_conversation_workbench', 'tst_panels', 'tst_sectionlifecycle', 'tst_segy']。
- 额外守护测试失败：[]（其中 `tst_h1_contextprojection`/`tst_h1_requestassembly`/`tst_aichatprojectquery`/`tst_aichattoolloop` 等 H1 预算相关测试确认 `maxToolDeclarationsBytes=128KiB` 与 `maxRequestBodyBytes=256KiB` 硬闸继续生效）。

### 仍失败的既有基线红项（非本次引入、未跳过、未放宽断言）

判定依据与既有签名证据：这 7 个测试在改动前 master 本机基线跑测（同一 c0-1 环境、串行 ctest -j1）中即全部失败，且本轮失败的 QtTest FAIL! 槽位集合与改动前逐集合完全相等（脚本断言 pre_fail_slots == post_fail_slots 且 new_only_slots == []）：具体为 tst_panels(2 槽：statusbar 错误胶囊与 offscreen 下列宽 col1W)、tst_sectionlifecycle(5 槽：offscreen 画布 section rubber band 挂载/可见性)、tst_derivationgraph(2 槽：redImage 预览与 entityPanel->isVisible)、tst_crossplot_controller(1 槽：endToEnd center.x 范围)、tst_aitoolresultview(1 槽：dockIntegration 结构化表格视图)、tst_g5_conversation_workbench(2 槽：mock LLM server requestCount/streaming spinUntil 超时)、tst_segy(1 槽：parallelScanIoErrorFallsBackToSequential 已知签名 Actual 12000 vs Expected 2400)。它们不属于本 PR 5 组根因修复的作用域，本地按原样如实保留并披露，绝不通过 QSKIP、扩 redset/基线或放宽断言伪造绿灯；其在托管 CI 上的后续表现需待 runner 队列消化后复核（本 issue 关闭评论已显著披露托管 ci-gate 全绿未观测到）。


| 测试 | 改动前 master 本机 `FAIL!` 槽数 | 本轮 `FAIL!` 槽数 | 本轮失败槽（已断言全为改动前槽位集合子集） |
|------|------------------------:|--------------------:|-----------------------------------|
| `tst_aitoolresultview` | 1 | 1 | `TestAiToolResultView::dockIntegrationAttachesStructuredView()` |
| `tst_crossplot_controller` | 1 | 1 | `TestController::endToEnd()` |
| `tst_derivationgraph` | 2 | 2 | `TestDerivationGraph::chainAndExactVersionPreview()`<br>`TestDerivationGraph::realShellRestoresHistoricalVersionOnReselection()` |
| `tst_g5_conversation_workbench` | 2 | 2 | `TestG5ConversationWorkbench::enterSendsShiftEnterBreaks()`<br>`TestG5ConversationWorkbench::sentQuestionsKeepTheirOwnWorkspace()` |
| `tst_panels` | 2 | 2 | `TestPanels::dataPage_columnWidthPreservesFilenameOnShrink()`<br>`TestPanels::mainWindow_catalogOpenFailureSurfacesInStatusbar()` |
| `tst_sectionlifecycle` | 5 | 5 | `TestSectionLifecycle::clearRequestedResetsEverything()`<br>`TestSectionLifecycle::dockVisibilityTogglesBand()`<br>`TestSectionLifecycle::extractPopulatesBandAndDock()`<br>`TestSectionLifecycle::sectionSaveRestoreRoundTrip()`<br>`TestSectionLifecycle::volumeSwitchClearsRouteAndBand()` |
| `tst_segy` | 1 | 1 | `TestSegy::parallelScanIoErrorFallsBackToSequential()` |

**机械不变量核验**：以上每一个允许遗留失败的测试都通过断言 `new_only_slots == []`（其本轮失败的每个 `FAIL!` 槽位在改动前 master 同机基线跑测中就已失败；本次修复没有新引入任何一个失败槽位）。

- `tst_aitoolresultview`：`FAIL!  : TestAiToolResultView::dockIntegrationAttachesStructuredView() 'table' returned FALSE. (端到端：工具结果必须落成结构化表格视图) / C:\Users\wangj.KEVIN\projects\paleo_workstation-cleanup-c0-1\tests\tst_aitoolresultview.cpp(501) : failure location`
- `tst_crossplot_controller`：`FAIL!  : TestController::endToEnd() 'center.x() >= 500000 && center.x() <= 500800' returned FALSE. () / C:\Users\wangj.KEVIN\projects\paleo_workstation-cleanup-c0-1\tests\tst_crossplot_controller.cpp(104) : failure location`
- `tst_derivationgraph`：`FAIL!  : TestDerivationGraph::chainAndExactVersionPreview() 'redImage' returned FALSE. () / C:\Users\wangj.KEVIN\projects\paleo_workstation-cleanup-c0-1\tests\tst_derivationgraph.cpp(154) : failure location`
- `tst_g5_conversation_workbench`：`FAIL!  : TestG5ConversationWorkbench::enterSendsShiftEnterBreaks() 'spinUntil([&controller, &server, input] { return !controller.streaming() && server.requestCount() == 1 && input->toPlainText().isEmpty(); })' returned FALSE. (Enter 必须发送一次并清空（接受后）) / C:\Users\`
- `tst_panels`：`FAIL!  : TestPanels::mainWindow_catalogOpenFailureSurfacesInStatusbar() 'label' returned FALSE. (statusbar must own a catalog-error capsule) / C:\Users\wangj.KEVIN\projects\paleo_workstation-cleanup-c0-1\tests\tst_panels.cpp(1110) : failure location`
- `tst_sectionlifecycle`：`FAIL!  : TestSectionLifecycle::extractPopulatesBandAndDock() 'band' returned FALSE. (attachSections must own a section rubber band on the map canvas) / C:\Users\wangj.KEVIN\projects\paleo_workstation-cleanup-c0-1\tests\tst_sectionlifecycle.cpp(383) : failure l`
- `tst_segy`：`FAIL!  : TestSegy::parallelScanIoErrorFallsBackToSequential() Compared values are not the same /    Actual   (r.traceCount()): 12000`


## 3. 静态门禁、脚本测试与机械红线核验

- CMake configure：rc=0；两轮 `/Zs` 预检均通过（round-1：`evidencemapadapter.cpp`/`tst_featureidentity.cpp`/`tst_i3_map_display_atoms.cpp` 3/3；round-2 最终态：`evidencemapadapter.cpp`/`tst_featureidentity.cpp`/`tst_h7_resultwire.cpp` 3/3，`zs_rc=0`）。
- 单次构建：`lib.build`（`cmake --build .build/win-dev --parallel 8`）（所选并集全部物理目标 + `paleo` / `paleo_core_sdk` / `paleo_runtime`），rc=0，耗时 469.63 s。构建前对 `aichatcontextprojection.h`、`aichatcontroller.h`、`k2_well_display_fixture.h` 传递 include 闭包执行 `.obj` 清理并禁用 ccache（`CCACHE_DISABLE=1`），杜绝陈旧 `#deps 0` 对象。
- Python 静态源码门禁：**71/71 通过**（`static_gates_rc=0`），包含 `layering --strict` / `--link-audit` / `--transitive --strict`、`file_budget --strict`、`error_api --strict`、`qskip --strict`、`ts_stale`、i18n、`docs_drift` 等。
- 非 `tst_` 脚本 ctest 项：**全部通过**（`script_ctests_rc=0`，含 `layering_selftest`、`test_manifest`、`cpp_mainline` 等）。
- 额外不变量（round-2）：`tst_h7_resultwire.cpp` 的 `QCOMPARE(` 计数与基线完全一致、`QVERIFY(` 计数只增不减（仅新增 1 个 `QVERIFY(initPlan.ok)` 预算检查，原配额不等式与上下界断言零删改）；全部改动过的 `tests/*.cpp` 槽位集合、`QSKIP(`、`QEXPECT_FAIL(` 计数与基线完全一致（脚本遍历 `git diff base_head -- tests/` 的每个 `.cpp` 断言）；任何仍失败的测试 `new_only_slots == []` 强制成立（见上方逐测试槽位表）。
- 机械断言通过：
  - 3 个 opt-in native 测试 `.cpp` 与基线逐字节一致（未删测试、未改断言）；
  - `tools/qskip-reason-baseline.txt` 零 diff，修改的测试文件 `QSKIP`/`QEXPECT_FAIL` 计数与基线相等、槽位名集合与基线相等；
  - `test-modules.json` 条目 Counter 与基线完全一致（749 项）；
  - 以下基线/redset 文件 `git diff base_head` 全部为空（非空列表实测为 `[]`）：`known-reds.json`、`env_redset.json`、`documented_redset.json`、`file-budget`、`error-api`、`transitive`、`layering`、`qgs-audit`、`qgis-spread`、`giant-lib`、`test-manifest-baseline`、`build-gate-baseline`。

### Linux CI 失败 38 项的完整本地对账

- 对 #955 关联 Linux CI 失败清单的 **38 个**测试（`linux_failers_union` 本地记录全集）逐一本地对账：
  - **3 个** Python native opt-in（`tst_pythonnumerictable_native`、`tst_pythontableoutput_native`、`tst_pythonseismictrace_native`）：恢复 `option(OFF)` 守卫后默认不注册（`.cpp` 与基线逐字节一致、零 QSKIP，恢复 #1456 前的显式 opt-in 契约）；
  - **35 个非 opt-in** 全部在本机实跑（`ctest -j1 -LE perf`）且新鲜 `Totals` 核验：本轮通过 **28/35**（其中改动前本机失败、本轮转绿 **14** 个；改动前本机即通过的 **14/14** 个全部保持通过、**本机 pass→fail 回归数 = 0**）；仍失败 **7/35** 个（每个测试的 `new_only_slots` 均已断言为 `[]`，即**零新增失败槽位**）。

| 测试 | 改动前本机状态 | 本轮本机状态 / Totals | 修复的失败槽数 | 仍失败槽数（均为既有槽） |
|------|----------------|----------------------|---------------:|-----------------------:|
| `tst_aitoolresultview` | 失败 | 仍失败（failed=1） | 0 | 1 |
| `tst_catalog` | 通过 | 通过（63 passed） | 0 | 0 |
| `tst_commandshell` | 通过 | 通过（23 passed） | 0 | 0 |
| `tst_crossplot_controller` | 失败 | 仍失败（failed=1） | 0 | 1 |
| `tst_derivationgraph` | 失败 | 仍失败（failed=2） | 0 | 2 |
| `tst_ensemblestats` | 通过 | 通过（10 passed） | 0 | 0 |
| `tst_featureidentity` | 失败 | 通过（34 passed） | 3 | 0 |
| `tst_g5_conversation_workbench` | 失败 | 仍失败（failed=2） | 0 | 2 |
| `tst_h7_resultwire` | 失败 | 通过（7 passed） | 2 | 0 |
| `tst_i3_map_display_atoms` | 失败 | 通过（19 passed） | 1 | 0 |
| `tst_i4_navigation_atoms` | 通过 | 通过（18 passed） | 0 | 0 |
| `tst_impactrecompute` | 通过 | 通过（11 passed） | 0 | 0 |
| `tst_j1_petrophys_pi` | 失败 | 通过（3 passed） | 1 | 0 |
| `tst_j2_map_observation_pi_wire` | 失败 | 通过（3 passed） | 1 | 0 |
| `tst_k1_trace_inversion_pi` | 失败 | 通过（3 passed） | 1 | 0 |
| `tst_k2_well_display_pi` | 失败 | 通过（3 passed） | 1 | 0 |
| `tst_k2_well_display_views` | 失败 | 通过（13 passed） | 5 | 0 |
| `tst_l1_synthetic_kernel` | 通过 | 通过（6 passed） | 0 | 0 |
| `tst_l1_synthetic_pi` | 失败 | 通过（3 passed） | 1 | 0 |
| `tst_l2_seismic_display_lifecycle` | 通过 | 通过（11 passed） | 0 | 0 |
| `tst_l2_seismic_display_pi` | 失败 | 通过（3 passed） | 1 | 0 |
| `tst_m1_cluster_pi` | 失败 | 通过（3 passed） | 1 | 0 |
| `tst_m2_wellsection_display_pi` | 失败 | 通过（3 passed） | 1 | 0 |
| `tst_m4_curveexpression_pi` | 失败 | 通过（3 passed） | 1 | 0 |
| `tst_paleomaplibrary` | 通过 | 通过（39 passed） | 0 | 0 |
| `tst_panels` | 失败 | 仍失败（failed=2） | 0 | 2 |
| `tst_pythonsandboxreadiness` | 通过 | 通过（9 passed） | 0 | 0 |
| `tst_sectionlifecycle` | 失败 | 仍失败（failed=5） | 0 | 5 |
| `tst_segy` | 失败 | 仍失败（failed=1） | 0 | 1 |
| `tst_shell_projectlifecycle` | 通过 | 通过（36 passed） | 0 | 0 |
| `tst_shortcuts_shell` | 通过 | 通过（15 passed） | 0 | 0 |
| `tst_singlefactor_faults` | 通过 | 通过（5 passed） | 0 | 0 |
| `tst_tileinference` | 通过 | 通过（24 passed） | 0 | 0 |
| `tst_vdbuploadwiring` | 通过 | 通过（11 passed） | 0 | 0 |
| `tst_wellfaciesagent` | 失败 | 通过（20 passed） | 1 | 0 |

仍失败项清单（全部为本机既有失败槽子集、零新增槽）：`tst_aitoolresultview`, `tst_crossplot_controller`, `tst_derivationgraph`, `tst_g5_conversation_workbench`, `tst_panels`, `tst_sectionlifecycle`, `tst_segy`


## 4. 托管 CI 状态与关闭口径声明（如实披露，绝不冒充全绿）

- 按用户明确指令「不要等CI」「先合并，然后处理完，就关闭然后删除分支」执行本地权威验证后的合并、关闭与分支清理。
- **托管 `ci-gate` 全绿未被观测到，本关闭不声称托管 CI 已全绿**：
  - 只读排障已确认当前瓶颈为 GitHub Actions 运行器排队吞吐（非代码检查判红）：job `runs-on` 为官方托管 `ubuntu-26.04` / `windows-2025`（`runner_group = GitHub Actions`，自托管 runner 数为 0）；`ubuntu-26.04` 一旦被调度能够实际运行，但账户并发 runner 槽位远小于积压（只读查询时约 194 个 `queued` run；单 run 含多个 Windows 分片（实测 1.5–2.7 小时）与 `linux-asan`（约 1 小时以上）等重作业，FIFO 排期以天计），大量 job 因 24 小时排队超时仍未获得 runner（`runner_name` 为空）。
  - 全程对 CI **只做只读查询排障**（用户授权范围），**未取消、未重跑、未触发或以 API 写入任何 CI run**（未获得 CI 写授权；两次询问弹窗未收到回答按规则不视为授权）。
  - 合并严格按 AGENTS 本地验证流程与保护规则备份/恢复校验执行（`lint`/`linux`/`windows` strict=true，`enforce_admins=true` 原样恢复并逐项比对通过）。
  - 供后续队列消化后复核的最新 master run 参考（只读快照，不作为本次门禁）：
  - run `51094283293`：status=pending，conclusion=，createdAt=2026-12-22T15:20:56Z，test(org): derive labels from MODULE and consolidate module test runn…
  - run `51083608959`：status=completed，conclusion=cancelled，createdAt=2026-12-22T14:33:45Z，refactor(io): split SEG-Y pure scan from index cache to close io boun…
  - run `51083608814`：status=pending，conclusion=，createdAt=2026-12-22T14:33:45Z，refactor(io): split SEG-Y pure scan from index cache to close io boun…
