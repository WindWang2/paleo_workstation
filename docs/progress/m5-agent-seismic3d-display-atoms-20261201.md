# M5：已加载三维地震场景显示与缓存平面检查原子（实施记录）

分支 `codex/paleo-m5-agent-seismic3d-display-atoms-20261201`。开工刷新 `origin/master = 2bc76905c472965892be7741870698b238080107`，远端仅 `master`，开放 PR 为 0。独立 worktree 为 `../paleo-m5-agent-seismic3d-display-atoms`，独立构建目录为 `build/`。本文持续记录实际实现和验证；未执行项不写成通过。

## 起点与环境

- 已阅读 AGENTS、BUILDING、DESIGN、PALEO_QGIS_PLAN、UI_LAYER_PLAN、CPP_PRIMARY_BOUNDARY、ATOMIC_CAPABILITIES_AND_AGENT 及 L2 实施记录。
- 主 checkout 有既存未跟踪文件，未清理、未修改；另有多方向 worktree。本任务未复制兄弟分支实现。
- `vendor/Data_service` 按当前 gitlink 初始化为 `abbc489ef171d49f9a90c60cb0ce8b181c4eba85`。首次 worktree 相对本地子模块克隆被 Git 的 file 传输保护拒绝；仅对这条明确本地命令使用 `protocol.file.allow=always` 后按固定 gitlink 成功检出。
- 主仓 superbuild 前缀的基线锁收据与当前源码锁不匹配，不能用于本任务。改用本机已经按同一 `vendor/deb-closure.lock` 准备的受控前缀 `/home/kevin/projects/paleo-h6-agent-model-diagnostics/vendor/prefix/usr`，worktree 仅建立依赖 symlink；不改依赖锁、不共享可写 build。
- CMake 首次使用该前缀时宿主未自动给出 `CMAKE_LIBRARY_ARCHITECTURE`，显式设为 `x86_64-linux-gnu` 后 configure 成功；Office editor 已接入，`PALEO_TEST_PI_NATIVE=ON`。
- 首次直接 `cmake --build` 的 `rcc` 被宿主系统 Qt 运行库污染而失败（受控 rcc 加载 `/usr/lib/libQt6Core.so.6`）。改用 `paleo-dev` 的同源 `LD_LIBRARY_PATH`/插件环境，不放宽依赖政策。随后锁定 Pi 归档下载遇到 Python CA 验证失败；未关闭校验，显式 `SSL_CERT_FILE=/etc/ssl/certs/ca-certificates.crt` 后 Python 与 curl 对锁定 URL 的 TLS 探测成功，继续按源码锁构建 Pi generation。
- `glxinfo -B`：DISPLAY `:0`，NVIDIA GeForce RTX 3080 Laptop GPU，OpenGL core 4.6 / GLSL 4.60，direct rendering=yes。后续仍需以 Qt 实际创建 GL 3.3 context 和画帧回执为验收证据，不以该探测替代。
- 基线 `check_layering.py --strict` 通过；`check_file_budget.py --strict` 为 48 项 = baseline 48，新增 0；`git diff --check` 通过。

## 实现范围

- 合同 `paleo.seismic3d-display.v1` 与八个精确工具（`paleo.seismic3d_view_list/get/inspect/set_camera/set_render/set_transfer/set_overlays/clear_overrides`）只做 AiToolSpec-only 注册；无新 registry，名称分派按精确集合，不使用前缀。
- `services/agentseismic3ddisplay{contract,access}.*` 单源保存工具名、schema、严格嵌套校验、错误码、16/32/64 分页及点检查、4,194,304 缓存像元、128 MiB 工作集、64 层位/256 井、262,144 网格顶点/131,072 轨迹点、alpha 与 transfer/range 约束。未知键、bool-as-int、非有限数、重复 plane 项、乱序/缺端点 transfer、非严格递增控制点均拒绝。
- `workflow/agentseismic3ddisplay` 负责合同先行、provider/owner 活性、Read 直通、单在途异步修改、busy、有限截止、cancel/rebind/owner 销毁代次与恰一次回执；C++ Host 仍持有 Read/Presentation 效果门。`aichattoolrunner_seismic3ddisplay.cpp` 为精确八名分派；readiness 同源使用 provider 原因。
- 主三维适配链：`paleomainwindow_agent_seismic3ddisplay.cpp` 只登记 `m_seismic3dPanel`；`agentseismic3ddisplayadapter*` 签发随机 view/content/plane/row/state 引用并维护字段组基底；`seismic3dviewpanel_agent*`/`viewportwidget_agent*` 把来源、cache、requested/uploaded/paint-used/presented、相机精确恢复、上下文代次和 fallback CPU 画面接成 typed 接缝。
- 显示支持域：GL ready、来源关联可核对、三向缓存形状有效且无 stack/line/property/secondary/fault/复杂模式的普通场景，允许 camera/render/TF/已有 overlays/clear。GL 未 ready 只允许查询/有身份缓存检查；fallback 只允许已有 CPU cache 的 colormap/invert/range，拒绝 camera/TF/plane/frame/overlay/全局 alpha；属性槽保留旧 seismic cache 作为明确的 cached evidence，但修改给 unsupported；无内容 get 返回 empty 诊断，不造假 view。
- range-only 仅在 CPU color map 已激活时重着色；base/prebaked 需要同 patch 显式 preset，否则 `range_requires_explicit_colormap`；colormap/range 在 TF 开启或 fallback 遗留 TF 时拒绝。TF 复用现有 256×4 LUT/RG8/index 管线，预算按缓存像元/CPU 副本/上传成本前置准入，不把 LUT 大小冒充全部成本。
- 临时覆盖按 camera/color/alpha/transfer/plane/frame/逐 horizon/global/wells/labels 分组保存首次用户基底；用户原生动作删除对应 ownership；clear 只归还仍属助手字段，用户已接管值保留；promotion 在相机捕获前归还助手 camera，随后以原生精确状态恢复；内容替换先归还，fallback/复杂模式进入前撤去不支持组。
- 未新增体载入、切片提取/导航/LOD、stack/line/sweep、Catalog/QSettings 写入或截图导出。查询/inspect/clear 的测试任务计数不变。

## 本地验证

最终提交内容上的实际本地结果（均使用受控 deb/QGIS 前缀，未查询或等待托管 CI）：

| 项 | 命令/范围 | 结果 |
|---|---|---|
| 编译 | `paleo_ui`、`paleo_app` 与四个 M5 目标（`-j4`） | 通过 |
| 合同/编排 | `tst_m5_seismic3d_contract`（offscreen） | 7 passed, 0 failed；含 8 名称/schema、严格嵌套校验、busy/cancel/deadline/owner 生命周期 |
| 真实缓存/生命周期 | `tst_m5_seismic3d_native`（offscreen） | 7 passed, 0 failed；源体独立 oracle、零/峰/NaN、越界、64 点预算分页、旧 plane/content、无内容 get、重名层位重排、property payload、查询零新增任务 |
| 真实窗口 GL/fallback | `tst_m5_seismic3d_render`（DISPLAY=:0，`QT_QPA_PLATFORM=xcb`） | 3 passed, 0 failed；真实 Qt 可见 GL frameSwap、Top 89.9/用户接管/clear、plane 显隐、range/colormap、重名 row_ref、fallback 实际 CPU 呈现与拒绝 camera；截图 `docs/evidence/m5-seismic3d-display-atoms-20261201/m5-fallback.png` |
| 真实 Pi | `tst_m5_seismic3d_pi`（真实锁定 Pi generation `ce74ce4f…` + 回环模型 + xcb） | 3 passed, 0 failed；三轮 11 次工具请求覆盖 8 工具；用户接管 camera/color 后 clear 保留用户值、归还 TF/horizon；截图 `m5-pi-final.png` |
| 注册/路由回归 | `tst_aichat`、`tst_aichatprojectquery` | 19 passed / 16 passed；内建工具表 67→75 与精确八名一致 |
| 已知基线红 | `tst_h1_contextprojection` | `toolDeclarationByteGuard` 失败：全工具声明 160092 B > 默认 128 KiB；任务书已说明的 M3 结构缺口，未抬高限额或改断言 |
| 已知基线红 | `tst_aitoolresultview` | `dockIntegrationAttachesStructuredView` 既有失败，任务书已说明；未删测试、未扩散重构 |
| Source gates | layering strict、file budget strict、ui size/invariants/tokens、qgis spread、QGIS versions、i18n、ts stale、en skeleton check、docs drift、cpp mainline、pi_agent、test manifest、`git diff --check` | 全部通过；file budget 48=baseline 48，新增 0；测试注册 731；QGIS 4.2.3 |
| 翻译 | 最小增量合并 45 个 M5 QObject 源串到 zh_CN/en | ts stale 0，zh/en 条目集一致；未采用整文件重排 |

`check_pi_agent.py` 的首次 `-I` 调用因 Python 隔离模式不把脚本目录放入 `sys.path` 而报模块缺失；按仓库正常调用方式重跑通过，非代码失败。托管 CI 未查询、未等待、未重跑。

## 独立审查与修复

由未参与实现的独立只读 Agent 审查实际工作树（当时尚无提交；审查后已提交），结论为 1 Blocker、6 Major、4 Minor，均逐条核对属实并修复：

| 级别 | 发现 | 修复 | 复验 |
|---|---|---|---|
| Blocker | `value_range` 合同允许 ±1e12 振幅，而 native 字段是 0–1 归一化分数，普通 ±5000 被拒、0.1/0.9 被误读 | 合同/schema/description 全部统一为 0–1 归一化；越界拒绝 | contract 7 passed；render range patch 通过 |
| Major | fallback 的 range-only patch 可能在未激活 colormap 时假成功 | 移除 fallback 豁免：range-only 必须有已激活 custom cmap 或同 patch 显式 preset | contract/native/GL 回归 |
| Major | stale/upload-failed 回执仍 `ok=true applied=true` | stale 回 `ok=false applied=false code=content_changed`；GPU 上传失败 `ok=false applied=true code=gpu_upload_failed`；hidden/applied 保持 `ok=true presented=false` | 编译、回归；审读回执逻辑 |
| Major | 用户接管可借用无关/后续画帧把在途修改报成 presented | 检测到相关用户字段接管时标记 `userTookOver`，下一轮以 `reason=user_takeover, presented=false` 收束 | GL 用户接管/clear；Pi 用户接管轮 |
| Major | fallback 平面 facts 仍读 GL receipt，和 fallback 呈现不一致 | fallback 分支改读 fallback slice receipt 的 image/content/cache/paint/presented；capabilities 增加 supported_mutations | render fallback plane facts + QTRY presented |
| Major | inspect 将 64 位安全整数收窄到 int 可能别名到 (0,0) | 在收窄前检查 finite/整数/INT_MAX 与非负范围，越界立即 `point_out_of_bounds` | native 9007199254740991 点拒绝 |
| Major | busy oracle 是常量自证，名称测试未精确集合比较 | FakeAccess 记录 camera 调用数；断言 busy code=`busy`、未二次调用；排序比较精确八名并检查唯一性 | contract 7 passed |
| Minor | schema 无法表达重复 slot/停止点顺序等跨项关系，运行时更严格 | 保持 runtime 严格并在工具 description 明示；未放宽 runtime 适配 schema | contract 严格校验覆盖 |
| Minor | 英文 M5 条目 unfinished | 为 48 个 M5 源串补齐英文译文；保留既有 L2 条目 | en/zh=12527，stale 0 |
| Minor | result JSON 预算只在 inspect 执行，`kMaxResultSchemaBytes` 未用 | get 增加 8 KiB 序列化预算闸（超限明确拒绝）；删除未用常量；inspect 已有实际分页 | source gates/编译 |
| Minor | 审查时尚无 commit/PR | 修复完成后按任务流程提交、rebase、复验并创建 PR | 见最终交付 |

修复后再次执行：contract 7/7、native 7/7、render 3/3（真实 xcb/GL+fallback）、Pi 3/3；Source gates 全绿；H1 全工具表 160092 B 仍为任务书声明的既有结构缺口。未使用抬限额、删断言、QSKIP 冒充或修改其他方向。

独立 Agent 复审又发现 alpha 组接管映射遗漏及两处 Minor 残留，已补 `alpha↔slice_alpha` 映射、native alpha render revision、inspect 合同与 adapter 同为 32 位索引、英文 dispatch/points 译文。最终复审结论为 **no Blocker or Major remains**。

## 交付

- PR：[WindWang2/paleo_workstation#1153](https://github.com/WindWang2/paleo_workstation/pull/1153)，base `master`，head `codex/paleo-m5-agent-seismic3d-display-atoms-20261201`。
- 生产实现与初始审查修复提交：`3e584079`（feat）与 `6b8ee2e7`（alpha/evidence bounds follow-up）。
- 已执行 `git fetch origin && git rebase origin/master`，rebase 后 Source gates 与四类 M5 验收再次通过；远端分支已推送，未推 master、未自行合并。
