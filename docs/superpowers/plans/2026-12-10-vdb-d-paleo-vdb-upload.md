# VDB 上传闭环（Paleo，PR-D）实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 从当前工程挑出井头、分层、井斜、时深、测井，按 VDB 字段目录生成出站文件并校验，上传、分批提交、轮询到终态；必填字段预填且可改，提交前确认一次；传输记录页可取消、重试、核对。做完后一期五类数据双向闭环。

**Architecture:** 沿用 PR-C 的同一张映射表：适配器补“表格 → 线格式记录”的上传方向，网关的 `encode` 按字段目录与标准档案做最后一道校验。`VdbExchangeWorkflow` 加上传编排：出站暂存、逐条上传、128 条一批提交、轮询、落记录。上传不可撤回，所以每条记录带固定资源号，提交前确认，“提交结果未知”不自动重发。界面加三个：上传页、工程选择对话框、接收人对话框，外加传输记录页。

**Tech Stack:** C++20 / Qt6（Widgets、Test）/ CMake + Ninja + MSVC 2022 / QTest。

设计依据：`docs/superpowers/specs/2026-12-10-vdb-exchange-panel-design.md` §5.4、§5.5、§5.7、§6.1、§6.3、§6.4、§7、§8、§9、§10；§14 U5、U6。前置：PR-A、PR-B、PR-C 已合入。

**代码完备度：** 与 PR-C 相同——接口和跨层契约是完整代码（带 `<!-- file: 路径 -->` 标记的块），实现体在执行时按“先测试、再实现、再跑通”补齐，计划给出文件、行为约束、测试用例和要照着写的现成文件。

---

## 预备知识（执行者必读）

**上传必填字段（2026-12-10 逐表核对字段目录 `vdb_field_catalog.cpp`，与设计 §6.3 一致）**

| 数据集 | 编解码器强制的必填 | 小数位 | Paleo 来源 |
|---|---|---|---|
| 井头 VDB_1 | `Well_Name`、`Longitude`、`Latitude`（`Wellbore_Name` 缺了会由 `Well_Name` 自动补） | 经纬 6；X/Y 4；KB、Drilled_MD、Bottom 2；日期 `yyyy-MM-dd` | 井名；经纬度见下；工程网格 X/Y；KB；Drilled_MD；井底；井型 |
| 井分层 VDB_3 | `Well_Name`、`Wellbore_Name`、`Strata_Name`、`STRATA_LEVEL`、`MD`、`Bottom_MD`、`Longitude`、`Latitude` | 深度 2；经纬 6 | 井名、井筒名、层名；层顶 `MD`；层底与级别见下；经纬度同井头 |
| 井斜 VDB_4 | `Well_Name`、`Wellbore_Name`、`MD`、`INCL`、`AZIM` | MD 2；角度 6 | 测斜站表 |
| 时深 VDB_16 | `Well_Name`、`MD`、`TVDSS`、`TWT` | 深度 2；TWT 4 | 时深表 |
| 测井 VDB_5 | 原始 LAS | — | 原件是 LAS 就原样上传，否则 `LasWriter::writeLasFile` 转 LAS 2.0 |

- 上表的必填是编解码器实际强制的集合：A01 的 `Required` 与 A02 的“必填”合并（`vdbWireFieldRule(field).required()`，PR-A Task 3 质量审查逐行核实）。缺任何一个，该条写出被拒于 `VdbMissingField`。
- 层顶在线格式里的键是 `MD`：`Top_MD` 只在读取时被当作 `MD` 的别名，写出时带 `Top_MD` 报 `VdbFieldBinding`。
- `Wellbore_Name` 在 VDB_3、VDB_4 是必填（A01 第 25、37 行），出站记录每条都要带。

- 经纬度：井位带 `projectLon` / `projectLat`（`catalog->entityById(wellId).extra`）就直接用；否则用工程大地参考由 X、Y 正算（`applyGeoreference`，`src/metadata/paleoprojectfile.h`）。两样都没有，该井的井头和分层不能上传。
- 层底 `Bottom_MD`：有显式层底界用层底界；否则取同井其下最近一个层顶的 MD；都没有留空，界面上标红，补填后才能提交。
- `STRATA_LEVEL`：设计 §6.3 写的预填值是“层”，但编解码器只接受 界、系、统、组、段、亚段，“层”会被拒。本计划预填“组”，**等用户确认**（见文末）。
- 层顶 `MD` 是编解码器的必填项（A01 第 27 行 `Required`）；Paleo 的分层没有层顶也没有意义：适配器拒绝缺层顶 MD 的行。
- 上传的 `Horizontal_coordinate_system` 写工程坐标系编码，`Coord_Units` 写 `m`。
- 一期深度按米、时间按毫秒、角度按度，传输记录里写“单位按标准档案假定”。

**几条硬约束**

- 每条上传记录一个固定资源号 `paleo-` 加 UUID，第一次生成后写进传输记录，重试沿用。同一内容再次手动上传视为新记录。
- 提交 128 条一批。单文件达到 4 GB 不上传，提示“一期不支持超过 4 GB 的文件”。
- `submit` 的结果是 `SubmissionUnknown` 时（应答丢了，平台可能已收到），记录标“结果待核对”，不自动重发。
- 已上传未提交的文件，重试时复用文件 ID；平台回“文件不存在”才重传一次。
- 成功后出站暂存文件清除；未成功和待核对的保留，供重试。

**层约束**：同 PR-C。新增的界面文件都在 `src/ui/vdb/`，进 `paleo_ui_vdb`；编排增补进 `paleo_workflow_vdb`；适配器增补进 `paleo_io`。

---

## 文件结构

| 文件 | 动作 | 职责 |
|---|---|---|
| `src/io/vdbwellrecords.{h,cpp}` | 修改 | 上传方向：Paleo 行 → 线格式记录；必填缺失的检查 |
| `src/workflow/vdbexchangeworkflow.h`、`_upload.cpp`、`_prefill.cpp` | 修改 / 新建 | 上传编排、必填预填 |
| `src/ui/vdb/vdbuploadpage.{h,cpp}` | 新建 | 上传页 |
| `src/ui/vdb/vdbprojectpicker.{h,cpp}` | 新建 | 从工程添加（按井分组，缺必填的置灰并写原因） |
| `src/ui/vdb/vdbreceiverdialog.{h,cpp}` | 新建 | 接收人（可搜索复选列表） |
| `src/ui/vdb/vdbtransferspage.{h,cpp}` | 新建 | 传输记录页：取消、重试、两个核对操作 |
| `src/ui/vdb/vdbexchangepanel.{h,cpp}`、`vdberrortext.{h,cpp}` | 修改 | 换上真的上传页和记录页；上传阶段的文案 |
| `tests/tst_vdbwellrecords.cpp`、`tst_vdbexchangeworkflow.cpp`、`tst_vdbpanel.cpp`、`tst_vdbgateway_contract.cpp` | 修改 | 加用例 |

---

## Task 0: 分支与基线

- [x] 从 `origin/master` 开 `codex/vdb-exchange-upload`（PR-C 已合入）。依赖、子模块、重构建锁同 PR-B 的 Task 0。（叠在 PR-C 的分支上开的，见下面的执行记录）
- [x] 基线：`paleo-dev.ps1 build` 通过；`ctest -R "^tst_vdb"` 全绿。（没有另跑，见下面的执行记录）

执行记录（2026-12-12）。与计划的两处出入：

1. 分支不是从 `origin/master` 开的：PR-C 还没合入，`codex/vdb-exchange-upload` 叠在 PR-C 的 `c6a1e772` 上，用同一个工作树 `paleo_wt_swarm\vdb-exchange`。整条栈（`codex/vdb-exchange-base` → `codex/vdb-exchange-download` → `codex/vdb-exchange-upload`）都带着 Data_service 的本地指针（PR #31 没合、指针没重做），指针重做之前都不能推。
2. 基线没有另跑：PR-C 收尾时在 `c6a1e772` 上跑过的 12 个 VDB 测试（190 项）就是起点。

---

## Task 1: 适配器补上传方向

**Files:**
- Modify: `src/io/vdbwellrecords.h`、`src/io/vdbwellrecords.cpp`
- Modify: `tests/tst_vdbwellrecords.cpp`

- [x] **Step 1: 写失败测试**

加到 `tests/tst_vdbwellrecords.cpp`：

| 用例 | 断言 |
|---|---|
| `wellHeadRecordsCarryRequiredFields` | 一行井头转出的记录含 `Well_Name`、`Longitude`、`Latitude`、`X`、`Y`、`KB`、`Drilled_MD`、`Horizontal_coordinate_system`、`Coord_Units = m`；经纬保留 6 位小数 |
| `wellHeadWithoutCoordinatesIsRefused` | 没有经纬度的井：返回空并给出“缺经纬度”，不生成半条记录 |
| `stratigraphyRecordsPrefillBottomAndLevel` | 两个层：第一条没有显式层底，预填为下一条的层顶；最后一条没有可取的层底，`Bottom_MD` 为空值；`STRATA_LEVEL` 是“组” |
| `surveyRecordsDropIncompleteStations` | 三个站里缺 `INCL` 的那个不生成记录，另外两个照常 |
| `timeDepthRecordsDropIncompleteRows` | 缺 `TVDSS` 或 `TWT` 的行不生成记录 |
| `recordsRoundTripThroughTheCodec` | 上传方向生成的记录经 `VdbGateway::encode` 写出、再 `decode` 读回，承载字段逐一相等 |
| `uploadOutputIsDeterministic` | 同一批行生成两次，编码后的文件逐字节相同 |

- [x] **Step 2: 实现上传方向**

`src/io/vdbwellrecords.h` 在下载方向四个函数之后追加：

```cpp
// ---- 上传方向：Paleo 行 → 线格式记录 ----
// missing 收下不能上传的原因（“第 2 层：缺层底 MD”）；有任何缺失就不生成那条记录。
// longitude / latitude 是必填，调用方负责先算好再传进来；没有就别调（见 missingHeaders）。
QVector<VdbWireRecord> wellHeadRecords(const QVector<WellHeadRow> &rows, const QString &projectCrs,
                                       const QVector<QPair<double, double>> &lonLat, QStringList *missing);
QVector<VdbWireRecord> stratigraphyRecords(const QVector<StratigraphyRow> &rows,
                                           const QHash<QString, QPair<double, double>> &lonLatByWell,
                                           QStringList *missing);
QVector<VdbWireRecord> surveyRecords(const QString &well, const QVector<SurveyStation> &stations, QStringList *missing);
QVector<VdbWireRecord> timeDepthRecords(const QString &well, const QVector<TimeDepthRow> &rows, QStringList *missing);

// 层底预填（设计 §6.3）：显式层底优先；否则取同井其下最近一个层顶；都取不到返回 false。
bool prefillBottomMd(QVector<StratigraphyRow> *rows);
```

实现约束：数值按字段目录的精度定点输出（`formatNumber`）；缺必填值的记录不生成，原因写进 `missing`；`StratigraphyRow::level` 为空时填 `组`；`Horizontal_coordinate_system` 写传入的工程坐标系编码，空字符串时同样算缺失。

- [x] **Step 3: 构建、通过、提交**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbwellrecords
ctest --test-dir /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build -R "^tst_vdbwellrecords$" --output-on-failure
git add src/io/vdbwellrecords.h src/io/vdbwellrecords.cpp tests/tst_vdbwellrecords.cpp
git commit -m "feat(io): VDB 适配器补上传方向，必填字段预填与缺失检查"
```

执行记录（2026-12-12，提交 `8f5bc89c`；我直接实现，按“先测试、再实现、再验证”）。上面的代码片段是计划原样，提交的代码以仓库为准，出入如下：

1. `surveyRecords` 多一个井筒名参数：VDB_4 的 `Wellbore_Name` 是必填，编解码器不会替它补。`timeDepthRecords` 同样加了井筒名参数（VDB_16 可省，给了才写）。
2. 数值先按字段目录的精度取整再交出去：编解码器按小数位拒收（`VdbFieldPrecision`），不取整的话合法数据也会被拒。
3. 井头：行自己声明了坐标系时以行为准，否则写传入的工程坐标系编码。坐标单位是度的行只写经纬度，不写 X、Y、井底和坐标系。
4. `prefillBottomMd` 返回 false = 还有层没补上层底（最深的一层，要用户在清单里补填）；“其下”要求层顶严格更深。
5. `missing` 里的序号是行在输入里的位置（1 起），每次调用先清空。
6. 测试拿真正的编解码器当尺子（`tst_vdbwellrecords` 另链 `paleo_services_vdb`）：出站记录写得出、读回逐字段相等；适配器拒掉的原因与编解码器的拒收理由对得上。

测试：计划列的 7 个用例名全部落地（`tst_vdbwellrecords` 共 24 项）。验证见 Task 3 执行记录末尾（Tasks 1–3 一起验的）。

---

## Task 2: 上传编排

**Files:**
- Modify: `src/workflow/vdbexchangeworkflow.h`
- Create: `src/workflow/vdbexchangeworkflow_upload.cpp`、`vdbexchangeworkflow_prefill.cpp`
- Modify: `tests/tst_vdbexchangeworkflow.cpp`

- [x] **Step 1: 写失败测试**

加到 `tests/tst_vdbexchangeworkflow.cpp`（假网关；模拟器故障开关的用例在 `tst_vdbgateway_contract` 里，见 Task 3）：

| 用例 | 断言 |
|---|---|
| `prepareListsUploadableWells` | 一口五类数据齐全的井加一口没有经纬度的井：前者五类可上传，后者井头与分层被拒且原因写明“缺经纬度”，井斜、时深、测井仍可上传 |
| `requiredFieldsArePrefilledAndEditable` | 分层的层底与级别有预填值；调用方改写后，出站文件里是改写后的值 |
| `submitRequiresConfirmation` | 没有确认就调提交：不产生任何上传调用，返回 0 |
| `uploadRunsInBatchesOf128` | 300 条记录：提交被调用 3 次，批次大小 128、128、44 |
| `retryReusesFileIdAndResourceId` | 第一次提交失败：重试时上传调用 0 次（文件 ID 复用），提交里的资源号与第一次相同 |
| `lostReplyBecomesNeedsReview` | 提交返回 `SubmissionUnknown`：记录阶段是 `NeedsReview`，没有第二次提交 |
| `oversizedFileIsRefused` | 伪造大小达到 4 GB 的文件：该条 `Failed`，原因含“4 GB”，没有上传调用 |
| `cancelKeepsUploadedFiles` | 第二个文件上传后取消：两条记录一条 `Cancelled`、文件 ID 已记，重试不重传 |
| `cancelAfterSubmitKeepsSubmittedRecords` | 提交返回日志号之后取消：记录是 `Submitting`、日志号已记，没有一行变成 `Cancelled`；重试只按日志号重新轮询，上传和提交调用都是 0 次 |
| `successfulUploadClearsStaging` | 成功后出站暂存目录里对应文件被删除；失败和待核对的保留 |

- [x] **Step 2: 实现上传编排**

`src/workflow/vdbexchangeworkflow.h` 加（`downloadAndImport` 之后）：

```cpp
  // ---- 上传 ----
  // 列出当前工程可上传的条目，按数据集分组；缺必填来源的条目带原因。
  struct Uploadable {
    QString wellId, wellName, wellboreName, dataset; // dataset = VDB_1 / VDB_3 / VDB_4 / VDB_16 / VDB_5
    QString displayName;
    bool available = false;
    QString reason; // 不可上传的原因；可上传时为空
  };
  QVector<Uploadable> listUploadable(QString *error) const;

  // 预填与补填：生成出站前的清单，必填字段带预填值；调用方可以改。
  struct UploadItemInput {
    QString wellId, wellName, wellboreName, dataset;
    QString workArea;              // 对象（工区）；空 = 用井名
    double bottomMd = 0;           // 仅分层：层底 MD（预填值，可改）
    bool hasBottomMd = false;
    QString strataLevel = QStringLiteral("组"); // 仅分层：地层级别（预填值，可改）
  };
  struct UploadPreparation {
    QVector<VdbUploadItemInput> items;
    QStringList blockers; // 没补齐的必填项，例如“井 A-1 分层：缺层底 MD”；非空时不能提交
  };
  UploadPreparation prepareUpload(const QVector<Uploadable> &chosen) const;

  // 提交前必须经过确认（设计 §14 U6）。confirmed 为 false 时不做任何上传并返回 0。
  // 返回作业号，同时登记一个任务。
  qint64 upload(const QVector<UploadItemInput> &items, const QString &receiverSoftware,
                const QStringList &receivers, bool confirmed);
```

`vdbexchangeworkflow_upload.cpp` 的实现约束：

- 出站暂存目录用 `paleo::managedpath::temporaryDirectory(projectDir, "vdb-out")`；路径写进记录的 `stagingPath`（工程相对）。
- 每条先写记录（阶段 `PendingUpload`，分配资源号 `paleo-` + `QUuid::createUuid().toString(QUuid::WithoutBraces)`），再生成文件：井头、分层、井斜、时深走适配器上传方向加 `VdbGateway::encode`；测井按原件是否 LAS 决定原样拷贝或 `LasWriter::writeLasFile`。编码失败（规则代号原文）该条 `Failed`，不上传。
- 上传前查大小；达到 `4LL * 1024 * 1024 * 1024` 的不上传。
- 上传成功的文件 ID 先落记录（`UploadedAwaitingSubmit`），再做提交。重试时读记录：有文件 ID 就不重传；平台回文件不存在时重传一次。
- 提交 128 条一批，`submit` 之前先 `validateSubmission`；结果里的日志号写回各条记录（`Submitting`）。
- 提交被平台受理之后，结果不能被迟到的取消改写（PR-B Task 5：引擎原样回报作业的返回值）。提交单独成一个引擎作业：它的完成回调里先把日志号写进各条记录（`Submitting`），再起轮询作业；完成回调若报 `Cancelled` 或 `SubmissionUnknown` 而会话里已经有日志号，仍按 `Submitting` 写，不写 `Cancelled`。
- `submit` 在途被取消时引擎抛 `SubmissionUnknown`（不是 `Cancelled`，PR-A Task 2b），所以取消落在提交在途与应答丢失同路：记录进 `NeedsReview`，由用户在平台侧核对（`lostReplyBecomesNeedsReview` 覆盖这两种来源）。
- 提交被受理之后取消，只是停止轮询：记录保持 `Submitting`，不写成 `Cancelled`；之后“重试”只是按已有日志号重新轮询，不上传也不重新提交。
- 轮询沿用下载的退避（1 秒起、翻倍、封顶 30 秒，总超时 30 分钟）。`Success` → `UploadSucceeded` 并清除暂存；`Fail` → `Failed`，记平台的 `errorType`、`errorText`。
- `SubmissionUnknown` → `NeedsReview`，绝不自动重发。
- `vdbexchangeworkflow_prefill.cpp`：`listUploadable` 与 `prepareUpload`，数据来自 `ProjectDataFacade`（`wells()`、`topsFor()`、`trajectoryFor()`、`tdTableFor()`）和 `WellLogSet::wellLogFiles`；经纬度按“预备知识”的规则取。
- 传输记录页的两个核对操作：`resolveNeedsReview(id, bool platformReceived)`——`false` 重新提交（沿用资源号和文件 ID），`true` 标记 `UploadSucceeded`。都由用户在平台侧核对后触发。

- [x] **Step 3: 构建、通过、提交**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbexchangeworkflow
ctest --test-dir /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build -R "^tst_vdbexchangeworkflow$" --output-on-failure
git add src/workflow/vdbexchangeworkflow.h src/workflow/vdbexchangeworkflow_upload.cpp src/workflow/vdbexchangeworkflow_prefill.cpp tests/tst_vdbexchangeworkflow.cpp cmake/extra-vdb.cmake cmake/module-sources.json
git commit -m "feat(workflow): VDB 上传编排，必填预填、分批提交、结果待核对不自动重发"
```

执行记录（2026-12-12，提交 `31950e13`）。上面的代码片段和实现约束是计划原样，提交的代码以仓库为准，出入如下：

1. 上传的用例另开 `tests/tst_vdbexchangeworkflow_upload.cpp`（假平台、夹具和十几个用例近千行，不散进下载编排的测试里）：夹具 `tests/vdbexchangeworkflow_testfixture.h`（`BasicHarness<Workflow>`），假平台 `UploadFake` 复用下载的 `FakeWorkflow`。计划列的 10 个用例名全部落地，另加 7 个（第 11 条）。Task 5 Step 2 的 `projectCloseCancelsUpload` 也在这份里。
2. 结构：`UploadJob`、`UploadItem`、`UploadOutcome` 的定义只在 `vdbexchangeworkflow_upload.cpp`。主文件里几处要看在途上传作业的（进度、取消、停作业、任务）经 `uploadProgress` / `cancelUploadJob` / `uploadEngineJobs` / `uploadTasks` / `uploadJobOfTransfer` 进去，不碰作业内部；工程线程只读作业发出之后不再变的两份清单。
3. 出站文件分两步，都是可替换落点：`outboundSource`（工程线程，从工程读出一条上传项的内容，只放普通值）和 `writeOutbound`（传输线程，写平台要的文件）。记录的改动不在传输线程直接落笔，经 `job->outcomes` 带回工程线程统一写，同一轮里的先后也就有了确定的次序。
4. 出站暂存目录不用 `managedpath::temporaryDirectory(projectDir, "vdb-out")`：临时目录随时可能被清掉，而失败和待核对的记录要留着文件重试。改成工程数据卷上的固定目录 `artifacts/staging/vdb-out`（与下载暂存同一处），不随作业销毁；文件名是 `<井名>-<数据集>-<资源号末 8 位>.json|.las`（同名井再传不覆盖上一次的）；记录里存工程相对路径，成功才逐个清掉。
5. 单文件上限是 4,000,000,000 字节（引擎从这个大小起要求分片方案，一期不接分片），不是 4 GiB。
6. `VdbTransferRecord` 加 `submitLogIds`：平台不按条目顺序返回日志号。一批多条时先整批记在这个列表里，轮询带回资源号之后再对回各条、写进 `conversionLogId` 并清空列表。
7. 关工程时的归位与计划相反：提交之前被打断的记为“已取消”（文件号留在记录里，重试不重传），计划写的是回到“待上传”。提交之后手里没有日志号的记为“待复核”；提交之后手里有日志号的保持“提交中”，存储重开时仍可查询；其余保持。见文末“需用户知悉”第 4 条。
8. 提交之后取消只是停止轮询，记录停在“提交中”；之后“重试”只按已有日志号重新查询（不上传、不重新提交）。重试一律是一次普通上传：记录里不存直发的目标软件和接收人。
9. 预填：井筒名预填井名（Paleo 的分层没有井筒名）。时深的海拔垂深 Paleo 的时深读取面不直接给，由补心海拔减垂深折算（TVDSS = KB − TVD），折不出来的行不生成记录；只有 MD 的时深表一期传不了。`STRATA_LEVEL` 预填“组”（见文末第 1 条）。
10. 井位经纬度：取导入时算好的 `projectLon` / `projectLat`，没有就用工程大地参考由 X、Y 正算（`setProject` 多一个 `const PaleoGeoreference *` 参数，编排留一份发起时的副本；`projectHasGeoreference()`）。来源坐标本来就是度的井只写经纬度；英尺一期不传井头。
11. 另加的用例：`projectCloseCancelsUpload`、`uploadedFilesCarryTheWellData`、`longitudeFallsBackToTheProjectGeoreference`、`platformConversionFailureIsRecorded`、`setupFailuresReachEveryItem`、`doubleClickStartsOneUpload`、`aWellInDegreesUploadsOnlyLongitudeLatitude`。
12. 非 LAS 的测井原件要转 LAS 2.0；深度基准不是 MD 的转出来是错的，拒掉并写明基准。

测试：`tst_vdbexchangeworkflow_upload` 17 个用例（19 项）；`tst_vdbtransferstore` 加一例（提交中而手里有日志号的记录，重开后保持可查询）。

---

## Task 3: 网关契约测试补上传链路（对着模拟器的故障开关）

**Files:**
- Modify: `tests/tst_vdbgateway_contract.cpp`

- [x] **Step 1: 写用例**

`Simulator` 加一个带参数的 `start(const QStringList &extraArguments)`，下面三个用例各用模拟器的一个故障开关（设计 §9）：

| 用例 | 模拟器开关 | 断言 |
|---|---|---|
| `simulatorUploadsAndSubmits` | 无 | `encode` 写出的井斜 JSON 经 `upload` 得到文件 ID；`validateSubmission` 通过；`submit` 返回一个日志号；轮询到 `Success` |
| `simulatorRejectsMissingMetadata` | `--require-metadata` | 缺平台必填元数据的提交：`validateSubmission` 返回 `InvalidInput`；补上后通过 |
| `simulatorLostSubmitReplyIsSubmissionUnknown` | `--lose-first-submit-reply` | 第一次 `submit` 返回 `SubmissionUnknown`；网关**不**重发；第二次由调用方显式发起时平台按记录返回同一个日志号 |
| `simulatorConversionErrorIsReported` | `--conversion-error` | 终态 `Fail`，`errorType`、`errorText` 是平台原文 |

- [x] **Step 2: 构建、通过、提交**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbgateway_contract
ctest --test-dir /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build -R "^tst_vdbgateway_contract$" --output-on-failure
git add tests/tst_vdbgateway_contract.cpp
git commit -m "test(services): VDB 网关契约补上传、必填元数据、应答丢失、转换失败四条链路"
```

执行记录（2026-12-12，提交 `d72b1102`）。出入如下：

1. `simulatorLostSubmitReplyIsSubmissionUnknown` 的后半句断言改了：计划写“第二次由调用方显式发起时平台按记录返回同一个日志号”，模拟器并不按资源号去重（再提交一次它照收）。“不重发、平台上只有一份”改成从模拟器的状态库里数：提交路由（`wire_audit`）1 次、该资源的上传日志（`logs`，`direction='up'`）1 条。审计行在应答掐断之后才写，要等它出现。
2. `simulatorUploadsAndSubmits` 多钉一条：状态行带回资源号——编排靠它把一批日志号对回各条。
3. `Simulator::start(const QStringList &extraArguments = {})`、`stateDatabase()`（`tests/support/vdbsimulatorfixture.h`）。契约测试为此链 `Qt6::Sql`，只读打开状态库（`QSQLITE_OPEN_READONLY`），用完撤连接。
4. `tests/tst_vdbgateway_contract.cpp` 到 983 行（预算 1000）：再加用例之前要拆。

验证（Tasks 1–3 一起，在 `d72b1102` 上）：10 个 VDB 测试 171 项（上传编排 19、存储 17、编排 24、目录 11、生命周期 8、面板 21、下载页 16、面板接线 20、记录 24、壳接线 11）加契约测试 22 项，全过；Source gates 50/50；clang-tidy 通过。

---

## Task 4: 界面——上传页、两个对话框、传输记录页

**Files:**
- Create: `src/ui/vdb/vdbuploadpage.{h,cpp}`、`vdbprojectpicker.{h,cpp}`、`vdbreceiverdialog.{h,cpp}`、`vdbtransferspage.{h,cpp}`
- Modify: `src/ui/vdb/vdbexchangepanel.{h,cpp}`、`vdberrortext.{h,cpp}`
- Modify: `tests/tst_vdbpanel.cpp`、`cmake/extra-vdb.cmake`

设计与文案照设计 §5.4、§5.5、§5.7。上传页的头：

<!-- file: src/ui/vdb/vdbuploadpage.h -->

```cpp
// 层：视图
#pragma once

#include <QHash>
#include <QList>
#include <QStringList>
#include <QVector>
#include <QWidget>

#include "../../workflow/vdbexchangeworkflow.h"
#include "vdbconfirm.h"

class QComboBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTableWidget;
class QTreeWidget;

namespace paleo::vdb {

using VdbUploadEntry = VdbExchangeWorkflow::UploadItemInput; // 清单里的一条
using VdbUploadable = VdbExchangeWorkflow::Uploadable;      // 工程里“这口井的这一类数据”能不能传

// 上传页（设计 §5.4）：页头（接收软件、接收人）、左栏数据集树、右栏待上传清单、补填与修改、底部操作条。
// 纯视图：清单的增删改在这里；挑哪口井、选接收人、生成文件、上传都只发意图，由接线层（vdbpanelwiring）
// 转给编排，状态全靠外部推进来。两个实现文件：这里是页头、数据集树和状态推进；清单、补填、操作条在
// vdbuploadpage_list.cpp。
class VdbUploadPage : public QWidget {
  Q_OBJECT
public:
  explicit VdbUploadPage(QWidget *parent = nullptr);

  void setCatalog(const VdbCatalogSnapshot &snapshot); // 上传侧的数据集、可直发的目标软件、接收人名单的取得情况
  void setUploadable(const QVector<VdbUploadable> &uploadable, const QString &error = {}); // 左栏每类的可上传数量
  void addItems(const QVector<VdbUploadEntry> &items, const QStringList &notes = {}); // “从项目添加”的结果
  void setItems(const QVector<VdbUploadEntry> &items); // 重设清单（换工程后清空时传空）
  void setTransfers(const QVector<VdbTransferRecord> &records); // 上传途中：各行的阶段取自当前工程的上传记录
  void setReceivers(const QStringList &userNames); // 接收人对话框的结果
  void setConnected(bool connected);
  void setProjectOpen(bool open); // 关工程：清单和说明都不留
  void setBusy(bool busy);
  void setConfirm(const VdbConfirm &confirm);
  void finishRun(const QVector<VdbUploadResult> &results); // 一趟上传结束：清单清空，留一句结果

  QVector<VdbUploadEntry> items() const;
  QString receiverSoftware() const; // 直发目标软件的编号；空 = 常规回传
  QStringList receivers() const;

signals:
  void pickRequested();                                 // “从项目添加”
  void receiversRequested(const QStringList &current);  // “接收人…”（选了直发才有）
  void itemsChanged(const QVector<VdbUploadEntry> &items);
  void previewRequested(const VdbUploadEntry &item);     // 预览这一条将生成的文件
  // 确认之后才发（设计 §14 U6）。receiverSoftware 空 = 常规回传；receivers 是接收人用户名。
  void uploadRequested(const QVector<VdbUploadEntry> &items, const QString &receiverSoftware,
                       const QStringList &receivers);

protected:
  void showEvent(QShowEvent *event) override;
  void hideEvent(QHideEvent *event) override; // 藏起来之前回到上下排
  void resizeEvent(QResizeEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  QWidget *buildHeader();
  QWidget *buildDatasetColumn();
  QWidget *buildList(); // 清单、补填与修改、操作条（vdbuploadpage_list.cpp）
  void reflow();        // 按可用宽度决定上下排还是并排（数据集树与清单、页头、补填表单）
  void relayout(bool stacked);
  void updateDatasetTree();
  void updateReceivers();
  void updateActions();      // 各按钮能不能用、不能用的原因；缺层底的条目标红
  void confirmAndSubmit();   // 先确认，确认了才发 uploadRequested
  void rebuildRows();        // 清单变了：重画各行
  void updateRow(int row);   // 一行的文字、状态格和颜色
  void loadForm();           // 选中行变了：把选中行的值填进表单
  void applyForm();          // 把表单里的值写到选中的行
  void removeSelected();
  QList<int> selectedRows() const;
  QString blockerOf(const VdbUploadEntry &item) const; // 缺层底的原因；不缺为空
  void clearItems();

  // “井|数据集|测井文件” → 当前工程的上传记录；清单的行按它对上自己的记录。
  static QString recordKey(const QString &wellId, const QString &dataset, const QString &versionId);
  static bool isStratification(const VdbUploadEntry &item);

  VdbConfirm m_confirm;
  QVector<VdbUploadable> m_uploadable;
  QString m_uploadableError;
  QHash<QString, QString> m_datasetNames; // 平台上传目录里的名称：typeCode → typeName
  QStringList m_authorized;               // 平台授权上传的 typeCode
  VdbError m_directDeliveryError; // 平台没给出可直发的软件和接收人时的原因
  QStringList m_receivers;
  QVector<VdbUploadEntry> m_items;
  QStringList m_notes; // 进不了清单的条目的原因
  QHash<QString, VdbTransferRecord> m_records;
  QWidget *m_scrollHost = nullptr; // 外层停靠栏滚动区的可视区
  // 先按上下排摆（最窄的摆法），显示出来时再按实际可用的宽度定：面板多半开在窄停靠栏里，第一帧就该是对的。
  bool m_stacked = true;
  QGridLayout *m_grid = nullptr;
  QGridLayout *m_headerLayout = nullptr;
  QGridLayout *m_form = nullptr;
  QList<QWidget *> m_formLabels, m_formWidgets; // 补填表单的标签与输入框，按次序
  QWidget *m_datasetColumn = nullptr;
  QWidget *m_list = nullptr;
  QComboBox *m_receiverSoftware = nullptr;
  QPushButton *m_receiversButton = nullptr;
  QLabel *m_receiversLabel = nullptr;
  QTreeWidget *m_datasets = nullptr;
  QPushButton *m_add = nullptr;
  QTableWidget *m_table = nullptr;
  QStackedWidget *m_content = nullptr; // 表与空状态
  QLabel *m_empty = nullptr;
  QLineEdit *m_objectName = nullptr;
  QLineEdit *m_wellbore = nullptr;
  QLineEdit *m_workArea = nullptr;
  QLineEdit *m_bottomMd = nullptr;
  QComboBox *m_strataLevel = nullptr;
  QPushButton *m_apply = nullptr;
  QLabel *m_blocker = nullptr;
  QLabel *m_summary = nullptr;
  QLabel *m_badge = nullptr;
  QPushButton *m_remove = nullptr;
  QPushButton *m_preview = nullptr;
  QPushButton *m_submit = nullptr;
  QProgressBar *m_progress = nullptr;
};

} // namespace paleo::vdb
```

其余三个界面文件的契约：

| 文件 | 类 | 要点 |
|---|---|---|
| `vdbprojectpicker.{h,cpp}` | `VdbProjectPicker : QDialog` | 按井分组列出五类可上传数据；缺必填来源的条目置灰并在 tooltip 写原因（“缺经纬度：工程未设置大地参考或井位无坐标”）；整口井全选时跳过置灰条目；`chosen(Uploadable 列表)` 信号 |
| `vdbreceiverdialog.{h,cpp}` | `VdbReceiverDialog : QDialog` | 可搜索的复选列表，显示用户名；`selected() -> QStringList` |
| `vdbtransferspage.{h,cpp}` | `VdbTransferRecordsPage : QWidget` | 表格：时间、方向、数据名称、数据集、对象、阶段、错误；按方向筛选；进行中的可取消；失败和已取消的可重试；“结果待核对”的条目给两个按钮（“确认平台未收到，重新提交”“确认平台已收到，标记完成”），点击后各弹一次确认 |

`vdberrortext` 补上传阶段的文案：待上传、上传中、已上传待提交、提交中、转换中、上传成功、失败、结果待核对、已取消；胶囊颜色只取语义色，必须配文字。

- [x] **Step 1: 写失败测试**

加到 `tests/tst_vdbpanel.cpp`：

| 用例 | 断言 |
|---|---|
| `uploadPageBlocksUntilRequiredFieldsAreFilled` | 清单里有一条分层没有层底 MD：该行标红，主按钮禁用，提示里有“缺层底 MD”；补填后可提交 |
| `requiredFieldsArePrefilled` | 选中一条分层：层底 MD 和地层级别两个输入框里是预填值；改写后 `itemsChanged` 带出新值 |
| `submitAsksForConfirmation` | 点“提交”先弹确认（条数、数据集分布、接收软件与接收人）；取消确认时 `uploadRequested` 没发；确认后发一次 |
| `projectPickerGreysOutWellsWithoutCoordinates` | 没有经纬度的井：井头、分层置灰且原因可见，井斜、时深、测井可选；整口井全选跳过置灰条目 |
| `receiverDialogSearchesAndSelects` | 输入关键字过滤；勾选两个后 `selected()` 返回这两个用户名 |
| `recordsPageOffersRetryCancelAndReview` | 阶段为 `Failed` 的行有“重试”；`Queued` 的行有“取消”；`NeedsReview` 的行有两个核对按钮，点击后先弹确认 |
| `recordsPageFiltersByDirection` | 切到“上传”后下载记录不显示 |
| `panelUploadTabIsWired` | 面板的“上传”页签打开的是上传页（PR-C 里是占位的空状态页） |

- [x] **Step 2: 实现、构建、通过**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbpanel
ctest --test-dir /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build -R "^tst_vdbpanel$" --output-on-failure
```

`cmake/extra-vdb.cmake` 的 `paleo_ui_vdb` 加四个新文件（`.h` 和 `.cpp` 都挂上）。

- [x] **Step 3: 翻译与提交**

```bash
bash tools/update_translations.sh && python tools/sync_en_ts_skeleton.py && python tools/check_ts_stale.py
git add src/ui/vdb tests/tst_vdbpanel.cpp cmake/extra-vdb.cmake translations
git commit -m "feat(ui): VDB 上传页、工程选择、接收人与传输记录页"
```

执行记录（2026-12-13，提交 `0869f96e`；我直接实现）。上面的头文件片段和三个界面的契约是计划原样，提交的代码以仓库为准，出入如下：

1. 上传页是纯视图，不带工作流指针：计划片段里的构造函数接 `VdbExchangeWorkflow *`、`setDatasets` 取可上传数量，都改了。状态推进来的入口是 `setCatalog / setUploadable / addItems / setItems / setTransfers / setReceivers / setConnected / setProjectOpen / setBusy / finishRun`；意图是信号 `pickRequested / receiversRequested / previewRequested / uploadRequested(items, 接收软件, 接收人) / itemsChanged`。挑数据、选接收人、生成文件、上传都在接线层（Task 4b）。
2. 一个类两个实现文件：`vdbuploadpage.cpp`（页头、数据集树、按宽度自适应）和 `vdbuploadpage_list.cpp`（清单、补填与修改、操作条）。
3. 多两个文件：`vdbconfirm.{h,cpp}`（`VdbConfirm`，可注入的确认应答；产品里是 `PaleoNotify` 的模态确认）和 `vdbpreviewdialog.{h,cpp}`（预览将上传的文件开头）。计划只列了四个界面文件。
4. 地层级别是下拉框（界、系、统、组、段、亚段；行上别的值照实列出来），不是 `QLineEdit`。补填不只层底和级别：对象名称、井筒名、工区、层底 MD、地层级别都是预填值，可改，“应用”写到选中的行（多选时空着的不改）。
5. 窄停靠栏：没显示过的页也按上下排摆。页栈（`QStackedWidget`）的最小宽度取各页的最大值，上传页按并排摆会把整个面板撑到 561 px（PR-C 的窄停靠栏用例实测）。默认按最窄摆，显示出来量到可用宽度够了（980 px 起）再并排，页头和补填表单跟着折行。
6. 视图测试另开 `tests/tst_vdbuploadpage.cpp`（16 个用例），`tst_vdbpanel` 只留面板自己的（换页、`pageChanged`、窄停靠栏）。计划说加在 `tst_vdbpanel.cpp`。
7. 记录页：列当前工程的下载、上传记录，新的在前，可按方向筛选。在途的“取消”；上传失败、已取消的“重试”；提交之后停住的“重新查询”；“待复核”的两个核对按钮，点了都先确认（选错了要么平台上多一份，要么把没收到的那份记成成功）。下载记录没有操作。
8. 翻译 121 条：`tools/update_translations.sh` 在这台机器上跑不了（同 PR-C Task 6），走 lupdate 只扫新文件 → `tsmerge.py` → `tools/sync_en_ts_skeleton.py` → 英文补全脚本。
9. 阶段文案：待上传、上传中、待提交、提交中、上传转换中、上传成功、待复核；失败、已取消沿用。计划里的“结果待核对”在界面上叫“待复核”（记录阶段 `NeedsReview` 的原义）。
10. 编排为界面补了几问：`prepareUpload` 带上清单显示名、没补层底的层名、测井文件大小；`previewUpload` 把将上传的文件生成到临时目录、取回开头 64 KB（不上传、不登记）；目录快照带可直发的目标软件、接收人名单和它们的取得情况（`relatedSoftware` / `receivers` / `directDeliveryError`）；`jobOfTransfer` 问一条记录此刻属于哪个在途作业。

测试：`tst_vdbuploadpage` 16 个用例（18 项），`tst_vdbpanel` 加两例（21 项），`tst_vdbexchangeworkflow_catalog` 加一例，`tst_vdbexchangeworkflow_upload` 加两例（共 21 项）。验证见文末“修后验证”。

---

## Task 4b: 上传页与传输记录页的接线（补：同 PR-C Task 5b，原计划没写驱动者）

PR-C 的 Task 5b 建了接线层 `src/ui/vdb/vdbpanelwiring.{h,cpp}`（`connectVdbPanel(panel, workflow, VdbPanelHost{finished, locate, remember})`）。上传页、传输记录页同样是纯视图，照原计划这里没有驱动者——做完页面能显示、点“提交”没反应。补在同一个接线层里，不另起一套：

- `VdbUploadPage::pickRequested` → 打开 `VdbProjectPicker`（数据来自 `workflow->listUploadable`）；`chosen(…)` → `workflow->prepareUpload(chosen)` → `setItems(preparation.items)`，`preparation.blockers` 非空时交给页面的 `updateBlockers` 显示。
- `VdbUploadPage::uploadRequested(items)` → `workflow->upload(items, 接收软件, 接收人, /*confirmed=*/true)`（确认对话框在视图里，没确认不发 `uploadRequested`）；作业号 > 0 才置忙碌；上传作业的结果信号（名字以 Task 2 实际提交的为准）→ 解除忙碌、逐行阶段、宿主 `finished`。
- `VdbTransferRecordsPage`：`transfersChanged` → 从 `workflow->store()->records()` 刷新表格；页签上的计数跟着记录数变；“取消” → `workflow->cancel(jobId)`；“重试”与两个核对按钮 → `resolveNeedsReview(id, platformReceived)` 等编排调用，确认对话框在视图里。
- 连接状态、已授权数据集、宿主回调沿用 Task 5b 的 `VdbPanelHost`；面板的占位页签换成真页面（`panelUploadTabIsWired` 那条用例照旧）。
- 测试加到 `tests/tst_vdbpanelwiring.cpp`（超 400 行就另开 `tests/tst_vdbuploadwiring.cpp`）：`pickFillsThePickerAndPrefills`、`uploadRunsOneJobAndSettlesBusy`、`recordsFollowTheStore`、`retryCancelAndReviewCallTheWorkflow`，以及编排/面板销毁后不再回调的上传版本。
- 提交：`git add src/ui/vdb tests/tst_vdbpanelwiring.cpp cmake/extra-vdb.cmake cmake/module-sources.json tests/test-modules.json`，`git commit -m "feat(ui): VDB 上传页与传输记录页的接线"`。

执行记录（2026-12-13，提交 `4609b950`；我直接实现）。出入如下：

1. 工程选择是非模态的（`QPointer` 持有，同一时刻只开一个）；计划没写模态与否。
2. `pickRequested` → 每次现问 `listUploadable`；`picked(…)` → `prepareUpload` → `addItems(items, refused)`。“选好之后工程变了、传不了”的条目单列成 `UploadPreparation::refused`，原因写在清单上面，不挡其余的提交；`blockers` 只剩“缺层底 MD”这种挡提交的。
3. “预览文件”和“接收人…”两个入口也在这一层：`previewUpload` → `VdbPreviewDialog`；`VdbReceiverDialog` → `setReceivers`。
4. 记录页的动作：在途 → `cancel(jobOfTransfer(id))`；失败、已取消 → `retryUpload({id})`；提交之后停住 → `retryUpload({id})`（编排自己认出只重新轮询）；待复核 → `resolveNeedsReview(id, platformReceived)`。
5. 清单里的行跟着记录的阶段走：`setTransfers` 每次从开着的存储里读，同时喂给下载页、记录页和上传页；页签计数是下载、上传合计。
6. 忙碌的口径：目录在途、下载作业在途、`uploadBusy()` 三者任一。
7. 主窗的落点多一个 `VdbPanelHost::uploaded(results)`：一趟上传结束按结局给一条通知（成功不弹窗，待核对提醒，失败告警）。
8. 顺手修了一个缺陷：`readCatalogSnapshot` 没有把上传侧数据集写进快照（只留在局部变量里），上传页会把所有数据集都显示成“平台未授权上传”。`tst_vdbexchangeworkflow_catalog` 加一例钉住。
9. 测试按计划“超 400 行另开”落在 `tests/tst_vdbuploadwiring.cpp`（7 个用例、9 项）：计划列的四个用例名略有出入——`pickFillsTheListWithPrefilledValues`、`uploadRunsOneJobAndSettlesBusy`、`recordsFollowTheStore`、`retryCancelAndReviewCallTheWorkflow`；另加 `previewReachesTheWorkflow`、`receiversDialogHandsTheSelectionBack`、`destroyedPartnersStopCallbacks`。

---

## Task 5: 退出等待与生命周期

设计 §4.4：应用退出时先请求取消，再等在途请求结束，最坏等一个无响应超时（默认 30 秒）。本期不在界面上提示“正在结束 VDB 传输”（2026-12-10 已定，见 Step 1）。

- [x] **Step 1: 退出路径**：引擎析构时 `shutdown(35000)`（PR-B 已实现），归 `AppContext` 同寿命，所以在应用退出序列里自然触发。**专门的“正在结束 VDB 传输”提示本期不做**：它要改应用退出路径上的界面代码，而 `src/app/appcontext.cpp` 的行数已被闸门冻结。替代是任务面板里仍然显示这个任务在运行、可取消。要不要为此另开一处接线，见文末“需用户知悉”第 2 条。
- [x] **Step 2: 工程关闭**：沿用 PR-C 的 `projectAboutToClose()`，上传同样走取消、归位（`Uploading → PendingUpload`、`Submitting → NeedsReview`，其余保持）。测试 `projectCloseCancelsUpload` 加到 `tst_vdbexchangeworkflow.cpp`。

执行记录（2026-12-12，随 Task 2 的 `31950e13`）：

- Step 1 没有新代码：引擎析构时的等待（PR-B）随 `AppContext` 的寿命自然触发；“正在结束 VDB 传输”的提示本期不做（见文末第 2 条）。
- Step 2 `projectCloseCancelsUpload` 加在 `tests/tst_vdbexchangeworkflow_upload.cpp`（不是 `tst_vdbexchangeworkflow.cpp`）。归位口径见 Task 2 执行记录第 7 条：`Uploading → Cancelled`（不是 `PendingUpload`）、手里没有日志号的 `Submitting → NeedsReview`、手里有日志号的保持 `Submitting`。

---

## Task 6: 行为验收、闸门、开 PR

- [x] **行为验收（本机，对着模拟器）**（七行的结果见下面的执行记录；第 6 行是离线用例）

| 场景 | 期望 |
|---|---|
| 挑一口五类齐全的井上传 | 全部“上传成功”；平台侧（模拟器控制台）能看到对应资源 |
| 挑一口没有经纬度的井 | 井头、分层在选择对话框里置灰并写明原因；其余三类可上传 |
| 分层没有层底 MD | 清单里标红，提交按钮禁用；补填后可提交 |
| 点“提交” | 先弹确认；取消不上传 |
| 用 `--lose-first-submit-reply` | 记录变“结果待核对”；不自动重发；两个核对按钮可用 |
| 传输中取消 | 未完成的“已取消”，已上传的文件重试时不重传 |
| 传输中关闭面板 | 传输继续 |

- [x] **测试与闸门**：命令同 PR-C 的 Task 7 Step 2（13 个 VDB 测试程序、Source gates、clang-tidy，见下面「合入前验证」）。

- [x] **rebase 后重跑，再推送开 PR**：`git push -u origin codex/vdb-exchange-upload`。PR 描述按模板。PR 由用户合并。

执行记录（2026-12-13；我直接实现）。行为验收做成真实主窗壳上的三个用例，加在 `tests/tst_vdbshellwiring.cpp` 最后：产品的装配与接线不替换任何落点，对着仓库钉住的本机模拟器，先把模拟器的第一口井（五类齐全）下载进工程，再从上传页传回去。七行的结果：

| 行 | 用例 | 结果 |
|---|---|---|
| 1 挑一口五类齐全的井上传 | `uploadsOneWellBackToTheSimulator` | 五条全部「上传成功」；出站暂存清掉；平台侧五个资源各 1 条上传日志（从模拟器的状态库里数）；记录页五行「上传成功」、没有操作；页签「传输记录 (10)」；任务一条走到成功 |
| 2 挑一口没有经纬度的井 | 同上（重开工程之前那一段） | 工程还没有大地参考：井头、分层在工程选择里置灰，说明是「缺经纬度：工程未设置大地参考或井位无坐标」；井斜、时深、测井可勾 |
| 3 分层没有层底 MD | 同上 | 最深一层的层底预填不出：状态格写「缺层底 MD」、悬停点名、主按钮禁用并把原因放在提示里、清单下面列出来；补填后主按钮可用 |
| 4 点「提交」 | 同上 | 先弹确认（条数、数据集分布、接收方式、不能撤回）；在确认里点取消：问过一次、没有任务、没有上传记录、清单还在、还能再点 |
| 5 `--lose-first-submit-reply` | `lostSubmitReplyLeavesTheRecordForReview` | 记录「待复核」，作业已结束（`uploadBusy()` 为假，这条记录不属于任何作业）；平台上这一份只有 1 条上传日志，再等 1.5 秒不增加；记录页这一行两个核对按钮；核对前先确认，点取消不动记录；确认「平台已收到」之后记「上传成功」，没有再提交、没有新任务 |
| 6 传输中取消 | 不对着模拟器：本机模拟器应答太快，抓不到半途。离线用例覆盖：编排的 `cancelKeepsUploadedFiles`、`cancelAfterSubmitKeepsSubmittedRecords`、`projectCloseCancelsUpload`，接线的 `retryCancelAndReviewCallTheWorkflow` | 未完成的「已取消」、已上传的文件重试时不重传，离线成立 |
| 7 传输中关闭面板 | `closingThePanelDuringAnUploadDoesNotStopIt` | 关掉之后五条照常「上传成功」，面板没有被重新打开，任务走到成功 |

**验收查出来、已修掉的四处。每处先有红测试再修：**

1. **重开工程之后井头「缺坐标系」，传不了。** 井下载进一个还没有大地参考的工程时，导入器把井位记成「未换算」，井实体上也不存来源坐标系（来源坐标系只记在这一版数据的元数据上）；工程重开后从数据收养了坐标系，可 `headCrs` 只认「已换算」或「井自己声明的坐标系」两处。改（`vdbexchangeworkflow_prefill.cpp`）：工程的大地参考是从数据收养的坐标系（kind 是 crs）时，X、Y 按工程坐标系写——经纬度正是拿它由 X、Y 正算的。红测试 `aWellThatNeverDeclaredACrsUploadsInTheProjectCrs`。边界见文末「需用户知悉」第 7 条。
2. **装配没有把大地参考交给编排。** `src/app/vdbwiring.cpp` 只传了「大地参考是否完整」，编排算不出经纬度。离线的接线测试给井直接写了存下的经纬度，所以一直没看见。改：把大地参考本身传过去（Task 2 的 `setProject` 早就收这个参数）。
3. **首次上传的提交条目没带资源名。** 重试的路径从记录里读、有；首次发起的路径漏了赋值。引擎在提交前查条目形状（`vdb/exchange.cpp` 的 `prepareSubmission`），缺资源名整批拒以「Invalid or duplicate submission resource」，五条全部失败。离线测试的假平台原先不查这个形状，所以只有对着真实模拟器才看得见。改：首次发起时写上；假平台照引擎的规则查（`UploadFake::shaped`）。
4. **关工程不收「从项目添加」。** 对话框挂在面板下，不随面板收起，会一个人留在屏幕上；接线层「同一时刻只开一个」，下一个工程再点只是把旧的挪到前面。改（`vdbpanelwiring.cpp`）：工程没了就收掉。红测试 `closingTheProjectClosesThePicker`。

**测试上记一笔：** 任务的终态排在下一次事件循环才落下（`PaleoTask::finishExternal` 是排队调用），`uploadFinished` 之后马上读任务状态还是「运行中」，要等。另外第一个用例半路断言失败时开着的对话框会留到下一个用例，所以每个对着模拟器的用例进来先把它收掉（`forgetSimulator`）。

**没覆盖：** 行为验收第 6 行的真实半途取消（原因见上表）；真实桌面上的点选（只有无头的真实壳）；`paleo.exe` 的整树构建、便携包（见下面「合入前验证」的没覆盖）。

**合入前验证（2026-12-13）。**

*目检又查出两处，先红后绿，已修。* 把上传页收窄到停靠栏的宽度逐张看：

1. **藏着的页面把面板顶宽、顶高**（`8d19c58d`）。截图槽要 340×720 的面板，出来的是 991 宽。探针量下来：页面栈的最小尺寸取各页的最大值，而 `QStackedWidget` 只摆当前页——在「下载」页放得宽（三栏并排，最小宽度 959）再切到别的页签，藏着的它还算数，面板停在 991 收不窄；上下排的上传页最小高度 522，藏着的时候同样顶着面板的最小高度。窄着切回「下载」页还有第三下：Qt 切页时先按这一页现有的最小尺寸摆外层、之后才发 `showEvent`，带着并排时的宽度进来，窗口被撑到 991 再缩不回去。对到产品上：面板的停靠栏外面有滚动区（`PaleoMainWindow::addDockWidget` 经停靠管理器包了一层 `DockScrollArea`），症状是停靠栏里整个面板比可视区宽、出横向滚动条。改三处（都是视图层）：页面栈的最小尺寸只看当前页（`vdbexchangepanel.cpp` 的 `CurrentPageStack`）；并排还是上下排判页面拿到的宽度，不看页面自己的（`vdbAvailableWidth`）；页面藏起来之前回到上下排（两页的 `hideEvent`）。红测试三个加在 `tst_vdbuploadwiring.cpp`：`hiddenWidePageDoesNotBlockNarrowing`、`hiddenTallPageDoesNotHoldTheHeight`、`showingAHiddenPageDoesNotFlashWide`，按 1 → 2 → 3 的次序实现，第三个在只做了前两步时单独红过。
2. **空态说明被裁、切页时按旧的缓存摆窗口**（`25ee949c`）。修完上一处才真正收到 340 宽，逐张看又看出两处：三个页面的空态说明是折行文字，窄下来折成三行却被裁（布局里给了居中对齐的条目只拿 `sizeHint` 的高度，也就是一行）；跑过一趟上传之后窄着切回上传页，面板被撑到 376（改排之后页面自己那层布局、页头和清单那两块缓存的还是并排时的最小尺寸）。顺带查出传输记录页一直没有记录时空态是白的（行列表前后都是空的，走了「行没变」的近路，文字没写）。改：空态标签不给对齐标志；每一次 `reload()` 都写空态文字；改排之后每一块先作废自己的布局缓存，再 `updateGeometry()` 通知外层。红测试：`uploadPageFitsTheNarrowDock` 加空态高度的断言、`recordsEmptyStateIsNotClippedWhenNarrow`（上传页测试），`emptyStateIsNotClippedWhenNarrow`（下载页测试），`switchingBackToTheUploadTabKeepsTheNarrowSize`、`emptyStateIsNotClippedAfterNarrowing`（接线测试）。其中接线测试那一条最紧的断言——切过去那一刻窗口的最小尺寸就是稳定后的尺寸——写的过程中红过一次（317×589 对 300×619，窗口并没有被撑大），之后没有复现（最后的状态连跑 26 次，24 次是上传页、下载页、接线三个测试程序连着跑的压测）。断言留着；失败消息里带上面板、页面和各块前后的大小，切页签之前先等页面静下来（`settle`）。

3. **矮的一页带着别页的高度**（`4ee05068`）。给真实壳补「面板在停靠栏里、在中央标签页里」的用例时量出来的：面板外面套着滚动区（停靠栏、中央标签页都是这样），滚动区按面板「这个宽度要多高」给它定高度；页面栈报这个高度时取各页的最大值，而且直接问每一页——藏着的下载、上传页（上下排，六百多高）也算数。于是矮的「传输记录」页（最小 156×246）在默认 320 宽的停靠栏里面板高 809–931 px，纵向能滚 99–120 px，在中央标签页里也带着别页的高度。上一个提交只把最小尺寸改成看当前页，尺寸提示和按宽度的高度漏了。改（都在 `vdbexchangepanel.cpp`）：页面栈放进面板布局的那个条目换成只问当前页的（`CurrentPageItem`：尺寸提示、按宽度的高度、它的最小值都拿当前页当普通控件问一遍）；当前页换了、当前页自己要重排时，面板 `updateGeometry()` 告诉外面——滚动区只认面板这一声。红测试：`tst_vdbpanel` 的 `inAScrollAreaTheHeightFollowsTheCurrentPage`（面板套在滚动区里停在传输记录页，纵向能滚 118 px）；真实壳的 `narrowDockFitsEveryTab` 里传输记录页那一行。

*量过了，原先留给用户定的两条不成立，撤回。* 原先记在「需用户知悉」的「上下排的页面高、矮的中央页签放不下」和「320 宽的停靠栏里下载页有横向滚动」，是拿页面单独当窗口量的：没有应用字体（三个操作按钮量得宽），外面也没有滚动区。在真实壳里量（`4ee05068`，`tst_vdbshellwiring` 的 `narrowDockFitsEveryTab`、`centralTabScrollsWithoutHoldingTheWindow`，两个都留作回归）：默认 320 宽的停靠栏可视区 306 px，三个页签的面板最小宽度是 292 / 294 / 156 px，都不出横向滚动条；上下排时面板最小高度 682 / 666 px，停靠栏比它矮就上下滚。开着工程时面板在中央标签页里：主窗口的最小尺寸是 130×169，不随面板变；标签页不到 980 宽就上下排，照样放得下；比面板的最小宽度还窄、窗口压到 600 高，页面在标签页里滚，窗口照办。

*结果（`4ee05068`）：*

| 项 | 结果 |
|---|---|
| 13 个 VDB 测试程序 | 239 项全过：上传页 19、面板 22、下载页 17、面板接线 20、上传接线 15、真实壳 16、编排 24、编排生命周期 8、编排目录 13、编排上传 22、传输存储 17、井记录 24、网关契约 22 |
| Source gates | 50/50（`gates.sh`） |
| clang-tidy | 三个修复提交改过的编译单元（`vdbdownloadpage.cpp`、`vdbtransferspage.cpp`、`vdbuploadpage.cpp`、`vdbuploadpage_list.cpp`、`vdbexchangepanel.cpp`、`vdbwidgets.cpp`）都干净（`check_tidy.py --base HEAD`，每个提交提交前跑的） |
| `paleo.exe` | 按目标构建；无头启动两次（`PALEO_STARTUP_EXIT_AFTER_FRAME=1`）都是退出码 0、stderr 为空、首帧 8.9 s / 7.6 s；应用设置（注册表 `HKCU\Software\paleo`，19 个键）前后各导出一次比对，0 处不同 |
| 离屏截图目检 | 上传页这一族 13 张：宽（清单、直发、传输中、结束）、窄（340 宽的上传页、下载页、传输记录页）、三个对话框。宽的时候三栏并排；窄的时候数据集树在清单上面、「接收人…」另起一行、表单一项一行、空态说明完整 |

*没覆盖：* 整树的重链接波次（`paleo_ui_vdb` 变了，几百个测试要重链接，盘上只剩约 220 GB，和别的会话抢机器）留到整条栈最后的 Step 3 一起做，这里只构建了 `paleo` 和 13 个 VDB 测试；真实桌面上的点选；便携包；对模拟器的半途取消；面板在停靠栏里、在中央标签页里只有无头的真实壳，真实桌面上的拖拽、缩放没有。工具上记一笔：`gates.sh` 的日志目录要用绝对路径，传成带转义的 Windows 路径时它会在工作树根下建一个名字被吃掉反斜杠的目录（这次建了又删了，重跑确认 50/50）。

*两轮 rebase 之后重做（2026-12-13）。* changyanyanchang/Data_service#31 合入、PR-B 的指针重做之后，整条栈先 rebase 到 `origin/master` `a07f45de`（比原来的基点多 24 个提交）；验证期间 master 又前进 3 个提交，于是再 rebase 到 `ab04a2b0`。本分支 12 个提交原样重放，顶 `4ee05068`。冲突只在两个自动生成的清单和两份翻译目录上。**上面「合入前验证」各条里的提交号已经换成 rebase 之后的新号；那里的数字是 rebase 之前在旧基底上量的。** 重做的结果：

| 项 | 第一轮（栈顶 `97d14262`，基点 `a07f45de`） | 第二轮（栈顶 `4ee05068`，基点 `ab04a2b0`） |
|---|---|---|
| 整树默认构建 | 2876 步，退出码 0 | 1710 步，退出码 0 |
| 定向构建 | — | 451 步，退出码 0（`paleo`、`paleo_selfcheck`、三个工具程序、15 个 VDB 测试程序、14 个相关的非 VDB 测试程序） |
| 15 个 VDB 测试程序 | 267 项全过 | 267 项全过 |
| 相关的非 VDB 测试 | `-j2` 下 12/14，重跑失败的两个 2/2 | 串行 14/14；`-j2` 下两次各 13/14，见下 |
| Source gates | 52 条命令 0 失败 | 52 条命令 0 失败 |
| clang-tidy | 34 个 TU 通过 | 34 个 TU 通过 |
| `paleo.exe` | 无头启动退出码 0 | 无头启动退出码 0，注册表零差异 |
| 便携包 | `--verify` 通过（带 `PALEO_ALLOW_UNLICENSED=1`） | `--verify` 通过（带 `PALEO_ALLOW_UNLICENSED=1`；不带被拒） |

相关测试的失败都是单个用例、都在建目录或打开目录那一步：第一轮 `-j2` 下 `tst_folderimport`、`tst_projectsetup` 各失败一次，单独重跑通过，再按 `-j2`、`--repeat until-fail:3` 重跑也通过；第二轮 `-j2` 下两次各失败一个（`tst_folderimport` 一次、`tst_c_workbench_commands` 一次），串行重跑见下。主机上同时有别的会话在构建、写盘，判为环境抖动；没有在干净的 master 构建上对照过，记在这里。最终树上（整树构建之后）整组串行 14/14，失败过的三个串行各重跑 3 轮，9 次全过。

与 rebase 之前相比：结果相同，15 个测试程序 267 项，逐个的通过数一样。真实桌面上的点选、拖拽和缩放停靠栏仍然没有做。已推送 `codex/vdb-exchange-upload`（`4ee05068`），PR https://github.com/WindWang2/paleo_workstation/pull/1246（base `codex/vdb-exchange-download`）。

*截图验收之后又修两处（2026-12-13，`0adff097`）。* 用户要求把涉及的面板都截图：在真实壳里对着模拟器走一遍，30 个状态（功能区入口、窄停靠栏的三个页签、连接设置、中央标签页的下载、上传、传输记录，以及五个对话框；图在 `D:\PaleoWorkstation-validation\vdb-panels-20261213\`，不进仓库）。按原分辨率逐张看，传输记录页查出两处，先红后绿：

4. **「待复核」一行的两个核对按钮末字被切。** 操作列写死 300 px，产品主题下两个按钮合计 311：格子比内容窄，布局把两个按钮都压扁（各少 5 px），「…重新提交」「…标记完成」的末字没了。改（`vdbtransferspage.cpp`）：出现「待复核」的行时，操作列按这一格的实际宽度加宽，只加不减；画网格线时格子比列窄 1 像素，算进去。按真实按钮量，换字体、换语言、系统大字号都对。红测试 `reviewRowKeepsBothButtonsWhole`（上传页测试）：离线环境里没有产品的主题和字体，按钮本来就放得下，用例把字体放大 1.25 倍复现同一个问题（改之前两个按钮是 148 / 147 px，各需要 196）。
5. **「待复核」一行的错误格是引擎的英文原文。** 记录里存的是引擎原文「Submission outcome unknown; reconcile…」，错误格照原样显示、还被省略号截断；这一行偏偏要用户在两个按钮里做选择。改：这一行的错误格显示中文说明（与 `VdbErrorKind::SubmissionUnknown` 的界面文案同一句），原文挪到这一格的悬浮提示里。其余的行照旧显示原文——设计 §8 对平台转换失败写的是「显示平台返回的错误类型与原文」，没有动（见「需用户知悉」第 12 条）。红测试 `reviewRowSaysWhatHappened`。

结果（`0adff097`）：

| 项 | 结果 |
|---|---|
| 15 个 VDB 测试程序 | 269 项全过（原 267 加新增 2；上传页测试 21 项） |
| Source gates | 52 条命令 0 失败（`gates.sh`）；G1、G2 两个检查器另外跑过，0 违规 |
| clang-tidy | `vdbtransferspage.cpp` 干净 |
| 真实主窗口 | 离屏截图 30 个状态重截一遍（1920×1080，150%）：「待复核」一行两个按钮完整，错误格是中文说明 |
| 整树默认构建 | 184 步（全是重链接），退出码 0；再跑一次无事可做。第一版修复（网格线那 1 像素还没算进去时）也整树重链过一遍，194 步分两次跑完 |
| 相关的非 VDB 测试 | 串行 14/14 |

这个提交只动了 `paleo_ui_vdb` 里的一个编译单元和它的测试；便携包和无头启动没有重做（主程序重链接过，启动路径没动）。master 在 `ab04a2b0` 之后又前进了 2 个提交（#1247、#1248），和这条栈重叠的只有两个自动生成的清单和两份翻译目录；合并前这条栈要再 rebase 一次并重跑闸门。

---

## 合并记录（2026-12-14）

- PR [#1246](https://github.com/WindWang2/paleo_workstation/pull/1246)「VDB 数据交换面板——上传闭环（上传页、传输记录页、上传编排、装配接线）」按 squash 合入 master：`223d9909`（父提交 `fde6df88`）。合并后核对：`origin/master` 的树（`7ed909cb`）与验证过的分支顶 `4554b6bf` 的树相同。PR-B、PR-C 已先一步合入（`07563150`、`da95fd4f`），记录在各自计划的合并记录里。
- 合入前的验证，最终提交 `4554b6bf`（基点 `fde6df88`）：

| 项 | 结果 |
|---|---|
| 构建 | 定向构建 `paleo`、`paleo_selfcheck`、15 个 VDB 测试和 14 个相关的非 VDB 测试，105 步，退出码 0。整树默认构建（含全部链接）在更早的两个顶 `f7608fa8`（1381 步后遇到主机资源不足中断，续跑 339 步）和 `847d3f31`（1265 步）上完成，都是退出码 0。最终提交上合并前没有再整树编译、链接一遍——合并前不再逐轮重复编译，合并后在 master 上统一整树构建一次，见下面 |
| 15 个 VDB 测试可执行文件 | 269 项全过，无跳过 |
| 相关的非 VDB 测试（14 个） | 串行 14/14，跑了两遍（系统 TEMP 一遍、单独的 TEMP 一遍）。三个慢的 `--repeat until-fail:3`：9/9 全过（在单独的 TEMP 下；用系统 TEMP 的那一遍第一轮就撞上了下面说的暂存文件竞争） |
| Source gates | 52 条全部退出码 0（清单 815）；G1、G2 两个检查器 0 条 |
| clang-tidy | 相对 master 改动过的编译单元 23 个，全部干净 |
| `paleo.exe` | 无头启动退出码 0、stderr 为空；应用设置 0 处不同 |
| 便携包 | `package_portable.py --verify` 在 `f7608fa8` 上通过；最终提交上没有重做 |

- 更早两个顶上的整组验证，数字留在这里备查：`f7608fa8`（基点 `da95fd4f`）——整树默认构建、15 个 VDB 269 项、相关测试串行 14/14 和三个慢测试的 3 轮重复 9/9、Source gates 52 条全 0（清单 814）、clang-tidy 23 个编译单元、无头启动、便携包 `--verify`，全部通过；`847d3f31`（基点 `71422ed1`）——Source gates 52 条全 0、clang-tidy 干净、整树默认构建 1265 步退出码 0（这一轮没有跑测试）。
- 合入前 master 在验证期间一直在前进，本分支跟着多轮 rebase；每一轮都核对过「新顶减旧顶 = master 的增量」（排除两个自动生成的清单和两份翻译目录），PR-D 自己的提交内容没有变，PR-C 里为跟上 master 的 #1266 补过一行 include。
- 查清的一处环境问题，不在本 PR：`tst_folderimport` 在重复轮里失败过一次（第一个用例里建工程返回空，`createProject` 报「Unable to perform zip」）。vendored QGIS 4.2.3 的 `QgsArchive::zip` 把每个 `.qgz` 先打包到系统临时目录里写死的 `qgis-project-XXXXXX.zip` 再改名，本机同时有别的进程保存工程时互相截断。对照实验：5 个进程同时启动各建一次工程，共用系统 TEMP 时 60 次失败 4 次，每个进程单独一个 TEMP 时 0 次。给最终一轮测试单独的 TEMP 之后通过。建议另开一条处理（比如 `add_paleo_test` 的沙箱把 TEMP/TMP 也隔离开）；并发跑会建工程的测试、或者同时开两个实例保存工程都可能碰到。
- 执行记录里引用的分支提交号（`4ee05068`、`0adff097` 等）是 rebase 之前的提交，合入后分支已删除，它们只留在本机的 `refs/backup/vdb-stack-20261213/` 里。内容以 master 上的 `223d9909` 为准。
- 合并后在 master `223d9909` 上统一整树构建一次（默认目标，含全部链接，`-j4`）：没有做完，两次都停掉了。先试整树默认构建：剩 1012 步，几乎全是链接，在别的会话同时链接的情况下实测约 3.4 步/分钟（约 5 小时），主机内存被占到 98%，链接完 12 个测试程序后停掉（被中断的链接下次构建会重做）。再试只编译不链接、把构建图里的 2915 个 `.obj` 目标过一遍：前 14 批（1680 个）全部通过，其中重新编译的编译单元在第 9–14 批（各 3、4、16、45、21、44 条边，都是 master 自己其他提交带出来的过期单元，不是这条栈的）；第 15 批起还有同类过期单元，按当时约 2 个/分钟的速度还要一到两小时，也停掉了。也就是说，合并后没有在 master 上完成过一次整树构建；这条栈涉及的目标（`paleo`、`paleo_selfcheck`、15 个 VDB 测试、14 个相关测试）是合并前在同一个树上构建并跑过测试的
- 没有随合并补做的：真实桌面上的点选和停靠栏缩放（rebase 之后没有重做）、真实平台和 HTTPS 信任路径、平台侧的坐标系。「需用户知悉」的各项仍然开着。

## 交付核对

- [x] 验收标准第 2、3 条的上传部分成立（行为验收七行，见 Task 6 的执行记录；第 6 行是离线用例）。
- [x] `tst_vdb*` 全过；上列闸门全绿（见「合入前验证」）。
- [x] 向用户报告：行为验收七行结果、没覆盖的项，以及「需用户知悉」。

## 需用户知悉

1. **`STRATA_LEVEL` 的预填值要用户定。** 设计 §6.3 写“预填‘层’”，但编解码器只接受 界、系、统、组、段、亚段，“层”会被拒。本计划暂定“组”。如果用户的分层大多按“段”或“亚段”命名，请改掉；也可以改成“不预填、每条必须手选”。
2. **退出时的“正在结束 VDB 传输”提示本期不做。** 理由见 Task 5。需要的话要动被冻结的退出路径，请用户决定是否值得单开一个小 PR。
3. **实现体不在计划里**，同 PR-C。
4. **关工程时归位的口径与设计 §7 相反。** 设计写「上传停在“上传中”：归为“待上传”，文件重新上传」。实现里关工程时编排先把提交之前在途的上传（待上传、上传中、已上传待提交）归为「已取消」，已经拿到的文件号留在记录里，重试不重传；提交之后手里有日志号的保持「提交中」（重试只重新查询），没有日志号的归「待复核」。应用重启、存储重开时走的仍是设计 §7 的规则（上传中 → 待上传）。两条路都在记录页给「重试」，对用户只差阶段文字。要统一成哪一种请定。
5. **重试不保留直发的目标软件和接收人。** 记录里不存这两项，记录页上的「重试」「确认平台未收到，重新提交」都按常规回传再发。直发的数据失败了，要在上传页重新选一遍再提交。要不要把这两项写进记录（多两个字段）请定。
6. **平台上的资源名是「井名 VDB_x」，测井是文件名。** 一期数据集没有另起名字的地方；嫌「SYN-01 VDB_3」不好认的话，可以改成井名加数据集在平台上的名称。
7. **「先下载进还没有大地参考的工程、重开后再上传」有一个边界。** 这种井的井位是导入时的原样，井实体上不存来源坐标系；工程从数据收养了哪个坐标系，上传就按哪个写 X、Y。一个还没有大地参考的工程里先后进了两种坐标系的井位、之后工程只收养了其中一种时，另一种井的 X、Y 会被按收养的那一种写出去。根因是井实体上不存来源坐标系，与「导入器 `wellCoordinatesCrs` 元数据」那个开放问题是同一件事；要根治得动导入器。
8. **只有 MD 的时深表、英尺坐标的井头一期传不了**（设计 §6.3 没写）。时深的海拔垂深由补心海拔减垂深折算：时深表只有 MD 没有垂深、或井没有补心海拔的，「时深」在工程选择里置灰并写明缺哪一样。井位单位是英尺的井头置灰。表格导入的井不存坐标单位，按米。
9. **Task 4 的几处取舍**（都是我定的，可改）：视图测试另开 `tst_vdbuploadpage.cpp`；确认经可注入的 `VdbConfirm` 进页面；记录页的取消 / 重试 / 重新查询 / 两个核对按钮是每行一个操作格里的按钮；下载记录没有重试；「大小」列只有测井有数；预览取文件开头 64 KB；可直发的目标软件和接收人取不到时只在上传页说明原因，不算目录失败；一趟上传结束清单清空，再来一趟要重新选。
10. **窄停靠栏、中央标签页里的尺寸（在真实壳里量过了，不用定）。** 默认 320 宽的停靠栏可视区 306 px，三个页签的面板最小宽度是 292 / 294 / 156 px，都不出横向滚动条；上下排时面板最小高度 682 / 666 px，停靠栏比它矮就上下滚。开着工程时面板在中央标签页里：主窗口的最小尺寸是 130×169，不随面板变；标签页不到 980 宽就上下排，照样放得下；比面板的最小宽度还窄、窗口压到 600 高，页面在标签页里滚，窗口照办。（原先写在这里的「上下排的页面高、矮的中央页签放不下」和「320 宽的停靠栏里下载页有横向滚动」两条是拿页面单独当窗口量的，不成立，已撤回。）
11. **窄停靠栏里的传输记录页只看得到时间、方向和名称。** 八列的表在 300 多像素里靠横向滚动，阶段、错误、操作（重试、核对）都在右边，要滚过去才看得到。开着工程时面板开在中央标签页里（宽），只有把它拖回侧栏停靠才会这么窄，所以没有自己动；要不要窄的时候收起数据集、对象两列（或者阶段和操作排到前面）请定。
12. **别的失败行的错误格里是引擎的英文原文。** 设计 §8 对平台转换失败写的是「显示平台返回的错误类型与原文」，所以网络不通、平台拒绝这些失败，记录页的错误格和上传结束的通知里出现的都是引擎的英文原文（关工程、导入这几处是编排自己写的中文）。「待复核」那一行已经改成中文说明（`0adff097`）。要不要其余的也改成按错误类型给中文说明（原文留在悬浮提示里）请定；注意有几处原文带着具体原因（「平台已受理，但没拿到转换结果（重试只重新查询）：…」），不能一刀切地换成笼统的一句。
