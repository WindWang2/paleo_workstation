# M4｜受管测井曲线受限表达式计算原子实施记录

- **日期**：2026-12-01 / 2026-12-02（北京时间）
- **分支**：`codex/paleo-m4-agent-curve-expression-atoms-20261201`
- **Worktree**：`../paleo-m4-agent-curve-expression-atoms`
- **基线 SHA**：`2bc76905c472965892be7741870698b238080107`（开工时 `origin/master`，0 开放 PR，仅 `master` 远端分支）
- **子模块状态**：`vendor/Data_service` @ `abbc489ef171d49f9a90c60cb0ce8b181c4eba85`

## 1. 环境与同源受控依赖

- **受控 deb 闭包前缀**：`/home/kevin/projects/paleo-h6-agent-model-diagnostics/vendor/prefix/usr`（经 `vendor/prefix` 符号链接，与 `vendor/onnxruntime`、`vendor/ranuts-document` 共享主仓同源受控依赖；`<build>/office-editor` 配置期无警告就绪）。
- **Pi/Node 随构建运行时**：`pi-core-1.5.2-c3cc91632d0a-node-22.23.5-a2`，Node `22.23.5`，`upstreamCommit = c3cc91632d0a1950fb122605b190233f2aa0006e`，staged 于 `build/libexec/pi-agent/generations/ce74ce4fe0c5e26a07f673c65a4a3c27a559c18f806f3e2b6f32fbb58aaf4374/pi-manifest.json`。
- **宿主构建参数与运行说明（Arch Linux）**：
  - 宿主无 `dpkg-architecture`，CMake configure 显式传入 `-DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu -DPALEO_TEST_PI_NATIVE=ON`。
  - `./paleo-dev build -j4` 时 `LD_LIBRARY_PATH` 指向 Debian 闭包 `libssl.so.3`，提取 `paleo_pi_supply` 时需传 `SSL_CERT_FILE=/etc/ssl/cert.pem`。
  - 系统 `/usr/bin/ctest` 在 `./paleo-dev test` 下加载闭包 `libexpat.so.1` 会缺少 `XML_GetCurrentColumnNumber64`，本地运行 CTest 时使用 `LD_PRELOAD=/usr/lib/libexpat.so.1`。

## 2. 能力与工具设计摘要

| 维度 | 契约内容 |
|---|---|
| 能力身份 | `well.curve_expression` @ contract `v1`，算法 `native:curve_expression` @ contract `v1`，`implementationVersion = "1"` |
| 执行工具 | `paleo.curve_expression`（`publish_intent = prepare | compute-only | publish`；`binding_mode = pinned-value`） |
| 只读工具 | `paleo.curve_expression_read`（`view = summary | recipe | samples`；不在 `CapabilityRegistry`、不挂 `isAiCapabilityTool`） |
| 编译器入口 | `paleo::curveexpr::CompiledExpr::compileBounded`（版本 `curveexpr-strict.v1`） |
| 输入规范 | `curve-input-norm.v1`，严格同井/同基准/仅 `m` 与 `ft -> m` 同轴，`maxLegacyBytes = 0`，`PCEXS001` 内容寻址快照 |
| 三端口成果 | `OUTPUT`（`expression.las`，派生道 LAS 权威单位恒为空 `""` + `VALID` 掩码 + `-999.25` 碰撞校验）、`ROWS`（`rows.bin` 32B LE 头 + 32B LE 行，保留 `f64` 及 `finite/nan/pos_inf/neg_inf` + 输入缺测位图）、`QC`（`qc.json`，不自哈希 QC） |
| 单位诚实 | 默认 `unit_status = "unknown"`；提供 `OUTPUT_UNIT_ANNOTATION` 时为 `"caller_declared_unverified"` 且 `dimensional_validation = "not_performed"` |
| 副作用边界 | `publish` 仅提交 `agent_result`；不写入 `well_log` 模型，不自动打开或修改任何视图 |

## 3. 编译器兼容性与工程预算上限

- **既有 `curveexpr` 兼容性保持**：未修改既有 `CompiledExpr::compile()` / `evaluate()` 外部行为、急切求值、非短路 `&&`/`||` 三值逻辑、`where(c, a, b)`（返回选中支、全 AST 求值）、`-2^2 = -4`、`2^3^2 = 512` 与 `std::pow(NaN, 0) = 1`。
- **首版受限域上限（`services/curveexpressioncapabilityspec.h`）**：
  - 表达式：≤ `4096` UTF-8 字节、禁用控制符/NUL/坏 UTF-8、strict ASCII 十进制与科学计数法（`std::from_chars` 独立于 locale）、≤ `1024` AST 节点、评估树深 ≤ `128`、解析嵌套 ≤ `128`。
  - 变量绑定：`0–8` 个别名（`[A-Za-z_][A-Za-z0-9_]{0,31}`，不与保留函数重名）；常量表达式允许省略或空 `variables`，所有已绑定别名必须被表达式实际引用（`curve_expression_unused_binding`）。
  - 样本与工作量：单窗口 ≤ `65536` 样本、单次分块 ≤ `1024` 行（块间检查取消）、总节点访问次数 `nodeCount * sampleCount <= 32 * 1024 * 1024`。
  - I/O 与内存：单次 prepare SDK 读字节预算 `64 MiB`；快照/三端口总产出 ≤ `16 MiB`；`qc.json` ≤ `128 KiB`；估算工作集上限 `128 MiB`（`BudgetGuard` 对接 `ProcessBudgetLedger`）；只读分页每页 `1–256` 行（缺省 `64`）并按 H7 `resultEnvelopeBytes` 裁剪与 compact 降级。
  - `--transitive` 隔离：`curveexpressioncompiler.h` 采用 `std::shared_ptr<const paleo::curveexpr::CompiledExpr>` pimpl，避免重头 `algorithms/curveexpr.h` 出闸。

## 4. 新增与修改文件清单

- **新增生产文件**：
  - `src/services/curveexpressioncapabilityspec.{h,cpp}`、`curveexpressioncompiler.{h,cpp}`、`curveexpressioncontract.{h,cpp}`、`curveexpressionplan.cpp`、`curveexpressionsnapshot.{h,cpp}`、`curveexpressioninputs.{h,cpp}`、`curveexpressionresult.h`、`curveexpressionresult.cpp`、`curveexpressionread.cpp`
  - `src/workflow/curveexpressionoperation.{h,cpp}`、`aichattoolrunner_curveexpression.cpp`
  - `src/ai/chat/curveexpressiontools.{h,cpp}`
  - `src/app/curveexpressionwiring.{h,cpp}`
- **新增构建与测试**：
  - `cmake/extra-m4-agent-curve-expression-atoms.cmake`
  - `tests/m4_curveexpression_fixture.h`
  - `tests/tst_m4_curveexpression_{contract,compiler,inputs,result,operations,pi}.cpp`
- **最小共享缝修改**：
  - `src/algorithms/curveexpr.{h,cpp}`（新增 `compileBounded` / `isReservedFunctionName`）
  - `CMakeLists.txt`（`_paleo_extra_manifest` 追加一行）
  - `src/services/{algorithmspec,capabilityspec,commandspec}.cpp`
  - `src/ai/chat/domaintools.cpp`、`src/workflow/{aichattoolrunner.h,aichattoolrunner.cpp,aichattoolrunner_readiness.cpp}`、`src/app/aiwiring.cpp`
  - `translations/paleo_{en,zh_CN}.ts`、`tests/tst_aichat.cpp`、`tests/tst_aichatprojectquery.cpp`

## 5. 独立只读审查与修复摘要

由独立 `research` 子代理对完整 Diff 进行只读审计，共报告 1 项 Critical、2 项 Major、5 项 Minor 及测试缺口，均已修复并补齐回归用例：

1. `[CRITICAL]` `verifyWrittenLas()`（`src/services/curveexpressionresult.cpp`）：`LasParser` 将 `~Curve` 助记符转为大写，导致含小写字母的 `OUTPUT_MNEMONIC` 在 LAS 反读校验时必然报 `curve_expression_output_invalid`。修复为对 `plan.outputMnemonic` 按 `Qt::CaseInsensitive` 比较并在 `tst_m4_curveexpression_result` 增加 `lower_c2` 端到端用例。
2. `[MAJOR]` `AiChatToolRunner::startNext()`（`src/workflow/aichattoolrunner.cpp` + `src/ai/chat/curveexpressiontools.cpp`）：`dispatchAiTool()` 的 `Disabled` 路径先截断返回 `"本构建不可用：..."` 文本，使 `curveExpressionValidationErrorPayload()` 成为不可达死代码。修复为在 `!Routed` 分支即对 `isCurveExpressionTool` 返回结构化错误包（含 `ok=false`、`code`、`field` 与有界编译 `diagnostic`），并在 `operations` / `pi` 测试中强制断言。
3. `[MAJOR]` `materializeCurveExpressionPlan()` 通道去重（`src/services/curveexpressioninputs.cpp`）：`channelCache` 命中仅按 `curveId:firstSample:sampleCount` 复用，跳过二次 `input_ref` 元数据核对。修复为通过 `verifyCachedChannelRef()` 核对 `wellId`、`sourceId`、`sourceVersionId`、`logSetId`、`totalSamples`、`unit`、`depthType`、`depthUnit`、`depthReference`、`wellboreKey`，并在 `inputs` 测试中验证伪造 `unit` 被拒（`curve_expression_semantics_changed`）。
4. `[MINOR]` 其余修复：
   - `decodeCurveExpressionRequest()`（`curveexpressioncontract.cpp`）：若存在 `client_request_id` 则强制校验非空单行有界文本。
   - `computeCurveExpression()`（`curveexpressionresult.cpp`）：输出统计 `mean` 同样经 `jsonFiniteOrNull()` 防极值溢出产生非有限 JSON 值。
   - `decodeCurveExpressionReadCursor()`（`curveexpressionread.cpp`）：拒绝非 ASCII Base64Url 字符，启用 `AbortOnBase64DecodingErrors`，严格校验整数 `next`/`count`；`buildCurveExpressionRecipePage()` 对超长表达式按 `compact` 截断并标 `expression_truncated`。
   - `priorCurveExpressionPublication()`（`curveexpressionoperation.cpp`）：仅将 `committed`/`publishing` 状态的发布记录视为已发布，防止半途失败的 publish 误堵重试。

## 6. 本地验证结果

- **M4 专项与核心回归测试**（最近一次最终编译修复后重跑，`-j1`，`QT_QPA_PLATFORM=offscreen`）：
  - 命令：`set -o pipefail && LD_PRELOAD=/usr/lib/libexpat.so.1 QT_QPA_PLATFORM=offscreen ./paleo-dev test -j1 --output-on-failure --no-tests=error -R "^(tst_m4_curveexpression_|tst_curveexpr$|tst_aichat$|tst_aichatprojectquery$|tst_commandregistry$|tst_i5_capabilitydescription$|tst_j1_petrophys_contract$)"`
  - 结果：**12 / 12 全部通过（100% passed，0 跳过）**：
    - `tst_aichat`、`tst_aichatprojectquery`、`tst_curveexpr`、`tst_commandregistry`、`tst_i5_capabilitydescription`、`tst_j1_petrophys_contract`
    - `tst_m4_curveexpression_contract`、`tst_m4_curveexpression_compiler`、`tst_m4_curveexpression_inputs`、`tst_m4_curveexpression_result`、`tst_m4_curveexpression_operations`、`tst_m4_curveexpression_pi`（真实 Pi/Node 进程回环验收，15.95 s）
- **既有基线失败单独复核**（按任务书 §1.2 不抬高预算、不删除测试）：
  - `tst_h1_contextprojection`：21 passed，仅 `toolDeclarationByteGuard` 失败（全内置工具表 152,021 字节超 128 KiB 默认声明预算，归属 M3 范围；`tst_m4_curveexpression_pi` 通过真实宿主 live readiness 正常跑通）。
  - `tst_aitoolresultview`：13 passed，1 skipped（`captureLedgerScreenshots` 未设 `PALEO_AI_RESULT_SHOT_DIR`），仅既有的 `dockIntegrationAttachesStructuredView` 失败。
- **源码闸门与传递约束**：
  - `python3 tools/check_layering.py --transitive --qgis-include /home/kevin/projects/paleo-h6-agent-model-diagnostics/vendor/prefix/usr/include/qgis`：通过（exit 0；`47` heavy edges / `40` heavy TUs，无新增）。
  - `git diff --check`：通过（无空白/冲突标记问题）。
  - `ctest --test-dir build -j1 --output-on-failure --no-tests=error -E "^tst_" -LE "core|perf"`：**66 / 67 通过**（含 `layering*`、`qgis_spread*`、`file_budget*`、`ui_*`、`i18n*`、`l10n*`、`check_ts_stale*`、`docs_drift*`、`role_tables*`、`extra_manifest_selftest`、`cpp_mainline*`、`pi_agent*`）；唯一失败项 `first_configure` (#52) 系本机 Arch Linux 无 `dpkg-architecture` 时子 configure 未传 `CMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` 所致（`lib//qt6`）。
