# 2026-12-04 services / AI issue 批次

分支 `codex/issues-services-ai`，基线 `origin/master`（`62730382`）。未 push，未开 PR。

## 结论

| Issue | 状态 | 提交是否写 Fixes |
| --- | --- | --- |
| #961 | 基线已修，本批不改 | 否 |
| #963 | 本批修复，`tst_linkage` 通过 | 是 |
| #966 | 基线已修（路径、总时限、短密钥），本批不改 | 否 |
| #968 | 本批修复，`tst_background_open` 通过 | 是 |
| #969 | 就绪原因与快照说明已补；哈希与 fail-closed 未放宽。issue 还要求各声明环境的真实沙箱测试，本机是 Windows，未覆盖 | 否 |
| #1129 | 本批修复，`tst_h1_contextprojection` 通过 | 是 |
| #1130 | 本批修复，`tst_i5_capabilityinspection` 通过 | 是 |

## 已在基线成立（只记录）

#961：`CrossplotController::startSourceRefresh`（`src/app/crossplotcontroller.cpp`）走 `m_context->taskSvc()->start`。面板不可见时优先级为 Low 且 quiet。工作 lambda 不捕获控制器；`finished` 以控制器为连接上下文，销毁后不再回写。注释写明不再使用未登记的 `QtConcurrent` 全局池。`scheduleSourceRefresh` 在 `previewsQuiesced()` 时直接返回。

#966：

1. `createPrivateAttemptDir`（`src/workflow/operationprivatedir.cpp`）在建目录前拒绝非 canonical 的 operationId / attemptId。调用点包括 `capabilityrecovery_worker.cpp`、`capabilityrecovery_external.cpp`、`capabilityops.cpp`。
2. `LlmClientConfig::totalTimeoutMs` 默认 300000。`readyRead` 只重置 idle 计时器，总时限到点仍是 `LlmErrorKind::Timeout`（`src/ai/chat/llmclient.cpp`）。
3. 短密钥回显在 `src/ai/chat/llmcredentialguard.cpp`：等值匹配不看长度；包含式匹配仍要求至少 8 字节。`aichattoolrunner_facies.cpp` 用 `jsonDisclosesCredential` 扫模型目录，没有长度门槛能绕过等值检测。

## 本批行为

#963：`SeismicMapLink` 增加 ID→FID 索引。`featureAdded` / `featureDeleted` / `updatedFields` / 标识字段的 `attributeValueChanged`，以及 `editingStopped` / `afterRollBack`，只把索引标脏。选择同步在索引干净时不再整层扫描。换层清空索引，不按井侧重绑去恢复选择。井域 origin 仍不碰地震线层。

#968：`QgisProjectService` 析构在子对象销毁前，仅当 `QgsProject::instance()==m_project` 时 `setInstance(nullptr)`。有任务服务且 future 已开始未结束时仍 `waitForFinished`（GUI 已排空则立即返回）。无任务服务时先等 2 秒，未结束则 `cancel` 再等 200 毫秒。`QgsProject::instance()` 在单例为空时会新建工程，测试用 `QPointer` 证明原工程已销毁，不要求调用后仍为 nullptr。

#969：`linuxHelperLockReasonFromPresence` 按 bwrap、systemd（systemctl 与 systemd-run）、libseccomp.so.2.6.0、哈希不符给出原因。哈希锁定的两套快照未改。`prepareEnvelope` 仍返回 `python_linux_helpers_untrusted`。README「Linux 强沙箱快照」与 `pythonprocess_linux_lock.h` 一致。

#1129：随请求上送的 tools[] schema token 计入 `kHistoryTokenBudget`（6000）。超预算仍拒绝为 `tool_declarations_exceed_budget`，并按原截断策略挤掉更早的对话。`historyTokens` 仍只计消息。系统 prompt 与 maxTokens 仍在窗口外。`m_toolTokens` 在开轮和快照切换时加上 schema。`replyQuotaBytes` 公式未改，调用方把 schema 算进 `toolTokens` 后配额不随 schema 变大。

#1130：`capability_inspect` 的 describe/check 用户回显不再写入内部 `dispatch.target`。已注册路由改写不含路径的 `target_note`。`out.target` 的 `tool` / `algorithm` 白名单保留。dispatch 对象自身的 `target` 未改。

## 验证

```
python tools/check_layering.py --strict
# 检查通过：无层违规。 exit 0

python tools/check_file_budget.py --strict
# 超标 48 项（file 6 / fn 42），baseline 48，新增 0，回升 0。 exit 0
```

构建（`subst Z:` 指向本 worktree，避免 MSVC 对象路径超长；Pi 供给目录联接主仓已有 generation，未入库）：

```
cmake --build Z:\build -j8 --target tst_linkage tst_background_open tst_h1_contextprojection tst_i5_capabilityinspection tst_pythonsandboxreadiness
# BUILD_EXIT=0
```

测试（`QT_QPA_PLATFORM=offscreen`，OSGeo4W / Qt6 / PROJ / GDAL 按 `paleo-dev.ps1` 的 vendor 环境）：

```
ctest --test-dir Z:\build -R '^(tst_linkage|tst_background_open|tst_h1_contextprojection|tst_i5_capabilityinspection|tst_pythonsandboxreadiness)$' --output-on-failure --timeout 180
```

首轮：`tst_pythonsandboxreadiness`、`tst_h1_contextprojection`、`tst_i5_capabilityinspection` 通过。`tst_linkage` 失败是因为 QGIS 4 的 `addFeature` 没有编辑缓冲即返回 false。`tst_background_open` 的计时断言已过，空单例断言失败是因为 `QgsProject::instance()` 会懒创建工程。修正测试后只重编这两个目标（`BUILD_EXIT=0`）再跑：

```
tst_background_open  Passed  17.20 sec
tst_linkage          Passed   1.08 sec
CTEST_EXIT=0
```
