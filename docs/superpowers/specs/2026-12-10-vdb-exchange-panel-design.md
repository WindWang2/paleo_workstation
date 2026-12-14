# 设计：VDB 数据交换面板（下载入库 / 项目数据上传）

- 日期：2026-12-10
- 状态：已确认（设计三节逐节确认；工程评审后的 8 项取舍，用户于 2026-12-10 确认全部按推荐方案处理，见第 14 节）。实施计划（`docs/superpowers/plans/2026-12-10-vdb-{a-data-service-engine,b-paleo-vdb-base,c-paleo-vdb-download,d-paleo-vdb-upload}.md`）**用户于 2026-12-10 确认（“全部按照推荐来，进而开始实施”），同日按 PR-A → PR-B → PR-C → PR-D 的顺序开始实施**，执行方式为子代理逐任务实现加两道审查。写计划时核实的勘误、三项待确认的答复和实施中的勘误见第 15 节。
- 需求来源：用户提出接入 VDB 数据交换平台，用一个面板完成“从 VDB 取数进当前工程”和“把当前工程数据上传 VDB”
- 参考实现：BGP GeoEast 5.0 的“VDB 数据交互-下载 / 上传”对话框（用户提供的三段录屏）
- 联调基准：[VDB-simulator](https://github.com/changyanyanchang/VDB-simulator)（提交 607aa91）

## 1. 需求原文与决策记录

**需求原文**：

> https://github.com/changyanyanchang/VDB-simulator 这里有一个VDB simulator，你可以下载下来，并在本机部署。我们要实现一个从VDB获取数据以及上传数据的功能。我想通过一个面板来实现VDB的数据上传和下载，这个面板控制着可以从VDB获取数据（如某口井的信息）并加载到当前项目的进行管理；也可以从当前项目中导出数据到这个面板，并进行上传的功能。附件的几个视频是其他软件的上传下载实现，可以参考。

| # | 决策点 | 结论（用户已拍板） |
|---|--------|--------------------|
| D1 | 一期数据范围 | **井筒 5 类双向**：井头 VDB_1、井分层 VDB_3、井斜 VDB_4、时深 VDB_16、测井曲线 VDB_5（LAS）。其余数据集不在一期。 |
| D2 | 协议引擎来源 | **复用 Data_service** `feature/vdb-data-exchange` 分支的协议核心：抽取到 Data_service 主线，Paleo 不重写协议。否决“Paleo 自研客户端”和“整分支合并加后台代理”。 |
| D3 | #970 直连冻结的裁决 | 白名单 `paleo_data_include_whitelist` **只放行 1 个文件** `src/services/vdbgateway.cpp`，它是 VDB 引擎的唯一接入点。 |
| D4 | 面板形态 | **中央标签页、宽幅三栏**（经 `WorkspaceDockDocuments::open` 提升到中央工作区），三页：下载 / 上传 / 传输记录。 |
| D5 | 后台执行方式 | **进程内后台线程加任务队列**。一期不引入后台代理进程，不做自动同步。 |
| D6 | 验收基准 | **本地 VDB 模拟器**。真实现场（数智 CEC、厂商代理、现场证书）验收不在本设计范围。 |

## 2. 现状摘要（调查结论）

### 2.1 VDB 协议（V2.7）

- 专业软件不直连平台。先向本机代理 `POST http://127.0.0.1:9876/getTicket` 提交登记的软件编码和版本，换回完整服务前缀和票据；此后每个平台请求带 `Ticket` 请求头。现场使用前须登录“数智 CEC”，由平台向代理下发授权。
- 应答统一为 `{code, data, msg}`。HTTP 200 且 `code=1` 是业务失败；401 表示票据缺失或过期。
- 下载链（协议条款）：来源软件列表（§4.11）→ 上传记录（§4.15）→ 工区 / 对象 / 项目下拉（§4.4–4.6）→ 数据集目录（§4.3，`upload=false`）→ 资源列表（§4.8）→ 申请转换（§4.9）→ 轮询转换状态（§4.10，WAIT / PROCESS / SUCCESS / FAIL）→ 取文件（§4.12）。
- 上传链：接收软件（§4.26）、部门人员树（§4.25）→ 数据集目录（§4.3，`upload=true`）→ 上传文件（§4.13，multipart 字段名 `fileContent`）→ 提交资源清单（§4.7，可带 `receivers` 直发）→ 轮询转换状态（§4.10）。
- 结构化数据是 JSON 记录数组，键名区分大小写（如 `Well_Name`、`Strata_Name`、`MD`、`Bottom_MD`）；测井和地震走原始 LAS / SEG-Y 文件。
- 标准档案 25 个数据组、178 项。模拟器默认登记下，下载方向开放 21 组，上传方向开放 19 组。

### 2.2 模拟器已部署并实测

- 克隆位置 `C:\Users\wangj.KEVIN\projects\vdb-simulator`，纯 Python 标准库（本机 Python 3.13.9），只监听回环地址，状态存 SQLite。运行时代码经检查没有外部连接，也不执行外部命令。
- 启动方式（在仓库目录执行）：`python -B server.py --state ../vdb-work/platform`。默认代理 `http://127.0.0.1:19876/getTicket`，平台前缀 `http://127.0.0.1:19877/vdb/sim`，登记身份 `paleo-vdb-fixture / 1.0.0`。`--port 0 --helper-port 0` 可分配空闲端口。
- 用独立探针脚本按真实客户端的调用顺序实测，双向全通：
  - 取票前访问返回 401；取票后来源软件、上传记录、工区、项目四个查询正常。
  - 目录返回 21 个下载数据集、23 条资源、19 个上传数据集。
  - 申请转换后轮询 3 次到 SUCCESS，取回 7 个文件（VDB_1 / VDB_3 / VDB_4 / VDB_16 的 JSON、VDB_5 的 LAS、VDB_2067 的 SEG-Y），带 `Content-Disposition`。
  - 上传文件、带接收人提交、再轮询 3 次到 SUCCESS。
- 模拟器与 Data_service 的 VDB 分支是同一批人同期开发的（分支里还带一份早期模拟器）。所以契约测试全绿只说明引擎与模拟器自洽，不能代替现场验收。

### 2.3 参考界面与协议的对应

| 录屏里的界面元素 | 协议接口 |
|---|---|
| 专家版本 / 软件版本表 | 来源软件列表（§4.11） |
| 井区 / 工区树、井区名字与工区输入框 | 工区、对象、项目下拉（§4.4–4.6） |
| 数据集树 | 数据集目录（§4.3），每个数据集带可用对象类型和必填元数据 |
| 资源表格（数据名称 / 数据集 / 对象类型 / 对象名称 / 工区 / 来源） | 资源列表（§4.8） |
| “下载”按钮与进度 | 申请转换 → 轮询 → 取文件（§4.9 / §4.10 / §4.12） |
| 接收软件、接收人选择器 | 接收软件列表（§4.26）、部门人员树（§4.25） |
| 状态“已上传待提交”→“上传成功” | 文件已传（§4.13）→ 提交（§4.7）→ 转换 SUCCESS（§4.10） |

### 2.4 Paleo 现状

- Paleo 源码里没有任何 VDB 代码；钉住的 Data_service 提交（`7d39f4c`）里也没有。
- 导入链只接受磁盘文件：`DataImportService::importOneFile` 对不存在的路径直接拒绝（`src/io/dataimport_file.cpp:172`）。后台入口是 `FolderImportWorkflow::importFiles`（`src/workflow/folderimport.h:115`）。
- 井头、分层、时深、测斜只认表格文本，没有 JSON 格式；LAS 与 SEG-Y 可直接导入。记录类型定义在 `src/domain/wellrecords.h`（`WellHeadRecord`、`WellTopRecord`、`TimeDepthTable`、`DeviationTable`），解析与写出入口在 `src/io/wellfileparsers.h`（含 `writeWellTopsText`）。分层另支持显式层底界，写出器是 `writeWellLayerTable(tops, bases)`，井位坐标投影函数是 `projectWellCoordinates`（都在 `src/io/welltable.h`）。
- 导出侧：任意版本可按原件拷贝；LAS 写出器 `LasWriter::writeLasFile`（`src/io/laswriter.h`）；没有独立的井头序列化器。
- 井数据的值级读取集中在 `ProjectDataService`（`src/services/projectdata.h`）：`wells()`、`topsFor()`、`tdTableFor()`、`trajectoryFor()`。井实体只有工程网格坐标 `surfaceX / surfaceY`；工程设有大地参考时，导入会把经纬度算进 `extra["projectLon"] / ["projectLat"]`。
- 后台任务用 `PaleoTaskService`，其中 `beginExternal` 专为自行异步的 I/O 预留（`src/services/paleotaskservice.h:182`）。
- Qt Network 已在数据层可用（`paleo_qt_core` 链接 `Qt6::Network`）。
- 目录记录没有专门的来源字段，可用 `DataCatalog::updateVersionExtra` 写入 `extra`。
- 井名匹配规则（`src/io/dataimport_wells.cpp:392`）：恰好匹配一口井则挂接；没有匹配则新建；多个候选标为待确认，不猜。
- 主窗口的接线函数行数已冻结：`attachWorkflows` 394 行、`buildRibbonPanels` 326 行（`tools/file-budget-baseline.txt:96`、`:105`），只能缩不能涨；主窗口家族文件数在 `docs/UI_LAYER_PLAN.md` 的实测行里精确计数。

### 2.5 Data_service 的 VDB 分支

- 分支 `feature/vdb-data-exchange`，提交 `66ccd60`，9 个提交（2026-11-29 至 30），未合并。
- 已有内容：
  - 协议引擎：`vdb/transport.cpp`、`vdb/exchange.cpp`、`vdb/files.cpp`、`vdb/transport_p.h`，公开头 `include/paleo_data/vdb_transport.h`。
  - 字段目录：`include/paleo_data/vdb_field_catalog.h`、`src/services/vdb_field_catalog.cpp`。
  - 编解码：`include/paleo_data/vdb_codec.h`、`src/parsers/vdb_codec.cpp`、`vdb_projection.{h,cpp}`、`vdb_binary_readers.h`。
  - 对象库、任务库、后台代理进程，围绕 Data_service 自己的工程模型设计。
  - 自带界面在 `demo/vdb/`，是给工程师用的调试窗（手填 ID 和修订号），不能作用户面板。
- 试算并入 Paleo 钉住的提交：`git merge-tree` 报 9 个冲突文件，集中在井筒身份、地层层序和时深服务，两边各自演进过。
- 协议引擎、字段目录、编解码不落在冲突文件里，但**不是完全自包含**：
  - 前四个源文件只依赖 `transport_p.h`。
  - 字段目录和 `vdb_projection.cpp` 用到分支对 `include/paleo_data/model.h` 的 54 行新增（井头明细 `WellHeaderDetails`、测斜附加分量等）；主线和 Paleo 钉住的提交里没有这些声明。`parser.h` 另有 1 行新增。这两处在试算合并里不冲突。
  - 编解码要求调用方提供一份档案（`VdbCodecProfile`：布局、数组成员名、布局依据、必填字段、日期格式），缺布局依据直接拒绝（`src/parsers/vdb_codec.cpp:151`）。分支里档案由不抽取的对象库保存和读取，主线没有现成来源。
  - 分支的 VDB 测试里只有传输和 TLS 两个只依赖引擎，且夹具 `vdb/transport_test_fixture.h` 依赖代理进程的测试工厂并用私有构造函数换端口。大文件、发送、接收三个测试依赖不抽取的对象库。
- 公开构造函数把代理端口写死为 9876，换端口的构造函数是私有的，公开接口连不上模拟器。

### 2.6 相关闸门

- **#970 直连冻结**（`tools/check_layering.py:860`）：直接 `#include <paleo_data/...>` 的源文件清单只缩不涨，新文件判红；白名单在 `tools/layering_vocab.json` 的 `paleo_data_include_whitelist`，当前为空。
- 视图层不得直接写目录（`tools/check_catalog_writes.py`），不得构造 `*Service` / `*Workflow` 对象（`tools/check_composition_root.py`）。
- 新界面文件不得出现颜色、字号、间距字面量（`tools/check_ui_tokens.py`）；所有文案走 `tr()` 并进入两个 `.ts`（`tools/check_i18n.py`、`tools/check_ts_stale.py`）。
- 单文件不超过 1000 行、单函数不超过 200 行、单行不超过 180 字符（`tools/check_file_budget.py`）。
- 新 ribbon / 菜单动作必须是已注册命令，并登记在路由表文档（`tools/check_command_view_routing.py`）。
- 新增 ui 源进 `paleo_ui_<域>` 薄库，新测试只链薄库（`docs/build-gate.md`）。

## 3. 复用清单与新增部分

### 3.1 复用

| 已有能力 | 位置 | 本设计中的用法 |
|---|---|---|
| VDB 协议引擎（取票、证书固定、下载、上传、分片） | Data_service VDB 分支 `vdb/` | 抽取到主线，经网关调用，不重写 |
| VDB 字段目录与编解码 | 同上 | 字段键名、类型、单位、必填、JSON 布局规则均以它为准 |
| VDB 模拟器 | `VDB-simulator` 仓库 | 联调环境与契约测试夹具 |
| 导入链 `DataImportService` / `FolderImportWorkflow` | `src/io`、`src/workflow/folderimport.h` | 下载文件落盘后原样调用 |
| 井记录类型与写出器 | `src/domain/wellrecords.h`、`src/io/wellfileparsers.h`、`src/io/welltable.h` | 适配器的输入输出；分层写出与层底界 |
| 井位坐标投影 `projectWellCoordinates` | `src/io/welltable.h:30` | 下载时把平台坐标换算到工程坐标系 |
| LAS 写出、原件拷贝 | `src/io/laswriter.h`、导出链 | 测井上传 |
| 井数据值级读取 | `src/services/projectdata.h` | 上传取数 |
| 后台任务与进度 | `src/services/paleotaskservice.h` | `beginExternal` 接入任务面板 |
| 工程内临时目录 | `src/metadata/managedpath.h` | 下载暂存与上传出站文件 |
| 侧车文件存法 | `src/services/dataopsstores.h` | 传输记录存储的写法参照 |
| 面板挂载与中央标签页 | `src/ui/paleomainwindow_faults.cpp`、`src/ui/workspacedockdocuments.h` | 面板接入 |
| 对话框模板 | `src/ui/dialogs/dataexportdialog.cpp`、`offlinebasemapdialog.cpp`、`src/ui/ai/llmconfigdialog.h` | 上传清单、进度与取消、连接设置 |
| 选择计数、空状态、通知 | `src/ui/pages/dataopswidgets.h`、`src/ui/paleoemptystate.h`、`src/ui/notifications/paleonotify.h` | 界面反馈 |
| 数据列表定位 | `DataListPanel::selectAssetInViews`（`src/ui/pages/datalist.h:169`） | 结果行“定位” |
| 命令注册与绑定 | `src/services/commandspec.cpp`、`src/ui/paleomainwindow_commands.cpp` | 面板入口 |

### 3.2 新增部分及理由

| 新增 | 理由 |
|---|---|
| Data_service 抽取 PR | 分支代码未合并且与主线冲突；抽取件以分支文件为底 |
| 标准编解码档案函数（在抽取件里提供） | 编解码要求调用方给档案；分支里档案存在不抽取的对象库里，主线没有来源。不提供的话 Paleo 得自己拼档案 |
| `VdbGateway`（1 个文件直连 Data_service） | Paleo 已有的服务入口里没有 VDB；集中到一个文件才能守住 #970 |
| `VdbEngine`（后台线程与任务队列） | 引擎是同步接口，有线程归属要求；现有 HTTP 客户端都不是 VDB |
| `VdbWireRecord` 与适配器 | Paleo 没有 VDB JSON 格式；Data_service 的字段映射落在它自己的模型上，不是 Paleo 的井记录 |
| 上传清单的必填字段补填 | VDB 要求的层底 MD、地层级别在 Paleo 的分层模型里没有对应属性 |
| `VdbExchangeWorkflow` | “下载→导入”“导出→上传”的编排与传输记录，没有现成实现 |
| `VdbTransferStore` | 记录每次传输的资源号、文件摘要、本地版本和阶段，支撑重试与防重复提交 |
| `VdbPanel` 及三个对话框 | 分支自带界面是调试窗；Paleo 视图须遵循 DESIGN.md |
| 命令 `view.open.vdbExchange` | 面板入口需要注册命令 |

## 4. 架构

### 4.1 总览

```
┌─ Paleo ────────────────────────────────────────────────────────────┐
│ 视图   src/ui/vdb/         VdbPanel：下载 │ 上传 │ 传输记录            │
│                           只发信号，不碰网络、不写目录                  │
│ 功能   src/workflow/vdb/   VdbExchangeWorkflow：编排“下载→导入”        │
│                           和“导出→上传”，维护传输记录                   │
│ 数据   src/services/vdb/   VdbEngine（两条通道：交互 + 传输）           │
│                           VdbSettings、VdbTransferStore                │
│ 数据   src/io/vdb/         适配器：VDB 线格式记录 ↔ Paleo 井记录        │
│ 网关   src/services/vdbgateway.{h,cpp}                              │
│                           cpp 是唯一直连 Data_service 的文件            │
└───────────────────────────────┬───────────────────────────────────┘
                                │ Paleo::vdb_exchange
┌─ vendor/Data_service（主线）────────────────────────────────────────┐
│ 协议引擎（取票、证书、上传下载）· 字段目录 · 编解码 · 标准编解码档案     │
│ 以 VDB 分支的文件为底，不含对象库、任务库、代理进程                     │
└────────────────────────────────────────────────────────────────────┘
```

### 4.2 Data_service 抽取 PR（用户已确认，见第 14 节 U1）

分两步做：先分支，后主线，保证两边同一批文件逐字节一致，日后分支整体合并不产生新冲突。

**第一步，在分支 `feature/vdb-data-exchange` 上补三处引擎改动，并跑分支自带的全部 VDB 测试：**

1. `TransportSettings` 增加 `helperPort`，默认 9876，取代私有的换端口构造函数。
2. 下载与上传循环每处理一块数据检查一次取消谓词；取消时抛 `TransportFailure::Cancelled`。
3. 新增 `vdbStandardCodecProfile(typeCode)`，按字段目录给出标准档案的编解码档案：布局为记录数组，布局依据指向 V2.7 标准档案，必填字段来自字段目录的标准字段规则，日期用 ISO 格式（样本为 `2020-03-01`），限额取默认值。

**第二步，向主线提抽取 PR：**

- 搬进的文件与分支逐字节一致：
  - `include/paleo_data/vdb_transport.h`
  - `include/paleo_data/vdb_field_catalog.h`、`src/services/vdb_field_catalog.cpp`
  - `include/paleo_data/vdb_codec.h`、`src/parsers/vdb_codec.cpp`、`src/parsers/vdb_projection.{h,cpp}`、`src/parsers/vdb_binary_readers.h`
  - `vdb/transport.cpp`、`vdb/transport_p.h`、`vdb/exchange.cpp`、`vdb/files.cpp`
- 对现有文件只做向后兼容的新增，内容原样取自分支：`include/paleo_data/model.h` 的 54 行和 `include/paleo_data/parser.h` 的 1 行。不改任何既有声明。
- `vdb/CMakeLists.txt` 重写为只编上述文件，产出静态库 `Paleo::vdb_exchange`，公开链接基础库 `paleo_data_service`，私有链接 `Qt6::Network`。`peer_trust.cpp`、`sync*.cpp`、`workstation/` 不搬。构建开关沿用分支已有的 `PDS_BUILD_VDB`，默认关闭。
- 测试：传输和 TLS 两个引擎测试随抽取带上，夹具改用公开的 `helperPort`。大文件、发送、接收三个测试不带；上传下载的端到端覆盖由 Paleo 的契约测试承担。
- PR 的第一项工作先证明三件事：抽取件脱离分支其余部分可独立编译；两个引擎测试通过；主线既有测试全绿。任一不成立则回到本设计重新评估 D2。
- 分支其余部分（对象库、任务库、代理进程、调试界面）不在此 PR，是否整体合并另行决定。
- PR 由用户合并，不自行合并。

### 4.3 网关与 #970 裁决

- `tools/layering_vocab.json` 的 `paleo_data_include_whitelist` 增加 `src/services/vdbgateway.cpp` 一条，理由写在该文件头注：VDB 引擎的唯一接入点，对上只暴露 Paleo 自己的类型。
- 头文件 `src/services/vdbgateway.h` 不含任何 Data_service 类型。接口是同步的，只能在引擎线程调用：

```cpp
namespace paleo::vdb {
struct ConnectionSettings {
    QString software, softwareVersion, baseUrl;
    TrustMode trust;                 // 本地HTTP / 测试自签HTTPS / 现场HTTPS
    QString trustAnchorFile, intermediateCaFile;
    int helperPort = 9876;
    int inactivityTimeoutMs = 30000;
};
struct VdbFieldDef { QString wireCode, name, type, unit; bool required; };
class VdbGateway {
public:
    explicit VdbGateway(const ConnectionSettings&);
    void authenticate();
    WorkstationUser localUser();
    QVector<SoftwareInfo> sources();
    Page<Package> packages(int current, int size, const QString& software);
    Page<ObjectChoice> workAreas(int current, int size, const QString& name);
    Page<ObjectChoice> objects(const QString& bot, int current, int size, const QString& projectId, const QString& name);
    QVector<CrsChoice> crs(bool byCode, int current, int size, const QString& keyword);
    QVector<DatasetInfo> datasets(bool upload, const QString& packageId, const QString& relatedSoftwareId);
    QVector<VdbFieldDef> fields(const QString& typeCode);
    Page<ResourceRow> resources(const ResourceQuery&);
    QVector<DownloadLog> requestDownload(const QString& bot, const QString& typeId, const QVector<DownloadItem>&, const QString& crs);
    QVector<ExchangeStatus> statuses(const QStringList& logIds);
    QString uploadFile(const QString& localPath, const QString& fileName);
    QVector<SoftwareInfo> relatedSoftware();
    QStringList receivers();
    void validateSubmission(const QVector<UploadResource>&, const QStringList& receivers, const QString& relatedSoftwareId);
    QStringList submit(const QVector<UploadResource>&, const QStringList& receivers, const QString& relatedSoftwareId);
    void downloadFile(const QString& fileId, const QString& destPath, const CancelCheck& cancel);   // 目标不得已存在
    bool decodeJsonFile(const QString& typeCode, const QString& path, QVector<VdbWireRecord>& out, QString& error);
    bool writeJsonFile(const QString& typeCode, const QVector<VdbWireRecord>&, const QString& path, QString& error);
};
}
```

- 上面用到的结构体（`SoftwareInfo`、`Package`、`ObjectChoice`、`CrsChoice`、`DatasetInfo`、`ResourceRow`、`DownloadLog`、`DownloadItem`、`ExchangeStatus`、`UploadResource`、`WorkstationUser`、`Page<T>`、`CancelCheck`）都是 Paleo 自己的类型，定义在 `src/domain/vdbtypes.h`。
- `decodeJsonFile` 与 `writeJsonFile` 一律使用 4.2 的标准编解码档案；Paleo 不自己拼档案。
- 失败统一抛 `VdbError{ VdbErrorKind kind; QString message; int httpStatus; }`，`VdbErrorKind` 取值：无效参数、未授权、无权限、配置错误、协议不符、网络中断、已取消、平台失败、本地文件、超限、提交结果未知。异常不出引擎线程：作业结束时转成结果值。

### 4.4 后台引擎（用户已确认，见第 14 节 U2）

- `VdbEngine` 开**两条通道**，各是一条专用 `QThread` 加一个居住在该线程的工作对象：
  - 交互通道：浏览、验证连接、读取下拉与目录这类短查询。
  - 传输通道：下载、上传、轮询这类长作业。
- 每条通道各自持有一个网关，在线程内创建并全程使用。引擎内部有自己的网络管理器和事件循环，对象一旦创建就不能跨线程调用。两个网关实例互不共享状态，取票互不影响。
- 每条通道内作业按提交顺序串行执行。`post(lane, job)` 接收 `std::function<void(VdbGateway&, const CancelCheck&)>`，作业内可多次调用网关，并在步骤之间检查取消。
- 轮询用可中断的等待（定时器加取消标志），退避 1 秒起步、最长 30 秒。
- 结果经排队信号回到主线程：`progress(jobId, done, total, text)`、`finished(jobId, result)`。
- 线程随应用存活，空闲时不占资源。应用退出时先请求取消，再等待在途请求结束；最坏情况等一个无响应超时（默认 30 秒），期间界面显示“正在结束 VDB 传输”。
- 票据失效自动处理：网关调用遇到 401 时引擎重新取票一次并重试原调用；再次失败才向作业报“未授权”。

### 4.5 任务与取消

- 每个用户可见操作（一次下载并导入、一次提交上传）登记为一个 `PaleoTaskService::beginExternal` 任务，在任务面板显示标题、进度，可取消。
- 取消在四处生效：引擎作业的步骤之间；引擎下载 / 上传的数据块之间（4.2 的取消谓词）；轮询的等待中；导入阶段沿用 `FolderImportWorkflow` 的取消句柄。
- 取消后已完成的部分保留并记入传输记录，未完成的标为“已取消”，可重试。
- 取消只在步骤之间生效，不回溯已受理的结果：提交已被平台受理后，紧随其后的取消不把记录改成“已取消”（保持“提交中”，只停止轮询）；提交请求在途时被取消按“结果待核对”处理（引擎回报的是“提交结果未知”，见 4.2）。
- **关闭或隐藏面板不取消任务**，传输在后台继续，状态在任务面板和传输记录页可见。只有三种情况取消：用户点取消；工程被关闭或切换（第 14 节 U4）；应用退出。

### 4.6 存储

| 内容 | 位置 | 说明 |
|---|---|---|
| 连接设置 | 应用配置 `QSettings("paleo","paleo")` 的 `vdb/` 组 | 环境、软件编码与版本、服务前缀、信任模式、证书路径、代理端口、入口开关。不含密钥。 |
| 上次选择的来源软件、上传记录、工区、对象 | 同上 | 重开面板时恢复 |
| 传输记录 | 工程内 `.paleo/vdb_transfers.json` | 每次下载 / 上传一条，原子写入 |
| 下载入库的来源信息 | 版本 `extra["vdb"]` | 数据集编码、资源号、VDB 原件摘要、上传记录号、转换日志号、井筒名 |

- 传输记录字段：`id`、方向、数据集编码与 ID、资源名称、对象类型、对象名称、井筒名、工区、坐标系、上传记录号、资源号、文件 ID、SHA-256、字节数、本地暂存路径、资产 ID、版本 ID、关联井 ID、阶段、转换日志号、错误类型、错误原文、创建与更新时间。票据不写入任何记录或日志。
- 写入合并：同一轮事件循环内的多次阶段变化合并成一次落盘，避免大批量传输时整文件反复重写。界面更新不以落盘为前提，但阶段变化必须先进入待写队列。
- 工程关闭或切换时，工作流取消进行中的作业，等两条通道的当前作业结束后释放存储句柄；重开工程后传输记录页恢复显示。

### 4.7 构建与库归属

- `cmake/extra-data-service.cmake` 在接入子模块时打开 `PDS_BUILD_VDB`。
- 新增 `cmake/extra-vdb.cmake`，定义三个薄库：
  - `paleo_services_vdb`：网关、引擎、设置、传输记录存储。以 PRIVATE 链接 `Paleo::vdb_exchange`。
  - `paleo_workflow_vdb`：编排。
  - `paleo_ui_vdb`：面板与对话框。
- `src/domain/vdbtypes.h` 随现有 domain 目标；适配器两个文件 `src/io/vdbwellrecords.{h,cpp}` 加入现有 `paleo_io`。
- 业务对象在组装根（`src/app`）创建，经 `attachVdbExchange(...)` 注入面板。
- **接线位置**：`attachVdbExchange` 和 VDB 的 ribbon 入口放在新文件 `src/ui/paleomainwindow_vdb.cpp`，不写进行数已冻结的 `attachWorkflows` 和 `buildRibbonPanels`。新增这个家族文件后，同步更新 `docs/UI_LAYER_PLAN.md` 实测行里的家族文件数。
- 模拟器以 git 子模块形式钉在 `vendor/vdb-simulator`（提交 607aa91）。CI 的检出已递归拉取子模块；独立 worktree 的清单在 `BUILDING.md` 里补一行。
- 不新增 `src/` 顶层模块。

## 5. 面板设计

### 5.1 入口与形态

- 面板标题“VDB 数据交换”，是一个 `PaleoDockWidget`（objectName `vdbPanelDock`），注册到面板管理器，可拖动、可关闭、布局被记住。
- 打开时经 `WorkspaceDockDocuments::open` 提升为中央工作区的一个标签页，与井剖面、地震剖面同一机制。
- ribbon“数据”功能区增加按钮“VDB 数据交换”，绑定命令 `view.open.vdbExchange`（View 类，stage `data`，面板面）。命令登记进 `commandspec.cpp`、路由表文档和两份翻译。
- **入口开关（第 14 节 U7）**：按钮的可见性由设置 `vdb/entryEnabled` 控制，默认关闭；现场验收通过后把默认值改为开启。

### 5.2 布局

```
┌ VDB 数据交换 ────────────  连接: 本地模拟器 · sim-user ●  ┐
│ [ 下载 ]   [ 上传 ]   [ 传输记录 (2) ]                       │
│ 来源软件▾  上传记录▾  工区▾  对象(井)▾     [关键字……] [搜索]    │
│ ┌───────────────┬─────────────────────────────────────────┐ │
│ │ 数据集         │ ☑ 数据名称      数据集  对象     状态     │ │
│ │ ▾ 井筒信息     │ ☑ SYN-01 井头   VDB_1   SYN-01   已导入   │ │
│ │   ☑ 井头信息   │ ☑ SYN-01 分层   VDB_3   SYN-01   已导入   │ │
│ │   ☑ 井分层     │ ☐ SYN-01 测井   VDB_5   SYN-01   —        │ │
│ │   ☑ 井斜·时深  │ ☐ SYN-01 井斜   VDB_4   SYN-01   —        │ │
│ │ ▸ 测井数据     │                          ‹ 1/2 ›          │ │
│ │ ▸ 地震解释(灰) │                                           │ │
│ └───────────────┴─────────────────────────────────────────┘ │
│ 已选 2 项   目标坐标系: 工程坐标系▾       [全选][反选][下载并导入] │
└───────────────────────────────────────────────────────────────┘
```

- 顶部连接状态条：环境名、当前用户、是否已授权。点击打开连接设置。
- 状态列取自传输记录：该资源已入库显示“已导入”，进行中显示阶段，其余显示“—”。

### 5.3 下载页

1. 筛选条：来源软件、上传记录、工区、对象（井），关键字搜索。搜索输入做防抖，停止输入后再发查询。任一筛选变化后重新读取资源列表。对象类型取自所选数据集的可用对象类型（井、井筒）；同一数据集有多种对象类型时分别列出资源。
2. 左栏数据集树按平台返回的分组展示（井筒信息、测井数据、地震解释等）。一期支持的 5 类可选；其余置灰，提示“本期暂不支持”；平台未授权的置灰，提示“平台未授权”。
3. 右栏资源表：勾选列加数据名称、数据集、对象、状态；分页；全选与反选；`SelectionBadge` 显示已选数量。
4. 底部：目标坐标系（默认工程坐标系，可选“沿用来源”）与主按钮“下载并导入”。工程没有大地参考时不提供“工程坐标系”，只能沿用来源，坐标状态由导入链照常标为未变换。
5. 多井筒：分层、井斜、时深按井筒列出。同一口井默认只勾选一个井筒；再勾选另一个时提示“两个井筒的数据会并列进入同一口井”。
6. 执行过程：

```
勾选的资源
   │  传输通道
   ▼
按（数据集, 对象类型）分组申请转换 ──► 轮询状态（退避 1s→…→30s，总超时 30 分钟）
   │ SUCCESS                                      │ FAIL
   ▼                                              ▔▔
取文件到工程暂存目录                        该行失败，记错误类型与原文
   │
   ├─ VDB_5  原始 LAS ─────────────┐
   ├─ 其余 4 类 JSON ─► 网关解码 ─► 适配器 ─► 表格文本 ─┐
   │                                                  ▼
   └────────────────────────────►  FolderImportWorkflow::importFiles
                                      （受管副本，按类型指定导入类型）
                                                      │
                                      写版本 extra["vdb"]、传输记录、结果行
```

7. 结果行三种：已导入、项目已存在（导入链按摘要判定）、失败及原因。每行有“定位”，调用数据列表的 `selectAssetInViews`。
8. 进度：页面内进度条加任务面板；超过 1 秒才显示进度条，不做动画。

### 5.4 上传页

1. 页头：接收软件下拉（“常规回传”或直发目标软件）；选直发时出现“接收人”按钮，打开接收人对话框（可搜索的复选列表，显示用户名）。
2. 左栏数据集树：平台上传授权的 5 类，每类显示当前工程可上传的数量；其余置灰。
3. “从项目添加”打开 `VdbProjectPicker`：按井分组列出可上传的井头、分层、井斜、时深、测井。缺少必填来源的条目置灰并写明原因（见第 6 节的上传必填字段表）。支持整口井全选，全选时跳过置灰条目。
4. 右栏数据列表（待上传清单）：数据名称、数据集、对象名称（井名）、井筒名、工区、必填补填、文件大小、状态。可移除、可批量修改对象名称和工区、可预览将要生成的文件（JSON 或 LAS 文本）。
5. 必填补填：选中一条分层记录时，清单下方显示可编辑字段“层底 MD”和“地层级别”，默认值按第 6 节预填。预填值为空的条目标红，补齐后才能提交。
6. 底部：`SelectionBadge`、移除选中、主按钮“提交”。
7. 点“提交”先弹一次确认（第 14 节 U6）：显示条数、数据集分布、接收软件与接收人。确认后才开始，因为上传不可撤回。
8. 执行过程：

```
清单中的条目
   │  逐条
   ▼
生成出站文件（暂存目录 paleo-vdb-out）
   井头/分层/井斜/时深：适配器 ─► 网关按字段目录与标准档案写 JSON，写前做必填校验
   测井：原件是 LAS 直接拷贝；否则 LasWriter 转 LAS 2.0
   │ 校验不通过
   ▼ 该条失败，列出缺失字段，不上传
上传前检查大小（达到 4 GB 的不上传）──► 上传文件 ──► 记文件 ID（状态：已上传待提交）
   │
   ▼
按 128 条一批提交资源清单（带接收软件与接收人）──► 记转换日志号
   │
   ▼
轮询状态 ──► 上传成功 / 失败（记平台错误类型与原文）/ 结果待核对
```

9. 已上传但未提交的文件，重试时复用已记录的文件 ID；平台拒绝且原因是文件不存在时，重新上传一次。
10. 每条上传记录有固定的资源号（`paleo-` 加 UUID，首次生成后写入传输记录），重试沿用同一个，避免平台上出现重复资源。
11. 成功后出站暂存文件清除；未成功或待核对的保留，供重试。

### 5.5 传输记录页

- 表格：时间、方向、数据名称、数据集、对象、阶段、错误。可按方向筛选。
- 进行中的可取消；失败和已取消的可重试。
- 重试从记录的阶段继续：已完成的条目跳过，已上传的文件不重传。不做字节级的断点续传，引擎不保留未完成的下载。
- “结果待核对”的记录提供两个操作：“确认平台未收到，重新提交”和“确认平台已收到，标记完成”。由用户在平台侧核对后选择。

### 5.6 连接设置对话框

- 字段：环境（本地模拟器 / 中软测试 HTTPS / 海油 HTTPS / 已获准开发入口 HTTP / 自定义）、软件编码、软件版本、服务前缀、根证书、下级 CA（仅海油）、本机代理端口、无响应超时、是否显示 VDB 入口。
- “本地模拟器”预设在普通 HTTP 下预填 `http://127.0.0.1:19877/vdb/sim`、`paleo-vdb-fixture / 1.0.0`、端口 19876。
- 对话框只发 `applyRequested`，不写配置；保存由工作流完成，写法参照 `LlmConfigDialog`。
- “验证连接”执行取票并读取两个方向的数据集目录，报告授权数量与当前用户。它走交互通道，不会被传输阻塞。忙碌时禁止关闭。

### 5.7 视觉与文案约束

- 遵循 DESIGN.md：强调色只用于主按钮和选中项；语义色（成功、待处理、错误）必须配文字；表格与树用原生控件样式；进度不做动画。
- 状态用胶囊标签配文字：待上传、上传中、已上传待提交、转换中、上传成功、失败、结果待核对、已取消。
- 成功反馈走状态栏（`PaleoNotify::information`）；失败用警告或错误卡片；表单级错误显示在页面内的行内标签。
- 空列表用 `PaleoEmptyStateLabel`：未连接、无数据、无权限三种文案。
- 禁用控件带原因提示。

## 6. 数据映射

### 6.1 一期承载的字段

每个数据集只映射下表列出的字段，其余字段不进 Paleo（原件仍在平台上，可按 `extra["vdb"]` 的资源号追溯）。

| VDB 数据集 | 下载：线格式字段 → Paleo 记录 | 上传：Paleo 数据 → 线格式字段 |
|---|---|---|
| 井头 VDB_1 | `Well_Name`→井名；`X`、`Y`→井位；`KB`→补心海拔；`Drilled_MD`→井深；`Bottom_X`、`Bottom_Y`→井底；`Well_type`→井型；`Longitude`、`Latitude`、`Horizontal_coordinate_system`、`Coord_Units` 用于坐标换算 | 井名；经纬度（见 6.3）；`X`、`Y`（工程网格）；`KB`；`Drilled_MD`；`Bottom_X`、`Bottom_Y`；`Well_type`；`Horizontal_coordinate_system` 写工程坐标系；`Coord_Units` 写 `m` |
| 井分层 VDB_3 | `Well_Name`、`Wellbore_Name`；`Strata_Name`→层名；`MD`（字段目录里叫 `Top_MD`，编解码按别名处理）→层顶 MD；`Bottom_MD`→显式层底界；`TOP_TVD` 或 `True_Vertical_Depth`→TVD；`Reflex_Duration`→时间 | 井名、井筒名；层名；层顶 MD；层底 MD（见 6.3）；`STRATA_LEVEL`（见 6.3）；`TOP_TVD`；经纬度 |
| 井斜 VDB_4 | `Well_Name`、`Wellbore_Name`；`MD`、`INCL`、`AZIM`→测斜站表 | 井名、井筒名；`MD`、`INCL`、`AZIM` |
| 时深 VDB_16 | `Well_Name`、`Wellbore_Name`；`TWT`→时间；`TVDSS`；`TVD`；`MD`→时深表 | 井名、井筒名；`TWT`；`TVDSS`；`TVD`；`MD` |
| 测井 VDB_5 | 原始 LAS 直接走现有导入 | 原件是 LAS 原样上传；否则转 LAS 2.0 |

- **线格式记录**：`VdbWireRecord` 是 `（字段编码, 值）` 的有序集合，值带类型（数值、字符串、布尔、空）。它在网关与适配器之间传递，两边都不认识对方的内部类型。
- **一张映射表**：每个数据集的字段映射只定义一次，下载和上传共用同一张表，避免两个方向各写一套后漂移。
- **字段规则**：键名、类型、是否必填以 Data_service 字段目录为准（经 `VdbGateway::fields` 取得），Paleo 不另抄字段表。
- **单位**：字段目录给深度的单位是“m / ft”二选一，角度是度。一期按米处理深度、按毫秒处理时间、按度处理角度，并在传输记录里写明“单位按标准档案假定”。字段目录和数据集都没有给出唯一单位的情形，已列入第 11 节风险。
- **确定性**：同一份输入，适配器两次输出的表格文本必须逐字节相同。“项目已存在”的判定依赖这一点，列为适配器测试的必测项。

### 6.2 文本桥

- 适配器输出与现有解析器列契约一致的文本（井位表、分层表、测斜站表、时深表），因此不改导入核心，摘要去重、井名匹配、受管副本、原生模型准备全部沿用。
- 分层用现成的 `writeWellLayerTable(tops, bases)`，层底界走 `Bottom_MD`。井位、测斜、时深三个写出器是新增的小函数，放在适配器里。
- 工程里保存的原始版本是转换后的表格文本，不是 VDB 原件；VDB 原件的 SHA-256 和资源号记在 `extra["vdb"]` 里（第 14 节 U3）。

### 6.3 上传必填字段的来源

VDB 标准档案对上传记录有必填要求，Paleo 模型里没有对应属性的，按下面的规则预填并在清单里可改（第 14 节 U5）。

| 数据集 | 必填字段 | Paleo 来源 | 缺失时 |
|---|---|---|---|
| 井头 VDB_1 | `Well_Name` | 井名 | 不会发生 |
| | `Longitude`、`Latitude` | 井的经纬度：井位已带 `projectLon / projectLat` 则直接用；否则用工程大地参考由 X、Y 正算 | 该井的井头不可上传，清单里写明“缺经纬度：工程未设置大地参考或井位无坐标” |
| 井分层 VDB_3 | `Well_Name`、`Strata_Name` | 井名、层名 | 不会发生 |
| | `STRATA_LEVEL` | 预填“层” | 可改，不会为空 |
| | `Bottom_MD` | 有显式层底界用层底界；否则取同井其下最近一个层顶的 MD；都没有则留空 | 留空标红，补填后才能提交 |
| | `Longitude`、`Latitude` | 同井头 | 同井头 |
| 井斜 VDB_4 | `Well_Name`、`MD`、`INCL`、`AZIM` | 测斜站表 | 三者缺一的站不生成记录 |
| 时深 VDB_16 | `Well_Name`、`TVDSS`、`TWT` | 时深表 | 缺 TVDSS 或时间的行不生成记录 |

### 6.4 坐标

- 下载时优先用 `crs` 参数请求平台转换到工程坐标系；平台不支持转换的数据集，用已有的 `projectWellCoordinates` 把平台坐标换算到工程网格，平台坐标系取自 `Horizontal_coordinate_system`，没有声明时按经纬度处理。
- 上传时 `Horizontal_coordinate_system` 写工程坐标系编码，经纬度按 6.3 取得。
- 重复下载：内容相同时导入链按摘要判定“项目已存在”，不产生重复版本。
- 重复上传：每次上传记录一个资源号，重试沿用；同一内容再次手动上传视为新记录。

## 7. 状态机

```
下载：  排队 ─► 转换中 ─► 下载中 ─► 导入中 ─► 已导入
          │         │         │         ├─► 项目已存在
          └─────────┴─────────┴─────────┴─► 失败 / 已取消

上传：  待上传 ─► 上传中 ─► 已上传待提交 ─► 提交中 ─► 转换中 ─► 上传成功
          │         │            │             │         ├─► 失败
          └─────────┴────────────┴─────────────┴─────────┴─► 已取消
                                       提交调用抛“提交结果未知”
                                            └─► 结果待核对 ─► 用户核对后：重新提交 或 标记完成
```

- 阶段每次变化都先进入待写队列（4.6 的写入合并），再更新界面。
- 应用重启或工程重新打开后，处于中间阶段的记录按规则归位：
  - 下载停在“转换中”或“下载中”：归为“已取消”，可重试。
  - 上传停在“上传中”：归为“待上传”，文件重新上传。
  - 上传停在“已上传待提交”：保持原阶段，重试时直接提交，复用文件 ID。
  - 上传停在“提交中”：无法确认平台是否收到，归为“结果待核对”。
  - 上传停在“转换中”：保持原阶段，重试时继续轮询。

## 8. 错误处理

| 情况 | 处理 |
|---|---|
| 代理未运行或未登录 CEC（取票失败） | 状态条显示“未连接”和排查提示（启动数智 CEC 并登录、确认代理在运行），不弹窗 |
| 票据失效（401） | 自动重新取票并重试一次；再失败按上一行处理 |
| 平台未授权的数据集 | 置灰并提示“平台未授权” |
| 平台转换失败（FAIL） | 该行失败，显示平台返回的错误类型与原文 |
| 网络中断或超时 | 该条失败，可重试；已上传的文件不重传 |
| 用户取消 | 已完成部分保留，其余标“已取消”，可重试 |
| 关闭或隐藏面板 | 不取消，传输在后台继续 |
| 关闭或切换工程 | 取消进行中的传输，按第 7 节归位并记录，重开该工程后可重试 |
| 应用退出 | 请求取消并等待在途请求，最坏等一个无响应超时 |
| 提交后应答丢失 | 标“结果待核对”，不自动重提 |
| 文件不合 VDB 规则 | 写出前本地校验，列出缺失字段，不上传 |
| 单个文件达到 4 GB（协议普通上传的上限） | 上传前检查大小并提示“一期不支持超过 4 GB 的文件” |
| 上传的井缺经纬度 | 该条在选择对话框里置灰并写明原因 |

## 9. 测试策略

| 层 | 测试 | 覆盖 |
|---|---|---|
| 网关契约 | `tst_vdbgateway_contract` | 自动拉起模拟器（随机端口、临时状态目录），跑取票、目录、下拉、坐标系查询、下载全链路、上传、提交、轮询、401、转换失败 |
| 引擎 | `tst_vdbengine` | 通道内先进先出；交互通道的查询不被传输通道的长作业阻塞；数据块之间取消；401 重新取票重试一次；退出时等待在途作业 |
| 适配器 | `tst_vdbwellrecords` | 用模拟器样本文件做往返：JSON → 井记录 → JSON，承载字段一致；同一输入两次转换逐字节相同；坐标换算有、无大地参考两条路径；缺层顶 MD 的行被拒 |
| 传输记录存储 | `tst_vdbtransferstore` | 原子写入、写入合并、损坏文件、归位规则 |
| 编排 | `tst_vdbexchangeworkflow` | 假网关：下载成功、已存在、失败、取消、重试复用文件 ID、应答丢失、工程切换时取消、重复点击不产生第二个任务、超过 128 条分批 |
| 面板 | `tst_vdbpanel` | 离线：三页切换、筛选联动、选择计数、状态列、必填补填的预填与标红、提交确认、空状态、错误提示、连接设置 |
| 命令与入口 | 现有 `tst_commandshell` 自动覆盖 | 命令已注册、已绑定、有英文文案 |

- 模拟器由 `cmake/extra-vdb.cmake` 注册夹具。测试机缺少 Python 3.10 及以上时，契约测试明确失败并说明原因，不静默跳过。Python 本就是本地验证的硬依赖（全部源码闸门都是 Python 脚本），所以契约测试留在默认必跑集里。
- 模拟器的故障开关对应到用例：`--conversion-error` 测转换失败，`--lose-first-submit-reply` 测结果待核对，`--require-metadata` 测必填校验。
- 需要过的闸门：分层检查（含 #970，白名单只多 1 条）、链接边一致性、文件规模、界面字面量、界面尺寸、翻译、目录写入、组装根、命令路由、文档漂移、测试清单、构建归属。

## 10. 分期与 PR 边界

| 顺序 | 内容 | 完成标志 |
|---|---|---|
| PR-A（Data_service 仓库） | 分支补三处引擎改动，再向主线提抽取 PR（4.2） | 抽取件独立编译，引擎测试与主线既有测试通过，用户合并 |
| PR-B（Paleo） | 子模块升级、构建接线、网关、#970 白名单、双通道引擎、连接设置、契约测试与引擎测试 | 契约测试对本机模拟器全绿 |
| PR-C（Paleo） | 下载闭环、适配器、传输记录、面板下载页、命令入口与入口开关 | 验收标准第 1、3 条（下载部分） |
| PR-D（Paleo） | 上传闭环（含必填补填）、上传页、传输记录页、两个选择对话框 | 验收标准第 2、3 条（上传部分） |

- 每个 PR 独立通过本地构建、受影响测试与源码闸门。
- 入口默认隐藏，功能代码从 PR-C 起随应用发布，入口在设置里打开。
- 规模预估：Paleo 侧新增约 30 个文件、修改约 10 个，分三个 PR 提交。
- 并行机会：PR-A 在另一个仓库，可与 Paleo 侧“传输记录存储、编排（假网关）、面板骨架”并行开发；这两路都改 `cmake/extra-vdb.cmake` 和 `src/services/vdb*`，合并时需协调。下载与上传两个 PR 共用面板和编排文件，按顺序做。

## 11. 风险与外部待确认事项

| 事项 | 影响 | 对策 |
|---|---|---|
| 抽取件可能无法脱离分支独立编译 | D2 不成立 | PR-A 第一项工作验证；不通过则回到本设计重新决策 |
| 抽取后主线与分支的同一批文件可能分叉 | 日后整体合并冲突 | 先在分支补改动再抽取，两边文件逐字节一致（4.2） |
| Paleo 在 VDB 平台登记的软件编码与版本尚未取得 | 真实环境无法取票 | 连接设置里可填；模拟器用 `paleo-vdb-fixture / 1.0.0`；上线前向平台管理方索取 |
| 模拟器与引擎同期开发，契约测试只证明两者自洽 | 现场行为可能与模拟器不同 | 入口默认隐藏，现场验收后再开启；现场联调单独立项 |
| 平台对同一资源号重复提交的语义未知 | 重试可能造成重复 | 每条上传记录固定资源号，结果未知时不自动重提 |
| 字段目录对深度给出“m / ft”二选一，数据集未必声明单位 | 深度单位理解错会导致数据错误 | 一期按米处理并写明假定；向平台管理方确认单位声明机制后再定 |
| VDB_3 上传要求层底 MD 与地层级别，Paleo 分层模型没有这两个属性 | 分层上传可能缺必填字段 | 清单里预填可改（6.3）；缺值标红，补齐才能提交 |
| 工程没有大地参考时井位没有经纬度 | VDB_1 上传不满足必填 | 该井井头不可上传并写明原因；建议工程先设置大地参考 |
| 接收人接口只返回用户名，没有部门层级 | 接收人选择器是平铺列表而非树 | 一期用可搜索列表；如需树形，在 Data_service 引擎补接口 |
| 引擎是同步接口，单请求中途取消依赖 4.2 的取消谓词 | 大文件取消不及时 | PR-A 带上取消谓词；一期都是小文件 |
| 应用退出要等在途请求 | 最坏等一个无响应超时 | 退出时提示“正在结束 VDB 传输”，默认上限 30 秒 |

## 12. 一期不做

- 断层、层位、地震体、岩心、录井、岩性、单井相等其余数据集。
- 后台代理进程、登录即启动、自动同步与订阅。
- 超过 4 GB 的分片上传（引擎已有分片接口，一期不接）。
- 下载到本地磁盘而不入工程的选项。
- 字节级的断点续传。
- 真实现场验收。

## 13. 验收标准

1. 模拟器默认数据下，下载页能浏览 21 个数据集与 23 条资源；勾选 SYN-01 的井头、分层、井斜、时深、测井后一次导入，数据列表出现对应的井与资产；再次下载显示“项目已存在”。
2. 在一个已设置大地参考的工程里建一口井并录入分层、时深、测斜、测井，上传页添加并提交后，传输记录全部为“上传成功”，模拟器以接收方身份可见。
3. 取消、断开模拟器、转换失败、提交应答丢失四种情形下，状态与提示符合第 8 节；重启 Paleo 后传输记录仍在且可重试。
4. 全部源码闸门通过；新增文件满足分层、规模、字面量、翻译约束；#970 白名单只多 `src/services/vdbgateway.cpp` 一条。

## 14. 评审后的修订（用户已确认）

工程评审提出下列取舍。用户于 2026-12-10 确认全部按推荐方案处理，正文已按此写定。备选方案一并列出，留作记录。

| 编号 | 评审发现 | 处理（已确认） | 备选（未采用） |
|---|---|---|---|
| U1 | 编解码和字段目录依赖分支对 `model.h` 的 54 行新增，“现有文件零改动”做不到 | 抽取 PR 原样带上这 54 行和 `parser.h` 的 1 行向后兼容新增，继续复用编解码与字段目录 | 只搬协议引擎，Data_service 现有文件零改动，Paleo 自己写 5 类数据的 JSON 读写和字段规则 |
| U2 | 所有调用排一条队，长传输会堵住另一页的浏览查询 | 引擎分交互、传输两条通道（4.4） | 保持单队列，传输期间其他查询显示“排队中” |
| U3 | 下载入库的原始版本是转换后的表文本，不是 VDB 原件 | 接受；`extra["vdb"]` 记原件摘要和资源号（6.2） | 原件另存为“参考”资产；或让导入核心原生支持 VDB JSON |
| U4 | 没说传输进行中关闭或切换工程会怎样 | 立即取消并按归位规则记录（4.5、4.6） | 暂存移到工程外，让传输后台跑完再补记 |
| U5 | VDB 上传必填的经纬度、层底 MD、地层级别在 Paleo 模型里没有直接对应 | 清单里按规则预填、可改；缺经纬度的井不能上传井头（5.4、6.3） | 把 VDB_1、VDB_3 的上传移出一期 |
| U6 | 上传不可撤回，提交前没有确认 | 提交前确认一次（5.4） | 不确认，与参考软件一致 |
| U7 | 模拟器与引擎同期开发，功能却随版本发布 | 入口默认隐藏，设置里打开，现场验收后改默认（5.1） | 入口默认显示 |
| U8 | 一期不做的项是否进仓库的 `TODOS.md` | 把断层、层位、地震体等后续数据集，分片上传，后台代理与自动同步，现场联调四项写进 `TODOS.md` | 只留在本文档 |

以下修订不涉及取舍，已直接并入正文：接线避开行数冻结的函数并同步家族文件数（4.7）；复用 `projectWellCoordinates` 和 `writeWellLayerTable`；映射表双向共用并要求输出确定（6.1）；网关补坐标系查询与提交前校验（4.3）；4 GB 检查移到上传前（5.4）；“续传”改为按阶段继续（5.5）；关闭面板不取消（4.5）；退出时的最坏等待时间（4.4）；传输记录写入合并（4.6）；补引擎、编排、适配器测试（9）。

## 15. 勘误与待确认（写实施计划时核实，2026-12-10）

本节在工程评审之后写成，评审报告没有覆盖它。写实施计划时逐文件核对了代码和 Data_service 分支，下面是正文与事实不符的地方。

**按事实更正（不涉及取舍）**

| 位置 | 正文原说法 | 事实 |
|---|---|---|
| 2.4 | `ProjectDataService` | 类名是 `ProjectDataFacade`（`src/services/projectdata.h`） |
| 2.4 | 井名“没有匹配则新建” | 只对井头成立。分层、井斜、时深、测井按 `resolveWell`（`src/io/dataimport_wells.cpp:392`）绑定：恰好一口井则挂接；没有匹配或有多个候选都标“待确认”，不新建。所以下载时这几类数据只能进已有的井 |
| 2.5、4.2、14 U1 | 抽取只带 `model.h` 的 54 行和 `parser.h` 的 1 行；`peer_trust.cpp` 不搬 | 还要带 `src/parsers/parser.cpp`（+8）和 `src/parsers/text_parser.cpp` 的 LAS 严格模式（+65/−9）。`peer_trust.cpp` 必须搬，否则 `Transport::Impl::receive` 链接失败。原样复制的文件是 20 个；`model.h` 是 +50/−4 |
| 6.4 | 下载时用 `crs` 参数请求平台转换到工程坐标系 | （2026-12-11 更正本行）引擎的 `requestDownload(bot, typeId, items, crs = {})` 其实带有可选的 `crs` 参数，非空时随 `POST /exchange/downloadResources` 发出。但平台侧怎么解释这个值（EPSG 代码还是 WKT、转换失败怎么回报）没有核实，模拟器也没验证过。一期不用它：沿用来源坐标，需要时用本地换算；网关不暴露这个参数。以后要平台侧转换时，先对着模拟器和真实平台核实语义 |
| 4.2 第一步第 1 项、第二步“测试”一条 | `helperPort` 取代私有的换端口构造函数；夹具改用公开的 `helperPort` | 保留私有的换端口构造函数，让它委托给公开构造函数。分支上的模拟器代理（`vdb/workstation/agent.cpp`）和 12 处测试夹具在用它，而分支的 IPC（`vdb/workstation/ipc.cpp`）不带端口；抽取件要与分支逐字节一致，所以主线也带这个私有构造函数。Paleo 只用公开构造函数。实施时核实，2026-12-11 |

**待用户确认（涉及取舍，正文未改）——2026-12-10 用户答复“确认，全部按照推荐来，进而开始实施”，三项都按推荐执行：预填“组”；模拟器按 4.7 钉成子模块；一期不做退出提示。**

1. **`STRATA_LEVEL` 的预填值**（6.3）。正文写“预填‘层’”。编解码器只接受 界、系、统、组、段、亚段，“层”会被拒。实施计划 PR-D 暂按“组”写。
2. **模拟器子模块**（4.7）。模拟器仓库里没有 LICENSE 文件。子模块只是指针，Paleo 仓库不复制它的代码，但递归检出的人会拿到一份。实施计划 PR-B 照 4.7 加指针，加之前请确认。
3. **退出时的“正在结束 VDB 传输”提示**（4.4、11）。它要改应用退出路径上的界面代码，而 `src/app/appcontext.cpp` 的行数已被闸门冻结。实施计划一期不做这个提示，任务面板里仍能看到该任务在运行、可取消。要不要为它另开一处接线，请决定。

**实施计划与正文的口径差异**

- 4.4 写的作业签名是 `std::function<void(VdbGateway&, const CancelCheck&)>`，信号是 `progress(jobId, done, total, text)`。实施计划里作业返回 `VdbError`，运行环境里多一个进度回调，信号是 `progress(jobId, text, done, total)`。语义相同。
- 9 写“编排测试用假网关”。实施计划的做法是给编排三个可覆写的受保护虚函数（提交作业、解码记录、导入文件），测试子类替换它们，不连模拟器。
- PR-A 的代码在计划里是完整的。PR-B 的生产代码是完整的。PR-C、PR-D 只把接口和跨层契约写成完整代码，实现体在执行时按“先测试、再实现、再跑通”补齐。

**实施中发现的笔误（2026-12-11，PR-A Task 1，已改进计划）**

- 测试里的 `Transport(invalid);` 是 most vexing parse（被解析成声明 `Transport invalid;`，MSVC C2512），必须是 `(void)Transport(invalid);`。
- `helperPort` 的注释原写“V2.7 4.2”。按 `docs/vdb-exchange-contract.md`，本机取票接口在 V2.7 §4.1，§4.2 标停用。注释已改。
- 引擎契约测试补强：取票夹具用第二个 `Fixture`（端口与平台 URL 不同，证明端口来自设置而不是 URL）；`0`、`-1`、`65536`、`70000` 都在构造时报 `InvalidArgument`，`65535` 可构造；`settings().helperPort` 回报生效端口。
- 已知边界（不影响 Paleo）：分支的 IPC 不带 `helperPort`，`vdb/sync.cpp` 的设置比对也不含这个字段，所以分支自己的工作站代理仍用默认端口。Paleo 在进程内直接构造 `Transport`，不经过那条 IPC。
- PR-A Task 2 质量审查后的修正（计划里是 Task 2b）：`submit()` 的提交请求在途时被取消，回报 `SubmissionUnknown` 而不是 `Cancelled`——平台可能已经受理，重试前要对账。引擎契约测试补了轮询路径（夹具不应答，期望在 100 ms 量级内以 `Cancelled` 结束，远早于空闲超时）和上面这个提交场景。另有一处分支-only 的已知边界：`vdb/sync.cpp` 的 `failureCode()` 没有 `Cancelled` 分支，`vdb/workstation/client.cpp` 拒绝 `SubmissionUnknown` 之后的错误码；目前没有生产代码安装取消谓词，等第一次在 `WorkstationSync` 上安装时再一起改。

**实施中发现的笔误（2026-12-11，PR-A 质量审查的跨计划提醒，已改进 PR-B/C/D 计划）**

- PR-B 引擎的调度器原来在作业返回之后再查一次取消标志，命中就把成功的返回值改写成“已取消”。下载无害（未导入的行本来就该归“已取消”），但上传会把一次平台已受理的提交记成“已取消”，日志号丢失。改为引擎原样回报作业的返回值：取消由作业在步骤之间自己查到并报出，作业返回之后才到的取消不改写结果。PR-B 的测试替身相应改成自己返回“已取消”，并新增一例钉住“迟到的取消不改写结果”。PR-C 的下载编排、PR-D 的上传编排各补一条约束（提交单独成一个作业，完成回调先写日志号；提交受理后取消只是停止轮询）。

**实施中发现的笔误（2026-12-11，PR-A Task 3 与 Task 6 试回放，已改进计划）**

- Task 3 的测试记录漏了井斜的必填字段 `Wellbore_Name`（A01 第 37 行 `Required`，编解码按目录要求它），写出被拒于 `VdbMissingField`。测试已补上，期望的 JSON 与删 AZIM 的下标同步改。
- 同一处测试把调用和失败文案写在同一个表达式里：`demand(f(…, error), "…" + error)`。MSVC 先求值右边的实参，文案里是调用之前的 `error`，日志里错误码为空。每个调用改成独立语句。
- Task 3 的红灯按原文到不了链接错误：头文件里没有声明时先停在编译错误 C3861。要先加头文件声明再构建，才是 LNK2019。计划已补记。
- Task 6 的顶层 `CMakeLists.txt`：main 上 `wellbore_identity_tests` 不在 `foreach(test_name …)` 那一行里，而是单独 `add_executable`（分支把它挪进了那一行）。按原文改会重复定义目标。计划里的整行已改为不含它。
- Task 6 的 20 文件清单漏了 `cmake/PaleoDataServiceConfig.cmake.in`：没有它，`vdb/CMakeLists.txt` 的安装与导出只接了一半，`find_package(PaleoDataService COMPONENTS vdb_exchange)` 找不到目标。已从分支带过来（21 个文件），并实测安装加消费方链接通过。
- Task 6 带过来的严格 LAS 2.0 模式与 SEG-Y 解码在这条分支上原本没有测试：分支的 `tests/vdb_codec_tests.cpp` 整份依赖任务库。其中与任务库无关的用例已单独放成 `tests/vdb_binary_decode_tests.cpp`。
- 引擎的必填字段是编解码器实际强制的集合（A01 `Required` 与 A02“必填”合并），PR-C、PR-D 计划原先的表有出入：`Wellbore_Name` 在 VDB_3、VDB_4 必填，VDB_3、VDB_16 的 `MD` 必填；写出时层顶的键是 `MD`，`Top_MD` 只在读入时是别名。读取时必填与小数位同样强制，没有放宽开关，验收前要拿平台真实导出的文件对一遍。两份计划已订正。

**实施中的订正（2026-12-12，PR-C Task 5 / 5b 独立审查，代码已改、计划已同步）**

- 资源查询的对象筛选（`bos`）传对象名称（也就是资源行上的 `bo`），不传平台内部的对象 id。模拟器的资源列表按 `item["bo"] not in objects` 过滤（`vendor/vdb-simulator/store.py`），传 id 一行也查不到。对象下拉框回填的也是名称。
- 一轮查询按勾选的对象类型拆成多条，各查各的第 N 页，结果按发出顺序合并。页数取各查询页数的**最大值**（实现里曾把各查询的总数相加再除以页大小，翻到后面是空页）；平台没给总数时，只要有一条查询的页是满的，就还允许往后翻。
- “工程坐标系”的换算按 §6.4 逐个文件执行，只看目标坐标系选没选。来源依次取该行的 `Horizontal_coordinate_system`、经纬度行的 EPSG:4326、资源行上的坐标系，三处都没有时这个文件失败并写明原因，不按原坐标放行。实现里曾在资源行没有坐标系时整批跳过换算，已改。
- 换工程时资源表的状态列按当前工程的下载传输记录整表重设。实现里原来只在一次下载结束时往状态列里加，上一个工程的结果会留到下一个工程，“定位”会带着上一个工程的资产号去选。面板和下载页不读传输存储，由接线层把记录推给它们。
- 面板和下载页不持有编排对象，只有设置接口和信号；编排、传输存储由 `connectVdbPanel`（`src/ui/vdb/vdbpanelwiring.{h,cpp}`）接，与“视图只发信号”一致。

**实施中的订正（2026-12-12，PR-C Task 7 离屏截图验收，代码已改、计划已同步）**

- §5.2 的三栏是按中央标签页的宽度排的（1600 宽的窗口里面板约 1370 宽）。没有工程时面板是右侧的普通停靠栏，停靠管理器只给三百多像素宽，并且有「侧栏不得把中央区挤到不足窗口一半」的既有纪律（R7 #886），所以不去撑停靠栏宽度：可用宽度不到 980 px 时，筛选、数据集、资源清单上下排，操作条的三个按钮折到第二行；宽度够了恢复并排。
- 资源清单的七列（勾选、资源名称、对象、数据集、坐标系、状态、定位）在上面这个宽度下一次看全、不出横向滚动条：勾选列只放一个复选框，名称列拿剩余宽度，其余几列按各自最长的内容定宽。

**实施中的订正（2026-12-12，PR-C Task 7 真实桌面验收，代码已改、计划已同步）**

- §5.3-4 的「目标坐标系默认工程坐标系」在实现里一直没有生效：重设下拉框之后按上次的取值找回选项，上次的取值是空串时正好命中「沿用来源」。改为区分「用户选过」和「还没选过」：没选过落在「工程坐标系」，选过保留用户的选择，关工程之后回到默认。
- 「工程坐标系」指导入数据存放用的坐标系，即工程大地参考为 `crs` 时的 `sourceCrs`（与导入器、工程装配、图件导入同一个口径），不是画布的显示坐标系（新建工程默认 EPSG:3857）。装配里曾把画布坐标系当成工程坐标系交给编排：井位先被换到画布网格、再被导入器换回工程网格，来回一趟字节对不上，同一份数据会生成新版本。已改。

**实施中的订正（2026-12-13，PR-D Task 1-4，代码已改、计划已同步）**

- §5.4 第 8 步的暂存目录不是随作业销毁的临时目录：失败和待核对的记录要留着文件重试，所以出站文件放工程数据卷上的固定目录 `artifacts/staging/vdb-out`（与下载暂存同一处），文件名是「井名-数据集-资源号末 8 位」，成功才逐个清掉；记录里存工程相对路径。
- §5.4 第 8 步「达到 4 GB 的不上传」：上限取 4,000,000,000 字节——引擎从这个大小起要求分片方案，一期不接分片（第 12 节）。
- 平台不按条目顺序返回提交的日志号：一批多条时先整批记在记录的 `submitLogIds` 里，轮询带回资源号之后再各归各（写进 `conversionLogId`）。
- §6.3 时深：Paleo 的时深读取面不直接给海拔垂深，`TVDSS` 由补心海拔减垂深折算。缺补心海拔、或时深表只有 MD 没有垂深的井，「时深」在工程选择里置灰并写明缺哪一样，一期传不了。
- §6.3、§6.4 井头坐标系：`Horizontal_coordinate_system` 写工程坐标系编码的前提是井位已经在工程坐标系里（导入时换算过）；没有换算过的写井自己声明的来源坐标系，两处都没有就不写 X、Y，这口井的井头不可上传。来源坐标本来就是度的井只写经纬度，不写 X、Y 和坐标系；单位是英尺的一期不传井头。
- §6.3 井筒名：Paleo 的分层没有井筒名，预填井名，清单里可改。
- §6.1 测井：原件不是 LAS 的转 LAS 2.0；深度基准不是 MD 的转出来是错的，拒掉并写明基准。
- §5.4 第 5 步的补填不止层底和地层级别：对象名称、井筒名、工区、层底 MD、地层级别都是预填值、都可改，「应用」写到选中的行（多选时空着的不改）。地层级别是下拉框（界、系、统、组、段、亚段）。
- §5.4 第 4 步「可预览」：预览把这一条将上传的文件生成到临时目录，显示开头 64 KB；不上传、不登记记录。
- §5.4 第 3 步的工程选择是非模态对话框，同一时刻只开一个。
- §5.4 的布局在窄停靠栏里（同 §5.2 的订正）：上传页默认按最窄摆（数据集树在清单上面，页头、补填表单折行），可用宽度到 980 px 才并排。页栈的最小宽度取各页的最大值，没显示过的页也按最窄摆，否则整个面板会被撑宽。
- §5.4 第 7 步、§5.5 的确认：提交、核对前的确认经一个可注入的应答函数（`VdbConfirm`）进页面，产品里是 `PaleoNotify` 的模态确认。
- §5.4 的执行：一趟上传结束清单清空，留一句结果；要再传得从「从项目添加」重新选（每趟上传在平台上都是新的资源）。
- §5.5 记录页：「重试」只给上传记录（下载记录没有重试）；提交之后停住（提交中、上传转换中）的记录给的是「重新查询」；两个核对按钮点了都先确认。
- §5.7 的阶段文案：界面上的文字是 待上传、上传中、待提交、提交中、上传转换中、上传成功、待复核、失败、已取消——「已上传待提交」显示为「待提交」，「结果待核对」显示为「待复核」。
- 重试不保留直发的目标软件和接收人：记录里不存这两项，重试（含「确认平台未收到，重新提交」）是一次常规回传。

**实施中的订正（2026-12-13，PR-D Task 6 真实壳上的验收，代码已改、计划已同步）**

- §6.3、§6.4 井头坐标系还有一种情形：井下载进一个还没有大地参考的工程时，导入器把井位记成「未换算」，井实体上也不存来源坐标系（来源坐标系只记在这一版数据的元数据上）；工程重开后从数据收养了坐标系（kind 是 crs）。这种井的井头原先传不了（「缺坐标系」）。已改：工程的大地参考是从数据收养的坐标系时，X、Y 按工程坐标系写——经纬度正是拿它由 X、Y 正算的。边界：一个还没有大地参考的工程里先后进了两种坐标系的井位、之后工程只收养了其中一种，另一种井的 X、Y 会被按收养的那一种写出去；根因是井实体上不存来源坐标系。
- 装配（`src/app/vdbwiring.cpp`）原先只把「大地参考是否完整」交给编排，没把大地参考本身交过去：井位没有存下的经纬度时，编排算不出经纬度。已改。
- 首次上传时提交的条目没带资源名（重试的路径从记录里读、有），引擎在提交前查条目形状，整批拒以「Invalid or duplicate submission resource」。离线测试的假平台原先不查这个形状，所以只有对着真实模拟器才看得见；假平台已照引擎的规则查。资源名的口径：测井是文件名，其余是「井名 VDB_x」。
- 关工程时开着的「从项目添加」收掉（它挂在面板下，不随面板收起）。
- §7 的归位规则（上传中 → 待上传）只在应用重启、存储重开时走；关工程时编排先把提交之前在途的上传归为「已取消」。两条路都在记录页给「重试」。
- 任务面板里的终态排在下一次事件循环才落下（`PaleoTask::finishExternal` 是排队调用）：`uploadFinished` 之后马上读任务状态还是「运行中」。

**实施中的订正（2026-12-13，PR-D 合入前目检窄布局，代码已改、计划已同步）**

- 上面「页栈的最小宽度取各页的最大值，没显示过的页也按最窄摆」作废，改成三条：页面栈的最小尺寸只看当前页；页面藏起来之前回到上下排（Qt 切到某一页时先于它的 `showEvent`、按它当时的最小尺寸摆外层）；并排还是上下排判的是页面拿到的宽度（外层有滚动区看可视区，没有看页面栈的宽度），不看页面自己的宽度——藏着的页那是上一次的。原先停在「上传」「传输记录」页签时，藏着的「下载」页还按并排算最小宽度（近千），停靠栏里整个面板被撑宽、出横向滚动条，收不窄；上下排的上传页高，藏着时同样顶着面板的最小高度。
- 三个页面（下载、上传、传输记录）的空态说明是折行文字：布局里不给居中对齐标志（带对齐的条目只拿一行的高度，窄下来折出的行会被裁），上下居中交给两段弹力。传输记录页一直没有记录时也要写空态文字（原先行列表前后都是空的，走了「行没变」的近路，页面是白的）。
- 改排之后页头、清单、页面各自那层布局的缓存要显式作废，再各自由 `updateGeometry()` 通知外层；只作废子布局时外层按旧的缓存摆窗口。
- 页面栈对外的尺寸（最小尺寸、尺寸提示、按宽度的高度）都只看当前页：面板布局里给页面栈用的是只问当前页的条目。当前页换了、当前页自己要重排时，面板 `updateGeometry()` 告诉外面——面板套在滚动区里（停靠栏、中央标签页都是这样），滚动区按面板报的高度定滚动条，页面自己发的通知到不了那么远。原先矮的「传输记录」页带着上下排的下载、上传页的高度，底下空出一截，还出纵向滚动条。
- 窄停靠栏、中央标签页（在真实壳里量过，2026-12-13）：默认 320 宽的停靠栏可视区 306 px，三个页签的面板最小宽度是 292 / 294 / 156 px，都不出横向滚动条；上下排时面板最小高度 682 / 666 px，停靠栏比它矮就上下滚。开着工程时面板在中央标签页里：主窗口的最小尺寸是 130×169，不随面板变；标签页不到 980 宽就上下排，照样放得下；比面板的最小宽度还窄、窗口压到 600 高，页面在标签页里滚，窗口照办。 已知、未改，待用户定：窄停靠栏里的传输记录页只看得到前三列（计划「需用户知悉」第 11 条）。

**实施中的订正（2026-12-13，PR-D 截图验收之后，代码已改、计划已同步）**

- §5.5 记录页「待复核」那一行的错误格显示中文说明（与 `VdbErrorKind::SubmissionUnknown` 的界面文案同一句：「平台可能已收到提交，但响应丢失；请先核对传输记录，不要直接重发。」），引擎的英文原文挪到这一格的悬浮提示里。这一行要用户在两个按钮里做选择，原先第一眼看到的是引擎原文（`Submission outcome unknown; …`），还被省略号截断。其余的行照旧显示原文：§8 对平台转换失败写的是「显示平台返回的错误类型与原文」，没有动——别的失败行里引擎的英文原文照样会出现，要不要一并改成按类型给中文说明，见计划「需用户知悉」第 12 条。
- §5.5 两个核对按钮所在的「操作」列按这一格的实际宽度加宽（只加不减）。原先写死 300 px，产品主题下两个按钮合计 311 px：格子比内容窄，布局把两个按钮都压扁，末字被切掉。

## GSTACK REVIEW REPORT

| Review | Trigger | Why | Runs | Status | Findings |
|--------|---------|-----|------|--------|----------|
| CEO Review | `/plan-ceo-review` | Scope & strategy | 0 | — | — |
| Codex Review | `/codex review` | Independent 2nd opinion | 0 | — | — |
| Eng Review | `/plan-eng-review` | Architecture & tests (required) | 2 | CLEAR | 25 issues, 0 critical gaps |
| Design Review | `/plan-design-review` | UI/UX gaps | 0 | — | — |
| DX Review | `/plan-devex-review` | Developer experience gaps | 0 | — | — |

- **OUTSIDE VOICE:** Codex CLI 未安装，外部意见由独立子代理给出（同一模型，不是跨模型）。共 10 条发现，其中 3 条 P1 是四节评审遗漏的：编解码档案没有来源、井头上传必填的经纬度没有来源、抽取的测试不能原样带。三条都已并入正文修订。外部意见与评审结论没有冲突。
- **VERDICT:** ENG CLEARED — ready to implement

NO UNRESOLVED DECISIONS
