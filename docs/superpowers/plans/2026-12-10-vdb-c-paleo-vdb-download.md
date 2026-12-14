# VDB 下载闭环（Paleo，PR-C）实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 从面板勾选 VDB 资源，到资源进入当前工程并被管理：申请转换、取文件、解码、转成 Paleo 表格文本、走现有导入入库，版本上写 `extra["vdb"]`，传输记录可查。同时交付面板壳（三栏、页签）、连接设置对话框、命令入口和默认隐藏的入口开关。

**Architecture:** 引擎只认线格式记录。网关（仍是唯一 include `paleo_data/*` 的文件）补三样离线能力：字段规则、按标准档案解码、按标准档案编码。`src/io/vdbwellrecords` 把线格式记录和 Paleo 的四种表格文本互转，不认识引擎类型。`VdbExchangeWorkflow`（功能层）编排一次下载并导入，登记为 `PaleoTaskService::beginExternal` 任务，导入交给 `FolderImportWorkflow::importFiles`。界面只发意图、只显示状态。

**Tech Stack:** C++20 / Qt6（Widgets、Test）/ CMake + Ninja + MSVC 2022 / QTest。

设计依据：`docs/superpowers/specs/2026-12-10-vdb-exchange-panel-design.md` §4.5、§4.6、§4.7、§5.1–5.3、§5.6、§6、§7、§9、§10；§14 U2、U3、U4、U7。前置：PR-A（Data_service #31）合入；PR-B 的分支 `codex/vdb-exchange-base` 已在本地做完——本计划叠在它上面开发（Task 0），PR-B 合入后再 rebase 到 `origin/master`。

**2026-12-11 计划订正（照现有代码逐项核对之后）：** 原稿有三十多处和现有代码对不上，已就地改正，摘要——离线编解码和字段目录的函数在 `namespace paleo::data`（Task 1）；时深表缺值是 `-99999`、分层底界只有 `readWellTable(…, &bases)` 读得回（Task 2）；传输记录存储要给 `paleo_services_vdb` 补 `paleo_store` 链接边、`readJsonFile` / `writeJsonFile` 的 `context` 参数必填、工程夹具用 `DataCatalog::open(临时目录)`（Task 3）；字节重复是 `Imported` 加「字节已在库」文案而不是 `Skipped`、上次筛选的读写放在 `vdbsettings`（Task 4）；`PaleoEmptyStateLabel` 在主库、子库用了会成环，改普通 `QLabel`、主库接线 `target_link_libraries(paleo_ui PUBLIC paleo_ui_vdb)`、入口默认隐藏的检查挪到 Task 6（Task 5）；`main()` 行数冻结且余量为 0，改成净零行、任务服务取 `AppContext::taskSvc()`、`paleodockwidget.h` 不存在、图标用仓库里已在用的 QGIS 主题图标、`.ts` 在 `translations/`（Task 6）；PR 叠在 PR-B 上，base 选它的分支（Task 7）。

**代码完备度（如实说明）：** 带 `<!-- file: 路径 -->` 标记的代码块是完整文件，没有标记的是追加片段；这两类在本计划里只覆盖 domain 增补、网关增补、适配器头、存储头、编排头——也就是**接口和跨层契约**。适配器、存储、编排、界面的**实现体**没有逐行写进计划：它们依赖 PR-B 编译出来的真实签名和一批界面辅助函数，闭门写出来也过不了编译。每个任务写明了文件、行为约束、测试用例和要照着写的现成文件，执行时按“先测试、再实现、再跑通”补齐。这一点与 writing-plans 技能默认的“代码全部写进计划”不同，需要用户接受。

---

## 预备知识（执行者必读）

**字段映射（2026-12-10 逐表核对 Data_service 字段目录 `vdb_field_catalog.cpp`）**

规则以目录为准，经 `VdbGateway::fields` 取；下表只是让执行者知道会拿到什么。

| 数据集 | 字段编码（编解码器强制的必填加粗） | 小数位 | Paleo 列 |
|---|---|---|---|
| 井头 VDB_1 | **Well_Name**、**Longitude**、**Latitude**；X、Y、KB、Drilled_MD、Bottom_X、Bottom_Y、Well_type、Horizontal_coordinate_system、Coord_Units、Spud_Date、Drilled_Date | 经纬 6；X/Y 4；KB、Drilled_MD、Bottom 2；日期 `yyyy-MM-dd` | 井位表 `name X Y KB TD [BottomX BottomY WellType]` |
| 井分层 VDB_3 | **Well_Name**、**Wellbore_Name**、**Strata_Name**、**STRATA_LEVEL**、**MD**、**Bottom_MD**、**Longitude**、**Latitude**；TOP_TVD、True_Vertical_Depth、Reflex_Duration | 深度 2；经纬 6；时间 2 | 分层表（`writeWellLayerTable`） |
| 井斜 VDB_4 | **Well_Name**、**Wellbore_Name**、**MD**、**INCL**、**AZIM**；TVD、DX、DY、Coord_X、Coord_Y、Z | MD 2；INCL、AZIM 6 | 测斜站表 `MD INCL AZIM` |
| 时深 VDB_16 | **Well_Name**、**MD**、**TWT**、**TVDSS**；TVD、TD_NAME | 深度 2；TWT 4 | 时深表 `TIME(ms) TVDSS TVD MD` |
| 测井 VDB_5 | 原始 LAS，没有 JSON 档案 | — | 原样交给导入 |

- `STRATA_LEVEL` 只接受 界、系、统、组、段、亚段，别的值编解码器报 `VdbFieldEnum: STRATA_LEVEL`。
- 目录里的 `Top_MD` 是 `MD` 的别名，只在**读取**时被编解码器接受（写出时带 `Top_MD` 报 `VdbFieldBinding`，PR-D 要注意）。
- 必填集合同样在读取时强制：一份文件里只要有一条记录缺必填字段（A01 的 `Required` 与 A02 的“必填”合并，含 `Wellbore_Name`），整份文件被拒于 `VdbMissingField`，没有放宽开关。小数位同理（`VdbFieldPrecision`）。所以验收前先拿平台真实导出的文件对一遍；被拒时这一行按“数据不符合字段目录”报失败，原因写规则代号原文。
- 空资源（`[]` 或零条记录）读写都被拒（`VdbEmptyResource` / `VdbRecordBudget`）：界面按“该资源没有数据”处理，不算协议错误。
- `vdbStandardCodecProfile` 返回 true 只说明该数据集的下载方向是模型定义的 JSON，不代表字段映射已逐个确认（`vdbFieldDirection` 仍可能给出 `FieldPending` / `ValueRuleRequired`）。
- 深度按米、时间按毫秒、角度按度；传输记录里写“单位按标准档案假定”（设计 §6.1）。

**导入链的事实（写编排前必须知道）**

- `FolderImportWorkflow::importFiles(paths, overrides, forceImportPaths, done, wellTargets, expectedHashes, skippedPaths, previewedPaths, nameOverrides, tableMappings, projectStillCurrent, linkExternal)`，`done` 在界面线程回调，参数是 `QVector<FolderRowResult>`。
- `overrides` 是“路径 → 导入类型”：`well_head`、`well_stratification`、`time_depth`、`well_deviation`、`well_log`。
- `linkExternal` 传 `false`：入库的是受管副本。
- 字节相同的文件不会产生新版本：内部 dedup 命中（`ImportOutcome::AlreadyStored`）时这一行记 `Imported`，`FolderRowResult::message` 留「字节已在库」文案（`src/io/dataimport_folder.cpp` 开头的说明）；编排据这个文案判定 `AlreadyInProject`。适配器的输出必须确定，这条判定才成立。
- LAS 直接进导入链；其余四类先转成表格文本。

**层约束（会被闸门检查）**

| 文件 | 层 | 约束 |
|---|---|---|
| `src/io/vdbwellrecords.{h,cpp}` | 数据 | 进现有 `paleo_io`；不 include `paleo_data/*`，只认 `domain/vdbtypes.h` |
| `src/services/vdbtransferstore.{h,cpp}` | 数据 | 进 `paleo_services_vdb` |
| `src/services/vdbgateway.cpp`（增补） | 数据 | 仍是唯一 include `paleo_data/*` 的文件，白名单不变 |
| `src/workflow/vdbexchangeworkflow*.{h,cpp}` | 功能 | 无 QtWidgets；不建对话框 |
| `src/ui/vdb/*` | 视图 | 不 include `io/*`（界面不碰适配器）、不 include `algorithms/*`；不在界面里 `new` 工作流、引擎、存储（`check_composition_root`） |
| `src/app/vdbwiring.{h,cpp}` | 组装根 | 创建引擎、存储、工作流，经 `attachVdbExchange` 注入主窗 |

**接线位置（设计 §4.7）**：`attachVdbExchange`、面板 dock、ribbon 入口、命令绑定都放新文件 `src/ui/paleomainwindow_vdb.cpp`。不改行数已冻结的 `attachWorkflows`（394）、`attachWellSection`（403）、`buildRibbonPanels`（`ribbonpanels.cpp`，326）和已到上限的 `src/app/appcontext.cpp`（文件、`AppContext` 构造、`bindProjectOpened` 都冻结）；`main()` 行数冻结且余量为 0，按净零行接线（Task 6）。新增家族文件后，`docs/UI_LAYER_PLAN.md:247` 之后的实测行里家族文件数 41 → 42。

---

## 文件结构

| 文件 | 动作 | 归属 |
|---|---|---|
| `src/domain/vdbtypes.h` | 修改 | 线格式记录、字段规则、传输记录与阶段 |
| `src/services/vdbgateway.{h,cpp}` | 修改 | `fields`、`decode`、`encode` |
| `src/io/vdbwellrecords.{h,cpp}` | 新建 | 线格式记录 ↔ 四种表格文本（下载方向） |
| `src/services/vdbtransferstore.{h,cpp}` | 新建 | `.paleo/vdb_transfers.json` 的读写合并与归位 |
| `src/workflow/vdbexchangeworkflow.{h,cpp}`、`_download.cpp` | 新建 | 编排（读取目录、下载并导入）；超过行数上限再拆 |
| `src/ui/vdb/vdberrortext.{h,cpp}` | 新建 | 错误类别 → 本地化文案 |
| `src/ui/vdb/vdbconnectiondialog.{h,cpp}` | 新建 | 连接设置 |
| `src/ui/vdb/vdbdownloadpage.{h,cpp}` | 新建 | 下载页 |
| `src/ui/vdb/vdbexchangepanel.{h,cpp}` | 新建 | 面板壳：连接条、页签、三栏容器 |
| `src/ui/paleomainwindow_vdb.cpp`、`paleomainwindow.h` | 新建 / 修改 | `attachVdbExchange`（主窗成员函数，挂主库 `paleo_ui`） |
| `src/app/vdbwiring.{h,cpp}`、`src/app/main.cpp` | 新建 / 修改 | 组装根（`main()` 净零行） |
| `src/services/vdbsettings.{h,cpp}` | 修改 | 上次筛选的读写 |
| `src/services/commandspec.cpp` | 修改 | `view.open.vdbExchange` |
| `docs/progress/ui-ia-u3-cmd-routing-20261208.md`、`docs/UI_LAYER_PLAN.md`、`translations/paleo_{zh_CN,en}.ts` | 修改 | 路由行、家族数、翻译 |
| `cmake/extra-vdb.cmake`、两个清单 | 修改 | `paleo_workflow_vdb`、`paleo_ui_vdb`、测试 |
| `tests/tst_vdbwellrecords.cpp`、`tst_vdbtransferstore.cpp`、`tst_vdbexchangeworkflow.cpp`、`tst_vdbpanel.cpp` | 新建 | 测试 |

---

## Task 0: 分支与基线

- [x] 从 `codex/vdb-exchange-base`（PR-B 的分支，尚未合入）开 `codex/vdb-exchange-download`，叠在它上面（2026-12-11，基于 `6d483430`）；用同一个工作树 `paleo_wt_swarm/vdb-exchange` 和同一个构建目录（本机再冷编一棵树太贵）。PR-B 合入后再 rebase 到 `origin/master`。工作树依赖、子模块、重构建锁同 PR-B 的 Task 0。
- [x] 基线：`tst_vdb*` 三个测试全绿（`ctest -R "^tst_vdb"`，`--repeat until-fail:5`）。整树构建不在这里等：PR-B 的整树构建在重做子模块指针之后必须在最终提交上重做一遍，现在跑完整棵树的结果用不上，而构建目录同一时间只能有一个 ninja；已有的信号是 PR-B 的两次整树构建累计约 1000 条边零失败（其中 270 多条是把测试重新链接到新的 VDB 库）。整树构建放到 Task 7。

---

## Task 1: 线格式记录与网关的离线编解码

**Files:**
- Modify: `src/domain/vdbtypes.h`、`src/services/vdbgateway.{h,cpp}`、`tests/tst_vdbgateway_contract.cpp`

适配器和编排只认这里的类型；引擎的 `VdbRecord`、`VdbCodecProfile` 不出网关。

- [x] **Step 1: domain 增补**

在 `src/domain/vdbtypes.h` 的 `struct VdbUploadItem` 之后、右花括号之前追加：

```cpp
// ---- 线格式记录（设计 §6.1）----

// 一个字段值，带类型。空值与空串不同：空值写出 JSON null，空串写出 ""。
struct VdbWireValue {
  enum class Kind { Null, Number, String, Bool };
  Kind kind = Kind::Null;
  double number = 0;
  QString text;
  bool flag = false;

  static VdbWireValue null() { return {}; }
  static VdbWireValue fromNumber(double value) { VdbWireValue v; v.kind = Kind::Number; v.number = value; return v; }
  static VdbWireValue fromString(const QString &value) {
    VdbWireValue v;
    v.kind = Kind::String;
    v.text = value;
    return v;
  }
  static VdbWireValue fromBool(bool value) {
    VdbWireValue v;
    v.kind = Kind::Bool;
    v.flag = value;
    return v;
  }
  QString toJson() const;
  static VdbWireValue fromJson(const QString &json);
};

// 一条线格式记录：有序的（字段编码, 值）。
struct VdbWireRecord {
  QVector<QPair<QString, VdbWireValue>> fields;
  const VdbWireValue *value(const QString &wireCode) const;
  VdbWireValue *value(const QString &wireCode);
  void set(const QString &wireCode, const VdbWireValue &value);
};

// 字段规则来自 Data_service 的字段目录，Paleo 不另抄字段表。
struct VdbFieldRule {
  QString wireCode, valueType, constraint;
  int decimals = -1;
  bool required = false;
};
```

五个非内联成员（`toJson`、`fromJson`、两个 `value`、`set`）放进新文件 `src/domain/vdbtypes.cpp`（登记进 `paleo_domain`；`cmake/extra-vdb.cmake` 里 `target_sources(paleo_domain PRIVATE src/domain/vdbtypes.cpp)`）。实现很短：

- `VdbWireValue::toJson()`：`Null` → `null`；`Number` → `QString::number(number, 'g', QLocale::FloatingPointShortest)`；`String` → `QJsonDocument(QJsonArray{text}).toJson(Compact)` 去掉首尾的方括号；`Bool` → `true` / `false`。
- `VdbWireValue::fromJson()`：用 `QJsonDocument::fromJson(("[" + json + "]").toUtf8())` 解析，按首元素类型落到四种之一。
- `value()` / `value *value()`：按编码线性查找，找不到返回空指针。
- `set()`：已有则覆盖，没有则追加。

- [x] **Step 2: 写失败测试**

在 `tests/tst_vdbgateway_contract.cpp` 的类里加两个用例（声明放在 `settingsChangedDuringACallApplyAtTheNextCall` 之前——那条约定放最后）；测试文件补 `#include <algorithm>`（`std::find_if`）：

```cpp
  void fieldRulesComeFromTheCatalogue();
  void standardJsonRoundTrip();
```

```cpp
void TestVdbGatewayContract::fieldRulesComeFromTheCatalogue() {
  VdbGateway gateway;
  const auto header = gateway.fields(QStringLiteral("VDB_1"));
  QVERIFY(!header.isEmpty());
  const auto rule = std::find_if(header.cbegin(), header.cend(),
                                 [](const VdbFieldRule &field) { return field.wireCode == QStringLiteral("Longitude"); });
  QVERIFY(rule != header.cend());
  QVERIFY(rule->required);
  QCOMPARE(rule->decimals, 6);
  QVERIFY(!gateway.supportsJson(QStringLiteral("VDB_5"))); // 原始 LAS 没有 JSON 档案
  QVERIFY(gateway.supportsJson(QStringLiteral("VDB_4")));
  QVERIFY(gateway.fields(QStringLiteral("VDB_9999")).isEmpty());
}

void TestVdbGatewayContract::standardJsonRoundTrip() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const QString path = dir.filePath(QStringLiteral("survey.json"));
  VdbWireRecord record;
  record.set(QStringLiteral("Well_Name"), VdbWireValue::fromString(QStringLiteral("A-1")));
  record.set(QStringLiteral("MD"), VdbWireValue::fromNumber(100.5));
  record.set(QStringLiteral("INCL"), VdbWireValue::fromNumber(1.25));
  record.set(QStringLiteral("AZIM"), VdbWireValue::fromNumber(90));
  QString error;
  QVERIFY2(VdbGateway::encode(QStringLiteral("VDB_4"), {record}, path, &error), qPrintable(error));
  QVERIFY(QFileInfo::exists(path));
  QVector<VdbWireRecord> decoded;
  QVERIFY2(VdbGateway::decode(QStringLiteral("VDB_4"), path, &decoded, &error), qPrintable(error));
  QCOMPARE(decoded.size(), 1);
  QVERIFY(decoded.front().value(QStringLiteral("Well_Name"))->text == QStringLiteral("A-1"));
  QCOMPARE(decoded.front().value(QStringLiteral("MD"))->number, 100.5);

  // 缺必填字段：编解码器按标准档案拒绝，错误原文是规则代号。
  VdbWireRecord incomplete;
  incomplete.set(QStringLiteral("Well_Name"), VdbWireValue::fromString(QStringLiteral("A-1")));
  QVERIFY(!VdbGateway::encode(QStringLiteral("VDB_4"), {incomplete}, dir.filePath(QStringLiteral("bad.json")), &error));
  QVERIFY2(error.contains(QStringLiteral("VdbMissingField")), qPrintable(error));
  QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("bad.json"))));
}
```

- [x] **Step 3: 构建并确认失败**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbgateway_contract
```

预期：编译错误，`VdbGateway` 没有 `fields` / `encode` / `decode`。

- [x] **Step 4: 网关增补**

`src/services/vdbgateway.h` 的 `private:` 之前加：

```cpp
  // ---- 离线能力：不连网络，任何线程都能调 ----
  // 字段规则来自 Data_service 的字段目录；不认识的数据集返回空表。
  static QVector<VdbFieldRule> fields(const QString &typeCode);
  // 该数据集有没有标准 JSON 档案（下载侧是模型定义的 JSON）。原始 LAS 数据集没有。
  static bool supportsJson(const QString &typeCode);
  // 按标准档案解码 / 编码。失败返回 false，error 是编解码器的规则代号原文，
  // 例如 "VdbFieldEnum: STRATA_LEVEL"、"VdbMissingField: AZIM"；编码失败不留下目标文件。
  static bool decode(const QString &typeCode, const QString &path, QVector<VdbWireRecord> *records, QString *error);
  static bool encode(const QString &typeCode, const QVector<VdbWireRecord> &records, const QString &path,
                     QString *error);
```

`src/services/vdbgateway.cpp`：离线编解码和字段目录在 `namespace paleo::data`，**不在** `paleo::data::vdb`（传输层才在那里），所以在 `namespace engine = paleo::data::vdb;` 下面加一个别名，再 include 两个头：

```cpp
namespace catalogue = paleo::data; // 离线编解码、字段目录
```

```cpp
#include "paleo_data/vdb_codec.h"
#include "paleo_data/vdb_field_catalog.h"
```

匿名命名空间里加（放在 `toWireUploads` 之后；`fromWire(std::string_view)` 是新增的重载——字段目录给的是 `string_view`，`std::string_view` 到 `const std::string &` 没有隐式转换）：

```cpp
QString fromWire(std::string_view text) {
  return QString::fromUtf8(text.data(), int(text.size()));
}

bool hasStandardProfile(const QString &typeCode) {
  catalogue::VdbCodecProfile profile;
  return catalogue::vdbStandardCodecProfile(toWire(typeCode), profile);
}

QString report(QString *error, const QString &text) {
  if (error) *error = text;
  return false;
}
```

匿名命名空间结束之后、文件末尾的 `} // namespace paleo::vdb` 之前加：

```cpp
QVector<VdbFieldRule> VdbGateway::fields(const QString &typeCode) {
  QVector<VdbFieldRule> result;
  const auto *group = catalogue::vdbDatasetByCode(toWire(typeCode));
  if (!group) return result;
  for (const auto &field : catalogue::vdbStandardFields(*group)) {
    const auto rule = catalogue::vdbWireFieldRule(field);
    VdbFieldRule row;
    row.wireCode = fromWire(field.code);
    row.valueType = fromWire(field.valueType);
    row.constraint = fromWire(field.constraint);
    row.decimals = rule.decimals;
    row.required = rule.required();
    result.append(row);
  }
  return result;
}

bool VdbGateway::supportsJson(const QString &typeCode) { return hasStandardProfile(typeCode); }

bool VdbGateway::decode(const QString &typeCode, const QString &path, QVector<VdbWireRecord> *records,
                        QString *error) {
  if (!hasStandardProfile(typeCode)) return report(error, QStringLiteral("VdbNoStandardProfile: ") + typeCode);
  catalogue::VdbCodecProfile profile;
  catalogue::vdbStandardCodecProfile(toWire(typeCode), profile);
  catalogue::VdbDecodedFile decoded;
  std::string failure;
  if (!catalogue::decodeVdbFile(profile, catalogue::VdbFileFormat::Json, toWire(path), decoded, failure))
    return report(error, fromWire(failure));
  QVector<VdbWireRecord> rows;
  rows.reserve(int(decoded.records.size()));
  for (const auto &record : decoded.records) {
    VdbWireRecord row;
    for (const auto &property : record.properties)
      row.set(fromWire(property.wireCode), VdbWireValue::fromJson(fromWire(property.valueJson)));
    rows.append(row);
  }
  if (records) *records = rows;
  return true;
}

bool VdbGateway::encode(const QString &typeCode, const QVector<VdbWireRecord> &records, const QString &path,
                        QString *error) {
  if (!hasStandardProfile(typeCode)) return report(error, QStringLiteral("VdbNoStandardProfile: ") + typeCode);
  catalogue::VdbCodecProfile profile;
  catalogue::vdbStandardCodecProfile(toWire(typeCode), profile);
  std::vector<catalogue::VdbRecord> wire;
  const auto rules = fields(typeCode);
  for (const auto &record : records) {
    catalogue::VdbRecord row;
    for (const auto &field : record.fields) {
      const auto rule = std::find_if(rules.cbegin(), rules.cend(),
                                     [&field](const VdbFieldRule &candidate) { return candidate.wireCode == field.first; });
      if (rule == rules.cend()) return report(error, QStringLiteral("VdbUnknownField: ") + field.first);
      // projectRow 取自字段目录；编解码器用它核对记录属于哪个数据集。
      const auto *group = catalogue::vdbDatasetByCode(toWire(typeCode));
      const auto *standard = group ? catalogue::vdbStandardFieldByCode(*group, toWire(field.first)) : nullptr;
      if (!standard) return report(error, QStringLiteral("VdbUnknownField: ") + field.first);
      row.properties.push_back({standard->projectRow, toWire(field.first), toWire(field.second.toJson())});
    }
    wire.push_back(std::move(row));
  }
  std::string failure;
  if (!catalogue::writeVdbJsonFile(profile, wire, toWire(path), failure)) return report(error, fromWire(failure));
  return true;
}
```

`#include <algorithm>`、`<string_view>` 加到 `vdbgateway.cpp`。`vdbtypes.h` 加 `#include <QPair>`。

- [x] **Step 5: 构建并确认通过**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbgateway_contract
ctest --test-dir /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build -R "^tst_vdbgateway_contract$" --output-on-failure
```

预期：`Totals: 16 passed`（原有 14 项加这两个用例）。

- [x] **Step 6: 提交**

```bash
git add src/domain/vdbtypes.h src/domain/vdbtypes.cpp src/services/vdbgateway.h src/services/vdbgateway.cpp tests/tst_vdbgateway_contract.cpp cmake/extra-vdb.cmake cmake/module-sources.json
git commit -m "feat(services): VDB 网关补字段规则与标准档案编解码，线格式记录进 domain"
```

执行记录（2026-12-11，提交 `6bbfa241`；实现者子代理实现，独立审查规格加质量，控制者改）。上面的代码片段是计划原样，提交的代码以仓库为准，出入如下：

1. `fromWire` 没有加重载，而是把原来的 `const std::string &` 版本改成 `std::string_view`：两个并存时 `error.what()` 这种字面量实参在两个重载之间二义（计划里“新增重载”那句是错的）。
2. 往返用例的记录补了 `Wellbore_Name`：项目行 37（A01 U）要求必填，不加被 `VdbMissingField` 拒。
3. `VdbFieldRule::valueType` 取合并后的规则 `vdbWireFieldRule(field).valueType`，不是 A02 原始列——和精度、必填同源，编解码器校验值用的就是它。
4. `encode` 只查一遍 `vdbStandardFieldByCode`（原来同一张表查两遍）；`decode` / `encode` 进入时先清空 `error`。
5. **数字写法（审查时实测出来的缺陷）**：`QString::number(v, 'g', QLocale::FloatingPointShortest)` 把 1000 写成 `1e+03`、一百万写成 `1e+06`——是合法 JSON，但网格坐标、整数字段都会踩到。改成从 `'e'` 加最短表示取数字串和十进制指数，自己拼不带指数的十进制；指数在 `[-6, 21)` 之外才保留指数形式。非有限数（NaN、inf）当空值写出；`fromJson` 对读不出来的输入（空串、非法 JSON、数组、对象）一律当空值。
6. `set` 的形参改名 `fieldValue`（原名 `value` 遮蔽同名成员函数）。
7. 头文件注释补全：网关自己的错误代号（`VdbNoStandardProfile`、`VdbUnknownField`），几个不直观的引擎错误（空记录集是 `VdbRecordBudget`、目标已存在是 `VdbOutputPublishFailed`、上传侧不是 JSON 是 `VdbFileFormatMismatch`），档案预算 32 MiB / 十万条，两个函数都不接取消回调。

测试 2 项 → 3 项（契约测试共 15 项）：新增 `wireValueJsonRoundTrips`（转义、布尔、空值、数字逐位往返、记录的取值与覆盖）；`standardJsonRoundTrip` 补了未知字段、目标文件不被覆盖、解码失败不动调用方数据、空值不变成 0；`fieldRulesComeFromTheCatalogue` 补了 A01 一侧的必填。

审查：规格通过；质量无 Critical、1 条 Important、10 条 Minor，全部处理。验证：三个 VDB 测试一起 `--repeat until-fail:5` 通过；clang-tidy 门禁 4 个 TU 通过；Source gates 48 项退出码 0；`module-sources` / `test-modules` 两个清单一致。

---

## Task 2: 适配器（下载方向）

**Files:**
- Create: `src/io/vdbwellrecords.h`、`src/io/vdbwellrecords.cpp`
- Create: `tests/tst_vdbwellrecords.cpp`
- Modify: `cmake/extra-vdb.cmake`（`target_sources(paleo_io PRIVATE …)`、测试登记）

- [x] **Step 1: 写失败测试**

`tests/tst_vdbwellrecords.cpp`，用例与断言：

| 用例 | 断言 |
|---|---|
| `wellHeadTableParsesBack` | 两条井头记录转出的文本用 `parseWellHeadText` 读回（导入链对 `.dat` 走的就是它），井名、X、Y、KB、TD、井底坐标、井型逐项相等；缺 KB、TD 的那条读回是 NaN |
| `stratigraphyTableParsesBack` | 三条分层记录（同一口井两个层）转出后读回，层名、层顶 MD、层底 MD、TVD、时间相等。读回分两步，和 `.dat` 的读法一致：顶界用 `parseWellTopsText`，底界用 `readWellTableBases(path, &error)`（`src/io/welltable.h`）。`writeWellLayerTable` 把底界写在每层的 `# PaleoLayerInterval: {…}` 注释行里，`parseWellTopsText` 自己读不回底界 |
| `surveyAndTimeDepthTablesParseBack` | 测斜站表、时深表用 `parseDeviationText` / `parseTimeDepthText`（按字节解析）读回后逐行相等，井名也相等；时深表文本里不出现 “Petrel checkshots format” |
| `outputIsDeterministic` | 同一批记录转两次，`QByteArray` 逐字节相同；字段顺序倒过来、数字经 JSON 文本绕一圈后输出仍相同（`VdbWireValue` 只存 double，“1”与“1.0”进不到类型里，验证的是值与字段顺序无关） |
| `tablesHaveThePinnedLayout` | 四张表的字节原样：表头行、分隔符、列序、缺值写法；分层底界注释行的 JSON 字段逐项相等 |
| `missingRequiredValuesAreRejected` | 缺 `MD` 的分层行不进表，`rejected` 里有“第 N 条：缺 MD”；全部缺失时返回空并写满 `rejected` |
| `namesTheTablesCannotCarryAreRejected` | 分层井名/层名带空白、逗号、制表符、换行或 `#` 开头；井头井名带制表符/换行、`#` 或起始引号；井型带制表符/换行或起始引号；测斜/时深井名带换行：都拒收并写明原因 |
| `invertedAndDuplicateLayersAreRejected` | `Bottom_MD < MD` 拒收；零厚度保留；同井同名层留首条，后续拒收并指明首条序号 |
| `valuesThatWouldReadBackAsNullAreRejected` | 必填数值或坐标按实际输出精度处理后等于 Paleo 缺值哨兵（如时深 TVDSS = -999）时拒收；分层 MD 按 `formatDepth` 的精确值判断，`-998.996` 不误拒；可选数值等于哨兵时明确置空 |
| `nullTokensAreDropped` | 值为 JSON `null` 的可选字段当缺失处理，不写成 0 或空串 |
| `numbersUseTheCataloguePrecision` | 深度最多 2 位小数、经纬 6 位、角度 6 位；末尾的 0 去掉，整数不带小数点 |

四个解析器的契约（2026-12-11 逐个核对，执行时再读一遍对应函数）：

- **导入链按后缀选读法**（`src/io/dataimport_file.cpp` 的井头、分层两个分支）：`isWellTableContainer(path)` 为真（xlsx、gpkg、shp、geojson、csv、tsv、txt）走 `readWellTable`，其余（含 `.dat`）走 `parseWellHeadText` / `parseWellTopsText`。适配器出的都是 `.dat`，所以对照的是后两个。`readWellTable` 的井头只认 井名 / X / Y / KB / TD 五列，带不了井底坐标和井型——别拿它当读回的尺子。
- **分列**（`splitTokens`，`src/io/wellfileparsers.cpp`）：行里有制表符就按制表符切（保留空列、支持引号），有逗号按逗号切，否则按空白切。井头、测斜、时深用制表符分列，井名里有空格也不会串列；分层表复用 `writeWellLayerTable` 的空白对齐格式，所以分层井名和层名不能带空白或逗号。
- **井头**（`feedWellHeadLine`）：`#` 开头的行跳过；列序 `井名 X Y KB TD BottomX BottomY 井型`，X、Y 必须有，KB、TD、井底、井型可缺。
- **缺值**：`paleo::wellnumeric::parse`（`src/domain/wellnumeric.h`）把空白、`-99999`（`kSmiNull`）、`-9999`、`-999` 等当缺失。可选的数值列缺了就写 `-99999`，不要留空串去凑列数。
- **分层**：直接用 `writeWellLayerTable(tops, bases)`，不自己拼（它写 `#WellTops File From Paleo` 表头、按空白对齐的数据行和底界注释行）。
- **时深**（`feedTimeDepthLine`）：`# Well : 名` 取井名；列序 `TIME(ms) TVDSS TVD MD`，TIME 必须有，其余可缺，三个深度全缺的行被拒收。
- **测斜**（`feedDeviationLine`）：`# Well : 名` 取井名；列序 `MD INCL AZIM`，三列都必须有，缺一行都不进站表。

用例把转出的文本写进 `QTemporaryDir` 里的 `.dat` 文件再读回。

辅助函数：`VdbWireRecord record(std::initializer_list<QPair<QString, VdbWireValue>> fields)`。

登记（`cmake/extra-vdb.cmake` 末尾；`add_paleo_test` 的写法见同文件里 PR-B 的三行）：

```cmake
target_sources(paleo_io PRIVATE src/io/vdbwellrecords.cpp)

add_paleo_test(tst_vdbwellrecords LIBS paleo_io)
```

两个清单跟着重新生成并一起提交：`python tools/check_module_sources.py`、`python tools/check_test_modules.py`（新测试按 `LIBS` 里第一个 `paleo_*` 归模块，这条落在 `io` 键下）。

- [x] **Step 2: 构建并确认失败**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbwellrecords
```

预期：编译错误，找不到 `io/vdbwellrecords.h`。

- [x] **Step 3: 实现适配器**

<!-- file: src/io/vdbwellrecords.h -->

```cpp
// 层：数据
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>
#include <QVector>

#include "../domain/vdbtypes.h"

namespace paleo::io::vdbrecords {

// vdbwellrecords — VDB 线格式记录与 Paleo 表格文本之间的转换（设计 §6）。
// 只认 domain/vdbtypes.h 的线格式类型，不认识引擎。
// 同一份输入两次转换的输出逐字节相同：导入链靠内容摘要判定“项目已存在”。
// 读不回来的记录不进表，原因收在 rejected 里：下载结果和传输记录要把它给用户看。

// 线格式类型在 paleo::vdb 里（domain/vdbtypes.h），不在本名字空间的外层：下面的声明用短名。
using paleo::vdb::VdbWireRecord;

struct WellHeadRow {
  QString name;
  double x = 0, y = 0, kb = 0, td = 0;
  double bottomX = 0, bottomY = 0;
  QString wellType;
  bool hasKb = false, hasTd = false, hasBottom = false, hasWellType = false;
  // X/Y 取自 Longitude/Latitude（记录没给投影坐标）：数值是度，不是工程网格坐标。换算到工程网格
  // （设计 §6.4）要靠这两项。
  bool geographic = false;
  QString coordinateSystem; // Horizontal_coordinate_system 的原文；空 = 记录没声明
};

struct StratigraphyRow {
  QString well, wellbore, horizon, level;
  double topMd = 0, bottomMd = 0, tvd = 0, timeMs = 0;
  bool hasTvd = false, hasTime = false;
};

struct SurveyStation {
  double md = 0, incl = 0, azim = 0;
};

struct TimeDepthRow {
  double twtMs = 0, tvdss = 0;
  double tvd = 0, md = 0;
  bool hasTvd = false, hasMd = false;
};

// ---- 取值：缺失、类型不符、JSON null 一律当缺失 ----
QString recordText(const VdbWireRecord &record, const QString &wireCode);
bool recordNumber(const VdbWireRecord &record, const QString &wireCode, double *out);

// 按字段目录的精度定点输出，去掉末尾的 0；-1 表示不限位数（取最短精确表示）。
QString formatNumber(double value, int decimals);

// ---- 下载方向：线格式记录 → 表格文本 ----
// rejected 收下不能承载的记录的原因：“第 3 条：缺 MD”“第 2 条：Strata_Name 含空白或逗号”
// “第 1 条：Bottom_MD 小于 MD”“第 2 条：TVDSS = -999 是缺值约定”。序号是记录在输入里的位置（1 起）。
// 一条都转不出来时返回空数组，原因都在 rejected 里。每次调用先清空两个输出。
bool wellHeadRows(const QVector<VdbWireRecord> &records, QVector<WellHeadRow> *rows, QStringList *rejected);
bool stratigraphyRows(const QVector<VdbWireRecord> &records, QVector<StratigraphyRow> *rows, QStringList *rejected);
bool surveyRows(const QVector<VdbWireRecord> &records, QVector<SurveyStation> *stations, QStringList *rejected);
bool timeDepthRows(const QVector<VdbWireRecord> &records, QVector<TimeDepthRow> *rows, QStringList *rejected);

// 与现有解析器列契约一致的文本。文件名后缀必须是 .dat（井位表）。
QByteArray wellHeadTable(const QVector<WellHeadRow> &rows);
// destination 非空时把井口、井底换算到目标坐标系（设计 §6.4）：每行来源优先取行自己的
// coordinateSystem，为空时 geographic 行按 EPSG:4326，其余用 source；三处都没有则失败并说明是哪口井。
// destination 为空时与上一个重载逐字节相同。
bool wellHeadTable(const QVector<WellHeadRow> &rows, const QString &source, const QString &destination,
                   QByteArray *out, QString *error);
QByteArray stratigraphyTable(const QVector<StratigraphyRow> &rows);
QByteArray surveyTable(const QString &well, const QVector<SurveyStation> &stations);
QByteArray timeDepthTable(const QString &well, const QVector<TimeDepthRow> &rows);

} // namespace paleo::io::vdbrecords
```

实现的约束（`vdbwellrecords.cpp`）：

- 四个 `*Rows`：按 `Well_Name` 取井名，缺井名的记录一律拒绝；必填值缺失就拒绝整条记录，不用 0 顶替。字段编码以 Data_service 的字段目录为准（`vendor/Data_service/src/services/vdb_field_catalog.cpp` 里各数据集的 `k…Standard[]` 表；Task 1 的 `VdbGateway::fields` 也是从它取的）：井头 `X` / `Y` 没有时取 `Longitude` / `Latitude`，`KB`、`Drilled_MD`（TD）、`Bottom_X` / `Bottom_Y`、`Well_type`；分层 `Strata_Name`、`MD`（层顶）、`Bottom_MD`（层底）、`TOP_TVD`（没有再取 `True_Vertical_Depth`）、`Reflex_Duration`（时间）；时深 `TWT`（时间）、`TVDSS`、`TVD`、`MD`。
- `wellHeadTable`：每行 `井名 X Y KB TD BottomX BottomY 井型`，字段之间一个制表符，行尾 `\n`，不带表头——与 `parseWellHeadText` 的列契约一致。可缺的数值列写 `-99999`，井型缺了不留行尾悬空的制表符。
- 读不回来的记录不进表：名字带分隔符/换行/控制字符、`#` 开头，或按 `splitQuoted` 解析的井名/井型以引号开头；`Bottom_MD < MD`；同井同名层重复；必填数值或坐标按实际输出精度处理后等于 Paleo 缺值哨兵，都在 `rejected` 里写明“第 N 条：…”。`Bottom_MD == MD` 的零厚度层保留。可选数值若写出后会读成哨兵，明确置 `has* = false`，不留假值。
- `WellHeadRow` 保留 `geographic` 与 `coordinateSystem`：X/Y 回退自经纬度时数值是度，不是工程网格；供 Task 5 换算到工程网格。
- `stratigraphyTable`：调现成的 `writeWellLayerTable(tops, bases)`，层底界用 `Bottom_MD`；不另写格式。
- `surveyTable`：首行 `# Well : NAME`，随后每行 `MD INCL AZIM`（一个文件一口井，按井分组由编排做）。
- `timeDepthTable`：首行 `# Well : NAME`，随后每行 `TIME(ms) TVDSS TVD MD`，缺 TVD 或 MD 的位置写 Paleo 井文本的缺值约定 `-99999`（`src/domain/wellnumeric.h` 的 `kSmiNull`；`-999.25` 是 LAS 侧的缺值，不是这里的）。
- `formatNumber(value, -1)`（不限位数）直接复用 Task 1 的最短精确写法 `VdbWireValue::fromNumber(value).toJson()`，不要另写一套。
- 文件不超过 300 行；单个函数不超过 80 行。

- [x] **Step 4: 构建并确认通过**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbwellrecords
ctest --test-dir /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build -R "^tst_vdbwellrecords$" --output-on-failure
```

- [x] **Step 5: 提交**

```bash
git add src/io/vdbwellrecords.h src/io/vdbwellrecords.cpp tests/tst_vdbwellrecords.cpp cmake/extra-vdb.cmake cmake/module-sources.json tests/test-modules.json
git commit -m "feat(io): VDB 线格式记录转 Paleo 表格文本的适配器（下载方向）"
```

执行记录（2026-12-11，提交 `3ae2e303`；实现者子代理实现，独立审查规格加质量，控制者改）。上面的代码片段是计划原样，提交的代码以仓库为准，出入如下：

1. 头文件加 `using paleo::vdb::VdbWireRecord;`：任务原文用短名但没有引入，原样编不过。
2. X/Y 与 Longitude/Latitude **成对**回退，不能各取一半凑成一个点；`WellHeadRow` 增加 `geographic` 与 `coordinateSystem`，供 Task 5 换算到工程网格。
3. 坐标统一按 6 位写；投影 X/Y 目录精度是 4 位，多写的两位去掉末尾 0 后与按 4 位写相同。
4. `Bottom_MD` 按目录当必填；测斜、时深也用制表符分列；每个 `*Rows` 进门先清空 `rows` 与 `rejected`。
5. **第一轮审查（1 Critical、2 Important、5 Minor）**：分层表按空白对齐，层名“盒 8”会读回成层名“盒”、MD=8、X=1250.12，底界丢失且不报错（红测试探针实测）；现在拒收带空白/逗号/制表符/换行/控制字符或 `#` 开头的分层名字。井头井名带制表符/换行会错列，现在拒收。`Bottom_MD < MD` 的层会被静默抹掉底界，现在拒收；零厚度（`==`）保留。同井同名层留首条，后续拒收并指明首条序号。补坐标来源标志、黄金字节/JSON 断言，修正确定性用例的注释与空对空守卫。
6. **第二轮审查（1 Critical、2 Important、2 Minor）**：`Well_type` 可注入新行、井名/井型起始引号会被 `splitQuoted` 吞掉、分层 MD 哨兵检查误用目录 2 位精度、可选数值哨兵未置空、确定性注释仍不准；已全部处理。井型拒收制表符/换行/控制字符/起始引号；井头井名拒收起始引号；分层 MD/Bottom_MD 按 `formatDepth` 的最短精确表示判断（`-998.996` 不误拒，精确 `-999` 拒收）；可选数值写出会读成哨兵时明确置 `has* = false`。
7. **第三轮收口审查（2 Minor）**：注释精度口径已改成“实际输出精度”；补 `-998.996` 的实际临时 `.dat` 往返断言（`parseWellTopsText` + `readWellTableBases`）。

测试 7 项 → 11 项（含 init/cleanup 共 13 项）：新增黄金布局、名字防护、倒置/重复层、哨兵边界四组用例。验证：`tst_vdbwellrecords` 13 项通过；`tst_vdbsettings` / `tst_vdbgateway_contract` / `tst_vdbengine` / `tst_vdbwellrecords` 四个一起 `--repeat until-fail:5` 通过；clang-tidy 门禁 5 个 TU 通过；Source gates 50 项列出、48 项退出码 0、2 项按约定跳过；`module-sources` / `test-modules` 两个清单一致。源码 299 行，最长函数低于 80 行。未做整树构建（按 Task 0 的决定后置到 Task 7）。

---

## Task 3: 传输记录存储

**Files:**
- Create: `src/services/vdbtransferstore.h`、`src/services/vdbtransferstore.cpp`、`src/services/vdbtransferstore_json.cpp`
- Create: `tests/tst_vdbtransferstore.cpp`
- Modify: `src/domain/vdbtypes.h`（阶段与记录）、`cmake/extra-vdb.cmake`

- [x] **Step 1: domain 增补**

`src/domain/vdbtypes.h` 末尾追加：

```cpp
// ---- 传输记录（设计 §4.6、§7）----

enum class VdbTransferStage {
  Queued, Converting, Downloading, Importing, Imported, AlreadyInProject, Failed, Cancelled,
  // 上传侧，PR-D 使用
  PendingUpload, Uploading, UploadedAwaitingSubmit, Submitting, ConvertingUpload, UploadSucceeded, NeedsReview
};

enum class VdbDirection { Download, Upload };
enum class VdbObjectType { Well, Wellbore };

struct VdbTransferRecord {
  QString id;
  VdbDirection direction = VdbDirection::Download;
  QString typeCode, typeId;
  QString resourceName;
  VdbObjectType objectType = VdbObjectType::Well;
  QString objectName;
  QString wellbore;
  QString workArea;
  QString crs;
  QString uploadLogId;   // 上传记录号
  QString conversionLogId; // 转换日志号（设计 §4.6 字段清单）
  QString resourceId;    // 资源号；上传记录首次生成后固定，重试沿用
  QString fileId;
  QString sha256;
  qint64 bytes = 0;
  QString stagingPath;   // 本地暂存路径（工程相对）
  QString assetId, versionId, wellId;
  VdbTransferStage stage = VdbTransferStage::Queued;
  QString errorType, errorText;
  bool unitAssumed = true; // “单位按标准档案假定”
  QDateTime created, updated;
};
```

`#include <QDateTime>` 加到头文件。

- [x] **Step 2: 写失败测试**

`tests/tst_vdbtransferstore.cpp`：

| 用例 | 断言 |
|---|---|
| `opensInsideTheProject` | 文件落在 `<工程>/.paleo/vdb_transfers.json`（经 `dataopsSidecarPath`） |
| `addThenFlushPersists` | 增一条、`flush()`、重开，字段逐项相等；`id` 非空、时间已填 |
| `writesAreCoalesced` | 同一轮里改 20 次阶段，等一轮事件循环后写入计数钩子只被调用一次（不是只比较 mtime） |
| `updateNotifiesBeforeWriting` | `update()` 之后 `changed()` 立即发出，此时还没落盘 |
| `emptyUpdateIsIgnored` | `update(id, {})` 不抛异常、不改记录，留警告 |
| `invalidEnumsAreHandled` | 非法 direction/objectType/stage 序列化时越界安全，回退到明确默认值并留警告 |
| `unknownEnumsAreRejectedAndBackedUp` | JSON 里未知阶段/方向/对象类型不静默降级：跳过该 record、留警告；首次正常写入前把原文件备份成 `.corrupt-<时间戳>` |
| `malformedEnumValuesAreRejected` | 枚举字段存在但值为空串、数字、null、数组或布尔：跳过该 record、留警告，不采用默认值 |
| `backupFailureKeepsOriginalAndDirty` | 损坏文件备份失败时拒写，原字节不变；解除失败后可重试并生成备份 |
| `duplicateIdsAreSkippedAndIdIsImmutable` | 重复 id 只保留首条并留警告；`update()` 回调不能改 id |
| `openFailurePreservesPendingRecords` | 旧工程 dirty 数据写盘失败时 `open()` 返回 false，内存记录与路径保留，不被清空 |
| `corruptFileIsTreatedAsEmpty` | 坏 JSON、根不是对象、没有 `records` 数组、record 不是对象、record 缺 id：`open()` 成功、记录为空、留 `qWarning`；原文件在首次覆盖前备份 |
| `interruptedRecordsSettle` | 下载停在 `Converting`、`Downloading` → `Cancelled`；上传停在 `Uploading` → `PendingUpload`；`UploadedAwaitingSubmit`、`ConvertingUpload` 保持；`Submitting` → `NeedsReview`；重开后先处理事件循环证明归位已自动落盘，再重开校验 |
| `closeFlushesPendingWrites` | 改了不 `flush()` 直接 `close()`，重开能看到改动 |

工程夹具要的只是一个 `DataCatalog *`：照 `tests/tst_dataopssidecar.cpp` 的做法——`QTemporaryDir dir; DataCatalog cat; QVERIFY(cat.open(dir.path(), nullptr));`，不需要建 QGIS 工程（`tst_folderimport` 的 `makeStack` 要 `PROJECT_FIXTURE_DIR` 编译定义、`QgisProjectService::createProject` 和 `paleo_ui`，这里用不上）。

- [x] **Step 3: 实现存储**

<!-- file: src/services/vdbtransferstore.h -->

```cpp
// 层：数据
#pragma once

#include <QObject>
#include <QString>
#include <QVector>

#include <functional>

#include "../domain/vdbtypes.h"

class QJsonObject;
class QTimer;

class DataCatalog;

namespace paleo::vdb {

// 传输记录：工程内 .paleo/vdb_transfers.json，原子写入（QSaveFile），参照 ImportLedger 的写法。
// 只能在工程线程（界面线程）使用。票据永不写入。
class VdbTransferStore : public QObject {
  Q_OBJECT
public:
  explicit VdbTransferStore(QObject *parent = nullptr);
  ~VdbTransferStore() override;

  // 打开时按设计 §7 把停在中间阶段的记录归位。文件缺失或损坏都当空表打开，损坏留一条警告。
  bool open(DataCatalog *catalog, QString *error);
  void close(); // 关之前把待写的内容落盘
  bool isOpen() const;

  QString add(VdbTransferRecord record); // 分配 id 与时间，进待写队列，返回 id
  const VdbTransferRecord *find(const QString &id) const; // 指针在下一次增改前有效
  void update(const QString &id, const std::function<void(VdbTransferRecord &)> &change);
  QVector<VdbTransferRecord> records() const;
  bool flush(); // 立即落盘。工程关闭前调用；失败返回 false 并留警告

signals:
  void changed(); // 每次增改之后发出，先于落盘；界面据此刷新

protected:
  virtual bool backupCorruptFile(); // 测试子类可注入备份失败；生产仍走同一路径
  virtual bool writeNow(); // 测试子类覆写计数/注入写失败；生产仍走同一路径

private:
  void scheduleWrite();

  QVector<VdbTransferRecord> m_records;
  QString m_path;
  bool m_open = false;
  bool m_dirty = false;
  bool m_needsBackup = false; // 装载时发现损坏/未知值；首次覆盖前保全原字节
  QTimer *m_writeTimer;
};

// JSON 与记录互转。公开出来给测试和 PR-D 的上传编排用。ok 为 false 表示未知枚举等不可识别字段。
QJsonObject vdbTransferToJson(const VdbTransferRecord &record);
VdbTransferRecord vdbTransferFromJson(const QJsonObject &json, bool *ok = nullptr);

} // namespace paleo::vdb
```

实现的约束：JSON 往返拆到 `vdbtransferstore_json.cpp`，两个 `.cpp` 各不超过 350 行。路径用 `dataopsSidecarPath(catalog, "vdb_transfers.json")`，读写用 `readJsonFile` / `writeJsonFile`（`namespace paleo`，context `"vdb transfers"`）；JSON 根为 `{"records":[…]}`。装载时对坏 JSON、坏根、非对象 record、缺 id、未知枚举串、重复 id 留警告并跳过受影响 record，同时置 `m_needsBackup`；首次实际覆盖前把原文件复制为 `vdb_transfers.json.corrupt-<yyyyMMddHHmmsszzz>`，备份失败则拒写。`open()` 先关闭旧状态；若旧 dirty 数据落盘失败，返回 false 并保留旧记录/路径，不清空。`update()` 空回调 no-op；回调不能改 id。非法内存枚举序列化越界安全，回退默认值并留警告。写入合并用 `QTimer`（单发、0ms）；归位集中在 `settle()`，重开时若归位改了阶段，标记待写并安排一次落盘。`writeNow()` 为私有虚函数，测试子类覆写计数或注入失败。

登记（`cmake/extra-vdb.cmake`）：`jsonsidecar.h` 和 `catalog/datacatalog.h` 属于 `paleo_store`，`paleo_services_vdb` 现在只链 `paleo_domain`，要补一条链接边：

```cmake
target_sources(paleo_services_vdb PRIVATE
  src/services/vdbtransferstore.cpp
  src/services/vdbtransferstore_json.cpp
  src/services/vdbtransferstore.h)
target_link_libraries(paleo_services_vdb PRIVATE paleo_store)

add_paleo_test(tst_vdbtransferstore LIBS paleo_services_vdb paleo_store)
```

两个清单跟着重新生成并一起提交：`python tools/check_module_sources.py`、`python tools/check_test_modules.py`；`check_layering.py --link-audit` 要过。

- [x] **Step 4: 构建并确认通过**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbtransferstore
ctest --test-dir /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build -R "^tst_vdbtransferstore$" --output-on-failure
```

- [x] **Step 5: 提交**

```bash
git add src/domain/vdbtypes.h src/services/vdbtransferstore.h src/services/vdbtransferstore.cpp src/services/vdbtransferstore_json.cpp tests/tst_vdbtransferstore.cpp cmake/extra-vdb.cmake cmake/module-sources.json tests/test-modules.json
git commit -m "feat(services): VDB 传输记录存储，写入合并与重开归位"
```

执行记录（2026-12-11，提交 `9321333a`；实现者子代理实现，独立审查规格加质量，控制者改）。上面的代码片段是计划原样，提交的代码以仓库为准，出入如下：

1. JSON 往返拆到 `vdbtransferstore_json.cpp`，两个实现文件分别 249 / 177 行，守住 350 行上限。
2. 时间用 `Qt::ISODateWithMs`，避免毫秒在往返时丢失。
3. `writeNow()` / `backupCorruptFile()` 改为 protected virtual 测试钩子：生产走同一路径，测试可精确计数写入、注入写失败或备份失败。
4. **第一轮审查（3 Critical、4 Important）**：空 `update()` 回调会抛 `std::bad_function_call`；旧工程 dirty 数据写盘失败后 `open()` 仍清空唯一内存副本；direction/objectType 非法枚举越界；未知 JSON 枚举静默降级；重复 id 被接受；损坏文件首次覆盖无备份；测试只比 mtime、归位测试被 `close()` 补写掩盖。已全部处理并补红测试。
5. **收口复核（2 Important）**：枚举字段存在但值为空串或非字符串时仍静默降级；失败/备份测试不够硬。已改为“字段存在就必须是非空已知字符串”，并补 `malformedEnumValuesAreRejected`、`backupFailureKeepsOriginalAndDirty`；`openFailurePreservesPendingRecords` 增加 `isOpen()`、解除注入后 `flush()`、重开核对。
6. 损坏/未知/重复文件首次覆盖前备份为 `.corrupt-<时间戳>`，备份失败拒写；`open()` 在旧 dirty 落盘失败时返回 false 并保留 records/path；`close()` 失败保持 open 可重试。
7. 最终复核：Critical 0、Important 0、Minor 0。

测试 7 项 → 14 项（含 init/cleanup 共 16 项）。验证：`tst_vdbtransferstore` 16 项通过；`tst_vdbsettings` / `tst_vdbgateway_contract` / `tst_vdbengine` / `tst_vdbwellrecords` / `tst_vdbtransferstore` 五个一起 `--repeat until-fail:5` 通过；clang-tidy 门禁 7 个 TU 通过；Source gates 50 项列出、48 项退出码 0、2 项按约定跳过；`module-sources` / `test-modules` 两个清单一致。未做整树构建（按 Task 0 的决定后置到 Task 7）。

---

## Task 4: 编排——下载并导入

**Files:**
- Create: `src/workflow/vdbexchangeworkflow.h`、`vdbexchangeworkflow.cpp`、`vdbexchangeworkflow_catalog.cpp`、`vdbexchangeworkflow_download.cpp`、`vdbexchangeworkflow_import.cpp`
- Create: `tests/tst_vdbexchangeworkflow.cpp`、`tests/tst_vdbexchangeworkflow_catalog.cpp`、`tests/tst_vdbexchangeworkflow_lifecycle.cpp`、`tests/vdbexchangeworkflow_testfixture.h`
- Modify: `src/services/vdbsettings.{h,cpp}`、`tests/tst_vdbsettings.cpp`（上次筛选的读写）
- Modify: `src/services/paleotaskservice.{h,cpp}`、`tests/tst_taskservice.cpp`（在调用方已建的任务上跑 worker，不新建任务）
- Modify: `src/workflow/folderimport.{h,cpp}`（导入批次可复用调用方任务）
- Modify: `cmake/extra-vdb.cmake`（新子库 `paleo_workflow_vdb`）

- [x] **Step 1: 写失败测试**

`tests/tst_vdbexchangeworkflow.cpp` 用 `VdbExchangeWorkflow` 的测试子类（覆写 `postJob` 在调用线程同步跑作业，覆写 `requestDownload` / `statuses` / `download` 放假平台，再覆写 `decodeRecords` / `importFiles` 或接真导入）放假网关；导入用真的 `FolderImportWorkflow` 配一个临时工程。

工程夹具（2026-12-11 核对）：照搬 `tests/tst_agentattachmentimport.cpp:16` 的 `ImportProject`（文件内结构体；`QTemporaryDir` + `PaleoProjectStore` + `DataImportService{&store}`，构造里 `store.setProjectPaths(…/project.qgz, …/project.gpkg, …/metadata/project.sqlite)`、`service.setProjectDir(directory.path())`；只链 `paleo_workflow`，不建 QGIS 工程）。`setProject` 要的两个指针在这套夹具上直接拿：

- `DataCatalog *`：`service.catalog()`（`src/io/dataimportservice.h`）。
- `ProjectDataFacade *`：另建一个对象，`facade.setCatalog(service.catalog(), directory.path())`（`src/services/projectdata.h`，注明“测试/注入用；不接管所有权”）。
- “工程里有没有井 X”：`facade.wells()`（`QVector<ProjectWell>`，看 `ProjectWell::name`）。

井表导入不碰 QGIS 工程（`src/io/dataimport_wells.cpp` 里没有 `m_store->`、`QgsProject`），五类文件都走真的 `FolderImportWorkflow(&service, &tasks)`。如果实现时发现某一类在这套夹具上导不进去，再退到 `tst_folderimport.cpp` 的 `makeStack`（要 `QgisProjectService::createProject`、编译定义 `PROJECT_FIXTURE_DIR` 和 `paleo_ui`，PR 模板的 Gate 得写明为什么链 `paleo_ui`），并在执行记录里写明是哪一类、缺什么。用例：

| 用例 | 断言 |
|---|---|
| `downloadImportsFiveDatasets` | 假网关给出五类资源与文件；结果全是 `Imported`；工程里多出一口井的井头、分层、井斜、时深、测井；版本 `extra["vdb"]` 有 `typeCode`、`resourceId`、`sha256`、`uploadLogId`、`wellboreName` |
| `identicalContentIsAlreadyInProject` | 同一批再下一次：结果 `AlreadyInProject`，不产生新版本 |
| `conversionFailureIsRecorded` | 状态到 `Fail`：该行 `Failed`，传输记录里 `errorType`、`errorText` 是平台原文；其余行不受影响 |
| `cancelKeepsFinishedRows` | 第二个文件取回后取消：第一行 `Imported`，第二行 `Cancelled`，记录可重试 |
| `doubleClickStartsOneJob` | 用至少一个真实资源连续调用两次 `downloadAndImport` 并等待导入完成：返回同一个作业号；`PaleoTaskService::tasks()` 始终只有一个任务（导入批次复用 VDB 任务，不另建“导入所选文件”任务） |
| `projectCloseCancelsTransfer` | 第一行已完成/已暂存、第二行传输中调用 `projectAboutToClose()`：第二行及未完成行 `Cancelled`，第一行结果与终态记录不被覆盖；存储已关闭；等待期间不并发修改作业向量 |
| `noProjectReportsFailure` | 没有工程：返回 0，`downloadFinished` 给出“没有打开的工程” |
| `wellDataNeedsAnExistingWell` | 只选了一口井的分层，工程里没有这口井、也没选它的井头：该行 `Failed`，原因写明“工程里没有井 X，先下载它的井头信息”；同一批里带上井头则两行都 `Imported` |
| `completionErrorSettlesPositiveJob` | 正作业号 + 完成 error：所有未完成行 `Failed`，记录带映射的 errorType，任务落失败 |
| `catalogObjectsMergesAllBots` | well / wellbore 两批对象都保留并按 id 去重 |
| `loadResourcesRejectsEmptyQuery` | 空 bot 或空 typeIds：本地回调 InvalidInput，不 postJob |
| `destructorCancelsOwnJobAndKeepsSharedEngine` | 析构取消自有作业并排空，不永久停掉共享引擎；随后仍可 post 新作业 |
| `projectCloseDoesNotStopSharedEngine` | 交互通道忙时关工程，随后仍可 post 新作业 |
| `oldGenerationCannotDedupOrImportIntoNewProject` | 旧工程迟到作业不与新工程同请求去重，也不导入新工程 |
| `importGuardPreventsCrossProjectCommit` | 传给导入批次的 ProjectGuard 在同代为 true、切工程后为 false |
| `lateCatalogCallbacksAreDroppedAfterDestruction` | 工作流析构后迟到目录/资源回调不执行 |
| `cancelledCompletionSettlesMissingRecords` | 正作业号在启动前取消：缺失结果与 Queued 记录都归 Cancelled |
| `capturedGuardDiesWithWorkflow` | 工作流析构后已捕获的 ProjectGuard 返回 false |
| `destructorWaitsForTrackedInteractiveJob` | 析构等待本工作流交互作业排空，不提前返回 |
| `settingsCommitWaitsForDone` | save=true 的 worker 完成后、done 前不提交设置，也不残留候选 gateway |
| `failedResultReconcilesRecordAfterGenerationChange` | 已有失败结果但 queued publish 被代次切换丢弃时，记录仍按结果结算且保留 errorType |
| `synchronousCallbackCanDeleteWorkflow` | 同步完成回调删除 workflow 后，postTrackedJob 不再访问已销毁对象 |

`tests/tst_taskservice.cpp` 同步加 `externalTaskCanDispatchWorker`：`beginExternal` 建一个任务，`dispatchOnTask` 在这个任务上跑 worker；worker 完成后是同一个任务进入终态，`tasks()` 数量不增加；已终态或不属于本服务的任务返回 false。

- [x] **Step 2: 构建并确认失败**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbexchangeworkflow tst_vdbexchangeworkflow_catalog tst_vdbexchangeworkflow_lifecycle
```

- [x] **Step 3: 实现编排**

<!-- file: src/workflow/vdbexchangeworkflow.h -->

```cpp
// 层：功能
#pragma once

#include <QHash>
#include <QMap>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QVector>

#include <functional>
#include <memory>

#include "../domain/importrows.h"
#include "../domain/vdbtypes.h"
#include "../services/vdbengine.h"
#include "../services/vdbsettings.h"

class DataCatalog;
class FolderImportWorkflow;
class PaleoTask;
class PaleoTaskService;
class ProjectDataFacade;
class QTemporaryDir;

namespace paleo::vdb {

class VdbEngine;
class VdbTransferStore;

// 目录快照：重开面板时用它恢复上次的筛选。
struct VdbCatalogSnapshot {
  QVector<VdbChoice> sources;   // 来源软件
  QVector<VdbChoice> packages;  // 上传记录
  QVector<VdbChoice> workAreas;
  QVector<VdbChoice> objects;   // 对象（井/井筒）
  QVector<VdbCrs> coordinateSystems;
  QVector<VdbDataset> datasets; // 下载侧数据集（按 bot 展开后的行）
  VdbLastSelection lastSelection;
  QString loginName;
};

// 一次“下载并导入”。
struct VdbDownloadRequest {
  QString packageId; // 上传记录；空 = 不限
  QString crs;       // 目标坐标系；空 = 沿用来源
  QVector<VdbResource> resources;
};

enum class VdbDownloadOutcome { Imported, AlreadyInProject, Failed, Cancelled };

QString vdbErrorTypeName(VdbErrorKind kind);

struct VdbDownloadResult {
  QString resourceId;
  VdbDownloadOutcome outcome = VdbDownloadOutcome::Failed;
  QString transferId, assetId, versionId, wellId, message;
  QString errorType;
};

// 与 FolderImportWorkflow::ImportDone 同形；类型来自 domain/importrows.h。
using FolderRowResultSink =
    std::function<void(const QVector<FolderRowResult> &, const QString &, bool cancelled)>;

// 已取到暂存目录、等着导入的一个资源。
struct VdbStagedFile {
  VdbResource resource;
  QString transferId;
  QString path;       // 暂存文件的绝对路径
  QString importType; // well_head / well_stratification / time_depth / well_deviation / well_log
  QString wellName;   // JSON 取首条 Well_Name；LAS 取头段 ~W 的 WELL（没写才是资源名）。导入前绑定检查用，
                      // 与导入器认井的规则一致
  QString wellboreName;
  QString crs;        // 井头表里坐标所在的坐标系（空 = 定不出来）；导入时随表交给导入器
  VdbDownloadReceipt receipt;
};

class VdbExchangeWorkflow : public QObject {
  Q_OBJECT
public:
  VdbExchangeWorkflow(VdbEngine *engine, FolderImportWorkflow *importer, PaleoTaskService *tasks,
                      VdbTransferStore *store, QObject *parent = nullptr);
  ~VdbExchangeWorkflow() override;

  VdbConnectionSettings settings() const;
  // 验证并（可选）保存连接设置，再读两个方向的数据集目录，报告授权数量与当前用户。
  // save 为 false 只验证不保存，给连接对话框的“验证连接”用。走交互通道，不会被传输阻塞。
  qint64 applySettings(const VdbConnectionSettings &settings, bool save,
                       const std::function<void(const VdbError &, const VdbCatalogSnapshot &)> &done);
  qint64 loadCatalog(const std::function<void(const VdbCatalogSnapshot &, const VdbError &)> &done);
  // 回调多一个 total：平台的资源总数，没给时是 -1（分页用）。一次查询只针对一个对象类型。
  qint64 loadResources(const VdbResourceQuery &query,
                       const std::function<void(const QVector<VdbResource> &, qint64 total, const VdbError &)> &done);
  // 记住下载页上次的筛选（写应用设置，下次读目录时带回）。视图经它转交，不直接碰 QSettings。
  void rememberLastSelection(const VdbLastSelection &last);

  // 传输通道：申请转换、轮询、取文件、解码、转表格；回到界面线程后导入、写 extra 与传输记录。
  // 返回作业号，同时在任务面板登记一个任务。没有打开的工程时返回 0 并发出一条失败结果。
  qint64 downloadAndImport(const VdbDownloadRequest &request);
  void cancel(qint64 jobId);

  void setProject(ProjectDataFacade *project, DataCatalog *catalog, bool hasGeoreference = false,
                  const QString &projectCrs = QString(), quint64 projectSession = 0);
  void projectAboutToClose(); // 设计 §14 U4：取消传输，等当前作业结束，关存储
  bool hasProject() const;
  bool projectHasGeoreference() const;
  QString projectCrs() const;
  VdbTransferStore *store() const;

signals:
  void settingsChanged();
  void transfersChanged();
  void downloadFinished(qint64 jobId, const QVector<VdbDownloadResult> &results);
  void projectChanged();

protected:
  // 可替换落点：postJob 默认转调 engine->post；三个网关包装默认转调真实 VdbGateway。
  // 测试子类覆写网关包装即可放假平台，再覆写 postJob 在调用线程同步跑作业，不连模拟器。
  virtual qint64 postJob(VdbLane lane, const VdbEngine::Job &job, const VdbEngine::Done &done);
  virtual VdbError requestDownload(VdbGateway &gateway, const QString &bot, const QString &typeId,
                                   const QStringList &resourceIds, QVector<VdbDownloadLog> *out);
  virtual VdbError statuses(VdbGateway &gateway, const QStringList &logIds,
                            QVector<VdbExchangeStatus> *out);
  virtual VdbError download(VdbGateway &gateway, const QString &fileId, const QString &destination,
                            VdbDownloadReceipt *receipt);
  virtual bool decodeRecords(const QString &typeCode, const QString &path, QVector<VdbWireRecord> *records,
                             QString *error);
  virtual VdbError catalogIdentity(VdbGateway &gateway, const VdbConnectionSettings &settings,
                                   VdbCatalogSnapshot *snapshot);
  virtual VdbError catalogDatasets(VdbGateway &gateway, bool upload, const QString &packageId,
                                   QVector<VdbDataset> *out);
  virtual VdbError catalogObjects(VdbGateway &gateway, const QString &bot, QVector<VdbChoice> *out);
  virtual VdbError catalogCoordinateSystems(VdbGateway &gateway, QVector<VdbCrs> *out);
  virtual VdbError resourcePage(VdbGateway &gateway, const VdbResourceQuery &query,
                                QVector<VdbResource> *out, qint64 *total);
  // tableMappings：按文件给导入器的表映射（井头表的坐标系，crs）。
  virtual void importFiles(PaleoTask *task, const QStringList &paths, const QMap<QString, QString> &overrides,
                           const QMap<QString, QVariantMap> &tableMappings,
                           const std::function<bool()> &projectStillCurrent, const FolderRowResultSink &done);
  virtual void saveLastSelection(const VdbLastSelection &last);

private:
  struct DownloadJob {
    DownloadJob();
    ~DownloadJob();
    VdbDownloadRequest request;
    quint64 generation = 0;
    QPointer<PaleoTask> task;
    std::unique_ptr<QTemporaryDir> staging; // 工程卷上的暂存目录
    QVector<VdbStagedFile> staged;
    QHash<QString, QString> transferIds; // resourceId → 传输记录 id
    QVector<VdbDownloadResult> results;
    VdbError completionError;
  };

  VdbError runDownload(const std::shared_ptr<DownloadJob> &job, VdbGateway &gateway,
                       const VdbJobContext &context); // 传输通道线程；只碰 job 与 gateway
  VdbError readCatalogSnapshot(VdbGateway &gateway, const VdbConnectionSettings &settings,
                               VdbCatalogSnapshot *snapshot);
  qint64 postTrackedJob(VdbLane lane, const VdbEngine::Job &job, const VdbEngine::Done &done);
  void importStaged(qint64 jobId);                              // 界面线程
  void finishJob(qint64 jobId, const QString &taskError = QString());
  void stopJobs(bool destroying);
  void failSetup(const std::shared_ptr<DownloadJob> &job, const QString &message);
  void settleTransfer(const QString &transferId, VdbTransferStage stage, const QString &errorType,
                      const QString &errorText);

  QPointer<VdbEngine> m_engine;
  QPointer<FolderImportWorkflow> m_importer;
  QPointer<PaleoTaskService> m_tasks;
  QPointer<VdbTransferStore> m_store;
  QPointer<ProjectDataFacade> m_project;
  QPointer<DataCatalog> m_catalog;
  VdbConnectionSettings m_settings;
  bool m_hasGeoreference = false;
  QString m_projectCrs;
  bool m_closing = false;
  bool m_destroying = false;
  quint64 m_projectGeneration = 0;
  quint64 m_projectSession = 0;
  QSet<qint64> m_pendingJobs;
  int m_posting = 0;
  QHash<qint64, std::shared_ptr<DownloadJob>> m_jobs;
};

} // namespace paleo::vdb
```

`vdbexchangeworkflow_download.cpp` 的实现约束：

- `runDownload` 在传输通道线程上跑，只做网络与转换，不碰工程对象、任务对象或 `VdbTransferStore`。`postJob` 的作业闭包按值捕获 `shared_ptr<DownloadJob>`，不在通道线程读 `m_jobs`；`m_jobs` 只在界面线程访问。三个网关调用一律走受保护虚包装 `requestDownload` / `statuses` / `download`（默认转调 `VdbGateway`），测试才能离线假造平台。暂存目录在 `downloadAndImport`（界面线程）里用 `paleo::managedpath::temporaryDirectory(projectDir, "vdb-in")` 建好放进作业；`runDownload` 只往里面写文件。
- **关闭/析构顺序**：先置关闭标志并请求取消，等待作业安全退出；等待期间界面线程不得 clear/write `job->results` / `job->staged`。`importStaged` 在关闭标志下跳过导入并直接 `finishJob`。结束后只把仍在中间阶段的传输记录归 `Cancelled`，不覆盖 `Imported` / `AlreadyInProject` / `Failed` 等终态。工作流析构也必须取消并等待在飞作业，迟到回调用 `QPointer` 活口并检查。`setProject` / `projectAboutToClose` 递增工程代次；去重、`importStaged`、导入 done 与通道排队的 publish/update 都核对代次，旧工程迟到作业不得导入或写入新工程。引擎是构造参数、所有权不转移给工作流：关闭/析构只取消本工作流 pending 的自有 id，不调用 `cancelAll()` 或永久 `shutdown()`；关工程超时则保留取消中的共享引擎，由代次守卫安全收口。所有 `postJob`（含交互任务）经 `postTrackedJob()` 登记到 GUI 线程的 `m_pendingJobs`，析构同时排空 pending 与下载 job；同步 done 不得留下 pending id。`postJob()` 返回后先用 `QPointer` 确认 workflow 仍存活，再访问 `m_posting` / pending 容器，允许同步回调安全删除 workflow。
- 按（`typeId`, `bot`）分组调 `requestDownload`；轮询用 `vdbWaitFor`，退避 1 秒起、每次翻倍、封顶 30 秒，总超时 30 分钟；每步之间查 `context.cancelled()`。查到就由 `runDownload` 自己返回 `Cancelled`（引擎不改写作业的返回值，见 PR-B Task 5）：已取回的文件照常交回界面线程导入，其余各行记 `Cancelled`。下载/申请转换错误按 `VdbErrorKind` 映射 `Network` / `Limit` / `Configuration` / `LocalFile` 等类别；平台 `Fail` 状态仍保留平台原始 `errorType` / `errorText`。
- 暂存目录随作业销毁；`runDownload` 只使用作业里已建好的目录，不在通道线程读 `m_project` 或 `m_catalog`。
- VDB_5 的文件原样进暂存；其余四类 `decodeRecords` 后按类型调适配器的 `*Rows` 和 `*Table`，写到暂存。`VdbStagedFile` 记录 `wellName` / `wellboreName`：JSON 取首条记录的 `Well_Name` / `Wellbore_Name`，LAS 取 `resourceName`。一条都转不出来时该行 `Failed`，原因取 `rejected` 的第一条。
- 取齐后把作业号经 `QMetaObject::invokeMethod(this, …, Qt::QueuedConnection)` 交回界面线程，再由 `importStaged` 读作业里的 `staged`。
- `importStaged`：一次 `importFiles(task, paths, overrides, done)`，`overrides` 按 `importType` 指定，`linkExternal = false`；逐行按 `FolderRowResult::assetId` 找当前版本，`updateVersionExtra(versionId, {{"vdb", …}}, &error)` 写来源。结果映射：`FolderRowResult::Outcome` 只有 Imported / Unresolved / Failed / Skipped 四种——`Imported` 且 `message` 含「字节已在库」（内部 dedup 命中，`ImportOutcome::AlreadyStored`，见 `src/io/dataimport_folder.cpp` 开头的说明）记 `AlreadyInProject`；其余 `Imported` 记 `Imported`；`Unresolved`、`Skipped`、`Failed` 记 `Failed`，`message` 原样带出。
- 一次“下载并导入”只登记一个 `beginExternal` 任务；导入批次复用这个任务。`PaleoTaskService` 增加 `bool dispatchOnTask(PaleoTask *task, std::function<QString(PaleoTask *)> work, PaleoTask::Priority priority = PaleoTask::Priority::Normal)`：只接受本服务当前会话里仍处于 Running、未取消且尚未派发过 worker 的任务，失败返回 false；服务用 `QSet<PaleoTask *>` 做一次性派发闸，任务终态时移除。成功则用现有 `dispatch()` 把 worker 挂到这个任务上，终态仍走 `queueTaskFinish → applyFinish`。`FolderImportWorkflow::importFiles` 末尾增加可选 `PaleoTask *task = nullptr`，非空时走 `dispatchOnTask`，不再调用 `start()` 建第二个任务；`ImportJob` 另存“调用方提供了任务”的标志，提供后即使 `QPointer` 已空也只能失败/取消，不能退化成新建任务。复用任务的批次不做冲突自动重试（任务终态不可复活），冲突按失败落行。导入 produce 结束时任务由 `TaskRunner` 自动落终态；`finishJob` 只在任务仍 Running 时调 `finishExternal`，已终态后的写 extra/记录失败用 `failPublication` 翻转，不重复发终态。进度用 `context.progress`（引擎会送到界面线程）或同样的排队方式报“转换 / 下载 / 导入”，字节用 `reportBytes`。
- `setProject` 同时接收 `hasGeoreference` / `projectCrs`（~~组装根从 `QgisProjectService::georeference()` 与 `mapConfiguration().mapCrs` 取~~；2026-12-12 订正：工程坐标系取大地参考为 `crs` 时的 `sourceCrs`，不是画布的 `mapCrs`，见 Task 7 执行记录第 11 条）和可选 `projectSession`，发出 `projectChanged()`；下载页据此决定是否提供“工程坐标系”选项。真实工程切换才递增代次并取消旧代作业；同一 session 只更新大地参考状态不换代次。导入批次接收捕获代次/catalog 的 `ProjectGuard`，旧代 produce 即使跑完也不得 commit。guard 用 `QPointer` 同时检查 workflow、project、catalog、store 存活与代次一致，不能捕获裸 `this`。
- `applySettings` 必须先用候选设置完成 `authenticate` / `readCatalog` 验证；验证前保存交互 lane 的 `gateway.settings()`，worker 读取后总是恢复 previous，只有验证成功且 `save=true` 才由 done 回调保存设置、更新 `m_settings`、调用引擎 `applySettings` 并发 `settingsChanged()`。`readCatalog` 先读两个方向的数据集，收集非空 `bot` 后逐个调用 `objects(bot, …)`；每次读本地 vector 再 append/dedup，不能用同一个输出向量覆盖前一个 bot。`loadResources` 在本地拒绝空/空白 `bot` 或空 `typeIds`，不 postJob。`applySettings` / `loadCatalog` / `loadResources` 的迟到回调都用 `QPointer` 活口；引擎拒绝作业（返回 0）时立即回 Configuration 错误，不让调用方一直忙碌。
- 暂存目录、`beginExternal`、`store.add` 或 `postJob` 失败统一收口：已创建的传输记录置 `Failed` / `Cancelled`，任务只结束一次，销毁暂存目录，并发出与请求资源对应的失败结果，不留 `Queued` 孤儿。引擎返回正作业号但完成回调带 error 时同样按 `VdbErrorKind` 结算所有未完成行/记录/任务，不能丢弃 error 后报 generic“未完成”或把任务落成功。`finishJob()` 对每个缺失结果统一结算传输记录：取消写 `Cancelled`，失败写 `Failed` + error kind（无 error 用 `Completion`）；只更新仍处于中间阶段的记录，不覆盖已有终态。已有结果也要对账：若 queued publish 被代次切换丢弃，按结果 outcome 补结算，并保留结果/记录中的 errorType。
- **井头先行**：分层、井斜、时深、测井按 `resolveWell` 绑定已有的井，没有匹配的井不会新建（设计 §15）。所以同一批里井头文件排在 `paths` 最前面先导；导入前先查工程里有没有这口井，没有且本批没带井头，该行直接 `Failed` 并写明原因，不去猜。
- 每个阶段变化先通过 `QMetaObject::invokeMethod(this, …, Qt::QueuedConnection)` 回界面线程 `store->update()`，再更新任务；通道线程绝不直接访问存储或工程对象。进度用 `context.progress`（引擎会送到界面线程）或同样的排队方式报“转换 / 下载 / 导入”，字节用 `reportBytes`。
- **上次的筛选要恢复**（设计 §4.6）：来源软件、上传记录、工区、对象四个选择写进 `QSettings("paleo","paleo")` 的 `vdb/lastSource`、`vdb/lastPackage`、`vdb/lastWorkArea`、`vdb/lastObject`，由工作流的 `loadCatalog` 结果通过 `VdbCatalogSnapshot::lastSelection` 带回，面板重开时回填。读写放在 `src/services/vdbsettings.{h,cpp}`（连接设置已经在那里；照 `loadVdbConnectionSettings` / `saveVdbConnectionSettings` 的写法加 `VdbLastSelection`、`loadVdbLastSelection` / `saveVdbLastSelection`），`tests/tst_vdbsettings.cpp` 加一条往返用例。
- 文件不超过 400 行；`runDownload` 拆成不超过 80 行的小函数。

`cmake/extra-vdb.cmake` 加：

```cmake
add_library(paleo_workflow_vdb STATIC)
target_sources(paleo_workflow_vdb PRIVATE
  src/workflow/vdbexchangeworkflow.h
  src/workflow/vdbexchangeworkflow.cpp
  src/workflow/vdbexchangeworkflow_catalog.cpp
  src/workflow/vdbexchangeworkflow_download.cpp
  src/workflow/vdbexchangeworkflow_import.cpp)
target_include_directories(paleo_workflow_vdb PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_workflow_vdb
  PUBLIC
    paleo_services_vdb
    paleo_io
    paleo_domain
    Qt6::Core)
# 编排要调 FolderImportWorkflow（在 paleo_workflow 里）；子库不得被 paleo_workflow 链回，
# 所以这里 PRIVATE 链它，调用点都在 .cpp 里。
target_link_libraries(paleo_workflow_vdb PRIVATE paleo_workflow)
add_paleo_test(tst_vdbexchangeworkflow LIBS paleo_workflow_vdb paleo_workflow)
add_paleo_test(tst_vdbexchangeworkflow_catalog LIBS paleo_workflow_vdb paleo_workflow)
add_paleo_test(tst_vdbexchangeworkflow_lifecycle LIBS paleo_workflow_vdb paleo_workflow)
```

链接边已核对：`folderimport.cpp` 在 `paleo_workflow`（`cmake/paleo-modules-ui.cmake`），所以定稿就是上面那样——`paleo_workflow_vdb` PRIVATE 链 `paleo_workflow`，`paleo_workflow` 不回链（否则成环，`check_layering.py --link-audit` 对环直接判红）。`.cpp` 里还用到 `metadata/managedpath.h`（`paleo::managedpath::temporaryDirectory`）、`catalog/datacatalog.h`、`services/paleotaskservice.h`、`services/projectdata.h`：它们各自属于哪个 `paleo_*`，用 `grep -rn <文件名> cmake/` 查；`--link-audit` 要求 include 的边都有对应的链接边，缺哪条补哪条。

登记完两个清单跟着重新生成并一起提交：`python tools/check_module_sources.py`、`python tools/check_test_modules.py`。

`VdbLane`、`VdbEngine::Job` 来自 `services/vdbengine.h`（功能层 include 数据层，合规）。

- [x] **Step 4: 构建并确认通过**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbexchangeworkflow tst_vdbexchangeworkflow_catalog tst_vdbexchangeworkflow_lifecycle tst_taskservice tst_folderimport tst_vdbsettings
ctest --test-dir /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build -R "^tst_vdbexchangeworkflow(_catalog|_lifecycle)?$|^tst_vdbsettings$|^tst_(taskservice|folderimport)$" --output-on-failure
```

- [x] **Step 5: 提交**

```bash
git add src/workflow/vdbexchangeworkflow.h src/workflow/vdbexchangeworkflow.cpp src/workflow/vdbexchangeworkflow_catalog.cpp src/workflow/vdbexchangeworkflow_download.cpp src/workflow/vdbexchangeworkflow_import.cpp tests/tst_vdbexchangeworkflow.cpp tests/tst_vdbexchangeworkflow_catalog.cpp tests/tst_vdbexchangeworkflow_lifecycle.cpp tests/vdbexchangeworkflow_testfixture.h src/services/vdbsettings.h src/services/vdbsettings.cpp tests/tst_vdbsettings.cpp src/services/paleotaskservice.h src/services/paleotaskservice.cpp tests/tst_taskservice.cpp src/workflow/folderimport.h src/workflow/folderimport.cpp cmake/extra-vdb.cmake cmake/module-sources.json tests/test-modules.json
git commit -m "feat(workflow): VDB 下载并导入的编排，登记任务、写版本来源与传输记录"
```

执行记录（2026-12-11，提交 `43efb38e`；另有 `254ae930` 网关初始化小修，后续 cherry-pick 回 PR-B）。上面的代码片段是计划原样，提交的代码以仓库为准，出入如下：

1. 为守住 400 行上限，实现拆成 `vdbexchangeworkflow.cpp` / `_catalog.cpp` / `_download.cpp` / `_import.cpp` 四个 TU；测试拆成 `tst_vdbexchangeworkflow` / `_catalog` / `_lifecycle` 三个 target，共享 `vdbexchangeworkflow_testfixture.h`。
2. 一次用户操作只建一个 `beginExternal` 任务；`PaleoTaskService::dispatchOnTask` + `FolderImportWorkflow` supplied-task 复用避免第二个导入任务。supplied-task 测试改为排队期间删除，消除悬挂裸指针导致的同进程重复测试堆损坏。
3. 工程代次贯穿去重、`importStaged`、导入 done 与通道排队的 store 更新；`ProjectGuard` 用 `QPointer` 同时检查 workflow/project/catalog/store。`postTrackedJob()` 跟踪交互与传输任务，析构排空本工作流 pending job；不 `cancelAll()`、不 `shutdown()` 共享引擎。
4. `applySettings` 的 worker 总是在读目录后恢复 previous gateway settings，只有成功且 `save=true` 的 done 才提交活动设置；多 bot 对象读取改为本地 vector append/dedup；空 bot/typeIds 资源查询本地拒绝。
5. 引擎正作业号完成 error、启动前取消、已有结果但 queued publish 被代次丢弃等情况都统一对账传输记录；`finishJob()` 只更新中间态，不覆盖终态，并保留 `errorType`。同步完成回调允许安全删除 workflow。
6. 审查历程：首轮 2 Critical + 7 Important；随后 6 Important、3 Important + 1 Minor、最终 2 Important，均补红测试后修复；最终只读复核 0 缺陷。
7. 五轮回归：`tst_vdbexchangeworkflow` 95/95、`_catalog` 45/45、`_lifecycle` 40/40、`tst_taskservice` 185/185、`tst_folderimport` 145/145、`tst_vdbsettings` 35/35，全部 0 失败。最终 supporting 单轮复跑 37 / 29 / 7 也通过；本地模拟器契约 `tst_vdbgateway_contract` 17/17 通过。
8. clang-tidy：VS `VC\Tools\Llvm\x64\bin\clang-tidy.exe`，13 个 TU 全 OK。Source gates 50 项全部通过；gate-04 首次因 Windows 路径被 bash 吃掉反斜杠 rc=2，改用 `/c/...` 路径重跑 rc=0。`module-sources` / `test-modules` / i18n / ts-stale 均通过。
9. 未做整树构建（按 Task 0 决定后置到 Task 7）。剩余风险：worker 忽略取消超过超时后的理论 UAF 未做强制超时测试；取消后同步导入大文件可能阻塞 GUI；`projectSession=0` 默认把每次 `setProject` 都视为切换，Task 6 必须传真实 session。

---

## Task 5: 界面——面板壳、下载页、连接设置、错误文案

**Files:**
- Create: `src/ui/vdb/vdberrortext.{h,cpp}`、`vdbconnectiondialog.{h,cpp}`、`vdbdownloadpage.{h,cpp}`、`vdbexchangepanel.{h,cpp}`
- Create: `tests/tst_vdbpanel.cpp`
- Modify: `src/domain/vdbtypes.h`、`src/services/vdbgateway.cpp`、`tests/tst_vdbgateway_contract.cpp`（补全筛选查询字段，见下面“筛选映射”一条）
- Modify: `src/io/vdbwellrecords.{h,cpp}`、`tests/tst_vdbwellrecords.cpp`（井位表换算到工程网格，见下面“目标坐标系”一条）
- Modify: `src/workflow/vdbexchangeworkflow_download.cpp`（井头转换时传入目标坐标系）
- Modify: `cmake/extra-vdb.cmake`（新子库 `paleo_ui_vdb`、主库接线）

界面按 DESIGN.md 写：颜色、间距、字号只取 `PaleoTheme::tokens()`；强调色只给主按钮和选中项；语义色必须配文字；表格和树用原生控件样式；进度不做动画。写之前读 `DESIGN.md`，并照着 `src/ui/dialogs/offlinebasemapdialog.cpp`（对话框）、`src/ui/dialogs/storagegovernancedialog.cpp`（紧凑表格模型）的写法。

- [x] **Step 1: 写失败测试**

`tests/tst_vdbpanel.cpp`（离线，`QT_QPA_PLATFORM=offscreen`，工作流用测试子类）：

| 用例 | 断言 |
|---|---|
| `panelHasThreePagesAndWideLayout` | `vdbExchangePanel` 存在；页签依次是“下载”“上传”“传输记录”；内容区宽度不小于 900 逻辑像素时三栏并排 |
| `connectionBarReflectsState` | `setConnected(false, …)` 显示“未连接”；点击连接条发出 `settingsRequested()` |
| `withoutProjectTheActionIsDisabledWithReason` | `setProjectOpen(false)`：主按钮禁用，tooltip 写明“没有打开的工程” |
| `filtersDriveOneQuery` | 改来源软件、工区、输入关键字（防抖后）各只发一次 `filtersChanged`；断言 `source`、`projectId`、`bos`、`resourceName`、`packageId`、`bot` / `typeIds` 与所选值一致（2026-12-11 起 `filtersChanged` 的参数是按对象类型拆开的查询列表，见下面“Step 1 补充”；只勾了一个对象类型时就只带一条） |
| `selectionBadgeCountsChecked` | 勾两行后 `selectedResources()` 是这两条，计数标签是“已选 2 项” |
| `statusColumnComesFromTransfers` | 按传输记录重设（`setTransfers`）后该行状态是“已导入”（2026-12-12 起：页面不再有 `setStage`，状态整表取自当前工程的传输记录） |
| `emptyStates` | 未连接、无数据、无权限三种空状态文案各不相同 |
| `errorTextIsLocalized` | `vdbErrorText` 对 `Authentication`、`Cancelled`、`SubmissionUnknown` 给出互不相同的中文文案；`None` 给空串 |
| `connectionDialogOnlyRequests` | 对话框改字段后点“验证”发 `applyRequested(false)`，点“保存”发 `applyRequested(true)`；对象本身不持有 `QSettings` |

入口默认不显示（`entryEnabled` 关着时 ribbon 上没有“VDB 数据交换”按钮）不在本任务测：入口在 Task 6 的 `paleomainwindow_vdb.cpp` 里建，`PaleoMainWindow` 在主库 `paleo_ui`，`tst_vdbpanel` 只链 `paleo_ui_vdb paleo_workflow_vdb`，看不到它。这条放到 Task 6 的无头运行检查里。

#### Step 1 补充：对照设计文档补齐（2026-12-11 控制者预审，实现中途发现计划漏项）

原计划只覆盖了上面 9 条用例。对照设计文档 §4.6、§5.2、§5.3、§8 逐条核，下面这些是面板必须有的行为，计划里没写进任务；在本任务里一并补上（先补失败测试再实现）。

平台约束（决定了下面的形状）：资源查询一次只能针对**一个对象类型**（`ResourceQuery.bot` 必填，`typeIds` 是该类型下的数据集）。模拟器默认数据里（`vendor/vdb-simulator/fixtures.py`）井头、分层、井斜、测井、时深挂在 `well` 下，侧钻井的分层挂在 `wellbore` 下——所以“同时列出这几类”必然是每个对象类型一条查询，原实现的“只按第一个 bot 发查询、其余静默丢掉”不成立。

| 用例 | 断言 |
|---|---|
| `statusColumnIsDashWithoutTransferRecord` | 没有传输记录的资源状态列是“—”（设计 §5.2）；`setStage(id, Imported)` 后才是“已导入” |
| `datasetTreeGroupsByObjectType` | 数据集树按 `bot` 分组：一级节点是对象类型，二级是数据集；一期支持的五类默认勾选，其余置灰提示“本期暂不支持”，平台没返回的提示“平台未授权”；勾/取消一级节点等于勾/取消其下全部可选数据集 |
| `filtersEmitOneQueryPerObjectType` | 勾了 `well` 下的三类和 `wellbore` 下的一类：只发一次 `filtersChanged`，带两条查询——`bot` / `typeIds` 各归各，`source`、`projectId`、`packageId`、`bos`、`resourceName`、`current`、`size` 两条一致；一个数据集都没勾时发空列表 |
| `paginationDrivesTheQuery` | 资源表底部有“上一页”“下一页”和“第 N/M 页”；`setResources(100 行, 234)` 后点下一页，发出的查询 `current` 是 2、`size` 是 100；筛选变化回到第 1 页；只有一页时两个按钮禁用；总数未知（`total < 0`）且本页满时“下一页”可用 |
| `selectAllAndInvertSelection` | “全选”勾上当前页全部行，“反选”翻转；计数标签跟着变 |
| `defaultOneWellborePerWell` | 对象筛选锁定单口井时，资源表加载后每个数据集只默认勾第一个井筒的行；再手动勾同一口井的另一个井筒时出现提示“两个井筒的数据会并列进入同一口井”。没锁定单口井（按工区浏览）时不默认勾任何行 |
| `resultsExposeLocateAndFailureReason` | `setResults(results)` 后：已导入 / 已存在的行可“定位”，点“定位”发 `locateRequested(assetId)`；失败的行状态是“失败”，原因在状态格的 tooltip 里；取消的行是“已取消” |
| `lastSelectionRestoredFromCatalog` | `setCatalog` 按 `snapshot.lastSelection` 恢复来源软件、上传记录、工区、对象四个下拉 |
| `debounceIs300ms` | 防抖定时器间隔 300 毫秒 |

接口相对上面头文件的改动（最终以提交的文件为准，收尾时用 `planblock.py` 同步回本计划）：

```cpp
// vdbdownloadpage.h
  void setResources(const QVector<VdbResource> &resources, qint64 total = -1); // total < 0：平台没给总数
  void setResults(const QVector<VdbDownloadResult> &results); // 一轮“下载并导入”的逐行结果
  int page() const;      // 从 1 起
  int pageCount() const; // 总数未知时为 0
signals:
  // 每个勾选的对象类型（bot）一条查询，同一轮发出；空列表 = 没有可查询的数据集，清空资源表。
  void filtersChanged(const QVector<VdbResourceQuery> &queries);
```

```cpp
// vdbexchangepanel.h
  // connected 为 false 时显示“未连接”和排查提示；reason 非空时换成它（平台给的失败原因，不弹窗，设计 §8）。
  void setConnected(bool connected, const QString &environment, const QString &loginName,
                    const QString &reason = {});
  VdbDownloadPage *downloadPage() const;
signals:
  void settingsRequested();
  void shown(); // 每次显示时发出：接线层据此在第一次打开面板时才连平台
protected:
  void showEvent(QShowEvent *event) override;
```

实现约束补充：

- 连接条已连接时写全“环境名、当前用户、是否已授权”（设计 §5.2）：`已连接 · <环境> · <用户> · 已授权 N 个数据集`，N 取目录快照里 `datasets` 的条数。
- “定位”是资源表里的一列按钮，只有拿到 `assetId` 的结果行可用。
- 上次筛选的恢复在视图（`setCatalog`）；保存由 Task 5b 的接线层经宿主回调写，视图和编排都不直接写配置。
- `reselect()` 要么被调用要么删掉，不留没人用的私有函数。
- 资源表每页 100 条（`VdbResourceQuery::size` 的默认值）。

2026-12-12 审查修复补的用例（随两个提交一起落）：`objectFilterSendsTheObjectName`、`showErrorResetsThePager`、`mergedPageTakesTheWidestQuery`（`tests/tst_vdbdownloadpage.cpp`）；`conversionNoLongerNeedsAResourceLevelCrs`、`conversionWithoutAnySourceCrsFails`（`tests/tst_vdbwellrecords.cpp`）；`targetCrsConvertsARowThatDeclaresItsOwnCoordinateSystem`、`targetCrsWithoutAnySourceCrsFailsInsteadOfPassingThrough`（`tests/tst_vdbexchangeworkflow.cpp`）。

- [x] **Step 2: 实现四个界面文件**

三个头的完整内容（2026-12-11 起有接口增补——`filtersChanged` 改传查询列表、`setResources` 带总数、新增 `setResults` / 分页 / `shown()` 等，见上面“Step 1 补充”；收尾时以提交的文件同步回这三块）：

<!-- file: src/ui/vdb/vdbexchangepanel.h -->

```cpp
// 层：视图
#pragma once

#include <QWidget>

class QLabel;
class QPushButton;
class QShowEvent;
class QStackedWidget;
class QTabBar;

namespace paleo::vdb {

class VdbDownloadPage;
struct VdbCatalogSnapshot;

// VDB 数据交换面板（设计 §5.1、§5.2）：顶部连接条、三个页签、宽幅内容区。
// 纯视图：只发意图、只显示别人推进来的状态；不创建工作流、引擎、存储，也不向编排拉数据
// （把编排的状态推进来是接线层 vdbpanelwiring 的事）。
class VdbExchangePanel : public QWidget {
  Q_OBJECT
public:
  explicit VdbExchangePanel(QWidget *parent = nullptr);

  void showDownloadPage();
  // connected 为 false 时显示“未连接”和排查提示；reason 非空时换成它（平台给的失败原因，不弹窗，设计 §8）。
  void setConnected(bool connected, const QString &environment, const QString &loginName,
                    const QString &reason = {});
  void setCatalog(const VdbCatalogSnapshot &snapshot); // 交给下载页，并记下已授权的数据集数
  // 没有工程：主按钮禁用并给出原因。工程没有大地参考时不提供“工程坐标系”这一项。
  void setProjectOpen(bool open, bool hasGeoreference = false, const QString &projectCrs = {});
  void setBusy(bool busy, const QString &stage);
  VdbDownloadPage *downloadPage() const;

signals:
  void settingsRequested();
  void shown(); // 每次显示时发出：接线层据此在第一次打开面板时才连平台

protected:
  void showEvent(QShowEvent *event) override;

private:
  QLabel *m_connection = nullptr;
  QPushButton *m_connectionButton = nullptr;
  QTabBar *m_tabs = nullptr;
  QStackedWidget *m_pages = nullptr;
  VdbDownloadPage *m_download = nullptr;
  QWidget *m_upload = nullptr;   // 上传页，PR-D 实装；本期是占位的只读空状态页
  QWidget *m_records = nullptr; // 传输记录页，PR-D 实装；本期是占位的只读空状态页
  int m_authorizedDatasets = 0;
};

} // namespace paleo::vdb
```

<!-- file: src/ui/vdb/vdbdownloadpage.h -->

```cpp
// 层：视图
#pragma once

#include <QHash>
#include <QVector>
#include <QWidget>

#include "../../workflow/vdbexchangeworkflow.h"

class QComboBox;
class QGridLayout;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QStackedWidget;
class QTableWidget;
class QTreeWidget;
class QTreeWidgetItem;
class QVBoxLayout;

namespace paleo::vdb {

// 资源表每页的条数（也是 VdbResourceQuery::size 的默认值）。
constexpr int kVdbPageSize = 100;

// 下载页（设计 §5.3）：筛选条、左栏数据集树、右栏资源表、底部操作条。
// 目录快照、下载请求、阶段类型来自编排头（视图层可以 include 功能层）；页面本身不持有编排，
// 状态全靠外部推进来（生产里是接线层 vdbpanelwiring）。
class VdbDownloadPage : public QWidget {
  Q_OBJECT
public:
  // 一轮查询的结果。一轮里有多个对象类型时各查各的第 N 页：pageCount 取各查询的最大值，不是把总数
  // 加起来算。平台没给总数时 pageCount 为 0，只要有一个查询的页是满的 mayHaveMore 就是 true。
  struct Page {
    QVector<VdbResource> rows;
    int pageCount = 0;
    bool mayHaveMore = false;
  };

  explicit VdbDownloadPage(QWidget *parent = nullptr);

  void setCatalog(const VdbCatalogSnapshot &snapshot); // 数据集树、四个筛选下拉、上次的选择
  void setResources(const QVector<VdbResource> &resources, qint64 total = -1); // 单条查询；total < 0：平台没给总数
  void setResources(const Page &page);                                      // 一轮查询合并后的一页
  void setResults(const QVector<VdbDownloadResult> &results); // 一轮“下载并导入”的逐行结果
  void setTransfers(const QVector<VdbTransferRecord> &records); // 按当前工程的传输记录重设各行状态
  void resetResults(); // 换工程：丢掉上一个工程留下的状态、原因和资产号
  void setConnected(bool connected);
  void setProjectOpen(bool open, bool hasGeoreference, const QString &projectCrs);
  void setBusy(bool busy);
  void showError(const QString &text); // 查询失败的原因，写在空状态里（不弹窗）

  QVector<VdbResource> selectedResources() const;
  QString targetCrs() const; // 空 = 沿用来源
  int page() const;          // 从 1 起
  int pageCount() const;     // 总数未知时为 0
  // 在已加载的资源行里按资源号查名字（下载结果里只带资源号）；没有这一行则为空。
  QString resourceName(const QString &resourceId) const;

protected:
  void showEvent(QShowEvent *event) override;
  void resizeEvent(QResizeEvent *event) override;
  bool eventFilter(QObject *watched, QEvent *event) override;

signals:
  // 每个勾选的对象类型（bot）一条查询，同一轮发出；空列表 = 没有可查询的数据集，清空资源表。
  void filtersChanged(const QVector<VdbResourceQuery> &queries);
  void downloadRequested(const VdbDownloadRequest &request);
  void locateRequested(const QString &assetId); // 结果行的“定位”

private:
  // 筛选条与数据集树在 vdbdownloadpage_datasets.cpp。
  QWidget *buildResults();
  QWidget *buildFilters();
  QWidget *buildDatasets();
  void requery(); // 发一轮 filtersChanged（筛选变化经 300 毫秒防抖并回到第 1 页；翻页立即发）
  void reflow();  // 按可用宽度决定三栏并排还是上下排（操作条的按钮跟着折行）
  void syncDatasetChecks(QTreeWidgetItem *item, int column); // 分组与数据集的勾选互相带动
  void updateBadge();
  void updateEmptyState();
  void updatePager();
  void updateRowStatus(int row);
  void setPage(int page);
  void selectAll();
  void invertSelection();
  void fillRow(int row, const VdbResource &resource, bool checked);
  void clearResults();

  QGridLayout *m_grid = nullptr;
  QHBoxLayout *m_actionLine = nullptr;   // 操作条第一行
  QVBoxLayout *m_actionLines = nullptr;  // 操作条（窄的时候两行）
  QWidget *m_filters = nullptr;
  QWidget *m_datasetColumn = nullptr;
  QWidget *m_results = nullptr;
  QWidget *m_buttonRow = nullptr;           // 全选 / 反选 / 下载并导入
  QWidget *m_scrollHost = nullptr;          // 外层停靠栏滚动区的可视区
  bool m_stacked = false;
  QComboBox *m_source = nullptr;
  QComboBox *m_package = nullptr;
  QComboBox *m_workArea = nullptr;
  QComboBox *m_object = nullptr;
  QLineEdit *m_search = nullptr;
  QTreeWidget *m_datasets = nullptr;
  QTableWidget *m_resources = nullptr;
  QComboBox *m_targetCrs = nullptr;
  bool m_targetCrsChosen = false; // 用户在下拉框里选过目标坐标系（程序重设选项不算）
  QLabel *m_badge = nullptr;
  QLabel *m_pageLabel = nullptr;
  QPushButton *m_previous = nullptr;
  QPushButton *m_next = nullptr;
  QPushButton *m_selectAll = nullptr;
  QPushButton *m_invert = nullptr;
  QPushButton *m_download = nullptr;
  QProgressBar *m_progress = nullptr;
  QLabel *m_empty = nullptr;
  QLabel *m_warning = nullptr;
  QStackedWidget *m_content = nullptr;
  QHash<QString, VdbTransferStage> m_stages;
  QHash<QString, QString> m_messages;  // 失败原因等，放状态格的 tooltip
  QHash<QString, QString> m_assetIds;  // 结果带回的资产：有它的行才能“定位”
  QString m_errorText;
  bool m_permissionDenied = false;
  bool m_syncingTree = false; // 程序自己改勾选状态时不再联动
  int m_page = 1;
  int m_pageCount = 0;
  bool m_fullPage = false;
};

} // namespace paleo::vdb
```

<!-- file: src/ui/vdb/vdbconnectiondialog.h -->

```cpp
// 层：视图
#pragma once
#include <QDialog>
#include "../../domain/vdbtypes.h"
namespace paleo::vdb { class VdbExchangeWorkflow; }
class QCheckBox;
class QCloseEvent;
class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class VdbConnectionDialog : public QDialog {
  Q_OBJECT
public:
  VdbConnectionDialog(const paleo::vdb::VdbConnectionSettings &settings, QWidget *parent = nullptr);
  paleo::vdb::VdbConnectionSettings settings() const;
  void setBusy(bool busy);
  void showError(const QString &error);
  void showVerified(const QString &summary);
signals:
  void applyRequested(bool save);
private:
  void applyPreset(int index);
  void reject() override;
  void closeEvent(QCloseEvent *event) override;
  QComboBox *m_environment = nullptr;
  QLineEdit *m_software = nullptr;
  QLineEdit *m_softwareVersion = nullptr;
  QLineEdit *m_baseUrl = nullptr;
  QLineEdit *m_trustAnchor = nullptr;
  QLineEdit *m_intermediateCa = nullptr;
  QSpinBox *m_helperPort = nullptr;
  QSpinBox *m_timeout = nullptr;
  QCheckBox *m_entryEnabled = nullptr;
  QLabel *m_error = nullptr;
  QPushButton *m_verify = nullptr;
  QPushButton *m_save = nullptr;
  bool m_busy = false;
};
void openVdbConnectionDialog(paleo::vdb::VdbExchangeWorkflow *workflow, QWidget *parent);
```

`vdbdownloadpage.h` 的两个 include（`<QHash>`、`<QPointer>`）已写在上面的块里。实现约束：

- 筛选映射按 Data_service 的 `ResourceQuery`：来源软件 → `source`，上传记录 → `packageId`，工区 → `projectId`，对象 → `bos`，关键字 → `resourceName`，数据集树 → `bot` / `typeIds`。Paleo 的 `VdbResourceQuery` 现缺 `source` / `bos`，本任务补齐并在 `VdbGateway::resources` 映射到线格式；契约测试覆盖这两个字段，不能只在 UI 里保存筛选值。
- 对象名（测试靠它们找控件）：`vdbConnectionBar`、`vdbConnectionStatus`、`vdbConnectionSettings`、`vdbTabs`、`vdbSourceFilter`、`vdbPackageFilter`、`vdbWorkAreaFilter`、`vdbObjectFilter`、`vdbSearch`、`vdbDatasetTree`、`vdbResourceTable`、`vdbTargetCrs`、`vdbSelectionBadge`、`vdbDownloadButton`、`vdbDownloadProgress`、`vdbEmptyState`、`vdbSoftware`、`vdbSoftwareVersion`、`vdbBaseUrl`、`vdbTrustAnchor`、`vdbIntermediateCa`、`vdbHelperPort`、`vdbTimeout`、`vdbEntryEnabled`、`vdbVerifyButton`、`vdbSaveButton`、`vdbDialogError`。
- `VdbExchangePanel::setProjectOpen(open)` 从工作流的 `projectHasGeoreference()` / `projectCrs()` 取状态并转发给下载页；构造时连接 `projectChanged()`，工程开合后自动刷新。
- 数据集树：一期支持的五类可选；其余置灰并提示“本期暂不支持”；平台没授权的置灰并提示“平台未授权”。同一口井默认只勾一个井筒，再勾另一个时用状态栏消息提示“两个井筒的数据会并列进入同一口井”。
- 目标坐标系：默认“工程坐标系”（实现里这个默认值一直没有生效，`c6a1e772` 修掉，见 Task 7 执行记录第 11 条）；工程没有大地参考时不提供这一项，只能“沿用来源”。`setProjectOpen` 带上 `projectCrs`，`setCatalog` 的快照带平台 `coordinateSystems`。选“工程坐标系”时，适配器在转出井位表之前把平台坐标换算到工程网格：每行优先取 `WellHeadRow::coordinateSystem`，为空时 `geographic` 行按 `EPSG:4326`，其余用调用方给的 `source`；不同来源逐行换算后仍按原顺序输出。换算失败该文件 `Failed` 并带原因。换算用现成的 `projectWellCoordinates(QVector<WellHeadRecord> *heads, const QString &source, const QString &destination, QString *error)`（`src/io/welltable.h`）——它吃的是 `domain/wellrecords.h` 的 `WellHeadRecord`，不是适配器的 `WellHeadRow`，所以 `vdbwellrecords.h` 里 `wellHeadTable` 改成带换算的重载（`source` / `destination` 都非空才换算）：

  ```cpp
  // source / destination 都非空时先把坐标换算到目标网格（io/welltable.h 的 projectWellCoordinates）；
  // 换算失败返回 false，原因在 error 里，out 不动。
  bool wellHeadTable(const QVector<WellHeadRow> &rows, const QString &source, const QString &destination,
                     QByteArray *out, QString *error);
  ```

  三个文件（`vdbwellrecords.{h,cpp}`、`tst_vdbwellrecords.cpp`）在本任务里一起改。测试 `wellHeadTableConvertsToTheProjectGrid`（有、无大地参考两条路径）加到 `tst_vdbwellrecords.cpp`。`vdbexchangeworkflow_download.cpp` 转井头表时改调带 `source` / `destination` 的重载，`destination` 取 `DownloadJob::request.crs`；为空时仍走原重载，保持“沿用来源”。
- 进度条超过 1 秒才显示，没有动画。
- 空状态用普通的 `QLabel`（居中、可换行，文字颜色取 `PaleoTheme::tokens()` 的次要文字色）：共享的 `PaleoEmptyStateLabel`（`src/ui/paleoemptystate.h`）的 `.cpp` 登记在主库 `paleo_ui`（`cmake/extra-ux.cmake`），`paleo_ui_vdb` 用它就得链主库、成环。胶囊用 `PaleoTheme::capsuleStyleSheet` 配文字。
- 取票失败时代理没运行或没登录 CEC：连接条显示“未连接”和排查提示（启动数智 CEC 并登录、确认本机代理在运行），不弹窗（设计 §8）。
- 所有面向用户的文字走 `tr()`；颜色不写字面量，间距不写数字。`.ts` 里带命名空间的类按全名记 context（`translations/paleo_zh_CN.ts` 里 `paleo::crossplot::CrossplotCanvas` 的先例）：本任务的 context 是 `paleo::vdb::VdbExchangePanel`、`paleo::vdb::VdbDownloadPage`、`VdbConnectionDialog`（全局命名空间）。`vdberrortext.cpp` 是自由函数，没有 `tr()`：用 `QCoreApplication::translate(“VdbErrorText”, …)`，context 名固定。`.ts` 的更新命令在 Task 6。
- `vdberrortext.{h,cpp}`：`QString vdbErrorText(const VdbError &error)`、`QString vdbStageText(VdbTransferStage stage)`、`QString vdbEnvironmentName(const QUrl &baseUrl)`。错误文案按类别取，类别为 `None` 给空串。
- 连接对话框的预设“本地模拟器”预填 `http://127.0.0.1:19877/vdb/sim`、`paleo-vdb-fixture / 1.0.0`、端口 19876（已对照 `vendor/vdb-simulator/README.md`：软件登记、代理 `19876/getTicket`、业务前缀 `19877/vdb/sim`），按设计 §5.6。忙碌时 `reject()` / `closeEvent()` 都拦截，验证/保存按钮禁用，防止异步验证在途时关窗丢失回调。
- 每个 `.cpp` 不超过 600 行；`ui_size` 闸门要求界面文件不超过 1000 行。

`cmake/extra-vdb.cmake` 加：

```cmake
add_library(paleo_ui_vdb STATIC)
target_sources(paleo_ui_vdb PRIVATE
  src/ui/vdb/vdberrortext.cpp
  src/ui/vdb/vdbconnectiondialog.h
  src/ui/vdb/vdbconnectiondialog.cpp
  src/ui/vdb/vdbdownloadpage.h
  src/ui/vdb/vdbdownloadpage.cpp
  src/ui/vdb/vdbexchangepanel.h
  src/ui/vdb/vdbexchangepanel.cpp)
target_include_directories(paleo_ui_vdb PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_vdb
  PUBLIC
    paleo_ui_theme
    paleo_domain
    paleo_workflow_vdb
    Qt6::Widgets)
# 生产切分：主库 PUBLIC 链子库，面板才进应用链接闭包（同上面 paleo_services → paleo_services_vdb）。
target_link_libraries(paleo_ui PUBLIC paleo_ui_vdb)

add_paleo_test(tst_vdbpanel LIBS paleo_ui_vdb paleo_workflow_vdb)
```

`paleo_ui_theme` 是 `paleotheme.cpp` 所在的子库（`cmake/extra-ui-theme.cmake`），`capsuleStyleSheet` 在那里。新 `src/ui/**` 源挂进 `paleo_ui_<domain>` 子库是 `check_ui_target_sources.py`（G1）要求的写法，`paleo_ui_vdb` 符合。`target_link_libraries(paleo_ui PUBLIC paleo_ui_vdb)` 要求调用时 `paleo_ui` 已经定义——`extra-vdb.cmake` 是在模块库都定义之后才被 include 的（同文件里 `paleo_services PUBLIC paleo_services_vdb` 那一行就是先例）；configure 报目标不存在，就把这一行挪到 `paleo_ui` 定义所在的 `cmake/paleo-modules-ui.cmake` 后面被 include 的位置。登记完两个清单跟着重新生成并一起提交（`module-sources.json` 会多出 `paleo_ui_vdb` 键）：`python tools/check_module_sources.py`、`python tools/check_test_modules.py`；再跑 `python tools/check_ui_target_sources.py`、`python tools/check_test_link_policy.py`。

- [x] **Step 3: 构建并确认通过**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbpanel tst_vdbdownloadpage tst_vdbwellrecords tst_vdbgateway_contract tst_vdbexchangeworkflow
ctest --test-dir /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build -R "^(tst_vdbpanel|tst_vdbdownloadpage|tst_vdbwellrecords|tst_vdbgateway_contract|tst_vdbexchangeworkflow)$" --output-on-failure
```

- [x] **Step 4: 提交**

```bash
git add src/ui/vdb tests/tst_vdbpanel.cpp src/domain/vdbtypes.h src/services/vdbgateway.cpp tests/tst_vdbgateway_contract.cpp src/io/vdbwellrecords.h src/io/vdbwellrecords.cpp tests/tst_vdbwellrecords.cpp src/workflow/vdbexchangeworkflow_download.cpp cmake/extra-vdb.cmake cmake/module-sources.json tests/test-modules.json
git commit -m "feat(ui): VDB 数据交换面板壳、下载页、连接设置对话框"
```

执行记录（2026-12-12，提交 `d4584bfe`；接线层是 Task 5b 的 `da0f6d57`）。上面的三个头文件已按提交的文件同步（`planblock.py`），其余片段是计划原样；与计划的出入：

1. 过程：首轮由实现子代理做出四个界面文件和 `tst_vdbpanel`（应用 + 目标测试构建通过）；控制者预审发现计划漏项后补了「Step 1 补充」和 Task 5b。补充项与接线层由控制者直接实现（实现子代理两次长时间停滞，已停掉）。红测试证据：`tst_vdbdownloadpage` 编译失败（`setResources` 参数不符、没有 `setResults`）；`tst_vdbpanel` 用当前源码重链后 15 过 1 败（`filtersDriveOneQuery` 发出 0 条查询）；`tst_vdbpanelwiring` 编译失败（没有 `resourcePage`、`downloadPage`）。
2. 文件：`vdbdownloadpage.cpp` 472 行 + `vdbdownloadpage_datasets.cpp` 252 行（筛选条与数据集树）；测试 `tst_vdbpanel.cpp` 16 个用例、`tst_vdbdownloadpage.cpp` 14 个用例。面板和下载页都不持有编排（`VdbExchangePanel(QWidget *)`、`VdbDownloadPage(QWidget *)`），状态全由接线层推进。
3. 页面接口相对「Step 1 补充」的增补：`setResources` 多一个合并页重载 `setResources(const VdbDownloadPage::Page &)`（`rows` / `pageCount` / `mayHaveMore`）；`setStage` 换成 `setTransfers(records)`（按当前工程的传输记录整表重设：阶段、失败原因的 tooltip、能否定位）和 `resetResults()`；翻页时页码立即更新；查询失败时分页器复位到第 1 页。
4. 对象筛选传的是对象名称（资源的 `bo`），不是平台内部 id：模拟器按 `item["bo"] not in objects` 过滤（`vendor/vdb-simulator/store.py:253`），传 id 一条都筛不到。因此 `VdbLastSelection.object` 存对象名称。
5. 井位表换算的门控改为只看目标坐标系：选了「工程坐标系」就逐行换算（行自己的声明 → 经纬度行按 EPSG:4326 → 资源行的坐标系），三处都没有时这一项 `Failed`（「井 X 没有坐标系…」）。原先「资源行没带坐标系就不换算」会把没换算的坐标按工程坐标系记进传输记录。
6. 独立审查（只读，一次）：0 Critical、5 Important、6 Minor。成立并已修 8 项：#1 `bos` 传 id；#2 多查询时页数（取各查询的最大值，不是把总数相加）；#3 视图层直接写 QSettings（改为经编排的 `rememberLastSelection`，四个下拉没变不重复写）；#4 坐标系换算的门控；#5 换工程后不清结果缓存、以前会话导入的资源不能定位；#6 查询失败后分页器残留；#7 面板自己轮询传输存储（移到接线层）；#11 布局断言过弱（改为三栏顶边对齐）。按理由保留 3 项：#8 逐行建坐标变换（一个资源就是一口井的一类数据，表里通常只有一行，不做批量优化）；#9 `resourcePage` 在通道线程上碰编排（与 `readCatalogSnapshot` / `runDownload` 两个既有落点同一模式，调用前查 `alive`）；#10 空状态是裸 `QLabel`（`PaleoEmptyStateLabel` 的 .cpp 在主库 `paleo_ui`，子库用不了）。
7. 修后验证：`tst_vdbpanel` 16/16、`tst_vdbdownloadpage` 14/14、`tst_vdbpanelwiring` 19/19、`tst_vdbexchangeworkflow` 21/21、`tst_vdbexchangeworkflow_catalog` 11/11、`tst_vdbexchangeworkflow_lifecycle` 8/8、`tst_vdbwellrecords` 17/17、`tst_vdbgateway_contract` 18/18；五轮回归 40/40 份日志 0 失败。clang-tidy 16 个 TU 全 OK。Source gates 50 项里 49 项 rc=0，只有 `check_ts_stale` 红（62 条新文案还没翻译，Task 6 做翻译时消化）。PR 模板的三个构建闸（组装根 / 测试链接 / ui 源归属）全绿。
8. `tst_vdbengine` 在本机有 1–3 项「10 秒内没开工 / 没结束」的超时失败，每次的用例集合都不同：这是主机被其他会话的构建占满时低优先级通道线程被饿，不是代码缺陷——同一个二进制用高优先级类运行 21/21，3 次全过（3–4 秒）；正常优先级 4 次都超时（60–110 秒）。那段代码属于 PR-B（`6d483430`），本任务没有改。通道线程要不要改用普通优先级留给用户定。
9. 测试里等信号一律用 `QTRY_COMPARE`：`QTest::qWait(350)` 等一个 300 毫秒的防抖在满载主机上会输。
10. 没覆盖：整树构建（Task 7）、应用内无头运行（Task 6）；`paleo_ui_vdb` 还没有挂进主窗。

---

## Task 5b: 面板 ⇄ 编排的接线（补：原计划 Task 5 / 6 都没写谁来驱动面板）

面板是纯视图：只发 `filtersChanged` / `downloadRequested` / `locateRequested` / `settingsRequested`，等别人调 `setConnected` / `setCatalog` / `setResources` / `setResults` / `setBusy`。原计划的 Task 6 只接了 `settingsRequested`，照原计划做完面板能显示、但筛选不出资源、点“下载并导入”没反应。这里补一个接线层，放在 `paleo_ui_vdb` 里（先例 `src/ui/ai/aiconfigurationwiring.cpp`），不依赖主窗，`tst_vdbpanel` 用假编排直接测。

**Files:**
- Create: `src/ui/vdb/vdbpanelwiring.{h,cpp}`
- Modify: `src/workflow/vdbexchangeworkflow.h`、`src/workflow/vdbexchangeworkflow_catalog.cpp`（`loadResources` 回调带总数）、`tests/tst_vdbexchangeworkflow_catalog.cpp`
- Create: `tests/tst_vdbpanelwiring.cpp`（2026-12-12 起：单独成文件，没有放进 `tst_vdbpanel.cpp`）
- Modify: `cmake/extra-vdb.cmake`、`cmake/module-sources.json`、`tests/test-modules.json`

- [x] **Step 1: 写失败测试**

`tests/tst_vdbpanelwiring.cpp`（假编排 `HeldWorkflow` 建在 `vdbexchangeworkflow_testfixture.h` 的 `FakeWorkflow` 之上，把交互通道的作业攥在测试手里、想什么时候回就什么时候回；目录各落点、`resourcePage`、`requestDownload`、`saveLastSelection` 都可覆写）：

| 用例 | 断言 |
|---|---|
| `showingThePanelConnectsLazily` | 构造面板和接线都不连平台；面板第一次 `show()` 才调一次 `loadCatalog`；再次 `show()` 不重复连 |
| `catalogSuccessConnectsAndFillsThePage` | `loadCatalog` 成功：连接条是“已连接 · 本地模拟器 · <登录名> · 已授权 N 个数据集”，页面收到目录，随后发出一次 `filtersChanged` 并逐条调用 `loadResources` |
| `ticketFailureShowsHintWithoutPopup` | `loadCatalog` 返回 `Authentication`：连接条“未连接”带排查提示，页面空状态是“尚未连接”，没有弹窗（`QApplication::topLevelWidgets()` 里没有 `QMessageBox`） |
| `otherCatalogErrorsShowTheReason` | `Network` / `Configuration`：连接条“未连接”后面跟 `vdbErrorText` 的原因，同样不弹窗 |
| `resourceQueriesFanOutPerObjectType` | `filtersChanged` 带两条查询 → `loadResources` 恰好两次，查询原样传递；空列表 → 不调用，表格清空 |
| `staleResourceRepliesAreDropped` | 先后发两轮查询，第一轮的应答后到：表格只反映第二轮 |
| `resourceFailureClearsTheTable` | 一轮里任一条 `loadResources` 回了错误：表格清空、空状态写 `vdbErrorText`，面板不忙碌 |
| `downloadRunsOneJobAndSettlesBusy` | `downloadRequested` → `downloadAndImport` 恰好一次，面板忙碌、主按钮禁用；编排发 `downloadFinished(jobId, results)` 后解除忙碌、页面 `setResults`、宿主 `finished` 收到同一份结果 |
| `locateIsForwardedToTheHost` | 页面 `locateRequested(assetId)` → 宿主 `locate(assetId)` |
| `savedSettingsReconnect` | 编排发 `settingsChanged` → 重新 `loadCatalog` 一次 |
| `filtersAreRememberedThroughTheHost` | 每轮 `filtersChanged` → 宿主 `remember` 收到这轮第一条查询的来源软件、上传记录、工区、对象 |
| `destroyedPartnersStopCallbacks` | 编排销毁后到期的应答不再触碰面板；面板销毁后不再调编排 |
| `transferRecordsDriveStatusAndLocate`（2026-12-12 补） | 存储里有了下载记录（增改 → `transfersChanged`）：状态列是记录的阶段、失败原因在 tooltip、带资产号的行可定位——以前会话导入的资源同样生效 |
| `projectChangeClearsStaleResults`（2026-12-12 补） | 编排发 `projectChanged`：上一个工程留下的状态和资产号清掉，不能再定位 |
| `pageCountIsTheWidestQuery`（2026-12-12 补） | 两个对象类型各 60 / 80 条：页数是 1、没有下一页；100 / 150 条加 80 条：页数是 2；总数未知但有一个查询的页是满的：页数 0、有下一页 |
| `selectionIsRememberedOncePerChange`（2026-12-12 补） | 宿主没给 `remember` 时经编排落盘；翻页、改勾数据集不重复写，改来源软件才再写一次 |

`tests/tst_vdbexchangeworkflow_catalog.cpp` 补两条（编排侧）：

| 用例 | 断言 |
|---|---|
| `loadResourcesReportsTotal` | 假网关回 `total = 234`：回调第二个参数是 234；网关没给总数时是 -1 |
| `loadResourcesExistingCases` | 原有三处调用点改成带 `total` 的回调，断言不变 |
| `rememberLastSelectionGoesThroughTheSeam`（2026-12-12 补） | `rememberLastSelection` 经可替换落点 `saveLastSelection`（默认实现写应用设置；测试不碰注册表） |

编排侧唯一的行为改动（没有业务判断，只是把平台已经给的总数递出来）：

```cpp
// vdbexchangeworkflow.h
  // 回调多一个 total：平台的资源总数，没给时是 -1（分页用）。
  qint64 loadResources(const VdbResourceQuery &query,
                       const std::function<void(const QVector<VdbResource> &, qint64 total, const VdbError &)> &done);
```

- [x] **Step 2: 实现接线层**

<!-- file: src/ui/vdb/vdbpanelwiring.h -->

```cpp
// 层：视图
#pragma once

#include <functional>

#include "../../workflow/vdbexchangeworkflow.h"

namespace paleo::vdb {

class VdbExchangePanel;
class VdbExchangeWorkflow;

// 宿主要做的事，经回调交出去（主窗在 Task 6 接；测试里换成假宿主）。都可以为空。
struct VdbPanelHost {
  std::function<void(const QVector<VdbDownloadResult> &results)> finished; // 一轮下载的结果通知
  std::function<void(const QString &assetId)> locate;                      // 结果行的“定位” → 数据列表
  std::function<void(const VdbLastSelection &last)> remember;              // 记住这轮筛选（设计 §4.6）；为空时经编排写应用设置
};

// 面板 ⇄ 编排的接线（设计 §5.2、§5.3、§8）。面板只发意图，这里把意图转成编排调用、把编排状态推进面板：
// 首次显示才读目录、按对象类型查询并合并、下载结果与传输记录回填状态列、工程开合后重设面板。
// 不画像素、不做业务判断。回调都带存活检查：面板或编排任一销毁后不再回调另一方。
// 接线对象挂在 panel 下、与它同寿命。
void connectVdbPanel(VdbExchangePanel *panel, VdbExchangeWorkflow *workflow, const VdbPanelHost &host = {});

} // namespace paleo::vdb
```

接线规则：

- **首次显示才连**（`shown()`，且只在还没连上时发 `loadCatalog`）：入口默认关闭，不能在应用启动时就去取票。目录在途时不重复发。
- **目录回来**：成功 → `setConnected(true, vdbEnvironmentName(settings().baseUrl), loginName)`、`downloadPage()->setCatalog(snapshot)`；页面自己会发一轮 `filtersChanged`。失败 → `setConnected(false, {}, {}, vdbErrorText(error))`，资源表清空。
- **一轮查询** = 一次 `filtersChanged` 里的全部查询。轮次号加一，每条各发一次 `loadResources`；应答带轮次号，不是最新轮的一律丢弃。最新轮全部到齐后按发出顺序合并，只调一次 `setResources(VdbDownloadPage::Page)`。**页数取各查询的最大值**（每个对象类型各查各的第 N 页；2026-12-12 订正，原计划写的是「总数取各条之和」，那会多出空页）；平台没给总数时，只要有查询的页是满的就标记「可能还有下一页」。任何一条失败都按失败处理（表格清空、空状态写原因）。
- **下载**：`downloadAndImport` 返回的作业号 > 0 才置忙碌；`downloadFinished(jobId, results)` 只解除同一作业号的忙碌，结果交给 `downloadPage()->setResults` 和宿主 `finished`（作业号为 0 的失败结果同样交给两者）。
- **保存过的设置变了**（`settingsChanged`）→ 重新连一次。
- **记住筛选**：每轮 `filtersChanged` 把第一条查询的来源软件、上传记录、工区、对象（`bos` 的第一个）交给 `host.remember`；宿主没给 `remember` 时经编排的 `rememberLastSelection(last)` 写（设计 §4.6）。视图层不直接碰 QSettings（2026-12-12 订正）；四个下拉没变（只是翻页、改勾数据集）不重复写。
- **工程开合**（2026-12-12 补）：订阅 `projectChanged`，先 `downloadPage()->resetResults()`（上一个工程的结果不能留），再按新工程推 `setProjectOpen(hasProject, projectHasGeoreference, projectCrs)`，最后用当前工程打开着的存储里的下载记录整表重设状态列。构造接线对象时也推一次。
- **传输记录**（2026-12-12 补）：订阅 `transfersChanged`，把存储（打开着的时候）里方向为下载、带资源号的记录交给 `downloadPage()->setTransfers`。面板自己不读存储。（2026-12-12 Task 6 审查订正：还要有工程才展示——关工程时记录写不进盘，存储为了不丢唯一副本仍开着，那时记录不属于任何工程；用例 `anOpenStoreWithoutAProjectShowsNoStatus`。）
- **失败一律不弹窗**（设计 §8）：原因只出现在连接条、空状态、结果行三处。

`cmake/extra-vdb.cmake`：`paleo_ui_vdb` 的源加 `src/ui/vdb/vdbpanelwiring.h`、`src/ui/vdb/vdbpanelwiring.cpp`；`cmake/module-sources.json` 重新生成（`python tools/check_module_sources.py`）。

- [x] **Step 3: 构建并确认通过**

```bash
cmake --build build --target tst_vdbpanelwiring tst_vdbexchangeworkflow_catalog
ctest --test-dir build -R "^(tst_vdbpanelwiring|tst_vdbexchangeworkflow_catalog)$" --output-on-failure
```

- [x] **Step 4: 提交**

```bash
git add src/ui/vdb/vdbpanelwiring.h src/ui/vdb/vdbpanelwiring.cpp src/workflow/vdbexchangeworkflow.h src/workflow/vdbexchangeworkflow.cpp src/workflow/vdbexchangeworkflow_catalog.cpp tests/tst_vdbpanelwiring.cpp tests/tst_vdbexchangeworkflow_catalog.cpp cmake/extra-vdb.cmake cmake/module-sources.json tests/test-modules.json
git commit -m "feat(ui): VDB 面板与编排的接线——首次显示才连、按对象类型查询、结果回填"
```

执行记录（2026-12-12，提交 `da0f6d57`）。与计划原样的出入：

1. 测试单独成文件 `tests/tst_vdbpanelwiring.cpp`（630 行、19 个用例），没有放进 `tst_vdbpanel.cpp`：后者加完 Task 5 的补充项已经 369 行。计划表里的 12 个用例都在，另外 4 个是审查修复带进来的（见表）。
2. 编排侧除 `loadResources` 带总数、新增可替换落点 `resourcePage` 外，还加了 `rememberLastSelection(const VdbLastSelection &)` 和可替换落点 `saveLastSelection`（默认实现调 `saveVdbLastSelection`）：「记住筛选」由编排落盘，视图层经它转交。
3. 接线层比计划多三件事（审查 #3、#5、#7）：工程开合后重设面板并以当前工程的传输记录整表回填状态列；订阅 `transfersChanged` 做同样的事（以前会话导入的资源也能定位）；「记住筛选」去重。页数口径改为取各查询的最大值（审查 #2），页面为此增加 `VdbDownloadPage::Page` 和 `setResources(const Page &)`。
4. 红测试证据：行为级 9 条（`Data_service-tools/logs/prc5-reviewA-red.txt`：`findData("obj-9f") == 1`、失败原因为空、换工程后仍可定位、X 仍是 500000、结果 `Imported` 而不是 `Failed` 等）+ 接口级编译失败 60 处（`logs/prc5-reviewB-red.txt`）。实现过程中自己引入又当场改掉的：编排调用点还留着旧的坐标系门控（漏改）、去重初值把「什么都没选」当成「还没记过」、lambda 里的 `QCOMPARE` 把返回类型推成 `void`、`setResources({})` 在两个重载间有歧义。
5. 验证与 Task 5 执行记录第 7–9 条是同一轮（两个提交一起验的）。
6. 留给 Task 6 的约束：`projectOpened` 的槽里要先 `store()->open(catalog)` 再 `bindProject`——`setProject` 会发 `projectChanged`，接线层在那一刻读存储，而 `VdbTransferStore::open()` 自己不发 `changed()`；面板的构造函数不再收编排（`VdbExchangePanel(QWidget *)`）。

---

## Task 6: 组装根、主窗接线、命令与入口、文档与翻译

**Files:**
- Create: `src/app/vdbwiring.h`、`src/app/vdbwiring.cpp`
- Create: `src/ui/paleomainwindow_vdb.cpp`
- Create（执行时补，2026-12-12）：`src/ui/vdb/vdbresulttext.h`、`src/ui/vdb/vdbresulttext.cpp`（一轮下载的结果 → 通知文案，纯函数）、`tests/tst_vdbshellwiring.cpp`（真实壳上的装配回归）
- Modify: `src/ui/paleomainwindow.h`（两个 attach 声明、两个成员、两个私有成员函数；`folderImportWorkflow()` 由私有改公有，见 Step 1 的订正）、`src/app/main.cpp`（净零行，见 Step 2 末）
- Modify: `cmake/extra-vdb.cmake`、`cmake/module-sources.json`、`tests/test-modules.json`（新文件和新测试要有人编）
- Modify: `src/services/commandspec.cpp`、`src/ui/vdb/vdbdownloadpage.{h,cpp}`（`resourceName()`）、`src/ui/vdb/vdberrortext.cpp`（字面量加 `QT_TRANSLATE_NOOP`）、`tests/tst_vdbpanel.cpp`（4 个用例）
- Modify: `docs/progress/ui-ia-u3-cmd-routing-20261208.md`、`docs/UI_LAYER_PLAN.md`、`translations/paleo_zh_CN.ts`、`translations/paleo_en.ts`

- [x] **Step 1: 组装根**

任务服务在 `AppContext` 上（`AppContext::taskSvc()`，`src/app/appcontext.h`）；`PaleoMainWindow` 没有公开的任务服务访问器（只有私有成员 `m_taskSvc`）。所以组装根收 `AppContext *`，同 `main.cpp` 里 `installAgentWellDisplay(…, &ctx, &window)` 的先例。

<!-- file: src/app/vdbwiring.h -->

```cpp
// 层：组装根
#pragma once

class AppContext;
class PaleoMainWindow;

// app/vdbwiring.h — VDB 数据交换的组装根（设计 §4.7）。引擎、传输记录存储、编排都在这里
// 创建，挂在 AppContext 下、与它同寿命；主窗只拿引用注入面板。幂等（objectName 钉死）。
namespace paleo::app {
void installVdbExchange(AppContext *ctx, PaleoMainWindow *window);
}
```

<!-- file: src/app/vdbwiring.cpp -->

```cpp
// 层：组装根
#include "vdbwiring.h"

#include <QDebug>

#include "appcontext.h"
#include "../io/dataimportservice.h"
#include "../qgis/qgisprojectservice.h"
#include "../services/vdbengine.h"
#include "../services/vdbsettings.h"
#include "../services/vdbtransferstore.h"
#include "../ui/paleomainwindow.h"
#include "../workflow/vdbexchangeworkflow.h"

// app/vdbwiring.cpp — VDB 数据交换的装配（设计 §4.7）。引擎、传输记录存储、编排都是 AppContext
// 的直接子对象，按「引擎 → 存储 → 编排」的次序创建：AppContext 析构时按创建的逆序删子对象，
// 编排先走（它还在用的引擎和存储都活着）。编排只拿引用交给主窗，主窗不拥有它们。

namespace paleo::app {
namespace {

// 工程门面、目录、大地参考、工程坐标系、会话号一起交给编排（开工程与改坐标系共用）。
// 工程坐标系是导入数据存放用的那一个：大地参考是 crs 时的 sourceCrs，与导入器、工程装配、图件
// 导入同一个口径。画布的 mapCrs 只是显示坐标系（新建工程默认 EPSG:3857）：拿它当目标，井位先被
// 换到画布的网格、再被导入器换回工程网格，来回一趟字节对不上，同一份数据会生成新版本。
void bindProject(AppContext *ctx, paleo::vdb::VdbExchangeWorkflow *workflow) {
  auto *catalog = ctx->importSvc() ? ctx->importSvc()->catalog() : nullptr;
  const auto &georeference = ctx->projectSvc()->georeference();
  const QString projectCrs =
      georeference && georeference->kind == QLatin1String("crs") ? georeference->sourceCrs : QString();
  workflow->setProject(ctx->projectData(), catalog, georeference && georeference->isComplete(), projectCrs,
                       ctx->projectSvc()->sessionId());
}

// 工程开合（设计 §14 U4）：打开工程后打开传输记录存储、把工程门面和目录交给编排；关之前让编排
// 取消传输、等当前作业结束、关存储。信号在 src/qgis/qgisprojectservice.h。
void followProjects(AppContext *ctx, paleo::vdb::VdbExchangeWorkflow *workflow) {
  if (!ctx->projectSvc()) return;
  QObject::connect(ctx->projectSvc(), &QgisProjectService::projectOpened, workflow, [ctx, workflow] {
    // 先开传输记录存储，再把工程交给编排：setProject 会发 projectChanged，面板的接线层在那一刻读
    // 存储里已有的下载记录（VdbTransferStore::open() 自己不发 changed()）。顺序反了，工程一打开
    // 状态列是空的。
    QString error;
    auto *catalog = ctx->importSvc() ? ctx->importSvc()->catalog() : nullptr;
    if (catalog && !workflow->store()->open(catalog, &error)) {
      // 存储开不了，这个工程就不交给编排。上一个工程的记录写不进盘时，存储为了不丢唯一副本仍开在旧
      // 工程上、换不过来；这时要是照样绑定，新工程的下载会记进旧工程的记录文件，旧工程的状态也会显示
      // 在新工程下。面板上它是「没有打开的工程」，下载入口关着；等那份记录写得动了，下一个工程照常。
      qWarning() << "VDB transfers:" << error;
      workflow->projectAboutToClose();
      return;
    }
    bindProject(ctx, workflow);
  });
  // 工程坐标系/大地参考在工程打开后仍可改：同一会话号再 setProject 只算元数据更新，目标坐标系
  // 选项跟着刷新，不取消在途传输。只对已经交给编排的工程做——存储没开成的工程不能从这里绑上。
  QObject::connect(ctx->projectSvc(), &QgisProjectService::mapConfigurationChanged, workflow,
                   [ctx, workflow] {
                     if (workflow->hasProject()) bindProject(ctx, workflow);
                   });
  QObject::connect(ctx->projectSvc(), &QgisProjectService::projectAboutToClose, workflow,
                   [workflow] { workflow->projectAboutToClose(); });
}
} // namespace

void installVdbExchange(AppContext *ctx, PaleoMainWindow *window) {
  if (!ctx || !window) return;
  QObject *owner = ctx;
  auto *engine = owner->findChild<paleo::vdb::VdbEngine *>(QStringLiteral("vdbExchangeEngine"));
  auto *store = owner->findChild<paleo::vdb::VdbTransferStore *>(QStringLiteral("vdbTransferStore"));
  if (!engine) {
    engine = new paleo::vdb::VdbEngine(owner);
    engine->setObjectName(QStringLiteral("vdbExchangeEngine"));
    engine->applySettings(paleo::vdb::loadVdbConnectionSettings());
  }
  if (!store) {
    store = new paleo::vdb::VdbTransferStore(owner);
    store->setObjectName(QStringLiteral("vdbTransferStore"));
  }
  auto *workflow =
      owner->findChild<paleo::vdb::VdbExchangeWorkflow *>(QStringLiteral("vdbExchangeWorkflow"));
  if (!workflow) {
    workflow = new paleo::vdb::VdbExchangeWorkflow(engine, window->folderImportWorkflow(),
                                                   ctx->taskSvc(), store, owner);
    workflow->setObjectName(QStringLiteral("vdbExchangeWorkflow"));
    followProjects(ctx, workflow);
  }
  window->attachVdbExchange(workflow);
  window->attachVdbExchangeRibbonEntry(workflow); // 面板和功能区入口都在这里挂；两个都幂等
}
} // namespace paleo::app
```

2026-12-12 订正（照代码预检改的，上面文件块已是改后的样子；原计划代码有四处笔误）：

- `window->folderImportWorkflow()` 原是 `PaleoMainWindow` 的私有访问器，组装根调不到 → 在 `paleomainwindow.h` 里把它挪到公有区（仍是非拥有指针，行为不变）。
- `ctx->importSvc()->catalog()` 要 `DataImportService` 的完整类型（`appcontext.h` 里只有前置声明） → `#include "../io/dataimportservice.h"`。
- 主窗要用面板下载页的 `resourceName()` → `#include "vdb/vdbdownloadpage.h"`。
- `openVdbConnectionDialog` 声明在全局命名空间（`vdbconnectiondialog.h`），不是 `paleo::vdb::`。

执行时要核对的几处（都只读、不改被冻结的文件）：

- ~~`projectOpened` 发出时 `ctx->importSvc()->catalog()` 是不是已经是新工程的目录~~（2026-12-11 已核，不需要延后一拍）：同步与异步两条打开路径都是先发 `projectContextRequested` 再发 `projectOpened`（`qgisprojectservice.cpp:178-180`、`qgisprojectservice_async.cpp:482-484`），`AppContext` 在 `projectContextRequested` 上同步跑 `bindProjectOpened`（`appcontext.cpp:481`、`:697`，其中 `m_import->setProjectDir`、`m_projectData->setCatalog` 都在这一趟里）；`m_mapConfiguration` 和 `m_sessionId` 也在 `projectOpened` 之前赋好。所以 `projectOpened` 的槽里取到的目录、门面、坐标系、会话号都已是新工程的。`appcontext.cpp` 那几条函数冻结，不动它。
- `ctx->projectData()`（`ProjectDataFacade *`）和 `window->folderImportWorkflow()`（`src/ui/paleomainwindow.h`）在调用点都已就绪：`installVdbExchange` 排在 `window.attachWorkflows(...)` 之后。
- `VdbEngine` 是 `AppContext` 的 child，生命周期不归 `VdbExchangeWorkflow`；工作流关工程/析构只取消自有作业，不 `cancelAll()`、不 `shutdown()`，引擎由宿主销毁。
- `check_composition_root.py`：引擎、存储、编排、对话框都只能在 `src/app` 或 `src/app/vdbwiring.cpp` 里 `new`；`src/ui/vdb/**` 里不许出现。

- [x] **Step 2: 主窗接线**

`src/ui/paleomainwindow.h`：在 `void attachPaleomapLibrary(DataPage *page);` 之后加声明和两个成员：

```cpp
// 类定义之前（与文件里已有的前置声明并列）
namespace paleo::vdb {
class VdbExchangePanel;
class VdbExchangeWorkflow;
struct VdbDownloadResult;
}

class PaleoMainWindow : public SARibbonMainWindow {
    // …
    void attachPaleomapLibrary(DataPage *page);
    // VDB 数据交换（paleomainwindow_vdb.cpp）：面板 dock、命令绑定、功能区入口。都幂等；
    // 由组装根 installVdbExchange 在窗口显示之前各调一次（main.cpp 里只有那一句）。
    void attachVdbExchange(paleo::vdb::VdbExchangeWorkflow *workflow);
    void attachVdbExchangeRibbonEntry(paleo::vdb::VdbExchangeWorkflow *workflow);
    // …

    // VDB 数据交换面板 dock（attachVdbExchange 建一次）
    QDockWidget *m_vdbPanelDock = nullptr;
    paleo::vdb::VdbExchangePanel *m_vdbPanel = nullptr;
    // …
    // VDB 数据交换：一轮下载的结果通知（设计 §5.7）、结果行“定位”（切到数据页并选中资产）。
    void showVdbResults(const QVector<paleo::vdb::VdbDownloadResult> &results);
    void locateVdbAsset(const QString &assetId);
};
```

成员放在 `m_faultPanelDock` 同一区的私有部分：`paleomainwindow.h` 已经 `#include <QDockWidget>`，直接加 `QDockWidget *m_vdbPanelDock = nullptr;`；`paleo::vdb::VdbExchangePanel *m_vdbPanel = nullptr;` 的类型是带命名空间的类，在 `paleomainwindow.h` 的类定义前面加前置声明 `namespace paleo::vdb { class VdbExchangePanel; }`（文件里已有的前置声明照着写）。

<!-- file: src/ui/paleomainwindow_vdb.cpp -->

```cpp
// 层：视图
// paleomainwindow_vdb — VDB 数据交换的壳接线（设计 §4.7）：面板 dock、命令绑定、功能区入口、一轮
// 下载的结果通知和结果行的“定位”。入口另起成员函数挂，不写进行数已冻结的 attachWorkflows
// （paleomainwindow_attach.cpp）、attachWellSection 和 buildRibbonPanels（ribbonpanels.cpp）。
#include "paleomainwindow.h"

#include <QDebug>
#include <QDockWidget>

#include "pages/datapage.h"
#include "paleoicons.h"
#include "vdb/vdbconnectiondialog.h"
#include "vdb/vdbdownloadpage.h"
#include "vdb/vdbexchangepanel.h"
#include "vdb/vdbpanelwiring.h"
#include "vdb/vdbresulttext.h"
#include "workspacedockdocuments.h"
#include "../services/vdbsettings.h"

void PaleoMainWindow::attachVdbExchange(paleo::vdb::VdbExchangeWorkflow *workflow)
{
  if (!workflow || m_vdbPanelDock)
    return;
  m_vdbPanel = new paleo::vdb::VdbExchangePanel(this); // 纯视图，不持有编排
  m_vdbPanelDock = new PaleoDockWidget(tr("VDB 数据交换"), this);
  // 布局与面板管理按对象名保存和列菜单，对象名和标题都不能省。
  m_vdbPanelDock->setObjectName(QStringLiteral("vdbPanelDock"));
  m_vdbPanelDock->setWidget(m_vdbPanel);
  addDockWidget(Qt::RightDockWidgetArea, m_vdbPanelDock);
  m_vdbPanelDock->hide(); // 与其他专业 dock 同惯例：按需唤出
  bindCommand(QStringLiteral("view.open.vdbExchange"),
              [this, dock = m_vdbPanelDock](const QVariantMap &) {
                m_vdbPanel->showDownloadPage();
                WorkspaceDockDocuments::open(this, dock);
              },
              [this] { return m_vdbPanel ? QString() : tr("VDB 数据交换不可用"); });
  connect(m_vdbPanel, &paleo::vdb::VdbExchangePanel::settingsRequested, this,
          [workflow, this] { openVdbConnectionDialog(workflow, this); });
  // 面板 ⇄ 编排的接线（Task 5b）。宿主要做的两件事在这里接：结果通知、定位到数据列表。
  paleo::vdb::VdbPanelHost host;
  host.finished = [this](const QVector<paleo::vdb::VdbDownloadResult> &results) { showVdbResults(results); };
  host.locate = [this](const QString &assetId) { locateVdbAsset(assetId); };
  paleo::vdb::connectVdbPanel(m_vdbPanel, workflow, host);
}

// 功能区入口：「数据管理」页签里已有的「数据导入」面板（ribbonpanels.cpp 的 addDataImportRibbon 建的）
// 上多一个大按钮。入口开关默认关着（设计 §14），连接设置保存成功之后才露出来。
void PaleoMainWindow::attachVdbExchangeRibbonEntry(paleo::vdb::VdbExchangeWorkflow *workflow)
{
  if (!workflow || findChild<QAction *>(QStringLiteral("ribbonOpenTask.data.vdbExchange")))
    return; // installVdbExchange 幂等：重复接线不新增动作和连接
  // 按对象名找面板：findChild<SARibbonPanel *>() 取到哪个取决于面板的添加顺序。面板还没建就不建
  // 动作——悬空的动作没人看得见，对象名守卫还会挡住下一次补挂。
  auto *panel = findChild<SARibbonPanel *>(QStringLiteral("ribbonPanel.data.import"));
  if (!panel) {
    qWarning() << "VDB exchange entry: ribbon panel ribbonPanel.data.import not found";
    return;
  }
  const QString id = QStringLiteral("view.open.vdbExchange");
  auto *action = new QAction(PaleoIcons::qgisTheme(QLatin1String("mActionEditCopy.svg")),
                             tr("VDB 数据交换"), this);
  action->setObjectName(QStringLiteral("ribbonOpenTask.data.vdbExchange"));
  action->setToolTip(tr("从 VDB 下载井筒数据到当前工程，或把工程数据上传到 VDB。"));
  action->setWhatsThis(action->toolTip());
  panel->addLargeAction(action);
  const auto updateVisibility = [action] {
    action->setVisible(paleo::vdb::loadVdbConnectionSettings().entryEnabled);
  };
  updateVisibility();
  connect(workflow, &paleo::vdb::VdbExchangeWorkflow::settingsChanged, this, updateVisibility);
  routeCommand(action, id);
}

// 一轮下载结束（设计 §5.7）：有到工程里的走状态栏；有失败的走警告并逐项点名；只有已取消的不弹。
void PaleoMainWindow::showVdbResults(const QVector<paleo::vdb::VdbDownloadResult> &results)
{
  auto *page = m_vdbPanel ? m_vdbPanel->downloadPage() : nullptr;
  const auto notice = paleo::vdb::vdbResultNotice(results, [page](const QString &resourceId) {
    return page ? page->resourceName(resourceId) : QString();
  });
  if (notice.level == 2) PaleoNotify::warning(this, notice.title, notice.text);
  else if (notice.level == 1) PaleoNotify::information(this, notice.title, notice.text);
}

// 结果行的“定位”：切到数据页，选中这条记录导入出来的资产（列表和实体视图随之定位）。
void PaleoMainWindow::locateVdbAsset(const QString &assetId)
{
  if (assetId.isEmpty())
    return;
  showPage(QStringLiteral("data"));
  if (auto *page = findChild<DataPage *>())
    page->selectAsset(assetId);
}
```

2026-12-11 补（预审发现原计划只接了“连接设置”一个信号，面板没有驱动者）：

- `paleomainwindow.h` 紧挨 `attachVdbExchange` 再声明两个私有成员函数：`void showVdbResults(const QVector<paleo::vdb::VdbDownloadResult> &results);`、`void locateVdbAsset(const QString &assetId);`（`QVector` 已随 `<QVector>` 可用，不可用就补 include；类型在 `workflow/vdbexchangeworkflow.h`，头文件里用前置声明 `namespace paleo::vdb { struct VdbDownloadResult; }` 即可）。
- `showVdbResults`（设计 §5.7）：有“已导入”的走状态栏 `PaleoNotify::information(this, …)`，摘要是导入数与“工程中已存在”数；有失败项用 `PaleoNotify::warning(this, …)`，正文逐项写“资源名：原因”；只有已取消的不弹通知（行内已显示）。`PaleoNotify` 的调用写法照 `paleomainwindow_projectsetup.cpp:21`。
- `locateVdbAsset`：切到数据页（`showPage(QStringLiteral("data"))`），再调数据页的 `DataPage::selectAsset(assetId)`（`src/ui/pages/datapage.h:52`，“选中资产 + 实体视图定位”，内部会调 `DataListPanel::selectAssetInViews`）。`DataPage` 是 `attach` 里建的（`paleomainwindow_attach.cpp:533`），主窗没有留成员指针，用 `findChild<DataPage *>()` 取（`#include "pages/datapage.h"`）。
- 面板管理（设计 §5.1）：已核（2026-12-11），不需要额外动作。`PaleoMainWindow::addDockWidget` 被重写为转调 `m_dockManager->addDock(area, dock)`（`paleomainwindow.cpp:266-269`）；“布局与面板管理”菜单每次由 `m_dockManager->createMenu(this)` 现建（`paleomainwindow_ribbon.cpp:404`）；布局状态按对象名保存（`paleomainwindow_docks.cpp:884` 的 `windowState`）。所以上面代码里的 `addDockWidget(Qt::RightDockWidgetArea, m_vdbPanelDock)` 就是登记——`setObjectName("vdbPanelDock")` 和标题不能省。
- Step 5 的无头运行检查多一条：默认设置下 `vdbPanelDock` 存在、隐藏，入口动作不可见。

通知文案单独成一对文件（纯函数，`tst_vdbpanel` 直接测；主窗只负责按级别调 `PaleoNotify`）。`nameOf` 传下载页的 `resourceName()`——结果里只有资源号，通知里要写资源名：

<!-- file: src/ui/vdb/vdbresulttext.h -->

```cpp
// 层：视图
#pragma once
#include <QString>
#include <QVector>
#include <functional>
#include "../../workflow/vdbexchangeworkflow.h"
namespace paleo::vdb {
// 一轮下载结束后的通知（设计 §5.7）。level 为 0 时不弹：只有已取消的，行内已经写明。
// level：1 = 状态栏信息（PaleoNotify::information）；2 = 警告（PaleoNotify::warning）。
struct VdbResultNotice {
  int level = 0;
  QString title;
  QString text;
};
// nameOf 把资源号换成资源名（结果里只带资源号）；查不到或没给时用资源号。
VdbResultNotice vdbResultNotice(const QVector<VdbDownloadResult> &results,
                                const std::function<QString(const QString &resourceId)> &nameOf = {});
}
```

<!-- file: src/ui/vdb/vdbresulttext.cpp -->

```cpp
// 层：视图
#include "vdbresulttext.h"
#include <QCoreApplication>
#include <QStringList>

namespace paleo::vdb {
namespace {
QString text(const char *source) { return QCoreApplication::translate("VdbResultText", source); }
} // namespace

VdbResultNotice vdbResultNotice(const QVector<VdbDownloadResult> &results,
                                const std::function<QString(const QString &resourceId)> &nameOf) {
  int imported = 0, existing = 0, failed = 0;
  QStringList failures;
  for (const VdbDownloadResult &result : results) {
    switch (result.outcome) {
    case VdbDownloadOutcome::Imported: ++imported; break;
    case VdbDownloadOutcome::AlreadyInProject: ++existing; break;
    case VdbDownloadOutcome::Cancelled: break; // 行内已经写明，不进通知
    case VdbDownloadOutcome::Failed: {
      ++failed;
      QString name = nameOf ? nameOf(result.resourceId) : QString();
      if (name.isEmpty()) name = result.resourceId;
      QString reason = result.message.trimmed();
      if (reason.isEmpty()) reason = result.errorType.isEmpty() ? text(QT_TRANSLATE_NOOP("VdbResultText", "失败")) : result.errorType;
      failures.append(text(QT_TRANSLATE_NOOP("VdbResultText", "%1：%2")).arg(name, reason));
      break;
    }
    }
  }
  VdbResultNotice notice;
  QStringList lines;
  if (imported && existing) lines << text(QT_TRANSLATE_NOOP("VdbResultText", "已导入 %1 项，工程中已存在 %2 项。")).arg(imported).arg(existing);
  else if (imported) lines << text(QT_TRANSLATE_NOOP("VdbResultText", "已导入 %1 项。")).arg(imported);
  else if (existing) lines << text(QT_TRANSLATE_NOOP("VdbResultText", "工程中已存在 %1 项，没有重复导入。")).arg(existing);
  if (failed) {
    notice.level = 2;
    notice.title = text(QT_TRANSLATE_NOOP("VdbResultText", "VDB 下载完成：%1 项失败")).arg(failed);
    lines += failures;
  } else if (imported || existing) {
    notice.level = 1;
    notice.title = text(QT_TRANSLATE_NOOP("VdbResultText", "VDB 下载完成"));
  }
  notice.text = lines.join(QLatin1Char('\n'));
  return notice;
}
} // namespace paleo::vdb
```

`PaleoDockWidget` 定义在 `paleomainwindow.h` 里（没有单独的 `paleodockwidget.h`）；`WorkspaceDockDocuments::open(QWidget *window, QDockWidget *dock)` 是静态函数（`src/ui/workspacedockdocuments.h`）。

ribbon 入口（同一文件里，由 `installVdbExchange` 在 `window.show()` 之前调用一次）。动作的写法照 `paleomainwindow_ribbon.cpp` 里 `addTask` 那个 lambda（`PaleoIcons::qgisTheme(QLatin1String(…))`、`setObjectName`、`setToolTip` / `setWhatsThis`、`panel->addLargeAction`、`bindCommand`、`routeCommand`）；落点是 `ribbonpanels.cpp` 的 `addDataImportRibbon` 建的「数据导入」面板（对象名 `ribbonPanel.data.import`，2026-12-11 按代码核过）：

（2026-12-12 起不再在这里另抄一份：实现见上面文件块里的 `attachVdbExchangeRibbonEntry`。）

图标不新画、不猜名字：主题图标编译在 QGIS 的资源里，名字不对只会得到一个空图标。上面用的 `mActionEditCopy.svg` 是仓库里已经在用的（两个文档之间带箭头，最接近“交换”）。入口开关变化后按钮可见性要跟着变：`attachVdbExchangeRibbonEntry(workflow)` 接收工作流，连接 `settingsChanged()` 后重设 `action->setVisible(loadVdbConnectionSettings().entryEnabled)`。声明 `void attachVdbExchangeRibbonEntry(class paleo::vdb::VdbExchangeWorkflow *workflow);` 加到 `paleomainwindow.h`（紧挨着 `attachVdbExchange`，那个文件没有冻结条目）。

两个新文件要登记进构建（先例：`cmake/extra-k2-agent-well-display-atoms.cmake` 里 `target_sources(paleo_ui PRIVATE src/ui/paleomainwindow_agent_welldisplay.cpp)` 和 `target_sources(paleo_app PRIVATE src/app/agentwelldisplaywiring.cpp)`）。`cmake/extra-vdb.cmake` 末尾加：

```cmake
# paleo_ui_vdb 的源另加 src/ui/vdb/vdbresulttext.h、src/ui/vdb/vdbresulttext.cpp
# PR-C Task 6：组装根与主窗接线。引擎、传输记录存储、编排的装配进 paleo_app（AppContext 所在的组装根库）。
target_sources(paleo_app PRIVATE src/app/vdbwiring.cpp)
# 主窗成员函数只能定义在主窗所在的 paleo_ui：挂子库会成环（主库 PUBLIC 链 paleo_ui_vdb）。
target_sources(paleo_ui PRIVATE src/ui/paleomainwindow_vdb.cpp) # paleo_ui_source_reason: 主窗成员函数，主窗在主库
# 真实壳上的装配回归：AppContext + PaleoMainWindow + 产品的装配函数，不替换任何落点。
add_paleo_test(tst_vdbshellwiring LIBS paleo_app paleo_workflow_vdb paleo_services_vdb)
```

`src/ui/paleomainwindow_vdb.cpp` 挂在主库 `paleo_ui` 而不是 `paleo_ui_vdb`：它改的是 `PaleoMainWindow` 的成员函数，主窗在主库，挂子库会成环。`check_ui_target_sources.py`（G1）对新增的 `src/ui/**` 源默认要求进 `paleo_ui_<domain>` 子库，挂在 `paleo_ui` 的要么在 PR 描述「target 归属」里写明理由，要么在 cmake 那一行上方写注释 `# paleo_ui_source_reason: 主窗成员函数，主窗在主库`。两个清单照旧重新生成：`python tools/check_module_sources.py`。

`src/app/main.cpp`：`main()` 的行数已冻结，而且现在正好卡在冻结值上（`tools/file-budget-baseline.txt` 的 `src/app/main.cpp:fn:main:466`，余量 0，多一行就红）。做法是净零行（基线头注里 #973 的先例）：

- 加一行，放在 `installAgentMapObservation(...)` 之后、`StartupTrace::mark(QStringLiteral("main_window_ready"))` 之前（这时 `attachWorkflows` 已经把 `folderImportWorkflow()` 挂好，`window.show()` 还没到）：

  ```cpp
  paleo::app::installVdbExchange(&ctx, &window);
  ```

  `#include "vdbwiring.h"` 加在文件头的 include 区（函数体之外的行不计入 `fn:main`）。
- 腾一行：把 `window.attachMapping(ctx.mappingWf(), ctx.versionCtl(), ctx.versionStore(),` 和它下面的续行 `ctx.projectData(),` 并成一行（并后 95 列，不超过 100）。

改完 `python tools/check_file_budget.py --strict` 必须是绿的；基线文件不动。

- [x] **Step 3: 命令登记、路由表、文档**

`src/services/commandspec.cpp`，`view.open.data` 那一行之后加。描述串照邻行的写法折行——`commandspec.cpp` 的超长行冻结条数是 0，一行超过 180 字符就红（`python tools/check_file_budget.py --strict`）：

```cpp
    {"view.open.vdbExchange", CommandKind::View, "data", QT_TRANSLATE_NOOP("PaleoCommands", "打开 VDB 数据交换"),
     QT_TRANSLATE_NOOP("PaleoCommands", "从 VDB 下载井筒数据到当前工程，或把工程数据上传到 VDB。"), kUi,
     "ui", "", "数据管理/VDB 数据交换"},
```

`docs/progress/ui-ia-u3-cmd-routing-20261208.md`，先在 `u3-vocab-targets` 词表加 `` `文档:VDB 数据交换` ``（含义：停靠文档 `vdbPanelDock`，经 `WorkspaceDockDocuments::open` 提升为中央文档标签），再在 `view.open.data` 行之后加一行（七列）：

词表行（`u3-vocab-targets`）：

```
| `文档:VDB 数据交换` | 停靠文档 `vdbPanelDock`（默认右区），经 `WorkspaceDockDocuments::open` 打开；功能区入口默认隐藏，经命令（Ctrl+K / 命令壳）打开 |
```

登记表行（`view.open.data` 之后）：

```
| `view.open.vdbExchange` | 打开任务视图 | 数据管理 › 数据导入「VDB 数据交换」（入口开关默认关着，按钮不露；Ctrl+K / 命令壳可达） | `文档:VDB 数据交换` | `openDock` | 首次显示才连平台；入口开关 `vdb/entryEnabled` 随连接设置保存后才露出功能区按钮；没有工程时资源表可看、下载按钮禁用 | `src/ui/paleomainwindow_vdb.cpp::WorkspaceDockDocuments::open(this, dock);` |
```

同一张表后面若有按面计数的汇总行（`view.open.*` 若干条），一并加一，以闸门为准。

`docs/UI_LAYER_PLAN.md` 家族文件数那一行：41 → 42，按闸门的格式新增一行带日期的实测记录（照上一行的写法）。命令面名称、落点词汇必须在 `u3-vocab-targets` 里；`python tools/check_command_view_routing.py` 会指出不在表里的词。

2026-12-12：词表行、汇总行（`view.open.*` 6 → 7）、标题计数（125 → 126）、`UI_LAYER_PLAN.md` 的实测行与家族表行一并改了，以 `check_command_view_routing.py`、`check_docs_drift.py` 为准。

- [x] **Step 4: 翻译**

`.ts` 在 `translations/`（没有 `i18n` 目录）。CI 的命令是 `bash tools/update_translations.sh` → `python tools/sync_en_ts_skeleton.py` → `python tools/check_ts_stale.py`。

2026-12-12 本机实际做法（`update_translations.sh` 在这台机器上跑不起来：没有 `python3`、源文件清单超过命令行长度上限；而整文件 `lupdate` 会把已提交的目录重排成约 10 万行 diff）：

1. 在驱动环境里只跑 `lupdate -no-obsolete src -ts …`，结果另存到仓库外，随后 `git checkout -- translations`；
2. 只把本 PR 的消息（VDB 各 context，或源文带 “VDB” 的）并回已提交的 `paleo_zh_CN.ts`（插入点取解析器报的 `</context>` 位置，译文 = 源文）；
3. `python tools/sync_en_ts_skeleton.py` 生成英文骨架，这 109 条的英译逐条填上（没有用 `tools/batch_translate.py` 的词典，它面向 zh_CN）；
4. `vdberrortext.cpp`、`vdbresulttext.cpp` 里经变量进 `translate()` 的字面量补 `QT_TRANSLATE_NOOP`（context 分别是 `VdbErrorText`、`VdbResultText`），否则 lupdate 看不见这些串。

预期与实测：`check_ts_stale` 退出码 0（zh_CN 0 条未翻译），`sync_en_ts_skeleton.py --check` 通过，`tools/batch_translate.py --validate-only` 的条目检查 0 条未完成，`lrelease -fail-on-unfinished` 对 zh_CN 通过。新 context：`paleo::vdb::VdbExchangePanel`、`paleo::vdb::VdbDownloadPage`、`VdbConnectionDialog`、`VdbErrorText`、`VdbResultText`，以及 `PaleoCommands`、`PaleoMainWindow` 的新条目。

- [x] **Step 5: 无头运行检查入口默认隐藏

Task 5 里没测的那条在这里补：应用以 `QT_QPA_PLATFORM=offscreen` 起得来，默认设置下 `ribbonOpenTask.data.vdbExchange` 这个动作不可见；把 `vdb/entryEnabled` 置真再起一次则可见。做不了无头启动就在 PR 描述的「没覆盖到的」里如实写明，留给 Task 7 的手工验证。

2026-12-12 实际：产品二进制 `paleo.exe` 无头起得来（`PALEO_STARTUP_EXIT_AFTER_FRAME=1`，首帧 11.8 s，退出码 0，stderr 为空；这条退出路径不经过 `closeEvent`，开发机的应用设置前后一致）。二进制外面看不到动作的可见性，所以「默认不可见 → 打开开关可见」由真实壳测试 `tst_vdbshellwiring::entryStaysHiddenUntilEnabled` 断言（同一个产品装配函数、真实主窗和功能区，另查按钮挂在 `ribbonPanel.data.import` 上）；没有为了「开关置真再起一次」去改开发机的真实设置。

- [x] **Step 6: 提交

```bash
# 两个提交：装配与入口（连同审查修复）；编排层文案进翻译（审查 F5，单独一个提交）
git add src/app/vdbwiring.h src/app/vdbwiring.cpp src/app/main.cpp src/ui/paleomainwindow_vdb.cpp \
        src/ui/paleomainwindow.h src/services/commandspec.cpp src/ui/vdb/vdbresulttext.h \
        src/ui/vdb/vdbresulttext.cpp src/ui/vdb/vdbdownloadpage.h src/ui/vdb/vdbdownloadpage.cpp \
        src/ui/vdb/vdberrortext.cpp src/ui/vdb/vdbpanelwiring.cpp cmake/extra-vdb.cmake \
        cmake/module-sources.json tests/test-modules.json tests/tst_vdbpanel.cpp \
        tests/tst_vdbpanelwiring.cpp tests/tst_vdbshellwiring.cpp \
        docs/progress/ui-ia-u3-cmd-routing-20261208.md docs/UI_LAYER_PLAN.md \
        translations/paleo_zh_CN.ts translations/paleo_en.ts   # 此时的两份目录是 109 条的版本
git commit -m "feat(app): VDB 数据交换装配与入口，命令 view.open.vdbExchange（入口默认隐藏）"   # d5689603
git add src/workflow/vdbexchangeworkflow.cpp src/workflow/vdbexchangeworkflow_catalog.cpp \
        src/workflow/vdbexchangeworkflow_download.cpp src/workflow/vdbexchangeworkflow_import.cpp \
        translations/paleo_zh_CN.ts translations/paleo_en.ts   # 再加 18 条
git commit -m "i18n(workflow): VDB 编排的失败原因和进度文案进翻译目录"   # 308f3bbd
```

真实壳上的装配回归（执行时补，2026-12-12）：产品装配函数 `installVdbExchange` 和主窗的 `attachVdbExchange` 之前只有接口级检查，没有一条用例在真的 `AppContext` + `PaleoMainWindow` 上跑过它们。搭法照 `tst_shell_projectlifecycle`，不替换任何落点；6 个用例：

| 用例 | 断言 |
|---|---|
| `installsOnceUnderTheContext` | 引擎、存储、编排各一个、都是 `AppContext` 的子对象；面板、dock、功能区动作各一个；dock 默认隐藏 |
| `entryStaysHiddenUntilEnabled` | 入口开关默认关着按钮不可见；按钮挂在 `ribbonPanel.data.import` 上；开关打开后可见，关上又不可见 |
| `commandOpensThePanelAndExplainsWhyItIsNotConnected` | 命令已绑定；触发后面板显示一次，连接条以“未连接”开头并带平台给的原因，没有弹窗 |
| `openingAProjectBindsTheWorkflowAndItsStore` | 开工程后编排拿到工程、坐标系、大地参考，存储打开；关工程都收回 |
| `reopenedProjectShowsEarlierTransfersAndLocatesThem` | 重开工程后状态列是上次会话的记录、定位请求带着资产号落到数据页（`DataPage::selectAsset` 对不存在的资产号不报错，所以这里钉的是转发，不是真定位）；`projectChanged` 那一刻存储已打开 |
| `aProjectWhoseTransferStoreCannotBeOpenedIsNotHandedToTheWorkflow`（审查补） | 上一个工程的记录写不进盘时，新工程不交给编排、改大地参考也绑不上、下载入口关着；记录文件写得动之后那份记录落盘、下一个工程照常 |

<!-- file: tests/tst_vdbshellwiring.cpp -->

```cpp
// 层：测试壳
// tst_vdbshellwiring — VDB 数据交换的组装根与主窗接线（PR-C Task 6）。
// 在真实的 AppContext + PaleoMainWindow 壳上跑产品的装配函数 installVdbExchange
// （app/vdbwiring.cpp）和 attachVdbExchange（ui/paleomainwindow_vdb.cpp），不替换任何落点：
// 装一遍就够、入口默认不露、命令打得开面板、开工程时传输记录存储先于编排打开（存储开不出来的工程
// 不交给编排）、定位落到数据页。最后两个用例对着仓库钉住的本机模拟器下载（Task 7 行为验收第 4、5、7 行
// 的无头版）。
// 壳的搭法照 tst_shell_projectlifecycle；「产品装配与测试同源」的口径照 tst_aiwiring。
#include <QAction>
#include <QApplication>
#include <QComboBox>
#include <QDateTime>
#include <QDir>
#include <QDockWidget>
#include <QFile>
#include <QFileInfo>
#include <QLabel>
#include <QMap>
#include <QMessageBox>
#include <QPushButton>
#include <QScopeGuard>
#include <QSettings>
#include <QSignalSpy>
#include <QTableWidget>
#include <QTemporaryDir>
#include <QtTest>

#include <functional>
#include <memory>

#include "../src/app/appcontext.h"
#include "../src/app/vdbwiring.h"
#include "../src/io/dataimportservice.h"
#include "../src/qgis/qgisprojectservice.h"
#include "../src/qgis/qgisruntime.h"
#include "../src/services/jsonsidecar.h"
#include "../src/services/paleotaskservice.h"
#include "../src/services/vdbengine.h"
#include "../src/services/vdbsettings.h"
#include "../src/services/vdbtransferstore.h"
#include "../src/ui/paleomainwindow.h"
#include "../src/ui/pages/datapage.h"
#include "../src/ui/workspacedockdocuments.h"
#include "../src/ui/vdb/vdbdownloadpage.h"
#include "../src/ui/vdb/vdbexchangepanel.h"
#include "../src/workflow/commanddispatcher.h"
#include "../src/workflow/vdbexchangeworkflow.h"
#include "support/vdbsimulatorfixture.h"

using namespace paleo::vdb;

namespace {

VdbResource resource(const QString &id, const QString &name) {
  VdbResource row;
  row.resourceId = id;
  row.resourceName = name;
  row.typeCode = "VDB_1";
  row.typeId = "T1";
  row.bot = "well";
  return row;
}

// 资源表某一行的资源：第 0 列的勾选框带着整行。
VdbResource rowResource(QTableWidget *table, int row) {
  return table->item(row, 0)->data(Qt::UserRole).value<VdbResource>();
}

// 任务服务里的 VDB 下载任务（每一轮下载登记一个，标题相同；做完的也留在服务里）。
QVector<PaleoTask *> vdbDownloadTasks(PaleoTaskService *tasks) {
  QVector<PaleoTask *> out;
  for (PaleoTask *task : tasks->tasks())
    if (task->title() == QStringLiteral("VDB 下载并导入")) out.append(task);
  return out;
}

QString outcomeText(const QVector<VdbDownloadResult> &results) {
  QStringList out;
  for (const auto &row : results)
    out << QStringLiteral("%1 %2 %3").arg(row.resourceId, row.errorType, row.message);
  return out.join(QLatin1Char('\n'));
}

// 此刻活着的消息框数量：连不上平台只许把原因写在连接条上（设计 §8）。
int messageBoxes() {
  int count = 0;
  for (QWidget *widget : QApplication::topLevelWidgets())
    if (qobject_cast<QMessageBox *>(widget)) ++count;
  return count;
}

// 这一趟会写到的应用设置组：VDB 自己的 vdb/，外壳写的最近工程和文档会话。
const QStringList kTouchedGroups{"vdb", "recentProjects", "viewDocuments"};

} // namespace

class TestVdbShellWiring : public QObject {
  Q_OBJECT
public:
  explicit TestVdbShellWiring(AppContext *ctx) : m_ctx(ctx) {}

private:
  AppContext *m_ctx = nullptr;
  PaleoMainWindow *m_win = nullptr;
  QTemporaryDir m_dir;
  QString m_project;

  // 产品读写的是应用设置 QSettings("paleo","paleo")。Windows 上它是注册表：测试可执行文件一启动就把
  // 本进程的 HKCU 重映射到私有 hive（tests/support/paleo_test_registry_sandbox.cpp，每次运行从空白开始），
  // 所以平时这里读写的是沙箱，留底和还原是空转。只有 PALEO_TEST_REGISTRY_HIVE=native|off 时才是开发机的
  // 真实设置——那种模式下，这一趟会写到的几组键（VDB 自己的 vdb/、外壳写的最近工程和文档会话）进来时
  // 留一份副本，出去时原样写回；副本同时落一个临时文件，测试半路崩了也还有地方可查。
  QSettings m_appSettings{QStringLiteral("paleo"), QStringLiteral("paleo")};
  QMap<QString, QVariant> m_savedSettings;
  QString m_backupPath;

  VdbExchangeWorkflow *workflow() const { return m_ctx->findChild<VdbExchangeWorkflow *>(); }
  VdbExchangePanel *panel() const { return m_win ? m_win->findChild<VdbExchangePanel *>() : nullptr; }
  QDockWidget *dock() const { return m_win ? m_win->findChild<QDockWidget *>("vdbPanelDock") : nullptr; }
  QAction *entry() const {
    return m_win ? m_win->findChild<QAction *>("ribbonOpenTask.data.vdbExchange") : nullptr;
  }
  QTableWidget *resourceTable() const {
    auto *page = panel() ? panel()->downloadPage() : nullptr;
    return page ? page->findChild<QTableWidget *>("vdbResourceTable") : nullptr;
  }
  QLabel *connectionStatus() const {
    return panel() ? panel()->findChild<QLabel *>("vdbConnectionStatus") : nullptr;
  }

  void setEntryEnabled(bool enabled) {
    auto settings = workflow()->settings();
    settings.entryEnabled = enabled;
    saveVdbConnectionSettings(settings);
    emit workflow()->settingsChanged(); // 编排 applySettings 保存成功之后做的最后一件事
  }

  void clearVdbSettings() {
    m_appSettings.beginGroup("vdb");
    m_appSettings.remove(QString());
    m_appSettings.endGroup();
    m_appSettings.sync();
  }

  // 应用设置里属于 kTouchedGroups 那几组的键。
  QMap<QString, QVariant> touchedSettings() const {
    QMap<QString, QVariant> out;
    const QStringList keys = m_appSettings.allKeys();
    for (const QString &key : keys)
      if (kTouchedGroups.contains(key.section(QLatin1Char('/'), 0, 0))) out.insert(key, m_appSettings.value(key));
    return out;
  }

  // 新建一个工程并落盘；createProject 同步发 projectOpened。
  bool createProjectAt(const QString &path) {
    auto *service = m_ctx->projectSvc();
    return service->createProject(path) && service->writeProject();
  }

  // 在临时目录里新建一个工程并落盘。工程路径留给后面的用例重开。
  bool createProject() {
    m_project = m_dir.filePath(QStringLiteral("vdb-shell.qgz"));
    return createProjectAt(m_project);
  }

  // —— 对着本机模拟器的端到端（最后两个用例）——
  // 连接：与连接对话框的「保存」同一条编排入口（验证、读目录、存进应用设置、通知面板重连）。
  void connectToSimulator(const paleo::vdb::test::Simulator &simulator) {
    auto *wf = workflow();
    QVERIFY(wf);
    auto answered = std::make_shared<int>(0); // 0 = 还没应答，1 = 连上，2 = 失败
    auto failure = std::make_shared<VdbError>();
    wf->applySettings(simulator.settings(), true,
                      [answered, failure](const VdbError &error, const VdbCatalogSnapshot &) {
                        *failure = error;
                        *answered = error.has() ? 2 : 1;
                      });
    QTRY_VERIFY_WITH_TIMEOUT(*answered != 0, 60000);
    QVERIFY2(*answered == 1, qPrintable(failure->message));
  }

  // 用命令打开面板，等这次连接的目录到了、没锁定对象的第一页资源到了（这一页默认不勾）。连接
  // （applySettings）应答的那一刻目录读取才发出去：连接条和资源表那时还是早先的样子，不能当“到了”。
  void openPanelWithResources() {
    auto *dispatcher = m_win->commandDispatcher();
    QVERIFY(dispatcher && panel());
    QString reason;
    QVERIFY2(dispatcher->trigger(QStringLiteral("view.open.vdbExchange"), dispatcher->currentContext(), {},
                                 &reason),
             qPrintable(reason));
    // 开着工程时面板是中央工作区的一个标签页（dock 的内容被提进文档区，dock 自己藏着），没开工程时
    // 是普通 dock；两种都是面板自己可见。
    QTRY_VERIFY(panel()->isVisible());
    QTRY_VERIFY_WITH_TIMEOUT(unpinnedPageArrived(), 60000);
    QVERIFY2(!QTest::currentTestFailed(), qPrintable(panelState()));
    QVERIFY2(!connectionStatus()->text().startsWith(QStringLiteral("未连接")),
             qPrintable(connectionStatus()->text()));
  }

  // 资源表里第一行井头（VDB_1）所在的井；选不到返回空。面板的页面状态跨工程、跨用例保留，表里可能还摆着
  // 早先用例放进去的别处的行：对不上此刻目录的行不算——井名要能在对象筛选里选得到。
  QString firstWellHeadWell() const {
    auto *table = resourceTable();
    auto *objects = panel()->findChild<QComboBox *>("vdbObjectFilter");
    if (!table || !objects) return {};
    for (int row = 0; row < table->rowCount(); ++row) {
      if (table->item(row, 3)->text() != QStringLiteral("VDB_1")) continue;
      const QString well = table->item(row, 2)->text();
      if (objects->findData(well) > 0) return well; // 0 是「全部对象」
    }
    return {};
  }

  // 没锁定对象的那一页到了没有（这一页默认不勾）。早先的用例可能把对象筛选留在锁定状态——目录一到又按
  // 记住的筛选把它拨回去——所以每看一次都先把它拨回「全部对象」：拨动了就有一轮新查询，新页到了才没有
  // 默认勾选。
  bool unpinnedPageArrived() {
    auto *objects = panel()->findChild<QComboBox *>("vdbObjectFilter");
    if (objects && objects->currentIndex() > 0) objects->setCurrentIndex(0);
    return !firstWellHeadWell().isEmpty() && panel()->downloadPage()->selectedResources().isEmpty();
  }

  // 对象筛选锁定资源表里第一行井头所在的井。锁定了单口井，页面给每类数据默认勾第一个井筒的行：
  // 勾选数到 5 = 这一口井五类数据齐了、这一轮查询的新页也到了。
  void pinFirstWell() {
    const QString well = firstWellHeadWell();
    QVERIFY2(!well.isEmpty(), "资源表里应有井头（VDB_1）的行，井名在对象筛选里选得到");
    auto *objects = panel()->findChild<QComboBox *>("vdbObjectFilter");
    objects->setCurrentIndex(objects->findData(well));
    QTRY_COMPARE_WITH_TIMEOUT(panel()->downloadPage()->selectedResources().size(), 5, 60000);
    QVERIFY2(!QTest::currentTestFailed(), qPrintable(panelState()));
  }

  // 面板此刻的样子：断言失败时带在消息里。
  QString panelState() const {
    auto *page = panel() ? panel()->downloadPage() : nullptr;
    auto *objects = panel() ? panel()->findChild<QComboBox *>("vdbObjectFilter") : nullptr;
    auto *empty = page ? page->findChild<QLabel *>("vdbEmptyState") : nullptr;
    auto *status = connectionStatus();
    return QStringLiteral("panel visible=%1 dock visible=%2 rows=%3 empty='%4' status='%5' object='%6' "
                          "connected=%7 busy=%8")
        .arg(panel() && panel()->isVisible())
        .arg(dock() && dock()->isVisible())
        .arg(resourceTable()->rowCount())
        .arg(empty ? empty->text() : QString(), status ? status->text() : QString(),
             objects ? objects->currentText() : QString())
        .arg(page ? page->property("vdbConnected").toBool() : false)
        .arg(page ? page->property("vdbBusy").toBool() : false);
  }

  // 收起面板。开着工程时它是中央工作区的一个标签页，交给文档区关；否则就是普通 dock。
  void closePanel() {
    if (auto *documents = m_win->findChild<WorkspaceDockDocuments *>())
      documents->closeDocument(QStringLiteral("vdbPanelDock"), false);
    if (dock()) dock()->close();
  }

  QStringList selectedTypeCodes() {
    QStringList codes;
    for (const auto &resource : panel()->downloadPage()->selectedResources()) codes << resource.typeCode;
    codes.sort();
    return codes;
  }

  // 一轮下载的观察点。连接在用例返回后还在，所以结果和「到了几轮」放在共享的堆对象上。
  struct DownloadRound {
    QVector<VdbDownloadResult> results;
    int count = 0;
  };

  // 点「下载」。点完先做 afterClick（要赶在传输里头的观察放这里），再等这一轮的逐行结果。
  void downloadSelected(const std::shared_ptr<DownloadRound> &round,
                        const std::function<void()> &afterClick = {}) {
    connect(workflow(), &VdbExchangeWorkflow::downloadFinished, this,
            [round](qint64, const QVector<VdbDownloadResult> &rows) {
              round->results = rows;
              ++round->count;
            });
    auto *button = panel()->findChild<QPushButton *>("vdbDownloadButton");
    QVERIFY(button && button->isEnabled());
    button->click();
    if (afterClick) afterClick();
    QTRY_COMPARE_WITH_TIMEOUT(round->count, 1, 300000);
  }

  // 这两个用例排在最后：出去时把模拟器的连接和上次的筛选从应用设置里清掉，面板收起。
  void forgetSimulator() {
    clearVdbSettings();
    closePanel();
  }

private slots:
  void initTestCase() {
    QVERIFY2(m_ctx->ready(), "AppContext failed to bring up the QGIS runtime");
    m_appSettings.sync();
    m_backupPath = QDir::temp().filePath(
        QStringLiteral("paleo-vdb-settings-%1.ini")
            .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMddHHmmsszzz"))));
    m_savedSettings = touchedSettings();
    if (!m_savedSettings.isEmpty()) {
      QSettings backup(m_backupPath, QSettings::IniFormat);
      for (auto it = m_savedSettings.cbegin(); it != m_savedSettings.cend(); ++it)
        backup.setValue(it.key(), it.value());
      qWarning("tst_vdbshellwiring: the application's vdb/, recentProjects and viewDocuments settings were "
               "set aside; copy at %s",
               qPrintable(m_backupPath));
    }
    clearVdbSettings(); // 默认设置：没有平台、入口开关关着

    m_win = new PaleoMainWindow(m_ctx->canvasCtl(), m_ctx->projectSvc(),
                                m_ctx->layerSvc(), m_ctx->toolSvc(), m_ctx->selection());
    m_win->setSharedServices(m_ctx->previewDoc(), m_ctx->seismicTaskSvc(),
                             m_ctx->petroPhysSvc(), m_ctx->wellSectionStore(),
                             m_ctx->wellSectionFaultStore());
    m_win->attachWorkflows(m_ctx->predictionWf(), m_ctx->constraintWf(),
                           m_ctx->compositionWf(), m_ctx->validationWf(),
                           m_ctx->importSvc(), m_ctx->seismicLink(),
                           m_ctx->processingSvc(), m_ctx->store(),
                           m_ctx->editingSvc(), m_ctx->layoutSvc(), m_ctx->taskSvc());
    m_win->show();
    QApplication::processEvents();
  }

  void cleanupTestCase() {
    if (m_win) {
      m_win->setProjectSaveAskForTesting(nullptr);
      delete m_win;
      m_win = nullptr;
    }
    // 那几组先清空再按副本写回：这一趟新增的键（最近工程里的临时工程、文档会话）一并去掉。
    m_appSettings.sync();
    const QStringList keys = m_appSettings.allKeys();
    for (const QString &key : keys)
      if (kTouchedGroups.contains(key.section(QLatin1Char('/'), 0, 0))) m_appSettings.remove(key);
    for (auto it = m_savedSettings.cbegin(); it != m_savedSettings.cend(); ++it)
      m_appSettings.setValue(it.key(), it.value());
    m_appSettings.sync();
    if (!m_savedSettings.isEmpty()) QFile::remove(m_backupPath);
  }

  // 与 main.cpp 同一句：每个用例开头都装一遍，顺带钉住「重复安装不新增对象」。
  void init() { paleo::app::installVdbExchange(m_ctx, m_win); }
  void cleanup() { m_ctx->closeProject(); }

  // 引擎、传输记录存储、编排都是 AppContext 的子对象（与它同寿命）；面板、dock、功能区动作各一个。
  void installsOnceUnderTheContext() {
    paleo::app::installVdbExchange(m_ctx, m_win);
    auto *engine = m_ctx->findChild<VdbEngine *>("vdbExchangeEngine");
    auto *store = m_ctx->findChild<VdbTransferStore *>("vdbTransferStore");
    auto *wf = workflow();
    QVERIFY(engine && store && wf);
    QCOMPARE(wf->objectName(), QStringLiteral("vdbExchangeWorkflow"));
    QCOMPARE(wf->parent(), static_cast<QObject *>(m_ctx));
    QCOMPARE(wf->store(), store);
    QCOMPARE(m_ctx->findChildren<VdbEngine *>().size(), 1);
    QCOMPARE(m_ctx->findChildren<VdbTransferStore *>().size(), 1);
    QCOMPARE(m_ctx->findChildren<VdbExchangeWorkflow *>().size(), 1);
    QCOMPARE(m_win->findChildren<VdbExchangePanel *>().size(), 1);
    QCOMPARE(m_win->findChildren<QDockWidget *>("vdbPanelDock").size(), 1);
    QCOMPARE(m_win->findChildren<QAction *>("ribbonOpenTask.data.vdbExchange").size(), 1);
    QVERIFY(m_win->isVisible());
    QVERIFY2(dock() && !dock()->isVisible(), "面板默认不显示：从命令或功能区入口唤出");
    QVERIFY(!wf->hasProject());
    QVERIFY(!wf->store()->isOpen());
  }

  // 入口开关默认关着；打开后功能区按钮才露出来（设计 §14：入口默认隐藏）。
  void entryStaysHiddenUntilEnabled() {
    auto *action = entry();
    QVERIFY(action);
    QVERIFY2(!action->isVisible(), "入口开关默认关着：功能区上不露按钮");
    // 按钮要真的挂在「数据管理 › 数据导入」面板上，否则开关打开了也点不到。
    auto *importPanel = m_win->findChild<QWidget *>("ribbonPanel.data.import");
    QVERIFY2(importPanel, "功能区上应有「数据导入」面板");
    bool inPanel = false;
    for (QObject *object : action->associatedObjects())
      if (auto *widget = qobject_cast<QWidget *>(object))
        for (QWidget *parent = widget; parent; parent = parent->parentWidget())
          if (parent == importPanel) inPanel = true;
    QVERIFY2(inPanel, "入口动作要挂在 ribbonPanel.data.import 上");
    setEntryEnabled(true);
    QVERIFY(action->isVisible());
    setEntryEnabled(false);
    QVERIFY(!action->isVisible());
    // 拨开关会让接线层重新连一次平台。没配平台，连不上的原因最后写在连接条上（不再是面板自带的
    // 提示语）。等它落定：别把在途的作业留给后面的用例。
    auto *status = connectionStatus();
    QVERIFY(status);
    QTRY_VERIFY_WITH_TIMEOUT(!status->text().contains(QStringLiteral("请启动数智 CEC")), 30000);
  }

  // 命令 view.open.vdbExchange 打开面板。没配平台：第一次显示才去连，连不上把原因写在连接条上，
  // 不弹窗。读目录是引擎里的一件作业，数引擎的 finished 就知道是哪一次显示引起的。
  void commandOpensThePanelAndExplainsWhyItIsNotConnected() {
    QVERIFY(m_win->isVisible());
    QVERIFY(panel());
    QVERIFY(dock() && !dock()->isVisible());
    auto *status = connectionStatus();
    QVERIFY(status);
    auto *engine = m_ctx->findChild<VdbEngine *>("vdbExchangeEngine");
    QVERIFY(engine);
    QSignalSpy engineFinished(engine, &VdbEngine::finished);
    QTest::qWait(300);
    QCOMPARE(engineFinished.count(), 0); // 面板没显示：不去连平台
    auto *dispatcher = m_win->commandDispatcher();
    QVERIFY(dispatcher);
    QVERIFY2(dispatcher->isBound(QStringLiteral("view.open.vdbExchange")), "主窗给这条命令绑了处理器");
    QSignalSpy shown(panel(), &VdbExchangePanel::shown);
    QString reason;
    QVERIFY2(dispatcher->trigger(QStringLiteral("view.open.vdbExchange"), dispatcher->currentContext(), {},
                                 &reason),
             qPrintable(reason));
    QTRY_VERIFY(dock()->isVisible());
    QCOMPARE(shown.count(), 1);
    QTRY_VERIFY_WITH_TIMEOUT(engineFinished.count() > 0, 30000); // 显示之后才去读目录
    QTRY_VERIFY_WITH_TIMEOUT(!status->text().contains(QStringLiteral("请启动数智 CEC")), 30000);
    QVERIFY2(status->text().startsWith(QStringLiteral("未连接")), qPrintable(status->text()));
    QCOMPARE(messageBoxes(), 0);
  }

  // 没有工程时面板是右侧的普通停靠栏，停靠管理器只给它三百多像素宽；配连接正是没有工程时打开面板
  // 要做的事，所以这个宽度下页面要放得下：不出横向滚动条，「连接设置」在可视区里，三栏上下排。
  void withoutAProjectThePanelFitsTheNarrowDock() {
    m_win->resize(1600, 900);
    QApplication::processEvents();
    if (dock()->isVisible()) closePanel();
    auto *dispatcher = m_win->commandDispatcher();
    QVERIFY(dispatcher);
    QString reason;
    QVERIFY2(dispatcher->trigger(QStringLiteral("view.open.vdbExchange"), dispatcher->currentContext(), {},
                                 &reason),
             qPrintable(reason));
    QVERIFY(dock()->isVisible());
    auto *page = panel()->downloadPage();
    auto *settings = panel()->findChild<QPushButton *>("vdbConnectionSettings");
    auto *filters = page->findChild<QWidget *>("vdbFilters");
    auto *datasets = page->findChild<QWidget *>("vdbDatasetColumn");
    QVERIFY(settings && filters && datasets);
    const QString state = QStringLiteral("dock %1 px, page %2 px, needs %3 px")
                               .arg(dock()->width())
                               .arg(page->width())
                               .arg(page->minimumSizeHint().width());
    // 重排在面板显示之后的事件循环里落定。
    QTRY_VERIFY2(page->width() <= dock()->width(), qPrintable(state));
    QVERIFY2(settings->mapTo(dock(), QPoint()).x() + settings->width() <= dock()->width(),
             "连接设置在可视区里");
    QVERIFY2(datasets->mapTo(page, QPoint()).y() >=
                 filters->mapTo(page, QPoint()).y() + filters->height(),
             "窄停靠栏里三栏上下排");
    closePanel();
  }

  // 开工程：编排拿到工程门面、目录、大地参考和工程坐标系，传输记录存储跟着打开；关工程都收回去。
  void openingAProjectBindsTheWorkflowAndItsStore() {
    auto *wf = workflow();
    QVERIFY(wf);
    QVERIFY(!wf->hasProject());
    QVERIFY(!wf->store()->isOpen());
    QVERIFY2(createProject(), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    QVERIFY2(wf->hasProject(), "工程打开后编排拿到工程门面和目录");
    QVERIFY(wf->store()->isOpen());
    const auto &georeference = m_ctx->projectSvc()->georeference();
    QCOMPARE(wf->projectHasGeoreference(), bool(georeference && georeference->isComplete()));
    // 工程坐标系是导入数据存放的坐标系（大地参考是 crs 时的 sourceCrs），不是画布的 mapCrs。
    QCOMPARE(wf->projectCrs(),
             georeference && georeference->kind == QLatin1String("crs") ? georeference->sourceCrs : QString());
    QVERIFY2(!georeference, "刚新建的工程还没有大地参考");
    QVERIFY(wf->projectCrs().isEmpty()); // 没有工程坐标系可用：目标坐标系只能沿用来源
    QVERIFY(!m_ctx->projectSvc()->mapConfiguration().mapCrs.isEmpty());
    m_ctx->closeProject();
    QVERIFY(!wf->hasProject());
    QVERIFY(!wf->store()->isOpen());
  }

  // 上次会话的下载记录在重开工程后仍然显示在状态列、仍然能定位。这一条同时钉住开工程的次序：
  // projectOpened 时先开存储、再把工程交给编排——编排的 projectChanged 一发，接线层就去读存储，
  // 那一刻存储要是开着的。
  void reopenedProjectShowsEarlierTransfersAndLocatesThem() {
    QVERIFY2(createProject(), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    auto *wf = workflow();
    QVERIFY(wf && wf->store()->isOpen());
    VdbTransferRecord imported;
    imported.direction = VdbDirection::Download;
    imported.resourceId = "r1";
    imported.assetId = "asset-1";
    imported.stage = VdbTransferStage::Imported;
    wf->store()->add(imported);
    QVERIFY(wf->store()->flush());

    // 资源表里摆一行（平台连着时的样子）：状态列此刻取的是这条记录。
    auto *page = panel()->downloadPage();
    page->setConnected(true);
    page->setResources({resource("r1", QStringLiteral("井头一"))}, 1);
    auto *table = resourceTable();
    QCOMPARE(table->rowCount(), 1);
    QCOMPARE(table->item(0, 5)->text(), QStringLiteral("已导入"));

    m_ctx->closeProject();
    QVERIFY(!wf->store()->isOpen());
    QCOMPARE(table->item(0, 5)->text(), QStringLiteral("—")); // 没有工程 = 没有传输记录

    // 观察者接在接线层之后（init() 已装好）：它看到的是接线层刚用过的存储状态。这条连接在用例返回后
    // 还在（cleanup 关工程时会再发一次 projectChanged），所以状态放在共享的堆对象里，不引用栈上的变量。
    auto storeWasOpen = std::make_shared<bool>(false);
    connect(wf, &VdbExchangeWorkflow::projectChanged, this, [wf, storeWasOpen] {
      *storeWasOpen = wf->store()->isOpen();
    });
    QSignalSpy finished(m_ctx->projectSvc(), &QgisProjectService::openFinished);
    QVERIFY(m_win->openPath(m_project));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000);
    QVERIFY(finished.first().first().toBool());
    QVERIFY(wf->hasProject());
    QVERIFY(wf->store()->isOpen());
    QVERIFY2(*storeWasOpen, "projectOpened 时存储要先于编排打开，否则工程一打开状态列是空的");
    QCOMPARE(table->rowCount(), 1);
    QCOMPARE(table->item(0, 5)->text(), QStringLiteral("已导入"));

    // 定位：切到数据页并选中这条记录导入出来的资产。
    auto *locate = qobject_cast<QPushButton *>(table->cellWidget(0, 6));
    QVERIFY(locate && locate->isEnabled());
    auto *dataPage = m_win->findChild<DataPage *>();
    QVERIFY(dataPage);
    QVERIFY(dataPage->property("paleo.page.assetId").toString() != QStringLiteral("asset-1"));
    locate->click();
    QCOMPARE(dataPage->property("paleo.page.assetId").toString(), QStringLiteral("asset-1"));
  }

  // 上一个工程的传输记录写不进盘时，存储为了不丢唯一副本仍开在旧工程上，换工程时拒绝切换。这时新工程
  // 不能交给编排：否则新工程的下载会记进旧工程的记录文件，旧工程的状态也会显示在新工程下。改大地参考
  // 也绑不上；等那份记录写得动了，下一个工程照常。两个工程各用自己的新目录，记录数按相对值断言。
  void aProjectWhoseTransferStoreCannotBeOpenedIsNotHandedToTheWorkflow() {
    auto *wf = workflow();
    QDir firstDir(m_dir.filePath(QStringLiteral("unwritable")));
    QVERIFY(firstDir.mkpath("."));
    const QString first = firstDir.filePath(QStringLiteral("vdb-shell.qgz"));
    QVERIFY2(createProjectAt(first), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    QVERIFY(wf->hasProject() && wf->store()->isOpen());
    const int before = wf->store()->records().size();
    // 让记录文件写不了：在它的位置上放一个目录。
    const QString sidecar = paleo::dataopsSidecarPath(m_ctx->importSvc()->catalog(),
                                                      QStringLiteral("vdb_transfers.json"));
    QVERIFY2(!sidecar.isEmpty(), "工程的 .paleo/ 下应有 vdb_transfers.json 的位置");
    QVERIFY(!QFileInfo::exists(sidecar));
    QVERIFY(QDir().mkpath(sidecar));
    VdbTransferRecord imported;
    imported.direction = VdbDirection::Download;
    imported.resourceId = "r1";
    imported.assetId = "asset-1";
    imported.stage = VdbTransferStage::Imported;
    const QString recordId = wf->store()->add(imported);
    QVERIFY(!recordId.isEmpty());
    QVERIFY(!wf->store()->flush()); // 写不进去：这份记录只在内存里
    QCOMPARE(wf->store()->records().size(), before + 1);

    m_ctx->closeProject();
    QVERIFY(!wf->hasProject());
    QVERIFY2(wf->store()->isOpen(), "写不进盘时存储不关：这是这份记录唯一的一份");

    QDir otherDir(m_dir.filePath(QStringLiteral("other")));
    QVERIFY(otherDir.mkpath("."));
    const QString other = otherDir.filePath(QStringLiteral("vdb-shell.qgz"));
    QVERIFY2(createProjectAt(other), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    QVERIFY2(!wf->hasProject(), "存储没能为这个工程打开：不把它交给编排");
    QVERIFY(wf->store()->isOpen());
    QCOMPARE(wf->store()->records().size(), before + 1); // 还是上一个工程的那一份
    QVERIFY(wf->store()->find(recordId));
    // 改大地参考只是给“已经交给编排的工程”更新元数据，不能从这里把工程绑上。
    m_ctx->projectSvc()->clearGeoreference();
    QVERIFY(!wf->hasProject());
    QCOMPARE(wf->downloadAndImport(VdbDownloadRequest()), 0); // 下载入口关着：没有工程
    QCOMPARE(wf->store()->records().size(), before + 1);

    // 记录文件写得动了：关掉这个工程时那份记录落进它自己工程的文件、存储关上；再开工程照常。
    QVERIFY(QDir().rmdir(sidecar));
    m_ctx->closeProject();
    QVERIFY(!wf->store()->isOpen());
    QVERIFY(QFile::exists(sidecar));
    QSignalSpy finished(m_ctx->projectSvc(), &QgisProjectService::openFinished);
    QVERIFY(m_win->openPath(first));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 30000);
    QVERIFY(finished.first().first().toBool());
    QVERIFY(wf->hasProject() && wf->store()->isOpen());
    QCOMPARE(wf->store()->records().size(), before + 1);
    QVERIFY(wf->store()->find(recordId));
  }

  // 行为验收第 4、5 行（Task 7）的无头版：真实壳、产品的装配与接线、仓库钉住的本机模拟器，不替换任何
  // 落点。对着一口井下载五类数据 → 全部已导入、数据页能定位；重开工程后传输记录还在；同一口井再下
  // 一次 → 全部「工程中已存在」，工程里没有新版本。重开后工程有了坐标系，目标坐标系默认落到
  // 「工程坐标系」——它得是导入数据存放的那一个，不然同一份数据会被换算成另一套字节。
  void downloadsAllFiveDatasetsOfOneWellFromTheSimulator() {
    paleo::vdb::test::Simulator::requireAvailable();
    if (QTest::currentTestFailed()) return; // 模拟器缺失：QFAIL 只从那个静态函数返回
    paleo::vdb::test::Simulator simulator;
    QVERIFY2(simulator.start(), qPrintable(simulator.failure()));
    // 自己的工程目录：传输记录存在工程里，而前面的用例已经往它们的工程里写过记录。
    QDir dir(m_dir.filePath(QStringLiteral("simulator")));
    QVERIFY(dir.mkpath("."));
    m_project = dir.filePath(QStringLiteral("vdb-simulator.qgz"));
    QVERIFY2(createProjectAt(m_project), qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    auto *wf = workflow();
    QVERIFY(wf && wf->hasProject() && wf->store()->isOpen());
    const int assetsBefore = int(m_ctx->importSvc()->catalog()->assets().size());
    connectToSimulator(simulator);
    openPanelWithResources();
    pinFirstWell();
    // 辅助函数里的断言失败了只是从辅助函数返回：用例到这里就停，别拿着还没到位的资源表继续。
    if (QTest::currentTestFailed()) return;
    const QStringList five{"VDB_1", "VDB_16", "VDB_3", "VDB_4", "VDB_5"};
    QCOMPARE(selectedTypeCodes(), five);
    // 工程还没有大地参考：没有「工程坐标系」可选，目标坐标系只能是沿用来源。
    QVERIFY(wf->projectCrs().isEmpty());
    QVERIFY(panel()->downloadPage()->targetCrs().isEmpty());

    auto first = std::make_shared<DownloadRound>();
    downloadSelected(first);
    if (QTest::currentTestFailed()) return;
    QCOMPARE(first->results.size(), 5);
    for (const auto &row : first->results)
      QVERIFY2(row.outcome == VdbDownloadOutcome::Imported, qPrintable(outcomeText(first->results)));
    QCOMPARE(int(m_ctx->importSvc()->catalog()->assets().size()), assetsBefore + 5);

    // 状态列是「已导入」，每一行都能定位；定位把数据页切到这条记录导入出来的资产。
    auto *table = resourceTable();
    QCOMPARE(table->rowCount(), 5);
    for (int row = 0; row < table->rowCount(); ++row) {
      QCOMPARE(table->item(row, 5)->text(), QStringLiteral("已导入"));
      auto *locate = qobject_cast<QPushButton *>(table->cellWidget(row, 6));
      QVERIFY(locate && locate->isEnabled());
    }
    QString expectedAsset;
    for (const auto &row : first->results)
      if (row.resourceId == rowResource(table, 0).resourceId) expectedAsset = row.assetId;
    QVERIFY(!expectedAsset.isEmpty());
    auto *dataPage = m_win->findChild<DataPage *>();
    QVERIFY(dataPage);
    QVERIFY(dataPage->property("paleo.page.assetId").toString() != expectedAsset);
    auto *locate = qobject_cast<QPushButton *>(table->cellWidget(0, 6));
    QVERIFY(locate && locate->isEnabled());
    locate->click();
    QCOMPARE(dataPage->property("paleo.page.assetId").toString(), expectedAsset);

    QStringList versions; // 工程里此刻的全部版本
    for (const auto &asset : m_ctx->importSvc()->catalog()->assets())
      for (const auto &version : m_ctx->importSvc()->catalog()->versionsForAsset(asset.id))
        versions << version.id;
    versions.sort();

    // 重开工程：五条记录还在，状态列照旧。
    m_ctx->closeProject();
    QVERIFY(!wf->store()->isOpen());
    QSignalSpy finished(m_ctx->projectSvc(), &QgisProjectService::openFinished);
    QVERIFY(m_win->openPath(m_project));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 60000);
    QVERIFY(finished.first().first().toBool());
    QVERIFY(wf->hasProject() && wf->store()->isOpen());
    // 重开后工程从数据服务确认的坐标系收养了大地参考（crs）：工程坐标系就是它，页面默认落在「工程
    // 坐标系」。它和来源是同一个坐标系，换算是空操作，所以下面再下一次仍是「工程中已存在」。
    const auto &georeference = m_ctx->projectSvc()->georeference();
    QVERIFY2(georeference && georeference->kind == QLatin1String("crs"),
             qPrintable(georeference ? georeference->kind : QStringLiteral("(无大地参考)")));
    QCOMPARE(wf->projectCrs(), georeference->sourceCrs);
    QCOMPARE(panel()->downloadPage()->targetCrs(), wf->projectCrs());
    int imported = 0;
    for (const auto &record : wf->store()->records())
      if (record.direction == VdbDirection::Download && record.stage == VdbTransferStage::Imported) ++imported;
    QCOMPARE(imported, 5);
    for (int row = 0; row < table->rowCount(); ++row)
      QCOMPARE(table->item(row, 5)->text(), QStringLiteral("已导入"));

    // 同一口井再下一次：字节已在库，工程里没有新版本。
    auto again = std::make_shared<DownloadRound>();
    downloadSelected(again);
    QCOMPARE(again->results.size(), 5);
    for (const auto &row : again->results)
      QVERIFY2(row.outcome == VdbDownloadOutcome::AlreadyInProject, qPrintable(outcomeText(again->results)));
    QStringList after;
    for (const auto &asset : m_ctx->importSvc()->catalog()->assets())
      for (const auto &version : m_ctx->importSvc()->catalog()->versionsForAsset(asset.id))
        after << version.id;
    after.sort();
    QCOMPARE(after, versions);
    for (int row = 0; row < table->rowCount(); ++row)
      QCOMPARE(table->item(row, 5)->text(), QStringLiteral("工程中已存在"));
    forgetSimulator();
  }

  // 行为验收第 7 行（Task 7）的无头版：传输中关闭面板。面板只是视图，作业在编排里——关掉它传输照跑，
  // 任务走到成功。任务面板这个控件是这个壳没建的那部分（它在需要工程仓库的装配步骤里），这里看任务服务。
  void closingThePanelDuringATransferDoesNotStopIt() {
    paleo::vdb::test::Simulator::requireAvailable();
    if (QTest::currentTestFailed()) return;
    paleo::vdb::test::Simulator simulator;
    QVERIFY2(simulator.start(), qPrintable(simulator.failure()));
    forgetSimulator(); // 上一个用例记下的筛选不带到这一个来
    QDir dir(m_dir.filePath(QStringLiteral("inflight")));
    QVERIFY(dir.mkpath("."));
    QVERIFY2(createProjectAt(dir.filePath(QStringLiteral("vdb-inflight.qgz"))),
             qPrintable(m_ctx->projectSvc()->lastErrors().join('\n')));
    connectToSimulator(simulator);
    openPanelWithResources();
    pinFirstWell();
    if (QTest::currentTestFailed()) return;
    auto *tasks = m_ctx->taskSvc();
    QVERIFY(tasks);
    // 只看这一轮新登记的任务：做完的任务留在服务里，上一个用例的两条标题相同。
    const auto earlier = vdbDownloadTasks(tasks);
    QVector<PaleoTask *> added;
    auto results = std::make_shared<DownloadRound>();
    downloadSelected(results, [&] {
      QTRY_VERIFY_WITH_TIMEOUT(vdbDownloadTasks(tasks).size() > earlier.size(), 10000); // 作业登记成了任务
      for (PaleoTask *task : vdbDownloadTasks(tasks))
        if (!earlier.contains(task)) added.append(task);
      closePanel();
      QTRY_VERIFY(!panel()->isVisible());
    });
    if (QTest::currentTestFailed()) return;
    QVERIFY2(!panel()->isVisible(), "面板关着，传输不该把它重新打开");
    QCOMPARE(results->results.size(), 5);
    for (const auto &row : results->results)
      QVERIFY2(row.outcome == VdbDownloadOutcome::Imported, qPrintable(outcomeText(results->results)));
    QCOMPARE(added.size(), 1);
    QVERIFY(added.first());
    QCOMPARE(added.first()->state(), PaleoTask::State::Succeeded);
    forgetSimulator();
  }
};

int main(int argc, char *argv[]) {
  if (qgetenv("QT_QPA_PLATFORM").isEmpty()) qputenv("QT_QPA_PLATFORM", "offscreen");
  // 与 main.cpp 同一取法：环境给了就用环境的，否则跟构建链接面走。
  AppContext ctx(qEnvironmentVariable("QGIS_PREFIX_PATH", QgisRuntime::defaultPrefixPath()));
  if (!ctx.ready()) qFatal("AppContext failed to initialize the QGIS runtime");
  TestVdbShellWiring tc(&ctx);
  return QTest::qExec(&tc, argc, argv);
}
#include "tst_vdbshellwiring.moc"
```

执行记录（2026-12-12，提交 `d5689603` 装配与入口、`308f3bbd` 编排文案进翻译）。与计划原样的出入：

1. 计划代码四处笔误（见 Step 1 的订正）；另加了三样计划里没有的：`vdbresulttext.{h,cpp}`（通知文案，纯函数）、`VdbDownloadPage::resourceName()`、真实壳回归 `tst_vdbshellwiring.cpp`（6 个用例，见上表）。
2. **红测试证据**：先按计划代码搭空壳（声明都在、函数体不做事），`tst_vdbshellwiring` 5 条行为用例全红，各自倒在第一条依赖行为的断言上；`tst_vdbpanel` 新增 4 条里 3 条红（「全部已取消不弹通知」对空壳平凡成立）。日志 `Data_service-tools/logs/prc-t6-red-shell.txt`、`prc-t6-red-panel.txt`。
3. **变异验证**：把 `projectOpened` 槽里「先开存储、再交给编排」故意反过来，`reopenedProjectShowsEarlierTransfersAndLocatesThem` 倒在 `storeWasOpen` 上（`prc-t6-mutant-shell.txt`）。
4. **独立审查**（只读，0 阻断 / 1 主要 / 5 次要 / 2 小），逐条处置：
   - F1（主要，测试自身）：观察者 lambda 按引用捕获取栈上变量，用例返回后 `cleanup` 关工程还会触发它 → 状态放进 `std::shared_ptr<bool>`。测试内部的悬空引用没法用红测试演示，按审查读出的调用链改。
   - F2（次要，数据完整性）：`store()->open()` 失败时原来只记日志、照样绑定。上一个工程的记录写不进盘时存储换不过去，新工程的下载会记进旧工程的记录文件。改为：开不了就不交给编排（`projectAboutToClose()`），`mapConfigurationChanged` 只对已经交给编排的工程做元数据更新（否则这里是后门），接线层的 `syncTransfers` 同时要求 `hasProject()`。两条新用例先见红：面板 `anOpenStoreWithoutAProjectShowsNoStatus`（实际「已导入」，期望「—」），壳 `aProjectWhoseTransferStoreCannotBeOpenedIsNotHandedToTheWorkflow`（在修复前的二进制上跑，倒在 `!wf->hasProject()`；`prc-t6-red3-shell-oldbinary.txt`）。
   - F3（次要，测试）：注释里「Windows 上注册表不受测试沙箱管」是错的——测试可执行文件启动时就把 HKCU 重映射到私有 hive（`tests/support/paleo_test_registry_sandbox.cpp`）。改正注释；留底/还原从只管 `vdb/` 扩到外壳会写的 `recentProjects`、`viewDocuments`（只在 `PALEO_TEST_REGISTRY_HIVE=native|off` 时有用）。
   - F4（次要，测试）：上一条用例拨入口开关会让接线层排目录读取，下一条用例的「状态条变了」其实靠的是它们。改为上一条末尾等那串落定，下一条数 `VdbEngine::finished`：面板没显示 300 ms 内 0 件作业，显示之后才有。
   - F5（次要）：编排层给用户看的文案是写死的中文（`QStringLiteral`），英文界面下夹在已翻译的面板文案中间。26 处改走 `tr()`（与其他编排层一致），两份目录各加 18 条，单独提交 `308f3bbd`。`vdbexchangeworkflow_download.cpp` 里是匿名命名空间的自由函数，经文件内 `text()` 翻译、调用处标 `QT_TRANSLATE_NOOP`。不是文案的两处不动：`"井筒"`（平台对象类型名）、`"字节已在库"`（匹配导入器的消息，那条消息在 `src/io` 里也是写死的，语言无关）。
   - F6（次要）：功能区面板找不到时原来仍建动作（悬空，且对象名守卫挡住补挂）→ 先找面板，没有就记警告返回。
   - F8（小）：路由文档第九节初版那条加了「初版」字样；UI_LAYER_PLAN 家族表的行数是 2026-10-20 的快照（表头有 ±20% 容差说明），本体行不改。
   - F7（小，未改）：同一进程第二个主窗的情景产品里不存在（主窗与进程同寿命）。
5. **验证**（两个提交之后的最终状态）：7 个测试 102 项全过（编排 21、目录 11、生命周期 8、面板 20、下载页 14、面板接线 20、壳接线 8；`tst_vdbshellwiring` 与 `tst_vdbpanelwiring` 另连跑 3 轮）；ci.yml 的 50 条 Source gates 一次跑完全绿；清单之外的 8 个检查器全绿；clang-tidy 12 个编译单元干净；`paleo.exe` 无头启动退出码 0、stderr 空，开发机的应用设置前后逐字节一致。整树构建留给 Task 7。
6. **已知限制**：传输记录存储开不出来时，面板显示的是「没有打开的工程」、下载入口关着，真实原因只进日志（面板没有「记录不可用」这个带原因的只读态）。
7. 过程里的两次自误：`vdbwiring.cpp` 之外，测试也要 `#include "../io/dataimportservice.h"`（`catalog()` 要完整类型）；批量替换脚本漏了两处右括号（`failDownload(...)` 的续行），编译报 C1075 后补上。

---

## Task 7: 生命周期、全量验证、开 PR

- [x] **Step 1: 行为验收（本机，offscreen 测试 + 一次手工）**（离屏一趟与真实桌面一趟都已完成，见下面的执行记录第 1、11 条）

| 场景 | 期望 |
|---|---|
| 入口开关关闭 | 功能区没有“VDB 数据交换”；命令壳里能找到命令并打开面板 |
| 打开开关 | 按钮出现，点击后面板作为中央工作区标签页打开 |
| 未连接 | 连接条“未连接”，不弹窗；点连接条打开设置 |
| 对着模拟器下载一口井的五类数据 | 全部“已导入”；数据列表能定位；重开工程后传输记录还在 |
| 同一口井再下一次 | 全部“项目已存在”，工程里没有新版本 |
| 传输中关闭工程 | 任务面板里的任务被取消，记录归为“已取消”，应用不崩 |
| 传输中关闭面板 | 传输继续，任务面板可见 |

手工验证按 `paleo-gui-evaluation-tips` 的做法：从工作区之外的便携副本启动（工作区里的可执行文件是低完整性级别，写不了用户目录）。

- [x] **Step 2: 测试与闸门**

```bash
cd /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange
# 整树构建（Task 0 后置到这里）；用仓库外驱动，-Jobs 4
python -I C:/Users/wangj.KEVIN/projects/Data_service-tools/pjob.py start prc-buildall pwsh.exe -NoProfile -ExecutionPolicy Bypass -File C:/Users/wangj.KEVIN/projects/Data_service-tools/pv.ps1 -Worktree C:/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange -Step buildall -Jobs 4
python -I C:/Users/wangj.KEVIN/projects/Data_service-tools/pjob.py wait prc-buildall 1800
ctest --test-dir build -R "^tst_vdb" --output-on-failure
python tools/check_layering.py --strict
python tools/check_module_sources.py --check
python tools/check_test_modules.py --check
python tools/check_file_budget.py --strict
python tools/check_ui_size.py
python tools/check_ui_tokens.py
python tools/check_ui_invariants.py
python tools/check_i18n.py
python tools/check_composition_root.py
python tools/check_command_view_routing.py
python tools/check_docs_drift.py
python tools/check_ui_target_sources.py
python tools/check_test_link_policy.py
python tools/check_ts_stale.py
python tools/check_test_manifest.py --build build --require-ort
```

本机一趟跑完 ci.yml「Source gates」步全部命令的脚本在仓库外：`bash C:/Users/wangj.KEVIN/projects/Data_service-tools/gates.sh <工作树> <日志目录> check_test_manifest`（`check_test_manifest` 那两条要在没有 ninja 占用构建目录时单独补跑；`--transitive` 一项脚本已经带了 `--qgis-include vendor/osgeo4w/apps/qgis/include`）。另有 clang-tidy 门禁：`python tools/check_tidy.py --base <基线提交> --clang-tidy C:/Qt/Tools/QtCreator/bin/clang/bin/clang-tidy.exe`，要在驱动的环境里跑。

预期：全部退出码 0。本 PR 最可能红的四处：`check_composition_root`（界面里出现了 `new VdbExchangeWorkflow`）、`check_ui_tokens`（写了十六进制颜色或数字间距）、`check_docs_drift`（家族文件数没改）、`check_file_budget`（`main()` 多了一行，或者某个新函数超过 200 行）。

- [x] **Step 3: 跟着 PR-B 走，再推送开 PR**

PR-C 叠在 PR-B（`codex/vdb-exchange-base`）上面，PR-B 自己还卡在 Data_service #31 合入后重做子模块指针（PR-B 计划 Task 6）。所以这里的顺序是：

1. PR-B 重做过指针、rebase 到 `origin/master` 之后，本分支 `git rebase codex/vdb-exchange-base`。
2. 重跑 Step 1 的测试和 Step 2 的闸门。
3. 推送前核对子模块指针可达：`git -C vendor/Data_service branch -r --contains <指针提交>` 非空（PR-B 的本地指针提交指向一个没推过的合并，不可达就不推）。
4. `git push -u origin codex/vdb-exchange-download`，开 PR 时 base 选 `codex/vdb-exchange-base`（叠加 PR；PR-B 合入后把 base 改成 `master`）。

PR 描述按模板，Gate「构建组件归属」写明：新源进 `paleo_workflow_vdb`、`paleo_ui_vdb`、`paleo_io`（适配器）、`paleo_domain`（`vdbtypes.cpp`）；`paleomainwindow_vdb.cpp` 在 `paleo_ui`（主窗成员函数），`vdbwiring.cpp` 在 `paleo_app`；测试 `tst_vdbwellrecords` 链 `paleo_io`，`tst_vdbtransferstore` 链 `paleo_services_vdb paleo_store`，`tst_vdbexchangeworkflow` 链 `paleo_workflow_vdb paleo_workflow`，`tst_vdbpanel` 链 `paleo_ui_vdb paleo_workflow_vdb`。PR 由用户合并。

执行记录（2026-12-12，PR-C Task 7）。`308f3bbd` 之上有七个本地提交（分支 `codex/vdb-exchange-download`，HEAD `c6a1e772`，未推，见 Step 3）：`f3246bdd` LAS 绑井、`90b8e755` 井头表坐标系、`1d8e08b1` 模拟器端到端、`1473e17b` 认井规矩、`d35178d0` 审查加固、`51649d36` 布局、`c6a1e772` 目标坐标系默认值与工程坐标系的口径。与计划原样的出入：

1. **Step 1 走了两趟：先离屏，后真实桌面。** 离屏那一趟：在真实壳里（`tst_vdbshellwiring` 的临时截图槽，用完即回退、不入库）把验收表的各个状态各截一张，截图在仓库外 `Data_service-tools/shots/vdb-panel-2/`。验收表逐行（离屏与自动测试）：

   | 场景 | 结果 | 依据 |
   |---|---|---|
   | 入口开关关闭 | 过 | `entryStaysHiddenUntilEnabled`；截图里功能区没有这个按钮 |
   | 打开开关 | 过（离屏） | 按钮出现；开着工程时命令把面板开成中央工作区标签页。没开工程时面板是普通停靠栏，见第 5 条 |
   | 未连接 | 过（离屏） | 连接条写「未连接 · 原因」，不弹窗；`commandOpensThePanelAndExplainsWhyItIsNotConnected` |
   | 对着模拟器下载一口井的五类数据 | 过 | `downloadsAllFiveDatasetsOfOneWellFromTheSimulator`（五行「已导入」，任务成功）；重开工程后记录还在由 `reopenedProjectShowsEarlierTransfersAndLocatesThem` 盖住 |
   | 同一口井再下一次 | 过 | `identicalContentIsAlreadyInProject`：字节相同的导入是「工程中已存在」，工程里不加新版本 |
   | 传输中关闭工程 | 过 | `projectCloseCancelsTransfer`：任务取消，记录归为「已取消」 |
   | 传输中关闭面板 | 过 | `closingThePanelDuringATransferDoesNotStopIt` |

   真实桌面那一趟（2026-12-12；便携包按 `51649d36` 的构建打在工作区之外，窗口最大化、150% 缩放；仓库钉住的本机模拟器起在本机的 19887/19886 两个端口；用桌面工具的 Computer Use 驾驭，应用多数时候是后台窗口）。截图在仓库外 `Data_service-tools/shots/vdb-manual/`。逐行：

   | 场景 | 结果 | 依据 |
   |---|---|---|
   | 入口开关关闭 | 过 | 功能区「数据导入」里没有这个按钮（`01-no-project-full`）；命令搜索找得到「打开 VDB 数据交换」，面板开成右侧停靠栏，连接条写「未连接 · 连接配置有误…」，不弹窗（`01-no-project-dock`） |
   | 打开开关 | 过 | 连接设置里勾「在功能区显示 VDB 数据交换入口」保存后按钮出现，连接条「已连接 · 本地模拟器 · … · 已授权 22 个数据集」（`04-*`）；开着工程时点按钮，面板升为中央工作区标签页，三栏并排、七列都在可视区（`05`） |
   | 未连接 | 过 | 同上第一行。另：用「本地模拟器」预设自带的两个端口点「验证」，只提示「无法连接平台，请检查网络和本机取票代理。」，不弹窗（`02`）；那两个端口在本机被别的进程占着，改成 19887/19886 后「连接验证成功」（`03`） |
   | 对着模拟器下载 | 过 | 一页七行资源（一口井五类，加两个井筒的分层）：行状态「转换中」→「已导入」，7 个资产（井头、井分层、测井、井斜、时深），井实体带坐标（`06`）；点「定位」数据列表展开到井并选中那一版，上下文窗格显示下载来源（`08`）；关掉应用重开、从最近工程打开，记录还在（`09`） |
   | 同一口井再下一次 | 过 | 七行「工程中已存在」，工程里没有新版本（`07`）；第三次的记录文件里是 21 条 |
   | 传输中关闭工程 | 没在真机上驱动 | 真机上没有一个稳定的入口能在传输的那一两秒里关工程；由 `projectCloseCancelsTransfer` 盖住 |
   | 传输中关闭面板 | 没在真机上驱动 | 标签页的关闭钮在后台窗口里点不中；由 `closingThePanelDuringATransferDoesNotStopIt` 盖住 |

   没在真机上走的还有单行的勾选与取消（鼠标落点在后台窗口里不可靠；「全选」「反选」可用）。驾驭方式：应用在后台时，按钮、页签、复选框的辅助功能动作可用，合成的鼠标点击时灵时不灵、键盘不落；窗口在前台时命令搜索（Ctrl+K）可用。

2. **对着模拟器的端到端找出三个产品缺陷。** 单元夹具都没盖住：夹具把 LAS 资源命名成井名、用的工程没有大地参考、井名前后写法一致。
   - 测井资源按平台资源名认井。平台资源名是曲线集名（“SYN-01 standard gamma”），按它找不到井，导入器会新建一口叫这个名的井。改为按 LAS 头里的井名（`LasParser::readWellInfo`）。`f3246bdd`，红测试 `prc-t7-red-las.txt`。
   - 井头表不带坐标系交给导入器。工程有 `crs` 大地参考时导入器是硬闸（「井点坐标系未知，不能转换到工程坐标系」，#664）：新建的空工程没有大地参考，所以首轮能过，重开之后工程带上了，再下就失败。改为把来源坐标系随表交给导入器（资源行上的坐标系，没有则经纬度行按 EPSG:4326；`VdbStagedFile::crs` → 表映射 `crs`）。`90b8e755`，红测试 `prc-t7-red-head-crs.txt`。
   - 下载前的认井只按原名比。导入器对分层、井斜、时深按归一化名认井（去空格、连字符、下划线，不分大小写；`DataCatalog::normalizeWellName`），测井更严。预检改成同一条规矩，测井的严规矩留给导入器去报。`1473e17b`，红测试 `prc-t7-red-names.txt`。

   红测试日志都在仓库外 `Data_service-tools/logs/`。

3. **端到端用例自己的两次返工。**
   - 顺序依赖。整个可执行文件只有一个主窗，页面状态（资源行、连接条、对象筛选、工程路径）跨用例保留；全量跑时三条用例连环失败，单条跑都是绿的。改为：取「井名在对象筛选里选得到」的井头行、用例用自己的工程目录。
   - 等待条件的误判。Qt 6.11 的 `QTRY_*` 最多等 3×T，并且同一用例里前面有断言失败之后就不再等；连接应答那一刻目录读取才发出去，不能拿连接条当「目录到了」。

4. **独立审查**（只读，8 条发现）：F1、F3–F6、F8 已改；F2 改了断言的对象；F7 经核对维持原样。按内容：
   - 关面板那条端到端用例原来取「第一个标题相同的任务」。做完的任务会留在任务服务里，上一条用例已经登记过两条，断言落在了别人的任务上。改为只认这一轮新登记的任务。
   - 辅助函数里的断言失败了只是从辅助函数返回，用例会拿着空表继续（解引用空指针）。模拟器用例在辅助函数失败后及早返回，点「定位」前判空，模拟器起不来时不再去起它。
   - F2：坐标系用例原来钉的是导入器的版本元数据（换算后的表在有坐标系的工程里记成什么），那是导入器自己的行为，不是这次改动的契约。改为断言交给导入器的表映射，并补上没盖住的三种情形：经纬度行未声明坐标系 → EPSG:4326；各行声明的坐标系不一样 → 不给；工程没有坐标系 → 坐标原样进工程、坐标系记在版本上。
   - F8：测井认井按导入器的规矩处理。测井只在原名（不分大小写）相同时绑井，规范化之后相同而原名不同的要用户显式选井，所以「井 A-1、LAS 头写 A1」的期望是失败并带那条原因。第一版改错了方向（照着意见让它能导入），读了 `ensureWell` 之后改回，用例四种写法各一条。
   - 模拟器夹具：解释器起不来、自己退出时不再干等满 30 秒；去掉没人调用的 `output()`。

5. **离屏截图验收的四条发现。** 两条是缺陷（`51649d36`），两条是假象。
   - 资源清单在 1600 宽窗口里（中央标签页约 1370 宽）出横向滚动条：勾选列占了缺省的 100 像素，名称列被挤到最小，「状态」露一半，「定位」看不见。红测试 `resourceTableFitsItsColumnsAtTheReferenceWidth`。改为勾选列 40、名称列拿剩余宽度、其余按最长内容定宽；三栏的余量从 1:1:2 调成 1:1:3。
   - 没有工程时面板是右侧普通停靠栏，只有 320 像素宽，页面放不下，「连接设置」被挤出可视区。先试过用 `resizeDocks` 把停靠栏撑宽，不成立：停靠栏仍是 320，而且停靠管理器另有纪律（侧栏不得把中央区挤到不足窗口一半，窗口一变就把过宽的栏收回四分之一，R7 #886）。改为页面自己适应：可用宽度不到 980 时三栏上下排，操作条的三个按钮折到第二行。红测试 `narrowPagesStackTheirColumns`、`withoutAProjectThePanelFitsTheNarrowDock`（日志 `prc-t7-ui-red-*.txt`、`prc-t7-ui2-red-*.txt`）。设计文档 §5.2 的订正同步写进了 spec。
   - 深色主题下数据集树和资源表是白底、筛选栏的标签看不见：假象。截图槽直接调了 `PaleoTheme::applyTheme`，绕过了产品切主题的命令（它还会重套壳样式表）。走 `view.theme.dark` 命令重截，整块面板都是深色。
   - 「传输记录」页签看不出选中态：看图的错觉（大图被缩小后看）。逐像素核对，当前页签是页面底色、没有底边线，其余是灰底带底边线，浅色深色都对。

6. **导入器的既有问题，不在本 PR 改，待用户定。** 有 `crs` 大地参考的工程里，导入器把井口坐标换算到工程坐标系（`welltable.cpp` 的 `projectWellCoordinates`），但版本上的 `wellCoordinatesCrs` 记的仍是表原来的坐标系（`dataimport_file.cpp` 读的是调用方 `tableMapping` 里的 `projectCrs`，没有调用方给）。探针（`prc-t7-importer-probe.txt`）：大地参考 EPSG:32650、表声明 EPSG:4326 → 存进去的 x=500000、y≈4.1e6（已经是 32650 的数），标签写 EPSG:4326。信这个标签的消费方：`src/qgis/factorwellcoordinates.cpp`、`src/services/projectdata.cpp`、`nativemodel_prepare.cpp`。文件夹导入同样受影响；VDB 下载只在工程坐标系与平台坐标系不同、或者另选了目标坐标系时露出来。两条出路：导入器记换算后的坐标系，或者 VDB 编排先换算好再交表。

7. **验证**（`51649d36`，Windows，MSVC 2022，`-j4`）。整树默认构建 194 步退出码 0。十二个 VDB 测试可执行文件直接跑（仓库外的 `cmds/vdbslots.cmd`，没有走 ctest），189 项全过：settings 7、gateway_contract 18（含对本机模拟器的完整收发）、engine 21、wellrecords 17、transferstore 16、exchangeworkflow 24、catalog 11、lifecycle 8、panel 20、downloadpage 16、panelwiring 20、shellwiring 11；`tst_vdbshellwiring` 另连跑 3 遍都是 11/11。ci.yml「Source gates」步的 50 条命令一次跑完全部退出码 0（`gates.sh <工作树> <绝对路径的日志目录>`，含 `check_test_manifest --build build --require-ort`：registered=797 ≥ 下限 690、perf=35）。clang-tidy：`vdbdownloadpage.cpp` 干净，前五个提交改动的 3 个编译单元也干净。便携包 `package_portable.py --verify` 通过。

8. **构建环境。** 构建树在 D:（`D:\paleo-builds\vdb-exchange`）。默认的 `/debug /INCREMENTAL` 让每个测试可执行文件带一份 `.ilk` 和一份 `.pdb`（各 400 MB 上下），都不是 ninja 声明的产物；几乎每个测试都链 `paleo_core`，所以 `src/` 里改一个界面源就触发约 195 步的重链接，落下约 150 GB 的 `.ilk`/`.pdb`（实测 73 GiB + 79 GiB）。这一趟 D: 写满过一次（LNK1180 / LNK1201 / LNK1116），写满时留下的坏 PDB 又让接着跑的那一轮报 LNK1285 / LNK1201。每轮重链接之后删掉非 VDB 目标的 `.ilk` 和 `.pdb`（`tst_vdb*`、`paleo*` 留着），D: 才回到 200 GB 以上的余量。

9. **过程里的自误。** `gates.sh` 的日志目录给成相对路径，落进了 `<工作树>/logs`，cpp_mainline 自测因此红（`file RELATIVE_PATH must be passed a full path`）；删掉那个目录、改给绝对路径后 50/50。新增的测试没先过 `/Zs` 就去构建，漏了 `#include <QScrollBar>`，白等一轮编译。临时截图槽回退之后，构建目录里的 moc 还是旧的（`/Zs` 报「不是成员」），要重建那个目标才对。第一版的停靠栏方案走不通后推翻重来（第 5 条）。

10. **已知限制**（承 Task 6）：传输记录存储开不出来时，面板显示的是「没有打开的工程」、下载入口关着，真实原因只进日志。

11. **真实桌面那一趟找出一个缺陷，根子有两处**（`c6a1e772`）。
   - 页面：目标坐标系在真机上一直停在「沿用来源」。`setProjectOpen` 重设下拉框之后用 `findData` 找上次的选项，上次的选项是空串时正好命中「沿用来源」，§5.3-4 的默认「工程坐标系」从来没有生效过；离屏截图里下拉框显示的也是「沿用来源」，当时没当成问题。改为记住用户是不是自己在下拉框里选过：没选过落在「工程坐标系」，选过保留用户的选择，关工程之后回到默认。红测试 `tst_vdbpanel::targetCrsDefaultsToTheProjectCrsUntilTheUserChooses`（日志 `prc-t7-red-crs-default.txt`）。
   - 口径（订正本计划 Task 4 Step 3 那一句）：计划写的是「组装根从 `georeference()` 与 `mapConfiguration().mapCrs` 取」。照做之后默认值一生效，端到端用例就红了（`downloadsAllFiveDatasetsOfOneWellFromTheSimulator`：重开工程后工程有了坐标系，再下一次没有落成「工程中已存在」；那一轮的输出没有留档）。画布的 `mapCrs` 只是显示坐标系（新建工程默认 EPSG:3857），不是工程坐标系：井位先被换到画布的网格、再被导入器换回工程网格，来回一趟字节对不上，同一份数据生成新版本。工程坐标系是导入数据存放的那一个，即大地参考为 `crs` 时的 `sourceCrs`，与导入器（`dataimport_file.cpp`）、工程装配（`projectsetup.cpp`）、图件导入（`paleomapimport.cpp`）同一个口径。`bindProject` 改了；`tst_vdbshellwiring` 的开工程用例与端到端用例把这个口径和页面默认值钉在真实壳里。
   - 修复后在真实桌面上复核（便携包按 `c6a1e772` 重打）：同一个工程里下拉框落在「工程坐标系（EPSG:32650）」，旧构建在这个工程里是「沿用来源」（`10-crs-default-*`）；默认值生效后再下一次，七行「工程中已存在」，工程里仍是 7 个资产、8 个版本（`11-redownload-default-*`）。
   - 没在真机上走完的：新建一个工程、在默认值下第一次下载。第二个工程用向导建好了（`project.paleo` 里 `georeference.kind = crs`、`sourceCrs = EPSG:32650`，`12-second-project-created-full`），正要用命令搜索打开面板时，桌面工具拒绝了一次物理按键（所选界面没有操作关联，禁止物理输入；不可重试），按规则就此停驾，没有换别的自动化方式去顶。这一条由端到端用例（重开工程后默认值下再下一次）和编排层的换算用例盖住。
   - 验证（`c6a1e772`，Windows，MSVC 2022，`-j4`）：按目标构建（`paleo` 加四个 VDB 界面测试）9 步退出码 0；十二个 VDB 测试可执行文件直接跑，190 项全过（`tst_vdbpanel` 20 → 21，其余同第 7 条）；Source gates 50 条全部退出码 0；clang-tidy `vdbwiring.cpp`、`vdbdownloadpage.cpp` 干净；便携包 `package_portable.py --verify` 通过。整树构建没有在这个提交上重做：改动只在 `paleo_ui_vdb`、`paleo_app` 和两个测试里，按目标构建已把它们连同 `paleo.exe` 重编重链；Step 3 rebase 之后按 Step 2 重做。
   - 驾驭过程里的两条自误，都是把整窗截图缩小之后看图：缩小图里「已导入」看着像「失败」，「第 1/1 页」看着像「第 1/3 页」，各追了一阵代码。按原分辨率裁出那一块再看，两处都是对的。看图要按原分辨率裁小块。

12. **Step 3（2026-12-13）：跟着 PR-B 重做指针、rebase，再推送。** 本分支跟着 PR-B 两轮 rebase 到 `6d483430` 上，16 个提交原样重放，顶 `c6a1e772`；与计划原样的出入只在两个自动生成的清单和两份翻译目录上（后者是 master 的 #1241 与本栈在同一个上下文末尾追加消息，两边都留）。上面各条里的提交号是 rebase 之后的新号。推送前核对 `git -C vendor/Data_service branch -r --contains 6913167d` 非空（`origin/codex/crosswell-links-v1`）。验证：
   - 整树默认构建：第一轮在整条栈的顶 `97d14262` 上做过（2876 步，退出码 0）；第二轮 rebase 之后在整条栈的顶 `4ee05068` 上又做了一遍（1710 步，退出码 0）
   - 整条栈的顶 `4ee05068` 上：15 个 VDB 测试程序 267 项全过，无跳过。
   - 本分支自己的顶 `c6a1e772`（叠在上面的上传 PR 的文件不在）：定向构建 `paleo` 加 12 个 VDB 测试，372 步，退出码 0； 12 个测试程序 190 项全过，无跳过； Source gates 52 条命令 0 失败，清单闸门 805，clang-tidy 23 个编译单元通过； `paleo.exe` 无头启动（退出码 0，注册表零差异）。
   - 与 rebase 之前（第 11 条：190 项）相比：结果相同，逐个测试程序的通过数一样
   - 已推送 `codex/vdb-exchange-download`（`c6a1e772`），PR https://github.com/WindWang2/paleo_workstation/pull/1245（base `codex/vdb-exchange-base`）。

---

## 合并记录（2026-12-14）

- PR [#1245](https://github.com/WindWang2/paleo_workstation/pull/1245)「VDB 数据交换面板——下载闭环（面板与下载页、下载编排、传输记录、入口开关）」按 squash 合入 master：`da95fd4f`（父提交 `04bd99cd`，也就是 PR-B 合入后又前进了一个提交的 master）。合并后核对：`origin/master` 的树（`5d9aebce`）与验证过的分支顶 `c1c43665` 的树相同。
- 合入前的验证（`c1c43665`，基点 `04bd99cd`）：定向构建 `paleo`、`paleo_selfcheck` 加 12 个 VDB 测试 375 步，退出码 0；12 个 VDB 测试可执行文件 190 项全过、无跳过；Source gates 52 条全部退出码 0（清单 811）；`check_ui_target_sources.py` 报 1 条（已豁免的主窗成员函数那一处）、`check_test_link_policy.py` 0 条；`paleo.exe` 无头启动退出码 0、应用设置 0 处不同。整树默认构建、clang-tidy、相关的非 VDB 测试在整条栈的顶上跑，记在计划 D 的合并记录里。
- rebase 时跟着 master 的 #1266 补了一行，是这条栈里唯一一处为跟上 master 而改的代码：`src/io/vdbwellrecords.cpp` 加 include `welltableconvert.h`（#1266 去掉了 `welltable.h` 的兼容转发表，`writeWellLayerTable` 只在 `welltableconvert.h` 里声明；`projectWellCoordinates` 还在 `welltable.h`，两个都留着）。其余提交在每次 rebase 后都核对过「新顶减旧顶 = master 的增量」。
- 执行记录里引用的分支提交号（`93788d88`、`787337be`、`b5cd9c0c`、`bdb22c0e` 等）是 rebase 之前的提交，合入后分支已删除，它们只留在本机的 `refs/backup/vdb-stack-20261213/` 里。内容以 master 上的 `da95fd4f` 为准。
- 仍然开着、不随合并消失的：真实平台没有试过（只对着本机模拟器）；真实桌面的验收是在 rebase 之前的构建上做的；导入器的 `wellCoordinatesCrs` 记的是表原来的坐标系（`src/io/dataimport_file.cpp`）；模拟器预设的 19876、19877 两个端口在本机被别的常驻组件占用。

## 交付核对

- [x] 验收标准第 1、3 条的下载部分成立（对着本机模拟器）。
- [x] `tst_vdb*` 七个测试全过（PR-B 的 `tst_vdbsettings`、`tst_vdbgateway_contract`、`tst_vdbengine` 加本 PR 的 `tst_vdbwellrecords`、`tst_vdbtransferstore`、`tst_vdbexchangeworkflow`、`tst_vdbpanel`）；上列闸门全绿；翻译无未完成项。
- [x] 向用户报告：手工验收的七行结果、没覆盖的项、以及下面“需用户知悉”的三条（其中第 3 条是下载页必须实现的提醒，不是待确认项）。

## 需用户知悉

1. **实现体不在计划里。** 见文首“代码完备度”。接口和跨层契约是完整代码；适配器、存储、编排、界面的实现体在执行时按测试逐个补。
2. **平台侧坐标转换怎么指定目标，没有核实。** 设计 §6.4 说“下载时优先用 `crs` 参数请求平台转换到工程坐标系”，但引擎的 `requestDownload(bot, typeId, ids)` 没有坐标系参数。一期先做能确定的部分：沿用来源坐标，需要时用本地 `projectWellCoordinates` 换算到工程网格；平台侧转换留到现场联调（TODOS.md 已有该项）。连接对话框里的“目标坐标系”下拉因此一期只有“沿用来源”和“换算到工程坐标系”两个语义。
3. **分层、井斜、时深、测井只能进已有的井。** 导入链给这四类绑定井名时，没有匹配的井不会新建（`src/io/dataimport_wells.cpp:392` 的 `resolveWell`）。下载页因此要在勾选时提醒：选了某口井的这四类数据而工程里没有这口井，就提示先下载它的井头信息。结果行的“定位”用 `DataListPanel::selectAssetInViews`（`src/ui/pages/datalist.h:169`），与设计一致。
