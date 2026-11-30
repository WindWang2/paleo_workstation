# K2：原生单井曲线视图与显示原子（实施记录）

- 分支：`codex/paleo-k2-agent-well-display-atoms-20261129`（worktree `../paleo-k2-agent-well-display-atoms`）
- 基线：`7a5b4cf7e914e2559d513a4e9e26aa7157db759f`（= 任务书调研快照 = 开工时 `origin/master`）
- 构建挂点：`cmake/extra-k2-agent-well-display-atoms.cmake`（根 `_paleo_extra_manifest` 仅追加一行，无 GLOB）
- 日期：2026-11-29 / 30

## 1. 交付范围

把**既有**原生单井曲线视图（`DataPreviewTabs` 页内的 `WellComposite::WellCompositePanel`，受管 LAS
文件预览路径与 current RAW 的 Data_service 模型预览路径）开放为 Agent 可调用的显示原子。不新增
绘图、不复制业务：所有显示修改都落在同一个原生面板对象上，用户随后在原生界面的改动照常生效。
不占用的面：controller/Pi/G2/H7 状态机、J1 数值/成果读、J2 地图观测、I3/I4/I5 原实现、
`Data_service` gitlink、预览共享池/缓存、P5 范围文件。

| 项 | 值 |
|---|---|
| contract | `paleo.well-display.v1`（恒在回执内） |
| 恒 Read | `paleo.well_view_list`（列举已打开视图）、`paleo.well_view_get`（读一个视图的真实显示状态）、`paleo.open_curve_view`（窄打开：`well_id`+`asset_id`+`version_id` 精确三元组） |
| Read\|Presentation | `paleo.well_view_set_tracks`（宽度/显隐/网格/有限顺序）、`paleo.well_view_set_curve_display`（量程上下限/对数/颜色/线型/线宽）、`paleo.well_view_set_depth_view`（MD 视窗/全井/深度标签单位）、`paleo.well_view_clear_overrides` |
| 临时句柄 | 视图 `wv-`、道 `tk-`、曲线 `cv-` + 24 位小写十六进制（进程内、按视图代次；关闭/重建/切版本即失效） |
| 显示修订 | `state_token` = 进程内随机盐 + `view_ref` + 代次 + 面板显示修订号的 SHA-256 前 32 位；原生界面任何显示变化后旧 token 失效（`stale_state_token`，零变更） |
| 上限 | 业务 ID ≤128 字符；list 每页 1–32（默认 16）、游标 ≤160；单宿主 ≤64 个视图；每视图回执 ≤64 道；每调用 ≤32 条补丁；文本 ≤200；告警 ≤8；道宽 40–2000；网格密度 0–3；线宽 0.5–5；打开截止 60 s |

### 临时与持久的边界（任务书的核心约束）

- Agent 的显示修改是**实例内临时覆盖**：每字段记 `{agent, base}`，只存在于该面板实例。
- 用户此后在原生界面改动某字段 ⇒ 该字段归用户（**按值对账**：仍归助手所有的字段其活值一旦
  不等于助手值即移交）。量程上/下限、道宽、显隐、网格、对数、颜色、线型、线宽各自是一个字段；
  道配置对话框只移交其差量里的键——用户原样确定时，仍归助手的键在曲线重注入后补回。
- 所有持久化写的都是**去掉仍归助手覆盖后的用户基底**：会话道配置（QSettings）、道宽集、
  sidecar `curveOverrides`、面板析构保存。没有用进程级 `disableSettings`、全局 sidecar 开关、
  长期断开信号或冻结 QSettings。
- `clear_overrides` 只把仍归助手的字段还原到用户基底；已被用户接管的字段保持用户值。
- 只读 sidecar 策略：助手打开调用栈内创建的面板遇到坏 sidecar 只报告——不 `.corrupt` 备份、
  不覆盖、不修复/迁移；该面板随后的持久化如实失败。用户普通打开保持既有行为。

### 打开的生命周期

`open_curve_view` 恰一个终态：`ready`（真实装配完成且有 MD 曲线，返回 `view_ref`）/
`pending`+`open_timeout`（截止先到，页面事实保留）/ `failed`（`no_md_curves`、
`unsupported_well_log_source`、`view_open_failed`、`view_load_failed`）/ `cancelled`
（`view_closed`、`view_superseded`）/ `needs_user`（目标页含未保存解释编辑）。同目标已有页
（含用户自行打开的页）聚焦复用、不重建；外链版本先过 ReportOnly 的 SHA 门，失配只回报。

### 两个预览支路

| 支路 | 触发条件 | 装配方式 | `source_kind` |
|---|---|---|---|
| 受管 LAS 文件 | 版本文件后缀 `.las`，`buildWellLogContent` | 同步或任务池两段式（`requestLas`） | `file_las` |
| current RAW 模型 | 版本 `extra.areaModelSourceId > 0`，`buildAuxiliaryXmlContent` | `XmlPreviewSession` 异步 → `loadWellData` | `model_raw` |

## 2. 文件对应

### 新增实现

| 文件 | 层 | 行数 | 职责 |
|---|---|---|---|
| `src/services/agentwelldisplayaccess.h` | 数据 | 97 | 纯 Qt 的 `Access` 接口（含 `cancelOpen`）、工具名常量、全部上限 |
| `src/ai/chat/welldisplaytools.{h,cpp}` | 功能 | 41 + 679 | 七工具描述、嵌套/关系严格校验（句柄形状、重复、枚举、范围、float 可表示性、未知键）、参数与结果 schema |
| `src/workflow/agentwelldisplay.{h,cpp}` | 功能 | 78 + 247 | 受信 catalog 目标解析、单在途 open + 有限截止、取消（透传到视图侧）/顶替 |
| `src/workflow/aichattoolrunner_welldisplay.cpp` | 功能 | 86 | runner 精确名分支：live 上下文效果门复核后委托 |
| `src/ui/wellcomposite/wellcompositeagentdisplay.h` | 视图 | 97 | 面板侧 typed 值合同（补丁/请求/回执结构） |
| `src/ui/wellcomposite/panelagentdisplay_internal.h` | 视图 | 132 | 覆盖层内部状态与家族内共享助手 |
| `src/ui/wellcomposite/panelagentdisplay.cpp` | 视图 | 876 | 面板临时覆盖层：应用、按值对账移交（含排序的结构对账）、清除、只读 sidecar 策略 |
| `src/ui/wellcomposite/panelagentdisplay_persist.cpp` | 视图 | 173 | 持久基底投影（会话道配置/道宽集/sidecar）与道配置对话框的接管规则 |
| `src/ui/agentwelldisplayadapter.{h,cpp}` | 视图 | 87 + 894 | `Access` 实现：视图表、临时句柄、`state_token`、打开代次/作废、有界 JSON 投影、回执文本净化 |
| `src/ui/datapreview/datapreviewtabs_welldisplay.cpp` | 视图 | 363 | 视图登记/代次/失效、窄打开（含异步复验窗口内的重判定）、页面事实 |
| `src/ui/paleomainwindow_agent_welldisplay.cpp` | 视图 | 22 | 主窗侧适配器工厂（幂等） |
| `src/app/agentwelldisplaywiring.{h,cpp}` | 组装根 | 21 + 37 | 生产装配（`main.cpp` 调用） |

### 测试

`tests/tst_k2_well_display_{contract,panel,views,model,pi}.cpp` + 夹具
`tests/k2_well_display_{fixture,hostfixture,outcome,warnspy}.h`（见 §3）。

### 共享文件增量（均为窄改写）

- `CMakeLists.txt`：manifest +1 行。
- `src/ai/chat/domaintools.cpp`（+30）：schema / 校验 / 工具表各 +1 委托；七工具**精确名集合**
  分派分支（未知键先交严格解码器，自授权限键得机器码）。
- `src/workflow/aichattoolrunner.{h,cpp}`、`aichattoolrunner_readiness.cpp`：供给 setter、startNext
  精确名分支、stopCurrentRound/析构取消在途打开、readiness（open 需 catalog；provider 缺位得
  `well_display_provider_unavailable`）。
- `src/ui/wellcomposite/wellcompositepanel.h`（+56）：K2 公开 API 与 `agentAssemblyFinished` 信号。
- `paneltracks.cpp`（±32）：会话记忆落盘改写基底投影（`persistenceSpecs`）；道配置对话框应用后
  调用 `agentAfterUserConfigDialog`；sidecar 回写过滤仍归助手的键，无差量不重写。
- `trackconfigdialog.{h,cpp}`（+6 / ±12）：差量按控件能表示的值计算（审查 B1）。
- `paneledit.cpp`（+7）：只读策略下 `persistSidecar` 如实失败。
- `wellcompositepanel.cpp`（+14，另含一处 else 体缩进）：坏 sidecar 的只读分支。
- `paneldata.cpp`（+14）：重装时清覆盖、装配终态通知（含失败/无数据路径）。
- `paneldepth.cpp`（+4）、`compositebody.cpp`（+8）：跳深度/书签跳转/钉注跳转视为用户导航
  （移交视窗）；`wellcompositecanvas.{h,cpp}`（各 +5）：新增窄信号 `userViewportNavigated()`
  （滚动条/键盘/滚轮/平移/双击）。
- `src/ui/datapreview/datapreviewtabs.{h,cpp}`（+59）：登记结构、打开代次、关闭/重建时的移除。
- `datapreviewtabwelllog.cpp`（+6/−2）：面板创建点与装配完成点各一行委托——
  `buildWellLogContent` **净零行**（冻结基线 238 行不变）；`panelsetup.cpp::setupUi` 未动。
- `datapreviewtabxml.cpp`（+12）：模型支路登记与 sidecar 策略（只属本次打开的目标资产）。
- `src/ui/paleomainwindow.h`（+4）、`src/app/main.cpp`（+6）：工厂声明与产品装配调用。
- `docs/UI_LAYER_PLAN.md`：主窗家族 36→37 TU 的现状行与家族表（+1 行归因 K2）。
- `tests/tst_aichat.cpp`：工具总数 47→54、精确名单 +7、必填参数策略豁免只读列举
  `paleo.well_view_list`；`tests/tst_aichatprojectquery.cpp`：名单 +7。
- `translations/paleo_zh_CN.ts`、`paleo_en.ts`：各 +43 条（源文 + 英文译文；按术语表用「道」）。
- `docs/evidence/k2-well-display-atoms-20261130/`：真实窗口截图 4 张 + 模型请求转写。

## 3. 本地验证

全部为本地验证；未查询、未等待、未重跑托管 CI。构建/测试经本 worktree 本地驱动执行：环境
函数（MSVC 环境、vendor 环境、Ninja 前缀修复）由 `paleo-dev.ps1` 原样取出，configure 指向仓库
管理的 `vendor/osgeo4w` 锁定前缀，`cmake --build --parallel 4`，`ctest -j1`（offscreen）；并行
重活经共享 mkdir 互斥锁串行（`.git/paleo-parallel-20261128-j/heavy-build.lock`）。未升级任何
依赖锁；`Data_service` gitlink 未动。

### 编译

`paleo` 与 `tst_k2_well_display_{contract,panel,views,model,pi}` + 回归集 36 个目标：零错误
（最终提交内容上重跑）。

### K2 五测（`ctest -j1`，最终内容）

| 测试 | 结果 | 覆盖 |
|---|---|---|
| `tst_k2_well_display_contract` | 12 passed | 工具表与 schema（含失败字段声明）、嵌套/关系严格校验、float 可表示性、精确名分派、provider 缺位、同步直通、受信目标解析（错类型/外资产版本/未关联井/未决井/模板来源）、截止、取消（到达视图侧）/顶替恰一终态 |
| `tst_k2_well_display_panel` | 14 passed | 真实 `WellCompositePanel`/Canvas：道/曲线/测深应用与 getter 回读、样值数组哈希不变、会话/道宽集/sidecar/析构保存只含用户基底、按字段接管、道配置对话框只移交差量、原样确定不落盘（控件量化）、结构性增删道不移交排序、清除、只读 sidecar 不备份不覆盖、受保护目标整体拒绝、量程 float 可表示性 |
| `tst_k2_well_display_views` | 13 passed | 受管 LAS 文件路径端到端（真实 `DataPreviewTabs` + 主干导入）：list/get 不开页、open→get→set_*→用户接管→clear→关闭→重开、用户已开页复用不重建、目标拒绝在任何页面动作前、SHA 失配只回报、未保存编辑 needs_user、非 MD 轴 `no_md_curves`、兄弟来源逐曲线、异步截止 pending/晚就绪/关闭收口、异步 SHA 复验窗口内的四种竞态、回执文本净化 |
| `tst_k2_well_display_model` | 7 passed | current RAW 模型支路（LAS → Data_service → `registerAreaWells/Sources`）经生产 `installAgentWellDisplayAccess` + `CapabilityHost` + 真实 runner 全链；只读工程下 Presentation 门拒绝且零变更；坏 sidecar 只读策略（状态进回执）；真实 `PaleoMainWindow` + `main.cpp` 同一装配函数 |
| `tst_k2_well_display_pi` | 3 passed | 随构建交付的锁定 Pi/Node 运行时 + 回环受控模型端点 → 生产工具表/Controller/Runner/Host → 真实原生井曲线视图；四个用户轮共 14 次工具调用；离屏与真实 windows 窗口两种模式均通过 |

### 受影响回归（35 个 C++ 测试，`ctest -j1`，最终内容上复跑）

32 通过；3 个失败与基线红项清单逐用例一致（非 K2 引入，断言与行号逐一同）：
`tst_aitoolresultview::dockIntegrationAttachesStructuredView`、
`tst_i3_map_display_atoms::registryAndDispatchIsolation`、
`tst_i4_navigation_atoms::dispatchRoutesExactNamesOnly`。
`tst_aichat` 首轮因工具总数/必填参数策略两处清单未增项而红，增项后 19 passed。
`tst_aichatcapability` 在审查修复后的第一次合并跑里红过一次（该跑未留存失败输出），随后单独
3/3、再次合并跑与最终构建直跑均 9/9——未能复现；该测试不触及 K2 工具，未改它，按抖动记录。

### Source gates（与 `.github/workflows/ci.yml` Source gates 步同一批脚本）

最终内容上重跑，全部 exit 0：`layering` 族（含
`--transitive --qgis-include vendor/osgeo4w/apps/qgis/include`：功能层 QtWidgets 黄牌 0 / 视图层
记录 4 / 重头出闸 47，未超基线）、`qgis_spread`、`ui_invariants`、`ui_size`、`ui_tokens`、
`file_budget`（48 项 = 基线 48，新增 0）、`i18n`、`ts_stale`、`en_ts_skeleton`、`l10n`、
`qgis_versions`、`docs_drift`、`ci_scripts`、`env_redset`、`agent_python_*`、`pi_agent`。
ctest 闸门项（上述脚本 + `test_manifest`、`extra_manifest_selftest`、`cpp_mainline` 及各自
selftest）：46/46 通过。
`check_tidy.py --base origin/master`（clang-tidy 18.1.7，改动 TU 54 个）：exit 0（审查前后各一次）。
`git diff --check`：干净。未改任何 `tools/*-baseline.txt`。

### 真实窗口证据

`PALEO_K2_GUI_EVIDENCE_DIR` + `QT_QPA_PLATFORM=windows`：原生预览标签放进顶层窗口并等到上屏，
真实 Pi 进程跑完四轮；截图与转写在 `docs/evidence/k2-well-display-atoms-20261130/`。

### 未覆盖

- 未跑全量 711 项测试，只跑了上述点名集合 + Source gates；未跑 Linux 车道、San/UBSan、性能档。
- Pi 测试用回环脚本模型（非真实 LLM）；脚本模型按宿主回包里的工具结构决定下一步。
- 「页面已登记后面板被换成失败面」的 `view_load_failed` 分支：文件路径在 Agent 流程里不可达
  （头可解而整份解析失败的文件在导入期即被同一解析器拒收；文件被改写则先被 SHA 门拦下），
  模型支路在图表读取失败时可达；该分支只有代码路径，没有自动化用例。
- 没有基于像素的断言；截图是人工可读证据。

## 4. 验证中查实的事实与修正

### 被测代码缺陷（均已修复并有用例钉住）

独立审查查出的缺陷（对话框量化泄漏、异步复验窗口竞态等）与处置见 §5；下面是跑测试时查实的：

| # | 现象 | 根因 | 修复 | 钉住 |
|---|---|---|---|---|
| D1 | 用户自行打开的页被助手「打开」重建 | 复用判定依赖 `m_chosenVersionOfAsset`，该键只由版本导航写入 | 改按登记事实（页面实例/请求版本/井）判定 | views `userOpenedViewIsReusableWithoutRebuild` |
| D2 | 道配置对话框原样确定后，量程/颜色被误判为用户接管 | 曲线重注入把显示键复位到池值，按值对账当成用户改动 | 只移交对话框差量里的键；其余仍归助手的键在重注入后补回 | panel `configDialogTakesOverOnlyEditedFields` |
| D3 | 用户只改量程下限，上限从助手值跳回池值 | 量程被当成一个整体字段 | 拆成 `scale_min`/`scale_max` 两个字段 | panel 同上；`agent_fields` 逐限报告 |
| D4 | 模型支路打开永不收口（异步装配） | `agentNoteAssembled` 先发信号后置「已装配」，观察方被叫醒时读到的仍是未装配 | 先落状态再发信号 | model 四个用例 |
| D5 | 非 MD 打开的告警为空 | 告警按 `isVisible()` 判定，同步打开栈里页面还没挂进标签页 | 改按标签自身 `isHidden()` | views `nonMdAxis…` |

### 测试侧误判（按实测改正期望）

- 夹具 `A1.Las` 头注 `STOP=2200.075`，数据体只有 2000 行（252.575–502.450 m）：覆盖取自真实
  样本，不采信头注。
- 行数少于头注 `STOP` 的 LAS 被主干解析为更短的合法测井（整份可解），不是失败。
- 同标题的曲线道在道宽集（按标题键控的既有口径）里共用一条。
- 生产 Controller 对每个用户轮限 5 次工具往返：Pi 场景按真实用法拆成四轮。
- 离屏平台下 `PaleoNotify::warning` 只写 `qWarning`：「原生提示如实报告」按告警文本取证
  （`tests/k2_well_display_warnspy.h`）。
- Windows 原生 QSettings 走注册表：用例进出都清本井的会话道配置，避免跨用例残留。
- 主干导入的版本是托管副本（`managed = true`），不走 SHA 门：要构造「指纹复验期间」的窗口，
  须用带正确指纹的外链版本（`managed = false`）；回调经事件循环投递，发起后、泵事件前的
  用户动作确定地落在窗口内。

## 5. 独立审查记录

由未参与实现的 Agent 只读审查完整 diff（对照任务书十条硬约束与宿主契约）。结论：架构成立
（逐字段 `{agent, base}` 覆盖、六个持久化点都走基底投影、精确名分派、分层寿命守卫），
无越层 / 越权 / 线程 / 事件循环 / 预算问题；2 个阻断、5 个应修、若干备注。逐条核对代码后
均属实，处置如下（「验证」列是修复后重跑的用例）。

| 级别 | 发现 | 处置 | 验证 |
|---|---|---|---|
| B1 | 道配置对话框的控件会把值量化（量程两位小数、道宽 24–600 整数），差量却按原始值比较：原样确定会把助手的 `10.3456789` / `1500.5` 当成用户改动移交并落 sidecar/会话 | 差量改按控件能表示的值计算（`m_shownScale` / `m_shownWidth`）；未动的道宽保持原值。**未**把工具取值域收窄到两位小数：真实测井（如孔隙度）需要更细的量程，原生对话框只是显示时取整，原样确定现已无损 | panel `untouchedConfigDialogKeepsAgentValuesItsWidgetsCannotRepresent`（sidecar 逐字节不变、会话道配置不变、仍归助手所有） |
| B2 | 异步 SHA 复验窗口：复用 / 未保存编辑 / 页面存在性只在发起时判定，回调无条件重建（用户关页后仍重开、复验期间产生的未保存编辑被静默丢弃、被顶替的旧版本可能最后落屏）；cancel/顶替不达标签侧 | 每资产打开代次 + `DataPreviewTabs::cancelWellDisplayOpen` + `Access::cancelOpen()`（编排层 `cancel()` 透传）；回调内重做复用/关页/未保存编辑判定（关页 ⇒ `cancelled`/`view_closed`，未保存 ⇒ `needs_user` 并把页带到前台）；更新打开先作废旧代次再发起 | views `asyncShaWindowRechecksPageFacts`（a 未保存编辑 b 关页 c cancel d 顶替）；contract `cancelOpenCalls` |
| S1 | 装配失败后登记残留而面板已销毁：复用判定只看页面/版本/井，之后的打开永远 `view_load_failed` 而不重建 | 复用须面板存活，否则走重建（= 重试） | 代码路径；失败面在 Agent 流程里不可达（见 §3 未覆盖），无直接用例 |
| S2 | `well_view_get` 的曲线数无上限（只限了道数） | `kMaxCurvesPerTrack` 16、`kMaxCurvesPerView` 128；道级与视图级 `curves_truncated` | views 主用例断言标记存在；未构造超限道 |
| S3 | 回执文本净化只折叠 `/` 开头的 token：Windows 盘符路径与 UNC 路径会进模型回执 | K2 本地包装 `AgentWellDisplayAdapter::sanitizeText`（先走既有净化，再折叠盘符/UNC 路径），用在 detail / 失败面 / 告警三处。共享的 I4 净化函数未改（不在本任务所有权内）——建议在 I4 范围内补同一规则 | views `modelTextNeverCarriesHostPaths` |
| S4 | 助手重排后只要道集合变化（增删道）就把助手的顺序当成用户顺序持久化 | `reconcileOrder`：相对顺序未变 ⇒ 保留覆盖，新道按当前序列插入基底序列与助手序列；相对顺序变了（用户重排）才整体移交 | panel `structuralTrackChangeKeepsAgentOrderOutOfPersistence` |
| S5 | 量程按 double 校验、落成 float：`1e-50` + 对数轴变成 0，`1e300` 变成 inf，曲线静默消失 | 合同层拒绝超出 float 范围 / 非零下溢的输入；面板按落成后的 float 复核（含对数轴正下限） | contract `scaleLimitsOutsideFloatRangeAreRejected`、panel `scaleLimitsMustHoldOnTheNativeFloatCurve` |
| n1 | 钉注右键「跳转到该深度」不触发用户导航信号：清除时会跳回 | 发 `userViewportNavigated`（与书签跳转同口径） | 代码路径；无直接用例（书签跳转的移交由 panel `depthView…` 覆盖） |
| n2 | `get`/`set_*` 失败回执带 `status`/`detail`/`reason`/`field`，结果 schema 未声明（`additionalProperties:false`） | schema 基线属性声明这四个字段 | contract `toolRegistryExposesExactSevenNames`（七工具逐一断言） |
| n3 | 单宿主 64 个视图上限静默丢弃，`total_count` 少报 | list 回执加 `truncated` | 代码路径 |
| n4 | `needs_user` 不把含未保存编辑的页带到前台，用户得自己找 | 聚焦该页并回报 `page_focused` | views B2 用例 (a) |
| n5 | 同一打开调用栈里顺延重建的其他资产继承了只读 sidecar 策略 | 策略只属于本次打开的目标资产（`m_wellDisplayOpenTarget`） | 代码路径 |
| n6 | 坏 sidecar 的只读状态不进任何回执 | `well_view_get` 的 `provenance.sidecar`：`normal` / `read_only_corrupt` / `unknown` | model 两个用例 |
| n7 | 测试夹具把栈上 `Outcome*` 交给回调且回调里用 `QVERIFY`：迟到/重复回调是 UB 而不是干净的失败；宿主夹具只读第一次 `toolFinished` | 共享 `tests/k2_well_display_outcome.h`：回调只捕获共享状态并计数，用例断言 `deliveries() == 1`；宿主夹具再泵 20 ms，第二次终态即报 `test_double_finish` | 全部 K2 用例改用共享夹具 |
| n8 | 过期注释（量程「整体移交」）、死字段 `Environment::documentId`、无效的析构自增 | 已改 / 已删 | — |
| n9 | `panelagentdisplay.cpp` 977 行贴近 1000 行闸 | 持久基底投影拆到 `panelagentdisplay_persist.cpp`（876 + 173 行） | `check_file_budget.py --strict` |
| n10 | `setSourceDataPath` 的 else 体未缩进 | 已缩进（行数不变） | — |

未处置（记录为已知边界，理由如下）：

- **复制道**（`onTrackDuplicateRequested`）以当前显示宽度创建新道——这是用户主动以所见样式新建
  的用户对象，其宽度随后作为该新道的用户基底持久化；不改。
- **视口不可信时**（画布正文 < 80 px）记下的视窗基底可能是临时跨度：该情形只出现在未布局的
  小窗，清除时仍按记下的值还原；不改。
- **只读 sidecar 面板的 `saveDerived()` 不 `markSaved()`**：沿用既有 D3.11 规则（sidecar 保存
  失败不得清脏态，否则钉注/审计静默丢失）；现在该状态经 `provenance.sidecar` 对模型可见。
- **Pi 测试在运行时缺失时 `QFAIL` 而非 `QSKIP`**：按任务书「必需环境缺失是阻塞，不是通过」。
  完整构建里运行时随构建交付（configure 时 `office-editor` / Pi 供给缺失都会告警）。
- **通知的模态兜底**：`PaleoNotify::warning` 只在没有通知宿主时才退到模态框，属既有通知层
  行为，正常壳内是非模态卡片。

## 6. 已知限制

- **句柄是进程内的**：`view_ref`/`track_ref`/`curve_ref`/`state_token` 跨进程无意义；视图关闭、
  重建、切版本后代次递增，旧句柄得 `stale_view_ref`。
- **临时覆盖不跨会话**：重开视图后助手的临时显示不复活，只有用户基底（含用户接管的值）保留。
- **道顺序是有限重排**：`order` 只在带 `order` 的目标道之间重排并占据它们当前的槽位；其余道不动。
- **同标题道共用一条宽度记忆**（既有按标题键控口径，K2 未改）。
- **回执是有界的**：每视图最多 64 道、告警 8 条、文本 200 字符；更大的视图按
  `tracks_truncated` 如实标记。
- **工具不支持的来源**：综合模板资料（`logCompositeTemplate`）、非 LAS 且无模型来源的
  `well_log` 得 `unsupported_well_log_source` / `unsupported_well_log_format`；预测成果道、
  文档绑定道、深度标尺道不可配置（`configurable=false` + `reason`）。

## 7. 可重放样例（真实 Pi 进程 + 真实 windows 窗口运行捕获；ID 来自临时测试工程）

完整转写：`docs/evidence/k2-well-display-atoms-20261130/transcript.md`。要点：

```text
用户：open the K2-MODEL curve view and describe its current display
  paleo.query_project {"topic":"wells"}                         → 井 K2-MODEL = well-1
  paleo.query_project {"topic":"well_details","well_id":"well-1"} → 唯一 well_log 关联 ast-1 / ver-1
  paleo.open_curve_view {"asset_id":"ast-1","version_id":"ver-1","well_id":"well-1"}
    ⇒ ok status=ready view_ref=wv-3420… generation=1 page_open=true page_focused=true
      source_kind=model_raw
  paleo.well_view_get {"view_ref":"wv-3420…"}
    ⇒ state=ready tracks=4 depth.data=[1000,1199.5] visible=[1000,1090.62]
      tk-bf2d… w=150 curves=[GR cv-99e7… 50–59]  tk-7fd3… [RHOB 52–61]  tk-24c9… [NPHI 54–63]
      overrides={"count":0,"depth_view":false}

用户：narrow the GR track, set its scale to 10-150 and show 1050-1150 m
  paleo.well_view_set_tracks   {"tracks":[{"track_ref":"tk-bf2d…","width":222}], …token}
    ⇒ status=applied changed=["tk-bf2d….width"]
  paleo.well_view_set_curve_display {"track_ref":"tk-bf2d…","curve_ref":"cv-99e7…",
                                     "scale_min":10,"scale_max":150, …token}
    ⇒ status=applied changed=["scale_min","scale_max"]
  paleo.well_view_set_depth_view {"mode":"window","top":1050,"bottom":1150, …token}
    ⇒ clamped=false
  paleo.well_view_get  ⇒ visible=[1050,1150] GR w=222 10–150
                          overrides={"count":4,"depth_view":true}（width/scale_min/scale_max/depth）

用户：the user resized a track; clear your display overrides      （测试侧把 GR 道改成 250）
  paleo.well_view_get             ⇒ GR w=250 agent_fields=[] overrides.count=3
  paleo.well_view_clear_overrides ⇒ status=cleared taken_over=1
  paleo.well_view_get             ⇒ GR w=250（用户值）50–59（用户量程）visible=[1000,1090.62]
                                    overrides={"count":0,"depth_view":false}

用户：read that view again                        （测试侧关闭目标页）
  paleo.well_view_get {"view_ref":"wv-3420…"} ⇒ ok=false code=stale_view_ref
  paleo.well_view_list {}                      ⇒ views=0（list 不重开）
```

截图：`01-opened-native-curve-view.png`（打开）、`02-after-set-tracks-curve-depth.png`
（GR 道 222 px、量程 `10.0-150`、视窗 `[1050.0–1150.0m]`）、`03-after-user-resize-and-clear.png`
（GR 道 250 px、量程 `50.0-59.0`、视窗回全井）、`04-after-user-closed-view.png`。

原生 getter 回读（测试断言）：轮 2 后道宽 222 / 视窗顶 1050 / 量程上限 150；轮 3 后道宽 250、
量程上限与视窗顶回到轮 1 记录的原生状态；会话道配置里 GR 道宽 250（助手值未入持久配置）。
线上口径：每个模型请求里七工具各恰一次；请求体不含 `host_tool_bindings` / `host_turn_id` /
`data.sqlite`。
