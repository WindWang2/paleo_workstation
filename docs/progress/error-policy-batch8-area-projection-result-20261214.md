# area-source 增量投影链 Result 化与 error-api 基线首批收缩（#982 第八批）

日期：2026-12-14 完成原批设计与实施；2026-12-16 按 **catalog-only** 口径重基到
`origin/master` `3528f4e9`。工作分支：`codex/issue-982-batch8-catalog`。
上一批：批7 `docs/progress/error-policy-batch7-error-api-baseline-20261214.md`
冻结了生产头文件 legacy `QString* error` 面（295 文件 / 1108 点位）并要求后续
迁移批同批收缩基线。本 ledger 为最终裁定与验证记录。

本批交付：area-source 增量投影/水位维护链迁移为结构化错误契约，并把
`tools/error-api-baseline.txt` 从 **1108 点收缩到 1101 点**（-7，文件数仍为
295）。`registerAreaSourcesWithStats` 的重建恢复分支不再比较
`ModelProjectionRebuildRequired` 文案，而是消费稳定 code。

## 1. 范围裁定与刻意不做

批7给出的是防回升机制，不是迁移本身；批8目标是选一个生产调用面足够小、
语义足够内聚的 slice，证明「迁移一批、基线缩一批」可执行。复核候选：

1. **area-source 增量投影链（选定）**：
   `DataCatalog::{setProjectionCheckpoint,reviewAssetLinks,reviewMissingModelLinks}`、
   `paleo::area_projection::{assignSurveyTimeAxis,prepareItem,applyItem}` 与
   `applyAreaSourceChangeBatch`。生产 caller 全部在 catalog 内（其余命中均为
   测试），不撞 workflow/mapping/ui/app/io 避让；该链直接编排批2已 Result 化
   的 entity/asset/version/link 写链，并存在真实的文案控制流
   `*error == "ModelProjectionRebuildRequired"`。
2. publication receipt 存储子链：也内聚，但主要是 sqlite plumbing，与已迁移
   写/删/登记链的语义衔接弱。留后续独立批。
3. external source verification：错误分类要区分取消、IO、哈希与 DS quick
   fingerprint，设计面更宽。留后续。
4. framework/timedepth/facies/subinterval/projectdata 等 services 面：公开生产
   caller 多在 workflow/ui，若只加 Result 不迁 caller 就不能收缩 baseline；
   本批避让这些现场。排除。
5. catalog 写/删 legacy shim：workflow/ui/io 仍有 caller，本批不退役。

刻意不做：

- 不迁 `registerAreaSources` / `registerAreaSourcesWithStats` 公开 legacy
  message-only 面（io/workflow 还有生产 caller）；
- 不迁 bootstrap 全量扫描写链、`BatchSave`/`endBatch`、CatalogStore、
  publication、io/services timedepth/petrophys；
- 不碰 workflow/mapping/ui/app/io 在制现场，不碰
  `workflow/inversionworkflow*`、`workflow/petrophysbatch.cpp`；
- 不改 checkpoint 回滚、链接复核、after-image 应用顺序或用户可见 message；
- 不新增自动重试/补偿。`rebuild_required` 只把既有 bootstrap fallback 从
  message 比较改成 code 分支。

## 2. 硬迁移裁决

这组 API 采用**直接替换签名**，不保留 legacy shim：

- `setProjectionCheckpoint(projection,checkpoint)` → `paleo::VoidResult`；
- `reviewAssetLinks(assetId)` → `paleo::VoidResult`；
- `reviewMissingModelLinks(assetId,available)` → `paleo::VoidResult`；
- `assignSurveyTimeAxis/prepareItem/applyItem` → `paleo::VoidResult`；
- `applyAreaSourceChangeBatch` → `paleo::VoidResult`。

理由：这些是年轻的 projection-internal 接缝，生产调用面经全仓 grep 只在
catalog 内；保留 shim 会让 baseline 点数不下降，违背本批唯一目标。测试随迁，
`applyJournal` 的 checkpoint replay 也直接消费 Result（applyJournal 自身仍是
legacy bool+error，不在本批边界内）。

`registerAreaSources*` 外壳仍是 legacy message-only：它只把
`applied.message()` 翻译给旧 caller；恢复策略分支消费
`area_projection_rebuild_required` code。该外壳不是新的分类机制，新消费方不得
复制它的 message 分支。

## 3. 错误契约裁决

### 3.1 catalog projection maintenance mutator

`setProjectionCheckpoint` 沿用 catalog 写链既有码：

- 写门/未打开：`catalog_write_rejected` / `catalog_not_open`；
- checkpoint 形状非法：`catalog_invalid_argument`；
- 同 store/generation 序列回退：`catalog_conflict`；
- save 失败：`catalog_save_failed` 或 locked read-only 时的
  `catalog_write_rejected`（与批2写链口径一致）。

context 携带 `operation=setProjectionCheckpoint`、`projection`、`storeId`、
`generation`、`sequence`。`reviewAssetLinks` / `reviewMissingModelLinks` 委托
`updateLinkResult` 失败时保留底层 code/message，但按批2委托规则把
`operation` 改写为调用方实际操作，并补 `assetId`、`index`。

### 3.2 area-source 增量投影码

新增并登记四个 `internal` 宽分类：

| code | 语义 |
|---|---|
| `area_projection_invalid_argument` | 增量水位、after-image/schema/time-unit/对象归属等输入形错误 |
| `area_projection_rebuild_required` | checkpoint store/generation 漂移或 after-image 明确要求全量重建；调用方可以走 bootstrap 恢复 |
| `area_projection_budget_exceeded` | 单个 after-image 元数据卡片超过 8 MiB 预算 |
| `area_projection_unsupported` | staging/非持久目录事务不支持增量投影提交 |

catalog 写失败透传原 code/context，不包装成投影码；`operation` 仍表示实际
失败的 catalog 写操作。`BatchSave::flush` 尚未作为通用批次边界 Result 化；
`applyAreaSourceChangeBatch` 最外层提交失败在本接缝如实归为既有
`catalog_save_failed`，`operation=applyAreaSourceChangeBatch`。这不定义通用
batch commit Result 契约，也不新增补偿语义。

`docs/ERROR_CODES.md` 通用 context 键补登 `projection`、`storeId`、`generation`、
`sequence`、`objectId`、`sourceId`、`itemKind`、`timeUnit`；码表新增 area-source
边界节。

## 4. 实施形态

实际 diff 的 catalog 面：

- `datacatalog.h/.cpp/datacatalog_projection.cpp`：三个 projection maintenance
  mutator Result 化；journal replay 消费 Result；
- `areasource_delta_internal.h/_apply.cpp/delta.cpp`：after-image prepare/apply、
  time-axis 换算与整批 replay Result 化；catalog 写失败透传；
- `areasourceprojection.h/.cpp`：`applyAreaSourceChangeBatch` Result 化；
  bootstrap legacy 外壳只在出口翻译 message；
- `tests/tst_area_source_delta.cpp` / `tests/tst_project_query.cpp`：调用点随迁，
  并新增结构化分类钉点；
- `tools/check_catalog_writes.py`：把三个 projection maintenance mutator 登入
  DataCatalog 写面对账表——它们落盘/记 journal，不能因名字不带 `Result` 而漏出
  写面闸；
- `tools/error-api-baseline.txt`：按实测下调三行；
- `tools/file-budget-baseline.txt`：重写后 `areasource_delta_apply.cpp` 唯一
  >180 字符行回到阈值内，按 strict 可收缩纪律删 `long:1`；
- `docs/ERROR_CODES.md` 与本 ledger。

## 5. baseline 收缩实数

`python tools/check_error_api.py` 实测迁移后：

- `src/catalog/datacatalog.h`：37 → 34；
- `src/catalog/areasourceprojection.h`：4 → 3；
- `src/catalog/areasource_delta_internal.h`：4 → 1（剩余 1 点是本批刻意保留的
  bootstrap/readBatch legacy 内缝）；
- 总计：**295 文件 / 1108 点 → 295 文件 / 1101 点**；
  catalog 层 **12 文件 / 83 点 → 12 文件 / 76 点**。

没有文件清零，因此不删 error-api 行，只下调计数。`error_api --strict` 最终绿，
新增文件 0、超冻结 0、可收紧 0、可收缩 0。

## 6. 2026-12-16 重基与裁剪裁定

原 `codex/issue-982-batch8` 还带有两组 VDB rebase 门禁修复：当时 #1244/#1245/#1246
连续引入 baseline 外 legacy 点，分支为保持 error-api strict 绿色而同步硬迁移。
这些修复已经由 `#1309` 以 master 接受的形态落在当前 `origin/master`：VDB 离线
编解码、上传预览/出站写入和传输记录边界现在使用 `paleo::Result<T>` /
`paleo::VoidResult`，不是原分支的 `VdbError + out 参数` 方案。

因此本接续批**刻意只重放 catalog/area-source slice**：

- 不复活原分支新增的 `VdbErrorKind::Conversion` 枚举或 `VdbError` out-param
  API；这些差异不是本 PR 的未合并价值，而是已被 #1309 取代的并行实现；
- 不把 VDB 测试迁移、翻译变更或 `module-sources.json` 修复带入本批；
- catalog 触及文件自原批基点 `223d9909` 到当前 `3528f4e9` 没有上游改动，
  代码主体可直接重放；
- 唯一人工合并点是 `docs/ERROR_CODES.md`：保留 master 已登记的 VDB context
  键，同时补登 area-source 投影 context 键与边界节；
- 原分支 ledger 中关于 VDB rebase 门禁修复的长篇记录不纳入本 PR；它不是
  本 diff 的交付内容。此处只保留本段裁剪裁定，避免 PR 范围失真。

重基后 error-api 总计仍为 **295 文件 / 1101 点**：VDB 面不贡献本批 baseline
收缩，面积收缩全部来自 area-source/catalog projection 链。

## 7. 测试钉点

`tst_area_source_delta.cpp`：

- 既有 replay/bootstrap/rollback 用例全部改消费 `applyAreaSourceChangeBatch`
  与 `setProjectionCheckpoint` 的 `VoidResult`；
- 新增 `applyBatchKeepsStructuredFailureClassification`：
  - 空增量/非法水位 → `area_projection_invalid_argument`，并钉住
    `operation/applyAreaSourceChangeBatch`、`projection/area-sources`、`sequence`；
  - checkpoint generation 漂移 → `area_projection_rebuild_required`，message 保持
    `ModelProjectionRebuildRequired` 兼容，context 钉住 store/generation；
  - 超 8 MiB source after-image → `area_projection_budget_exceeded`，context 钉住
    `operation=prepareItem` 与 `itemKind=source`；
  - staging catalog 提交增量 → `area_projection_unsupported`；
  - 未识别 time unit → `area_projection_invalid_argument`，context 钉住
    `operation=assignSurveyTimeAxis` 与原样 `timeUnit`；
  - 未打开 catalog 中应用 well after-image → 底层 `catalog_not_open` 透传，
    `operation=addEntity`，证明不包装成投影宽码；
- `checkpointParticipatesInStagingAndBatchRollback` 继续钉批次回滚/staging
  journal replay，并新增：
  - 水位回退 → `catalog_conflict`；
  - 空 projection key → `catalog_invalid_argument`。

`tst_project_query.cpp` 的 checkpoint 写入调用随迁到 Result。

## 8. 本地验证（Windows / MSVC / vendored OSGeo4W；不等待 CI）

环境：Windows / MSVC 19.38.33130 / CMake 3.29.3 / Ninja，`win-dev`
RelWithDebInfo；QGIS/OSGeo4W 显式指向主仓已校验前缀
`C:\Users\wangj.KEVIN\projects\paleo_workstation\vendor\osgeo4w`。
worktree 内已初始化 `vendor/Data_service`、`vendor/vdb-simulator`，并准备
`vendor/onnxruntime`、`vendor/ranuts-document`；configure 输出
`office-editor: <build>/office-editor 已就绪`。构建/测试并行度使用统一预设上限
`-j8`；Windows 两项受影响测试由 ctest 串行执行。

本机 `ccache 4.14.4` 在 MSVC launcher 位置尚未进入项目编译前即以
`std::filesystem::filesystem_error: Cannot convert character sequence` 崩溃。
按 BUILDING.md 的既定逃生口，先执行一次同 preset configure 并显式置空
`CMAKE_C_COMPILER_LAUNCHER` / `CMAKE_CXX_COMPILER_LAUNCHER`，后续仍统一走
`scripts/build.ps1` 与 `.build/win-dev`；这只是本机编译缓存禁用，不是产品改动。

实际执行与结果：

1. 构建与受影响测试（最终代码状态）：

   ```powershell
   pwsh -File scripts/build.ps1 `
     -QgisPrefix 'C:\Users\wangj.KEVIN\projects\paleo_workstation\vendor\osgeo4w' `
     -Targets 'tst_area_source_delta,tst_project_query' `
     -Test -CTestArgs '-R tst_area_source_delta|tst_project_query'
   ```

   通过。首次全量 targeted 构建完成 299/299；`timeUnit` 原样 context 细节修正后
   增量重建 catalog/store 与两个测试目标并完成链接。最终 ctest：
   `tst_area_source_delta` 通过（8.22s），`tst_project_query` 通过（10.87s），
   **2/2 passed，0 failed**。

2. 错误契约/规模/写面闸门：

   ```bash
   python tools/check_error_api.py --strict
   python tools/check_file_budget.py --strict
   python tools/check_catalog_writes.py
   ```

   全部通过。error-api 实测 **295 文件 / 1101 点**，baseline 同为
   295/1101，新增文件 0、超冻结 0、可收紧 0、可收缩 0；file-budget 321 项
   无新增/超冻结/可收缩；catalog 写面对账无漏网直接写。

3. 分层、QGIS 散布与构建归属闸门：

   ```bash
   python tools/check_layering.py --strict
   python tools/check_layering.py --symbol-audit
   python tools/check_layering.py --qgs-audit --strict
   python tools/check_layering.py --link-audit
   python tools/check_layering.py --transitive \
     --qgis-include 'C:\Users\wangj.KEVIN\projects\paleo_workstation\vendor\osgeo4w\apps\qgis\include'
   python tools/check_qgis_spread.py --strict
   python tools/check_ui_target_sources.py
   python tools/check_test_link_policy.py
   ```

   全部通过。分层无违规；qgs-audit 131/131 无新增/可收缩；qgis-spread
   168/168 无新增/可收缩；link-audit 无环且跨模块 include 均有显式链接边；
   transitive 显式 QGIS 头目录下功能层 QtWidgets 黄牌 0；G1/G2 相对
   `origin/master` 新增 ui 源 0、新增测试 0、无新增重链。

4. 文档/i18n/C++ 主线与补丁 hygiene：

   ```bash
   python tools/check_docs_drift.py
   python tools/check_i18n.py
   cmake -DCPP_MAINLINE_SOURCE_DIR=. -P cmake/verify-cpp-mainline.cmake
   git diff --check origin/master
   ```

   全部通过。

未覆盖：未跑全量无标签 `ctest -LE 'core|perf'`（当前树 745 项，超出本
catalog-only slice 的必要验证闭包）；未跑 Linux 车道；未做 UI 手工 QA。ccache
崩溃是本机 launcher 环境问题，已在验证中绕过并如实记录；不构成对本 diff 的
编译/测试失败证据。

## 9. 下一接续点

1. publication receipt / CatalogStore 内聚持久链子链可作为下一候选，但需先盘点
   sqlite 错误分类是否复用 `catalog_save_failed` 宽码。
2. external source verification 读链需先设计取消/IO/哈希/DS fingerprint 的宽
   分类，再迁 Result。
3. bootstrap 全量扫描与 `BatchSave::flush/endBatch` 仍是最相邻的 legacy 写边界；
   若迁移 batch commit，必须先定义部分写入/回滚与嵌套批次语义，不得只改签名。
4. `registerAreaSources*` legacy 外壳要等 io/workflow caller 所属功能批迁移后
   再退役；不得在本批强拆。
5. error-api 其余大面仍在 workflow/io/qgis/services；继续按功能缝小批收缩，
   不做一次性翻烧饼。

## 10. 未覆盖与风险

- `prepareItem` 的预算错误不带 batch sequence（该函数本身无 sequence 参数）；
  context 键表登记的是典型键，不承诺每个错误全量携带。
- catalog 写失败透传时 context 保持底层写操作事实，不额外注入 outer item 事实；
  若未来需要 cause chain，应先登记通用键，不得拼接 message。
- `rebuild_required` 分支现在只看 code，不再受 legacy `error` 出参是否为
  nullptr 影响；这让恢复策略与诊断通道解耦，是结构化迁移的预期修正。
- `readBatch` 与 `registerAreaSources*` 外壳仍是 legacy message-only 接缝；
  本批只把批内 replay 的恢复分支迁到 code，不宣称 area-source 全链路完成
  Result 化。
- 未跑全量无标签 `ctest -LE 'core|perf'`；按批2/5/6 同口径跑受影响测试闭包
  与指定源码闸门。详细未覆盖项见 §8 最终记录。
