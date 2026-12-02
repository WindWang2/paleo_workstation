# 时深关系与地震层位道：缺陷修复记录（2026-12-02）

起点 `2bc76905`（master），子模块 `vendor/Data_service` 起 `abbc489`。工作分支
`codex/paleo-td-horizon-tie-fixes-20261202`，子模块分支
`codex/seismic-framework-ordering-td-transparency-20261202`。

## 背景

用户在 HZ21-1-1 的单井综合柱状图上看到：地震层位 T80 换算到井上 4199.7 m，而柱状图
地层单位道的恩平组底在 4224.5 m；Tg 4467.5 m 对文昌组底 4456.0 m。逐项核对（只读，
评估工程 `D:\PaleoProjects\HY_eval_20261201`）结论：时深换算本身没有系统性错误——
井口处层位 TWT 采样与独立复算一致（差 < 1 ms），时深表时间零点在海平面、MD 自 KB
起算，与柱状图口径一致；全工区 18 口井 T80 对恩平组底的残差中位 −10 m、范围
−85…+84 m，是地震拾取与地层分层两套解释的真实差异。但沿链路查出四处程序缺陷：

1. **层位按平均 TWT 排序。** 只在隆起区有值的 Tg 平均时间小于 T83–T85，被排到它们
   之上：方案里是 `T80-Tg`、`Tg-T83`，没有 `T85-Tg`；HZ19-6-1D 井上 `T80-Tg`
   （3847–4495 m）把 `T83-T84` 整段包在里面。
2. **时深点的内部矛盾被静默吞掉。** `Merge_TDR` 里 HZ21-1-1 是 5 m 采样曲线与 80 行
   整毫秒实测点的混排，两者在 4.2 km 处差 14.6 ms（约 25–40 m）。导入期建框架自动取反
   符号、再剔除时间回落的点，28 个实测点被丢弃而没有任何提示；解析器只检查 MD 是否
   递增，不检查时间方向。
3. **导入期与显示期的时深处理不同源。** 柱状图标尺、连井剖面与井就绪判定要求口径已
   确认，且任何一处时间回落即整表拒收（`setCheckshots`）；本工区 119 张时深表口径全为
   空，按代码路径柱状图状态条报"时深关系存在，但时间单位、单/双程类型、时间基准缺失
   或不受支持"，而地震层位道却照常显示。确认口径后混排表仍因回落被整表拒收，导入期却
   早已用它建了地震层位道——同一张表两边结论相反。
4. **确认时深口径后不重建地震层位道。** 井上的 `地震层位`/`地震小层` 道与标志层是导入
   期物化的，`saveTimeDepthAlignment` 只写口径。且每批导入收尾都重建框架、旧修订生成道
   一律保留，同名道随收尾次数积累。

## 修复

### Data_service（子模块）

- `seismic_stratigraphy_builder.cpp`：层位顺序改为逐对比较共同 inline/crossline 格点上的
  |TWT|（按格点整数散列取模抽样，全测网约 2 万格），多数更深者排后，再做拓扑排序；
  可发射节点之间取平均时间最小者。少数方向占比 ≥10% 的层位对、无共同格点或深浅持平
  的层位对进 `report.warnings`。实测评估工程得到
  `T30…T73,T80,T83,T84,T85,Tg`（共同格点上的矛盾 ≤ 15/1541）。点数不超过抽样上限时
  全取共同格点；大测网抽样共同格点少于 8 个时不强行建立拓扑边，声明为秒的层位先
  换算到毫秒。
- 时深归一化留痕：`TdNormalization`（所用表、原始点数、保留点数）随 `WellTdCurve`，
  汇总进 `report.tdPointsDropped` / `wellsWithDroppedTdPoints` 与逐井 `warnings`，并以
  `payload.timeDepth` 写进 `地震层位标志层`。归一化规则本身未改。
- `SeismicStratigraphyBuildOptions::refreshMaterializedTracks`（默认 false，既有"旧修订
  生成道一律保留"的口径不变）：同井同方案上一次物化、物化后未被修改的生成道原地刷新到
  新修订（道与标志层对象 id 不变），并清掉未改的重复副本；同一井的两类生成道与标志层
  共享深度解释，只要其中一条被修改，该井整套生成道与标志层保留并进 `warnings`，不形成
  混合修订；已不能关联层位的井，未修改的生成道移除，改过的道与标志层保留。是否被修改按物化时写入 sheet
  的 `materializedRevision`（对象修订计数）与 `intervalCount` 判定，字段出现之前物化的
  道按"修订 == 1 + 行数"判定（评估工程 565 条道全部满足该不变量）。
- `time_depth_parser.cpp`：同一井内时间随深度回落的行数计为 `TIME_DEPTH_ORDER_REVIEW`
  复核问题（原值不改）。
- 契约与说明：`docs/requirements.md`、`docs/stratigraphic-framework.md`；测试
  `tests/stratigraphic_framework_tests.cpp` 新增三组。

### paleo_workstation

- `seismic::TimeDepthModel::normalizeCheckshots`（`src/domain/seismic`）：与导入期逐字一致
  的归一化（剔除非有限/负值 → 按深度稳定排序 → 同深 ≤1e-4 m 先取均值 → 再按深度序
  贪心保留时间严格递增 >1e-5 ms 的点）。同深均值若造成回落，该同深组会被剔除，绝不把
  非严格表交给插值；时间持平的相邻点保留并由严格接口拒绝，不靠删点伪造可逆校准。`SectionWorkbench::modelFor`、`WellSectionWorkflow::applyTimeDepth`、
  `wellreadiness::relationUsable` 装配前先过它，再建严格表：时间回落不再整表被拒，剔除数
  写进状态/警告（"时深表（N 个时间回落点未用）"）。`setCheckshots` 本身仍是严格接口。
- `paleo::area_model::refreshSeismicStratigraphy`（`src/io/areamodel.h`）与
  `paleo::refreshSeismicStratigraphyTracks`（`src/services/timedepthalignment.h`）：发布方案
  新修订并原地刷新生成道。
- 导入收尾 `finishImport` 改用 `refreshMaterializedTracks=true`：后续批次不再给每口井再添
  一对同名道；报告的层位矛盾与逐井时深剔除点进日志（最多 50 条）。
- 确认时深口径后（"时深口径"对话框保存，或"文档解释上下文"里随关系选择写入时深物理
  口径）经 `PaleoTaskService` 重建地震层位道，完成后在状态栏报告重建井数与提示条数；
  无任务服务时同步执行。确认/切换关系同时把该井的时深优选写入
  `correlation_time_depth_preferences_v1`，与口径确认在同一个 Data_service 事务内提交；
  整来源的无歧义井都记录，同来源多关系不擅自替用户选择；失败整体回滚。显式优选失效或不可用时也不退回另一张表。
  只切换关系、以及口径已写入但后续 Catalog 提交失败的 partial commit 也会触发重建；
  重建任务串行并合并到最新请求，避免并发写 head 后留下旧口径。

## 行为变化（合入后可见）

- 方案的单元身份按真实层序：`T80-Tg`/`Tg-T83` 变为 `T80-T83`/`T83-T84`/`T84-T85`/
  `T85-Tg`。**中间层位在某口井没有拾取时，依赖它的单元在该井不再出现**——评估工程里
  21 口井原先显示的 `T80-Tg` 是错序的副产物，T83–T85 缺失的井（含 HZ21-1-1）此后在该
  井段没有地震单元（与此前缺 T72/T73 等层位的处理一致）。已有工程需重建（重新导入收尾
  或确认一次时深口径）才按新序生成；绑定在 `T80-Tg` 等旧单元身份上的成果会按既有规则
  标为待复核。跨层位合并单元（如 T80–Tg 整体）需要显式的父单元/尖灭处理，未在本 PR 内。
- 确认口径后的混排时深表（HZ19-3-2、HZ21-1-1 型）在柱状图标尺、连井剖面与井就绪判定
  中可用，回落点剔除并如实报数；整表回落（不足两点）仍报"时深表无效"。
- 已打开的井道图不会自动重画，状态栏提示需重新打开。

## 本地验证

工作树 `C:/Users/wangj.KEVIN/projects/paleo-td-horizon-tie-fixes`，基线 `origin/master`（`2bc76905`），
子模块基线 `abbc489`。构建使用 Qt CMake 3.29.3 / VS 2022 Ninja / Release / MSVC x64，
`QGIS_PREFIX=vendor/osgeo4w`，configure 无错误，Office 编辑器依赖已接线。构建经共享锁、
`-j2`，测试 `ctest -j1`。

1. 最终构建（`cmake --build build --target paleo paleo_selfcheck tst_... --parallel 2 -- -k 0`）：
   `paleo`、`paleo_selfcheck`、受影响测试及回归目标全部成功退出码 0；新增偏好测试壳
   `tst_dataservice_preferences` 也成功链接。
2. 核心受影响集（`ctest --test-dir build -j1 --output-on-failure --no-tests=error -R
   "^(tst_timedepthmodel|tst_timedepthalignment|tst_areaimport_finalization|tst_wellsection_workflow|tst_dataservice_framework|tst_dataservice|tst_projectsetup|tst_dataservice_preferences)$"`）：
   **8/8 通过**（含层序/归一化/刷新、时深模型、口径重建、导入收尾、连井工作流、
   Data_service 服务与偏好契约）。
3. 扩大回归集（`ctest --test-dir build -j1 --output-on-failure --no-tests=error -R
   "^(tst_document_sources_hy|tst_realprojectacceptance|tst_welllogset|tst_mappingworkbench|tst_deviatedseismic|tst_sections_alignment|tst_sectionhorizons|tst_seismic_welltie|tst_wellsection|tst_wellsection_ui|tst_seismic_section|tst_seismic_sectionui|tst_inversion_welltd|tst_document_relation_reader|tst_document_relation_session|tst_document_sources|tst_dataservice_objects|tst_stratigraphy_time_depth_selection|tst_analysisresultsync|tst_areamodel|tst_nativeimport|tst_dataservice_model_changes|tst_dataservice_horizon_semantics)$"`）：
   **23/23 通过**。选择集内没有 Not Run 项。
4. `build/paleo_selfcheck.exe`（offscreen，cwd=仓库根）：`SELFCHECK OK — 921 ms total`。
5. `paleo.exe --check-runtime`（`Start-Process -Wait` 等待 GUI 进程）：进程退出码 0，
   JSON `ok: true`，`errors: []`。直接用 `&` 调 GUI 程序时 PowerShell 不等待、得到空
   `$LASTEXITCODE`，已用等待方式复核，不把它误报为运行时失败。
6. 全量源码闸门（`ctest --test-dir build -j1 -E "^tst_" -LE "core|perf"
   --output-on-failure --no-tests=error`）：**68/68 通过**。
7. `python tools/check_layering.py --transitive --qgis-include
   vendor/osgeo4w/apps/qgis/include`：退出码 0，功能层 QtWidgets 边 0，重边 47、
   重 TU 40，均不超过冻结基线。
8. `python tools/check_file_budget.py --strict`：退出码 0；baseline 48，新增 0、回升 0。
9. `python tools/check_tidy.py --base origin/master --build-dir build --clang-tidy
   C:/Qt/Tools/QtCreator/bin/clang/bin/clang-tidy.exe`（18.1.7）：**8 个 TU 全部 OK**。
10. `git diff --check`、`check_ts_stale.py`、`sync_en_ts_skeleton.py --check`：全部退出码 0。

调试过程中实际修复的问题：默认空 `std::function` 被指针判空后解引用（`bad function
call`）、两处测试夹具漏写文件、同深均值用例的手算错误、同来源多关系误报冲突、重复
时间语义回退，以及审查发现的单位/重复点/优选/并发/部分提交问题；最终没有遗留失败项。

未覆盖项：未全量重新编译运行所有无关 `tst_*`；未做手工 GUI 重开井道图的目视验收；
托管 CI 未查询、未等待（按 AGENTS.md 以本地验证为准）。

## 未覆盖与已知限制

- 哪一族时深点（采样曲线或实测点）权威仍由解释人员判断；本 PR 只保证两边用同一条曲线
  并把剔除数摆到明处。
- 重建是全工区的（全部层位点扫描一遍），大工区需数秒到数十秒，故放任务服务。
- 井道图与连井剖面已打开的视图不随重建自动刷新。
