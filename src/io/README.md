# io 模块边界

`src/io` 只负责：

- 格式解析与写出（SEG-Y、LAS/LIS/DLIS、GeoJSON、GPKG 要素交换等）；
- 导入编排：staging catalog、journal、受管文件落位；
- 与文件/路径/缓存相关的数据访问适配。

以下职责不在 io：

- **约束 GPKG 持久化**：`src/metadata/constraintstore.{h,cpp}`，与 project/manifest/version store 同属持久化层；
- **资产/版本/链接注册表**：`src/catalog`；
- **工程与 SQLite 元数据**：`src/metadata`；
- **业务任务编排与发布**：`src/workflow`。

`DataImportService` 仍可协调 catalog/metadata，但必须通过 staging/journal 合约，不得把 GPKG schema、资产注册或版本发布逻辑下沉为 io 的隐式状态。新增解析器放 `src/io`；新增持久化 store 放 `src/metadata`；新增业务发布语义放 `src/workflow`。

## 解析 / 持久化读面（#1027 第一批）

`// io 角色：解析|持久化|导入编排` 是 io 内部的角色声明；声明为「解析」的文件不得 include 导入编排或持久化适配头（由 `tools/check_layering.py` 机械检查）。

井曲线/井表读面分成两层：

- `welllogread.h` / `wellfileparsers.h` 是纯格式解析门面：只按源文件字节解析，不知道 catalog、Data_service native model 或工程绑定；
- `projectwelllogread.h` / `wellfileread.h` 是工程内持久化感知读门面：先查 committed native model 绑定，损坏如实失败；未绑定的外部/遗留文件才回落纯解析。

带 catalog `nativeModel` 绑定的 committed native object，其曲线/表数据读取仍遵守 Data_service 的来源身份核验：外链源漂移时数据读取失败，不静默继续给旧快照，也不回退 RAW 掩盖。导入编排检查候选源文件时使用纯解析门面——候选字节是输入事实；只有工程数据消费面才把 committed native model 当作持久化事实。

解析器的大对象分配审计存放在 `largeallocationaudit.{h,cpp}`；`CacheBudgetManager` 只保留兼容转发。解析器不再为一条审计遥测反向依赖缓存预算/逐出基础设施。

## 纯解析子库（#1027 第二批）

`paleo_io_parse` 是可独立链接的纯格式解析/字节读写子库：LAS/LIS/DLIS 与统一井曲线分派、井文本记录、Strict/SpreadsheetML 井曲线、岩屑表、ZIP/SFPKG、外委工作簿、XML 安全策略、编码识别、有界读取与大对象分配审计。它直接依赖 Qt 与 `paleo_domain` 的记录/数值类型，不编进 catalog/metadata 持久化、`DataImportService`/`ingestplan` 导入编排、缓存索引或 `areamodel`。本批的「独立」口径是脱离 `paleo_io` 的编排/持久化/缓存闭包；更细的 domain-records 依赖瘦身是后续项。`paleo_io` 继续承载这些剩余编排/持久化/缓存适配并 `PUBLIC` 依赖 `paleo_io_parse`，所以既有消费方不必改 include。

解析 focused 测试直接链接 `paleo_io_parse`（如 `tst_las`、`tst_dlisparser`、`tst_lisparser`、`tst_welllogtext`、`tst_io_workbook_edges`、`tst_io_ziparchive_unit`、`tst_io_sfpkg*`、`tst_boundedread`、`tst_io_parse_coverage / tst_welllog_format_batch`、`tst_io_laswriter`、`tst_import_geoaffine`），用来锁住纯解析面可以脱离导入编排与持久化库独立构建/测试。`tools/layering_vocab.json` 的 io 角色禁表同步禁止「解析」文件 include catalog/metadata 目录。

## 格式交换读写族迁入与解析面裁决闭环（#1027 第三批）

批2点名「下一批拆分对象」按同一口径裁决完毕。迁入 `paleo_io_parse` 六件（均实测零跨模块依赖、Qt+domain+parse 内部闭包自足，并补 `// io 角色：解析` 声明入机械禁表）：

- `laswriter`——LAS 2.0 字节写出；
- `sattrio`——SATR/SATV 地震属性二进制容器读写；
- `geojsonaffine`——GeoJSON 仿射变换读写（D11 临时配准）；
- `horizongridexchange`——层位格点交换 CSV（SHA 校验自包含，纯 Qt）；
- `streaming`——流式行/CSV 记录/GeoJSON 增量扫描，与 `boundedread`/`encodingdetect` 同属字节读基础设施；
- `wellfactorfile`——井要素显式交换 CSV 读取。

留在 `paleo_io` 的格式相关件逐一裁决如下（都不是永久豁免，而是带明确阻塞点的后续批次对象）：

| 文件 | 裁决 |
|------|------|
| `timedeptool` | **批9已闭环**：records→ms 纯数值插值不是格式字节读写，已迁 `src/domain`；见下方批9。 |
| `segyreader` | **阻塞**：反向使用 `segyindexstore/segyindexvalidate` 缓存索引；需先切断缓存索引反依赖。 |
| `sectiontopscsv` / `welltabletext` | **批4已闭环**：`welltable.h` 混合门面拆分后迁入 `paleo_io_parse`（见下节）。 |
| `checkshotexchange` | **非纯解析**：写受管工程临时目录（`metadata/managedpath`）且依赖 vendor `paleo_data/parser.h`，是持久化毗邻交换件。 |
| `horizonnativegrid` | **阻塞**：类型系于 `horizonbinner.h`（catalog+GDAL+algorithms 地理参考网格面）。 |
| `lasalias` | **非字节读写**：曲线助记符字符串归一查表（string→string），无格式字节参与。 |
| `partialread` | **混合件**：半截读取是字节基础设施，但同文件混临时文件卫生/文件锁等进程级 OS 职能，不整体迁入。 |

缓存索引/来源身份/perf 基准基础设施（`cachecore`/`cachebudget`/`lascache`/`shacache`/`sourcefingerprint`/`segyindex*`/`benchreport`/`perffixtures` 等）与持久化/编排件（`areamodel`/`nativemodel`/`dataimport_*`/`ingestplan`/`project*`/`wellfileread`/`projectwelllogread` 等）依子库章程本来就不是候选，不在裁决范围。

## welltable 混合门面拆分（#1027 第四批）

批4 的单一收敛对象是批3 表中的 `sectiontopscsv` / `welltabletext` 阻塞点。`welltable.h` 原先把三类接口放在同一门面：纯记录结构、容器感知读取/投影、ImportSession/CatalogVersion 编排。现拆成：

- `welltabletypes.h`——`WellTable` 纯记录结构；声明 `// io 角色：解析`，依赖闭包为 Qt + domain 记录类型，不知道 catalog/metadata/导入编排；
- `welltable.h`——容器感知井表读取、预览、显式底界、规范化写出与坐标投影接口；`WellTable` 只前置声明，`WellTableCancelCheck` 留在该读取/编排取消契约侧。需要读写 `WellTable` 字段的 TU 直接 include `welltabletypes.h`（include-what-you-use），避免纯记录头经容器门面传递扇出。实现仍留在 `paleo_io`：`vectorOrText` 走 GDAL/OGR 矢量容器，且 `tableFromWorkbook` 接入坐标投影；这批不为「进 parse」而切断矢量/投影语义。`readWellTableBases`/`writeWellLayerTable` 虽含纯文本片段，批4 时点仍与 `parseSheet`/`tableFromWorkbook` 同 TU 耦合，抽「井表记录转换核」留作后续独立收窄项；
- `welltableimport.h`——`ValidatedWellInput`、`readImportWellInput`、`storeNormalizedWellTable`、`resolveImportedWellDepths`，是导入编排/派生持久化门面，留在 `paleo_io`。本批触及的 catalog 版本登记调用使用 #982 后的 `addVersionResult` 结构化 API，message 兼容语义不变。

阻塞解除后，`sectiontopscsv` 与 `welltabletext` 迁入 `paleo_io_parse`：前者只经 `welltabletypes.h` 消费纯 `WellTable` 结构，后者闭包为 `boundedread`/`encodingdetect`/`sourceprobe`/`outsourceworkbook` 等 parse 内基础设施。`welltableimport.h` 同时登记进 `tools/layering_vocab.json` 的「解析」禁表，机械锁住 parse 件不得反向include 编排门面。`tst_io_workbook_edges` 继续瘦链 `paleo_io_parse` 并补直接覆盖，锁住两件可脱离导入编排/持久化库独立构建与测试。

## 井表记录转换核抽离（#1027 第五批）

批5 收敛批4 留下的 `welltable.cpp` 纯文本/记录转换核，不处理 `segyreader` 与 `timedeptool`。新增 `welltableconvert.{h,cpp}` 并编入 `paleo_io_parse`：

- `parseWellTableSheet` 承接原 `parseSheet`：WorkbookSheet→井口/分层/显式底界记录的列别名、歧义拒绝、混合页合并与行级报告语义；不读文件、不知 GDAL/OGR、不做坐标投影；
- `parseWellLayerIntervalsText` 承接规范化 `.dat` 字节中 `# PaleoLayerInterval:` 显式底界的纯 bytes→records 转换；64 MB 有界读与错误报告仍由 `readWellTableBases` 门面负责；
- `writeWellLayerTable` / `writeWellHeadTable` 承接规范化分层/井口文本的 records→bytes 写出；`writeWellLayerTable` 的 `welltable.h` 既有声明保留作兼容门面，既有消费方不改 include；
- `wellSourceCrsHint` 的 EPSG/UTM 字符串推断随同一转换核迁入 parse。

`welltable.cpp` 收敛为容器/路径编排：GDAL/OGR 矢量或文本读取、行/格预算与取消、扩展名分派、多页聚合、显式容器损坏语义和投影闸；`welltableprojection.cpp` 继续显式承载坐标投影，不把投影副作用混进 parse。`tst_io_workbook_edges` 继续瘦链 `paleo_io_parse`，新增合成 WorkbookSheet、`.dat` 层底界 round-trip 与井口规范化字节三项直接覆盖。

剩余候选仍按批3 表：`segyreader` 需先设计并切断缓存索引反依赖。

## SEG-Y 文本头 codec 抽离（#1027 第六批）

批6先复核批5留下的 `welltable.h` 兼容门面残余消费：`writeWellLayerTable` 的 io/tests 消费可以迁移，但 `wellSourceCrsHint` 仍被 `src/services/seismichorizonscatter.cpp` 经 `welltable.h` 消费；在 io 轨道「不碰 services」的批次纪律下无法完整移除该兼容声明。为避免只做半截门面收口，批6不处理 welltable 残余，留给允许同步迁移 services 消费方的批次。

本批单一收敛对象是 `projectcoordinates.cpp` 中混放在 GDAL/OGR 投影编排 TU 内的 SEG-Y 3200 字节文本头 codec。新增 `segytextheader.{h,cpp}` 并编入 `paleo_io_parse`：

- `segyTextHeaderToString` 承接既有 ASCII/Latin-1 与 EBCDIC cp037 自动识别解码；
- `segyTextHeaderIsEbcdic` / `segyTextHeaderEncodeEbcdic` 承接投影写回所需的源编码判定与 Latin-1→cp037 写回；反向表初始化改为 C++11 magic static，保持未映射字节写 0 的原语义同时不携带旧静态初始化竞态；
- `isEndText` 仍只是投影编排扫描 decoded text 的本地标记判断，不扩大 parse API。

`projectcoordinates.h` 不再声明 `segyTextHeaderToString`：该符号原有消费方只有 io 内 `dataimport_coordinates.cpp` 与 `tests/tst_projectcoordinates.cpp`，二者已直接 include `segytextheader.h`；无 workflow/services/ui 消费，因此本批完整退出投影门面，不增设兼容转发。既有瘦链 `tst_io_parse_coverage / tst_welllog_format_batch`（`paleo_io_parse`）补 cp037/Latin-1 识别、编码钉点与 round-trip 直通覆盖；`tst_projectcoordinates` 继续覆盖投影编排真实使用链。`projectSegyFile` 的道头坐标转换、扩展文本头扫描、`.partial` 发布和 C38/EPSG 行写回语义不变。此件不是 `segyreader` 迁移：reader、缓存索引与索引校验仍按既有阻塞裁决不动。

## welltable.h 兼容门面残余完整收口（#1027 第七批）

批7 收敛批6 留下的 welltable 残余件，前提正是批6 缺席的授权：允许同步迁移 `services/seismichorizonscatter.cpp` 一处消费方（不扩大）。批5 把 bytes↔records 转换核抽进 `welltableconvert` 后，`welltable.h` 保留的 `wellSourceCrsHint`/`writeWellLayerTable` 两个兼容声明只是头文件级再声明（实现只有 parse 侧一份，无转发 shim）；按批6「不做半截收口」裁决，本批把两个符号的全部消费方一次迁完后两个声明一起删除：

- include 全量切换（只用兼容符号、不用容器门面其他符号）：`dataimport_coordinates.cpp`、`dataimport_geodata.cpp`、`services/seismichorizonscatter.cpp`（单点授权件，仅改 include 行，逻辑零改动）；
- 并列新增 `welltableconvert.h`（仍用 `readWellTable`/`previewWellTable`/`isWellTableContainer`/`readWellTableBases` 等容器门面符号）：`projectsetupscan.cpp`、`welllayerdepthimport.cpp`、`tst_projectcoordinates.cpp`、`tst_wellfileparsers.cpp`；
- `tst_io_workbook_edges` 批5 起已直包 parse 头，无改动。

`welltable.h` 自此只保留容器读取/坐标投影编排接口（`readWellTable`/`previewWellTable`/`readWellTableBases`/`isWellTableContainer`/`projectWellCoordinates`），不再有 parse 符号的兼容再声明；`welltableconvert.h` 是两个写出/推断符号的唯一声明处。链接零改动：`wellSourceCrsHint` 实现本就在 `paleo_io_parse`，`paleo_services → paleo_io → paleo_io_parse` 全是 PUBLIC 链。`services/previewwellbases.cpp` 消费的是 `readWellTableBases` 容器门面而非兼容符号，不在本批授权范围、未触碰。行为无变化，既有直覆（`tst_io_workbook_edges`/`tst_wellfileparsers` round-trip/`tst_projectcoordinates` CRS 钉点）即验收面，不新增测试。

迁移触发了 `--transitive` 重头出闸闸（heavy_edges/heavy_tus 超基线）：`welltableconvert.h` 批5 起头级直包 `outsourceworkbook.h`/`welltabletypes.h`，io 内消费因同模块豁免无感，services 消费方一迁入即把两个 io 重头传递扇出到 services TU。按「修复手段是删 include 边，不是改基线」纪律，本批同步把 `welltableconvert.h` 轻量化：五个声明中只有 `parseWellTableSheet` 需要 `WellTable`/`WorkbookSheet` 且均为引用参数，改为前置声明（与 `welltable.h` 批4 同一手法），头级只保留 `../domain/wellrecords.h`（domain 非重头）+ Qt；实现侧 `welltableconvert.cpp` 与用完整类型的 `tst_io_workbook_edges.cpp` 按 include-what-you-use 直包两个重头（`welltable.cpp` 本就直包）。收口后 `--transitive` 恰回基线 45/36，不缩不涨。

剩余候选仍按批3 表：`segyreader` 需先设计并切断缓存索引反依赖；`checkshotexchange`/`horizonnativegrid`/`lasalias`/`partialread` 裁决不变。

## 规范化层底界文件级读取 parse 化（#1027 第八批）

批8 收敛批7 留界件 `services/previewwellbases.cpp` 的容器门面消费，评估后裁决正面并实施。`readWellTableBases` 的 `.dat` 分支一直是「有界整读 + `parseWellLayerIntervalsText`」的纯组合——规范化 `.dat` 是 io 自写格式（`writeWellLayerTable` 写出、`storeNormalizedWellTable` 落位 `well_data.dat`），bytes 层 round-trip 批5 起已全在 parse，文件级读回却只能经容器编排门面到达，是层级倒挂。本批新增 `welllayerintervals.{h,cpp}` 编入 `paleo_io_parse`：

- `readWellLayerIntervalsFile` 承接该组合：64 MB 有界读作为规范化格式正典预算内嵌（门面从未变过口径），错误逐字节继承 `readBoundedFile` 原消息——`readWellTableBases` 的 `.dat` 分支自此只是委托，A-02「读失败原因必须传播、禁止空底界重写」语义与既有钉点（`tst_wellfileparsers` 的 `too large` 传播链）逐字不变；
- `WellLayerIntervalsReadResult` 值返回错误承载（`ok`/`error`/`bases`），与 `WorkbookReadResult` 同族——不新增 mutable `QString *` 出参，不触 #982 error-api 冻结面；未采用 domain `Result<T>` 是因该层尚无稳定 code 分类法且 ERROR_CODES.md 正被 #982 批8 活跃编辑，将来 uplift 时与 parse 内同族 struct 一并迁移；
- `welltable.h` 门面签名与非 `.dat` 容器提取分支零改动（冻结面绕行）。

services 单点授权迁移（照批7 先例，范围只此一件、仅 include 与调用行）：`previewwellbases.cpp` 的受管 `.dat` 底界读改直用 parse API——该消费方本就只传 `.dat`（后缀守卫）且不读 error 出参，读失败/无底界同归空底界 fallthrough，构造性等价。其对 `readWellTable` 的剩余消费（读 RAW 原件 xlsx/csv/tsv/txt）是真容器提取，属门面正当消费形态，不在迁移范围；io 内 `welllayerdepthimport.cpp` 的编排消费不动。`tst_io_workbook_edges`（瘦链 `paleo_io_parse`）补 round-trip、缺失文件诚实报错、无底界行空成功三条直覆，锁住文件级读取可脱离编排/持久化库独立构建测试。

`segyreader` 及其余批3 非候选裁决不变；`segyreader` 的缓存索引耦合深化分析（公有 API 面缓存化、checkpoint 续扫状态所有权）留作后续独立设计批。

## TimeDepthTool domain 归属迁移（#1027 第九批）

批9 处理批3 表中除 `segyreader` 外最后一个归属错置候选。`timedeptool.{h,cpp}` 不读写任何格式字节，只在 `TimeDepthTable` 记录上做 depth↔time 纯数值插值；它在 io 内只是历史位置，不是 parse/持久化/导入编排职责。本批把两件物理迁至 `src/domain` 并编入 `paleo_domain`：

- 公共 API、`TimeDepthTable` 输入、文件顺序/不夹取/不外推/哨兵剔除契约与实现逐行不变；
- workflow/services/tests 的消费 include 全部改到 `domain/timedeptool.h`；不在 `src/io` 留兼容转发头，避免旧归属继续扇出；
- `tst_timedeptool` 由 `paleo_io` 瘦链到 `paleo_io_parse`：该测试同时用 `parseTimeDepthText` 构造输入，`paleo_io_parse` 已 PUBLIC 依赖 `paleo_domain`，因此不再需要编排/持久化/缓存闭包；
- `tools/native-perf` 的显式源清单同步改到 `domain/timedeptool.cpp`。

本批不处理 `segyreader`：其公有 API 面缓存化、checkpoint 续扫状态所有权与 `segyindexstore/segyindexvalidate` 反依赖仍需独立设计批。剩余批3 裁决不变。

## SEG-Y 二进制头格式口径 parse 化（#1027 第十批）

批10 是 `segyreader` 缓存索引解耦的第一机械步，只移动纯字节口径，不宣称 reader 已迁移。新增 `segyformat.h` 并编入 `paleo_io_parse`：

- `segySampleBytesForFormat` 承接样点格式码 → 每样点字节数（1/2/5=4、3=2、8=1、其余 0）；
- `segyDetectLittleEndian` 承接 400 字节二进制头的大小端判定（rev2 marker 优先，否则按合法格式码判定）；
- 两个函数原来是 `SegyReader` 静态成员，本批删除该重复归属，所有消费方直接包含 parse 头。

收口后 `segyindexvalidate.cpp` 不再经 `segyreader.h` 取样点字节口径，`segyindexstore.cpp` 的陈旧 `segyreader.h` include 整个删除，`projectcoordinates.cpp` 也不再为字节序判定反向包含 reader。这样既有的 `segyindex* -> segyreader` 实现级反向 include 边清零；`projectcoordinates` 投影编排只依赖 parse 字节口径。行为无变化，`tst_segy_endian` 的样点格式钉点改直测 parse 函数，既有大小端文件打开矩阵继续覆盖字节序判定。

剩余阻塞不变且更明确：`segyreader.cpp` 仍直接实现 `openCached/snapshot/restore/resumeScan` 并 include `segyindexstore/segyindexvalidate`，公有 API 面缓存化与 checkpoint 状态所有权未切断。下一批应拆分纯扫描 reader 与磁盘缓存编排，而不是继续移动无关格式 helper。


## SEG-Y 纯样点/判据 codec 抽离与 vdbwellrecords 复核（#1027 第十一批）

批10 之后 `segyreader.cpp` 的剩余阻塞是公有缓存门面与磁盘扫描耦合（`openCached/snapshot/restore/resumeScan`），本批按批10 指定的「先抽纯字节/样点 codec」路径推进，不宣称已迁完 reader：

- 新增 `segydecode.{h,cpp}` 并编入 `paleo_io_parse`（头 8 行声明 `// io 角色：解析`）：`ibmToIeeeFloat`、`isEndTextHeaderRecord`（ASCII/EBCDIC `((SEG: ENDTEXT))` 判据）、`classifyTraceNsValue`（PW-070/071/125 判据）、`decodeSampleBytes`（格式 1/2/3/5/8 大小端样点解码 + 非有限值归一为 quiet_NaN、计数与前 32 个下标截断，行为逐字节继承原 `SegyReader::decodeTrace` 循环）、`cornerSlotIndex`（64 位比较防 32 位溢出）。
- 新接口全部值/`paleo::Result` 返回，不新增 mutable `QString*` 出参（`error_api` 冻结面零增量），错误码 `segy_decode_failed` 已登记 `docs/ERROR_CODES.md`。
- `segyreader.cpp` 只做委托：`decodeTrace` 的样点 switch 与异常样点循环、`classifyTraceNs`、`isEndTextRecord` 调用点、`cornerSlot` 均委托 `paleo::segycodec::*`；`segyreader.h` 公共签名与 `SegyReader` 行为零改动。`segyreader.cpp` 因 `openCached/snapshot/restore/resumeScan` 仍在 `paleo_io`（`paleo_runtime.dll`）而保留在 `paleo_io_obj`。
- `vdbwellrecords.cpp` 审计裁决：保留在 `paleo_io` 不迁 `paleo_io_parse`。批3 表中未点名它，本批核查其依赖：`vdbwellrecords.cpp:498/:509` 调用 `welltable.h` 的 `projectWellCoordinates` 坐标投影编排（实现在 `paleo_io_obj` 的 `welltableprojection` 族，位于 `paleo_runtime.dll`），若迁进 `paleo_io_parse`（`paleo_core_sdk.dll`）会引入 `paleo_core_sdk -> paleo_runtime` 的逆向 DLL 依赖边，故保留原归属、原 include 不动。
- 直测：新增 `tests/io/tst_segydecode.cpp` 并入既有纯 parse 批次 `tst_io_parse_format_batch`（`LIBS paleo_io_parse Qt6::Core ZLIB::ZLIB`，不新增物理测试可执行文件，模块归属 `io_parse`），直接覆盖 IBM 浮点与 1/2/3/5/8 格式大小端、短缓冲 `segy_decode_failed` code 与 message 区分、非有限值计数与 32 下标截断、道 ns 分类矩阵、ASCII/EBCDIC EndText 与极值 qint32 四角槽位；既有 `tst_segy_endian` / `tst_segy` / SEG-Y 读取测试继续钉 `SegyReader` 委托链零行为漂移。
- 剩余后续项不变：拆 `segyreader` 纯扫描门面与磁盘索引缓存编排（`openCached/snapshot/restore/resumeScan` 出 `paleo_io`）、`checkshotexchange`/`horizonnativegrid`/`lasalias`/`partialread` 按批3 原裁决处理，GPKG schema 与导入回滚契约不在本批触碰面。

## 批 12（#1027 最终收口：切断 `segyreader` 纯扫描与磁盘索引缓存）

1. **`segyreader` 三向拆分（公共类 `SegyReader` 签名与 `segyreader.h` 零改动）**：
   - `src/io/segyreader.cpp`（`// io 角色：解析`，移入 `paleo_io_parse_obj` → `paleo_core_sdk.dll`）：头解析 `parseSegyHeaders`、方言探针 `probeDialect`、顺序扫描 `scanTracesSequential`、ordinal 收尾 `finalizeOrdinalIndexing`、纯 `open` 编排及共享几何/行哈希状态维护，1668 → 682 行（`file-budget` 对应 `1668` 行删除回阈值内）。不再引用 `segyindexstore.h` / `segyindexvalidate.h`。
   - `src/io/segyreader_traces.cpp`（`// io 角色：解析`，入 `paleo_io_parse_obj`）：纯道/线读取 `readInlineCoordinates` / `decodeTrace` / `readByIndexList` / `traces` / `readInline` / `readCrossline` 与行号枚举（267 行）。
   - `src/io/segyreadercache.cpp`（`// io 角色：持久化`，留 `paleo_io_obj` → `paleo_runtime.dll`）：`openCached` / `snapshot` / `restore` / `indexStats` / `scanParallel` / `resumeScan` 及索引采用辅助函数，唯一依赖 `SegyIndexStore`/`SegyIndexAudit` 的 TU；通过既有 `.def` 导出跨 DLL 调用纯扫描私有成员（`paleo_runtime` PUBLIC 链 `paleo_core_sdk`）。9 个文件内辅助函数提取为 `segyreader_internal.h` 中 `namespace segydetail` 的 `inline` 函数（0 `QString*` 出参），函数体逐字未改。
2. **`io 角色` 禁表收紧（堵 `segyreader.cpp` 曾带 `解析` 却引 `segyindexstore.h` 的规则漏洞）**：
   - `解析` 禁表新增：`segyindexstore.h`、`segyindexvalidate.h`、`shacache.h`、`welltable.h`、`checkshotexchange.h`、`horizonbinner.h`、`rasterpyramid.h`、`paleoprojectstore.h`、`mapversionstore.h`、`layermanifest.h`、`metastore.h`、`datacatalog.h`、`importledger.h`。
   - `持久化` 禁表补齐 `dataimport_internal.h`、`welltableimport.h`；`segyindexstore.{h,cpp}`、`segyindexvalidate.{h,cpp}` 标 `// io 角色：持久化`。
   - 不变量机械成立：`paleo_io_parse_obj` 全部 `.cpp` 标 `解析`（32/32）；`paleo_io_obj` 中 `解析` 标签 `.cpp` 数为 **0**（纯解析全在 `paleo_io_parse_obj`）。
3. **批 3 原裁决保留项的最终归属（不是未完成的 parser 迁移债）**：`checkshotexchange`（经 `managedpath` 写工程临时目录 + vendor parser）、`horizonnativegrid`（绑定 catalog/GDAL `horizonbinner` 网格门面）、`partialread`（部分读取混合 `.tmp/.partial` 清扫与 PID `.wlock` 锁等 OS 文件卫生）、`lasalias`（助记符字符串归一，非格式字节解析）、`vdbwellrecords`（依赖 `projectWellCoordinates` 投影编排，迁 `paleo_core_sdk` 会引入逆向 DLL 环）——均为 `io` 职责内的文件/路径/缓存与工程适配器，按本 README 边界章程留在 `paleo_io`，不强行塞进纯解析子库，也不进 `src/metadata` store。
4. **纯解析直测**：在只链 `paleo_io_parse`（`paleo_core_sdk`，无 `paleo_runtime`）的既有 `tst_io_parse_format_batch` 内的 `tests/io/tst_io_parse_coverage.cpp` 增 2 个槽 `testSegyReaderPureOpenAndLineReads` / `testSegyReaderPureOpenFailureIsHonest`（自造合成 SEG-Y 字节夹具，直调 `SegyReader::open` 与道/线读取、坐标与失败重开）。不新增逻辑测试名、不新增物理 exe，覆盖 `segyreader` 纯读 + 既有 LAS/LIS/DLIS/outsource/wellcompositexml 等 16 个 `io_parse` 逻辑测试。
