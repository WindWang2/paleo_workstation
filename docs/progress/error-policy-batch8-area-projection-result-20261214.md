# area-source 增量投影链 Result 化与 error-api 基线首批收缩（#982 第八批）

日期：2026-12-14。开工基线：master/origin-master `9bef7ce2`（批7 error-api
初冻闸已落）；开 PR 前 `git fetch origin && git rebase origin/master` 到
`da95fd4f`（#1244/#1245/#1266/#1267/#1268 已落）。工作分支：`codex/issue-982-batch8`。
上一批：批7 `docs/progress/error-policy-batch7-error-api-baseline-20261214.md`
冻结了生产头文件 legacy `QString* error` 面（295 文件 / 1108 点位）并要求后续
迁移批同批收缩基线。设计笔记先存于 `build/design-notes.md`，本 ledger 为最终
裁定与验证记录。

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

## 6. rebase 带出的上游新增点处置

本批在并行上游连续两次撞到批7初冻闸，均按「优先修代码，不补登基线换绿」
处理，并独立成 rebase 门禁修复提交：

1. rebase 到 `07563150` 后，#1244 新引入的
   `validateVdbConnectionSettings(..., QString *error)` 被判为 baseline 外新增。
   该 API 生产 caller 只有 `vdbgateway.cpp`，且上游已经定义
   `VdbError/VdbErrorKind::Configuration` 结构化错误类型；因此把校验函数改为
   返回 `VdbError`，网关原样透传 kind/message，测试钉住 Configuration 分类。
2. 继续 rebase 到 `da95fd4f` 后，#1245 的下载闭环又带入 5 个 baseline 外
   legacy 点：`io/vdbwellrecords.h` 的坐标转换重载、`services/vdbgateway.h`
   的离线 `decode/encode`、`services/vdbtransferstore.h::open` 与
   `workflow/vdbexchangeworkflow.h::decodeRecords`。四处都在同一 VDB 功能
   闭合面内，且调用面仍很小；本批一并硬迁移为 `VdbError`，不保留 shim。

#1245 修复的类型边界如下：

- `VdbGateway::{decode,encode}` 返回结构化结果；`message` 继续逐字保留
  编解码器/网关的稳定规则代号（如 `VdbMissingField`、`VdbUnknownField`、
  `VdbRecordBudget`、`VdbOutputPublishFailed`），但消费方不再靠解析 message
  分类。kind 映射为宽分类：未知数据集/未知字段是 `InvalidInput`，预算超限是
  `Limit`，文件读写/发布失败是 `LocalFile`，其余标准档案内容或格式失败是
  `Conversion`。
- 上游原有 `VdbErrorKind` 只有平台传输/配置/文件/预算等类别，下载闭环实际已有
  `"Conversion"` errorType 却没有对应枚举。为避免把离线编解码错误误报成平台
  contract，本修复补 `VdbErrorKind::Conversion`，同步接入
  `vdbErrorTypeName`、界面错误文案和翻译目录。
- `vdbrecords::wellHeadTable` 坐标转换重载返回 `VdbError`；缺来源坐标系或投影
  转换失败是 `Conversion`，空输出指针是 `InvalidInput`，失败时 out 仍保持不动。
- `VdbTransferStore::open` 返回 `VdbError`：pending writes 未能落盘是
  `LocalFile`，无打开 catalog 是 `InvalidInput`，sidecar 路径不可解是
  `Configuration`；损坏记录文件仍按既有契约当空表打开并留警告，不改成硬失败。
- `VdbExchangeWorkflow::decodeRecords` 虚拟缝返回 `VdbError`；下载编排消费
  kind 写 transfer `errorType`，空记录且网关未给原因时仍回落到既有
  「没有可转换的记录」文案。
- 同一文件的 `applySettings` completion 另有一个 #1245 带入的无标签
  `signal_ownership` 红灯：所有者经守卫指针发自信号是闸门书面认可的
  惯例，但变量名必须是 `guard`/`self` 才能机械识别。本次只把该局部守卫
  变量改为 `guard`，发射对象、线程与行为不变；不新增 notify 方法，也不把
  该修复混入 error-api 点位计数。

这不是 area-source 选件扩张，不登记新的 `paleo::Result` 码字符串，也不把
VDB 全链路纳入本批；它只是让批7闸门在最新 master 上恢复可验收绿色。修复后
error-api 总计回到 **295 文件 / 1101 点**（与 baseline 相同），新增文件、
超冻结、可收紧、可收缩均为 0。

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

VDB rebase 门禁修复的钉点：

- `tst_vdbsettings`：成功为 `VdbErrorKind::None`，配置失败为
  `VdbErrorKind::Configuration` 且 message 非空；
- `tst_vdbgateway_contract`：标准 JSON 往返仍读回原值，并钉住缺必填字段
  `Conversion`、未知字段/无标准档案 `InvalidInput`、空档案预算 `Limit`、
  目标已存在 `LocalFile`；失败仍不留目标文件、decode 失败不动调用方数据；
- `tst_vdbwellrecords`：坐标换算成功/逐行来源 fallback 不变，缺来源 CRS 与
  非法 CRS 都是 `Conversion`，失败输出保持 sentinel；
- `tst_vdbtransferstore`：pending writes 阻断换工程时钉住 `LocalFile` 且记录
  不丢；其余损坏文件/归位/flush 语义不变；
- `tst_vdbexchangeworkflow*`、`tst_vdbpanelwiring` 作为下载编排与面板接线
  回归闭包；`gatewayErrorsKeepTheirKinds` 增补 decode 行，钉住
  `VdbErrorKind::InvalidInput` 逐类写入 transfer `errorType`，
  `tst_vdbpanel` 钉住 `Conversion` 本地化文案非空且类别可分。

## 8. 本地验证（Windows / MSVC / vendored OSGeo4W；不等待 CI）

> 本节在最终构建/测试完成后补全；当前保留为验证记录占位。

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
- 未跑全量无标签 `ctest -LE 'core|perf'`；按批2/5/6 同口径跑受影响测试闭包
  与指定源码闸门。详细未覆盖项见 §8 最终记录。
