# issue #976 批2：删除 ConstraintJob 死适配栈（2026-12-13）

分支 `codex/issue-976-batch2`，基线为批1已入 master 后的 `origin/master`。
本文只记批2的基线收敛与本地验证；批1 `runFactorWork` 收口证据见前批 PR。

## 交付边界

- 删除生产零调用、仅测试消费的 `startConstraintJob` / `ConstraintJob` variant
  适配栈：`ConstraintJobKind`、`ConstraintJob`、三段分派、临时路径枚举与
  `src/workflow/constraintfactorjobs.cpp`（293 行）一并移除。
- 各具体 job 的裸 `prepare*/compute*/publish*` 接口保留：LocalDirection/
  Geostat/AnalysisContour 仍是 workflow 内 canonical `runFactorWork` 的输入快照/
  publish 载体；AnalysisContour/InterpretiveContour 也仍被约束页既有手工
  `m_taskSvc` 链直接消费（InterpretiveContour 的 workflow 入口本身仍同步）。
- `tst_factorworkflow` 原三条死栈用例改写为生产 `generateContours` 异步链：
  任务服务在场时必须进入 runner、成功发布声明/信号、忙则拒绝、排队取消不进
  publish/不留声明。该入口经 `MappingWorkbench::generateContours` 被命令控制器
  真实消费（AppContext 向同一 ConstraintWorkflow 注入任务服务）；批1的
  compute 内取消与 session-switch 用例继续保留。
- 现役设计/计划/TODO 与源码注释同步改口；`docs/progress`、ledger-archive、
  审计快照等历史证据不改写。`.ts` 目录不做全量 lupdate/手工重写，本批无新增
  `tr()` 字面量。

显式未收口：InterpretiveContour 的 workflow 入口仍同步，约束页
contour/interpretiveContour 的手工任务链仍在 `ui/`；因此本批只宣称已收口
workflow 路径的 canonical 编排为 `runFactorWork`/`JobRunner`，不宣称全部生产
异步入口已经唯一。payload 归并、ui 手工链收口、seismic `std::thread`、
全局 `parallelFor`、seismic session-guard 测试与线程数注释仍属 #976 后续。

## 基线收敛（只缩不涨）

| 基线 | 本批变化 | 当前剩余/口径 |
|---|---:|---|
| `tools/qgs-audit-baseline.txt` | 132 → 131（删 `src/workflow/constraintfactorjobs.cpp`） | 131 文件 |
| `tools/qgis-spread-baseline.txt` | 169 → 168（删同一文件） | 168 文件；workflow 散布 49 → 48 |
| `tools/transitive-baseline.txt` | `heavy_tus` 37 → 36 | `heavy_edges` 45 不变；少 1 个受染 TU |
| `tools/file-budget-baseline.txt` | factor 1579→1578、geostat 1925→1924、constraintworkflow 2007→2005 | 均仍超冻结阈值，只随实际行数下调 |

module source 清单同步删除 `src/workflow/constraintfactorjobs.cpp`；无新增
target、无新增/改挂 ui 源、无新增测试链接边。

## 本地验证

> 以下命令均在 `git fetch && git rebase origin/master` 后的工作树运行（rebase 目标
> `aefd8f0e`，#980 批2）；后续未再改源码/测试，仅做文档证据与过时词表收尾。

- 构建：Windows MSVC/Ninja，vendored OSGeo4W/QGIS 依赖，`--parallel 4`：
  `cmake --build build --target paleo_workflow tst_factorworkflow tst_geostat_workflow tst_singlefactor_fieldcontours tst_singlefactor_asynccontour tst_workflows --parallel 4`
  exit 0（经 build/ 本地辅助注入 VsDevCmd 与依赖 PATH；reconfigure 后链接
  `paleo_workflow.lib`、`tst_factorworkflow.exe`、`tst_geostat_workflow.exe`、
  `tst_singlefactor_fieldcontours.exe`、`tst_singlefactor_asynccontour.exe`、`tst_workflows.exe`）。
- 聚焦测试（Qt offscreen，Windows ctest 串行）：
  `PALEO_CTEST_ARGS='-R ^(tst_factorworkflow|tst_geostat_workflow)$' powershell.exe -NoProfile -ExecutionPolicy Bypass -File ./paleo-dev.ps1 test`
  → 2/2 通过（`tst_factorworkflow` 88.96s，其中 QTest 54 passed/0 failed/2 skipped；
  `tst_geostat_workflow` 39.05s）。
  `PALEO_CTEST_ARGS='-R ^(tst_singlefactor_fieldcontours|tst_singlefactor_asynccontour|tst_workflows)$' powershell.exe -NoProfile -ExecutionPolicy Bypass -File ./paleo-dev.ps1 test`
  → 3/3 通过（`tst_singlefactor_fieldcontours` 19.42s、
  `tst_singlefactor_asynccontour` 44.77s、`tst_workflows` 45.08s）。
- 源码闸门（同一 rebase 后工作树，均 exit 0）：
  - `python tools/check_file_budget.py --strict`：323 项，超限 0，可收缩 0。
  - `python tools/check_module_sources.py --check`：40 模块 / 5 可执行目标，清单一致、
    `src/**/*.cpp` 全覆盖、无跨模块重复。
  - `python tools/check_layering.py --strict`：无层违规；paleo-data include 92/92，新增/可收缩 0。
  - `python tools/check_layering.py --qgs-audit --strict`：131/131，新增/可收缩 0。
  - `python tools/check_layering.py --link-audit`：通过。
  - `python tools/check_qgis_spread.py --strict`：168/168（workflow 48 + ui 97 + 其他 23），新增/可收缩 0。
  - `python tools/check_layering.py --transitive --strict --qgis-include C:/Users/wangj.KEVIN/projects/paleo_workstation/vendor/osgeo4w/apps/qgis/include`：
    `heavy_edges` 45、受染 TU 36，功能层直连 QtWidgets 0。
  - `python tools/check_ts_stale.py`：0 个 tr 字面量缺失。
  - `python tools/sync_en_ts_skeleton.py --check`：zh/en 13074/13074，missing/extra 0。
  - `python tools/check_l10n.py`：PASS。
  - `python tools/check_docs_drift.py`：通过。
  - `python tools/check_ui_target_sources.py --seismic-enforce`：无新增/改挂 ui 源，
    seismic 源 55/55 归 `paleo_ui_seismic`。
  - `python tools/check_test_link_policy.py --level error`：相对 merge-base 新增测试 0，无新增重链。
  - `git diff --check origin/master..HEAD`：通过。

已知不覆盖：未跑全量 ctest；构建验证按批1口径覆盖受影响 target，并非 all target 全量构建；master 既有红（如
`tst_mappingworkbench::newMapStartsContinuousPainting(sidebar-preserves-existing-view)`、
`tst_commandshell::englishCatalogCoversEveryCommand`）不由本批处理。
