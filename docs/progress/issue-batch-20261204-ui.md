# issue-batch 2026-12-04 ui shell

分支 `codex/issues-ui-shell`，基线 `origin/master`（`62730382`）。只改本目录所有权内的文件。未 push，未开 PR。

工作树路径过长，MSVC 对象路径超过 250 字符，构建目录放在 `C:\b\paleo-ui`（未入库）。配置：`cmake -S . -B C:\b\paleo-ui -G Ninja -DCMAKE_BUILD_TYPE=Release -DQGIS_PREFIX=C:/Users/wangj.KEVIN/projects/paleo_workstation/vendor/osgeo4w`（CMake 3.29，`C:\Qt\Tools\CMake_64\bin\cmake.exe`；VS 自带 3.27 不满足 `cmake_minimum_required` 3.28）。

## 状态

- #973 未完成：组装根仍在 UI 里构造服务，`main.cpp` 仍是静态 provider + `findChild`。本批只允许点名的错误接线，没有可单独验收的错线，不做整根搬走。
- #974 当前代码已不成立：`src/ui/seismicsection/seismicsectiondockwidget.cpp` 构造不再自建任务池，注释写明经 `setTaskService` 注入；`PaleoMainWindow::attachSectionDockService` 在早退之前注入共享 `SeismicTaskService`。地震缓存走既有 `CacheBudgetManager` 适配，不在本 diff。
- #975 未完成：未改 `src/services/previewdoc.cpp`。无 task service 时仍静默同步（`previewdoc.cpp` 约 223、287、1161 行 `if (!m_taskSvc)`）。`mapversioncontroller_async.cpp` 属另一分支。
- #977 未完成：视图仍直接写目录（例如 `entitypanel.cpp` 的 `addLink`、`wellattachmentpanel.cpp` 的 `updateVersionExtra`）。完整 CQRS 不在本批，没有可单独落地的只读边界。
- #983 已修并 Fixes：成功文案进入 `ActionSpec::success` / `successMessage`。静态句用 `QT_TRANSLATE_NOOP("PaleoMainWindow", ...)`，运行时事实（保存版本号、绘制相面、栅格转面、一致性、固定层级、删除）走 `SuccessFacts`。`catalogIntegrity` 对缺文案或流程自有动作误填文案失败。
- #987 未完成：主窗仍用 `findChild` 驱动页内控件。点名的 `paleomainwindow_attach_constraint.cpp` 禁止修改，没有可在所有权内单独验收的错线。
- #988 当前代码已不成立：`MappingWorkbenchCommandController::Context` 里可销毁对象是 `QPointer`（`mappingworkbenchcommandcontroller.h`）。缺必需回调由 `WorkbenchAdmission::admit` 拒绝，空 `std::function` 不当必需调用。
- #990 当前代码已不成立：`paleomainwindow_workbench_wells.cpp` 复制后用 `CopyFeatureIdentity::copyFidBySourceUid` / `copyFidBySourceFid`，歧义 UID 拒绝。不按 WKB+相代码扫描。
- #993 已修并 Fixes：`PaleoDockManager` 平时只过滤本窗口和已登记 dock；`qApp` 过滤器仅在拖动期间挂上，析构摘除。`tst_dockmanager::idleManagersIgnoreForeignEvents` 向无关控件发送 paint/鼠标，两个管理器的过滤器调用数为 0。
- #994 当前代码已不成立：`matchesWorkbenchHorizon`（`paleomainwindow_workbench.cpp`）在解引用选择服务前判空。
- #995 当前代码已不成立：`PaleoMainWindow::updateUndoProjectGate`（`paleomainwindow_undogroup.cpp`）把只读态传给 `DataListPanel::setUndoReadOnly` 与 `FaultManagerPanel::setUndoReadOnly`。快捷键点的是被门控的按钮。
- #996 当前代码已不成立：`paleoribbon.cpp` 的 `ButtonMirror` 把 `toggled` 连到镜像自身（重绑时旧镜像析构即断开）；`sync()` 在源不可勾选时 `setCheckable(false)` 并复位 `checked`。
- #997 当前代码已不成立：`attachCanvasFaciesMenu`（`paleomainwindow_workbench_wells.cpp`）在触发时调用 `currentWorkbenchPage()`，不捕获 `pages.value(0)`。
- #998 已修并 Fixes：`paleomainwindow_workbench_editflow.cpp` 头注明本 TU 只做装配，编辑流在 `MappingWorkbenchCommandController::runMappingEditFlow`。`WorkbenchText` 注明 tr 上下文保持 `PaleoMainWindow`。未重命名文件，避免动 `.ts`。
- #999 已修并 Fixes：`m_workbenchAttached` 是唯一完成开关；成功路径赋值，失败或空指针不置位。不再读写动态属性 `workbenchAttached`。与 `m_workflowsAttached` 不合并。
- #1000 当前代码已不成立：`attachWorkbenchRibbonMirrors` 绑定表只有 page 0 的 `ribbonRunPrediction` 和 page 2 的 fuse/polygonize/save。没有 `page == 1` 的 continue 项。
- #1001 已修并 Fixes：闪烁定位与剖面路径橡皮筋改为 `paleo::ui::interactionFill` / `interactionStroke`（`PaleoTheme::tokens().primary`，填充 alpha 60）。删除三条例外，`tools/ui-token-baseline.txt` 335→332。地质数据色与 token 定义未改。
- #1003 已修并 Fixes：`m_wellSectionStore` / `m_wellSectionFaultStore` 改为 `std::unique_ptr`。析构不再 `delete`；重绑用 `reset` / `move`。析构 TU 包含完整类型头。
- #1101 不在本分支。

## 命令与结果

- `python tools/check_file_budget.py --strict`：通过（超标 48 项与 baseline 48 一致，新增 0，回升 0）。
- `python tools/check_layering.py --strict`：通过（无层违规）。
- `python tools/check_ui_tokens.py --strict`：通过（violations 0，staleExceptions 空；例外条目 baseline 332，本批删 3 条）。
- `cmake --build C:\b\paleo-ui --target tst_dockmanager --target tst_c_workbench_commands -j 8`：通过（`BUILD_EXIT 0`）。首次在工作树 `build/` 配置失败，原因是对象路径超过 MSVC 250 字符上限。
- `ctest --test-dir C:\b\paleo-ui -j1 --output-on-failure -R "^(tst_dockmanager|tst_c_workbench_commands)$"`：2/2 通过。`tst_dockmanager` 2.03s，`tst_c_workbench_commands` 19.58s。
