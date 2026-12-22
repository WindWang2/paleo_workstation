# ERROR_CODES — 结构化错误码登记表

本表是 `paleo::Result<T>` 错误契约的唯一登记真源。它登记**码字符串**、
语义、稳定性等级与典型 context 键；不登记用户文案。`message` 面向人，
可随 i18n/文案修复变化；`code` 与已承诺的 context 键面向流程分支和测试，
不得静默改义。

## 治理规则

1. **码即 API**：新增码必须先登记；改码、改义、删除码等同破坏 API。
2. **命名**：小写 snake_case，优先 `<域>_<宽分类>`。不要把动态事实
   （id、路径、行号、异常文本）编码进码；这些进 `context`。
3. **稳定性等级**：
   - `internal`：进程内流程分类/测试契约。可以改，但必须同批修改全部
     生产消费方与测试，并在 PR 中点名。
   - `contract`：跨进程、持久化、外部插件或用户脚本可见契约。禁改义；
     需要演进时新增码或新增 context 键，旧键保留。
4. **context 键**：只放结构化事实，不放 message 片段。键一旦登记并被
   消费即按同级稳定性对待；可以补充新键，不能复用旧键表达另一含义。
5. **宽分类优先**：先用 `*_invalid_argument` / `*_not_found` /
   `*_conflict` / `*_save_failed` 等可行动分类，细分事实放 context。
   只有当消费方需要不同恢复策略时，才拆出更细的码。
6. 本表当前是 #982 迁移期的种子登记（覆盖 depth 示范边界、catalog
   写链、petrophys 产物登记透传、mapping polygonize 组件、VDB 数据交换与
   area-source 增量投影边界）。projectquery/python/onnx/AI 等既有码制飞地
   尚未全量收录；后续触碰这些边界时必须同步补登，不得新增未登记码。
7. **防回升**：`tools/error-api-baseline.txt` 冻结生产头文件中的 legacy
   `QString *error` 文案出参签名点位。新 API 不得新增该通道；迁移存量后
   必须同批下调/删除基线行。扫描口径与纪律见
   `docs/progress/error-policy-batch7-error-api-baseline-20261214.md`。

## 通用 context 键

| 键 | 类型/取值 | 含义 |
|---|---|---|
| `operation` | string | 发生错误的稳定操作名。catalog 写链使用公有操作名：`addEntity`、`updateEntity`、`addAsset`、`renameAsset`、`addVersion`、`addLink`、`updateLink`、`updateVersionExtra`（单键与 map 重载共用）、`updateAssetExtra`、`removeAsset`、`removeAssets`、`removeStaleVersions`；catalog 投影维护写缝使用 `setProjectionCheckpoint`、`reviewAssetLinks`、`reviewMissingModelLinks`。area-source 增量投影自身的输入/水位错误使用投影操作名（见下文）。 |
| `entityId` / `assetId` / `versionId` | string | 相关对象 id；无对象或输入为空时也如实携带输入值（可能为空）。 |
| `assetIds` / `versionIds` | string list | 批量删除输入原样随行的 id 列表；具体阻断对象仍用单数 id 键。 |
| `key` | string | extra 字典键（或批量输入中首个非法/冲突键）。 |
| `index` | int | 链接/列表行号。 |
| `role` / `entityType` | string | 链接角色或实体类型输入。 |
| `rejection` | string enum | 写门拒绝原因：`off_owner_thread`（非 catalog 属主线程）、`purge_in_progress`（文件回收 lease 持有中）、`locked_read_only`（实例因工程写锁降级为只读）。 |
| `fileName` / `stage` / `path` / `pathSegment` | string | 路径校验相关输入或非法段。 |
| `existingVersionId` | string | 与同资产同版本号冲突的既有版本 id。 |
| `mapResultToken` | string | 引用待删版本的已存图版结果 token（当前形态为 `horizon/version`；首个阻断引用）。 |
| `childVersionId` | string | 仍以待删版本为父级的 retained 版本 id（首个阻断引用）。 |
| `referencingAssetId` | string | 资产删除中被外部派生资产阻断时，该派生资产 id。 |
| `field` / `well` / `typeCode` / `rule` | string | VDB 边界的输入字段、井名、数据集代码与编解码器稳定规则代号；规则参数不进入 `rule`。 |
| `projection` | string | 投影名；area-source 链固定为 `area-sources`（checkpoint 自身测试/其他投影可如实不同）。 |
| `storeId` / `generation` | string | 工区模型增量日志的存储/代际身份。 |
| `sequence` | int64 | 模型日志或 checkpoint 序列号。 |
| `objectId` / `sourceId` | int64 | 模型增量日志中的对象/来源标识（sourceId 可为 0 表示未单独给出）。 |
| `itemKind` | string | 模型增量 after-image 条目类型（如 `source`、`well`）。 |
| `timeUnit` | string | 输入声明的时间单位原样值。 |
| `errorKey` | string | QGIS 封装层返回的业务分流键（如栅格对比失败原因键）；它不是展示文案，调用方分支只读该键，不解析 message。 |

## catalog 写链（#982 批2/批4；全部 `internal`）

适用接口：`DataCatalog::{add,update}EntityResult`、`addAssetResult`、
`renameAssetResult`、`addVersionResult`、`addLinkResult`、`updateLinkResult`、
`updateVersionExtraResult`（两个重载）、`updateAssetExtraResult`、
`removeAssetResult`、`removeAssetsResult`、`removeStaleVersionsResult`。

| code | 语义 | 典型 context 键 | 引入 |
|---|---|---|---|
| `catalog_write_rejected` | 写入被前置写门或 save 点只读态拒绝，未产生可观察写入：跨线程调用、文件回收 lease 持有中，或实例因写锁降级只读。调用方可按 `rejection` 决定重试/回属主线程/等待锁 owner。 | `operation`、`rejection`、操作相关 id | #982 批2 |
| `catalog_not_open` | catalog 尚未打开；也作为外层边界（depth、petrophys 登记）对「无 catalog 可用」的共享前置态码。 | `operation`（catalog 写链）；depth 边界为 `versionId`、`inputStatus`；petrophys 登记边界为 `wellId` | #982 批1/批2 |
| `catalog_invalid_argument` | 输入形错误或自相矛盾：空 id/key、key 含审计保留分隔符 `#`、非法路径段、空显示名、链接行号越界/角色为空、未决链接却带实体或主关联、治理删除空选择等输入矛盾。 | `operation` 加 offending 事实（如 `key`、`fileName`、`stage`、`pathSegment`、`index`） | #982 批2/批4 |
| `catalog_not_found` | 输入引用不存在：未知 entity/asset/version，或资产没有当前版本。 | `operation`、`entityId`/`assetId`/`versionId` | #982 批2/批4 |
| `catalog_conflict` | 当前持久状态与请求冲突：重复 entity/asset/version id、同资产重复版本号、实体类型不匹配、链接行资产身份已变化、frozen provenance extra 禁止就地修改；删除族中还包括待删版本仍被图版结果/retained 后代引用、资产版本被外部派生资产引用、目标版本不是 stale DERIVED。 | `operation`、相关 id、`key`、`existingVersionId`、`mapResultToken`、`childVersionId`、`referencingAssetId` | #982 批2/批4 |
| `catalog_unsupported` | catalog 当前形态不支持该 mutator：staging 副本拒绝无 journal op 的 `renameAsset` 与删除族 mutator。 | `operation`、`assetId`/`assetIds`/`versionIds` | #982 批2/批4 |
| `catalog_save_failed` | 校验已通过、内存变更已尝试，但原子 save/commit 失败；`message` 保留底层 save 原因。这些写接口的失败契约是内存回滚、盘上不落半事务。 | `operation`、操作相关 id | #982 批2 |

### catalog 写链迁移说明

旧 `bool + QString* error` API 仍保留为薄 shim：失败时只翻译 `message`，
不承诺把 code/context 序列化进旧出参。消费方若需要分支恢复策略，应迁到
`*Result` API 并测试钉住上表码，不得解析 `message`。

批次边界口径不变：`BatchSave`/`beginBatch` 挂起期间，单个 mutator 的
`save()` 只登记脏集，`*Result` 成功表示「已被批次接受」，不表示事务已
持久化；最外层 `endBatch()`/`flush()` 的提交结果仍在批次边界返回（该边界
的 Result 化不在 #982 批2/批4 范围）。

批4 只把删除族 catalog 接缝 Result 化：`removeAssetResult` 的失败统一把
`operation` 改写为调用方实际使用的 `removeAsset`，且不暴露委托实现合成的
`assetIds`（委托 `removeAssets` 是实现细节）；批量/治理接口分别使用
`removeAssets` 与 `removeStaleVersions`。
生产调用方本批不迁移——只在消费方需要按码恢复时采用 Result，不得把
code/context 取出后又丢弃回 message-only 控制流。

## area-source 增量投影边界（#982 批8；全部 `internal`）

适用接口：`DataCatalog::{setProjectionCheckpoint,reviewAssetLinks,reviewMissingModelLinks}`、
`paleo::area_projection::{assignSurveyTimeAxis,prepareItem,applyItem}` 与
`applyAreaSourceChangeBatch`。这些接缝的生产调用面全部在 catalog 内；批8直接
把 legacy `bool + QString* error` 签名替换为 `paleo::VoidResult`，不留 shim。

投影维护 mutator 沿用 catalog 写链既有码。`setProjectionCheckpoint` 的
checkpoint 形状错误是 `catalog_invalid_argument`，同 store/generation 的序列
回退是 `catalog_conflict`；`review*` 委托 `updateLinkResult` 失败时保留底层
code/message，但把 `operation` 改写为调用方实际使用的
`reviewAssetLinks` / `reviewMissingModelLinks`，并携带 `assetId`、`index`。

增量投影自身新增的宽分类：

| code | 语义 | 典型 context 键 | 引入 |
|---|---|---|---|
| `area_projection_invalid_argument` | 增量水位、after-image/schema/time-unit/对象归属等输入形错误；不是模型代际漂移。 | `operation`、`projection`、`itemKind`、`sequence`、`timeUnit` | #982 批8 |
| `area_projection_rebuild_required` | checkpoint store/generation 与当前模型漂移，或 after-image 明确要求全量重建。调用方可以走 bootstrap 恢复；不得再比较 message 中的旧 `ModelProjectionRebuildRequired` 文案。 | `operation`、`projection`、`storeId`、`generation`、`sequence`、`itemKind` | #982 批8 |
| `area_projection_budget_exceeded` | 单个 after-image 元数据卡片超过 8 MiB 预算。 | `operation`、`projection`、`itemKind`、`sequence` | #982 批8 |
| `area_projection_unsupported` | staging/非持久目录事务不支持增量投影提交。 | `operation`、`projection`、`storeId`、`generation`、`sequence` | #982 批8 |

catalog 写失败仍按批2透传：add/update entity、asset、version、link 与
projection maintenance mutator 的 `code/context` 不被包装成投影码，`operation`
仍表示实际失败的写操作。`BatchSave::flush` 尚未作为通用批次边界 Result 化；
`applyAreaSourceChangeBatch` 最外层提交失败在该接缝如实归为既有
`catalog_save_failed`，`operation=applyAreaSourceChangeBatch`。这不定义通用
batch commit Result 契约，也不新增自动重试/补偿语义。

`registerAreaSources` / `registerAreaSourcesWithStats` 仍是 legacy message-only
外壳（io/workflow 还有生产 caller）。批8只把内部增量 replay 改成 Result：外壳
识别 `area_projection_rebuild_required` 后走既有 bootstrap fallback，其它失败只
翻译 `message`。该外壳不是分类机制；新消费方不得复制其 message 分支。

## petrophys 产物登记边界（#982 批5；全部 `internal`）

适用接口：`paleo::petrophys::PetroPhysTaskService::registerComputedCurveAssetResult`。
本边界**不新增错误码**。catalog 写失败透传
`DataCatalog::{addAsset,addVersion,addLink}Result` 的原始 code 与 context：
`operation` 仍表示实际失败的 catalog 写操作（`addAsset` / `addVersion` /
`addLink`），不改写为服务操作名；`assetId`、`versionId`、链接事实与
`rejection` 等键按 catalog 写链表随行。边界额外补一个服务输入事实：

| context 键 | 类型/取值 | 含义 |
|---|---|---|
| `wellId` | string | 请求登记的井实体 id 输入（即使底层链接因未决而尚无 `entityId`）。 |

`catalog == nullptr` 是调用方前置错误；新 Result 面返回既有共享码
`catalog_not_open`，此时 `operation=registerComputedCurveAsset` 并携带
`wellId`。旧 `registerComputedCurveAsset(..., QString *error)` 仍是薄 shim，
只翻译 message。message 中的 `addAsset: ` / `addVersion: ` / `addLink: `
前缀只为旧文案兼容保留，不是分类机制；恢复分支必须读 code/context。

登记语义不变：asset/version/link 仍是三步编排，不是单个 BatchSave 事务；
本批只暴露失败位置与结构化事实，不擅自改变部分登记/重试语义。

批6 起，`startBatch` 的 workflow 终态登记 caller 直接消费上述 Result API。
登记失败时 `BatchResult::wells[]` 的用户可见 `error` 仍保持 legacy 汇总文案，
同时把失败 `code`/`context` 原样复制到 `WellResult::errorCode` 与
`WellResult::errorContext`；空 `errorCode` 表示失败仍来自尚未结构化的
解析/计算/产物写 legacy 通道。该出口不新增错误码、不改写 `operation`，也不
定义自动重试或补偿策略；消费方如需恢复，必须按 `catalog_write_rejected` 的
`rejection` 等结构化字段分支，不得解析展示文案。

## mapping polygonize 组件边界（#978 批6；全部 `internal`）

适用接口：`MappingPolygonizeService::{preparePolygonize,commitPolygonize,polygonize,startPolygonize}`
及其 `Hooks::{ready,rasterSnapshot,ensureInputVersion,record}`。该组件是
workflow 内部编排边界；`MappingWorkbench` 的既有 public `QString *error`
 façade 仍只在 adapter 中翻译 `message`，不消费 code/context 做展示分支。

| code | 语义 | 典型 context 键 | 引入 |
|---|---|---|---|
| `mapping_polygonize_invalid_argument` | 输入图层或来源版本按当前地质语义不可转面：非 raster、连续单因素未先分相、解释性制图工作场。 | `operation`、`stage`、`layerId`、`horizon`、`versionId`、`sourceKind`、`valueSource` | #978 批6 |
| `mapping_polygonize_unavailable` | 组件 hooks 未绑定、任务执行器缺失或调用形态不合法（如空 job 出参）。 | `operation`、`stage`、`layerId` | #978 批6 |
| `mapping_polygonize_conflict` | 单任务槽忙，或工程 catalog/projectDir/generation 与 prepare 快照不一致而拒绝把旧结果提交到新工程。 | `operation`、`stage`、`layerId`、`horizon` | #978 批6 |
| `mapping_polygonize_io_failed` | staging 目录等本地 IO 前置失败。 | `operation`、`stage`、`layerId`、`horizon`、`path` | #978 批6 |
| `mapping_polygonize_failed` | 宿主能力 hook、worker compute、成果登记或任务启动失败；宿主 legacy 错误文案随行，细分位置用 `stage` 表示。 | `operation`、`stage`（`ready` / `raster_snapshot` / `ensure_input_version` / `compute` / `record` / `start`）、`layerId`、`horizon` | #978 批6 |

无工程上下文沿用已登记的共享前置码 `catalog_not_open`；此时
`operation=preparePolygonize` 并携带 `layerId`。compute 的 Qgs/算法失败仍先写入
`PolygonizeJob::error`（legacy worker 通道），组件只在把它交还调用方时包装为
`mapping_polygonize_failed`；本批不把 processing/map-algebra 内部错误另造码。

## VDB 数据交换边界（#982 VDB 回归修复；全部 `internal`）

适用接口：`vdbrecords::wellHeadTable`（坐标换算重载）、`VdbGateway::{decode,encode}`、
`validateVdbConnectionSettings`、`VdbTransferStore::open`、
`VdbExchangeWorkflow::{listUploadable,previewUpload,decodeRecords,writeOutbound}`。
这些接口直接返回 `paleo::Result`；错误文案随行仅用于展示，恢复分支读 code/context。

| code | 语义 | 典型 context 键 | 引入 |
|---|---|---|---|
| `vdb_invalid_configuration` | 连接设置不能用于建连接：软件身份、端口、限额、URL、明文 HTTP 开关或证书路径不合约束。 | `operation`、`field` | #982 VDB 回归修复 |
| `vdb_invalid_argument` | 调用输入或数据集类型在当前接口不成立（如空输出、不支持的上传数据集）。 | `operation`、`path` | #982 VDB 回归修复 |
| `vdb_project_not_open` | 上传/传输记录操作需要已打开工程与可用传输存储，但当前没有。 | `operation` | #982 VDB 回归修复 |
| `vdb_not_found` | 指定传输记录没有可继续的上传项。 | `operation` | #982 VDB 回归修复 |
| `vdb_unavailable` | 工程内容或适配结果不足，当前不能生成出站/预览数据（如缺层底、无记录）。 | `operation` | #982 VDB 回归修复 |
| `vdb_transform_failed` | 井位表坐标来源缺失或坐标换算失败。 | `operation`、`well` | #982 VDB 回归修复 |
| `vdb_codec_failed` | 标准 JSON 档案编码/解码失败；底层规则代号放 `rule`（如 `VdbMissingField`），规则参数留在 message，不拆成动态码。 | `operation`、`typeCode`、`path`、`rule` | #982 VDB 回归修复 |
| `vdb_io_failed` | 出站文件复制、LAS 转换、临时文件或预览文件读写失败。 | `operation`、`path` | #982 VDB 回归修复 |
| `vdb_store_conflict` | 传输记录存储仍有未落盘写入，为避免丢掉旧工程唯一副本而拒绝切换打开目标。 | `operation` | #982 VDB 回归修复 |
| `vdb_store_unavailable` | 传输记录存储无法解析工程 sidecar 路径。 | `operation` | #982 VDB 回归修复 |

`VdbTransferStore::open` 在无可用 catalog 时复用已登记的 `catalog_not_open`，
`operation=open`。VDB 传输平台收发仍使用既有 `VdbErrorKind` 枚举；本表只登记
本次改为 `paleo::Result` 的本地/编排边界。

## depth anchor 示范边界（#982 批1/批3；全部 `internal`）

适用接口：`paleo::WellAttachmentOps::setDepthAnchorResult`。批3 起该边界
直接消费 `DataCatalog::updateVersionExtraResult`：输入解析失败仍使用 depth
域码；catalog 写失败**透传 catalog 写链原始 code/context**（message 随行
底层诊断，仅底层为空时保留 `depth write failed` 兜底），并补
`versionId` 与 `inputStatus` 两个 depth 边界事实（catalog 本来已携带
`operation=updateVersionExtra`、`key=depthMd` 等写操作事实）。因此调用方
可以按 `catalog_write_rejected` 的 `rejection`、`catalog_not_found`、
`catalog_conflict`、`catalog_save_failed` 等分类恢复，不再面对不可行动的
depth 宽包装码。

| code | 语义 | 典型 context 键 | 引入 |
|---|---|---|---|
| `depth_not_finite` | 输入不能解析为有限深度数值。 | `versionId`、`inputStatus` | #982 批1 |
| `depth_non_positive` | 输入是数值但 ≤ 0；测深不接受非正数。 | `versionId`、`inputStatus` | #982 批1 |
| `depth_bad_unit` | 输入带非 m/米 单位后缀；该边界固定米，不换算不猜。 | `versionId`、`inputStatus` | #982 批1 |

批1 曾使用 `depth_write_failed` 包装解析通过后的全部 catalog 写失败；该
internal 码在批3随唯一生产边界迁移退役，当前不再产生。保留此说明仅为
迁移史可查；新消费方不得再等待或分支该码。

`inputStatus` 当前是 `DepthInputStatus` 的 int 值。它是 internal context；
消费方如需展示原因，必须继续走 `WellAttachmentOps::reasonText()`/结构化
status，不得解析 message。

## QGIS 图层 / 约束 / 版面封装边界（#982 批9；全部 `internal`）

适用接口（全部 `src/qgis` 纯签名替换、不留 legacy shim；用户可见 `message` 原样保留
旧 `*error` 文案，`code` 在各自返回分支写死、绝不解析 `message`）：

- 组一：`compositionlayerops`、`constraintdataops`、`workflowlayerops` 原 `bool + QString *error`
  函数改为 `paleo::VoidResult`；`openWellAttributeLayer` 改为 `paleo::Result<QObject*>`。
- 组二：`constraintlayerops`、`factorjobops`、`facieslayerops`、`geostatjobops` 对应函数改为
  `paleo::VoidResult`；`editVectorFeatures` 的 `computeUpdates`/`afterRow` 回调同步改为返回
  `paleo::VoidResult`（参数表内不再带 `QString *error`）；`insertBoundaryLayerParam` 返回
  `paleo::Result<BoundaryLayerCheck>`（`IsPoint`/`Empty`/`Ok` 等业务状态走 `ok`，加载失败走 `error`）。
- 组三：`faciesanalysisops`（`ConsistencyComputeFn` 回调改为返回 `paleo::Result<QVariantMap>`，
  `prepareFaciesConsistencyCompute` 返回 `paleo::Result<ConsistencyComputeFn>`）、
  `mapversionlayerops`、`mappingeditops` 对应函数改为 `paleo::VoidResult` / `paleo::Result<T>`；
  保留枚举多路分流的接口用枚举字段结构化返回，不压扁成单一展示文案。
- 组四：`mappingevidenceops`、`mappingimpactops`、`mappingstyleops`、`mappingjobops` 对应函数；
  `compareVersionRasterLayers` 原 `errorKeyOut` 业务分流键移入 `context["errorKey"]`（`message`
  不再充当 key）；`runFaciesPolygonize` 失败码复用下表相邻章节已登记的 `mapping_polygonize_failed`。
- 组五（协调收口）：`horizonlayoutbatch::applyHorizon` 改为 `paleo::Result<ApplyStatus>`
  （`Ok`/`LayoutGone`/`NoLayers`/`NoMapItems` 走 `ok`，只有版面异常 `catch` 走 `error` 并带
  `layout_snapshot_failed`）；`layoutexport` 的 `QgsLayout*` / `Obj` 版
  `captureLayout`、`saveLayoutTemplate`、`loadLayoutTemplate` 改为 `paleo::VoidResult`，
  `buildHorizonMapLayoutObj` 改为 `paleo::Result<QObject*>`（`layoutexport.h` 其余 7 个冻结
  legacy 点位不动、不补登不改动 `layoutexport.h:7` 基线行）。

context：各失败分支均携带 `operation`（公有函数名，如 `captureLayout`、`readWellPointLayer`），
并在现场已有局部变量时附带 `layerId`、`path` 或 `errorKey`；`message` 只供展示/日志，流程恢复
按本表宽分类码与 `context` 键分支。

| code | 语义 | 典型 context 键 | 引入 |
|---|---|---|---|
| `mapping_invalid_argument` | 图层/几何操作输入或前置条件不成立：空出参、缺图层 id、CRS/坐标单位不符、相代码非整数、输入格式或模式不支持。 | `operation`、`layerId`、`path` | #982 批9 |
| `mapping_layer_unavailable` | 图层服务缺失、图层无法实例化、图层类型不符（非矢量/非面）、画布不可用或图层只读不可编辑。 | `operation`、`layerId` | #982 批9 |
| `mapping_io_failed` | 图层/样本/快照类本地文件或 GeoPackage 读取、写出、复制失败。 | `operation`、`layerId`、`path` | #982 批9 |
| `mapping_edit_failed` | 图层编辑会话启动/提交失败、要素属性或样式写入失败、字段添加或证据修订失败。 | `operation`、`layerId` | #982 批9 |
| `mapping_spatial_query_failed` | 图元属性/空间查询、相面单元提取查询失败。 | `operation`、`layerId` | #982 批9 |
| `constraint_invalid_argument` | 约束/井点输入前置不成立：图层缺失、坐标系非投影米制或不可识别、几何类型不符。 | `operation`、`layerId` | #982 批9 |
| `constraint_io_failed` | 约束矢量快照/图层 GeoPackage 复制、写入失败。 | `operation`、`path` | #982 批9 |
| `constraint_edit_failed` | 约束图层编辑会话开始/提交、会话内要素增删改失败。 | `operation`、`layerId` | #982 批9 |
| `geostat_sample_failed` | 地质统计井样/协变量采样、退化 IDW 计算或输入采样字段缺失失败（非 CRS 前置错误）。 | `operation` | #982 批9 |
| `layout_snapshot_failed` | 版面快照捕获、版面重建对象获取、批量版面应用阶段异常失败（`message` 保留版面/工程/异常原文）。 | `operation` | #982 批9 |
| `layout_template_failed` | 版面模板写出或 XML 模板套用失败。 | `operation` | #982 批9 |
| `mapping_operation_failed` | 上述宽分类不能进一步区分的图层组合/对比/一致性计算/重放失败。 | `operation`、`errorKey` | #982 批9 |

`mapping_polygonize_failed`（已登记于「mapping polygonize 组件边界」节）在本批同时用于
`paleo::qgis::runFaciesPolygonize` 与 `runFaciesPolygonizeWithOwnedLayers` 的 compute/写出失败
（`operation` 为函数名），其输入图层缺失前置用 `mapping_invalid_argument` 或已登记的
`mapping_polygonize_invalid_argument`（按现场分支写定，不解析 message）。

## SEG-Y 纯样点解码边界（#1027 批11；internal）

`paleo::segycodec::decodeSampleBytes`（`src/io/segydecode.h`，`paleo_io_parse` 内纯解析函数）
不接收 mutable `QString*` 出参，以 `paleo::Result<DecodedSampleBlock>` 值返回结果。

| code | 语义 | 典型 context 键 | 引入 |
|---|---|---|---|
| `segy_decode_failed` | 输入样点字节缓冲长度不足以按格式码与样点数解码（`ns < 0` 或 `raw.size() < ns*sampleBytes`）。 | 无（参数直接判定） | #1027 批11 |
