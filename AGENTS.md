# paleo_workstation

## Design System
Always read DESIGN.md before making any visual or UI decisions.
All font choices, colors, spacing, and aesthetic direction are defined there.
Do not deviate without explicit user approval.
In QA mode, flag any code that doesn't match DESIGN.md.

## Architecture
The authoritative architecture plan is `docs/PALEO_QGIS_PLAN.md`
(vendored QGIS C++ embed; QGIS owns GIS plumbing, Paleo owns geological semantics).
Deferred work lives in `TODOS.md`.

## Layer Contract (docs/UI_LAYER_PLAN.md, W6 机械执行)
视图只发信号不干活，功能只编排不画像素，数据只问答不管谁来问。

| 层 | 目录 | 禁令 |
|----|------|------|
| 数据 | `src/domain` `src/catalog` `src/io` `src/metadata` `src/services` `src/algorithms` | 无 QtWidgets；无 `ui/` include |
| 功能 | `src/workflow` `src/linkage` `src/ai` | 无 QtWidgets；无 `ui/` include；不建应用对话框/页 |
| QGIS 封装 | `src/qgis` | QtWidgets 豁免（QGIS 接口所需）；无 `ui/` include |
| 视图 | `src/ui/**` | `io/*` 白名单仅 `lasdoc.h`；`metadata/*` 白名单六头（layermanifest/paleoprojectstore/mapversionstore/releasestore/wellsectionstore/faultsetstore）；无 `algorithms/*` |
| 组装根 | `src/app` | 唯一允许 include `ui/` 的非视图目录（by design） |
| 测试壳 | `src/selfcheck` | 同 by design 豁免 |

每个 `src/` 文件头三行必须有 `// 层：<数据|功能|QGIS 封装|视图|组装根|测试壳>`。
检查器：`tools/check_layering.py`（ctest 项 `layering` + `layering_strict` +
`layering_selftest` + `layering_symbol_audit` + `layering_transitive` +
`layering_qgs_audit`）；词表外置在 `tools/layering_vocab.json`
（新顶层模块先用 `scripts/new_module.sh` 脚手架登记，否则全量判违规）。
残留清单 `tools/layering-baseline.txt` 已归零——`--strict` 闸门下非空即红
（防回升），可收缩条目同样红；非严格模式维持提示语义。

### 闸门基线纪律（#539 裁决，2026-10-18）

两类基线机制并存，语义不同，勿混用：

| 基线 | 机制 | 非空时判红？ | 收敛终点 |
|------|------|------------|---------|
| `tools/layering-baseline.txt`（层违规残留） | 归零纪律 | 红（`--strict` 非空即红） | 已归零，永不再涨 |
| `tools/qgs-audit-baseline.txt` / `tools/qgis-spread-baseline.txt`（Qgs 直连/散布，`--qgs-audit` / `check_qgis_spread.py`） | **初冻基线** | 否（现状冻结） | 按计划分批缩到零 |
| `tools/transitive-baseline.txt`（`--transitive` 四指标） | 初冻 + 计数口径 | 超基线才红 | 删 include 边后同步下调 |
| `tools/file-budget-baseline.txt`（规模闸；`ui-size-baseline.txt` 已退役） | 初冻 + 冻结值 | 超冻结值才红 | 拆分后删行/下调冻结值 |
| `tools/giant-lib-sources-baseline.json`（巨库源冻结，`check_giant_lib_sources.py`） | **初冻基线** | 新增源进裸 `paleo_ui`/`paleo_workflow`/`paleo_services` 即红 | 迁出后 `--write-baseline` 只缩不涨 |

裁决要点：

1. **qgs-audit / qgis-spread 采用初冻基线，与 layering-baseline 的归零纪律
   不同期**——两者按「文件」计数（不是按 include/符号增量），已册文件是
   现状冻结区而非永久豁免区：新增直连/散布文件即红，已册文件收敛后
   `--strict` 下「可收缩」即红（强制删行）。不改检查器计数语义：增量计数
   要把「已册文件内的新增 include/符号」也打红，等价于把初冻时 149+116
   （full-audit-20261021 E-2 扫描面扩到全部非视图模块后一度为 172+137；
   2026-12-20 清理后实测 `grep -vc '^#'`：qgs-audit 130、qgis-spread 166，
   见两基线头注）个存量文件全部判红，闸门失去可行动性（风险可控性
   优先）；已册文件内的增量靠
   review 纪律 + 本表的收敛计划兜底。
2. **收敛计划（按目录分批缩到零）**，每批在 PR 描述里点名删行数：
   - 批 1（已落地，#523 收口）：导出链 4 个文件（geologicalexport.{cpp,h} /
     geologicalexportdialog.{cpp,h}）收进 src/qgis 封装后删行，qgis-spread
     153→149；
   - 批 2（下一步，优先 workflow/）：`src/workflow` 现存 49 个散布文件中
     与导出/版本登记同族的（mapexport / mapbookqueue / horizonbatchexport /
     layouttemplatelibrary）随批量版面 API 下沉 src/qgis；
   - 批 3（ui/ 侧 QGIS 原生控件族）：datapreview / layout / edittools 按
     「控件即视图」口径评估，确属视图原生的经 `qgs_audit_whitelist`
     **显式裁决**（带理由）而非静默留在基线；
   - 每批结束在 `docs/progress/` 记删行数与剩余条目数，剩余数只减不增。
3. **任何基线都只缩不涨**：判红后补登基线转绿（而非收敛代码）视为违约，
   除「上游演进导致的结构性增长」且必须在基线头注写明归因与批次
   （如 #516 的 +2、#474 接闸前 heavy_tus 83→87）——即便如此也优先修代码。
4. `--transitive` 的 func/ui 两指标需 QGIS 头目录；本地全量源码门禁必须显式
   给 `QGIS_PREFIX` 执行此项。普通 ctest 项 `layering_transitive` 不注入该
   前缀，不能代替全量检查。命令见 CMakeLists.txt 该测试上方注释。

已知边界：各层编进 `paleo_<模块>` 分层静态库（`paleo_core` 是 INTERFACE
兼容伞，不再编代码），护栏只挡 include 层——
「不带 include 直接 new」挡不住，靠 review 纪律（见 TODOS.md 递延项）。

## 统一构建入口
构建树一律固定在源码树内的 `.build/<preset>/`，由根目录 `CMakePresets.json`
（version 6）统一定义；`base` 只管生成器、构建目录与 compile_commands 导出。
ccache/sccache 不写在预设里，由 CMakeLists.txt 在 `project()` 之前探测
（`cmake/paleo-compiler-launcher.cmake`：PATH 上有即挂为编译器 launcher，没装则
静默回退）。细节见 BUILDING.md「统一构建预设」。

1. **严禁在仓库内新建 `build`、`build-*` 或 `cmake-build-*` 目录**；所有构建与
   测试必须通过统一预设完成：
   - Linux：`cmake --preset linux-dev && cmake --build --preset linux-dev && ctest --preset linux-dev`
   - Windows：`pwsh -File scripts/build.ps1 -Test`（脚本负责导入 MSVC 环境、接线
     依赖前缀的运行时环境，再依次跑 `cmake --preset` / `cmake --build --preset` /
     `ctest --preset`；`-Clean` 清空 `.build/<preset>`）。
   - 本机私有覆盖（绝对路径、额外缓存变量）写进已 gitignore 的
     `CMakeUserPresets.json`，不要改 `CMakePresets.json`。
   - `paleo-dev` / `paleo-dev.ps1` 保留给依赖引导（`bootstrap fetch-only`）、
     `selfcheck`、`checkenv` 与 CI；本地日常不要再用它们的 `build`/`test` 动词
     另起 `build/`。
2. **多分支并行开发必须使用 `git worktree`，建在父目录下**，严禁重复 `git clone`
   整个仓库。
3. **安全红线**：严禁在 worktree 内创建 Windows 目录联接（Junction），严禁自动
   执行 `git worktree remove --force` 或跨目录删除操作。
   - worktree 共享主仓已校验的依赖前缀时用显式路径指路：Windows 传
     `scripts/build.ps1 -QgisPrefix <主仓>\vendor\osgeo4w`（即 `-DQGIS_PREFIX`），
     Linux 沿用 symlink，见 BUILDING.md「独立 worktree 开发」。
   - 唯一例外是 configure 期由 `cmake/extra-install.cmake` 建在
     `.build/<preset>/office-editor` 的联接，目标必须是**本工作树内**的
     `vendor/ranuts-document`；worktree 里不要把 `PALEO_OFFICE_EDITOR` 指到
     工作树之外。
   - 清理构建树用 `scripts/build.ps1 -Clean`（先拆联接再删，不穿透到目标）。
4. 新增第三方依赖必须使用项目既定的包管理清单（本仓为 `vendor/manifest.json`
   与各 `*.lock`，见 BUILDING.md「依赖来源策略」；若引入 vcpkg 则以 `vcpkg.json`
   为准），禁止随意使用 `FetchContent` 在构建目录内拉取编译大型外部库。

## 构建与测试布线
**以本地验证为准。永远不要等 CI。** 开 PR 或按要求合并前，在对应提交和
依赖配置上完成本地编译、受影响的测试和源码门禁；纯文档等无编译影响的
改动运行相应本地检查。记录实际运行的命令、范围、结果和未覆盖项。本地
失败或缺少必须验证的结果，先修复或补齐。**永远不要等待、查询、轮询或
重跑托管 CI**：它的结果、状态和排队进度不作为任何验收依据，不因它通过
或失败改变本地判定，不为它阻塞开 PR、合并或继续下一步工作——本地验证
绿了就走，CI 爱红不红。

测试统一走 `add_paleo_test(name [LIBS ...])`（CMakeLists.txt）：单参 = 伞式
旧式契约（cmake/extra-*.cmake 并行方向零改动可用）；`LIBS` 给最小链接集
（瘦 relink 面，口径见 docs/progress/devex.md）。每测试自动获得独立
XDG_CONFIG_HOME/XDG_DATA_HOME 沙箱（QSettings 并行竞态根治；Windows
NativeFormat 走注册表不受 env 控制，Windows 侧保持串行）。
构建加速与实验档（ccache launcher / PALEO_ENABLE_ASAN / PALEO_ENABLE_UBSAN /
PALEO_UNITY_BUILD）见 BUILDING.md。
源码闸门（Python 检查器）统一注册为无标签 ctest 项，随 `ctest -LE 'core|perf'`
在 linux/windows 车道跑：layering 族（含 `layering_qgs_audit`）、
qgis_spread 族、ui_invariants / **file_budget**（#538 文件+函数体规模闸，替代已退役 `ui_size`）、
i18n、ui_tokens、qgis_versions、docs_drift、ci_known_reds 等；另有 C++ 主线
边界闸 `cpp_mainline`/`cpp_mainline_selftest`（`cmake/verify-cpp-mainline.cmake`，
cmake -P 零 Python 依赖；口径见 docs/CPP_PRIMARY_BOUNDARY.md）。
本地可按 `.github/workflows/ci.yml` 的 Source gates 步逐条运行同一批脚本；
`--transitive` 须按上面的 QGIS 头路径要求执行。
**合入前流程（#863）**：开 PR / 请求合入前先 `git fetch && git rebase origin/master`，
rebase 后**重跑 Source gates**（至少 `tools/check_file_budget.py --strict` 等上列脚本，
或 `ctest -LE 'core|perf'` 的无标签闸门项）——基线类闸门（file_budget/layering
等）在并行 PR 间会互相顶掉余量，旧基底上的绿不代表合入后的绿。PR 模板见
`.github/pull_request_template.md`（含 Gate「构建组件归属」清单：新 ui 源进哪个
`paleo_*`、新测试为何链 `paleo_ui`/`paleo_core`；规则见 `docs/build-gate.md`），
此条与模板共同构成 checklist。
并行度上限：构建/测试一律 `-j8` 以内（`cmake --build -j8`、`ctest -j8`）——
用户要求限制编译资源占用，不要用 `$(nproc)`。统一预设已把并行度钉为 8。
**依赖来源：项目使用的第三方库必须由仓库管理，包括 QGIS、Qt、GDAL、PROJ、
GEOS、ONNX Runtime 和传递依赖。** 首选钉版本与哈希的源码自编译（superbuild）；
无法合理自编译时，使用钉版本并校验完整性的二进制闭包，解包到项目控制的前缀。
配置、链接、测试及发布运行使用同一套兼容依赖；缺库时报出前缀和补齐方法，
不回退系统包、不混用系统库。宿主只提供操作系统基础 ABI 及构建工具，
不能借工具链引入应用库。现有系统库路径是待迁移项，不得新增或扩大。
依赖选择、迁移与验收见 [BUILDING.md「依赖来源策略」](BUILDING.md#依赖来源策略)。
Office 编辑组件（gitignored vendored，`vendor/ranuts-document`，ranuts/document
v0.0.6 / OnlyOffice WASM / AGPL-3.0，`vendor/fetch-ranuts-document.sh` 钉版构建）
是**构建产物的一部分**：configure 期自动接入 `<build>/office-editor`
（`cmake/extra-install.cmake`；Unix 符号链接，Windows 目录 junction——
不做整树复制），安装树走 `libexec/office-editor`。任何构建结果都须让应用内
Office 预览可用——
configure 出 `office-editor` 警告即是本件缺失（抓取或 `PALEO_OFFICE_EDITOR`
指路），不要带着警告发版；worktree 须 symlink 主仓该目录（清单在
BUILDING.md「独立 worktree 开发」；Windows worktree 不建 junction，见
「统一构建入口」安全红线）。运行时候选序与「未安装」判定见
`OfficePreviewSession::editorRoot()`。

## Worktree 开发
独立分支使用独立 worktree，worktree 建在父目录下，构建树即 worktree 内的
`.build/<preset>`（「统一构建入口」）；基线按任务明确指定的 master/origin/master
选择，保留主 checkout 的未提交改动。gitignored vendor 依赖不随 worktree
复制，共享依赖接线和显式 QGIS_PREFIX 命令见 BUILDING.md「独立 worktree 开发」
（**含 `vendor/ranuts-document`**——缺它则应用内 Office 预览报「组件未安装」，
configure 会警告提醒）。
默认分支前缀 codex/，任务指定名字优先；仅推工作分支、提 PR，不自行合并。

## PR 合并
用户要求合并 PR 时，按上面的本地验证结果执行。**不以托管 CI 结果为合并条件。**
required checks 挡路时的既定流程：
`DELETE branches/master/protection/required_status_checks`
→ `gh pr merge --squash --admin`
→ `PUT branches/master/protection` 原样恢复
（checks = lint/linux/windows，strict=true，enforce_admins=true）
→ `git fetch` + `git reset --hard origin/master` 本地跟上，
并清理已合并分支（本地+远程）。
