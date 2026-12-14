# error-api-baseline 初冻闸（#982 第七批）

日期：2026-12-14。开工基线：master/origin-master `18282f69`；开 PR 前
`git fetch origin && git rebase origin/master` 到 `71f8197e`（#1264 已落）。
工作分支：`codex/issue-982-batch7`。上一批：批6
`docs/progress/error-policy-batch6-petrophysbatch-caller-result-20261214.md`
已把第一条真实 workflow caller 接到 petrophys 登记 Result 面，并把
「开 error-api-baseline 初冻闸」列为批7第一接续点。设计笔记先存于
`build/design-notes.md`，本 ledger 为最终裁定与验证记录。

本批交付：`tools/check_error_api.py` + `tools/error-api-baseline.txt` +
无标签 ctest 三件套（`error_api` / `error_api_strict` / `error_api_selftest`）。
**不改任何生产代码逻辑、不迁调用方、不删 legacy shim。**

## 1. 范围裁定与刻意不做

批1盘点已经给出事实：`bool + QString* error` 主方言在 2026-11-10 后仍在涨，
Result 采用面不扩大就会被继续稀释。批2-批6已经把 catalog 写链、depth anchor、
petrophys 登记与第一条 workflow caller 接到 Result；此时缺的正是防回升闸。
本批只补治理机制，不把迁移工作混进来。

rebase 验证时发现一项非本闸造成的既有 baseline 漂移：#1259 已把
`tests/tst_document_sources_hy.cpp` 移到 `tests/workflow/`，但
`tools/qskip-reason-baseline.txt` 行未随迁，导致 qskip 闸门在开工基线上即红。
该行 sha/count 完全相同（`3b893e8b23307dd0:1`），本分支只做路径随迁，
不改跳过文本、条数、分类或任何测试逻辑；它不是 error-api baseline 的一部分，
也不改变本批「零生产逻辑」边界。

刻意不做：

- 不改 `src/**` 生产实现、API、控制流或用户文案；
- 不把 `.cpp` 实现内 helper、DS `std::string&`、异常、任务边界 QString 返回
  纳入本闸；
- 不把泛化 `reason/why/message` 出参纳入 v1（语义覆盖不可用原因/解释/
  状态说明，误报风险高；是否另立别名闸需单独盘点）；
- 不碰 workflow/ui/io 在制现场，不碰 `tests/tst_welllog_multiformat.cpp`；
- 不以托管 CI 作为验收依据。

## 2. 扫描面裁决

采用扫描面：**全部生产层 `src/**/*.h`，排除 `src/selfcheck/**`**；
`tests/`、`tools/`、`testdata/`、`vendor/` 不扫。

理由：

1. 本闸治理的是跨对象/跨层 API 继续采用 legacy 文案出参；可调用签名必须
   在头文件声明。私有成员函数也在头文件声明，因此仍在闸内。
2. `.cpp` 定义多数是同一 API 的重复承载。实测 `.h+.cpp` 口径为
   691 文件 / 2638 点，约为头文件口径 2.4 倍；它把 TU 内 helper 与跨层
   API 混在一起，会让基线虚胖而不能更精确地守住接缝。
3. ui/app 虽不是错误生产主力，但也有存量（ui 15 文件/27 点，app 1 文件/1
   点）；排除它们会留下绕行口。全生产层头文件冻结符合「新 API 一律
   Result」。
4. selfcheck 是测试壳，tests 是测试消费/夹具，不算生产 API。

## 3. 违规定义裁决

违规点位 = 头文件括号内出现的 mutable `QString *` 参数声明，且参数名是明确
legacy 错误文案载体：

- 计入：`error`、`err`、`errorMsg`、`errorMessage`、`errorOut`、`ioError`
  及同型 snake/camel 组合（如 `parseError`、`lastError`）。
- 不计：`const QString *error`（输入/只读指针）、`errorCode`/`errCode`
  （结构化码载体，不是 message-only 通道）、`reason`/`why`/`message`。
- 注释与字符串先剥离；不在括号内的成员变量/局部对象不计。

该口径以误报率低为先。开工基线 `18282f69` 上实测头文件扫描结果为
294 文件 / 1107 点位；rebase 到 `71f8197e` 后，#1264 在闸门引入前提取
编辑版本保存状态机，`MappingEditingVersionService` 为保持既有
`saveEditingVersion` 契约新增 1 个同族 legacy 点位（并行上游结构性增长，
归因写入 baseline 头注），最终初冻面为 **295 文件 / 1108 点位**。最终树
名称分布为 `error` 1091、`errorMsg` 5、`ioError` 4、`errorMessage` 4、
`errorOut` 3、`err` 1。唯一明确非签名反例
`src/io/dataimport_internal.h` 的结构体成员 `QString *error` 不在括号内，
已按口径排除；该文件仍因 `dedupHorizonRederive(..., QString *error)` 有 1 个
真实签名点位入册。

分层初冻实数：

| 层 | 文件 | 点位 |
|---|---:|---:|
| ai | 12 | 35 |
| algorithms | 15 | 31 |
| app | 1 | 1 |
| catalog | 12 | 83 |
| domain | 11 | 28 |
| io | 53 | 187 |
| metadata | 18 | 82 |
| qgis | 47 | 139 |
| services | 36 | 122 |
| ui | 15 | 27 |
| workflow | 75 | 373 |
| **合计** | **295** | **1108** |

## 4. 基线机制裁决：文件 + 冻结计数，而非纯文件清单

`tools/error-api-baseline.txt` 行格式为：

```text
src/path/to/header.h:<count>
```

语义沿用 qgs-audit/qgis-spread 的**初冻基线**机制，不归入 layering-baseline
的「已归零、非空即红」纪律：

- baseline 外出现任何点位 → FAIL；
- 已册文件点数增加 → FAIL；
- 已册文件点数减少但仍非零 → NOTE 可收紧，`--strict` 红，强制下调计数；
- 文件点数归零或文件消失 → NOTE 可收缩，`--strict` 红，强制删行；
- baseline 非空本身不红；它是现状冻结区，不是永久豁免区。

为什么不采用批1建议草图中的纯文件路径清单：295 个文件已经是大面，纯文件
基线挡不住「已册文件里继续新增一个签名」——而这正是本闸要防的主要滋生
方式。计数基线把 1108 个点位压缩成 295 行，规模与 file-budget 现有 322 项
同量级，既保持可行动性，又能机械抓住已册文件内增量。

为什么不按目录分批、只挡新文件：那会把 workflow/io/qgis 等最大存量面变成
合法增矿区，违背「初冻」语义。计数化后无需分批。残余盲区是**同文件同
count 替换**（迁移一个旧签名、同时新增一个同数签名）机械上不可辨；该风险
显式写入基线头注，靠 review 纪律与后续迁移批兜底。

## 5. 实施形态

实际交付文件：

- `tools/check_error_api.py`：扫描器、baseline 对照、`--strict`、
  `--emit-baseline`、`--selftest`；
- `tools/error-api-baseline.txt`：初冻 295 条基线行，头注写明口径、归因、
  纪律；
- `cmake/paleo-test-infra.cmake`：注册无标签 ctest 项
  `error_api` / `error_api_strict` / `error_api_selftest`，并纳入 Python
  闸门 `PYTHONUTF8=1;PYTHONDONTWRITEBYTECODE=1` 环境面；
- `docs/ERROR_CODES.md`：治理规则补第 7 条，把本基线登记为 legacy 错误
  通道防回升机制；
- `tools/qskip-reason-baseline.txt`：仅随迁 #1259 的
  `tst_document_sources_hy` 路径（sha/count 不变），恢复既有 qskip 闸绿；
- 本 ledger。

selftest 夹具覆盖：精确 `error`、多行签名、`std::function` 类型、
`errorMessage`/`ioError`/`lastError` 别名；`const QString *error`、
`errorCode`、`reason/why`、注释、字符串、结构体成员、selfcheck 反例；
以及基线新增、已册增长、可收紧、可收缩、坏基线五态。

## 6. 收敛路线

1. 后续错误政策迁移批每迁掉一组 legacy API，就在同批把对应行计数下调；
   文件清零即删行。`error_api_strict` 会强制这一步，不允许「代码瘦了、
   基线保持胖」形成回升余量。
2. catalog/petrophys/depth 已 Result 化的 shim 不单独抢拆；等调用面迁移完成、
   消费方测试钉住 Result 后再退役 shim 并收缩基线。
3. workflow/io/qgis 是最大存量面（分别 373/187/139 点），后续应按功能缝
   分批，不做一次性翻烧饼。
4. `reason/why/message` 出参、DS `std::string&`、任务边界结构化和异常走廊
   是独立口径，不在本基线内混合冻结；后续批次要先做语义盘点再决定是否
   另闸或扩闸。
5. 任何补登新增点位换绿都视为违约；只有「上游结构性迁移/文件 rename」
   可在基线头注写明归因后调整承载行，且优先修代码。

## 7. 本地验证（Windows / MSVC / vendored OSGeo4W；不等待 CI）

最终权威验证使用宿主 Anaconda Python 3.13.9，并显式取消 `PYTHONHOME`；
configure 时传入 `-DPALEO_PYTHON3=C:/ProgramData/anaconda3/python.exe`。关键
环境纪律是「解释器与 stdlib 同源」：宿主 Python 3.13 配 vendored Python 3.12
的 `PYTHONHOME` 会触发 `SRE module mismatch`；OSGeo4W `bin/python.exe` 反过来
又必须由其启动环境提供 `PYTHONHOME`。首轮全源码闸门块因该变量泄漏让两个
`paleo_dev_ps1` 自测失败，属环境组合错误，不作为闸门结果；下方均为最终正确
组合实跑。

已执行验证（详细命令与输出日志在 `build/`）：

- `compile(Path('tools/check_error_api.py').read_text(), ..., 'exec')`：绿；
  未留本批新增源码树字节码；
- `python tools/check_error_api.py`：绿；295 文件 / 1108 点，新增 0、
  超冻结 0、可收紧 0、可收缩 0；
- `python tools/check_error_api.py --strict`：绿，同上；
- `python tools/check_error_api.py --selftest`：绿；
  `selftest 通过：3+1 正例、7 反例、基线新增/增长/收紧/收缩/坏行五态全部命中预期。`；
- `cmake -S . -B build -DPALEO_PYTHON3=C:/ProgramData/anaconda3/python.exe`
  （rebase 后重配）：绿；Configuring 28.3s、Generating 194.8s；
- `ctest --test-dir build -N -R '^error_api'`：注册 3 项
  （`error_api` / `error_api_strict` / `error_api_selftest`）；
- `ctest --test-dir build -I 1,79 --output-on-failure`：**79/79 绿**
  （总 1015.24s）。该区间是当前 build 中连续注册的 Python/CMake 源码闸门块，
  覆盖 layering 族、qgis-spread、本批 error-api 三项、ci/ui/file-budget/qskip/
  i18n/ui-tokens/qgis-version/docs/catalog/module/test-link/cpp-mainline 等
  闸与 selftest；其中 `error_api` 9.62s、`error_api_strict` 7.48s、
  `error_api_selftest` 4.45s，`qskip_reasons` 与
  `qskip_reasons_strict` 在 `tst_document_sources_hy` 基线行路径随迁后均绿。
  这不是全量 `ctest -LE 'core|perf'`：后续编号还包含大量未编译 C++ 测试。
- `python tools/check_layering.py --transitive --qgis-include vendor/osgeo4w/apps/qgis/include`：
  绿；功能层 QtWidgets 黄牌 0，视图层记录 4，重头出闸 45 边
  （33 重头 × 36 受染 TU）与冻结口径一致；
- `python tools/check_ts_stale.py`：绿；0 个缺失翻译 literal
  （28 个 free-tr 提示仍为既有 note）；
- `python tools/sync_en_ts_skeleton.py --check`：绿；
  zh=13105 / en=13105 / missing=0 / extra=0。

人为注入判红证据（rebase 后最终基线复验；验证后均已撤销，工作树无残留 diff）：

1. 新增临时 `src/services/error_api_gate_probe.h` 含
   `bool errorApiGateProbe(QString *error = nullptr);`：
   `python tools/check_error_api.py` 判红，输出
   `FAIL src/services/error_api_gate_probe.h 新增 legacy QString* 错误文案出参 API 1 点（4:error）`，
   总计 296 文件 / 1109 点、新增文件 1；删除探针后无 git 残留。
2. 临时在已册 `src/services/previewdoc.h` 尾部追加同一探针签名：
   `python tools/check_error_api.py` 判红，输出
   `FAIL src/services/previewdoc.h legacy error API 点位 20 > baseline 冻结 19`，
   总计 295 文件 / 1109 点、超冻结 1，证明计数基线能挡「已册文件内新增」；
   恢复备份后 `git diff --quiet` 净。

既有闸门关键计数（rebase 后实跑；完整绿证见上方 79/79 ctest 日志）：

- file-budget strict：322 项与 baseline 相同，新增/回升/可收紧/可收缩 0；
- module-sources：40 模块 / 5 可执行目标，模块源 1381、可执行源 8、
  直接链接项 211，清单一致且无重复；
- layering strict：无层违规；paleo-data-include 92/92、新增 0、可收缩 0；
- qgs-audit strict：qgs 直连 131/131、新增 0、可收缩 0；
- test-modules：35 个模块 / 713 个测试，清单一致且归属唯一；
- test-manifest：`registered=799 >= floor 690`（Windows、have_ort=True，perf=35）；
- docs-drift：三项检查绿；
- qskip-reasons normal/strict：113/113，新增/回升/文本变化/可收紧/可收缩 0。

## 8. 未覆盖与风险

- 本闸是词法/启发式扫描，不是 C++ AST。它按「括号内 mutable `QString *`
  错误名参数」近似签名点位；该误差由低误报命名口径与 selftest 控制。
- 同 count 替换不可机械识别，靠 review 纪律兜底。
- `.cpp` 内 TU-local helper 不在扫描面；若它后来被提升为跨 TU API，头文件
  声明会被闸门抓住。
- 未跑全量编译或全量无标签 `ctest -LE 'core|perf'`：本批只触碰 Python 工具、
  baseline、CMake 测试注册与文档，编译面为零；但会跑受影响 ctest 注册项与
  仓库要求的源码闸门族。既有红
  `tst_mappingworkbench::newMapStartsContinuousPainting(sidebar-preserves-existing-view)`
  不作为本批验收阻塞。
