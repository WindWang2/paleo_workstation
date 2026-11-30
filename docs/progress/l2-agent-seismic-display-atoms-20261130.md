# L2：原生地震剖面导航与显示原子（实施记录）

分支 `codex/paleo-l2-agent-seismic-display-atoms-20261130`（基线 `origin/master = c932d3c5`）。合同
`paleo.seismic-display.v1`。全部验证为本地验证：未查询、未等待、未重跑托管 CI。

## 1. 交付范围

七个精确名工具，作用于用户已打开的原生主剖面（`SeismicSectionDockWidget` / `SeismicSectionCanvas`）：

| 工具 | 效果 | 要点 |
|---|---|---|
| `paleo.seismic_view_list` | Read | 列举主剖面实例（分页，每页 ≤ 32）；不打开、不重建视图 |
| `paleo.seismic_view_get` | Read | 回读真实显示：displayed buffer、来源可信度、pending、渲染/增益/视窗现值、可执行项与阻塞原因、仍归助手的覆盖、`state_token`；可选按页返回真实线号候选（每页 ≤ 64）；不返回振幅数组 |
| `paleo.seismic_view_select_slice` | Read\|Presentation | 沿原生取片通道导航（inline/crossline/任意线），单在途、可取消、顶替恰一终态 |
| `paleo.seismic_view_set_render` | Read\|Presentation | 色标/反转/显示模式/对比度/阈值，原样应用并读回真实 getter |
| `paleo.seismic_view_set_gain` | Read\|Presentation | 增益/极性/AGC/增益曲线（节点 ≤ 32） |
| `paleo.seismic_view_set_viewport` | Read\|Presentation | `fit`（与原生 fitToWindow 同口径）或 `window`（道区间 × TWT 区间，钳制如实报告） |
| `paleo.seismic_view_clear_overrides` | Read\|Presentation | 只归还仍归助手的字段到用户基底；被用户接管的字段不归还 |

### 临时与持久的边界

- **句柄是进程内的临时值**：`view_ref`（`sv-`）、`content_ref`（`sc-`）、`state_token` 都是每次签发的
  随机值；视图关闭重开、换内容、任何显示变化后旧句柄失效（`invalid_view_ref` /
  `invalid_content_ref` / `state_stale`，零变更）。
- **字段归属**：11 个显示字段按位记账。助手改过的字段归助手；用户经原生控件改动的字段移交用户
  （含没有原生信号的增益曲线对话框）；清除只归还仍归助手的字段。
- **不持久化**：助手的临时显示不进书签、不进会话落盘；用户基底的持久化路径不变。
- **预算**（与任务书一致，`budgetConstantsMatchTaskBook` 钉住）：取片格点 ≤ 4,194,304、单次取片
  新增工作集 ≤ 128 MiB、增益曲线节点 ≤ 32、轴候选页 ≤ 64。预算在发起点片请求前预检，拒绝为零副作用。
- `startDataPlane` 只加 per-request 限额参数（缺省行为不变）。

### 对原生代码的触及面

`SeismicSectionDockWidget` 侧共八个一行钩子（体装载 1 + 生命周期 6 + 书签 1），均在既有调用点
原位触发；画布侧新增三个批量提交入口（render / gain / viewport，各一次 `touchDisplay`）。未改
L1 / K2 / I4 的任何行为代码。复用 K2 的 Host 门范式（`CapabilityHost` + `AiToolSpec` 精确名分派 +
只读工程下 Presentation 门）。

## 2. 文件对应

### 新增实现

| 文件 | 行 | 职责 |
|---|---|---|
| `src/ai/chat/seismicdisplaytools.{h,cpp}` | 721 | 七工具的 `AiToolSpec` 表、schema 与严格校验（机器码 + field） |
| `src/services/agentseismicdisplayaccess.h` | 111 | Access 接口、字段位、限额常量（纯头文件，workflow 与 ui 之间的唯一接缝） |
| `src/workflow/agentseismicdisplay.{h,cpp}` | 224 | 编排层：代次、在途回执恰一终态、取消/顶替、owner 寿命守卫、截止 |
| `src/workflow/aichattoolrunner_seismicdisplay.cpp` | 83 | runner 精确名分派 + 回执封包 |
| `src/ui/agentseismicdisplayadapter.{h,cpp}` | 913 | 适配器：句柄签发与复核、归属/接管、typed 应用、回执文本净化（折叠盘符/UNC 路径） |
| `src/app/agentseismicdisplaywiring.{h,cpp}` | 61 | 装配函数（`main.cpp` 与测试共用同一函数） |
| `src/ui/paleomainwindow_agent_seismicdisplay.cpp` | 22 | 主窗登记主剖面实例 |
| `src/ui/seismicsection/seismicsection_agentdisplay.h` | 183 | dock 侧归属记账的类型面 |
| `src/ui/seismicsection/seismicsectiondock_agentdisplay.cpp` | 795 | 归属记账、typed 应用、pending 取片结案、原生钩子实现 |
| `src/ui/seismicsection/seismicsectioncanvas_agent.cpp` | 148 | 画布三个批量提交入口 |
| `cmake/extra-l2-agent-seismic-display-atoms.cmake` | — | 挂点（含 moc 头登记） |

### 测试

`tests/l2_seismic_display_fixture.h`（共享夹具：真实 SEG-Y 小体、真实 `SeismicTaskService`、
`CapabilityHost` + 生产 runner）与四个测试目标，见 §3。

### 共享文件增量（均为窄改写）

| 文件 | 增量 |
|---|---|
| `src/ai/chat/domaintools.{h,cpp}` | 七工具并入内建工具表（+29 行）；`AiToolParamSpec::enumValues` 加显式空初始化器（位置式聚合初始化不再触发 `missing-field-initializers`，行为不变） |
| `src/workflow/aichattoolrunner{,_readiness}.{h,cpp}` | 七工具的就绪判定与分派接线 |
| `src/services/seismictaskservice{_data}.{h,cpp}` | `startDataPlane` 增 per-request 格点限额（缺省 −1 = 不限） |
| `src/ui/seismicsection/seismicsectioncanvas*.{h,cpp}` | 批量入口声明、`userViewportTouched` 信号、导航处一行标记 |
| `src/ui/seismicsection/seismicsectiondockwidget.{h,cpp}`、`seismicsectiondock_bookmark.cpp` | 八个一行钩子 + `extractSliceAsync` 入口消费限额 |
| `src/ui/paleomainwindow.h`、`paleomainwindow_seismic.cpp`、`src/app/main.cpp` | 装配与登记 |
| `translations/paleo_{zh_CN,en}.ts` | +172 / +172：工具描述（`QObject` 上下文）与预算拒绝消息 |
| `docs/UI_LAYER_PLAN.md` | 视图侧文件登记 |
| `tests/tst_aichat.cpp`、`tests/tst_aichatprojectquery.cpp` | 内建工具表 57 → 64 的清单增项（总数、精确名、`seismic_view_list` 无必填参数白名单） |

## 3. 本地验证

构建经本 worktree 本地驱动：MSVC 14.38 环境 + 仓库管理的 `vendor/osgeo4w` 前缀，
`cmake --build build -j4`，`ctest -j1`（offscreen）。未升级任何依赖锁。

### 编译

`paleo` 与 56 个测试目标（L2 四测 + 相关回归集）：零错误。

### L2 四测（`ctest -j1`，最终提交内容）

| 测试 | 结果 | 覆盖 |
|---|---|---|
| `tst_l2_seismic_display_contract` | 11 passed | 七工具精确名与 schema（失败字段声明、`additionalProperties:false`）、嵌套/关系严格校验与机器码、`twt_ms` 量程、精确名分派、provider 缺位、同步工具直通、select 单在途/取消/顶替恰一终态、同步判决即时、预算常量与任务书一致 |
| `tst_l2_seismic_display_native` | 15 passed | 真实 dock + canvas + 真实 SEG-Y：list/get 真实体事实、render/gain 应用与 getter 回读、重建恰一次与过期 token 零变更、控件量程钳制如实报告、按字段接管与清除只还_owned、增益曲线对话框=接管、视窗 fit（与原生 fit 同口径不钳）与 window（钳制/相交/不相交拒绝）、清除后视窗精确回到 fit 前基线、滚轮导航移交、取片真实线号、拾取模式/双刻度阻塞、换内容归还 render/gain、来源可信度与文件变更、取片预算与消息 |
| `tst_l2_seismic_display_lifecycle` | 9 passed | 关闭重开重签句柄、隐藏 dock 如实报告且不重开、换体作废句柄并归还、适配器销毁关闭在途回执无悬垂、编排器取消丢回执保留可见事实、时间切片模式阻塞导航与视窗、来源文件缺失如实失败且不泄漏路径 |
| `tst_l2_seismic_display_pi` | 3 passed | 随构建交付的锁定 Pi/Node 运行时（`b5f57e65…`）+ 回环受控模型端点 → 生产工具表/Controller/Runner/Host → 真实原生剖面；五个用户轮共 15 次工具调用；offscreen 与真实 windows 窗口两种模式均通过 |

### 相关回归（52 个 C++ 测试，`ctest -j1`，最终内容）

45 个干净通过（含首轮清单红、增项后的 `tst_aichat` 19 passed 与 `tst_aichatprojectquery` 16 passed）。
其余 7 个按原因分：

- **退出码被环境改写（断言全过）**：`tst_aichattoolloop` 15、`tst_sectionlifecycle` 14（1 skip）、
  `tst_k2_well_display_views` 13、`tst_tile_agent` 14、`tst_mockseismicunit` 9（1 skip）；L2 的
  `tst_l2_seismic_display_pi` 3 同类——六个进程都在打印 `********* Finished testing` 之后以
  `0xC0000409` 终止。本机会话由 WorkBuddy 沙箱注入 `tsbx.dll`，Windows 事件日志记录的故障模块即该
  DLL；A/B 对照非 L2 构建同样出现（K2 worktree 的 `tst_aichattoolloop`、`tst_k2_well_display_panel`、
  J1 worktree 的 `tst_tile_agent`）。`tst_wellfaciesagent` 19 passed + 1 failed 同属此类：其子进程
  预期 `exit(73)`，被改写成 `0xC0000409`。**需在普通终端复跑以取得干净退出码**；本记录不把
  这些项记作通过。
- **基线红（非本分支引入）**：`tst_aitoolresultview::dockIntegrationAttachesStructuredView`，K2
  worktree 的构建上逐字同样失败（13 passed / 1 failed / 1 skipped 两边一致）。
- **本分支引入、已修**：`tst_aichat`、`tst_aichatprojectquery` 的内建工具表清单（57 → 64）首轮红，
  增项后 19 / 16 passed。

### Source gates（与 `.github/workflows/ci.yml` Source gates 步同一批脚本）

最终内容上全部 exit 0：`layering --strict`（传递闭包变体同口径：功能层 QtWidgets 黄牌 0 /
视图层边记录 4 / 重头出闸 47）、`file_budget`（48 项 = 基线 48，新增 0）、`test_manifest --build
build`（registered 722）、`ts_stale`（0）、`ui_size`、`ui_invariants`、`ui_tokens`、`i18n`、`l10n`、
`role_tables`、`docs_drift`、`ci_scripts`、`qgis_versions`、`qgis_spread`、`pi_agent`；
`git diff --check` 干净。未改任何 `tools/*-baseline.txt`。

两项如实说明：

- `check_tidy.py --base origin/master`：本机只有 clang-tidy **16.0.5**（CI 钉 clang-tidy-20，本机没有）。
  改动 TU 20 个：18 个 OK；2 个 FAIL 的告警行全部先于本分支存在（`seismictaskservice_data.cpp`
  82/171/186/201 行、`seismicsectiondockwidget.cpp` 167 行，blame 为 10-30 / 11-04 / 09-27 的提交，
  均不在本分支 hunk 内）。本分支新增/改写行 0 告警。权威结果以 CI 的 20 版为准。
- `check_env_redset.py --build build`：读的是构建目录里 ctest 的最近失败清单，本地即上述退出码被
  改写的 6 项 + 基线红 1 + `tst_wellfaciesagent` 1（清单增项前的 `tst_aichat` 两项在复跑后已移出）；
  CI 从干净构建起步，不携带这份清单。

### 真实窗口证据

`PALEO_L2_GUI_EVIDENCE_DIR` + `QT_QPA_PLATFORM=windows`：真实 Pi 进程跑完五轮，3 passed。截图 5 张
+ 模型请求转写在 `docs/evidence/l2-seismic-display-atoms-20261201/`（原始请求转储不入库）。

### 未覆盖

- 未跑全量 722 项测试，只跑了 L2 四测 + 52 个点名相关回归 + Source gates；未跑 Linux 车道、
  San/UBSan、性能档。
- Pi 测试用回环脚本模型（非真实 LLM）。
- 没有基于像素的断言；截图是人工可读证据。
- 预算拒绝的端到端路径只在 native 层以缩小限额钉住（`agentSelectHonorsSliceBudget`）；真实体上
  触发 4,194,304 格点上限需要 > 65,536 道 × 64 样点的体。

## 4. 验证中查实的事实与修正

| # | 现象 | 根因 | 修复 | 钉住 |
|---|---|---|---|---|
| D1 | 适配器的 fit 与用户按原生「适应窗口」结果不同；清除后用户视窗回不到原值（191 → 64） | 原生 `fitToWindow()` 对 zoom **不钳制**，代理路径 `applyViewportBatch` 一律钳到用户缩放上限 [0.12, 64] | `applyViewportBatch(nativeRange)`：`window` 模式与用户缩放同口径（钳）；`fit` 与归还原值走原生 fit 口径（不钳，基线本就是画布上真实存在过的值） | native `viewportWindowFitClampAndReject`（fit `clamped=false`、清除后 zoom/vExag 精确等于 fit 前基线）；真实窗口转写第 3/4 轮 |
| D2 | 修改类工具带空 `state_token` 可绕过适配器第二道防线 | token 比较因空串短路 | 修改/导航工具严格比较；`seismic_view_get` 合同不接受 token，显式豁免（首轮一刀切误伤了只读 get，四测即红后改正） | native / lifecycle / pi 全量 |
| D3 | 同线去抖早退时，预检写入的限额泄漏到下一次原生取片 | 限额在去抖判定前写入 | 移到 `extractSliceAsync` 入口一次性消费；换模式前先写限额 | native `selectSlice…`、`contentReplace…` |
| D4 | 换体后句柄代次从 2 起 | `m_volumeSerial` 初值 1 | 首个装载的体即第 1 代 | native `listAndGet…`（generation=1） |
| D5 | 关闭重开后 get 未重签 | `isVisible()` 在关闭后仍可能为真 | 适配器对 dock 装 `eventFilter`：Show 即重签、Hide 记 `lastVisible=false` | lifecycle `closeReopenResignsHandles`、pi 轮 5 |
| D6 | 无内容时 clear 被 `no_content` 一刀挡住 | 阻塞门未按字段组区分 | 按拥有的字段组复核（显示组剔除 `no_content`；视窗组走 `viewportBlockers`） | native、pi 轮 4 |
| D7 | 工具描述的 `QObject::tr` 落在错误的 `.ts` 上下文，`check_ts_stale` 只看 source 不看 context | 翻译文件搬错上下文 | 39 条搬到 `QObject` 上下文，补 4 条缺失 | `check_ts_stale` 0 |
| D8 | 补丁脚本改 `sanitizText` 后 `file_budget` 把 raw string 内的引号当成配对，报 519 行 | 源码闸不识别 raw string | 正则用 `\x22` 表示双引号 | `check_file_budget` 48 = 基线 |

测试侧按实测改正的期望：原生默认对比度 1.45（断言用 near）；画布 zoom 钳制范围 [0.12, 64] 与
纵向拉伸 [0.1, 20]；`SampleMax()` 是最大样点下标（格点数用 `SampleCount()`）；`DataPlaneReadLimit`
在 `seismic` 命名空间级；取片取消不取消 dock 任务（第二次取片是 `blocked/task_busy`）；
Pi 轮 5 的预期失败不算 problem。

## 5. 独立审查记录

由未参与实现的 Agent 只读审查完整 diff（`l2-reviewer-3`；前两次审查进程未返回报告，未采信）。
结论：无 Blocker；1 个 Major、9 个 Minor、5 个 Question。逐条核对代码后均属实，处置如下。

| 级别 | 发现 | 处置 | 验证 |
|---|---|---|---|
| M1 | `set_viewport fit` 被 zoom 上限静默钳制 | 先改为如实报告 `clamped`/`clamp_reason`；重采证据时进一步查出 D1，改为与原生 fit 同口径不钳（报告逻辑保留为兜底） | native `viewportWindowFitClampAndReject` |
| m1 | 预算限额在模式切换后泄漏到下一次原生请求 | 入口一次性消费；换模式前先写 | native `selectSlice…` |
| m2 | owner 销毁时在途回执无终态 | `ownerGone`：递增代次、清在途，**不回调**（owner destroyed 时其派生类成员已析构）；agent display 析构对未结案 pending 投递 `cancelled` | lifecycle `adapterDestroyClosesInFlightSelectWithoutDangling` |
| m3 | clear 的阻塞门一刀切 | 见 D6 | native、pi 轮 4 |
| m4 | `gain_curve.twt_ms` 无量程 | `kMaxCurveTwtMs = 100000`：schema + 校验 | contract `strictValidation…`（越界用例） |
| m5 | 含空格目录的盘符/UNC 路径未被折叠 | 正则改为先折叠路径再交给 I4 净化 | native 三类路径断言 |
| m6 | 空 token 短路 | 见 D2 | 四测 |
| m7 | `paintRevision` 注释过期 | 标注「仅供测试/取证观测」 | — |
| m8 | `unchanged` 判定先于 pending 回放标志复位 | 调整顺序 | native |
| m9 | 翻译改动未提交 | 已提交（并见 D7） | `check_ts_stale` 0 |

Question 的答复：

- **Q1** Pi 运行时缺失时 `QFAIL` 而非 `QSKIP`：与 K2 约定一致（必需环境缺失是阻塞，不是通过）。
- **Q2** Agent 取片失败走原生失败路径清画面：原生等价；预算拒绝已前置为零副作用，不走该路径。不改。
- **Q3** `unsaved_interpretation` 阻塞导航：尚无产品确认。按保守口径保留（不在用户有未保存解释时
  替换剖面），回执的 `blockers` 对模型可见。**待产品确认**。
- **Q4** 预算按唯一线号数 × 样点数：已核实 Data_service 的 `crosslineCount` 即「N 条」计数，口径一致。
- **Q5** `gainCurveDialogEditIsUserTakeover` 未覆盖按钮钩子的 `singleShot` 时序：适配器在每个工具
  入口都会调 `syncUserDrift()`，钩子对正确性冗余，不补用例。

## 6. 已知限制

- **句柄是进程内的**：跨进程无意义；关闭重开、换体、换内容后旧句柄失效。
- **临时覆盖不跨会话**：重开后助手的临时显示不复活。
- **fit 取当前纵向拉伸时等于现状**：按设计不构成覆盖（`agent_overrides` 不虚增）。
- **window 模式钳到用户缩放上限**：与用户滚轮/捏合同口径；小道数剖面的 `window` 请求可能被钳并
  如实报告 `zoom_limit`，`fit` 不受此限。
- **主剖面实例上限 16**：超出不登记。
- **取片不跨体**：`select_slice` 只在当前已加载体的真实线号里导航。
- **单宿主、单在途**：同时只处理一个 `select_slice`，后续取片 `blocked/task_busy`。

## 7. 可重放样例（真实 Pi 进程 + 真实 windows 窗口运行捕获）

完整转写：`docs/evidence/l2-seismic-display-atoms-20261201/transcript.md`。要点：

```text
用户：find my seismic section view and describe what it shows
  paleo.seismic_view_list {}        ⇒ view_ref=sv-6703… state=ready generation=1 agent_overrides=0
  paleo.seismic_view_get            ⇒ displayed=inline/1007 traces=4 samples=64 twt=[100,226]
                                       red_white_blue contrast=1.45 gain=1 (zoom_x 191, zoom_y 7.36, 1x)

用户：show inline 1012 from the candidate list
  paleo.seismic_view_get {"axis":"inline"}  ⇒ values=[1000,1003,1007,1012,1018] total=5
  paleo.seismic_view_select_slice {"axis":"inline","line_number":1012, …token} ⇒ status=ready
  paleo.seismic_view_get            ⇒ displayed=inline/1012  overrides.count=0

用户：grayscale at contrast 1.5, gain 2 with reversed polarity, fit at 2x vertical
  paleo.seismic_view_set_render     ⇒ applied changed=["color_map","contrast"]
  paleo.seismic_view_set_gain       ⇒ applied changed=["gain","polarity"]
  paleo.seismic_view_set_viewport {"mode":"fit","vertical_exaggeration":2}
                                    ⇒ applied clamped=false
                                      actual=(trace [0,4] twt [100,164] zoom_x 214 zoom_y 17.19 vExag 2)
  paleo.seismic_view_get            ⇒ overrides.count=5（color_map/contrast/gain/polarity/viewport）

用户：the user changed the gain; clear your display overrides      （测试侧把增益改成 2.5）
  paleo.seismic_view_get            ⇒ gain=2.5 overrides.count=4（gain 已移交用户）
  paleo.seismic_view_clear_overrides ⇒ status=cleared taken_over=["gain"]
                                      restored=["color_map","contrast","polarity","viewport"]
  paleo.seismic_view_get            ⇒ red_white_blue contrast=1.45 gain=2.5
                                      (zoom_x 214, zoom_y 8.59, 1x)  overrides.count=0

用户：read that view again                        （测试侧关闭并重开剖面）
  paleo.seismic_view_get {"view_ref":"sv-6703…"} ⇒ ok=false code=invalid_view_ref
  paleo.seismic_view_list {}        ⇒ view_ref=sv-669f…（新句柄）
```

截图：`01-opened-inline-1007-native-fit.png`（打开）、`02-after-select-inline-1012.png`、
`03-after-set-render-gain-fit-2x.png`（灰度、IL 1012、TWT 100–164：拉伸 2 倍后纵向只显示一半样点）、
`04-after-user-gain-and-clear.png`（红白蓝还原、TWT 回到 100–226）、`05-after-close-and-reopen.png`。

原生 getter 回读（测试断言）：轮 3 后 `zoom_x` 与原生 fit 一致（214）、`vExag` 2；轮 4 清除后视窗
精确等于轮 3 前记录的基线（214 / 8.59 / 1x）。
