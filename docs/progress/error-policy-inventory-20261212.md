# 跨层错误处理现状盘点与目标态契约建议（#982 第一批）

日期：2026-12-12。基线：master `9fe616ff`（本 worktree 分支
`codex/issue-982-error-policy` 的基点）。对照基准：A15 审查报告
（commit `5ccdb322`，2026-11-10）与 issue #982 评论（2026-12-10，
「#1176 落了 result.h 与第一条边界；采用面只有 1 处，错误计数在涨」）。

本批交付：① 各层错误处理模式实数盘点；② 目标态分层错误契约与迁移
批次建议；③ 一处同族沉默吞错单点修复（realizationworkflow，见末节）。
**本批不改任何架构、不动任何 API 签名。**

## 0. 口径与复现

扫描器为一次性 Python 脚本（按正则计数，未做 AST 级分析），关键口径：

| 指标 | 正则（大意） |  caveat |
|---|---|---|
| `QString* error` 出参 | `QString\s*\*\s*(\w*[eE]rr\w*|message|msg|why|out)` | 签名级形参计数；.h 计 API 面，.cpp 含定义重复计数，两者不可相加 |
| `std::string& error` | `std::string\s*[&*]\s*\w*[eE]rr` | 同上 |
| `throw` | `\bthrow\b` | 含 `throw;` 重抛，不含注释剥离 |
| `catch` / `catch(...)` | `\bcatch\s*\(` | 逐文件分布见正文 |
| ErrorHub 直连 | `raise\s*\(\s*ErrorHub::Level` | 不含 `raiseToErrorHub`/`PaleoNotify` 间接通道（分别单计） |
| 异常翻译点 | `from(Utf8|Local8Bit|Latin1)\(\w*\.?what\(\)\)` | 异常 → 用户文案的显式转换处 |
| DS 网关翻译面 | `std::string error\s*[;=]` 局部声明 | src 内调 vendored Data_service 的典型形态 |

A15 原报告的计数口径（「~900 QString *error in headers」等）与本次正则
不完全相同，对比只做趋势判断，不做逐数对账。

## 1. 总览实数（src/，master 9fe616ff）

| 层 | `QString*err`(.h) | `QString*err`(.cpp) | `std::string&`err | throw | catch | catch(...) | ErrorHub 直连 raise |
|---|---|---|---|---|---|---|---|
| domain | 28 | 43 | 0 | 0 | 0 | 0 | 0 |
| catalog | 82 | 100 | 0 | 0 | 0 | 0 | 0 |
| io | 189 | 245 | 0 | 0 | 4 | 1 | 0 |
| metadata | 82 | 126 | 0 | 0 | 10 | 5 | 0 |
| services | 122 | 165 | 32 | 32 | 16 | 11 | 2 |
| algorithms | 31 | 42 | 8 | 303 | 23 | 4 | 0 |
| workflow | 362 | 553 | 4 | 26 | 30 | 11 | 1 |
| linkage | 0 | 0 | 0 | 0 | 0 | 0 | 0 |
| ai | 35 | 36 | 0 | 2 | 6 | 1 | 0 |
| qgis | 143 | 175 | 0 | 2 | 44 | 3 | 1 |
| ui | 28 | 35 | 0 | 0 | 4 | 0 | 9 |
| app | 1 | 13 | 0 | 0 | 0 | 0 | 1 |
| **合计** | **1103** | **1533** | **44** | **365** | **137** | **36** | **14** |

配套通道计数：

| 通道 | 处数 | 说明 |
|---|---|---|
| bool + `QString* error` 签名 API | ~702 签名（599 唯一名） | 主方言的规模上限估计 |
| `raiseToErrorHub`（workflow 内部 helper，#556） | 13 | wellsiting 6 / mappingworkflow 4 / folderimport 2 / 定义 1 |
| `reportSnapshotWarnings` | 5 | 版面导出快照缺层警告 |
| `PaleoNotify::*`（视图层唯一呈现入口） | 197（ui 196 + app 1） | 62 个 ui 文件 |
| `paleo::Result<T>` / `VoidResult` 引用 | 10（result.h 2 + wellattachmentops 8） | **采用面 = 1 条边界** |
| `e.what()` → QString 翻译点 | 29（workflow 13 / ai 5 / metadata 5 / io 3 / services 3） | |
| 任务体签名 `std::function<QString(PaleoTask*)>` | 任务机内 3 处 + 各调用点 lambda | 任务边界错误通道 |
| `std::string error` 局部声明（DS 调用惯例） | 76（services 34 / workflow 35 / algorithms 6 / domain 1 / catalog 1） | **42 个文件**各自做绝版翻译 |
| vendored `Data_service` 公开头 `std::string& error` 形参 | 161 | 外部契约，不可改 |
| vendored `Data_service` 内部 throw | 183 | 库内控制流，边界由其 API 兜住 |

## 2. 并存方言识别：六条半错误通道

### D0 — bool + `QString* error` 出参（主方言，~1100 头文件签名）

分布全部层，热点文件：

- workflow：`mappingworkbench.h` (83)、`workflows.h` (61)、
  `wellsitingworkflow.h` (14)、`documentsession.h` (10)、`nativecppadapter.h` (10)
- io：`dataimportservice.h` (27)、`sattrio.h` (13)、`areamodel.h` (11)、
  `segyreader.h` (11)
- qgis：`mappingartifactwriter.h` (11)、`evidencemapadapter.h` (9)、
  `wellattributestore.h` (9)
- metadata：`constraintstore.h` (15)、`mapversionstore.h` (13)
- catalog：`datacatalog.h` (37)、`catalogstore.h` (23)
- services：`previewdoc.h` (19)、`pythonsandbox_windows_internal.h` (12)、
  `subintervalfactors.h` (12)

惯例成熟：`setError(error, text)` 空指针安全helper 已模块化
（`workflow/workflowerrors_internal.h`、`algorithms/algoerrors_internal.h`
各一份，catalog/io/metadata 各有局部副本——helper 本身已有 4+ 份同构
实现）。**弱点即 issue 所指**：调用方容易漏查 bool、错误分类靠文案
字符串匹配、错误码不存在。

### D1 — `std::string& error`（DS 风格，vendored 契约 + 网关渗漏）

vendored `Data_service`（独立构建契约的外部库）公开头 161 个
`std::string& error` 形参、库内 183 throw——这是它的既有契约，**不可改、
不应改**。问题在渗漏：`src/services/seismicdataaccess.h` 把同一风格穿透到
src（10 个数据面方法直接用 `std::string& error`），src 内 42 个文件各自
声明 `std::string error` 局部变量、各自用
`QString::fromStdString/fromUtf8` 绝版翻译（services 34 处声明 /
workflow 35 处）。**A1 所说的「49 处逐点转换」至今仍是逐点转换**，
只是点位随调用面增长。

### D2 — 异常（两条子方言，365 throw）

**D2a stratigraphy 走廊**（跨模块异常，唯一一例）：
`services/stratigraphyediting.cpp` 29 throw +
`algorithms/stratigraphy/*`、`workflow/stratigraphyworkflow*.cpp`（6+6+6+3+…）
——`std::runtime_error` 携带**中文用户文案 std::string** 作控制流，
跨 services→workflow 模块边界，在任务 lambda 边缘
`catch(const std::exception &e){ return QString::fromUtf8(e.what()); }`
（stratigraphyworkflow.cpp:249）转 QString 进任务通道。语义上等于
「用异常实现的 Result」：能工作，但错误分类=文案、跨线程依赖边界
catch 无遗漏、新人不知道这条走廊存在。

**D2b Processing 内部方言**（模块内闭环）：
algorithms 303 throw 的绝大多数是 `QgsProcessingException`
（localdirectionalgorithm 68 / faciespolygonize 58 / paleoalgorithms 52…），
QGIS Processing 框架的原生控制流，**在算法文件内部 catch 并转
`parsed.error`/`result.error` 出串，不出模块**。这条子方言事实闭环，
问题小于 D2a，但每个算法文件各自实现「catch→出串」的翻译样板。

**边界纪律现状**：ui 层 0 throw、仅 4 处 catch（全是 `QgsCsException`
坐标变换异常的就地处置）——「异常不越 GUI 边界」目前事实上成立，
但靠惯例不靠机制。

### D3 — 任务边界 QString 错误返回（任务机）

`PaleoTaskService`：任务体 = `std::function<QString(PaleoTask*)>`，
`runTaskBody` try/catch 兜底 `std::exception`/`...` → 错误串
（paleotaskservice.cpp:102-112）。`JobRunner` 第二级编排同样边缘
catch（jobrunner.h:345-349）。**异常不越任务边界已有机制保证**。
弱点：错误在任务通道里只是裸文案——无码、无结构化上下文；任务失败
呈现只有任务面板行「失败：xxx」，不进 ErrorHub 历史（除非 workflow
显式 raiseToErrorHub，目前仅 13 处做了）。

### D4 — ErrorHub 呈现通道（唯一呈现真源，方向 64/76 已收口）

呈现侧架构是**六条方言中最健康的**：ErrorHub 单点真源 +
`PaleoNotify` 197 个调用点 + 直连 raise 14 + `raiseToErrorHub` 13 +
`reportSnapshotWarnings` 5。QMessageBox 直连残留仅 64 行且 28 行在
`ui/notifications` 实现内部。DESIGN.md「错误呈现」节契约清晰。
**结论：呈现侧不需要再设计，需要的是生产侧把错误喂进来。**

### D5 — 结构化错误码（既存事实，三块飞地）

- `services/projectquery_*.cpp`：snake_case 稳定码全面开花
  （`curve_metadata_budget_violation` / `source_resolver_failed` …），
  因为 JSON 契约跨进程序列化，码就是 API；
- python sandbox / trusted readiness：`state(code,…)` 同制
  （`python_execution_denied` / `python_readiness_queue_timeout` …）；
- onnx readiness：`runtime_incompatible` / `runtime_api_unavailable` 细分码
  （TODOS.md 递延项记录其设计）。

**仓里已经有一套事实上的错误码纪律——在机器消费边界（JSON/进程
契约）上。缺的恰恰是人和流程消费的内部分支。** 这是目标态设计最
重要的支点：不是发明新东西，是把已被证明的码制推广到内部边界。

### D6 — `paleo::Result<T>`（#1176，采用面 1 条边界）

`src/services/result.h`：`code + message + QVariantMap context`，
`Unit`/`VoidResult` 别名。唯一采用点：
`WellAttachmentOps::setDepthAnchorResult`（workflow），旧
`setDepthAnchor` bool+`QString*` 接口保留为翻译 shim——**「新接缝
Result、旧接口shim 不动调用面」的渐进手法已被 #1176 验证**。
`tst_result.cpp`/`tst_wellattachmentops.cpp` 有测试覆盖。

## 3. 沉默吞错审查

### 3.1 空 catch 逐条裁决（全仓仅 6 处）

| 位置 | 裁决 |
|---|---|
| `algorithms/geostat/sgs.cpp:738`、`sgs3.cpp:759` `catch(...)` | **正当**：线程派生失败降级为顺序补跑，语义不变；异常经 errors 列表 rethrow，不丢 |
| `workflow/inversionworkflow.cpp:784` `catch(...)` | **正当**：rethrowIfAny 的兜底，what 保持「未知异常」默认值，错误照常上报 |
| `qgis/mapfeaturepicker.cpp:94`、`qgis/qgisruntime.cpp:262`、`ui/decorations/paleodecorations.cpp:144` `catch(const QgsCsException&)` | **正当**：悬停/装饰等被动交互遇 CRS 异常不打扰用户，注释在位 |

另有 3 处 `catch(...){return true;}` 形似吞错实为** fail-safe 取消语义**
（pythonprocess_windows_job.cpp:12 / pythonsandbox_windows_security.cpp:73 /
pythontrustedreadiness.cpp:26）：取消回调自身抛异常时按「已取消」处置，
是停止工作的安全方向，非缺陷。

### 3.2 #556 收口的覆盖盲区（本批修复对象）

#556 建立了「qWarning 保留诊断 + raiseToErrorHub 让用户可见」的吞错
收口模式（workflowerrors_internal.h 头注写明），但落地只覆盖了
mappingworkflow / wellsitingworkflow / folderimport 三个文件。
**`workflow/realizationworkflow.cpp` 同族 5 处被漏掉**：

```cpp
// :360-363 / :577-579 / :763-765 / :1086-1088 / :1355-1357（同构）
QString declErr;
if ( !m_layers->declare( decl, &declErr ) )
  qWarning( "realization …layer declare failed: %s", qPrintable( declErr ) );
```

场景：集合发布 / 统计派生 / 差值计算的主数据产物（栅格）已成功锚进
catalog，成功信号照常发射（`realizationSetPublished` /
`realizationDiffReady` / 派生返回 true），但图层声明失败时**用户在
图层树/地图上看不到产物，且零反馈**。`declare` 的失败是真实运行时
场景（qgislayerservice.cpp:「请先保存或取消该图层的编辑，再替换图件」、
manifest upsert IO 失败）。对照组：wellsitingworkflow.cpp:541-544 同形
场景在 #556 已接 ErrorHub（Error 档）。本批按同族先例修复，详见 §6。

### 3.3 其余已知披露性缺口（本批不动，登记备查）

- TODOS.md 已登记：`factorEvidencePending` 信号无生产连接方——栅格
  路径证据未完成状态用户不可见（属 P5 装配轮次，有独立验收标准）；
- `mapversioncontroller.cpp:118` 幽灵层实例化失败：虽 qWarning 但已按
  #480 记入 frozen provenance `dropped_layers` 披露——**不是沉默**，
  设计审查通过；
- 任务失败只落任务面板行、不进 ErrorHub 历史：属任务通道结构化
  议题，入目标态设计（§5.4），不单点修。

## 4. 与 A15 基准（5ccdb322, 2026-11-10）的趋势对比

| 指标 | A15 基准 | 本次 | 趋势判读 |
|---|---|---|---|
| `QString *error` 头文件出参 | ~900 | 1103 | **涨**——新 API 仍在复制主方言 |
| `std::string&` error | 11 | 44（src 内） | 涨（seismicdataaccess 面扩大） |
| throw | 258 / 15 文件 | 365 / 45 文件 | 涨（stratigraphy 走廊与 processing 算法均在长） |
| catch / catch(...) | 94 / 19 | 137 / 36 | 同步涨——边界翻译样板随异常面膨胀 |
| ErrorHub raise sites | 78 | 14 直连 + 13 helper + 5 snapshot + 197 PaleoNotify | 口径不可比；呈现通道健康 |
| `std::expected` 风 Result | 0 | 1 条边界 | 破冰但未推广 |

**issue 评论「错误计数在涨」属实。** 主方言每月随新功能自然增长，
Result 不推广则占比持续稀释——这是支持「全面推广」裁决的核心证据。

## 5. 目标态分层错误契约（建议）

### 5.1 总原则

1. **错误是数据不是文案**：跨层错误的可分类部分只能是稳定
   snake_case 码 + 结构化 context；message 是给用户的随行文案，
   任何层不得用 message 内容做分支判断。
2. **机制随层定，翻译在缝上**：层内用什么机制是层的内部事务；
   跨层边界只有一种货物——`paleo::Result<T>`。翻译集中发生在
   边界缝（gateway/adapter），不在每个调用点。
3. **异常不越层**：层内闭环的异常方言（D2b Processing）可保留为
   实现细节；跨模块异常（D2a stratigraphy）属于待迁移债。
   任务边界、GUI 边界的 catch 兜底机制（D3 现有）永远保留——
   即使全仓 Result 化，「未知异常不杀进程」的兜底不退化。
4. **呈现唯一出口**：ErrorHub 是视图层唯一呈现真源（方向 64/76
   契约不变）；错误码不进 ErrorHub::Entry——呈现层分类用 Level，
   码的受众是流程逻辑与测试，两者不混。

### 5.2 分层契约表

| 层 | 目标机制 | 说明 |
|---|---|---|
| domain | `paleo::Result<T>`（新 API）/ bool+error（存量冻结） | 纯值语义；不抛异常出模块 |
| catalog / metadata / io | 同上 | 写链优先迁移（用户数据完整性敏感） |
| algorithms | 对外 `Result`；对内 QgsProcessingException 闭环保留 | 模块边界统一 catch→Result 翻译样板一份（algoerrors_internal.h 扩展） |
| services | `Result` 为默认；**DS 网关翻译单点收口** | vendored Data_service 的 std::string& 契约在 gateway 一处翻译，不再 42 文件各自绝版转换 |
| workflow | `Result` 编排；任务边界继续 QString 传输 + 可选码/上下文随行 | 任务体内部 Result 化，边界序列化进任务通道 |
| qgis 封装 | 同数据层契约 | Qgs*Exception 就地兜住（现状已合规） |
| ai | 既有 readiness 码制对齐 Result | ai 已是码制飞地，翻译成本最低 |
| linkage | （空仓） | 新代码一律 Result |
| ui | **永不接异常、永不直接产生错误分类**；消费 Result/任务态，呈现只走 PaleoNotify/ErrorHub | 现状已接近，靠迁移收口 |
| vendored Data_service | **不动** | 外部契约；翻译在 src 网关 |

### 5.3 错误码治理

- 码表登记：新增 `docs/ERROR_CODES.md`，按域分节
  （depth/catalog/seismic/python/…），每码一行：码、含义、引入版本、
  典型 context 键。飞地既有码（projectquery/python/onnx）首批录入，
  不改名——**码即 API，改名即破坏**。
- 码的稳定性等级：`contract`（跨进程/持久化，禁改）vs `internal`
  （流程内分类，改需同批改消费方）。登记时标注。
- 不追求全仓统一注册机制（不做枚举化大重构）——码是字符串，
  登记在文档，消费方测试钉住。与仓「文档+闸门」治理风格一致。

### 5.4 任务边界结构化（建议，非本批）

`PaleoTask` 增 `errorCode`/`errorContext` 可选字段：任务体返回
QString 的通道不动（兼容全部现存 lambda），`runTaskBody` 增
Result-aware 重载——任务体可返 `VoidResult`，边界序列化为
「message 进面板、code/context 进任务对象」。任务失败可选桥接
ErrorHub 历史（workflow 侧统一一处，替代逐处 raiseToErrorHub）。
验收对齐 issue：「异常不越过 GUI 回调边界」已被 runTaskBody 保证，
此批补的是「稳定错误码和原因链」。

### 5.5 迁移批次划分建议（裁决用）

原则：**缝优先、叶优先、绝不一次性翻烧饼**。每批 = 一条边界缝 +
其直接调用面；旧接口 shim 保留（#1176 手法），调用面迁移完成后
shim 才退役。

| 批 | 边界 | 规模估计 | 依据 |
|---|---|---|---|
| 1（已落地） | wellattachmentops 深度锚写 | 1 API | #1176 |
| 2 | **catalog 写链**：`updateVersionExtra`/`createVersion` 等同族写接口 Result 化，深度锚链完整下沉 | datacatalog.h 37 签名中的写族 ~10 | 批 1 的自然延续；写链错误=用户数据完整性，价值最高；调用面集中于 workflow，可控 |
| 3 | **DS 网关翻译收口**：不先 Result 化，先把 42 文件的绝版 std::string→QString 翻译收进 gateway helper（单点翻译+默认码映射） | services 34 + workflow 35 声明点 | 止血优先于完美：翻译单点化后，Result 化只动一处；此批纯收敛不改语义，风险最低 |
| 4 | seismicdataaccess 数据面 Result 化（19 方法） | 10+9 std::string& 签名 | 批 3 完成后翻译已有单点，此批是机制替换 |
| 5 | **stratigraphy 走廊**异常→Result | services 29 throw + workflow 26 throw + algorithms/stratigraphy | 唯一的跨模块异常债，自包含但量大，单独立批；走廊内用户文案已中文，message 随行成本低 |
| 6 | 任务边界结构化（§5.4） | 任务机 + 全部任务体 | 依赖批 2-5 的 Result 供给面 |
| 后续 | io/metadata/algorithms 存量 bool+error | 按功能批次随做随改 | 不专立批——触碰到的接口顺手迁移，新 API 一律 Result |

**防回升闸门建议**（对齐仓既有基线治理，#539 裁决口径）：
新增 `tools/error-api-baseline.txt` 初冻基线——按文件登记含
`QString* error` 出参的头文件（1103 签名分布在 ~250 文件），
新增文件入册即红，已册文件内新增签名靠 review 纪律+批次收敛
删行。与 layering-baseline 归零纪律不同期，同 qgs-audit 初冻机制。
此闸门本身也应该等批 2 落地后再开，避免空转。

### 5.6 对 issue 验收标准的映射

| issue 验收 | 现状 | 缺口 |
|---|---|---|
| 代表性 DS/workflow/worker 失败保留稳定错误码与原因链 | projectquery/python 飞地已达标；主方言无码 | 批 2-5 |
| 异常不越过 GUI 回调边界 | **已达标**（ui 0 throw；任务边界/JobRunner catch 在位） | 把「惯例」升级为「机制+闸门」即可 |
| 展示文案变化不改变流程分类 | 现状违反（文案即分类） | Result 化后天然满足；tst_result 已有先例 |

## 6. 本批单点修复（示范）：realizationworkflow 图层声明失败入账

同族 5 处（§3.2），按 wellsitingworkflow #556 先例修复：qWarning 保留
诊断，补 `raiseToErrorHub`（**Error** 档，source=`realization`）——
主数据产物（栅格）已锚 catalog、但用户可见产物（地图图层）缺失，
对照 wellsiting 同形场景定档。控制流不变（失败仍不拦集合登记），
只是把「告警」落实为真正用户可见的告警。

**实施形态（file_budget 纪律驱动的重要一课）**：该文件冻结在 1385
行，任何净增即红——直接逐点补 raise 走不通。最终把五处复制粘贴的
`LayerDeclaration` 构造 + 声明 + 失败处理收进文件内 helper
`declareRealizationLayer`：净 **-19 行**（file 1385→1366，三个超限
函数同步瘦身），基线按只缩不涨纪律下调四项并登记头注。**这验证了
错误政策推广与规模闸的相互作用：补错误入账在冻结文件里必须以收口
换空间**——后续批次在 workflow 巨型文件上都会遇到同一约束，收口
优先于逐点应成为默认手法。

防风暴设计：用户文案不带成员/口径序号——系统性失败（同一 manifest
写盘错误）逐条文案相同，ErrorHub 60s 去重窗自然聚成一条 ×N；逐层位
细节（layerId）在 qWarning 日志。

验证：`tst_realizationworkflow` 1/1 通过（编译 paleo_workflow 瘦链
面）+ file_budget/layering/i18n/docs_drift 闸门全绿。未覆盖：declare
失败路径无测试（测试 bind 的 layers=nullptr，强制失败需动架构加
接缝，超本批约束；#556 先例同样无测试）。

## 7. 本批明确不做

- 不动任何 API 签名、不动 result.h、不动 vendored Data_service；
- 不推广 Result 到任何新边界（等裁决：§5.5 批 2 候选）；
- 不开 error-api-baseline 闸门（等批 2 落地）；
- 不接 factorEvidencePending 生产连接（TODOS.md 已登记，归 P5 装配）。
