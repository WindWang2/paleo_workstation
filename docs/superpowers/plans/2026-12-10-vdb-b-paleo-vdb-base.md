# VDB 接入底座（Paleo，PR-B）实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Paleo 侧拿到一个可用的 VDB 引擎底座：连接设置的读写与校验、唯一一处引擎网关、两条通道的后台引擎。本 PR 不含任何界面和业务编排，面板在 PR-C/D 里做。

**Architecture:** `vendor/Data_service` 打开 `PDS_BUILD_VDB` 后提供 `Paleo::vdb_exchange`。Paleo 新增子库 `paleo_services_vdb`（数据层），只有 `src/services/vdbgateway.cpp` 直接 include `paleo_data/*`，其余代码只看 `src/domain/vdbtypes.h` 里的纯数据。`VdbEngine` 开交互、传输两条通道，各是一条线程加一个网关（设计 §14 U2）；作业在通道线程上按先后执行，进度和结果经排队调用回到引擎所属线程。

**Tech Stack:** C++20 / Qt6（Core、Test）/ CMake + Ninja + MSVC 2022 / QTest。

设计依据：`docs/superpowers/specs/2026-12-10-vdb-exchange-panel-design.md` §4.1、§4.2、§14 U1、U2。前置：PR-A（`2026-12-10-vdb-a-data-service-engine.md`）已合入 Data_service `main`。

**代码完备度：** 带 `<!-- file: 路径 -->` 标记的代码块是完整文件，按 TDD 顺序写入即可；没有标记的是替换或追加片段。这些代码按 2026-12-10 核实过的接口写成，尚未编译（本 PR 的构建依赖 PR-A 合入后的子模块），第一个任务起就按“先测试、再实现、再跑通”推进，编译期偏差当场修并回填本文件。

---

## 预备知识（执行者必读）

**引擎接口**（`vendor/Data_service/include/paleo_data/vdb_transport.h`，PR-A 之后）

- `Transport` 每个实例属于一个线程、一个环境；构造函数要求 `QCoreApplication` 已存在。
- `authenticate()` 先向本机代理取票，再向平台换会话。平台回 401 时引擎清掉会话并抛 `TransportFailure::Authentication`。
- `setCancelCheck(std::function<bool()>)`：数据块之间和等待应答期间轮询，取消抛 `TransportFailure::Cancelled`，不发布半成品文件。
- `submit()` 在 POST 发出之后被取消，抛的是 `SubmissionUnknown` 而不是 `Cancelled`（PR-A Task 2b）：平台可能已经受理，调用方必须按“结果待核对”处理，不能当作取消重发。
- `download(fileId, newPath)`：目标文件不得已存在；返回 `{bytes, sha256, contentDisposition}`。
- `TransportError` 有 `kind()` 和 `httpStatus()`；`what()` 是英文固定文案，不含票据。

**层约束（AGENTS.md，会被闸门检查）**

| 文件 | 层 | 标记行 | 约束 |
|---|---|---|---|
| `src/domain/vdbtypes.h` | 数据 | `// 层：数据` | 不 include 任何 `paleo_data/*` |
| `src/services/vdbsettings.{h,cpp}` | 数据 | `// 层：数据` | 同上 |
| `src/services/vdbgateway.{h,cpp}` | 数据 | `// 层：数据` | 只有 `.cpp` include `paleo_data/vdb_transport.h`；`.h` 里不出现引擎类型 |
| `src/services/vdbengine.{h,cpp}` | 数据 | `// 层：数据` | 不 include `paleo_data/*`；无 QtWidgets |

`paleo_data_include_whitelist`（`tools/layering_vocab.json`）只放 `src/services/vdbgateway.cpp`。`tools/paleo-data-include-baseline.txt` 一个字都不改。

**本机环境**

- 工作树：`C:\Users\wangj.KEVIN\projects\paleo_wt_swarm\vdb-exchange`（分支从 `origin/master` 新开 `codex/vdb-exchange-base`）。
- 工作树缺 gitignored 依赖：先给 `vendor/osgeo4w`、`vendor/onnxruntime`、`vendor/ranuts-document`、`vendor/cache` 建到主 checkout 同名目录的 junction（命令见 BUILDING.md「独立 worktree 开发」），再 `git submodule update --init --recursive -- vendor/Data_service`。
- 构建驱动：`paleo-dev.ps1 build`（configure + 全量构建，产物在 `<工作树>\build`）；`paleo-dev.ps1 test`，用 `$env:PALEO_CTEST_ARGS` 传 ctest 参数。并行度不超过 `-j8`。
- 同宿主重构建锁：别的会话可能在构建。configure 和全量构建用 `C:\Users\wangj.KEVIN\projects\paleo_workstation\.git\paleo-parallel-20261128-j\heavy-build.sh vdb <日志路径> <命令…>` 包一层。
- 实际执行用的工具（2026-12-11）：Paleo 侧的 configure / 目标构建 / 全量构建走 `C:\Users\wangj.KEVIN\projects\Data_service-tools\pv.ps1`（`-Step configure|build -Targets a,b|buildall|buildonly [-Jobs N]`，等价于 `paleo-dev.ps1` 的同两步），由同目录的 `pjob.py start <job> <命令…>` 脱离会话启动，`wait` / `progress` 轮询。单条命令不得超过 10 分钟，所以一律先启动再轮询。长构建不占那把全局锁——锁是整台宿主一把，占着会堵住同一会话的 Data_service 任务——因此并行度只取 `-j2`…`-j4`。
- 契约测试用的模拟器按设计 §4.7 钉成子模块 `vendor/vdb-simulator`（提交 `607aa91`），Task 0 里加。模拟器仓库里没有 LICENSE 文件——这点要用户知情后才加指针，见文末“需用户知悉”第 1 条。`PALEO_VDB_SIMULATOR_DIR` 可以把测试指到别的 checkout。

**新文件登记**（漏一个就有闸门红）

| 清单 | 登记方式 |
|---|---|
| `CMakeLists.txt` 的 `_paleo_extra_manifest` | 末尾加一行 `"${CMAKE_SOURCE_DIR}/cmake/extra-vdb.cmake"` |
| `cmake/module-sources.json` | 在 `vdb-exchange` 工作树根运行 `python tools/check_module_sources.py`（不带 `--check` 即重写），再 `--check` 确认 |
| `tests/test-modules.json` | 同上，用 `python tools/check_test_modules.py` |
| `tools/layering_vocab.json` | `paleo_data_include_whitelist` 加一项 |

---

## 文件结构

| 文件 | 动作 | 职责 |
|---|---|---|
| `vendor/Data_service` | 子模块指针 | 升到含 `Paleo::vdb_exchange` 的提交 |
| `vendor/vdb-simulator`、`.gitmodules`、`BUILDING.md` | 新增 | 契约测试用的模拟器（钉 `607aa91`）与 worktree 清单 |
| `cmake/extra-data-service.cmake` | 修改 | `PDS_BUILD_VDB ON` |
| `cmake/extra-vdb.cmake` | 新建 | `paleo_services_vdb` 子库与三个测试 |
| `CMakeLists.txt` | 修改 | 清单登记一行 |
| `src/domain/vdbtypes.h` | 新建 | 层间纯数据 |
| `src/services/vdbsettings.{h,cpp}` | 新建 | 设置读写与校验 |
| `src/services/vdbgateway.{h,cpp}` | 新建 | 引擎网关（唯一 include 点） |
| `src/services/vdbengine.{h,cpp}` | 新建 | 双通道后台引擎 |
| `tests/tst_vdbsettings.cpp` | 新建 | 设置测试 |
| `tests/tst_vdbengine.cpp` | 新建 | 引擎测试 |
| `tests/tst_vdbgateway_contract.cpp` | 新建 | 网关契约 + 模拟器验收 |
| `tools/layering_vocab.json` | 修改 | #970 白名单一项 |
| `cmake/module-sources.json`、`tests/test-modules.json` | 重新生成 | 清单同步 |

---

## Task 0: 前置——子模块升级、分支、工作树

**Files:** `vendor/Data_service`（子模块指针）

- [x] **Step 1: 确认 PR-A 已合入**（2026-12-13 合入，见下面执行记录之后的补正）

```bash
git -C /c/Users/wangj.KEVIN/projects/vdb-work/ref/ds-remote/repo fetch origin
git -C /c/Users/wangj.KEVIN/projects/vdb-work/ref/ds-remote/repo log --oneline -3 origin/main
```

预期：能看到 PR-A 的抽取提交。看不到就停：PR-B 不能在旧子模块上开。

- [x] **Step 2: 把 Paleo 钉的分支推进到 main**（2026-12-13：合并提交 `6913167d`，已推送）

Paleo 钉的是 Data_service 的 `codex/crosswell-links-v1`（= `main` + 1 个提交，只动 4 个文件，与抽取内容不重叠）。在 `vendor/Data_service` 里：

```bash
cd /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/vendor/Data_service
git fetch origin
git switch codex/crosswell-links-v1
git merge origin/main
git log --oneline -3
```

预期：快进或无冲突合并。有冲突停下来报告，不要自行裁决。

- [x] **Step 3: 开 Paleo 分支并建工作树环境**（指针提交 2026-12-13 重做为 `22c2a071`，见补正）

```bash
cd /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange
git fetch origin
git switch -c codex/vdb-exchange-base origin/master
```

建 `vendor/{osgeo4w,onnxruntime,ranuts-document,cache}` junction（BUILDING.md「独立 worktree 开发」），然后：

```bash
git add vendor/Data_service
git commit -m "chore(deps): bump Data_service to the commit carrying Paleo::vdb_exchange"
```

- [x] **Step 4: 钉住模拟器子模块**

```bash
cd /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange
git submodule add https://github.com/changyanyanchang/VDB-simulator.git vendor/vdb-simulator
git -C vendor/vdb-simulator checkout 607aa91
git add vendor/vdb-simulator .gitmodules
git commit -m "test(deps): pin the VDB simulator used by the gateway contract test"
```

预期：`.gitmodules` 多一项，`git submodule status` 里 `vendor/vdb-simulator` 前面是 `607aa91`。独立 worktree 的依赖清单（BUILDING.md「独立 worktree 开发」）补一行：`git submodule update --init --recursive -- vendor/Data_service vendor/vdb-simulator`。

- [x] **Step 5: 基线构建**

在重构建锁内跑 `paleo-dev.ps1 build`。预期：configure 无 FATAL_ERROR，构建正常结束。失败先解决环境问题（多半是 junction 或子模块），不要带着红灯往下做。

执行记录（2026-12-11）——PR-A 的抽取 PR（changyanyanchang/Data_service#31）还没合并，Step 1 的前置条件不满足。经手人不在，按下面的办法先行开发，合并后再补正：

- Step 2 改为本地合并：在 `vendor/Data_service` 里从 `origin/codex/crosswell-links-v1` 开一个**本地**分支 `local/crosswell-links-v1-vdb`，把抽取提交 `09969e6` 合进去（无冲突，合并提交 `68eb397`；`codex/crosswell-links-v1` 本身不动，这个合并提交不上任何远程分支）。#31 合并后按原步骤做：把 `origin/main` 合进 `codex/crosswell-links-v1`、推送，再重做 Step 3 的指针提交。
- Step 3 的指针提交 `1e603a6d` 提交说明里写明是本地指针、推送前必须重做。**推送这个分支之前必须核对 `git -C vendor/Data_service branch -r --contains <指针>` 非空。**
- Step 3 的分支按计划从 `origin/master`（`50119d60`）开；设计文档与四份计划留在文档分支 `codex/vdb-exchange-panel`（另开了工作树 `paleo_wt_swarm/vdb-exchange-docs` 存放），不进本 PR。
- Step 4 已做（`2d4c9873`）：模拟器 `607aa91`，`BUILDING.md` 的 worktree 清单补了子模块检出命令。
- Step 5 的基线构建没有单独跑：configure 通过后直接进了 Task 1–3 的定向构建；整树构建留到 Task 6 之前（或中间没有人在构建目录里做定向构建的空档）跑完。

补正（2026-12-13，#31 合入之后）：

- Step 1：#31 以 squash 合入 `main`（`1d4bc23`），树与做全量验证的头提交 `09969e6` 相同。
- Step 2 按原步骤做，只多一层。Paleo 钉的 `codex/crosswell-links-v1`（`7d39f4c`）不在 `main` 上（它是 `main` 加一个提交），直接把指针改指 `main` 会丢掉跨井连接那一提交。所以在该分支上做了一个合并提交 `6913167d`（`7d39f4c` 合 `1d4bc23`）并推送：`git merge-tree` 预演无冲突，两边改的文件不重叠，没有手工解决任何文件。合并后的树（`974f4885`）与此前本地合并 `68eb397` 的树相同，所以这几天构建、测试的 Data_service 内容没有变。
- Step 3 的指针提交重做了两次。第一次（`4977a85c`，在 master `a07f45de` 上）只改了 `vendor/Data_service` 的指针，漏了 #967 的许可证据。第二次（`22c2a071`，在 master `ab04a2b0` 上）一并改了记着钉用提交号的三处：`vendor/licenses/components.json` 里 data-service 的 `version` 与备注、`NOTICE.md` 的 Data_service 行、`tools/check_release_licenses.py` 里写死的原因文字（`docs/licensing.md` §7 要求组件升级时同步）。组件状态仍是 `blocked-no-license`（上游没有 LICENSE），只是把「核对到哪个提交」换成 `6913167d`。原来的本地指针提交 `1e603a6d` 不再在分支上。推送前核对 `git -C vendor/Data_service branch -r --contains 6913167d` 非空（`origin/codex/crosswell-links-v1`）。
- Step 3 的 rebase（#863）做了两轮，master 在验证期间又前进了：
  - 第一轮：`origin/master` `a07f45de`（比原来的基点 `50119d60` 多 24 个提交）——本分支 `fba96103`、下载 `d516c65f`、上传 `97d14262`、文档 `0372fd4d`。冲突只出现在两个自动生成的清单（`cmake/module-sources.json`、`tests/test-modules.json`），在每个冲突的提交上重新生成。
  - 第二轮：`origin/master` `ab04a2b0`（再多 3 个提交：#1241、#1242、#1243）——本分支 `6d483430`、下载 `c6a1e772`、上传 `4ee05068`、文档 `a3051729`。冲突在同样两个清单上；另外 #1241 在两份翻译目录（`translations/paleo_en.ts`、`translations/paleo_zh_CN.ts`）的 `PaleoMainWindow` 上下文末尾追加了消息，与本栈的追加位置相撞：两边都留（master 的在前），解决后两份文件都能被 XML 解析器读出。
  - 核对（两轮各做一遍）：三个分支各自「新旧之差」与「master 这一轮新增提交之差」的补丁文本相同（只差 `index` 行和块内行号）；三个分支顶上两份清单都与注册一致。
- 四份计划和设计文档里引用的提交号按每轮的重放各换了一次（新旧对照由两个分支的提交清单按序配对得出，个数不等就停）。rebase 之前的旧提交只留在本机的备份引用里（`refs/backup/vdb-stack-20261213/*`，第二轮之前的头带 `r1-` 前缀），不在任何要推送的分支上；记录里写明是旧号的（`ff7616ee`、`1d142dde`、`1e603a6d`、基点 `50119d60`）保留原样。
---

## Task 1: 打开引擎开关，建子库骨架

**Files:**
- Modify: `cmake/extra-data-service.cmake`
- Create: `cmake/extra-vdb.cmake`
- Modify: `CMakeLists.txt`

- [x] **Step 1: 打开开关**

`cmake/extra-data-service.cmake` 的 `set(PDS_INSTALL OFF CACHE BOOL "" FORCE)` 之后加一行：

```cmake
set(PDS_BUILD_VDB ON CACHE BOOL "" FORCE)
```

- [x] **Step 2: 写子库骨架**

<!-- file: cmake/extra-vdb.cmake -->

```cmake
# VDB 数据交换（docs/superpowers/specs/2026-12-10-vdb-exchange-panel-design.md）。
# 引擎是 Data_service 的 Paleo::vdb_exchange；Paleo 侧只有 services/vdbgateway.cpp
# 直接 include paleo_data/*（tools/layering_vocab.json 的 paleo_data_include_whitelist）。
if(NOT TARGET Paleo::vdb_exchange)
  message(FATAL_ERROR "vendor/Data_service 不含 Paleo::vdb_exchange：先把子模块升到含 VDB 引擎的提交")
endif()

add_library(paleo_services_vdb STATIC)
target_sources(paleo_services_vdb PRIVATE
  src/services/vdbsettings.cpp)

target_include_directories(paleo_services_vdb PUBLIC ${CMAKE_SOURCE_DIR}/src)
# 子库只链下层。引擎类型不出 vdbgateway.cpp，所以 Paleo::vdb_exchange 是 PRIVATE：
# 它带进来的 vendor/Data_service/include 不会传给 Paleo 其余代码（#970 的另一半）。
target_link_libraries(paleo_services_vdb
  PUBLIC
    paleo_domain
    Qt6::Core
  PRIVATE
    Paleo::vdb_exchange)

# 生产切分：主库 PUBLIC 链子库，经 paleo_services 进入应用链接闭包。
target_link_libraries(paleo_services PUBLIC paleo_services_vdb)
```

- [x] **Step 3: 登记清单**

`CMakeLists.txt` 的 `_paleo_extra_manifest` 列表末尾（`extra-m1-agent-cluster-model-atoms.cmake` 之后）加：

```cmake
  "${CMAKE_SOURCE_DIR}/cmake/extra-vdb.cmake"
```

- [x] **Step 4: 配置通过**

重新 configure（增量）。预期：没有 FATAL_ERROR；`cmake --build build --target help | grep vdb_exchange` 能看到引擎目标。

执行记录（2026-12-11）：这一步单独过不去——`target_sources` 列了 Task 3 才写的 `vdbsettings.cpp`，文件不在时 CMake 在生成阶段就报 `Cannot find source file: src/services/vdbsettings.cpp`。做法：先建一个只含层标记行 `// 层：数据` 的占位文件（Task 3 Step 1 一并做），configure 即通过，`vdb_exchange`、`paleo_services_vdb`、`tst_vdbsettings` 三个目标都在。Task 1–3 同属一个提交，照此连着做即可。

---

## Task 2: 层间纯数据

**Files:**
- Create: `src/domain/vdbtypes.h`
- Modify: `cmake/extra-vdb.cmake`（无源文件要加，纯头文件）

本任务只加头文件，没有独立测试；它的第一个使用者是 Task 3 的测试。

- [x] **Step 1: 写类型**

<!-- file: src/domain/vdbtypes.h -->

```cpp
// 层：数据
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

// domain/vdbtypes.h — VDB 数据交换在各层之间传递的纯数据。
// 引擎自己的结构（paleo_data/*）只在 services/vdbgateway.cpp 里出现一次，出来就是这里的样子。
namespace paleo::vdb {

// 连接设置。不含任何凭据：取票由本机代理完成，证书只记路径。
struct VdbConnectionSettings {
  QString software;            // 平台登记的软件代码
  QString softwareVersion;     // 平台登记的软件版本
  QString baseUrl;             // 平台入口，例如 http://127.0.0.1:19877/vdb
  QString trustAnchorFile;     // HTTPS 根证书（自签名）PEM
  QString intermediateCaFile;  // 现场下级 CA 的 PEM；为空表示只认根证书
  int helperPort = 9876;       // 本机取票代理端口
  bool developmentHttp = false;   // 明文 HTTP，只允许本机回环地址
  int inactivityTimeoutMs = 30000;
  qint64 maxDownloadBytes = 4LL * 1024 * 1024 * 1024; // 一期单个文件上限 4 GB
  bool entryEnabled = false;      // 是否显示面板入口；默认不显示（设计 §14 U7）
};

enum class VdbErrorKind {
  None,
  InvalidInput,
  Authentication,
  Permission,
  Configuration,
  Contract,
  Network,
  RemoteFailure,
  LocalFile,
  Limit,
  SubmissionUnknown, // 平台可能已经收到提交，但应答丢了：先核对，不要直接重发
  Cancelled
};

struct VdbError {
  VdbErrorKind kind = VdbErrorKind::None;
  QString message;   // 引擎或校验给出的英文原文，给排障用；给用户看的文案由界面层按 kind 取
  int httpStatus = 0;
  bool has() const { return kind != VdbErrorKind::None; }
};

struct VdbChoice { QString id, code, name; };  // 工区、软件包等“代码 + 名称”的选择项
struct VdbProject { QString id, name, creator; };
struct VdbCrs { QString code, description, wkt; }; // 平台坐标系：编码、说明、WKT 原文
struct VdbMetadataField {
  QString code, name, type;
  QString valueJson;  // 保持平台期望的 JSON 类型；空串表示没给值
  bool required = false;
};
struct VdbDataset {
  QString typeId, typeCode, typeName;
  QString bot;
  QVector<VdbMetadataField> metadata;
};
struct VdbResourceQuery {
  QString bot, projectId, packageId, resourceName;
  QStringList typeIds;
  int current = 1, size = 100;
};
struct VdbResource {
  QString resourceId, typeId, typeCode, dataType, resourceName, bo, bot, crs;
};
struct VdbDownloadLog { QString resourceId, logId; };
enum class VdbExchangeState { Wait, Process, Success, Fail };
struct VdbExchangeStatus {
  QString logId, resourceId, typeId, fileId, errorType, errorMessage;
  VdbExchangeState state = VdbExchangeState::Wait;
};
struct VdbDownloadReceipt {
  qint64 bytes = 0;
  QString sha256, contentDisposition;
};
struct VdbUploadItem {
  QString bo, bot, resourceId, resourceName, typeId;
  QStringList fileIds;
  QString workArea, epObject, epObjectType, crs, description;
  QVector<VdbMetadataField> metadata;
};

} // namespace paleo::vdb
```

---

## Task 3: 连接设置的读写与校验

**Files:**
- Create: `tests/tst_vdbsettings.cpp`
- Create: `src/services/vdbsettings.h`、`src/services/vdbsettings.cpp`
- Modify: `cmake/extra-vdb.cmake`

- [x] **Step 1: 写失败测试**

同时建占位文件 `src/services/vdbsettings.cpp`，只含层标记行 `// 层：数据`（否则 configure 过不去，见 Task 1 Step 4 的执行记录）。

<!-- file: tests/tst_vdbsettings.cpp -->

```cpp
// tst_vdbsettings — VDB 连接设置的读写与校验（PR-B）。
#include "../src/services/vdbsettings.h"

#include <QFile>
#include <QSettings>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

using namespace paleo::vdb;

namespace {
std::unique_ptr<QSettings> store(const QTemporaryDir &dir) {
  return std::make_unique<QSettings>(dir.filePath(QStringLiteral("paleo.ini")), QSettings::IniFormat);
}

VdbConnectionSettings loopback() {
  VdbConnectionSettings settings;
  settings.software = QStringLiteral("paleo-vdb-fixture");
  settings.softwareVersion = QStringLiteral("1.0.0");
  settings.baseUrl = QStringLiteral("http://127.0.0.1:19877/vdb");
  settings.developmentHttp = true;
  return settings;
}

bool writeFile(const QString &path) {
  QFile file(path);
  if (!file.open(QIODevice::WriteOnly))
    return false;
  file.write("certificate");
  return file.error() == QFileDevice::NoError;
}
} // namespace

class TestVdbSettings : public QObject {
  Q_OBJECT
private slots:
  void defaultsKeepTheEntryHidden();
  void roundTrip();
  void validation();
  void certificatePathsAreShared();
};

void TestVdbSettings::defaultsKeepTheEntryHidden() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  const auto settings = loadVdbConnectionSettings(store(dir).get());
  QVERIFY(settings.software.isEmpty());
  QVERIFY(settings.baseUrl.isEmpty());
  QCOMPARE(settings.helperPort, 9876);
  QVERIFY(!settings.developmentHttp);
  QVERIFY(!settings.entryEnabled); // 没配置过的机器上看不到入口
}

void TestVdbSettings::roundTrip() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  auto settings = loopback();
  settings.trustAnchorFile = QStringLiteral("C:/certs/root.pem");
  settings.intermediateCaFile = QStringLiteral("C:/certs/issue.pem");
  settings.helperPort = 19876;
  settings.inactivityTimeoutMs = 45000;
  settings.maxDownloadBytes = 3LL * 1024 * 1024 * 1024; // 超过 32 位：读回来要是同一个 64 位数
  settings.entryEnabled = true;
  const auto written = store(dir);
  saveVdbConnectionSettings(settings, written.get());
  QCOMPARE(written->childKeys(), QStringList{}); // 顶层不留散键
  QCOMPARE(written->childGroups(), QStringList{QStringLiteral("vdb")});
  const auto loaded = loadVdbConnectionSettings(written.get());
  QCOMPARE(loaded.software, settings.software);
  QCOMPARE(loaded.softwareVersion, settings.softwareVersion);
  QCOMPARE(loaded.baseUrl, settings.baseUrl);
  QCOMPARE(loaded.trustAnchorFile, settings.trustAnchorFile);
  QCOMPARE(loaded.intermediateCaFile, settings.intermediateCaFile);
  QCOMPARE(loaded.helperPort, settings.helperPort);
  QCOMPARE(loaded.inactivityTimeoutMs, settings.inactivityTimeoutMs);
  QCOMPARE(loaded.maxDownloadBytes, settings.maxDownloadBytes);
  QVERIFY(loaded.developmentHttp);
  QVERIFY(loaded.entryEnabled);
}

void TestVdbSettings::validation() {
  QTemporaryDir certs;
  QVERIFY(certs.isValid());
  const QString missing = certs.filePath(QStringLiteral("missing.pem")); // 确实不存在
  QString error;
  QVERIFY(validateVdbConnectionSettings(loopback(), &error));
  QVERIFY(error.isEmpty());

  auto settings = loopback();
  settings.software.clear();
  QVERIFY(!validateVdbConnectionSettings(settings, &error));
  QVERIFY(!error.isEmpty());

  settings = loopback();
  settings.helperPort = 70000;
  QVERIFY(!validateVdbConnectionSettings(settings, &error));

  settings = loopback();
  settings.inactivityTimeoutMs = 0;
  QVERIFY(!validateVdbConnectionSettings(settings, &error));

  settings = loopback();
  settings.maxDownloadBytes = 0;
  QVERIFY(!validateVdbConnectionSettings(settings, &error));

  settings = loopback();
  settings.baseUrl = QStringLiteral("http://10.0.0.5/vdb"); // 明文 HTTP 只许回环
  QVERIFY(!validateVdbConnectionSettings(settings, &error));

  settings = loopback();
  settings.baseUrl = QStringLiteral("http://localhost:19877/vdb");
  QVERIFY(validateVdbConnectionSettings(settings, &error));
  settings.baseUrl = QStringLiteral("http://[::1]:19877/vdb");
  QVERIFY(validateVdbConnectionSettings(settings, &error));

  settings = loopback();
  settings.developmentHttp = false;
  QVERIFY(!validateVdbConnectionSettings(settings, &error)); // http 地址不能配成 https 信任

  settings = loopback();
  settings.baseUrl = QStringLiteral("paleo/vdb"); // 相对地址
  QVERIFY(!validateVdbConnectionSettings(settings, &error));

  settings = loopback();
  settings.baseUrl = QStringLiteral("ftp://127.0.0.1/vdb"); // 协议只认 http / https
  QVERIFY(!validateVdbConnectionSettings(settings, &error));

  settings = loopback(); // 连接设置不存凭据：地址里的用户名、密码当场拒掉
  settings.baseUrl = QStringLiteral("http://user:secret@127.0.0.1:19877/vdb");
  QVERIFY(!validateVdbConnectionSettings(settings, &error));

  settings = loopback();
  settings.baseUrl = QStringLiteral("https://vdb.example.org/vdb");
  QVERIFY(!validateVdbConnectionSettings(settings, &error)); // https 不能带着明文开关

  settings.developmentHttp = false;
  QVERIFY(!validateVdbConnectionSettings(settings, &error)); // https 必须给根证书
  settings.trustAnchorFile = missing;
  QVERIFY(!validateVdbConnectionSettings(settings, &error)); // 根证书文件要真的在
  settings.trustAnchorFile = certs.path();
  QVERIFY(!validateVdbConnectionSettings(settings, &error)); // 目录不算
  settings.trustAnchorFile = certs.filePath(QStringLiteral("relative.pem"));
  QVERIFY(writeFile(settings.trustAnchorFile));
  settings.trustAnchorFile = QStringLiteral("relative.pem"); // 相对路径跟着当前目录走，不算
  QVERIFY(!validateVdbConnectionSettings(settings, &error));

  settings.baseUrl = QStringLiteral("https://user:secret@vdb.example.org/vdb");
  QVERIFY(!validateVdbConnectionSettings(settings, &error));
  settings.baseUrl = QStringLiteral("https://vdb.example.org/vdb");

  settings.trustAnchorFile = certs.filePath(QStringLiteral("root.pem"));
  QVERIFY(writeFile(settings.trustAnchorFile));
  QVERIFY(validateVdbConnectionSettings(settings, &error));

  settings.intermediateCaFile = missing;
  QVERIFY(!validateVdbConnectionSettings(settings, &error)); // 给了下级 CA 路径，文件也要在
  settings.intermediateCaFile = certs.filePath(QStringLiteral("issue.pem"));
  QVERIFY(writeFile(settings.intermediateCaFile));
  QVERIFY(validateVdbConnectionSettings(settings, &error));

  settings.intermediateCaFile = QStringLiteral("   "); // 全是空白 = 没给下级 CA，照样放行
  QVERIFY(validateVdbConnectionSettings(settings, &error));
  settings.intermediateCaFile = QStringLiteral("  ") + missing + QStringLiteral("  "); // 去掉空白后读不开的仍然拒
  QVERIFY(!validateVdbConnectionSettings(settings, &error));
  settings.intermediateCaFile.clear();
  settings.trustAnchorFile = QStringLiteral(" ") + certs.filePath(QStringLiteral("root.pem")) + QStringLiteral(" ");
  QVERIFY(validateVdbConnectionSettings(settings, &error)); // 首尾空白不算路径的一部分
}

// 校验和网关用的是同一份路径：空白怎么归一只有这一处口径。
void TestVdbSettings::certificatePathsAreShared() {
  VdbConnectionSettings settings;
  settings.trustAnchorFile = QStringLiteral(" C:/certs/root.pem\n");
  settings.intermediateCaFile = QStringLiteral("\t ");
  const auto paths = vdbCertificatePaths(settings);
  QCOMPARE(paths.anchor, QStringLiteral("C:/certs/root.pem"));
  QVERIFY(paths.intermediate.isEmpty());
}

QTEST_GUILESS_MAIN(TestVdbSettings)
#include "tst_vdbsettings.moc"
```

`cmake/extra-vdb.cmake` 末尾加：

```cmake
add_paleo_test(tst_vdbsettings LIBS paleo_services_vdb)
```

`QTEST_GUILESS_MAIN` 提供 `QCoreApplication`，不依赖 QtWidgets。

- [x] **Step 2: 构建并确认失败**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbsettings
```

预期：编译错误，找不到 `../src/services/vdbsettings.h`。

执行记录（2026-12-11）：如预期，`tst_vdbsettings.cpp(2): fatal error C1083`，只此一处失败。

- [x] **Step 3: 实现**

执行记录（2026-12-11）：按原计划写入后 `vdbsettings.cpp` 报 `QtCore/qmath.h(32): fatal error C1001: 内部编译器错误`（编译器文件 `CxxFE\sl\p1\c\error.h` 第 1291 行），换任何编译选项都复现。真实原因是上面头文件代码块漏了收尾的 `} // namespace paleo::vdb`：命名空间没关，后面的 `<QSettings>`、`<QUrl>` 都被解析进 `paleo::vdb`，编译器在报告错误时自己崩了。代码块已补上。排查用的逐个头文件最小复现在 `Data_service-tools\probes\`（`probeall.py`）。

<!-- file: src/services/vdbsettings.h -->

```cpp
// 层：数据
#pragma once

#include "domain/vdbtypes.h"

class QSettings;

namespace paleo::vdb {

// 读写的键在 QSettings 的 vdb/ 组下。store 为空时才打开应用设置 QSettings("paleo","paleo")；
// 测试传一个临时 INI 文件，不碰注册表。
VdbConnectionSettings loadVdbConnectionSettings(QSettings *store = nullptr);
void saveVdbConnectionSettings(const VdbConnectionSettings &settings, QSettings *store = nullptr);

// 能否拿去建连接。失败时 error 是英文原文，界面把它作为配置错误（VdbErrorKind::Configuration）的补充信息。
bool validateVdbConnectionSettings(const VdbConnectionSettings &settings, QString *error);

// 校验和网关建连接共用同一份证书路径：去掉首尾空白，全是空白的下级 CA 当作没给（intermediate 为空）。
// 两边口径一致，“校验放行、建连接却按有下级 CA 处理”的事不会出现。
struct VdbCertificatePaths {
  QString anchor;
  QString intermediate;
};
VdbCertificatePaths vdbCertificatePaths(const VdbConnectionSettings &settings);

} // namespace paleo::vdb
```

<!-- file: src/services/vdbsettings.cpp -->

```cpp
// 层：数据
#include "vdbsettings.h"

#include <QFile>
#include <QFileInfo>
#include <QSettings>
#include <QUrl>

#include <memory>

namespace paleo::vdb {
namespace {
constexpr auto kSoftware = "software";
constexpr auto kSoftwareVersion = "softwareVersion";
constexpr auto kBaseUrl = "baseUrl";
constexpr auto kTrustAnchorFile = "trustAnchorFile";
constexpr auto kIntermediateCaFile = "intermediateCaFile";
constexpr auto kHelperPort = "helperPort";
constexpr auto kDevelopmentHttp = "developmentHttp";
constexpr auto kInactivityTimeoutMs = "inactivityTimeoutMs";
constexpr auto kMaxDownloadBytes = "maxDownloadBytes";
constexpr auto kEntryEnabled = "entryEnabled";

bool reject(QString *error, const QString &message) {
  if (error) *error = message;
  return false;
}

bool isLoopback(const QString &host) {
  return host == QStringLiteral("localhost") || host == QStringLiteral("127.0.0.1") || host == QStringLiteral("::1");
}

// 设置里只记证书的路径。能拿去建连接的是绝对路径上的普通文件，而且现在读得开。
bool readableFile(const QString &path) {
  const QFileInfo info(path);
  if (!info.isAbsolute() || !info.isFile())
    return false;
  QFile file(path);
  return file.open(QIODevice::ReadOnly);
}
} // namespace

VdbConnectionSettings loadVdbConnectionSettings(QSettings *store) {
  // 没给 store 才打开应用自己的设置；测试传一个临时文件，不碰注册表。
  const std::unique_ptr<QSettings> owned(store ? nullptr
                                                : new QSettings(QStringLiteral("paleo"), QStringLiteral("paleo")));
  QSettings &settings = store ? *store : *owned;
  VdbConnectionSettings result;
  settings.beginGroup(QStringLiteral("vdb"));
  result.software = settings.value(kSoftware).toString();
  result.softwareVersion = settings.value(kSoftwareVersion).toString();
  result.baseUrl = settings.value(kBaseUrl).toString();
  result.trustAnchorFile = settings.value(kTrustAnchorFile).toString();
  result.intermediateCaFile = settings.value(kIntermediateCaFile).toString();
  result.helperPort = settings.value(kHelperPort, result.helperPort).toInt();
  result.developmentHttp = settings.value(kDevelopmentHttp, false).toBool();
  result.inactivityTimeoutMs = settings.value(kInactivityTimeoutMs, result.inactivityTimeoutMs).toInt();
  result.maxDownloadBytes = settings.value(kMaxDownloadBytes, result.maxDownloadBytes).toLongLong();
  result.entryEnabled = settings.value(kEntryEnabled, false).toBool();
  settings.endGroup();
  return result;
}

void saveVdbConnectionSettings(const VdbConnectionSettings &settings, QSettings *store) {
  const std::unique_ptr<QSettings> owned(store ? nullptr
                                                : new QSettings(QStringLiteral("paleo"), QStringLiteral("paleo")));
  QSettings &target = store ? *store : *owned;
  target.beginGroup(QStringLiteral("vdb"));
  target.setValue(kSoftware, settings.software);
  target.setValue(kSoftwareVersion, settings.softwareVersion);
  target.setValue(kBaseUrl, settings.baseUrl);
  target.setValue(kTrustAnchorFile, settings.trustAnchorFile);
  target.setValue(kIntermediateCaFile, settings.intermediateCaFile);
  target.setValue(kHelperPort, settings.helperPort);
  target.setValue(kDevelopmentHttp, settings.developmentHttp);
  target.setValue(kInactivityTimeoutMs, settings.inactivityTimeoutMs);
  target.setValue(kMaxDownloadBytes, settings.maxDownloadBytes);
  target.setValue(kEntryEnabled, settings.entryEnabled);
  target.endGroup();
}

bool validateVdbConnectionSettings(const VdbConnectionSettings &settings, QString *error) {
  if (settings.software.trimmed().isEmpty() || settings.softwareVersion.trimmed().isEmpty())
    return reject(error, QStringLiteral("VDB software identity is not configured"));
  if (settings.helperPort <= 0 || settings.helperPort > 65535)
    return reject(error, QStringLiteral("VDB helper port is out of range"));
  if (settings.inactivityTimeoutMs <= 0 || settings.maxDownloadBytes <= 0)
    return reject(error, QStringLiteral("VDB timeouts and size limits must be positive"));
  const QUrl url(settings.baseUrl.trimmed());
  if (!url.isValid() || url.isRelative() || url.host().isEmpty())
    return reject(error, QStringLiteral("VDB base URL is missing or malformed"));
  // 连接设置不存任何凭据：地址里的用户名、密码会原样落进 QSettings，当场拒掉（引擎建连接时也拒）。
  if (url.authority().contains(QLatin1Char('@')))
    return reject(error, QStringLiteral("VDB base URL must not carry user credentials"));
  const QString scheme = url.scheme().toLower();
  if (scheme == QStringLiteral("http")) {
    if (!settings.developmentHttp)
      return reject(error, QStringLiteral("Plain HTTP needs the development switch"));
    if (!isLoopback(url.host()))
      return reject(error, QStringLiteral("Plain HTTP is only allowed for a loopback address"));
  } else if (scheme == QStringLiteral("https")) {
    if (settings.developmentHttp)
      return reject(error, QStringLiteral("An HTTPS VDB must not use the development HTTP mode"));
    const auto certificates = vdbCertificatePaths(settings);
    if (!readableFile(certificates.anchor))
      return reject(error, QStringLiteral("An HTTPS VDB needs a readable trust anchor certificate"));
    if (!certificates.intermediate.isEmpty() && !readableFile(certificates.intermediate))
      return reject(error, QStringLiteral("The intermediate CA certificate is not a readable file"));
  } else {
    return reject(error, QStringLiteral("VDB base URL must use http or https"));
  }
  return true;
}

VdbCertificatePaths vdbCertificatePaths(const VdbConnectionSettings &settings) {
  VdbCertificatePaths paths;
  paths.anchor = settings.trustAnchorFile.trimmed();
  paths.intermediate = settings.intermediateCaFile.trimmed();
  return paths;
}

} // namespace paleo::vdb
```

- [x] **Step 4: 构建并确认通过**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbsettings
ctest --test-dir /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build -R "^tst_vdbsettings$" --output-on-failure
```

预期：`PASS` 三项。

执行记录（2026-12-11）：`1/1 Test #786: tst_vdbsettings … Passed`。第一次跑是红的——测试最后一个断言期望 `https://vdb.example.org/vdb` 配上 `C:/certs/root.pem` 通过校验，但那台机器上这个文件不存在，而且 `loopback()` 留着的 `developmentHttp = true` 本身就不许用在 HTTPS 上。实现的规则没错，改的是测试（代码块已换）：HTTPS 正例先关明文开关、根证书和下级 CA 都用临时目录里真实写出的文件；顺带补了“https 带明文开关”“证书路径不存在”两个反例。另外 Windows 上 `ctest --output-on-failure` 收不到 QtTest 输出，要看失败原因得走 `paleo-dev.ps1 test`（它会把失败用例直跑一遍，输出落在 `build/Testing/qtest-first-run/`）。

- [x] **Step 5: 提交**

```bash
git add cmake/extra-vdb.cmake cmake/extra-data-service.cmake CMakeLists.txt src/domain/vdbtypes.h src/services/vdbsettings.h src/services/vdbsettings.cpp tests/tst_vdbsettings.cpp cmake/module-sources.json tests/test-modules.json
git commit -m "feat(services): VDB 连接设置的读写与校验，建 paleo_services_vdb 子库"
```

`module-sources.json`、`test-modules.json` 先按「新文件登记」里的两条命令重新生成再提交。

执行记录（2026-12-11）：提交 `1060d390`（Task 0–3 独立审查后由 `ff7616ee` amend 而来）。提交前闸门：`check_layering.py --strict`、`check_module_sources.py --check`、`check_test_modules.py --check`、`check_file_budget.py --strict`、`check_ui_size.py`、`check_docs_drift.py` 全部退出码 0。

独立审查（Task 0–3，规格与质量合并审，只读子代理）：规格通过；质量 4 条 Important，都已修，上面的代码块是修后的版本：

- 地址里带用户名口令（`url.authority()` 含 `@`）没有拦，http 和 https 都补上拒绝。
- 证书路径只查“存在”：目录和相对路径都能过。改成要绝对路径、普通文件、能以只读打开。
- 传入了 `store` 时仍然构造注册表版 `QSettings`（Windows 上会碰注册表）。改成只有没传 `store` 时才自己建。
- 缺反例：补了地址带口令（http、https）、https 带明文开关、根证书路径不存在/是目录/是相对路径、下级 CA 不存在。

另有 6 条 Minor：4 条采纳（临时目录路径、超过 32 位的大小、拆分明文 HTTP 的两条消息、头文件注释措辞与 include 写法），2 条不采纳——校验不返回规范化后的值（网关建连接时已经 trim，不在两处重复）；模拟器子模块留在 Task 0（计划如此）。其中“校验不返回规范化后的值”这一条后来被 Task 4 的审查推翻了一半：证书路径的空白归一改成了校验和网关共用一个函数 `vdbCertificatePaths`（见 Task 4 的审查修改记录）。

---

## Task 4: 引擎网关

**Files:**
- Create: `tests/tst_vdbgateway_contract.cpp`
- Create: `src/services/vdbgateway.h`、`src/services/vdbgateway.cpp`
- Modify: `cmake/extra-vdb.cmake`、`tools/layering_vocab.json`

- [x] **Step 1: 写失败测试**

测试文件一次写全，含模拟器用例；没设环境变量时模拟器用例自动跳过，所以本任务就能跑通。

<!-- file: tests/tst_vdbgateway_contract.cpp -->

```cpp
// tst_vdbgateway_contract — VdbGateway：设置校验的落点，以及对本机模拟器的真实收发（PR-B）。
// 模拟器是仓库钉住的子模块 vendor/vdb-simulator；没检出时收发用例明确失败（设计 §9）。
#include "../src/services/vdbgateway.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMap>
#include <QPointer>
#include <QProcess>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QTest>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

#include <functional>
#include <limits>
#include <utility>
#include <vector>

using namespace paleo::vdb;

namespace {
QString errorText(const VdbError &error) {
  return QStringLiteral("kind=%1 %2").arg(int(error.kind)).arg(error.message);
}

// 回环桩（引擎自带夹具的精简版，不引引擎的测试头）：一台 QTcpServer 既当本机取票代理，又当平台。
// 按路径应答，并记下票据和次数，供断言用。默认第一张票在平台上过期（401），换到的票才放行。
class LoopbackStub {
public:
  LoopbackStub() {
    listening = server.listen(QHostAddress::LocalHost, 0);
    QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
      while (server.hasPendingConnections()) accept(server.nextPendingConnection());
    });
  }
  bool listening = false;
  bool rejectTickets = false;   // /getTicket 一律回“本机没有委派凭据”
  int expiredTickets = 1;       // 票号不超过它的票据在平台上一律过期（401）；0 = 都不过期
  qint64 pageTotal = 0;         // 工区分页应答里报的总条数
  bool holdPlatform = false;    // 平台应答先扣住，等 release()：用例借此在网关调用进行中插进一段代码
  bool dropSubmissions = false; // 提交（POST saveResourceList）读完后直接断开、不应答
  int ticketRequests = 0;
  int pageRequests = 0;
  int catalogRequests = 0;      // 上传前取“可上传的数据集目录”的次数
  int submitPosts = 0;          // 平台收到的提交次数
  QStringList ticketsSeen;      // 平台请求带来的票据，按先后
  QString fault;                // 桩遇到的不合预期的请求；用例断言它为空

  quint16 port() const { return server.serverPort(); }
  QString baseUrl() const { return QStringLiteral("http://127.0.0.1:%1/vdb").arg(port()); }
  QString serverError() const { return server.errorString(); }

  // 放行扣住的平台应答。
  void release() {
    const auto pending = held;
    held.clear();
    for (const auto &item : pending) {
      if (!item.socket) continue; // 引擎那边已经放弃这个请求
      item.socket->write(item.bytes);
      item.socket->disconnectFromHost();
    }
  }

private:
  struct Held {
    QPointer<QTcpSocket> socket;
    QByteArray bytes;
  };
  std::vector<Held> held;

  // 引擎每次请求新开连接，所以一个连接只服务一个请求。
  void accept(QTcpSocket *socket) {
    auto *buffer = new QByteArray;
    QObject::connect(socket, &QObject::destroyed, socket, [buffer] { delete buffer; });
    QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer] {
      *buffer += socket->readAll();
      const auto split = buffer->indexOf("\r\n\r\n");
      if (split < 0 || socket->property("served").toBool()) return;
      QMap<QByteArray, QByteArray> headers;
      const auto lines = buffer->first(split).split('\n');
      const auto requestLine = lines.first().trimmed().split(' ');
      for (const auto &line : lines) {
        const auto colon = line.indexOf(':');
        if (colon > 0) headers.insert(line.first(colon).trimmed().toLower(), line.mid(colon + 1).trimmed());
      }
      const auto length = headers.value("content-length").toLongLong();
      if (buffer->size() < split + 4 + length) return;
      socket->setProperty("served", true);
      const QString target = QString::fromLatin1(requestLine.value(1));
      if (dropSubmissions && target.startsWith(QLatin1String("/vdb/exchange/saveResourceList"))) {
        // 读完就断：平台可能已经收下，客户端无从知道结果。
        ++submitPosts;
        socket->disconnectFromHost();
        return;
      }
      const auto body = QJsonDocument::fromJson(buffer->mid(split + 4, length)).object();
      const auto bytes = respond(target, headers, body);
      const bool helper = target.startsWith(QLatin1String("/getTicket")) ||
                          target.startsWith(QLatin1String("/decryptTicket"));
      if (holdPlatform && !helper) {
        held.push_back({socket, bytes});
        return;
      }
      socket->write(bytes);
      socket->disconnectFromHost();
    });
    QObject::connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
  }

  QByteArray respond(const QString &target, const QMap<QByteArray, QByteArray> &headers, const QJsonObject &body) {
    if (target == QLatin1String("/getTicket")) {
      ++ticketRequests;
      if (headers.contains("ticket")) fault = QStringLiteral("Ticket header sent to the helper");
      software = body.value(QStringLiteral("software")).toString();
      softwareVersion = body.value(QStringLiteral("softwareVersion")).toString();
      if (rejectTickets)
        return reply(401, "Unauthorized",
                     {{"code", 401}, {"data", QJsonValue::Null}, {"msg", "Credential not found"}});
      return reply(200, "OK", ok(QJsonObject{{"software", software},
                                             {"softwareVersion", softwareVersion},
                                             {"domain", baseUrl()},
                                             {"ticket", QStringLiteral("ticket-%1").arg(ticketRequests)}}));
    }
    if (target == QLatin1String("/decryptTicket")) {
      if (headers.contains("ticket")) fault = QStringLiteral("Ticket header sent to the helper");
      return reply(200, "OK", ok(QJsonObject{{"software", software},
                                             {"softwareVersion", softwareVersion},
                                             {"loginName", QStringLiteral("stub-user")}}));
    }
    // 平台：业务请求必须带票。
    const auto ticket = headers.value("ticket");
    if (ticket.isEmpty()) {
      fault = QStringLiteral("platform request without a Ticket header: ") + target;
      return reply(500, "Internal Server Error", {});
    }
    ticketsSeen << QString::fromLatin1(ticket);
    const auto path = QUrl(target).path();
    if (path == QLatin1String("/vdb/resource/pageBosByArea")) ++pageRequests;
    // 票据是桩自己发的 "ticket-N"。
    const auto number = ticket.mid(7).toInt();
    if (number >= 1 && number <= expiredTickets)
      return reply(401, "Unauthorized",
                   {{"code", 401}, {"data", QJsonValue::Null}, {"msg", "session expired"}});
    if (path == QLatin1String("/vdb/resource/pageBosByArea")) {
      auto current = QUrlQuery(QUrl(target)).queryItemValue(QStringLiteral("current")).toInt();
      if (current < 1) current = 1;
      return reply(200, "OK",
                   ok(QJsonObject{{"current", current}, {"total", pageTotal}, {"records", QJsonArray()}}));
    }
    if (path == QLatin1String("/vdb/resource/modelResources")) {
      ++catalogRequests;
      return reply(200, "OK", ok(uploadCatalog()));
    }
    if (path == QLatin1String("/vdb/exchange/saveResourceList")) {
      ++submitPosts;
      return reply(200, "OK", ok(QJsonArray{QStringLiteral("stub-log")}));
    }
    return reply(200, "OK", ok(QJsonArray()));
  }

  // 上传前引擎要拿“可上传的数据集目录”核对资源和元数据（exchange.cpp 的 prepareSubmission）。
  // 形状照引擎自带测试 transport_tests.cpp 的 datasets()：一个数据集、一个对象类型、一个必填字段。
  static QJsonArray uploadCatalog() {
    const QJsonArray fields{QJsonObject{{"metaCode", "unit"},
                                        {"metaName", "Unit"},
                                        {"metaDataType", "string"},
                                        {"required", true}}};
    const QJsonArray groups{QJsonObject{{"bot", "well"}, {"metaDataDtos", fields}}};
    const QJsonObject dataset{{"typeId", "type"},
                              {"typeCode", "VDB_3"},
                              {"isTable", 1},
                              {"botPts", QString::fromLatin1("{\"well\":[\"a\"]}")},
                              {"metaFeilds", groups}};
    return {dataset};
  }

  static QByteArray reply(int status, const char *reason, const QJsonObject &body) {
    const auto payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    return "HTTP/1.1 " + QByteArray::number(status) + ' ' + reason +
           "\r\nConnection: close\r\nContent-Type: application/json\r\nContent-Length: " +
           QByteArray::number(payload.size()) + "\r\n\r\n" + payload;
  }
  static QJsonObject ok(const QJsonValue &data) { return {{"code", 0}, {"data", data}, {"msg", ""}}; }

  QTcpServer server;
  QString software, softwareVersion;
};

VdbConnectionSettings stubSettings(const LoopbackStub &stub) {
  VdbConnectionSettings settings;
  settings.software = QStringLiteral("paleo-vdb-stub");
  settings.softwareVersion = QStringLiteral("1.0.0");
  settings.baseUrl = stub.baseUrl();
  settings.helperPort = stub.port();
  settings.developmentHttp = true;
  settings.inactivityTimeoutMs = 5000;
  return settings;
}

// 起一个本机模拟器：两个端口都取临时端口，就绪后从 ready 文件读回来。
class Simulator {
public:
  // 默认用仓库钉住的子模块 vendor/vdb-simulator；PALEO_VDB_SIMULATOR_DIR 可以指到别的 checkout。
  static QString root() {
    return qEnvironmentVariable("PALEO_VDB_SIMULATOR_DIR", QStringLiteral(PALEO_VDB_SIMULATOR_DEFAULT));
  }
  static bool available() { return QFileInfo::exists(root() + QStringLiteral("/server.py")); }
  bool start() {
    const QString directory = root();
    // 解释器沿用仓库给每个 ctest 注入的 PALEO_PYTHON（cmake/paleo-test-infra.cmake）；PATH 上排在
    // 最前的 python 在 Windows 上可能是 OSGeo4W 的那个，换个工作目录它起不来。专用覆盖优先。
    const QString python = qEnvironmentVariable("PALEO_VDB_SIMULATOR_PYTHON",
                                                qEnvironmentVariable("PALEO_PYTHON", QStringLiteral("python")));
    const QString ready = m_dir.filePath(QStringLiteral("ready.json"));
    QDir().mkpath(m_dir.filePath(QStringLiteral("state")));
    m_process.setProcessChannelMode(QProcess::MergedChannels);
    m_process.setWorkingDirectory(directory);
    m_process.start(python, {directory + QStringLiteral("/server.py"),
                              QStringLiteral("--state"), m_dir.filePath(QStringLiteral("state")),
                              QStringLiteral("--helper-port"), QStringLiteral("0"),
                              QStringLiteral("--port"), QStringLiteral("0"),
                              QStringLiteral("--ready-file"), ready});
    if (!m_process.waitForStarted(10000)) return false;
    for (int waited = 0; waited < 600 && !QFileInfo::exists(ready); ++waited) QTest::qWait(50);
    QFile file(ready);
    if (!file.open(QIODevice::ReadOnly)) return false;
    const auto facts = QJsonDocument::fromJson(file.readAll()).object();
    m_settings.software = QStringLiteral("paleo-vdb-fixture");
    m_settings.softwareVersion = QStringLiteral("1.0.0");
    m_settings.baseUrl = facts.value(QStringLiteral("base")).toString();
    m_settings.helperPort = facts.value(QStringLiteral("helperPort")).toInt();
    m_settings.developmentHttp = true;
    return !m_settings.baseUrl.isEmpty() && m_settings.helperPort > 0;
  }
  ~Simulator() {
#ifdef Q_OS_WIN
    // Windows 上 terminate() 拦不住控制台里的 Python（没有窗口可关），直接结束进程。
    m_process.kill();
#else
    m_process.terminate();
#endif
    if (!m_process.waitForFinished(3000)) {
      m_process.kill();
      m_process.waitForFinished(1000);
    }
  }
  // 起不来时把模拟器自己打印的也带上（合并了标准输出和标准错误），别只剩一句 Unknown error。
  QString failure() {
    m_process.waitForFinished(200);
    const auto output = QString::fromLocal8Bit(m_process.readAllStandardOutput());
    return output.trimmed().isEmpty() ? m_process.errorString()
                                      : QStringLiteral("%1\n%2").arg(m_process.errorString(), output.trimmed());
  }
  const VdbConnectionSettings &settings() const { return m_settings; }
  QString filePath(const QString &name) const {
    QDir().mkpath(m_dir.filePath(QStringLiteral("download")));
    return m_dir.filePath(QStringLiteral("download/") + name);
  }
private:
  QTemporaryDir m_dir;
  QProcess m_process;
  VdbConnectionSettings m_settings;
};

// 平台转换需要时间：等到 SUCCESS（返回 fileId）；FAIL、出错或超时都返回空串。
QString waitForSuccess(VdbGateway &gateway, const QString &logId, int timeoutMs = 60000) {
  const QDeadlineTimer deadline(timeoutMs);
  for (;;) {
    QVector<VdbExchangeStatus> statuses;
    if (gateway.statuses({logId}, &statuses).has()) return QString();
    for (const auto &status : statuses) {
      if (status.state == VdbExchangeState::Success) return status.fileId;
      if (status.state == VdbExchangeState::Fail) return QString();
    }
    if (deadline.hasExpired()) return QString();
    QTest::qWait(200);
  }
}

// 在网关调用进行中执行 action，返回 action 是否真的落在调用里面。引擎每个请求里跑一层嵌套事件循环，
// 零延时定时器会在那里面触发；桩扣住平台应答，保证调用不会在 action 之前返回。
template <class Call> bool actDuring(LoopbackStub &stub, const std::function<void()> &action, Call call) {
  stub.holdPlatform = true;
  bool inCall = false, acted = false;
  // 定时器挂在这个作用域的对象上：调用没等到定时器就返回（出错）时，定时器随它取消，不会等调用方的
  // 栈帧没了之后还触发。
  QObject scope;
  QTimer::singleShot(0, &scope, [&] {
    acted = inCall;
    action();
    stub.holdPlatform = false;
    stub.release();
  });
  inCall = true;
  call();
  inCall = false;
  return acted;
}

// 一条能过引擎核对的上传项（数据集目录见 LoopbackStub::uploadCatalog）。
VdbUploadItem stubUploadItem() {
  VdbUploadItem item;
  item.bo = QStringLiteral("a");
  item.bot = QStringLiteral("well");
  item.resourceId = QStringLiteral("local");
  item.resourceName = QStringLiteral("freeze");
  item.typeId = QStringLiteral("type");
  item.fileIds = {QStringLiteral("in-file"), QStringLiteral("aux")};
  item.metadata.append({QStringLiteral("unit"), QString(), QString(), QStringLiteral("\"m\""), true});
  return item;
}
} // namespace

class TestVdbGatewayContract : public QObject {
  Q_OBJECT
private slots:
  void invalidSettingsAreReportedBeforeAnyRequest();
  void invalidSettingsDoNotCreateTheDestinationDirectory();
  void simulatorDownloadsWellHeaders();
  void expiredSessionIsRetriedOnce();
  void persistentExpiryStopsAfterOneRetry();
  void rejectedCredentialIsNotRetried();
  void unknownSubmissionOutcomeIsNotResent();
  void entryEnabledOnlyChangeKeepsTheConnection();
  void pageTotalIsPassedThrough();
  void cancelCheckSetDuringACallLeavesTheCallAlone();
  void callMadeDuringACallIsRefused();
  void settingsChangedDuringACallApplyAtTheNextCall(); // 放最后：修复前这一条是 use-after-free
};

void TestVdbGatewayContract::invalidSettingsDoNotCreateTheDestinationDirectory() {
  QTemporaryDir dir;
  QVERIFY(dir.isValid());
  VdbGateway gateway;
  gateway.applySettings(VdbConnectionSettings{});
  const QString path = dir.filePath(QStringLiteral("nested/VDB_1.json"));
  QVERIFY(gateway.download(QStringLiteral("file"), path, nullptr).kind == VdbErrorKind::Configuration);
  QVERIFY(!QFileInfo::exists(dir.filePath(QStringLiteral("nested")))); // 校验没过，不在盘上留目录
}

void TestVdbGatewayContract::invalidSettingsAreReportedBeforeAnyRequest() {
  VdbGateway gateway;
  gateway.applySettings(VdbConnectionSettings{});
  QVector<VdbChoice> areas;
  const auto error = gateway.workAreas(1, 20, &areas);
  QVERIFY(error.kind == VdbErrorKind::Configuration);
  QVERIFY2(!error.message.isEmpty(), qPrintable(error.message));
  QVERIFY(areas.isEmpty());
  // 只改界面开关不重建连接，也绕不过校验。
  VdbConnectionSettings settings;
  settings.entryEnabled = true;
  gateway.applySettings(settings);
  QVERIFY(gateway.authenticate().kind == VdbErrorKind::Configuration);
}

void TestVdbGatewayContract::simulatorDownloadsWellHeaders() {
  Simulator simulator;
  // 设计 §9：缺模拟器不静默跳过，明确失败并说明怎么补。
  if (!Simulator::available())
    QFAIL("VDB simulator is missing: run git submodule update --init -- vendor/vdb-simulator (needs Python 3.10+)");
  QVERIFY2(simulator.start(), qPrintable(simulator.failure()));
  VdbGateway gateway;
  gateway.applySettings(simulator.settings());
  const auto authenticated = gateway.authenticate();
  QVERIFY2(!authenticated.has(), qPrintable(errorText(authenticated)));
  QString login;
  const auto user = gateway.localUser(&login);
  QVERIFY2(!user.has(), qPrintable(errorText(user)));
  QVERIFY(!login.isEmpty());

  QVector<VdbDataset> datasets;
  const auto catalogued = gateway.datasets(false, QString(), &datasets);
  QVERIFY2(!catalogued.has(), qPrintable(errorText(catalogued)));
  QStringList codes;
  QString wellHeaderTypeId;
  QString wellboreType; // 对象类型（引擎里的 bot）：资源清单按它筛，数据集的元数据分组带着它
  for (const auto &dataset : datasets) {
    codes << dataset.typeCode;
    if (dataset.typeCode == QStringLiteral("VDB_1")) {
      wellHeaderTypeId = dataset.typeId;
      if (!dataset.bot.isEmpty()) wellboreType = dataset.bot;
    }
  }
  for (const char *code : {"VDB_1", "VDB_3", "VDB_4", "VDB_16", "VDB_5"})
    QVERIFY2(codes.contains(QLatin1String(code)), code);
  QVERIFY(!wellHeaderTypeId.isEmpty());

  // 模拟器的标准夹具把井筒数据都挂在对象类型“井筒”下（site_fixtures.py）。
  VdbResourceQuery query;
  query.bot = wellboreType.isEmpty() ? QStringLiteral("井筒") : wellboreType;
  query.typeIds = {wellHeaderTypeId};
  QVector<VdbResource> resources;
  const auto listed = gateway.resources(query, &resources);
  QVERIFY2(!listed.has(), qPrintable(errorText(listed)));
  QVERIFY(!resources.isEmpty());
  const auto &first = resources.front();
  QCOMPARE(first.typeId, wellHeaderTypeId); // 清单里只有勾选的数据集（别的数据集的行引擎已滤掉）

  QVector<VdbDownloadLog> logs;
  const auto requested = gateway.requestDownload(first.bot, first.typeId, {first.resourceId}, &logs);
  QVERIFY2(!requested.has(), qPrintable(errorText(requested)));
  QVERIFY(!logs.isEmpty());
  const QString fileId = waitForSuccess(gateway, logs.front().logId);
  QVERIFY2(!fileId.isEmpty(), "the simulator did not convert the download");

  const QString path = simulator.filePath(QStringLiteral("VDB_1.json"));
  VdbDownloadReceipt receipt;
  const auto downloaded = gateway.download(fileId, path, &receipt);
  QVERIFY2(!downloaded.has(), qPrintable(errorText(downloaded)));
  QVERIFY(QFileInfo::exists(path));
  QVERIFY(receipt.bytes > 0);
  QCOMPARE(receipt.sha256.size(), 64);

  // 目标已存在：引擎不覆盖，报本地文件错误。
  VdbDownloadReceipt again;
  QVERIFY(gateway.download(fileId, path, &again).kind == VdbErrorKind::LocalFile);

  // 取消：不发布半成品。
  gateway.setCancelCheck([] { return true; });
  const QString cancelled = simulator.filePath(QStringLiteral("cancelled.json"));
  QVERIFY(gateway.download(fileId, cancelled, &receipt).kind == VdbErrorKind::Cancelled);
  QVERIFY(!QFileInfo::exists(cancelled));
}

// 平台回 401：网关自己重取一次票并重试，调用方看到的是成功（设计 §4.4）。
void TestVdbGatewayContract::expiredSessionIsRetriedOnce() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  const auto authenticated = gateway.authenticate();
  QVERIFY2(!authenticated.has(), qPrintable(errorText(authenticated)));
  QCOMPARE(stub.ticketRequests, 1);

  QVector<VdbChoice> areas;
  const auto error = gateway.workAreas(1, 20, &areas);
  QVERIFY2(!error.has(), qPrintable(errorText(error)));
  QCOMPARE(stub.ticketRequests, 2);
  QCOMPARE(stub.ticketsSeen, (QStringList{QStringLiteral("ticket-1"), QStringLiteral("ticket-2")}));
  QCOMPARE(stub.pageRequests, 2);
  QVERIFY(areas.isEmpty());
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

// 本机代理一直拒绝发票：返回 Authentication，不重试，平台一个请求都不发。
void TestVdbGatewayContract::rejectedCredentialIsNotRetried() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  stub.rejectTickets = true;
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QVector<VdbChoice> areas;
  const auto error = gateway.workAreas(1, 20, &areas);
  QVERIFY(error.kind == VdbErrorKind::Authentication);
  QCOMPARE(stub.ticketRequests, 1);
  QVERIFY(stub.ticketsSeen.isEmpty());
  QVERIFY(areas.isEmpty());
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

// 先登录，之后每张票在平台上都过期：重取一次、重试一次，然后如实报 Authentication，不再循环。
void TestVdbGatewayContract::persistentExpiryStopsAfterOneRetry() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  stub.expiredTickets = (std::numeric_limits<int>::max)();
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QVERIFY2(!gateway.authenticate().has(), "authenticate failed");
  QVector<VdbChoice> areas;
  const auto error = gateway.workAreas(1, 20, &areas);
  QVERIFY2(error.kind == VdbErrorKind::Authentication, qPrintable(errorText(error)));
  QCOMPARE(stub.ticketRequests, 2); // 第一张，加重取的那张
  QCOMPARE(stub.pageRequests, 2);   // 原调用，加重试
  QVERIFY(areas.isEmpty());
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

// 提交发出去之后连接断了：平台可能已经收下。网关报 SubmissionUnknown，不重发，也不去重取票。
void TestVdbGatewayContract::unknownSubmissionOutcomeIsNotResent() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  stub.expiredTickets = 0;
  stub.dropSubmissions = true;
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QStringList logs;
  const auto error = gateway.submit({stubUploadItem()}, {}, QString(), &logs);
  QVERIFY2(error.kind == VdbErrorKind::SubmissionUnknown, qPrintable(errorText(error)));
  QCOMPARE(stub.submitPosts, 1);
  QCOMPARE(stub.catalogRequests, 1);
  QCOMPARE(stub.ticketRequests, 1); // 这不是会话失效，不走重取票
  QVERIFY(logs.isEmpty());
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

// 只改界面开关不重建连接：平台上用的还是原来那张票。
void TestVdbGatewayContract::entryEnabledOnlyChangeKeepsTheConnection() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  stub.expiredTickets = 0;
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QVERIFY2(!gateway.authenticate().has(), "authenticate failed");
  QCOMPARE(stub.ticketRequests, 1);
  auto settings = gateway.settings();
  settings.entryEnabled = true;
  gateway.applySettings(settings);
  QVERIFY(gateway.settings().entryEnabled);
  QVector<VdbChoice> areas;
  const auto error = gateway.workAreas(1, 20, &areas);
  QVERIFY2(!error.has(), qPrintable(errorText(error)));
  QCOMPARE(stub.ticketsSeen, (QStringList{QStringLiteral("ticket-1")}));
  QCOMPARE(stub.ticketRequests, 1);
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

// 分页的平台总条数要交给界面（资源表翻页，设计 §5.3），不传就不写。
void TestVdbGatewayContract::pageTotalIsPassedThrough() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  stub.pageTotal = 7;
  stub.expiredTickets = 0;
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QVector<VdbChoice> areas;
  qint64 total = -1;
  const auto error = gateway.workAreas(1, 20, &areas, &total);
  QVERIFY2(!error.has(), qPrintable(errorText(error)));
  QCOMPARE(total, 7);
  QVERIFY(areas.isEmpty()); // 这一页没有行，总条数照样报出来
  QVERIFY2(!gateway.workAreas(1, 20, &areas).has(), "without the total pointer");
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

// 下面三个用例都是“调用进行中，同线程的排队回调经引擎的嵌套事件循环插进来”。
void TestVdbGatewayContract::cancelCheckSetDuringACallLeavesTheCallAlone() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QVERIFY2(!gateway.authenticate().has(), "authenticate failed");
  QVector<VdbChoice> areas;
  VdbError error;
  const auto acted = actDuring(
      stub, [&] { gateway.setCancelCheck([] { return true; }); },
      [&] { error = gateway.workAreas(1, 20, &areas); });
  QVERIFY(acted);
  QVERIFY2(!error.has(), qPrintable(errorText(error))); // 引擎正在用的回调不在半路换掉
  // 下一次调用开头才换上。
  QVERIFY(gateway.workAreas(1, 20, &areas).kind == VdbErrorKind::Cancelled);
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

void TestVdbGatewayContract::callMadeDuringACallIsRefused() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QVERIFY2(!gateway.authenticate().has(), "authenticate failed");
  QVector<VdbChoice> areas;
  VdbError outer, nested;
  const auto acted = actDuring(
      stub, [&] { nested = gateway.workAreas(1, 20, &areas); },
      [&] { outer = gateway.workAreas(1, 20, &areas); });
  QVERIFY(acted);
  QVERIFY2(!outer.has(), qPrintable(errorText(outer)));
  QVERIFY(nested.kind == VdbErrorKind::InvalidInput);
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

// 调用进行中改设置：进行中的调用不受影响，新设置从下一次调用开始生效。
void TestVdbGatewayContract::settingsChangedDuringACallApplyAtTheNextCall() {
  LoopbackStub stub;
  QVERIFY2(stub.listening, qPrintable(stub.serverError()));
  VdbGateway gateway;
  gateway.applySettings(stubSettings(stub));
  QVERIFY2(!gateway.authenticate().has(), "authenticate failed");
  QVector<VdbChoice> areas;
  VdbError error;
  const auto acted = actDuring(
      stub, [&] { gateway.applySettings(VdbConnectionSettings{}); },
      [&] { error = gateway.workAreas(1, 20, &areas); });
  QVERIFY(acted);
  QVERIFY2(!error.has(), qPrintable(errorText(error)));
  QCOMPARE(stub.ticketRequests, 2); // 401 一次重取，和没改设置时一样
  QVERIFY(gateway.settings().baseUrl.isEmpty());
  QVERIFY(gateway.workAreas(1, 20, &areas).kind == VdbErrorKind::Configuration);
  QVERIFY2(stub.fault.isEmpty(), qPrintable(stub.fault));
}

QTEST_GUILESS_MAIN(TestVdbGatewayContract)
#include "tst_vdbgateway_contract.moc"
```

`cmake/extra-vdb.cmake`：`target_sources` 加 `src/services/vdbgateway.cpp`，文件末尾加：

```cmake
# 契约测试默认起仓库钉住的模拟器子模块；PALEO_VDB_SIMULATOR_DIR 可以指到别的 checkout。
add_paleo_test(tst_vdbgateway_contract LIBS paleo_services_vdb)
target_compile_definitions(tst_vdbgateway_contract PRIVATE
  PALEO_VDB_SIMULATOR_DEFAULT="${CMAKE_SOURCE_DIR}/vendor/vdb-simulator")
```

（先 `add_paleo_test` 再给目标加定义：目标不存在时 `target_compile_definitions` 会报错。占位规则同 Task 1：`vdbgateway.cpp` 列进 `target_sources` 时文件必须已经存在，红的那一步用只含层标记行的占位 `.cpp`，头文件先不放。）

`tools/layering_vocab.json`：

```json
  "paleo_data_include_whitelist": ["src/services/vdbgateway.cpp"]
```

- [x] **Step 2: 构建并确认失败**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbgateway_contract
```

预期：编译错误，找不到 `../src/services/vdbgateway.h`。

- [x] **Step 3: 实现网关**

<!-- file: src/services/vdbgateway.h -->

```cpp
// 层：数据
#pragma once

#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <memory>

#include "domain/vdbtypes.h"

namespace paleo::vdb {

// 引擎网关：Paleo 里唯一 include paleo_data/* 的文件（#970 白名单）。
// 一个实例只属于一个线程，由 VdbEngine 的通道线程持有。所有失败都通过 VdbError 返回，不抛异常。
// 平台会话过期（401）时自动重取票并重试一次。
//
// 引擎每个请求里都跑一层嵌套事件循环，调用进行中同线程的排队回调可能插进来，所以约定：
//  - 改设置、换取消回调，都只记下，下一次调用开头才落到连接上（不碰正在用的连接）；
//  - 调用进行中再进来一次调用，直接返回 InvalidInput。
class VdbGateway {
public:
  VdbGateway();
  ~VdbGateway();
  VdbGateway(const VdbGateway &) = delete;
  VdbGateway &operator=(const VdbGateway &) = delete;

  void applySettings(const VdbConnectionSettings &settings);
  const VdbConnectionSettings &settings() const;
  void setCancelCheck(const std::function<bool()> &cancelled);

  VdbError authenticate();
  VdbError localUser(QString *loginName);

  // 分页的调用把平台报的总条数写进 total（界面翻页用）；不传就不写。
  VdbError workAreas(int current, int size, QVector<VdbChoice> *out, qint64 *total = nullptr);
  VdbError projects(int current, int size, const QString &name, QVector<VdbProject> *out,
                    qint64 *total = nullptr);
  VdbError packages(int current, int size, const QString &software, QVector<VdbChoice> *out,
                    qint64 *total = nullptr);
  // 下载页筛选条与上传页头要的几个下拉。
  VdbError sources(QVector<VdbChoice> *out);                 // 来源软件
  VdbError relatedSoftware(QVector<VdbChoice> *out);         // 可直发的目标软件
  VdbError receivers(QStringList *out);                      // 接收人用户名
  VdbError objects(const QString &bot, int current, int size, const QString &projectId,
                   QVector<VdbChoice> *out, qint64 *total = nullptr);
  VdbError coordinateSystems(bool byCode, int current, int size, const QString &keyword, QVector<VdbCrs> *out);
  VdbError datasets(bool upload, const QString &packageId, QVector<VdbDataset> *out);
  VdbError resources(const VdbResourceQuery &query, QVector<VdbResource> *out, qint64 *total = nullptr);
  VdbError requestDownload(const QString &bot, const QString &typeId, const QStringList &resourceIds,
                           QVector<VdbDownloadLog> *out);
  VdbError statuses(const QStringList &logIds, QVector<VdbExchangeStatus> *out);
  VdbError download(const QString &fileId, const QString &destination, VdbDownloadReceipt *receipt);
  VdbError upload(const QString &path, const QString &fileName, QString *fileId);
  VdbError validateSubmission(const QVector<VdbUploadItem> &items, const QStringList &receivers,
                              const QString &relatedSoftwareId);
  VdbError submit(const QVector<VdbUploadItem> &items, const QStringList &receivers,
                  const QString &relatedSoftwareId, QStringList *logIds);

private:
  struct Impl;
  std::unique_ptr<Impl> impl;
};

} // namespace paleo::vdb
```

`src/services/vdbgateway.cpp` 是唯一 include 引擎头的地方。引擎类型不出这个文件：对外只有 `domain/vdbtypes.h` 的类型和 Qt 类型。

<!-- file: src/services/vdbgateway.cpp -->

```cpp
// 层：数据
#include "vdbgateway.h"

#include <QDir>
#include <QFileInfo>

#include <string>
#include <utility>
#include <vector>

#include "paleo_data/vdb_transport.h"
#include "vdbsettings.h"

namespace paleo::vdb {
namespace engine = paleo::data::vdb;

namespace {
QString fromWire(const std::string &text) {
  return QString::fromUtf8(text.data(), int(text.size()));
}

std::string toWire(const QString &text) {
  return text.toUtf8().toStdString();
}

VdbError translate(const engine::TransportError &error) {
  VdbError result;
  switch (error.kind()) {
  case engine::TransportFailure::InvalidArgument: result.kind = VdbErrorKind::InvalidInput; break;
  case engine::TransportFailure::Authentication: result.kind = VdbErrorKind::Authentication; break;
  case engine::TransportFailure::Permission: result.kind = VdbErrorKind::Permission; break;
  case engine::TransportFailure::Configuration: result.kind = VdbErrorKind::Configuration; break;
  case engine::TransportFailure::Contract: result.kind = VdbErrorKind::Contract; break;
  case engine::TransportFailure::Network: result.kind = VdbErrorKind::Network; break;
  case engine::TransportFailure::RemoteFailure: result.kind = VdbErrorKind::RemoteFailure; break;
  case engine::TransportFailure::LocalFile: result.kind = VdbErrorKind::LocalFile; break;
  case engine::TransportFailure::Limit: result.kind = VdbErrorKind::Limit; break;
  case engine::TransportFailure::SubmissionUnknown: result.kind = VdbErrorKind::SubmissionUnknown; break;
  case engine::TransportFailure::Cancelled: result.kind = VdbErrorKind::Cancelled; break;
  }
  result.message = fromWire(error.what());
  result.httpStatus = error.httpStatus();
  return result;
}

VdbError configuration(const QString &message) { return {VdbErrorKind::Configuration, message, 0}; }

VdbError busyError() {
  return {VdbErrorKind::InvalidInput, QStringLiteral("VdbGateway is already running a call"), 0};
}

// 标记一次调用正在进行；异常出去也复位。
struct InCall {
  bool &flag;
  explicit InCall(bool &flag) : flag(flag) { flag = true; }
  ~InCall() { flag = false; }
  InCall(const InCall &) = delete;
  InCall &operator=(const InCall &) = delete;
};

engine::TransportSettings wireSettings(const VdbConnectionSettings &settings) {
  engine::TransportSettings wire;
  wire.software = toWire(settings.software.trimmed());
  wire.softwareVersion = toWire(settings.softwareVersion.trimmed());
  wire.expectedBaseUrl = toWire(settings.baseUrl.trimmed());
  // 证书路径按校验时同一份口径归一（vdbCertificatePaths）：全是空白的下级 CA 当作没给。
  const auto certificates = vdbCertificatePaths(settings);
  // 明文 HTTP 只对应本机回环模拟器；HTTPS 只给根证书是开发自签，另给下级 CA 是现场链。
  wire.trust = settings.developmentHttp
                   ? engine::TrustMode::DevelopmentHttp
                   : (certificates.intermediate.isEmpty() ? engine::TrustMode::DevelopmentHttps
                                                          : engine::TrustMode::SiteHttps);
  wire.trustAnchorFile = toWire(certificates.anchor);
  wire.intermediateCaFile = toWire(certificates.intermediate);
  wire.helperPort = settings.helperPort;
  wire.inactivityTimeoutMs = settings.inactivityTimeoutMs;
  wire.maxDownloadBytes = settings.maxDownloadBytes;
  return wire;
}

// 只有这些字段变了才需要重建连接；entryEnabled 只影响界面。
QString connectionKey(const VdbConnectionSettings &settings) {
  return QStringList{settings.software, settings.softwareVersion, settings.baseUrl, settings.trustAnchorFile,
                     settings.intermediateCaFile, QString::number(settings.helperPort),
                     QString::number(int(settings.developmentHttp)), QString::number(settings.inactivityTimeoutMs),
                     QString::number(settings.maxDownloadBytes)}
      .join(QChar(0x1f));
}

std::vector<std::string> toWireList(const QStringList &items) {
  std::vector<std::string> result;
  for (const auto &item : items) result.push_back(toWire(item));
  return result;
}

QVector<VdbChoice> toChoices(const std::vector<engine::SoftwareInfo> &items) {
  QVector<VdbChoice> rows;
  rows.reserve(int(items.size()));
  for (const auto &item : items) rows.append({fromWire(item.id), fromWire(item.code), fromWire(item.name)});
  return rows;
}

std::vector<engine::UploadResource> toWireUploads(const QVector<VdbUploadItem> &items) {
  std::vector<engine::UploadResource> result;
  for (const auto &item : items) {
    engine::UploadResource wire;
    wire.bo = toWire(item.bo);
    wire.bot = toWire(item.bot);
    wire.resourceId = toWire(item.resourceId);
    wire.resourceName = toWire(item.resourceName);
    wire.typeId = toWire(item.typeId);
    wire.fileIds = toWireList(item.fileIds);
    wire.workArea = toWire(item.workArea);
    wire.epObject = toWire(item.epObject);
    wire.epObjectType = toWire(item.epObjectType);
    wire.crs = toWire(item.crs);
    wire.description = toWire(item.description);
    for (const auto &field : item.metadata)
      wire.metadata.push_back({toWire(field.code), toWire(field.name), toWire(field.type), toWire(field.valueJson),
                               field.required});
    result.push_back(wire);
  }
  return result;
}
} // namespace

struct VdbGateway::Impl {
  VdbConnectionSettings settings;
  QString transportKey; // 现有连接按哪份连接设置建的（connectionKey）；和当前设置不一致就重建
  std::unique_ptr<engine::Transport> transport;
  std::function<bool()> cancelled;
  bool cancelStale = false; // 连接上的取消回调还没跟上 cancelled
  bool busy = false;        // 有一次调用正在进行

  // 每次调用开头把连接对齐到当前设置：调用进行中改掉的东西到这里才生效（约定见 vdbgateway.h）。
  // 失败不抛异常，原因直接返回；下次调用会重新校验、重建。
  VdbError rebuild() {
    if (transport) {
      if (transportKey != connectionKey(settings)) transport.reset();
      else if (cancelStale) {
        transport->setCancelCheck(cancelled);
        cancelStale = false;
      }
    }
    if (transport) return {};
    QString error;
    if (!validateVdbConnectionSettings(settings, &error)) return configuration(error);
    try {
      auto fresh = std::make_unique<engine::Transport>(wireSettings(settings));
      fresh->setCancelCheck(cancelled);
      cancelStale = false;
      transportKey = connectionKey(settings);
      transport = std::move(fresh);
      return {};
    } catch (const engine::TransportError &failure) {
      return translate(failure);
    }
  }

  // 平台回 401（引擎已清掉会话）、还没取过票（请求没发出去）、本机代理解票被拒：都当会话失效，
  // 重取票一次再重试。其余错误（含“提交结果未知”）原样返回，绝不自动重发。
  template <class Operation> VdbError guarded(Operation &&operation) {
    if (busy) return busyError(); // 同一条连接不能并发用（嵌套事件循环里插进来的调用）
    const auto error = rebuild();
    if (error.has()) return error;
    const InCall inCall(busy);
    try {
      operation(*transport);
      return {};
    } catch (const engine::TransportError &error) {
      if (error.kind() != engine::TransportFailure::Authentication) return translate(error);
    }
    try {
      transport->authenticate();
      operation(*transport);
      return {};
    } catch (const engine::TransportError &error) {
      return translate(error);
    }
  }
};

VdbGateway::VdbGateway() : impl(std::make_unique<Impl>()) {}
VdbGateway::~VdbGateway() = default;

void VdbGateway::applySettings(const VdbConnectionSettings &settings) {
  // 只记下；连接留到下一次调用开头对齐，调用进行中改设置也不例外（不碰正在用的连接）。
  impl->settings = settings;
}

const VdbConnectionSettings &VdbGateway::settings() const { return impl->settings; }

void VdbGateway::setCancelCheck(const std::function<bool()> &cancelled) {
  impl->cancelled = cancelled;
  if (impl->busy) impl->cancelStale = true; // 引擎正在用它，下一次调用开头再换
  else if (impl->transport) impl->transport->setCancelCheck(cancelled);
}

VdbError VdbGateway::authenticate() {
  if (impl->busy) return busyError();
  const auto error = impl->rebuild();
  if (error.has()) return error;
  const InCall inCall(impl->busy);
  try {
    impl->transport->authenticate();
    return {};
  } catch (const engine::TransportError &error) {
    return translate(error);
  }
}

VdbError VdbGateway::localUser(QString *loginName) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto user = transport.localUser();
    if (loginName) *loginName = fromWire(user.loginName);
  });
}

VdbError VdbGateway::workAreas(int current, int size, QVector<VdbChoice> *out, qint64 *total) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto page = transport.workAreas(current, size);
    if (total) *total = page.total;
    QVector<VdbChoice> rows;
    rows.reserve(int(page.records.size()));
    for (const auto &record : page.records)
      rows.append({fromWire(record.id), fromWire(record.code), fromWire(record.name)});
    if (out) *out = rows;
  });
}

VdbError VdbGateway::projects(int current, int size, const QString &name, QVector<VdbProject> *out,
                              qint64 *total) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto page = transport.projects(current, size, toWire(name), {});
    if (total) *total = page.total;
    QVector<VdbProject> rows;
    rows.reserve(int(page.records.size()));
    for (const auto &record : page.records)
      rows.append({fromWire(record.id), fromWire(record.name), fromWire(record.creator)});
    if (out) *out = rows;
  });
}

VdbError VdbGateway::packages(int current, int size, const QString &software, QVector<VdbChoice> *out,
                              qint64 *total) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto page = transport.packages(current, size, toWire(software));
    if (total) *total = page.total;
    QVector<VdbChoice> rows;
    rows.reserve(int(page.records.size()));
    for (const auto &record : page.records)
      rows.append({fromWire(record.id), QString(), fromWire(record.name)});
    if (out) *out = rows;
  });
}

VdbError VdbGateway::sources(QVector<VdbChoice> *out) {
  return impl->guarded([&](engine::Transport &transport) {
    if (out) *out = toChoices(transport.sources());
  });
}

VdbError VdbGateway::relatedSoftware(QVector<VdbChoice> *out) {
  return impl->guarded([&](engine::Transport &transport) {
    if (out) *out = toChoices(transport.relatedSoftware());
  });
}

VdbError VdbGateway::receivers(QStringList *out) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto listed = transport.receiverUsernames();
    QStringList rows;
    for (const auto &name : listed) rows << fromWire(name);
    if (out) *out = rows;
  });
}

VdbError VdbGateway::objects(const QString &bot, int current, int size, const QString &projectId,
                             QVector<VdbChoice> *out, qint64 *total) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto page = transport.objects(toWire(bot), current, size, toWire(projectId), {});
    if (total) *total = page.total;
    QVector<VdbChoice> rows;
    rows.reserve(int(page.records.size()));
    for (const auto &record : page.records)
      rows.append({fromWire(record.id), fromWire(record.code), fromWire(record.name)});
    if (out) *out = rows;
  });
}

VdbError VdbGateway::coordinateSystems(bool byCode, int current, int size, const QString &keyword,
                                       QVector<VdbCrs> *out) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto listed = transport.crs(byCode, current, size, toWire(keyword));
    QVector<VdbCrs> rows;
    rows.reserve(int(listed.size()));
    for (const auto &item : listed) rows.append({fromWire(item.code), fromWire(item.description), fromWire(item.wkt)});
    if (out) *out = rows;
  });
}

VdbError VdbGateway::datasets(bool upload, const QString &packageId, QVector<VdbDataset> *out) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto listed = transport.datasets(upload, toWire(packageId), {});
    QVector<VdbDataset> rows;
    for (const auto &dataset : listed) {
      // 一个数据集可以带多个 bot 的元数据：每个 bot 一行；没有元数据的给一行空字段。
      if (dataset.metadata.empty()) {
        rows.append({fromWire(dataset.typeId), fromWire(dataset.typeCode), fromWire(dataset.typeName), QString(), {}});
        continue;
      }
      for (const auto &metadata : dataset.metadata) {
        VdbDataset row;
        row.typeId = fromWire(dataset.typeId);
        row.typeCode = fromWire(dataset.typeCode);
        row.typeName = fromWire(dataset.typeName);
        row.bot = fromWire(metadata.bot);
        for (const auto &field : metadata.fields)
          row.metadata.append({fromWire(field.code), fromWire(field.name), fromWire(field.type),
                               fromWire(field.valueJson), field.required});
        rows.append(row);
      }
    }
    if (out) *out = rows;
  });
}

VdbError VdbGateway::resources(const VdbResourceQuery &query, QVector<VdbResource> *out, qint64 *total) {
  return impl->guarded([&](engine::Transport &transport) {
    engine::ResourceQuery wire;
    wire.bot = toWire(query.bot);
    wire.projectId = toWire(query.projectId);
    wire.packageId = toWire(query.packageId);
    wire.resourceName = toWire(query.resourceName);
    wire.typeIds = toWireList(query.typeIds);
    wire.current = query.current;
    wire.size = query.size;
    const auto page = transport.resources(wire);
    if (total) *total = page.total;
    QVector<VdbResource> rows;
    rows.reserve(int(page.records.size()));
    for (const auto &record : page.records)
      rows.append({fromWire(record.resourceId), fromWire(record.typeId), fromWire(record.typeCode),
                   fromWire(record.dataType), fromWire(record.resourceName), fromWire(record.bo),
                   fromWire(record.bot), fromWire(record.crs)});
    if (out) *out = rows;
  });
}

VdbError VdbGateway::requestDownload(const QString &bot, const QString &typeId, const QStringList &resourceIds,
                                     QVector<VdbDownloadLog> *out) {
  return impl->guarded([&](engine::Transport &transport) {
    // 引擎按 DownloadItem 收（resourceId 必填，bo / bot / resourceName 可省）；这里只给 resourceId，
    // 目标软件在请求顶层的 bot 里。引擎自带的契约测试也是这么调的。
    std::vector<engine::DownloadItem> items;
    for (const auto &id : resourceIds) items.push_back({toWire(id)});
    const auto logs = transport.requestDownload(toWire(bot), toWire(typeId), items);
    QVector<VdbDownloadLog> rows;
    rows.reserve(int(logs.size()));
    for (const auto &log : logs) rows.append({fromWire(log.resourceId), fromWire(log.logId)});
    if (out) *out = rows;
  });
}

VdbError VdbGateway::statuses(const QStringList &logIds, QVector<VdbExchangeStatus> *out) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto listed = transport.statuses(toWireList(logIds));
    QVector<VdbExchangeStatus> rows;
    rows.reserve(int(listed.size()));
    for (const auto &status : listed) {
      VdbExchangeStatus row;
      row.logId = fromWire(status.logId);
      row.resourceId = fromWire(status.resourceId);
      row.typeId = fromWire(status.typeId);
      row.fileId = fromWire(status.fileId);
      row.errorType = fromWire(status.errorType);
      row.errorMessage = fromWire(status.errorMessage);
      switch (status.state) {
      case engine::ExchangeState::Wait: row.state = VdbExchangeState::Wait; break;
      case engine::ExchangeState::Process: row.state = VdbExchangeState::Process; break;
      case engine::ExchangeState::Success: row.state = VdbExchangeState::Success; break;
      case engine::ExchangeState::Fail: row.state = VdbExchangeState::Fail; break;
      }
      rows.append(row);
    }
    if (out) *out = rows;
  });
}

VdbError VdbGateway::download(const QString &fileId, const QString &destination, VdbDownloadReceipt *receipt) {
  return impl->guarded([&](engine::Transport &transport) {
    // 连接校验过了才建目录：设置不对时不在盘上留空目录。
    QDir().mkpath(QFileInfo(destination).absolutePath());
    const auto got = transport.download(toWire(fileId), toWire(destination));
    VdbDownloadReceipt row;
    row.bytes = got.bytes;
    row.sha256 = fromWire(got.sha256);
    row.contentDisposition = fromWire(got.contentDisposition);
    if (receipt) *receipt = row;
  });
}

VdbError VdbGateway::upload(const QString &path, const QString &fileName, QString *fileId) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto id = transport.upload(toWire(path), toWire(fileName));
    if (fileId) *fileId = fromWire(id);
  });
}

VdbError VdbGateway::validateSubmission(const QVector<VdbUploadItem> &items, const QStringList &receivers,
                                        const QString &relatedSoftwareId) {
  return impl->guarded([&](engine::Transport &transport) {
    transport.validateSubmission(toWireUploads(items), toWireList(receivers), toWire(relatedSoftwareId));
  });
}

VdbError VdbGateway::submit(const QVector<VdbUploadItem> &items, const QStringList &receivers,
                            const QString &relatedSoftwareId, QStringList *logIds) {
  return impl->guarded([&](engine::Transport &transport) {
    const auto logs = transport.submit(toWireUploads(items), toWireList(receivers), toWire(relatedSoftwareId));
    QStringList rows;
    for (const auto &log : logs) rows << fromWire(log);
    if (logIds) *logIds = rows;
  });
}

} // namespace paleo::vdb
```

- [x] **Step 4: 构建并确认通过**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbgateway_contract
ctest --test-dir /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build -R "^tst_vdbgateway_contract$" --output-on-failure
```

预期：`invalidSettingsAreReportedBeforeAnyRequest` 通过。模拟器子模块已检出时 `simulatorDownloadsWellHeaders` 通过；没检出时它明确失败。失败先分辨是网关问题还是环境问题（Python 起不来、就绪文件没出现），把失败原文记下来。

- [x] **Step 5: 会话过期重取票一次（设计 §4.4、§8、§9）**

模拟器没有“第一次 401、重取票后放行”的开关，这个用例用测试里的一个回环桩：`QTcpServer` 监听临时端口，按路径应答——`/getTicket` 给票，`/decryptTicket` 给当前用户，平台请求带着第一张票时一律回 `401`，换到的票才放行（`workAreas` 打的是 `/resource/pageBosByArea`，要回一页 `{"current":…,"total":0,"records":[]}`，不是 `[]`）。桩的写法照 Data_service 分支的 `vdb/transport_test_fixture.h`（脚本化的回环应答），在 Paleo 测试里重写一个精简版，不 include 分支文件。

加到 `tests/tst_vdbgateway_contract.cpp`：

| 用例 | 断言 |
|---|---|
| `expiredSessionIsRetriedOnce` | 第一次 `workAreas` 内部遇到 401：自动重取票并重试，调用方拿到的是成功；桩上记录到两次 `getTicket` |
| `rejectedCredentialIsNotRetried` | `/getTicket` 一直拒绝：`workAreas` 返回 `Authentication`，桩上只有一次 `getTicket` |

- [x] **Step 6: 层闸门与提交**

```bash
cd /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange
python tools/check_layering.py --strict
python tools/check_module_sources.py && python tools/check_test_modules.py
git add cmake/extra-vdb.cmake src/services/vdbgateway.h src/services/vdbgateway.cpp tests/tst_vdbgateway_contract.cpp tools/layering_vocab.json cmake/module-sources.json tests/test-modules.json
git commit -m "feat(services): VDB 引擎网关，Paleo 唯一直接使用 Data_service 引擎的文件"
```

预期：`check_layering.py --strict` 无输出（退出码 0）。它若报 `vdbgateway.cpp` 的 `paleo_data/` include，说明白名单那一项没写对。

执行记录（2026-12-11）：提交 `90aa70db`，`tst_vdbgateway_contract` 6 项全过（含对模拟器的完整收发，4.8 秒）。六个闸门全部退出码 0。相对计划的订正，上面的代码块都已换成实际提交的样子：

- `VdbError` 没有到 `bool` 的转换：`guarded()` 和 `authenticate()` 里两处 `if (const auto error = …) return error;` 改成先接住再判 `has()`。
- 引擎的 `requestDownload` 第三个参数是 `DownloadItem` 列表，不是字符串列表；网关只填 `resourceId`。
- 资源清单的查询必须带对象类型（引擎里叫 `bot`，`require(!f.bot.empty() && !f.typeIds.empty(), "Missing object type or dataset")`）。模拟器标准夹具的井筒数据挂在“井筒”下；测试优先取数据集元数据分组上的 `bot`，取不到用“井筒”。
- 测试里解释器的默认值不能取 PATH 上第一个 `python`：驱动给测试的环境里那是 OSGeo4W 的 `bin\python.exe`，换个工作目录它找不到标准库（`No module named 'encodings'`）。改成沿用仓库给每个 ctest 注入的 `PALEO_PYTHON`（`cmake/paleo-test-infra.cmake`，本机是 `C:/ProgramData/anaconda3/python.exe`），`PALEO_VDB_SIMULATOR_PYTHON` 仍可覆盖；起不来时把模拟器自己的输出带进失败信息。
- 回环桩：`LoopbackStub`，一台 `QTcpServer` 既当取票代理又当平台，按路径应答并记下票据和次数；`/getTicket` 被拒时回 `{"code":401,"msg":"Credential not found"}`（引擎把这个消息映射成 `Authentication`）。
- 恢复被挪开的源文件后要 `touch`：`mv` 保留旧修改时间，ninja 会以为占位 `.cpp` 编出来的目标文件还是新的。

独立审查（Task 4，规格与质量合并审，只读子代理）：规格通过，两条无害偏差；质量 0 条 Critical、4 条 Important、5 条 Minor，结论“先修再继续”。逐条核实后的修改提交在 `9df731b2`，上面的代码块（含 Task 3 的 `vdbsettings.{h,cpp}` 和 `tst_vdbsettings.cpp`）都已换成这次提交的样子：

- **调用进行中不改连接（Important）。** 引擎每个请求里跑一层嵌套事件循环，同线程的排队回调能插进调用中间。原来的 `applySettings()` 当场销毁正在用的连接——红步实测直接段错误；`setCancelCheck()` 把引擎正在用的回调换掉，调用被取消；调用中再调一次会把会话顶掉。现在改设置、换取消回调都只记下，下一次调用开头（`rebuild()`）才落到连接上；调用进行中再进来一次调用返回 `InvalidInput`。约定写在 `vdbgateway.h` 的类注释里。VdbEngine 眼下不会触发（设置是排在同一条通道上的作业，`pump()` 一次只取一个），但网关是对外的类，头文件原本就写着“下一次调用才重建”，这样改也让代码和注释一致。
- **两条行为缺口没有用例钉住（Important）。** 补了回归守卫：每张票都过期时只重取一次（票 2 张、平台请求 2 次）；提交发出去后连接断开，报 `SubmissionUnknown`，不重发也不重取票。这两条在原代码上本来就通过，是守卫不是修 bug。
- **`entryEnabled` 只在无效配置上测过（Important）。** 补一条：桩的票都不过期，登录后只改 `entryEnabled`，再调用时代码看到的还是第一张票（重建过的话会多取一张）。
- **证书路径的空白两边口径不一（Minor，实为边界 bug）。** 校验把全是空白的下级 CA 当没给，网关却按“有下级 CA”选 `SiteHttps`，引擎建连接时读不到证书文件。改成校验和网关共用 `vdbCertificatePaths()`（`vdbsettings.h`）；`tst_vdbsettings` 补三个空白断言和一个用例。
- **分页丢了总条数（Minor，但规格 §5.3 要求资源表分页）。** 五个分页调用加默认出参 `qint64 *total = nullptr`，原有调用不变；补一条用例。
- `download()` 先过连接校验再 `mkpath`（规格偏差，设置不对时不在盘上留空目录），补一条用例。
- 重试处的注释按实际触发条件改写（规格偏差）：平台 401、还没取过票、本机代理解票被拒，都当会话失效。
- 删掉只写不读的 `pending` 成员。
- 回环桩：过期票数、分页总数、扣住应答（`holdPlatform` + `release()`）、提交即断（`dropSubmissions`）四个开关；新增 `actDuring()`，保证“调用进行中”的动作真的落在调用里面（零延时定时器在嵌套事件循环里触发，桩扣住应答）。
- Windows 上模拟器进程直接 `kill()`（`terminate()` 拦不住控制台里的 Python），契约测试总耗时 4.8 秒降到约 2 秒。
- 核实后不采纳：`toWire(field.type)` 缺失——提交里的代码本来就包了。

写用例时踩到的一处：桩默认让第一张票过期，没先 `authenticate()` 的网关那次“重试”会被首次登录用掉，之后的 401 不再重试。新用例要么先登录，要么把 `expiredTickets` 设成 0。

验证：三个测试一起跑通过；契约测试 14 项以 `--repeat until-fail:5` 连跑五遍通过；Source gates 48 项退出码 0（`--transitive` 要显式给 `--qgis-include vendor/osgeo4w/apps/qgis/include`，只设 `QGIS_PREFIX` 时它找的是 `<prefix>/include/qgis`，本机 OSGeo4W 的头是平铺在 `apps/qgis/include` 下，两个指标不会闸上）。

---

## Task 5: 双通道后台引擎

**Files:**
- Create: `tests/tst_vdbengine.cpp`
- Create: `src/services/vdbengine.h`、`src/services/vdbengine.cpp`
- Modify: `cmake/extra-vdb.cmake`

引擎不连网络也能测：任务可以不理会传进来的网关，只验证调度、取消、线程和回调线程。

- [x] **Step 1: 写失败测试**

<!-- file: tests/tst_vdbengine.cpp -->

```cpp
// tst_vdbengine — VdbEngine：通道内先来后到、交互与传输互不阻塞、取消、回调线程、换设置、停机收尾（PR-B）。
#include "../src/services/vdbengine.h"
#include "../src/services/vdbgateway.h"

#include <QHostAddress>
#include <QTcpServer>
#include <QTest>
#include <QThread>

#include <atomic>
#include <chrono>
#include <functional>
#include <limits>
#include <memory>
#include <thread>

using namespace paleo::vdb;

namespace {
using Clock = std::chrono::steady_clock;

// 在所属线程里等条件成立；条件在回调里置位。
bool waitUntil(const std::function<bool()> &condition, int timeoutMs = 10000) {
  const auto deadline = Clock::now() + std::chrono::milliseconds(timeoutMs);
  while (!condition()) {
    if (Clock::now() > deadline) return false;
    QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    QThread::msleep(1);
  }
  return true;
}

VdbConnectionSettings validSettings() {
  VdbConnectionSettings settings;
  settings.software = QStringLiteral("paleo-vdb-fixture");
  settings.softwareVersion = QStringLiteral("1.0.0");
  settings.baseUrl = QStringLiteral("http://127.0.0.1:1/vdb");
  settings.developmentHttp = true;
  return settings;
}

struct Tally {
  std::atomic_int finished{0};
  std::atomic_int failures{0};
  VdbError last; // 只在引擎所属线程上写（完成回调）
  void count(const VdbError &error) {
    last = error;
    if (error.has()) ++failures;
    ++finished;
  }
};

// 代表“在步骤之间查取消”的作业：查到取消就自己报 Cancelled。
VdbError waitForCancel(std::atomic_bool &started, const VdbJobContext &context) {
  started = true;
  while (!context.cancelled()) QThread::msleep(2);
  return {VdbErrorKind::Cancelled, QStringLiteral("cancelled between steps"), 0};
}

// 只接不应的服务端：请求发进来就一直没有应答，用来把一次网关调用钉在“进行中”。
class BlackHole {
public:
  BlackHole() {
    listening = server.listen(QHostAddress::LocalHost, 0);
    QObject::connect(&server, &QTcpServer::newConnection, &server, [this] {
      // 接下来就攥着（套接字的父亲是 server），不断开也不回。
      while (server.hasPendingConnections()) server.nextPendingConnection();
    });
  }
  bool listening = false;
  quint16 port() const { return server.serverPort(); }

private:
  QTcpServer server;
};

// 把网关当前的连接设置抄出来的作业，配合 Tally 用。
VdbError readSettings(VdbConnectionSettings &seen, VdbGateway &gateway) {
  seen = gateway.settings();
  return VdbError{};
}
} // namespace

class TestVdbEngine : public QObject {
  Q_OBJECT
private slots:
  void runsJobsInOrderPerLane();
  void lanesRunConcurrently();
  void cancelMarksQueuedAndRunning();
  void lateCancelKeepsTheJobsResult();
  void progressIsDeliveredOnOwnerThread();
  void progressCallbackOutlivingItsJob();
  void settingsReachTheGateway();
  void aTakenSettingsRequestIsNotOverwritten();
  void settingsCoalesceBehindARunningJob();
  void queuedJobsAreReportedWhenTheEngineStops();
  void postAfterShutdownAlsoEmitsFinished();
  void cancellationReachesAGatewayCallInFlight();
  void busyIgnoresInternalRequests();
  void callbackMayDestroyTheEngine();
  void destructorStopsLanes();
  void interruptibleWait();
  void jobsPostedRightBeforeShutdownAreReported();
  // 放最后：修复前这两条分别是用已释放的内存和解引用空指针。
  void settingsAreIgnoredAfterShutdown();
  void aRetiredLaneReportsWhenItsJobFinallyEnds();
};

void TestVdbEngine::runsJobsInOrderPerLane() {
  VdbEngine engine;
  QStringList order;
  Tally tally;
  qint64 previous = 0;
  const int total = 4;
  for (int index = 0; index < total; ++index) {
    const auto id = engine.post(VdbLane::Interactive,
        [index, &order](VdbGateway &, const VdbJobContext &) {
          order.append(QString::number(index));
          return VdbError{};
        },
        [&tally](const VdbError &error) { tally.count(error); });
    QVERIFY(id > previous); // 作业号递增，界面拿它对应任务面板里的行
    previous = id;
  }
  QVERIFY2(waitUntil([&] { return tally.finished.load() == total; }), "jobs did not finish");
  QCOMPARE(tally.failures.load(), 0);
  QCOMPARE(order, (QStringList{"0", "1", "2", "3"})); // 括号：花括号里的逗号会被当成宏参数分隔符
  QVERIFY(!engine.busy(VdbLane::Interactive));
}

void TestVdbEngine::lanesRunConcurrently() {
  VdbEngine engine;
  std::atomic_bool interactiveStarted{false};
  Tally transfer, interactive;
  // 先投的作业等后投的作业开工：两条通道要是串在一条线程上，它等的人永远排在自己后面。
  engine.post(VdbLane::Transfer,
      [&interactiveStarted](VdbGateway &, const VdbJobContext &context) {
        const auto deadline = Clock::now() + std::chrono::seconds(5);
        while (!interactiveStarted.load()) {
          if (context.cancelled() || Clock::now() > deadline)
            return VdbError{VdbErrorKind::RemoteFailure, QStringLiteral("lanes are serialized"), 0};
          QThread::msleep(2);
        }
        return VdbError{};
      },
      [&transfer](const VdbError &error) { transfer.count(error); });
  engine.post(VdbLane::Interactive,
      [&interactiveStarted](VdbGateway &, const VdbJobContext &) {
        interactiveStarted = true;
        return VdbError{};
      },
      [&interactive](const VdbError &error) { interactive.count(error); });
  QVERIFY2(waitUntil([&] { return transfer.finished.load() == 1 && interactive.finished.load() == 1; }),
           "lanes did not both finish");
  QCOMPARE(transfer.failures.load(), 0);
  QCOMPARE(interactive.failures.load(), 0);
}

void TestVdbEngine::cancelMarksQueuedAndRunning() {
  VdbEngine engine;
  std::atomic_bool firstStarted{false};
  std::atomic_bool secondRan{false};
  std::atomic_bool thirdStarted{false};
  std::atomic_bool release{false}; // 测试调完 cancelAll 才放第三个作业走
  Tally first, second;
  const auto firstId = engine.post(VdbLane::Transfer,
      [&firstStarted](VdbGateway &, const VdbJobContext &context) { return waitForCancel(firstStarted, context); },
      [&first](const VdbError &error) { first.count(error); });
  engine.post(VdbLane::Transfer,
      [&secondRan](VdbGateway &, const VdbJobContext &) {
        secondRan = true;
        return VdbError{};
      },
      [&second](const VdbError &error) { second.count(error); });
  QVERIFY2(waitUntil([&] { return firstStarted.load(); }), "the first job did not start");
  engine.cancel(firstId); // 只取消这一个：排队中的下一个照常执行
  QVERIFY2(waitUntil([&] { return first.finished.load() == 1; }), "the cancelled job did not report");
  QVERIFY(first.last.kind == VdbErrorKind::Cancelled);
  QVERIFY2(waitUntil([&] { return second.finished.load() == 1; }), "the queued job did not run");
  QVERIFY(second.last.kind == VdbErrorKind::None);
  QVERIFY(secondRan.load());

  engine.post(VdbLane::Transfer,
      [&thirdStarted, &release](VdbGateway &, const VdbJobContext &context) {
        thirdStarted = true;
        while (!release.load()) QThread::msleep(1); // 等测试发话才走，那时取消标志早已设好
        return context.cancelled() ? VdbError{VdbErrorKind::Cancelled, QStringLiteral("cancelled between steps"), 0}
                                   : VdbError{};
      },
      [&first](const VdbError &error) { first.count(error); });
  secondRan = false;
  engine.post(VdbLane::Transfer,
      [&secondRan](VdbGateway &, const VdbJobContext &) {
        secondRan = true;
        return VdbError{};
      },
      [&second](const VdbError &error) { second.count(error); });
  QVERIFY2(waitUntil([&] { return thirdStarted.load(); }), "the third job did not start");
  engine.cancelAll(); // 正在执行的和排队的都取消
  release = true;
  QVERIFY2(waitUntil([&] { return first.finished.load() == 2 && second.finished.load() == 2; }),
           "cancelAll left a job behind");
  QVERIFY(first.last.kind == VdbErrorKind::Cancelled);
  QVERIFY(second.last.kind == VdbErrorKind::Cancelled);
  QVERIFY(!secondRan.load()); // 排队中被取消的作业不执行
  QVERIFY(!engine.busy(VdbLane::Transfer));
}

void TestVdbEngine::lateCancelKeepsTheJobsResult() {
  VdbEngine engine;
  std::atomic_bool started{false};
  Tally tally;
  engine.post(VdbLane::Transfer,
      [&started](VdbGateway &, const VdbJobContext &context) {
        // 平台已经受理了提交，取消是最后才到的：结果必须如实回报，否则调用方会把一次
        // 已经生效的上传记成取消。
        started = true;
        while (!context.cancelled()) QThread::msleep(1);
        return VdbError{};
      },
      [&tally](const VdbError &error) { tally.count(error); });
  QVERIFY2(waitUntil([&] { return started.load(); }), "the job did not start");
  engine.cancelAll();
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the job did not report");
  QCOMPARE(tally.failures.load(), 0);
  QVERIFY(!tally.last.has());
}

void TestVdbEngine::progressIsDeliveredOnOwnerThread() {
  VdbEngine engine;
  QThread *ownerThread = QThread::currentThread();
  std::atomic_int wrong{0};
  std::atomic_int progressSignals{0}, finishedSignals{0};
  qint64 expected = -1; // 进度经排队调用回来，一定晚于这里赋值
  // 直连：槽在发信号的线程里执行，线程断言才分辨得出“从哪个线程发的”。队列连接的话 Qt 会自己
  // 把调用转回所属线程，断言永远成立。
  QVERIFY(QObject::connect(&engine, &VdbEngine::progress, &engine,
      [&wrong, &progressSignals, ownerThread, &expected](qint64 jobId, const QString &text, qint64 done,
                                                         qint64 total) {
        if (QThread::currentThread() != ownerThread || jobId != expected || text != QStringLiteral("half") ||
            done != 1 || total != 2)
          ++wrong;
        ++progressSignals;
      },
      Qt::DirectConnection));
  QVERIFY(QObject::connect(&engine, &VdbEngine::finished, &engine,
      [&wrong, &finishedSignals, ownerThread](qint64, const VdbError &error) {
        if (QThread::currentThread() != ownerThread || error.has()) ++wrong;
        ++finishedSignals;
      },
      Qt::DirectConnection));
  const auto id = engine.post(VdbLane::Transfer,
      [](VdbGateway &, const VdbJobContext &context) {
        context.progress(QStringLiteral("half"), 1, 2);
        return VdbError{};
      },
      [&wrong, ownerThread](const VdbError &error) {
        if (QThread::currentThread() != ownerThread || error.has()) ++wrong;
      });
  expected = id;
  QVERIFY2(waitUntil([&] { return progressSignals.load() == 1 && finishedSignals.load() == 1; }),
           "progress or finished was not delivered");
  QTest::qWait(20); // 完成回调排在 finished 信号之后，同一次投递里就到
  QCOMPARE(wrong.load(), 0);
}

// 作业把进度回调留到返回之后再调（没守“只在作业返回之前有效”的约定）：不能崩，也不能给已经结束的
// 作业号再发进度。
void TestVdbEngine::progressCallbackOutlivingItsJob() {
  std::function<void(const QString &, qint64, qint64)> lateProgress;
  {
    VdbEngine engine;
    std::atomic_int progressSignals{0};
    QObject::connect(&engine, &VdbEngine::progress, &engine,
                     [&progressSignals](qint64, const QString &, qint64, qint64) { ++progressSignals; });
    Tally tally;
    engine.post(VdbLane::Interactive,
        [&lateProgress](VdbGateway &, const VdbJobContext &context) {
          context.progress(QStringLiteral("inside the job"), 1, 2); // 作业返回之前的进度照常送出
          lateProgress = context.progress;
          return VdbError{};
        },
        [&tally](const VdbError &error) { tally.count(error); });
    QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the job did not finish");
    QVERIFY2(waitUntil([&] { return progressSignals.load() == 1; }), "progress inside the job was not delivered");
    lateProgress(QStringLiteral("after the job"), 2, 2); // 作业已经返回：这个作业号不该再有进度
    QTest::qWait(100);
    QCOMPARE(progressSignals.load(), 1);
  } // 引擎销毁：通道线程随之退出，调度器也被删掉
  QTest::qWait(200);
  lateProgress(QStringLiteral("after the engine"), 3, 3); // 只能是空操作
  QTest::qWait(50);
}

void TestVdbEngine::settingsReachTheGateway() {
  VdbEngine engine;
  auto settings = validSettings();
  settings.helperPort = 20000;
  engine.applySettings(settings);
  VdbConnectionSettings seen;
  Tally tally;
  const auto counted = [&tally](const VdbError &error) { tally.count(error); };
  engine.post(VdbLane::Interactive, [&seen](VdbGateway &gateway, const VdbJobContext &) {
    return readSettings(seen, gateway);
  }, counted);
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the settings job did not finish");
  QCOMPARE(seen.helperPort, 20000);
  QCOMPARE(seen.software, settings.software);

  // 连着改两次、通道还没来得及跑：后来的盖掉先来的。
  settings.helperPort = 20001;
  engine.applySettings(settings);
  settings.helperPort = 20002;
  engine.applySettings(settings);
  tally.finished = 0;
  engine.post(VdbLane::Transfer, [&seen](VdbGateway &gateway, const VdbJobContext &) {
    return readSettings(seen, gateway);
  }, counted);
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the second settings job did not finish");
  QCOMPARE(seen.helperPort, 20002);

  // 没填软件身份：作业里拿到的是配置错误，不是崩溃也不是挂起。
  engine.applySettings(VdbConnectionSettings{});
  tally.finished = 0;
  engine.post(VdbLane::Interactive,
              [](VdbGateway &gateway, const VdbJobContext &) { return gateway.authenticate(); }, counted);
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the authenticate job did not finish");
  QVERIFY(tally.last.kind == VdbErrorKind::Configuration);
}

// 设置请求已经被通道取走、它的完成回调却还没回到所属线程：这时再改设置不能写进那个取走就作废的盒子。
void TestVdbEngine::aTakenSettingsRequestIsNotOverwritten() {
  VdbEngine engine;
  auto settings = validSettings();
  settings.helperPort = 20000;
  engine.applySettings(settings);
  std::atomic_bool taken{false}; // 排在设置请求后面的作业跑完，说明通道已经把设置取走
  engine.post(VdbLane::Interactive, [&taken](VdbGateway &, const VdbJobContext &) {
    taken = true;
    return VdbError{};
  });
  // 所属线程这段时间不处理事件：完成回调回不来，槽位还占着。
  const auto deadline = Clock::now() + std::chrono::seconds(5);
  while (!taken.load() && Clock::now() < deadline) QThread::msleep(1);
  QVERIFY(taken.load());
  settings.helperPort = 20001;
  engine.applySettings(settings);
  VdbConnectionSettings seen;
  Tally tally;
  engine.post(VdbLane::Interactive, [&seen](VdbGateway &gateway, const VdbJobContext &) {
    return readSettings(seen, gateway);
  }, [&tally](const VdbError &error) { tally.count(error); });
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the read job did not finish");
  QCOMPARE(seen.helperPort, 20001);
}

// 阻塞作业占着通道时连改两次设置：只留一份、后来的盖掉先来的，后面的作业看到的是最后那份。
void TestVdbEngine::settingsCoalesceBehindARunningJob() {
  VdbEngine engine;
  std::atomic_bool started{false};
  std::atomic_bool release{false};
  Tally blocker, reader;
  engine.post(VdbLane::Interactive, [&started, &release](VdbGateway &, const VdbJobContext &) {
    started = true;
    while (!release.load()) QThread::msleep(1);
    return VdbError{};
  }, [&blocker](const VdbError &error) { blocker.count(error); });
  QVERIFY2(waitUntil([&] { return started.load(); }), "the blocking job did not start");
  auto settings = validSettings();
  settings.helperPort = 20000;
  engine.applySettings(settings);
  settings.helperPort = 20001;
  engine.applySettings(settings);
  VdbConnectionSettings seen;
  engine.post(VdbLane::Interactive, [&seen](VdbGateway &gateway, const VdbJobContext &) {
    return readSettings(seen, gateway);
  }, [&reader](const VdbError &error) { reader.count(error); });
  release = true;
  QVERIFY2(waitUntil([&] { return blocker.finished.load() == 1 && reader.finished.load() == 1; }),
           "the jobs did not finish");
  QCOMPARE(seen.helperPort, 20001);
}

// 停机时还在排队的作业：引擎还活着，它们必须有个交代，busy() 也要回到假。
void TestVdbEngine::queuedJobsAreReportedWhenTheEngineStops() {
  VdbEngine engine;
  std::atomic_bool started{false};
  std::atomic_bool secondRan{false};
  Tally first, second, late;
  engine.post(VdbLane::Interactive,
      [&started](VdbGateway &, const VdbJobContext &) {
        started = true;
        QThread::msleep(300); // 停机的时候它正在跑
        return VdbError{VdbErrorKind::Cancelled, QStringLiteral("cancelled between steps"), 0};
      },
      [&first](const VdbError &error) { first.count(error); });
  engine.post(VdbLane::Interactive,
      [&secondRan](VdbGateway &, const VdbJobContext &) {
        secondRan = true;
        return VdbError{};
      },
      [&second](const VdbError &error) { second.count(error); });
  QVERIFY2(waitUntil([&] { return started.load(); }), "the first job did not start");
  engine.shutdown();
  QVERIFY2(waitUntil([&] { return first.finished.load() == 1 && second.finished.load() == 1; }),
           "a queued job was never reported");
  QVERIFY(first.last.kind == VdbErrorKind::Cancelled);
  QVERIFY(second.last.kind == VdbErrorKind::Cancelled);
  QVERIFY(!secondRan.load());
  QVERIFY(!engine.busy(VdbLane::Interactive));

  engine.post(VdbLane::Interactive, [](VdbGateway &, const VdbJobContext &) { return VdbError{}; },
              [&late](const VdbError &error) { late.count(error); });
  QVERIFY2(waitUntil([&] { return late.finished.load() == 1; }), "post after shutdown was not answered");
  QVERIFY(late.last.kind == VdbErrorKind::Configuration);
}

// 停机之后投递的作业：除了完成回调，finished 信号也要发——只听信号的调用方同样得知道这个作业号的结局。
void TestVdbEngine::postAfterShutdownAlsoEmitsFinished() {
  VdbEngine engine;
  std::atomic_int finishedSignals{0};
  qint64 reportedId = 0;
  VdbError reported;
  QObject::connect(&engine, &VdbEngine::finished, &engine,
                   [&finishedSignals, &reportedId, &reported](qint64 id, const VdbError &error) {
                     ++finishedSignals;
                     reportedId = id;
                     reported = error;
                   });
  engine.shutdown();
  const auto id = engine.post(VdbLane::Interactive, [](VdbGateway &, const VdbJobContext &) { return VdbError{}; });
  QVERIFY2(waitUntil([&] { return finishedSignals.load() == 1; }), "post after shutdown emitted no finished signal");
  QCOMPARE(reportedId, id);
  QVERIFY(reported.kind == VdbErrorKind::Configuration);
}

// 取消要能打断正在进行的那次网关调用，而不是等它自己超时。
void TestVdbEngine::cancellationReachesAGatewayCallInFlight() {
  BlackHole helper;
  QVERIFY2(helper.listening, "could not listen");
  VdbEngine engine;
  auto settings = validSettings();
  settings.helperPort = helper.port();
  settings.inactivityTimeoutMs = 5000; // 没有取消的话，这次取票要等这么久才超时
  engine.applySettings(settings);
  std::atomic_bool entered{false};
  Tally tally;
  engine.post(VdbLane::Interactive,
      [&entered](VdbGateway &gateway, const VdbJobContext &) {
        entered = true;
        return gateway.authenticate(); // 取票请求发出去就卡在服务端
      },
      [&tally](const VdbError &error) { tally.count(error); });
  QVERIFY2(waitUntil([&] { return entered.load(); }), "the job did not start");
  QTest::qWait(100); // 让请求真的发出去
  const auto cancelledAt = Clock::now();
  engine.cancelAll();
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }, 3000), "the gateway call ignored the cancel");
  QVERIFY(tally.last.kind == VdbErrorKind::Cancelled);
  QVERIFY(Clock::now() - cancelledAt < std::chrono::milliseconds(2500));
}

void TestVdbEngine::busyIgnoresInternalRequests() {
  VdbEngine engine;
  engine.applySettings(validSettings());
  QVERIFY(!engine.busy(VdbLane::Interactive));
  QVERIFY(!engine.busy(VdbLane::Transfer));
  Tally tally;
  engine.post(VdbLane::Interactive, [](VdbGateway &, const VdbJobContext &) { return VdbError{}; },
              [&tally](const VdbError &error) { tally.count(error); });
  QVERIFY(engine.busy(VdbLane::Interactive));
  QVERIFY(!engine.busy(VdbLane::Transfer));
  QVERIFY2(waitUntil([&] { return tally.finished.load() == 1; }), "the job did not finish");
  QVERIFY(!engine.busy(VdbLane::Interactive));
}

void TestVdbEngine::callbackMayDestroyTheEngine() {
  std::atomic_int finishedSignals{0};
  auto *engine = new VdbEngine; // 在自己的完成回调里销毁
  QObject::connect(engine, &VdbEngine::finished, engine,
                   [&finishedSignals](qint64, const VdbError &) { ++finishedSignals; });
  engine->post(VdbLane::Interactive, [](VdbGateway &, const VdbJobContext &) { return VdbError{}; },
               [engine](const VdbError &) { delete engine; });
  QVERIFY2(waitUntil([&] { return finishedSignals.load() == 1; }), "the finished signal was not emitted");
  QTest::qWait(100); // 回调里销毁之后，引擎自己不能再回去碰已经释放的成员
}

void TestVdbEngine::destructorStopsLanes() {
  const auto started = Clock::now();
  std::atomic_bool running{false};
  {
    VdbEngine engine;
    engine.post(VdbLane::Transfer, [&running](VdbGateway &, const VdbJobContext &context) {
      running = true;
      while (!context.cancelled()) QThread::msleep(2);
      return VdbError{};
    });
    QVERIFY2(waitUntil([&] { return running.load(); }), "the job did not start"); // 析构时它正在跑
  }
  QVERIFY(Clock::now() - started < std::chrono::seconds(5));
}

void TestVdbEngine::interruptibleWait() {
  const auto started = Clock::now();
  QVERIFY(vdbWaitFor([] { return false; }, 120));
  QVERIFY(Clock::now() - started >= std::chrono::milliseconds(100));

  std::atomic_bool cancel{false};
  std::thread canceller([&cancel] {
    QThread::msleep(30);
    cancel = true;
  });
  const auto waiting = Clock::now();
  const bool interrupted = vdbWaitFor([&cancel] { return cancel.load(); }, 60000); // 30 毫秒后被打断
  const auto waited = Clock::now() - waiting;
  canceller.join(); // 先收线程再断言：断言失败直接返回的话，没 join 的线程会让进程被 terminate
  QVERIFY(!interrupted);
  QVERIFY(waited < std::chrono::seconds(2));

  // 负数和零没有意义：当成立刻等满，不空转也不干等取消。
  const auto atOnce = Clock::now();
  QVERIFY(vdbWaitFor([] { return false; }, -1));
  QVERIFY(vdbWaitFor([] { return false; }, 0));
  QVERIFY(Clock::now() - atOnce < std::chrono::milliseconds(100));

  // 超大的毫秒数：等待内部的算术不能溢出成一个负数、再变成一次睡不到头的 msleep——取消照样打得断它。
  std::atomic_bool hugeCancel{false};
  std::atomic_bool hugeReturned{false}, hugeInterrupted{false};
  std::thread hugeWait([&hugeCancel, &hugeReturned, &hugeInterrupted] {
    hugeInterrupted = !vdbWaitFor([&hugeCancel] { return hugeCancel.load(); }, (std::numeric_limits<int>::max)());
    hugeReturned = true;
  });
  QTest::qWait(50); // 让它真的等进去
  hugeCancel = true;
  const auto cancellingAt = Clock::now();
  while (!hugeReturned.load() && Clock::now() - cancellingAt < std::chrono::seconds(3)) QThread::msleep(5);
  if (!hugeReturned.load()) {
    hugeWait.detach(); // 它还睡在里面：join 会挂住，而带活线程的 std::thread 析构会让进程被 terminate
    QFAIL("vdbWaitFor ignored the cancel for a huge timeout");
  }
  hugeWait.join();
  QVERIFY(hugeInterrupted.load());
}

// 投递之后不等通道线程接到就叫停机：请求也必须有交代。请求进的是带锁的队列，不靠通道线程的事件循环
// 转一手——事件循环退出之前还派不派发一轮，各平台不一样。
void TestVdbEngine::jobsPostedRightBeforeShutdownAreReported() {
  VdbEngine engine;
  std::atomic_bool ran{false};
  std::atomic_int cancelled{0};
  std::atomic_int completed{0};
  const auto job = [&ran](VdbGateway &, const VdbJobContext &) {
    ran = true;
    return VdbError{};
  };
  const auto done = [&cancelled, &completed](const VdbError &error) {
    // 赶上执行的如实报成功，没赶上的按取消回报：两种都可能，就是不能没有下文。
    if (error.kind == VdbErrorKind::Cancelled) ++cancelled;
    else if (!error.has()) ++completed;
  };
  for (int index = 0; index < 4; ++index)
    engine.post(index % 2 == 0 ? VdbLane::Interactive : VdbLane::Transfer, job, done);
  engine.shutdown(); // 所属线程没回过事件循环：通道线程多半还没开始处理这几个请求
  QVERIFY2(waitUntil([&] { return cancelled.load() + completed.load() == 4; }),
           "a request posted right before shutdown was lost");
  QVERIFY(ran.load() == (completed.load() > 0)); // 报成功的必然真跑过
  QVERIFY(!engine.busy(VdbLane::Interactive));
  QVERIFY(!engine.busy(VdbLane::Transfer));
}

void TestVdbEngine::settingsAreIgnoredAfterShutdown() {
  VdbEngine engine;
  engine.shutdown();
  engine.applySettings(validSettings()); // 通道的调度器已经随线程销毁：只记下，不排请求
}

// 停机等不到的那条通道退休之后线程还在跑；引擎还活着：排在后面的作业等不到执行了，通道一退休就按取消
// 回报（不必等前面那个跑完）；正在跑的那个最后跑完时结果照常回报。
void TestVdbEngine::aRetiredLaneReportsWhenItsJobFinallyEnds() {
  auto engine = std::make_unique<VdbEngine>();
  std::atomic_bool started{false};
  std::atomic_bool firstDone{false};
  std::atomic_bool secondRan{false};
  std::atomic_bool reportedBeforeTheFirstEnded{false};
  Tally first, second;
  engine->post(VdbLane::Transfer,
      [&started](VdbGateway &, const VdbJobContext &) {
        started = true;
        QThread::msleep(600); // 不理会取消的长作业
        return VdbError{};
      },
      [&first, &firstDone](const VdbError &error) {
        first.count(error);
        firstDone = true;
      });
  QVERIFY2(waitUntil([&] { return started.load(); }), "the first job did not start");
  engine->post(VdbLane::Transfer,
      [&secondRan](VdbGateway &, const VdbJobContext &) {
        secondRan = true;
        return VdbError{};
      },
      [&second, &firstDone, &reportedBeforeTheFirstEnded](const VdbError &error) {
        reportedBeforeTheFirstEnded = !firstDone.load();
        second.count(error);
      });
  engine->shutdown(1); // 等不到：这条通道退休，线程还在跑
  QVERIFY(engine->busy(VdbLane::Transfer)); // 正在跑的那个还没完
  engine->cancelAll(); // 退休之后这些调用都不能崩
  engine->applySettings(validSettings());
  QVERIFY(!engine->busy(VdbLane::Interactive));
  QVERIFY2(waitUntil([&] { return second.finished.load() == 1; }, 300), "the queued job waited for the running one");
  QVERIFY(second.last.kind == VdbErrorKind::Cancelled);
  QVERIFY(!secondRan.load());
  QVERIFY(reportedBeforeTheFirstEnded.load());
  QVERIFY2(waitUntil([&] { return first.finished.load() == 1; }), "the retired lane never reported");
  QVERIFY(!first.last.has()); // 作业没理会取消，结果如实回报
  QVERIFY(!engine->busy(VdbLane::Transfer));
}

QTEST_GUILESS_MAIN(TestVdbEngine)
#include "tst_vdbengine.moc"
```

`cmake/extra-vdb.cmake`：`target_sources` 加 `src/services/vdbengine.cpp` 和带 `Q_OBJECT` 的 `src/services/vdbengine.h`，文件末尾加：

```cmake
add_paleo_test(tst_vdbengine LIBS paleo_services_vdb)
```

- [x] **Step 2: 构建并确认失败**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbengine
```

预期：编译错误，找不到 `../src/services/vdbengine.h`。

- [x] **Step 3: 实现引擎**

<!-- file: src/services/vdbengine.h -->

```cpp
// 层：数据
#pragma once

#include <QObject>

#include <functional>
#include <memory>
#include <vector>

#include "domain/vdbtypes.h"

namespace paleo::vdb {

class VdbGateway;
struct VdbEngineRequest;

// 交互通道跑浏览、验证连接这类短查询；传输通道跑下载、上传、轮询这类长作业。
// 各是一条线程加一个网关，互不阻塞（设计 §4.4、§14 U2）。
enum class VdbLane { Interactive, Transfer };

// 传给作业的运行环境。两个回调都可以在通道线程上直接调用，但只在作业返回之前有效。
struct VdbJobContext {
  std::function<bool()> cancelled; // 取消后返回 true；作业在步骤之间查它，查到就返回 Cancelled
  std::function<void(const QString &text, qint64 done, qint64 total)> progress;
};

// 在通道线程上等待，期间反复看取消。等满返回 true，被打断返回 false。毫秒数不是正数时当作 0。
bool vdbWaitFor(const std::function<bool()> &cancelled, int milliseconds);

class VdbEngine : public QObject {
  Q_OBJECT
public:
  // 返回空错误表示成功。job 只在通道线程上调用；done 和两个信号只在引擎所属线程上发出。
  // 作业的返回值原样回报：可取消的作业在步骤之间自己查 context.cancelled()；作业返回之后
  // 才到的取消不改写结果（平台已受理的提交必须如实报成功）。
  // 作业运行期间 context.cancelled 同时装在这条通道的网关上，作业里正在进行的网关调用
  // （下载、等应答）也会被取消打断。
  using Job = std::function<VdbError(VdbGateway &, const VdbJobContext &)>;
  using Done = std::function<void(const VdbError &)>;

  explicit VdbEngine(QObject *parent = nullptr);
  ~VdbEngine() override;

  // 改连接设置：每条通道都先于之后的作业拿到最新一份。连续调用时，还没被通道取走的那份被后来的
  // 盖掉。停机之后调用什么都不做。
  void applySettings(const VdbConnectionSettings &settings);
  // 返回作业号，界面用它把进度对到任务面板里的行。
  qint64 post(VdbLane lane, const Job &job, const Done &done = {});
  void cancel(qint64 jobId);
  void cancelAll();
  // 这条通道上有没有还没结束的作业（换设置的内部请求不算）。
  bool busy(VdbLane lane) const;
  // 取消全部作业并等两条通道的线程退出；没轮到的作业按取消回报。只允许在引擎所属线程调用，
  // 析构时会自动调用。
  void shutdown(int timeoutMs = kShutdownTimeoutMs);
  // 默认值留出一个无响应超时（默认 30 秒）的余量；完全不理会取消的作业会让那条通道退休。
  static constexpr int kShutdownTimeoutMs = 35000;

signals:
  void progress(qint64 jobId, const QString &text, qint64 done, qint64 total);
  void finished(qint64 jobId, const VdbError &error);

private:
  friend class Worker; // 通道线程里的调度器要把进度和完成送回这两个私有入口
  class Worker;
  struct Lane;
  struct OwnerLink;
  struct SettingsHandoff;
  struct RequestQueue;
  void track(Lane &state, const std::shared_ptr<VdbEngineRequest> &request, bool front);
  void reportProgress(qint64 jobId, const QString &text, qint64 done, qint64 total);
  void complete(VdbLane lane, const std::shared_ptr<VdbEngineRequest> &request, const VdbError &error);
  static std::vector<std::unique_ptr<Lane>> &retiredLanes();

  std::unique_ptr<Lane> m_lanes[2];
  qint64 m_nextId = 1;
  bool m_stopped = false;
  std::shared_ptr<OwnerLink> m_link; // 通道线程往所属线程送回调用的活口，见 vdbengine.cpp
};

} // namespace paleo::vdb
```

<!-- file: src/services/vdbengine.cpp -->

```cpp
// 层：数据
#include "vdbengine.h"

#include <QDeadlineTimer>
#include <QDebug>
#include <QMetaObject>
#include <QMutex>
#include <QMutexLocker>
#include <QPointer>
#include <QQueue>
#include <QString>
#include <QThread>

#include <algorithm>
#include <atomic>
#include <exception>
#include <mutex>
#include <utility>
#include <vector>

#include "vdbgateway.h"

namespace paleo::vdb {
namespace {
constexpr int kLaneCount = 2;
constexpr int kWaitSliceMs = 20;

const VdbError kCancelled{VdbErrorKind::Cancelled, QStringLiteral("VDB job cancelled"), 0};

// 标记“正在进行”；离开作用域（异常也一样）就复位。
struct Running {
  bool &flag;
  explicit Running(bool &flag) : flag(flag) { flag = true; }
  ~Running() { flag = false; }
  Running(const Running &) = delete;
  Running &operator=(const Running &) = delete;
};
} // namespace

bool vdbWaitFor(const std::function<bool()> &cancelled, int milliseconds) {
  // 负数没有意义，而且 -1 在 Qt 里是“永不超时”：一律当作 0，免得空转。
  const QDeadlineTimer deadline(std::max(milliseconds, 0));
  while (!cancelled()) {
    if (deadline.hasExpired()) return true;
    // 剩余毫秒数是向下取整的：补 1 毫秒，免得差一点点不到期却睡 0 毫秒空转。按 64 位比：先窄化再比的话，
    // 超大的毫秒数加 1 会溢出成负数，再变成一次睡不到头的 msleep。
    const auto slice = std::min<qint64>(kWaitSliceMs, deadline.remainingTime() + 1);
    QThread::msleep(static_cast<unsigned long>(slice));
  }
  return false;
}

struct VdbEngineRequest {
  qint64 id = 0; // 0 = 内部控制请求（设置变更），不对外可见
  VdbEngine::Job job;
  VdbEngine::Done done;
  std::shared_ptr<std::atomic_bool> cancel = std::make_shared<std::atomic_bool>(false);
  bool cancellable = true;
  bool finished = false; // 只在引擎所属线程上读写
};

namespace {
VdbError run(const VdbEngineRequest &request, VdbGateway &gateway, const VdbJobContext &context) {
  if (!request.job) return {VdbErrorKind::InvalidInput, QStringLiteral("VDB job is empty"), 0};
  try {
    return request.job(gateway, context);
  } catch (const std::exception &failure) {
    return {VdbErrorKind::RemoteFailure, QString::fromUtf8(failure.what()), 0};
  } catch (...) {
    return {VdbErrorKind::RemoteFailure, QStringLiteral("Unknown VDB job failure"), 0};
  }
}
} // namespace

// 通道线程往引擎所属线程送回调用的活口。引擎析构的第一件事就是在锁里把自己摘掉；通道线程发
// 事件时拿着同一把锁，所以发的时候引擎一定还在。退休通道的线程可能在引擎销毁之后还在跑。
struct VdbEngine::OwnerLink {
  std::mutex mutex;
  QPointer<VdbEngine> owner;
};

// 换设置的交接盒：所属线程写、通道线程读，一把锁隔开。被取走（take）之后盒子作废——之后再改
// 设置要另排一个请求，否则新值写进一个没人再读的对象里就丢了。
struct VdbEngine::SettingsHandoff {
  std::mutex mutex;
  VdbConnectionSettings value;
  bool taken = false;

  // 写进新值；盒子已经被取走就不写，返回 false。
  bool store(const VdbConnectionSettings &settings) {
    const std::lock_guard<std::mutex> lock(mutex);
    if (taken) return false;
    value = settings;
    return true;
  }
  VdbConnectionSettings take() {
    const std::lock_guard<std::mutex> lock(mutex);
    taken = true;
    return value;
  }
};

// 一条通道的请求队列：所属线程投、通道线程取，一把锁隔开。请求进了这个队列就有了着落——要么被执行，
// 要么在线程退出或通道退休时被清点着按取消回报；不靠通道线程的事件循环把“入队”再转一手（事件循环
// 退出之前还派不派发一轮，各平台不一样）。
struct VdbEngine::RequestQueue {
  // front = 放在队首（换设置的内部请求要先于排在后面的作业生效）。
  void push(const std::shared_ptr<VdbEngineRequest> &request, bool front) {
    const QMutexLocker lock(&mutex);
    if (front) pending.prepend(request);
    else pending.enqueue(request);
  }

  // 取下一个；没有了返回空。
  std::shared_ptr<VdbEngineRequest> pop() {
    const QMutexLocker lock(&mutex);
    if (pending.isEmpty()) return {};
    const auto request = pending.head();
    pending.dequeue();
    return request;
  }

  // 把还没开跑的请求全部取走：之后通道线程不会再见到它们。
  QVector<std::shared_ptr<VdbEngineRequest>> takeAll() {
    const QMutexLocker lock(&mutex);
    QVector<std::shared_ptr<VdbEngineRequest>> taken;
    while (!pending.isEmpty()) taken.append(pending.dequeue());
    return taken;
  }

  QMutex mutex;
  QQueue<std::shared_ptr<VdbEngineRequest>> pending; // 由 mutex 保护
};

// 通道线程里的调度器。没有 Q_OBJECT：所有入口都经 QMetaObject::invokeMethod 传进来。
class VdbEngine::Worker : public QObject {
public:
  Worker(VdbLane lane, const std::shared_ptr<OwnerLink> &link, const std::shared_ptr<RequestQueue> &queue)
      : m_link(link), m_lane(lane), m_queue(queue) {}
  ~Worker() override;

  // 叫醒通道线程来取活。重复叫没有副作用：手头有活的时候，多出来的叫醒等它跑完再轮到。
  void wake() { QMetaObject::invokeMethod(this, [this] { pump(); }, Qt::QueuedConnection); }

  VdbGateway gateway;

private:
  // 把 fn 排到引擎所属线程去执行。fn 拿到的引擎指针在真正执行时才判空（那时引擎可能已经销毁）；
  // 引擎正在销毁就什么都不发。只依赖活口：作业把进度回调留到返回之后再调，也摸不到已经销毁的调度器。
  template <class Fn> static void deliver(const std::shared_ptr<OwnerLink> &link, Fn fn) {
    const std::lock_guard<std::mutex> lock(link->mutex);
    if (!link->owner) return;
    QMetaObject::invokeMethod(link->owner.data(),
                              [owner = QPointer<VdbEngine>(link->owner), fn = std::move(fn)]() mutable {
                                if (owner) fn(owner.data());
                              },
                              Qt::QueuedConnection);
  }

  // 一次只取一个请求，然后回到事件循环：排在前面的取消和设置请求先生效。
  void pump() {
    if (m_running) return;
    const auto request = m_queue->pop();
    if (!request) return;
    const Running running(m_running);
    VdbJobContext context;
    context.cancelled = [request] { return request->cancel->load(); };
    context.progress = [link = m_link, id = request->id](const QString &text, qint64 done, qint64 total) {
      deliver(link, [id, text, done, total](VdbEngine *engine) { engine->reportProgress(id, text, done, total); });
    };
    // 作业里的网关调用也要能被取消打断：作业期间把取消检查装到网关上，作业结束就卸掉。
    gateway.setCancelCheck(context.cancelled);
    VdbError error;
    if (request->cancellable && request->cancel->load()) {
      error = kCancelled; // 排队期间被取消：不执行，直接回报
    } else {
      // 作业的返回值原样回报。取消靠作业自己在步骤之间查到并报出；作业返回之后才到的取消
      // 不改写结果——平台已经受理的提交不能被报成取消。
      error = run(*request, gateway, context);
    }
    gateway.setCancelCheck({});
    deliver(m_link, [lane = m_lane, request, error](VdbEngine *engine) {
      engine->complete(lane, request, error);
    });
    QMetaObject::invokeMethod(this, [this] { pump(); }, Qt::QueuedConnection);
  }

  std::shared_ptr<OwnerLink> m_link;
  VdbLane m_lane;
  std::shared_ptr<RequestQueue> m_queue; // 和所属线程共用，见 RequestQueue
  bool m_running = false; // 只在通道线程上读写
};

VdbEngine::Worker::~Worker() {
  // 线程退出时还没轮到的请求：按取消回报，别让调用方干等、busy() 一直为真。
  for (const auto &request : m_queue->takeAll())
    deliver(m_link, [lane = m_lane, request](VdbEngine *engine) { engine->complete(lane, request, kCancelled); });
}

struct VdbEngine::Lane {
  explicit Lane(VdbLane which) : lane(which) {}
  VdbLane lane;
  QThread thread;
  Worker *worker = nullptr; // 活在 thread 里；线程结束时 deleteLater，之后这里是空
  std::shared_ptr<RequestQueue> queue = std::make_shared<RequestQueue>();
  QVector<std::shared_ptr<VdbEngineRequest>> live; // 所属线程这边持有的请求
  std::shared_ptr<SettingsHandoff> pendingSettings; // 所属线程这边持有的“还没被取走的设置盒”
  bool retired = false; // shutdown 没等到它停下：别再碰它的线程，引擎析构时交给 retiredLanes
};

// shutdown 等不到就退休的通道：线程还在跑，不能析构它。这里故意不回收（进程退出时也不析构）——
// 静态对象析构会连带析构 QThread，线程还没停的话 Qt 直接 fatal。
std::vector<std::unique_ptr<VdbEngine::Lane>> &VdbEngine::retiredLanes() {
  static auto *const sink = new std::vector<std::unique_ptr<Lane>>(); // NOLINT(cppcoreguidelines-owning-memory): 故意泄漏，见上
  return *sink;
}

VdbEngine::VdbEngine(QObject *parent) : QObject(parent) {
  m_link = std::make_shared<OwnerLink>();
  m_link->owner = this;
  for (int index = 0; index < kLaneCount; ++index) {
    auto &state = *(m_lanes[index] = std::make_unique<Lane>(static_cast<VdbLane>(index)));
    state.thread.setObjectName(index == 0 ? QStringLiteral("vdb-interactive") : QStringLiteral("vdb-transfer"));
    state.worker = new Worker(state.lane, m_link, state.queue);
    state.worker->moveToThread(&state.thread);
    connect(&state.thread, &QThread::finished, state.worker, &QObject::deleteLater);
    state.thread.start(QThread::LowPriority);
  }
}

VdbEngine::~VdbEngine() {
  {
    // 先把自己从活口上摘掉：退休通道的线程可能还在跑，之后它发什么都到不了正在销毁的引擎。
    const std::lock_guard<std::mutex> lock(m_link->mutex);
    m_link->owner = nullptr;
  }
  shutdown();
  for (auto &held : m_lanes)
    if (held && held->retired) retiredLanes().push_back(std::move(held));
}

void VdbEngine::track(VdbEngine::Lane &state, const std::shared_ptr<VdbEngineRequest> &request, bool front) {
  state.live.append(request);
  state.queue->push(request, front);
  state.worker->wake();
}

void VdbEngine::applySettings(const VdbConnectionSettings &settings) {
  if (m_stopped) return; // 通道的调度器已经随线程销毁，再排请求就是用已释放的内存
  for (auto &held : m_lanes) {
    auto &state = *held;
    // 每条通道手里最多一个还没被取走的设置盒。请求还没执行：后来的改动写进同一个盒子（盖掉
    // 先来的）。请求已经被通道取走——哪怕它的完成回调还没回到这里——就另开一个盒子、再排一个
    // 请求。判定和写入在盒子内部的锁里完成，两边不会交错。
    if (!state.pendingSettings || !state.pendingSettings->store(settings)) {
      const auto box = std::make_shared<SettingsHandoff>();
      box->store(settings);
      state.pendingSettings = box;
      auto request = std::make_shared<VdbEngineRequest>();
      request->cancellable = false;
      request->job = [box](VdbGateway &gateway, const VdbJobContext &) {
        gateway.applySettings(box->take());
        return VdbError{};
      };
      request->done = [this, lane = state.lane, box](const VdbError &) {
        // 只有槽位还是这个盒子才清空；中途被新盒子顶掉的话不动它。
        auto &slot = m_lanes[int(lane)]->pendingSettings;
        if (slot == box) slot.reset();
      };
      track(state, request, true); // 放在队首：排在后面的作业先拿到新设置
    }
  }
}

qint64 VdbEngine::post(VdbLane lane, const Job &job, const Done &done) {
  auto request = std::make_shared<VdbEngineRequest>();
  request->id = m_nextId++;
  request->job = job;
  request->done = done;
  if (m_stopped) {
    // 通道已经停了：不让调用方干等。和其他收尾走同一个入口，finished 信号和完成回调都有。
    const VdbError error{VdbErrorKind::Configuration, QStringLiteral("VDB engine is stopped"), 0};
    const VdbLane target = lane;
    QMetaObject::invokeMethod(this, [this, target, request, error] { complete(target, request, error); },
                              Qt::QueuedConnection);
    return request->id;
  }
  track(*m_lanes[int(lane)], request, false);
  return request->id;
}

void VdbEngine::cancel(qint64 jobId) {
  for (const auto &held : m_lanes)
    for (const auto &request : held->live)
      if (request->id == jobId && !request->finished && request->cancellable) request->cancel->store(true);
}

void VdbEngine::cancelAll() {
  for (const auto &held : m_lanes)
    for (const auto &request : held->live)
      if (!request->finished && request->cancellable) request->cancel->store(true);
}

bool VdbEngine::busy(VdbLane lane) const {
  const auto &live = m_lanes[int(lane)]->live;
  return std::any_of(live.cbegin(), live.cend(),
                     [](const auto &request) { return request->id > 0 && !request->finished; });
}

void VdbEngine::reportProgress(qint64 jobId, const QString &text, qint64 done, qint64 total) {
  // 作业已经结束了才到的进度不往外发：这个作业号在调用方那里已经收尾。
  bool live = false;
  for (const auto &held : m_lanes)
    if (held)
      for (const auto &request : held->live)
        if (request->id == jobId && !request->finished) live = true;
  if (!live) return;
  emit progress(jobId, text, done, total);
}

void VdbEngine::complete(VdbLane lane, const std::shared_ptr<VdbEngineRequest> &request, const VdbError &error) {
  if (request->finished) return; // 同一个请求只回报一次
  request->finished = true;
  m_lanes[int(lane)]->live.removeOne(request);
  // 回调里可能反过来销毁引擎：先发信号，再确认自己还活着才调用回调。
  const QPointer<VdbEngine> alive(this);
  if (request->id > 0) emit finished(request->id, error);
  if (alive && request->done) request->done(error);
}

void VdbEngine::shutdown(int timeoutMs) {
  m_stopped = true;
  cancelAll();
  for (auto &held : m_lanes) {
    auto &state = *held;
    if (state.retired || !state.thread.isRunning()) continue;
    state.thread.quit();
    if (state.thread.wait(timeoutMs)) {
      state.worker = nullptr; // 线程结束时已经 deleteLater，别留悬空指针
      continue;
    }
    qWarning() << "VdbEngine: lane" << state.thread.objectName() << "did not stop within" << timeoutMs << "ms";
    state.retired = true;
    // 它排着的请求等不到执行了：现在就按取消回报，不让它们陪着一个不理会取消的作业干等。正在跑的那个
    // 等它自己结束时照常回报。经队列取，不碰通道线程里的调度器（线程随时可能收尾把它删掉）。
    for (const auto &request : state.queue->takeAll())
      QMetaObject::invokeMethod(this, [this, lane = state.lane, request] { complete(lane, request, kCancelled); },
                                Qt::QueuedConnection);
  }
}

} // namespace paleo::vdb
```

- [x] **Step 4: 构建并确认通过**

```bash
cmake --build /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build --target tst_vdbengine
ctest --test-dir /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange/build -R "^tst_vdbengine$" --output-on-failure --repeat until-fail:5
```

预期：八个用例全部通过，连跑五遍没有偶发失败。`lanesRunConcurrently` 超时说明交互和传输被串到了一条线程上；`cancelMarksQueuedAndRunning` 挂住说明取消没有回到事件循环（`pump` 里没有一次只取一个请求）；`lateCancelKeepsTheJobsResult` 失败说明 `pump` 在作业返回之后又按取消标志改写了结果（PR-A 质量审查指出的上传隐患：平台已受理的提交会被记成取消）。

- [x] **Step 5: 提交**

```bash
cd /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange
python tools/check_module_sources.py && python tools/check_test_modules.py
git add cmake/extra-vdb.cmake src/services/vdbengine.h src/services/vdbengine.cpp tests/tst_vdbengine.cpp cmake/module-sources.json tests/test-modules.json
git commit -m "feat(services): VDB 双通道后台引擎，任务在通道线程执行、回调回所属线程"
```

执行记录（2026-12-11）：提交 `96d013b5`（原 `1d142dde`，提交说明改正后重写），`tst_vdbengine` 以 `--repeat until-fail:5` 连跑五遍，每遍 10 passed / 0 failed（八个用例加 init/cleanup，610 毫秒）。六个闸门全部退出码 0。相对计划的订正，上面的代码块都已换成实际提交的样子：

- `retiredLanes()` 的容器由 `QVector` 换成 `std::vector`：`QVector` 的元素要能拷贝，装不下 `std::unique_ptr<Lane>`（`qarraydataops.h` 里实例化到拷贝构造，`C2280`）。头文件相应去掉 `<QVector>`、加 `<vector>`。
- 进度 lambda 捕获 `request`（`[this, request]`），否则每个任务的进度文本都是空串。这一处和 `friend class Worker;` 在 Task 4 之后已经先订正过。
- 测试里的 `QCOMPARE(order, QStringList{"0", "1", "2", "3"})` 给花括号加括号：花括号里的逗号被当成宏参数分隔符（`C3329`）。
- `vdbengine.h` 显式 `#include <QObject>`；include 路径用 `"domain/vdbtypes.h"`，与子库的 PUBLIC include 目录一致。
- 红步的写法同 Task 1 Step 4：CMake 生成期要求 `target_sources` 列出的文件存在，所以 `vdbengine.cpp` 先落一个只有层标记行的占位文件、头文件先不落，红是 `C1083`（找不到 `vdbengine.h`）；写实现时再换上真文件并 `touch`。
- 提交说明带了上面几条订正和验证命令（计划里只有一行标题）。

独立审查（Task 5，规格与质量合并审，只读子代理，限 12 次调用）：规格不通过，质量 1 条 Critical、6 条 Important、5 条 Minor，结论“先修再继续”。逐条核实全部属实，修改提交在 `745a9bc9`，上面的代码块（`vdbengine.{h,cpp}`、`tst_vdbengine.cpp`）都已换成这次提交的样子：

- **换设置的交接有竞态，会丢更新（Critical）。** 原来设置请求先排队、值后写，而且只靠完成回调清槽位。通道已经把设置取走、完成回调还没回到所属线程时再改设置，新值写进一个没人再读的对象，这次改动就丢了；写入和读取也没有同步。红步确定性复现（改成 20001 后网关里还是 20000）。改成带锁的交接盒 `SettingsHandoff`：`store()` 在锁里判定“已被取走”，取走之后再改就另开一个盒子、再排一个请求。
- **`shutdown()` 之后再 `applySettings()`** 用的是已随线程销毁的调度器（未定义行为，本机不崩）。加 `m_stopped` 守卫，线程停下后把 `worker` 指针置空。
- **退休的通道留下空指针。** 原来把退休通道从 `m_lanes` 挪走，之后 `busy()`、`cancel()`、`cancelAll()`、`applySettings()` 和晚到的完成回调都解引用空指针（红步访问冲突 `0xC0000005`）。改成通道留在 `m_lanes` 里、标 `retired`，再次 `shutdown()` 跳过它，析构时才交给退休池。
- **取消检查没有装到网关上。** 注释说“网关在数据块之间和等待应答时查取消”，但引擎从没调 `setCancelCheck`，作业里正在进行的网关调用要等它自己超时。作业期间把 `context.cancelled` 装到网关上，作业结束卸掉。
- **停机时排队的作业没人回报**（审查意见）。本机一次实测里，Windows 的事件循环在 `quit()` 之后还会再派发一轮，所以原来也回报了；加上调度器析构里清点队列之后不再依赖这一点。
- **两条用例测不出问题。** `lanesRunConcurrently` 原来先投的作业只置标志就返回，两条通道串成一条线程也能过；改成先投的作业等后投的作业开工。`progressIsDeliveredOnOwnerThread` 原来用自动连接，信号从哪个线程发出 Qt 都会把槽转回所属线程，断言永不失败；改用直连，并在 `finished` 信号和完成回调里也断言线程。两条都做了变异验证：故意把两条通道串成一条、故意让进度信号从通道线程发出，恰好这两条变红。
- `vdbWaitFor` 的负数毫秒：`-1` 在 Qt 里是“永不超时”，会空转到被取消（红步挂到 300 秒超时）。非正数一律当作 0。
- 通道线程往所属线程送回调改经带锁的活口 `OwnerLink`：引擎析构的第一件事是在锁里摘掉自己，退休通道的线程不会对着正在销毁的引擎发事件。
- 退休池故意不回收：静态对象析构会连带析构 `QThread`，线程没停时 Qt 直接 fatal。
- `m_running` 的复位改成 RAII；`vdbengine.h` 里 `track` 的参数名和定义对齐（clang-tidy 门禁 `readability-inconsistent-declaration-parameter-name`）。
- 用例 8 项 → 16 项；用例细节四条：排队被取消的作业断言“没执行”，`cancelAll` 那段改成测试发话才放行，析构那条等作业真跑起来，先 join 线程再断言。

clang-tidy 门禁本任务原计划里没有单列，是 Task 6 才补跑的：第一次红（上面 `track` 那一条），修后 3 个 TU 通过。命令见 BUILDING.md 的 clang-tidy 门禁一行；本机要显式给 `--clang-tidy C:/Qt/Tools/QtCreator/bin/clang/bin/clang-tidy.exe`，并在驱动的环境里跑。

修改复核（Task 4、Task 5 两处修改，独立只读子代理）加自查：16 条旧意见关闭 15 条，E5（停机时排队的作业无人回报）只关了一半；没有新的 Critical，1 条 Important、4 条 Minor。自查在复核回来之前独立发现了同一个 Important，并多找到一处。修改提交在 `6d483430`，上面 Task 5 的三个代码块和 Task 4 的 `tst_vdbgateway_contract.cpp` 都已换成这次提交的样子。每条都先写了红步：

- **投递之后紧接着停机，请求会丢（Important，E5 的另一半）。** 请求原来靠一个排队事件才进通道线程的队列；停机时事件循环没派发它，请求既不在队列里（线程退出时的清点看不到它）也没人回报，`done` 不来、`busy()` 一直为真。上一轮记录里“本机 Windows 事件循环在 `quit()` 之后还会再派发一轮”只在那一种时序下成立：引擎刚建好、通道线程还没进事件循环就停机，本机三次全红。改成带锁的共享队列 `RequestQueue`（所属线程投、通道线程取），请求进了队列就有着落。
- **退休通道里排队的作业要等前面那个跑完**（自查）。通道一退休就把还排着的请求取走、立刻按取消回报；经队列取，不碰通道线程里的调度器（线程随时可能收尾把它删掉）。
- **`vdbWaitFor` 把剩余毫秒数先窄化成 `int` 再加 1。** 毫秒数给到 `INT_MAX` 时溢出成负数，再变成一次睡不到头的 `msleep`，取消打不断（红步确定性复现）。改成按 64 位比。
- **进度回调捕获调度器的裸指针**，作业把回调留到返回之后再调会摸到已销毁的对象；而且作业结束后还照发进度（红步复现）。改成只依赖活口，已经结束的作业号不再发进度。
- **停机之后投递只调 `done`、不发 `finished`**（红步复现）。改成和其他收尾走同一个入口；`complete()` 保证同一个请求只回报一次。
- 契约测试里的零延时定时器补了作用域对象：调用出错提前返回时，定时器不会等调用方的栈帧没了之后还触发。
- 用例 16 项 → 19 项：退休通道那条加了排在后面的作业并断言它先于前面那个作业回报；新增“投递之后立刻停机，请求也有交代”“超大毫秒数的等待打得断”“进度回调比作业活得久”“停机后投递也发 `finished`”。

验证：三个 VDB 测试一起 `--repeat until-fail:5` 通过（引擎测试 19 项）；clang-tidy 门禁 3 个 TU 通过；Source gates 48 项退出码 0。

---

## Task 6: 全量闸门、合入前流程、开 PR

**Files:** 无新文件

- [x] **Step 1: 三个测试一起跑**

```bash
cd /c/Users/wangj.KEVIN/projects/paleo_wt_swarm/vdb-exchange
ctest --test-dir build -R "^tst_vdb(settings|engine|gateway_contract)$" --output-on-failure
```

预期：三个测试全部通过，包括 `tst_vdbgateway_contract` 里的模拟器用例（设计 §D6 的本机模拟器验收）。模拟器子模块没检出时这个用例明确失败并写出补齐命令（设计 §9：不静默跳过）。失败则先看是 Python 没起来、就绪文件没写出，还是网关报错，把原文记进 PR 描述的“未覆盖项”。

- [x] **Step 2: 源码闸门**

按 `.github/workflows/ci.yml` 的 Source gates 步逐条跑。本 PR 会碰到的：

```bash
python tools/check_layering.py --strict
python tools/check_module_sources.py --check
python tools/check_test_modules.py --check
python tools/check_file_budget.py --strict
python tools/check_ui_size.py
python tools/check_docs_drift.py
```

预期：全部退出码 0。`--transitive` 四指标要 `QGIS_PREFIX`，按 CMakeLists.txt 该测试上方注释的命令跑。

- [x] **Step 3: rebase 后重跑**

```bash
git fetch origin
git rebase origin/master
```

rebase 后重跑 Step 1 和 Step 2（#863）。有冲突停下来解决，解决后把两个清单文件再生成一次。

- [x] **Step 4: 推送并开 PR**

```bash
git push -u origin codex/vdb-exchange-base
```

PR 标题：`feat(services): VDB 接入底座——设置、引擎网关、双通道后台引擎`。描述按 `.github/pull_request_template.md`，Gate「构建组件归属」写明：

- 新源进 `paleo_services_vdb`（数据层子库），`paleo_services` PUBLIC 链它。
- 三个测试链 `paleo_services_vdb`：只依赖 domain 和 Qt6::Core，不牵连 UI。`Paleo::vdb_exchange` 是 `paleo_services_vdb` 的 PRIVATE 依赖。
- `vendor/Data_service` 指针前进到 `codex/crosswell-links-v1` 合入 `main` 之后的提交。

「本地验证」表如实填：三个测试的通过/跳过情况、闸门逐项结果、没覆盖的项（例如模拟器用例在本机被跳过）。PR 由用户合并，不自行合并。

执行记录（2026-12-13，Task 6；#31 合入、指针重做、整条栈两轮 rebase 之后）：

- Step 3 的 rebase 见 Task 0 的补正：两轮，最后一轮的基点是 `origin/master` `ab04a2b0`；冲突在两个自动生成的清单和两份翻译目录上。
- 整树默认构建：第一轮在整条栈的顶 `97d14262` 上做过（2876 步，退出码 0）；第二轮 rebase 之后在整条栈的顶 `4ee05068` 上又做了一遍（1710 步，退出码 0）。
- Step 1、Step 2 在本分支自己的顶 `6d483430` 上另做了一遍（叠在上面的两个 PR 的文件不在）：定向构建 325 步，退出码 0（第一次跑到 133/325 时 ninja 被外力中止——日志里没有错误行，约 70 秒后主机上别的会话重启了它们的构建，推断是那边的清理——重跑续完）；三个测试 41 项全过（设置 6、引擎 21、网关契约 14，含对本机模拟器的收发），无跳过；Source gates 52 条命令 0 失败；清单闸门 796；`paleo.exe` 无头启动退出码 0，注册表零差异。
- 本 PR 的三个测试在整条栈的顶 `4ee05068` 上也各跑了一遍（PR-C、PR-D 改过 `vdbgateway`、`vdbsettings` 和这两个测试文件）：7 / 21 / 22，全过，无跳过（设置、契约两个测试被加了用例）。
- `paleo_data_include_whitelist` 只有 `src/services/vdbgateway.cpp`；`tools/paleo-data-include-baseline.txt` 与 `origin/master` 相比没有改动。
- Step 4：已推送 `codex/vdb-exchange-base`（`6d483430`），PR https://github.com/WindWang2/paleo_workstation/pull/1244（base `master`）。

---

## 合并记录（2026-12-14）

- PR [#1244](https://github.com/WindWang2/paleo_workstation/pull/1244)「VDB 接入底座——设置、引擎网关、双通道后台引擎」按 squash 合入 master：`07563150`（父提交 `c0a4490a`）。合并后核对：`origin/master` 的树（`ea02cef6`）与验证过的分支顶 `e7e2f7d7` 的树相同。
- 合入前的验证（`e7e2f7d7`，基点 `c0a4490a`）：定向构建 `paleo`、`paleo_selfcheck` 加三个测试 76 步，退出码 0；`tst_vdbsettings` 6 项、`tst_vdbgateway_contract` 14 项（含对本机模拟器的完整收发）、`tst_vdbengine` 21 项全过；Source gates 52 条全部退出码 0（清单 802）；`paleo.exe` 无头启动退出码 0、应用设置 0 处不同。细节在 PR 描述的「验证」一节。
- 合入前 master 在验证期间前进了四次（`2149b772` → `18282f69` → `71f8197e` → `9bef7ce2` → `c0a4490a`），每个基点都重新 rebase 并重跑上面这一组，结果相同。
- 执行记录里引用的分支提交号（`f8d354fb`、`17b8d557` 等）是 rebase 之前的提交，合入后分支已删除，它们只留在本机的 `refs/backup/vdb-stack-20261213/` 里。内容以 master 上的 `07563150` 为准。
- rebase 时跟着 master 处理过两处，都没有留成本分支的提交：master 的 #1251 把 `tests/tst_document_sources_hy.cpp` 挪进 `tests/workflow/` 时没有同步 `tools/qskip-reason-baseline.txt`（干净的 master 上 `check_qskip_reasons.py --strict` 就是红的），本分支补过一行改名的提交，后来 master 自己用 #1265 改了基线条目，这一行在 rebase 时丢掉；翻译目录的冲突用脚本按「两边各自的增删」合并，并核对过合并后的条目多重集合等于「本分支 + master − 共同基底」。
- 仍然开着、不随合并消失的：Data_service 在 #967 的许可清单里是 `blocked-no-license`，`package_portable.py --verify` 默认拒绝出包（内部验证带 `PALEO_ALLOW_UNLICENSED=1`）；模拟器仓库没有 LICENSE；HTTPS 两条信任路径没有端到端用例。

## 交付核对

- [x] `vendor/Data_service` 指针指向含 `Paleo::vdb_exchange` 的提交，Data_service 的 `codex/crosswell-links-v1` 已推送。
- [x] `tst_vdbsettings`、`tst_vdbengine` 全过；`tst_vdbgateway_contract` 在设了模拟器目录的机器上全过。
- [x] `check_layering.py --strict` 退出码 0；`paleo_data_include_whitelist` 只有 `src/services/vdbgateway.cpp`；`tools/paleo-data-include-baseline.txt` 没动。
- [x] 向用户报告：模拟器用例的实际结果，以及模拟器仓库没有 LICENSE 文件这件事（见文末第 1 条）。

---

## 与设计文档的差异（需用户知悉）

1. **模拟器子模块需要用户知情后再加。** 设计 §4.7 定了把模拟器钉成子模块 `vendor/vdb-simulator`（`607aa91`），本计划照此执行。但核实发现模拟器仓库 `changyanyanchang/VDB-simulator` 里没有 LICENSE 文件。子模块只是一个指针，Paleo 仓库不复制它的代码，但递归检出的人会拿到一份。加指针之前请用户确认；如果不想在仓库里引用它，改成只留环境变量 `PALEO_VDB_SIMULATOR_DIR` 的变体即可，测试代码不用动，代价是 CI 上这个用例不跑。
2. **信任模式映射。** `developmentHttp` 为真 → 引擎 `DevelopmentHttp`（Paleo 侧再收紧到回环地址）；为假且没有下级 CA → `DevelopmentHttps`（只认自签根证书）；有下级 CA → `SiteHttps`。这条映射是按引擎构造函数的校验逻辑读出来的，HTTPS 两条路径一期没有模拟器覆盖，留给 TODOS.md 的现场联调项。
3. **PR-B 不含组装根。** 引擎在界面上没有消费者之前，装配函数没有可验证的行为。`installVdbEngine` 和主窗的 `attachVdbExchange` 挪到 PR-C 一起做。
4. **错误文案。** 服务层只给错误类别和英文原文；给用户看的本地化文案在界面层按类别取（PR-C 的 `vdberrortext`）。设计文档没有区分这两层。
5. **网关的形状与设计 §4.3 的示意有两处不同。** 一是失败不抛 `VdbError` 异常，而是每个调用返回 `VdbError`（空类别表示成功）：语义相同，省掉“作业结束时把异常转成结果值”这一步。二是 `requestDownload` 没有坐标系参数——引擎本身就没有（设计 §15 已记）。其余方法一一对应，名字略有出入：`VdbConnectionSettings` 对 `ConnectionSettings`，`upload` / `download` 对 `uploadFile` / `downloadFile`，静态的 `decode` / `encode` 对 `decodeJsonFile` / `writeJsonFile`（后两个在 PR-C 里加）。
6. **Data_service 在 #967 的许可清单里是 `blocked-no-license`，便携包默认打不出来。** master 的 #967 给 `vendor/licenses/components.json` 加了发布闸：`tools/check_release_licenses.py` 把没有上游 LICENSE 的组件判为阻断，`package_portable.py --verify` 遇到阻断组件就拒绝出包。第一轮 rebase 之后在整条栈的顶上实测：不带豁免就被拒。现在处于这个状态的有三个：`data-service`、`sbm`、`mamcl`，在 master 上就是同样的状态，不是本 PR 带进来的（master 的包同样会被拒，这是按清单推的，没有在 master 上实际打包验证）；本 PR 做的只是指针前进时把清单、`NOTICE.md`、检查器里记着的提交号同步到 `6913167d`（见 Task 0 的补正）。内部验证用的便携包带 `PALEO_ALLOW_UNLICENSED=1` 出，只用于内部验证，不代表可以对外发版。对外发版之前需要用户裁决：给 Data_service 上游补 LICENSE，或者换一种分发方式。模拟器子模块 `vendor/vdb-simulator` 只给测试用、不进产物，不在这份清单里；它没有 LICENSE 的事仍见第 1 条。
