# VDB 交换引擎抽取（Data_service，PR-A）实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 把 VDB 协议引擎（取票与证书固定、上传下载、离线字段目录、JSON/LAS/SEG-Y 编解码）以静态库 `Paleo::vdb_exchange` 的形式落到 Data_service `main`，文件与 `feature/vdb-data-exchange` 分支逐字节一致，并补上 Paleo 接入所需的三处引擎能力。

**Architecture:** 先在分支补三处改动（可配置代理端口、取消谓词、标准编解码档案）并跑分支自带的 VDB 测试，再从 `origin/main` 开抽取分支，把同一批文件原样搬过去，对既有文件只做向后兼容的新增。Paleo 的网关只链接 `Paleo::vdb_exchange`，不接触分支其余部分（对象库、任务库、代理进程）。

**Tech Stack:** C++20 / Qt6（Core、Network、Sql、Test）/ CMake ≥3.24 + Ninja / MSVC 2022 / ctest。

设计依据：`docs/superpowers/specs/2026-12-10-vdb-exchange-panel-design.md` §4.2、§14 U1。

---

## 预备知识（执行者必读）

**仓库与分支**

- 仓库：`https://github.com/changyanyanchang/Data_service.git`。它有自己的 `AGENTS.md`：C++20、`src/parsers` 不得引入 SQL 或界面、构建并行度不超过 8、不提交构建产物和机器相关路径。
- 三个提交的关系（2026-12-10 核实）：
  - 远端 `main` = `6efdd25`。
  - 分支 `feature/vdb-data-exchange` = `66ccd60`，基于 `23e058f`，共 9 个提交、167 个文件、约 2 万行新增。整体合进 `main` 有 9 个文件冲突，所以只抽取引擎。
  - Paleo 现在钉住的 `7d39f4c` = 远端 `codex/crosswell-links-v1` 的头 = `main` 之上的 1 个提交（只动 4 个文件：`interpretation.h`、`paleo_stratigraphy/core.h`、`interpretation_store.cpp`、`stratigraphy/core/interpretation.cpp`），与抽取内容不重叠。

**引擎边界（已逐文件核实）**

抽取件依赖分支对 4 个既有文件的增量，不只是设计文档里写的 `model.h` 和 `parser.h`：

| 既有文件 | 分支增量 | 抽取时的处理 |
|---|---|---|
| `include/paleo_data/model.h` | +50 / −4（`WellHeaderDetails`、`SurveyPoint` 扩展字段、`TimeDepthPoint::verticalDepth`、`SeismicInterpretation*`、`FaciesEvidence`、`WellInfo::uwi/headerDetails`） | 原样带上（补丁可干净应用到 `main`，已验证） |
| `include/paleo_data/parser.h` | +1（`ParsedFile::seismicInterpretations`） | 原样带上 |
| `src/parsers/parser.cpp` | +8（`detail::parseVdbSegy`） | 原样带上（已验证） |
| `src/parsers/text_parser.cpp` | `parseLas` 增加 `requireVdbLas2` 严格模式、新增 `detail::parseVdbLas2`；另有 `canonicalWellName` 的行为变更 | 只带前两项。不带 `canonicalWellName` 的变更和它用到的 `wellToken` 第二个参数：那会改变所有调用方的井名规范化结果，与引擎无关 |

`vdb/peer_trust.cpp` 必须带上：`Transport::Impl::receive` 在 HTTPS 下调用其中的 `installPeerValidation`，不带会链接失败。`vdb/test_agent_factory.h` 与 `vdb/transport_test_fixture.h` 也原样带上，因为两个引擎测试包含它们。

**编解码器的硬规则**（Paleo 适配器必须遵守，写在 `src/parsers/vdb_codec.cpp` 里）

- 字段键必须在该数据集的标准字段表里，否则 `VdbUnknownField`。
- `double` 字段的小数位不得超过字段表声明的位数（`Longitude` 6 位、`MD` 2 位等），否则 `VdbFieldPrecision`。
- `VDB_3.STRATA_LEVEL` 只接受 界、系、统、组、段、亚段，其他值报 `VdbFieldEnum`。
- 日期字段要求档案给出 `datePattern`，否则 `VdbDateFormatUnconfirmed`。
- 模拟器下发的四个 JSON 数据集（VDB_1/3/4/16）都是“每资源一个记录数组”，标准档案按 `RecordArray`。VDB_5（测井）三个方向都是 LAS，没有 JSON 档案。

**路径约定**

- 工作副本：`C:\Users\wangj.KEVIN\projects\Data_service`（新克隆；不用 Paleo 的子模块，不动 Paleo 主 checkout）。
- 构建目录一律在克隆之外：`Data_service-build`（分支）、`Data_service-build-main`（main 基线）、`Data_service-build-extraction`（抽取分支），都在 `C:\Users\wangj.KEVIN\projects\` 下。
- 环境脚本：`C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd`。从任何目录调用都传绝对路径。
- 文中 `<!-- file: 路径 -->` 标记的代码块是该文件的完整内容；没有标记的代码块是替换或追加片段。
- 同宿主重构建锁：别的会话可能在构建。重构建前用 `<Paleo 主仓>/.git/paleo-parallel-20261128-j/heavy-build.sh vdb <日志路径> <命令…>` 包一层，它会等外来重进程结束再开工（README 在同目录）。

---

## 文件结构

**第一步（分支 `feature/vdb-data-exchange`）**

| 文件 | 动作 | 职责 |
|---|---|---|
| `include/paleo_data/vdb_transport.h` | 修改 | `TransportSettings::helperPort`、`TransportFailure::Cancelled`、`CancelCheck`、`Transport::setCancelCheck` |
| `vdb/transport_p.h` | 修改 | `Impl` 构造函数改吃两项、增加 `cancelled` 成员 |
| `vdb/transport.cpp` | 修改 | 代理端口取自设置；接收与上传循环里轮询取消 |
| `vdb/transport_tests.cpp` | 修改 | 新增 `helperPortSetting()`、`cancellation()` 两个用例 |
| `vdb/exchange.cpp` | 修改 | Task 2b：`submit()` 在途被取消按结果未知回报 |
| `vdb/transport_test_fixture.h` | 修改 | Task 2b：夹具支持不应答 |
| `include/paleo_data/vdb_codec.h` | 修改 | 声明 `vdbStandardCodecProfile` |
| `src/parsers/vdb_standard_profile.cpp` | 新建 | 标准编解码档案函数 |
| `tests/vdb_standard_profile_tests.cpp` | 新建 | 档案形状、往返、必填与精度 |
| `CMakeLists.txt` | 修改 | 测试清单加一项 |

**第二步（分支 `codex/vdb-engine-extraction`，自 `origin/main`）**

| 文件 | 动作 | 职责 |
|---|---|---|
| 20 个文件（Task 6 有清单） | 从分支原样复制 | 引擎本体与测试 |
| `model.h`、`parser.h`、`parser.cpp`、`text_parser.cpp` | 增量 | 编解码依赖的类型与函数 |
| `vdb/CMakeLists.txt` | 重写 | 只编引擎 4 个源文件和两个契约测试，产出 `Paleo::vdb_exchange` |
| `CMakeLists.txt` | 修改 | `PDS_BUILD_VDB` 开关、`add_subdirectory(vdb)`、测试清单 |
| `README.md` | 修改 | 组件说明 |

---

## Task 0: 工作副本、环境脚本、分支基线

**Files:** 无仓库文件（环境）

- [ ] **Step 1: 克隆并切到 VDB 分支**

```bash
git clone https://github.com/changyanyanchang/Data_service.git /c/Users/wangj.KEVIN/projects/Data_service
cd /c/Users/wangj.KEVIN/projects/Data_service
git config core.autocrlf false
git switch feature/vdb-data-exchange
git log --oneline -1
```

预期：最后一行以 `66ccd60` 开头。`autocrlf false` 让工作区保持 LF，后面的补丁和逐字节比对才成立。

- [ ] **Step 2: 写环境脚本**

<!-- file: C:/Users/wangj.KEVIN/projects/Data_service-tools/dsenv.cmd -->

```bat
@echo off
rem dsenv.cmd - standalone Data_service build environment on this host.
rem Usage: dsenv.cmd <src> <build> configure
rem        dsenv.cmd <src> <build> build [target ...]
rem        dsenv.cmd <src> <build> test <ctest-regex>
rem DS_JOBS overrides the build parallelism (default 4; use 1 or 2 while other sessions build).
setlocal
call "C:\Program Files\Microsoft Visual Studio\2022\Community\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 exit /b 97
set "CMAKE_BIN=C:\Qt\Tools\CMake_64\bin"
set "NINJA=C:\Program Files\Microsoft Visual Studio\2022\Community\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
set "PREFIX=C:\Users\wangj.KEVIN\projects\paleo_workstation\vendor\osgeo4w"
set "SRC=%~1"
set "BLD=%~2"
set "JOBS=4"
if defined DS_JOBS set "JOBS=%DS_JOBS%"
shift
shift
set "VERB=%~1"
shift
set "PATH=%PREFIX%\apps\qt6\bin;%PREFIX%\bin;%PATH%"
set "QT_PLUGIN_PATH=%PREFIX%\apps\qt6\plugins"
if /i "%VERB%"=="configure" goto configure
if /i "%VERB%"=="build" goto build
if /i "%VERB%"=="test" goto test
echo Usage: dsenv.cmd ^<src^> ^<build^> configure^^^|build [targets]^^^|test ^<regex^>
exit /b 2
:configure
"%CMAKE_BIN%\cmake.exe" -S "%SRC%" -B "%BLD%" -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_MAKE_PROGRAM=%NINJA%" -DPDS_BUILD_VDB=ON -DPDS_BUILD_TESTS=ON -DPDS_BUILD_DEMO=OFF -DPDS_BUILD_TOOLS=OFF -DPDS_BUILD_EXAMPLES=OFF "-DPALEO_DEPENDENCY_PREFIX=%PREFIX%"
exit /b %ERRORLEVEL%
:build
if "%~1"=="" (
  "%CMAKE_BIN%\cmake.exe" --build "%BLD%" --parallel %JOBS%
) else (
  "%CMAKE_BIN%\cmake.exe" --build "%BLD%" --parallel %JOBS% --target %1 %2 %3 %4 %5 %6 %7 %8
)
exit /b %ERRORLEVEL%
:test
set "QT_QPA_PLATFORM=offscreen"
"%CMAKE_BIN%\ctest.exe" --test-dir "%BLD%" -R "%~1" --output-on-failure
exit /b %ERRORLEVEL%
```

`PREFIX` 是 Paleo 仓库里受控的 OSGeo4W 前缀（含 Qt6 与 zlib）。换机器只改这一行。构建并行度默认 4：本机同宿主重构建锁的约定是“构建最高 -j4”，别的会话可能同时在构建 Paleo。别的会话不停、锁一直排不上时（2026-12-10 夜实测等了 80 分钟，而那两个会话并不使用这把 mkdir 锁），按 AGENTS.md 的硬约束“-j8 以内”降并行继续：`DS_JOBS=1`（或 2）加 `PALEO_LOCK_IGNORE_FOREIGN=1`——仍然持锁执行，只是不再等外来重进程。

- [ ] **Step 3: 配置并全量构建分支**

```bat
mkdir C:\Users\wangj.KEVIN\projects\Data_service-tools
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build configure
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build build
```

预期：配置输出 `Configuring done`，没有 FATAL_ERROR；构建正常结束。2026-12-10 已在本机用同样的配置参数做过“只配置不构建”的探测：编译器 MSVC 19.38，Python 3.13，`vdb_exchange`、`vdb_transport_tests`、`vdb_tls_tests`、`vdb_codec_tests`、`vdb_field_catalog_tests` 等目标都已生成。

- [ ] **Step 4: 记录分支基线**

```bat
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build test vdb_ > C:\Users\wangj.KEVIN\projects\Data_service-tools\baseline-branch-vdb.txt 2>&1
findstr /C:"Test  #" /C:"tests passed" /C:"tests failed" C:\Users\wangj.KEVIN\projects\Data_service-tools\baseline-branch-vdb.txt
```

预期：得到“未改动分支上 `vdb_` 全部测试”的通过/失败清单。把失败的测试名记下来，后面只要求不新增失败。`vdb_tls_contract` 没有 openssl 时按 `SKIP_RETURN_CODE 77` 跳过，属正常。

---

## Task 1: 代理端口写进连接设置（分支）

**Files:**
- Modify: `vdb/transport_tests.cpp`（加用例）
- Modify: `include/paleo_data/vdb_transport.h`
- Modify: `vdb/transport_p.h`
- Modify: `vdb/transport.cpp`

- [ ] **Step 1: 写失败测试**

在 `vdb/transport_tests.cpp` 的 `lookupContracts()` 之后加入：

```cpp
static void helperPortSetting() {
    Fixture f,helper;
    auto settings=f.settings();
    settings.helperPort=helper.port();       // the public constructor must honour the setting, not the base URL port
    Transport transport(settings);
    helper.login(QString::fromStdString(f.base()));
    transport.authenticate();      // must reach the helper fixture's ephemeral port
    f.expect("GET","/basic/sourceList",success(QJsonArray{}));
    demand(transport.sources().empty(),"Request did not reach the fixture platform");
    demand(transport.settings().helperPort==int(helper.port()),"Effective helper port not reported");
    auto invalid=settings;
    for (int port : {0,-1,65536,70000}) {
        invalid.helperPort=port;
        fails(TransportFailure::InvalidArgument,[&]{(void)Transport(invalid);});
    }
    invalid.helperPort=65535;(void)Transport(invalid);   // the upper bound is inclusive; construction does no I/O
    helper.verify();
    f.verify();
}
```

（2026-12-11 实施后的定稿，相对初稿有三处勘误。其一，初稿的 `Transport(invalid);` 是 most vexing parse，在 lambda 体里同样被解析成声明 `Transport invalid;`（MSVC C2512“没有合适的默认构造函数”），必须加 `(void)` 变成表达式语句。其二，质量审查指出取票夹具与平台是同一个 `Fixture`，端口相同，分不清“端口来自设置”还是“来自 URL”，所以改用第二个 `Fixture` 当取票夹具；平台夹具不再应答 `/getTicket`，因此不能再用 `f.login()` 排队一个不会到来的请求。其三，补上下界：`0`、`-1`、`65536`、`70000` 在构造时报 `InvalidArgument`，`65535` 可构造，`settings()` 回报生效端口。改动后做过一次变异验证：把取票 URL 的端口改成取自基地址，`vdb_transport_contract` 失败；还原后四个用到 `Transport` 的测试全过。）

把 `main()` 里的调用行改成：

```cpp
    try {ordinary();multipart();sessions();lookupContracts();helperPortSetting();return 0;}
```

- [ ] **Step 2: 构建并确认失败**

```bat
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build build vdb_transport_tests
```

预期：编译错误，`'TransportSettings'` 没有 `helperPort` 成员。

- [ ] **Step 3: 实现**

`include/paleo_data/vdb_transport.h` 的 `TransportSettings`，在 `intermediateCaFile` 之后加一行：

```cpp
    int helperPort = 9876; // Loopback ticket helper (V2.7 4.1); 9876 is the installed default.
```

（初稿写的是“V2.7 4.2”。按 `docs/vdb-exchange-contract.md`，本机取票接口在 V2.7 §4.1，§4.2 标停用，2026-12-11 改正。）

`vdb/transport_p.h`：`Impl` 的构造函数声明去掉第三个参数：

```cpp
    Impl(TransportSettings, std::optional<MultipartProfile>);
```

`vdb/transport.cpp`：把 `Transport::Impl::Impl` 的定义整体替换为：

```cpp
Transport::Impl::Impl(TransportSettings value, std::optional<MultipartProfile> profile)
    : settings(std::move(value)), multipart(std::move(profile)), base(checkedBase(settings.expectedBaseUrl)),
      helper(QStringLiteral("http://127.0.0.1:%1/getTicket").arg(settings.helperPort)),
      decryptHelper(helper.resolved(QUrl(QStringLiteral("/decryptTicket")))) {
    require(QCoreApplication::instance(),"Transport requires a running Qt application");
    require(!settings.software.empty() && !settings.softwareVersion.empty(),"Missing registered software identity");
    require(settings.helperPort > 0 && settings.helperPort <= 65535,"Invalid helper port");
    require(settings.inactivityTimeoutMs > 0 && settings.maxControlBytes > 0 && settings.maxDownloadBytes > 0,
            "Invalid transport budget");
    network.setProxy(QNetworkProxy::NoProxy);
    if ((settings.trust == TrustMode::DevelopmentHttp) != (base.scheme() == "http"))
        throw TransportError(Failure::Configuration,"VDB protocol differs from the configured trust mode");
    if (base.scheme() == "https") {
        if (!QSslSocket::supportsSsl()) throw TransportError(Failure::Configuration,"TLS backend unavailable");
        auto root = loadCertificate(settings.trustAnchorFile);
        if (!root.isSelfSigned()) throw TransportError(Failure::Configuration,"VDB trust anchor must be self-signed");
        tls = QSslConfiguration::defaultConfiguration();
        tls.setCaCertificates({root});
        tls.setPeerVerifyMode(QSslSocket::VerifyPeer);
        if (settings.trust == TrustMode::SiteHttps) {
            const auto issuer = loadCertificate(settings.intermediateCaFile);
            if (issuer.isSelfSigned() || issuer == root)
                throw TransportError(Failure::Configuration,"Site intermediate is not a trust anchor");
            intermediate = issuer;
        }
    }
    if (multipart) {
        require(!multipart->contractReference.empty(),"Missing deployment multipart contract reference");
        constexpr qint64 decimal = 4000000000LL, binary = 4294967296LL;
        const auto n = multipart->firstMultipartByte;
        require(n == decimal || n == decimal+1 || n == binary || n == binary+1,"Unknown 4 GB threshold");
    }
}
```

把两个 `Transport::Transport` 的定义整体替换为：

```cpp
namespace {
TransportSettings withHelperPort(TransportSettings settings, unsigned short port) {
    settings.helperPort = port;
    return settings;
}
}
Transport::Transport(TransportSettings settings, std::optional<MultipartProfile> multipart)
    : impl_(std::make_unique<Impl>(std::move(settings), std::move(multipart))) {}
Transport::Transport(TransportSettings settings, std::optional<MultipartProfile> multipart, unsigned short helperPort)
    : Transport(withHelperPort(std::move(settings), helperPort), std::move(multipart)) {}
```

私有的换端口构造函数保留：分支上的代理进程和另外四个测试还在用它。公开构造函数现在按设置里的端口连代理。把它上方那行注释（原为 `// Local fixture can substitute its ephemeral loopback port without changing the public API.`）改成：

```cpp
    // Test and simulator fixtures override TransportSettings::helperPort.
```

已知边界（设计文档第 15 节）：分支的 IPC（`vdb/workstation/ipc.cpp`）不带 `helperPort`，`vdb/sync.cpp` 的设置比对也不含它，所以分支自己的工作站代理仍用默认端口。Paleo 在进程内直接构造 `Transport`，不经过那条 IPC，本计划不改它。

- [ ] **Step 4: 构建并确认通过**

```bat
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build build vdb_transport_tests
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build test "^vdb_transport_contract$"
```

预期：`100% tests passed, 0 tests failed out of 1`。

- [ ] **Step 5: 提交**

```bash
git add include/paleo_data/vdb_transport.h vdb/transport_p.h vdb/transport.cpp vdb/transport_tests.cpp
git commit -m "feat(vdb): read the ticket helper port from TransportSettings"
```

---

## Task 2: 取消谓词（分支）

**Files:**
- Modify: `vdb/transport_tests.cpp`
- Modify: `include/paleo_data/vdb_transport.h`
- Modify: `vdb/transport_p.h`
- Modify: `vdb/transport.cpp`

- [ ] **Step 1: 写失败测试**

在 `vdb/transport_tests.cpp` 的 `helperPortSetting()` 之后加入：

```cpp
static void cancellation() {
    Fixture f;
    auto settings=f.settings();settings.helperPort=f.port();
    Transport transport(settings);
    f.login();transport.authenticate();
    QTemporaryDir tmp;demand(tmp.isValid(),"Test directory failed");
    const auto path=tmp.filePath("cancelled");
    const auto reply=response("{\"MD\":1}","Content-Disposition: attachment; filename=\"a.json\"\r\n");
    transport.setCancelCheck([]{return true;});
    f.expect("GET","/exchange/downloadFile/file",reply);
    fails(TransportFailure::Cancelled,[&]{transport.download("file",path.toStdString());});
    demand(!QFileInfo::exists(path),"Cancelled download published a file");
    transport.setCancelCheck({});
    f.expect("GET","/exchange/downloadFile/file",reply);
    demand(transport.download("file",path.toStdString()).bytes==QByteArray("{\"MD\":1}").size(),
           "Download after clearing the check failed");
    f.verify();
}
```

把 `main()` 的调用行改成：

```cpp
    try {ordinary();multipart();sessions();lookupContracts();helperPortSetting();cancellation();return 0;}
```

- [ ] **Step 2: 构建并确认失败**

```bat
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build build vdb_transport_tests
```

预期：编译错误，`TransportFailure` 没有 `Cancelled`、`Transport` 没有 `setCancelCheck`。

- [ ] **Step 3: 改头文件和私有头**

`include/paleo_data/vdb_transport.h`，四处改动。

顶部 include 列表加一行 `<functional>`：

```cpp
#include <cstdint>
#include <functional>
#include <memory>
```

`TransportFailure` 末尾加一个枚举值（加在最后，不动既有取值的顺序）：

```cpp
enum class TransportFailure {
    InvalidArgument, Authentication, Permission, Configuration, Contract, Network,
    RemoteFailure, LocalFile, Limit, SubmissionUnknown, Cancelled
};
```

`TransportError` 类定义之后、`struct MetadataField` 之前加：

```cpp
// Polled between received blocks and while waiting for a response. Returning true aborts the
// request in flight with TransportFailure::Cancelled; a download never publishes partial bytes.
using CancelCheck = std::function<bool()>;
```

类 `Transport` 的 `public` 区，`void clearSession();` 之后加：

```cpp
    void setCancelCheck(CancelCheck cancelled);
```

`vdb/transport_p.h`，`Impl` 里 `multipart` 成员之后加：

```cpp
    CancelCheck cancelled; // Polled while a request is in flight; see Transport::setCancelCheck.
```

- [ ] **Step 4: 改 `transport.cpp`**

`transport.cpp` 里 `using namespace wire;` 之后有一个匿名命名空间，`checkedBase` 是它的第一个函数。把常量加在这个命名空间的开头、`checkedBase` 之前。改完这三行是：

```cpp
namespace {
constexpr int kCancelPollIntervalMs = 100; // Cancellation poll while a request is in flight.
QUrl checkedBase(const std::string& raw) {
```

`namespace {` 这一行是原有的，不要动。少了它，后面所有 `Transport::…` 的定义都会报“Transport 不是类或命名空间”（2026-12-10 回放时漏掉过这一行，编译器就是这样报的）。

把 `QByteArray Transport::Impl::receive(...)` 整个函数替换为：

```cpp
QByteArray Transport::Impl::receive(QNetworkReply* raw, QIODevice* output, DownloadReceipt* receipt) {
    std::unique_ptr<QNetworkReply> reply(raw);
    constexpr qsizetype block = 64*1024;
    reply->setReadBufferSize(4*block);
    QByteArray body;
    QCryptographicHash hash(QCryptographicHash::Sha256);
    qint64 size = 0;
    const auto limit = output ? settings.maxDownloadBytes : settings.maxControlBytes;
    std::optional<Failure> localFailure;
    bool checkedLength=false;
    auto checkBudget=[&]{
        if(checkedLength || !reply->hasRawHeader("Content-Length") || localFailure)return;
        bool ok=false;const auto bytes=reply->rawHeader("Content-Length").toLongLong(&ok);
        checkedLength=true;
        if(!ok || bytes<0)localFailure=Failure::Contract;
        else if(bytes>limit)localFailure=Failure::Limit;
        else if(auto* file=qobject_cast<QFile*>(output)){
            QStorageInfo volume(QFileInfo(file->fileName()).absolutePath());
            if(volume.isValid() && volume.isReady() && volume.bytesAvailable()>=0 && bytes>volume.bytesAvailable())
                localFailure=Failure::LocalFile;
        }
        if(localFailure)reply->abort();
    };
    auto drain = [&] {
        checkBudget();
        while (reply->bytesAvailable()>0 && !localFailure) {
            if (cancelled && cancelled()) { localFailure = Failure::Cancelled;reply->abort();break; }
            const auto bytes = reply->read(block);
            if (bytes.isEmpty()) break;
            if (bytes.size()>limit-size) localFailure = Failure::Limit;
            else if (output && output->write(bytes)!=bytes.size()) localFailure=Failure::LocalFile;
            if (localFailure) { reply->abort(); break; }
            size+=bytes.size();
            if (output) hash.addData(bytes);
            else body+=bytes;
        }
    };
    QEventLoop loop;
    QTimer idle;
    idle.setSingleShot(true);
    idle.setInterval(settings.inactivityTimeoutMs);
    QObject::connect(&idle,&QTimer::timeout,&loop,[&]{ reply->abort(); });
    // Cancellation is also polled while no block arrives, so a stalled or uploading request
    // stops without waiting for the inactivity timeout.
    QTimer cancelPoll;
    QObject::connect(&cancelPoll,&QTimer::timeout,&loop,[&]{
        if (!localFailure && cancelled && cancelled()) { localFailure = Failure::Cancelled;reply->abort(); }
    });
    QObject::connect(reply.get(),&QNetworkReply::metaDataChanged,&loop,checkBudget);
    QObject::connect(reply.get(),&QNetworkReply::readyRead,&loop,[&]{idle.start();drain();});
    QObject::connect(reply.get(),&QNetworkReply::uploadProgress,&loop,[&](qint64,qint64){idle.start();});
    QObject::connect(reply.get(),&QNetworkReply::finished,&loop,&QEventLoop::quit);
    if (reply->url().scheme()=="https")
        installPeerValidation(*reply,tls.caCertificates().front(),intermediate,settings.trust);
    cancelPoll.start(kCancelPollIntervalMs);
    if (!reply->isFinished()) { idle.start();loop.exec(QEventLoop::ExcludeUserInputEvents); }
    drain();
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (localFailure == Failure::Cancelled) throw TransportError(Failure::Cancelled,"VDB request cancelled",status);
    if (localFailure) throw TransportError(*localFailure,"VDB response exceeds budget or local write failed",status);
    if (status == 401) { clear(); throw TransportError(Failure::Authentication,"VDB authentication expired",status); }
    if (status == 403) throw TransportError(Failure::Permission,"VDB operation not permitted",status);
    if (reply->error()==QNetworkReply::SslHandshakeFailedError || reply->property("vdbTrustFailed").toBool())
        throw TransportError(Failure::Configuration,"VDB TLS identity or certificate chain validation failed",status);
    if (status>=300 && status<400) throw TransportError(Failure::Configuration,"VDB redirects are not permitted",status);
    if (reply->error()!=QNetworkReply::NoError || status!=200)
        throw TransportError(Failure::Network,"VDB request did not complete successfully",status);
    bool lengthOk=false;
    const auto declared = reply->rawHeader("Content-Length").toLongLong(&lengthOk);
    if (reply->hasRawHeader("Content-Length") && (!lengthOk || declared!=size))
        throw TransportError(Failure::Contract,"VDB response length mismatch",status);
    const auto mime = reply->rawHeader("Content-Type").toLower().split(';').front().trimmed();
    if (output) {
        const auto disposition = reply->rawHeader("Content-Disposition");
        check(!disposition.trimmed().isEmpty(),"VDB file response lacks Content-Disposition");
        check(mime!="text/html" && mime!="application/xhtml+xml","VDB returned an HTML page");
        receipt->bytes=size;
        receipt->sha256=hash.result().toHex().toStdString();
        receipt->contentDisposition=disposition.toStdString();
    } else if (reply->url()!=helper && reply->url()!=decryptHelper) {
        check(mime=="application/json","VDB control response must be application/json");
    }
    return body;
}
```

相对原函数只多了四样：`drain` 循环开头的取消判断、`cancelPoll` 定时器及其启动、取消后的专门报错、其余逐字不变。

在 `void Transport::clearSession() { impl_->clear(); }` 之后加：

```cpp
void Transport::setCancelCheck(CancelCheck cancelled) { impl_->cancelled = std::move(cancelled); }
```

- [ ] **Step 5: 构建并确认通过**

```bat
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build build
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build test "^vdb_(transport|send|receive|workstation)_"
```

Task 0 已做过全量构建，这里是增量构建。预期：四个用到 `Transport` 的测试二进制全部通过（`vdb_transport_contract` 里 6 个用例函数都跑完）。

- [ ] **Step 6: 提交**

```bash
git add include/paleo_data/vdb_transport.h vdb/transport_p.h vdb/transport.cpp vdb/transport_tests.cpp
    git commit -m "feat(vdb): let the caller cancel a request between data blocks"
```

---

## Task 2b: 提交在途被取消的语义与轮询路径的测试（分支，质量审查后补）

**Files:**
- Modify: `vdb/exchange.cpp`
- Modify: `vdb/transport_test_fixture.h`
- Modify: `vdb/transport_tests.cpp`
- Modify: `include/paleo_data/vdb_transport.h`

Task 2 的质量审查指出两件事。两者都要在 Task 6 抽取之前落到分支上：这四个文件都在逐字节复制的清单里，抽取之后再改就会破坏“零差异”。

1. `submit()` 只把 `Contract`、`Network`、`Limit` 映射成 `SubmissionUnknown`。提交请求在途时被取消，平台可能已经受理；回报成普通的 `Cancelled`，Paleo 就会把它当成“什么都没发生”而允许重试。
2. 100 ms 轮询路径没有测试。夹具总是立即应答，取消总是在 `drain()` 里被发现；“等应答时取消”是 Paleo 关闭工程时的真实场景。

- [ ] **Step 1: 夹具支持不应答**

`vdb/transport_test_fixture.h`：

```cpp
struct Exchange { QByteArray verb, target, response; Check check; bool stall=false; };
```

`handle()` 里 `if(e.check)e.check(r);` 与 `socket->write(e.response);` 之间加一行 `if(e.stall)return;`（请求被消费，连接保持打开）。`expect(...)` 之后加：

```cpp
    void stall(QByteArray verb,QByteArray path) {
        expected_.push_back({verb,(path=="/getTicket" || path=="/decryptTicket")?path:"/vdb/prefix"+path,{}, {},true});
    }
```

- [ ] **Step 2: 写测试**

`vdb/transport_tests.cpp` 在 `#include "transport_test_fixture.h"` 之后加 `#include <QElapsedTimer>`。`cancellation()` 里，`"Download after clearing the check failed");` 与 `f.verify();` 之间加：

```cpp
    // While no block arrives only the poll timer can stop the request: long before the inactivity timeout.
    transport.setCancelCheck([]{return true;});
    f.stall("GET","/basic/sourceList");
    QElapsedTimer clock;clock.start();
    fails(TransportFailure::Cancelled,[&]{transport.sources();});
    demand(clock.elapsed()<settings.inactivityTimeoutMs,"Cancellation waited for the inactivity timeout");
    transport.setCancelCheck({});
    // A cancel that lands while the submission POST is in flight leaves the outcome unknown.
    UploadResource item;item.bo="a";item.bot="well";item.resourceId="local";item.resourceName="freeze";
    item.typeId="type";item.fileIds={"in-file","aux"};item.metadata={{"unit","","","\"m\""}};
    f.expect("GET","/resource/modelResources?upload=true",success(datasets()));
    f.expect("POST","/exchange/saveResourceList",success(QJsonArray{"out-log"}),[&](const Request&){
        transport.setCancelCheck([]{return true;});});
    fails(TransportFailure::SubmissionUnknown,[&]{transport.submit({item});});
    transport.setCancelCheck({});
```

构建并运行 `vdb_transport_tests`，预期失败，失败文案是 `VDB request cancelled`（提交场景拿到的是普通的 `Cancelled`）。

两个场景之间的 `transport.setCancelCheck({});` 不能省：轮询场景装的是恒为真的谓词，而 `submit()` 先在 `try` 块之外发数据集查询请求，不清掉的话被取消的是那次查询，测不到提交在途的语义。提交场景的谓词是在平台收到 POST 之后的夹具回调里才装上的（2026-12-11 实施时由逐字回放发现的）。

- [ ] **Step 3: 实现**

`vdb/exchange.cpp` 的 `submit()`：

```cpp
    } catch (const TransportError& e) {
        // A cancel that lands while the POST is in flight leaves the outcome unknown as well.
        if (e.kind()==TransportFailure::Contract || e.kind()==TransportFailure::Network || e.kind()==TransportFailure::Limit ||
            e.kind()==TransportFailure::Cancelled)
            throw TransportError(TransportFailure::SubmissionUnknown,"Submission outcome unknown; reconcile before retry",e.httpStatus());
        throw;
    }
```

`include/paleo_data/vdb_transport.h`，`using CancelCheck` 上方的注释换成四行：

```cpp
// Polled between received blocks and while waiting for a response. Returning true aborts the
// request in flight with TransportFailure::Cancelled; a download never publishes partial bytes.
// The check runs on the transport's thread, inside the request's event loop: keep it cheap, and
// do not throw or call back into the Transport from it.
```

同一个头文件的 `submit()` 声明上方加一行（质量复审提出：这条规则是 Paleo 上传一侧依赖的契约，头文件要写明）：

```cpp
    // Throws SubmissionUnknown when the POST fails or is cancelled after it was sent: the platform may have accepted it.
```

- [ ] **Step 4: 构建并确认通过**

增量构建后跑四个用到 `Transport` 的测试，预期 `100% tests passed, 0 tests failed out of 4`。

- [ ] **Step 5: 提交**

```bash
git add vdb/exchange.cpp vdb/transport_test_fixture.h vdb/transport_tests.cpp include/paleo_data/vdb_transport.h
git commit -m "fix(vdb): an in-flight cancelled submission is an unknown outcome; test the cancel poll"
```

分支-only 的已知边界（不在本计划改，记入设计文档第 15 节）：`vdb/sync.cpp` 的 `failureCode()` 没有 `Cancelled` 分支（落到默认值“协议不符”），`vdb/workstation/client.cpp` 拒绝 `SubmissionUnknown` 之后的错误码。它们只影响分支自己的工作站代理；目前没有任何生产代码安装取消谓词，等第一次在 `WorkstationSync` 上安装时再一起改。

---

## Task 3: 标准编解码档案（分支）

**Files:**
- Create: `tests/vdb_standard_profile_tests.cpp`
- Modify: `CMakeLists.txt`（测试清单）
- Modify: `include/paleo_data/vdb_codec.h`
- Create: `src/parsers/vdb_standard_profile.cpp`

- [ ] **Step 1: 写失败测试**

<!-- file: tests/vdb_standard_profile_tests.cpp -->

```cpp
#include "paleo_data/vdb_codec.h"

#include <QFile>
#include <QLocale>
#include <QString>
#include <QTemporaryDir>
#include <algorithm>
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace paleo::data;
namespace {
void demand(bool value,const std::string& message) { if (!value) throw std::runtime_error(message); }

std::string number(double value) {
    return QString::number(value,'g',QLocale::FloatingPointShortest).toStdString();
}

// QFile, not std::ifstream: the narrow-path open fails below a non-ASCII user profile on Windows.
std::string fileText(const QString& path) {
    QFile file(path);
    demand(file.open(QIODevice::ReadOnly),"Standard JSON file unreadable");
    return file.readAll().toStdString();
}

const VdbStandardField& standard(const char* dataset,const char* code) {
    const auto* field = vdbStandardFieldByCode(*vdbDatasetByCode(dataset),code);
    demand(field != nullptr,std::string("Catalogue lacks ") + code);
    return *field;
}

VdbProperty property(const char* dataset,const char* code,const std::string& token) {
    return VdbProperty{standard(dataset,code).projectRow,code,token};
}

// Wellbore_Name is required by the catalogue (A01 row 37), so no trajectory row omits it.
VdbRecord survey(const char* well,double md,double incl,double azim) {
    return VdbRecord{{property("VDB_4","Well_Name","\"" + std::string(well) + "\""),
                      property("VDB_4","Wellbore_Name","\"MAIN\""),property("VDB_4","MD",number(md)),
                      property("VDB_4","INCL",number(incl)),property("VDB_4","AZIM",number(azim))}};
}

VdbRecord timeDepth(double md,double twt,double tvdss) {
    return VdbRecord{{property("VDB_16","Well_Name","\"A-1\""),property("VDB_16","MD",number(md)),
                      property("VDB_16","TWT",number(twt)),property("VDB_16","TVDSS",number(tvdss))}};
}

// A well header with one date: Well_Name is completed to Wellbore_Name, Longitude and Latitude are required.
std::vector<VdbRecord> header(const char* spudDate) {
    return {VdbRecord{{property("VDB_1","Well_Name","\"A-1\""),property("VDB_1","Longitude","121.25"),
                       property("VDB_1","Latitude","34"),
                       property("VDB_1","Spud_Date",std::string("\"") + spudDate + "\"")}}};
}

// Describes the first difference between two record lists, or returns an empty string.
std::string recordDifference(const std::vector<VdbRecord>& left,const std::vector<VdbRecord>& right) {
    if (left.size() != right.size())
        return "record count " + std::to_string(left.size()) + " vs " + std::to_string(right.size());
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (left[i].properties.size() != right[i].properties.size())
            return "property count in record " + std::to_string(i) + ": " + std::to_string(left[i].properties.size()) +
                   " vs " + std::to_string(right[i].properties.size());
        for (std::size_t p = 0; p < left[i].properties.size(); ++p) {
            const auto& a = left[i].properties[p];
            const auto& b = right[i].properties[p];
            if (a.projectRow != b.projectRow || a.wireCode != b.wireCode || a.valueJson != b.valueJson)
                return "record " + std::to_string(i) + " property " + std::to_string(p) + ": row " +
                       std::to_string(a.projectRow) + " " + a.wireCode + "=" + a.valueJson + " vs row " +
                       std::to_string(b.projectRow) + " " + b.wireCode + "=" + b.valueJson;
        }
    }
    return {};
}

// Every member a standard profile sets or must clear, as one comparable string.
std::string profileKey(const VdbCodecProfile& p) {
    return p.typeCode + "|" + std::to_string(int(p.layout)) + "|" + p.arrayMember + "|" + p.layoutEvidence + "|" +
           p.datePattern + "|" + std::to_string(p.maxRecords) + "|" + std::to_string(p.maxJsonBytes) + "|" +
           std::to_string(p.maxLasBytes) + "|" + std::to_string(p.requiredWireCodes.size()) + "|" +
           p.boundLasWellName + "|" + p.offsetReference + "|" + p.offsetReferenceEvidence;
}

// Writes the records with the dataset's standard profile and reads them back unchanged.
void roundTrips(const char* typeCode,const std::vector<VdbRecord>& records,const char* expectedBytes) {
    VdbCodecProfile profile;
    demand(vdbStandardCodecProfile(typeCode,profile),std::string("No standard profile for ") + typeCode);
    QTemporaryDir dir;
    demand(dir.isValid(),"Temporary directory unavailable");
    const std::string path = dir.filePath(QStringLiteral("records.json")).toStdString();
    std::string error;
    // Each call gets its own statement: MSVC builds the message argument before it runs the call
    // to its left, so one expression would print the error text from before the call.
    const bool saved = writeVdbJsonFile(profile,records,path,error);
    demand(saved,std::string(typeCode) + ": standard profile write failed: " + error);
    const QString file = QString::fromStdString(path);
    if (expectedBytes) demand(fileText(file) == expectedBytes,std::string(typeCode) + ": unexpected JSON: " + fileText(file));
    VdbDecodedFile decoded;
    const bool loaded = decodeVdbFile(profile,VdbFileFormat::Json,path,decoded,error);
    demand(loaded,std::string(typeCode) + ": standard profile read failed: " + error);
    const auto difference = recordDifference(records,decoded.records);
    demand(difference.empty(),std::string(typeCode) + ": round trip changed the records: " + difference);
}

void standardProfiles() {
    VdbCodecProfile profile;
    // Nothing of the old profile may survive into the standard one.
    profile.typeCode = "stale";
    profile.layout = VdbJsonLayout::NamedRecordArray;
    profile.arrayMember = "stale";
    profile.layoutEvidence = "stale";
    profile.datePattern = "yyyy/MM/dd";
    profile.maxRecords = 7;
    profile.maxJsonBytes = 7;
    profile.maxLasBytes = 7;
    profile.requiredWireCodes = {"stale"};
    profile.boundLasWellName = "stale";
    profile.offsetReference = "stale";
    profile.offsetReferenceEvidence = "stale";
    for (const char* code : {"VDB_1","VDB_3","VDB_4","VDB_16"}) {
        demand(vdbStandardCodecProfile(code,profile),std::string("No standard JSON profile for ") + code);
        demand(profile.typeCode == code,std::string("Wrong dataset code for ") + code);
        demand(profile.layout == VdbJsonLayout::RecordArray,std::string("Not a bare record array: ") + code);
        demand(!profile.layoutEvidence.empty() && profile.datePattern == "yyyy-MM-dd",
               std::string("No layout evidence or no ISO calendar dates: ") + code);
        demand(profile.requiredWireCodes.empty() && profile.arrayMember.empty(),
               std::string("A standard profile adds no required field and names no member: ") + code);
        demand(profile.boundLasWellName.empty() && profile.offsetReference.empty() && profile.offsetReferenceEvidence.empty(),
               std::string("A standard profile binds no well name and no site origin: ") + code);
        const VdbCodecProfile defaults;
        demand(profile.maxRecords == defaults.maxRecords && profile.maxJsonBytes == defaults.maxJsonBytes &&
               profile.maxLasBytes == defaults.maxLasBytes,std::string("Budgets are not the defaults: ") + code);
    }
    const auto before = profileKey(profile);
    demand(!vdbStandardCodecProfile("VDB_5",profile),"A LAS dataset must not get a JSON profile");
    demand(!vdbStandardCodecProfile("VDB_9999",profile),"An unknown dataset code must not get a profile");
    demand(profileKey(profile) == before,"A false result changed the profile");
}

void trajectoriesAndTimeDepth() {
    const auto expected = R"([{"Well_Name":"A-1","Wellbore_Name":"MAIN","MD":100.5,"INCL":1.25,"AZIM":90},)"
                          R"({"Well_Name":"A-1","Wellbore_Name":"MAIN","MD":200,"INCL":2.5,"AZIM":91.5}])";
    roundTrips("VDB_4",{survey("A-1",100.5,1.25,90),survey("A-1",200,2.5,91.5)},expected);
    roundTrips("VDB_16",{timeDepth(1000.5,650.25,985.5),timeDepth(1500,980.5,1480)},nullptr);
}

void requiredFields() {
    VdbCodecProfile profile;
    demand(vdbStandardCodecProfile("VDB_4",profile),"No standard trajectory profile");
    QTemporaryDir dir;
    demand(dir.isValid(),"Temporary directory unavailable");
    const std::string path = dir.filePath(QStringLiteral("incomplete.json")).toStdString();
    std::string error;
    std::vector<VdbRecord> incomplete{survey("A-1",100.5,1.25,90)};
    std::erase_if(incomplete.front().properties,[](const VdbProperty& p) { return p.wireCode == "AZIM"; });
    const bool incompleteSaved = writeVdbJsonFile(profile,incomplete,path,error);
    demand(!incompleteSaved,"A trajectory row without AZIM was written");
    demand(error.find("VdbMissingField: AZIM") != std::string::npos,"AZIM was not reported missing: " + error);
    const std::vector<VdbRecord> precise{survey("A-1",100.123,1.25,90)}; // MD allows two decimals
    const bool preciseSaved = writeVdbJsonFile(profile,precise,path,error);
    demand(!preciseSaved,"MD with three decimals was written");
    demand(error.find("VdbFieldPrecision: MD") != std::string::npos,"MD precision was not reported: " + error);
}

void datesFollowTheStandardPattern() {
    VdbCodecProfile profile;
    demand(vdbStandardCodecProfile("VDB_1",profile),"No standard well header profile");
    QTemporaryDir dir;
    demand(dir.isValid(),"Temporary directory unavailable");
    std::string error;
    const std::string iso = dir.filePath(QStringLiteral("iso.json")).toStdString();
    const bool isoSaved = writeVdbJsonFile(profile,header("2026-01-05"),iso,error);
    demand(isoSaved,"An ISO calendar date was rejected: " + error);
    const QString file = QString::fromStdString(iso);
    demand(fileText(file).find("\"Spud_Date\":\"2026-01-05\"") != std::string::npos,
           "The date was not written as supplied: " + fileText(file));
    VdbDecodedFile decoded; // download is the direction the application reads most
    const bool loaded = decodeVdbFile(profile,VdbFileFormat::Json,iso,decoded,error);
    demand(loaded,"A file with an ISO calendar date was not read back: " + error);
    const auto dates = std::count_if(decoded.records.begin(),decoded.records.end(),[](const VdbRecord& record) {
        return std::any_of(record.properties.begin(),record.properties.end(),[](const VdbProperty& p) {
            return p.wireCode == "Spud_Date" && p.valueJson == "\"2026-01-05\"";
        });
    });
    demand(decoded.records.size() == 1 && dates == 1,"The date did not survive the read back");
    const std::string slashed = dir.filePath(QStringLiteral("slashed.json")).toStdString();
    const bool slashedSaved = writeVdbJsonFile(profile,header("2026/01/05"),slashed,error);
    demand(!slashedSaved,"A date outside yyyy-MM-dd was written");
    demand(error.find("VdbFieldType: Spud_Date") != std::string::npos,
           "A slashed date was rejected for another reason: " + error);
}
}
int main() {
    try {
        standardProfiles(); trajectoriesAndTimeDepth(); requiredFields(); datesFollowTheStandardPattern(); return 0;
    }
    catch (const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
}
```

`CMakeLists.txt` 的测试清单那一行（`foreach(test_name IN ITEMS …)`）在末尾加一项 `vdb_standard_profile_tests`。分支上这一行改完后是：

```cmake
foreach(test_name IN ITEMS horizon_grid_tile_tests section_horizons_tests well_plot_tests aux_parser_tests text_parser_tests seismic_service_tests seismic_hd_tests timeslice_batch_tests spreadsheet_xml_tests core_asset_tests format_compatibility_tests segyio_access_tests seismic_processing_tests import_performance_tests file_digest_tests interpretation_service_tests stratigraphic_framework_tests horizon_window_semantics_tests wellbore_identity_tests vdb_field_catalog_tests vdb_codec_tests vdb_project_tests vdb_standard_profile_tests)
```

- [ ] **Step 2: 重新配置、构建并确认失败**

```bat
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build configure
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build build vdb_standard_profile_tests
```

预期：第一次构建先停在编译错误 C3861（头文件里还没有 `vdbStandardCodecProfile` 的声明）。把 Step 3 里的**头文件声明**先加上、再构建同一目标，才到得了链接错误 LNK2019（找不到 `paleo::data::vdbStandardCodecProfile`）；实现文件留到看到链接错误之后再写。（2026-12-11 实施时补记）

- [ ] **Step 3: 实现**

`include/paleo_data/vdb_codec.h`，在 `writeVdbLocalRevisionFile` 声明之后、右花括号 `} // namespace paleo::data` 之前加：

```cpp
// Standard software-side JSON profile of one catalogue dataset: a bare array of records, ISO
// calendar dates and exactly the catalogue's required fields, with the default budgets. False
// when the catalogue has no such dataset or its download side is not a model-defined JSON file
// (for example the LAS dataset VDB_5); profile is then left unchanged. A true result only
// satisfies the download-side check: writeVdbJsonFile also needs the upload side to be JSON.
bool vdbStandardCodecProfile(std::string_view typeCode, VdbCodecProfile& profile);
```

<!-- file: src/parsers/vdb_standard_profile.cpp -->

```cpp
#include "paleo_data/vdb_codec.h"

namespace paleo::data {

bool vdbStandardCodecProfile(std::string_view typeCode, VdbCodecProfile& profile) {
    const auto* group = vdbDatasetByCode(typeCode);
    if (!group) return false;
    const auto decision = vdbDatasetDirection(*group, VdbDirection::Download);
    if (decision.status != VdbMappingStatus::ModelDefined || decision.declaredFormat != VdbFileFormat::Json)
        return false;
    profile = VdbCodecProfile{};
    profile.typeCode = std::string(typeCode);
    profile.layout = VdbJsonLayout::RecordArray;
    // Controlled definition: a V2.7 software-side exchange file is one bare JSON array of
    // records per resource, and dates are ISO calendar days.
    profile.layoutEvidence = "VDB V2.7 standard exchange JSON (A03 2; A01 H/J)";
    profile.datePattern = "yyyy-MM-dd";
    return true;
}

} // namespace paleo::data
```

`src/parsers/*.cpp` 在这个仓库里由 GLOB 收进 `paleo_data_service`，新文件不用登记。

- [ ] **Step 4: 构建并确认通过**

```bat
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build build vdb_standard_profile_tests vdb_codec_tests vdb_field_catalog_tests
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build test "vdb_(standard_profile|codec|field_catalog)_tests"
```

预期：三个测试全部通过。

- [ ] **Step 5: 提交**

```bash
git add include/paleo_data/vdb_codec.h src/parsers/vdb_standard_profile.cpp tests/vdb_standard_profile_tests.cpp CMakeLists.txt
git commit -m "feat(vdb): provide the standard codec profile for catalogue datasets"
```

---

## Task 4: 分支全量 VDB 测试并推送

**Files:** 无新文件

- [ ] **Step 1: 增量构建并跑全量 `vdb_` 测试**

```bat
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build build
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build test vdb_ > C:\Users\wangj.KEVIN\projects\Data_service-tools\after-branch-vdb.txt 2>&1
findstr /C:"Test  #" C:\Users\wangj.KEVIN\projects\Data_service-tools\after-branch-vdb.txt
```

预期：与 Task 0 的基线逐项对比，没有新增失败。多出来的 `vdb_standard_profile_tests` 通过。

- [ ] **Step 2: 推送分支**

```bash
git push origin feature/vdb-data-exchange
```

预期：四个提交推上去（Task 1、2、2b、3）。推送被拒说明当前账号没有这个仓库的写权限，停下来报告用户，不要换别的分支绕。

---

## Task 5: main 基线

**Files:** 无仓库文件

- [ ] **Step 1: 给 `origin/main` 开一个只读工作树并构建**

```bash
cd /c/Users/wangj.KEVIN/projects/Data_service
git fetch origin
git worktree add ../Data_service-main origin/main
```

```bat
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service-main C:\Users\wangj.KEVIN\projects\Data_service-build-main configure
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service-main C:\Users\wangj.KEVIN\projects\Data_service-build-main build
```

预期：配置通过（`PDS_BUILD_VDB` 在 main 上还不存在，CMake 提示 unused variable，忽略）。构建正常结束。

- [ ] **Step 2: 跑全量测试并记录**

```bat
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service-main C:\Users\wangj.KEVIN\projects\Data_service-build-main test . > C:\Users\wangj.KEVIN\projects\Data_service-tools\baseline-main-all.txt 2>&1
findstr /C:"Test  #" /C:"tests passed" /C:"tests failed" C:\Users\wangj.KEVIN\projects\Data_service-tools\baseline-main-all.txt
```

预期：得到 main 在本机的通过/失败清单。失败项写进 PR 描述的“未覆盖项”。

---

## Task 6: 抽取分支

**Files:**
- Create（从分支原样复制，20 个）: 见 Step 2 清单
- Modify（取分支版本，安装包配置多接一个组件）: `cmake/PaleoDataServiceConfig.cmake.in`
- Modify: `include/paleo_data/model.h`、`include/paleo_data/parser.h`、`src/parsers/parser.cpp`、`src/parsers/text_parser.cpp`
- Create: `vdb/CMakeLists.txt`
- Create: `tests/vdb_binary_decode_tests.cpp`（严格 LAS 2.0 与 SEG-Y 解码的用例，取自分支 `tests/vdb_codec_tests.cpp` 的 `binaries` 一节；那份文件依赖分支的任务库，带不过来。见 Step 2b）
- Modify: `CMakeLists.txt`、`README.md`

- [ ] **Step 1: 开分支**

```bash
cd C:\Users\wangj.KEVIN\projects\Data_service
git switch -c codex/vdb-engine-extraction origin/main
git log --oneline -1
```

预期：`6efdd25 fix: reject invalid intervals in horizon window reads (#30)`。

- [ ] **Step 2: 原样复制 20 个文件，外加安装包配置**

```bash
git restore --source=feature/vdb-data-exchange -- \
  include/paleo_data/vdb_transport.h include/paleo_data/vdb_codec.h include/paleo_data/vdb_field_catalog.h \
  src/parsers/vdb_codec.cpp src/parsers/vdb_projection.h src/parsers/vdb_projection.cpp \
  src/parsers/vdb_binary_readers.h src/parsers/vdb_standard_profile.cpp src/services/vdb_field_catalog.cpp \
  vdb/transport.cpp vdb/transport_p.h vdb/exchange.cpp vdb/files.cpp vdb/peer_trust.cpp \
  vdb/test_agent_factory.h vdb/transport_test_fixture.h vdb/transport_tests.cpp vdb/tls_tests.cpp \
  tests/vdb_field_catalog_tests.cpp tests/vdb_standard_profile_tests.cpp \
  cmake/PaleoDataServiceConfig.cmake.in
git status --short -uall
```

预期：`git status --short -uall` 列出 20 行未跟踪文件（`??`）和 1 行已跟踪文件的修改（` M cmake/PaleoDataServiceConfig.cmake.in`）。不带 `-uall` 时 `vdb/` 目录会折叠成一行，数出来只有 12。

`cmake/PaleoDataServiceConfig.cmake.in` 在分支上只比 main 多一段：`find_package(PaleoDataService COMPONENTS vdb_exchange)` 时找到 Qt Network 并加载 `PaleoDataServiceVdbTargets.cmake`。不带这一段，`vdb/CMakeLists.txt` 的安装与导出只接了一半：目标装得上，使用方却找不到 `Paleo::vdb_exchange`。（2026-12-11 抽取提交审查时发现，原计划的 20 文件清单漏了它。）

- [ ] **Step 2b: 严格 LAS 2.0 与 SEG-Y 解码的测试**

`text_parser.cpp` 带过来的严格模式（`requireVdbLas2`）和 `parseVdbSegy` 在这条分支上原本没有任何测试：分支上覆盖它们的 `tests/vdb_codec_tests.cpp` 依赖分支的任务库，不在清单里。把其中与任务库无关的 `binaries` 一节单独放成一份测试（2026-12-11 抽取提交审查时补）。

<!-- file: tests/vdb_binary_decode_tests.cpp -->

```cpp
// vdb_binary_decode_tests - strict LAS 2.0 and SEG-Y decoding through decodeVdbFile.
// These are the cases of the `binaries` section of feature/vdb-data-exchange's
// tests/vdb_codec_tests.cpp; that file also needs the branch's job store, so they stand alone here.
#include "paleo_data/vdb_codec.h"

#include <QCoreApplication>
#include <QFile>
#include <QTemporaryDir>
#include <QtEndian>

#include <iostream>
#include <stdexcept>
#include <string>

using namespace paleo::data;

namespace {
void require(bool ok,const std::string& why) { if (!ok) throw std::runtime_error(why); }

struct Fixture {
    QTemporaryDir dir;
    std::string error;
    VdbDecodedFile result;
    VdbCodecProfile profile;
    Fixture() {
        require(dir.isValid(),"fixture directory");
        profile.typeCode = "VDB_3";
        profile.layout = VdbJsonLayout::SingleRecord;
        profile.layoutEvidence = "synthetic approved layout for contract test";
    }
    std::string path(const QString& name) { return dir.filePath(name).toUtf8().toStdString(); }
    void set(const QByteArray& bytes) {
        QFile file(dir.filePath("asset")); require(file.open(QIODevice::WriteOnly),"fixture open");
        require(file.write(bytes) == bytes.size(),"fixture bytes");
    }
    bool decode(VdbFileFormat format = VdbFileFormat::Json) {
        return decodeVdbFile(profile,format,path("asset"),result,error);
    }
};

void binaries() {
    Fixture f;
    f.profile.typeCode = "VDB_5";
    const QByteArray las =
        "~Version\nVERS. 2.0 : LAS\nWRAP. NO\n~Well\nWELL. SYN-LAS\nNULL. -999.25\n"
        "~Curve\nDEPT.M : MD\nGR.API : Gamma\n~Ascii\n1.0 -999.25\n2.0 -3\n";
    f.set(las);
    require(f.decode(VdbFileFormat::Las),f.error);
    auto& set = f.result.model.wells.at(0).wellbore.logSets.at(0);
    require(set.depthInfo.depthType == "MD" && set.logCurves.at(0).sampleValues.at(1) == -3 &&
            f.result.model.declaredNullValues.at(0) == -999.25,"extensionless original LAS");
    f.set(QByteArray(las).replace("2.0 : LAS","1.2 : LAS"));
    require(!f.decode(VdbFileFormat::Las),"do not accept a different LAS version");
    f.set(las);
    f.profile.boundLasWellName = "SYN-OTHER";
    require(!f.decode(VdbFileFormat::Las),"mismatched bound well");
    f.profile.typeCode = "VDB_2067";
    require(!f.decode(VdbFileFormat::SegY),"LAS bytes cannot be published as SEG-Y");
    constexpr int samples = 3, stride = 240 + samples*4;
    QByteArray segy(3600+2*stride,0);
    qToBigEndian<quint16>(2000,segy.data()+3216);
    qToBigEndian<quint16>(samples,segy.data()+3220);
    qToBigEndian<quint16>(5,segy.data()+3224);
    qToBigEndian<quint16>(0x0100,segy.data()+3500);
    qToBigEndian<quint16>(1,segy.data()+3502);
    for (int i=0;i<2;++i) {
        auto* h = segy.data()+3600+i*stride;
        qToBigEndian<quint16>(samples,h+114); qToBigEndian<quint16>(2000,h+116);
        qToBigEndian<qint32>(10+i,h+188); qToBigEndian<qint32>(20,h+192);
    }
    f.set(segy);
    require(f.decode(VdbFileFormat::SegY),f.error);
    const auto& volume = f.result.model.volumes.at(0);
    require(volume.geometry.traceCount == 2 && volume.sampling.sampleCount == 3 && volume.traces.empty(),
            "SEG-Y metadata and external samples");
}
}
int main(int argc,char** argv) {
    QCoreApplication app(argc,argv);
    try { binaries(); return 0; }
    catch (const std::exception& e) { std::cerr << e.what() << "\n"; return 1; }
}
```

- [ ] **Step 3: 带上既有文件的增量**

```bash
git diff 23e058f feature/vdb-data-exchange -- include/paleo_data/model.h include/paleo_data/parser.h src/parsers/parser.cpp | git apply --3way
git restore --source=feature/vdb-data-exchange -- src/parsers/text_parser.cpp
```

预期：第一条输出三行 `Applied patch to '...' cleanly.`

把 `text_parser.cpp` 里两处行为变更改回 main 的写法。保存下面的补丁为 `C:\Users\wangj.KEVIN\projects\Data_service-tools\keep-canonical-well-name.patch`：

```diff
--- a/src/parsers/text_parser.cpp
+++ b/src/parsers/text_parser.cpp
@@ -27,7 +27,6 @@
-QString wellToken(QString text, bool requireWholeName=false) {
+QString wellToken(QString text) {
     thread_local const QRegularExpression wellPattern(QStringLiteral("[A-Z]{1,8}[0-9]{1,4}(?:-[A-Z]{0,3}[0-9]{1,4}[A-Z0-9]*){1,5}"));
     text=text.trimmed().toUpper();text.replace('_','-');text.replace(QChar(0x2013),'-');text.replace(QChar(0x2014),'-');
-    const auto match=wellPattern.match(text);
-    if(!match.hasMatch() || (requireWholeName && match.capturedLength()!=text.size()))return {};
-    return match.captured();
+    const auto match=wellPattern.match(text); return match.hasMatch()?match.captured():QString();
 }
@@ -396,11 +395,7 @@
 std::string canonicalWellName(const std::string& text) {
-    QString raw=q(text).trimmed().toUpper();
-    if(raw.endsWith(QStringLiteral("井")))raw.chop(1);
-    raw=raw.trimmed();
-    // A declared identifier can contain a geographic prefix outside the Latin well pattern.
-    const QString token=wellToken(raw,true);
-    return s(token.isEmpty() ? raw : token);
+    QString raw=q(text).trimmed().toUpper();const QString token=wellToken(raw);if(!token.isEmpty())return s(token);
+    if(raw.endsWith(QStringLiteral("井")))raw.chop(1);return s(raw.trimmed());
 }
 ParsedFile parseTextFile(const std::string& path,const ParseOptions& options,const CancelCheck& cancelled) {
```

```bash
git apply --recount C:/Users/wangj.KEVIN/projects/Data_service-tools/keep-canonical-well-name.patch
git diff --stat origin/main
```

预期：`git diff --stat origin/main` 列出 `model.h`、`parser.h`、`parser.cpp`、`text_parser.cpp` 四个已跟踪文件（另有未跟踪的新文件不在这条输出里），并且

```bash
git diff origin/main -- src/parsers/text_parser.cpp | grep '^-[^-]'
```

正好列出 9 行删除（2026-12-10 在临时副本上回放得到；下面只写每行的行首，原文都是单行紧凑语句）：

```
-ParsedFile parseLas(ParsedFile out,QTextStream& input,const ParseOptions& options,const CancelCheck& cancelled) {
-            while(pending.size()>=mnemonics.size()){std::vector<double> values;values.reserve(mnemonics.size(…
-        if(section=="V"&&mnemonic=="WRAP")wrapped=value.compare("YES",Qt::CaseInsensitive)==0;
-            if(value.compare("WELL",Qt::CaseInsensitive)==0&&!wellToken(match.captured(4)).isEmpty())wellName=…
-        if(section=="W"&&mnemonic=="NULL"){bool bad=false;nullValue=number(value,true,&bad);declaredNull=!bad;}
-    const QString fileWell=wellToken(fileStem);
-    QString actual=q(canonicalWellName(s(wellName)));if(actual.isEmpty())actual=fileWell;
-    if(!options.wellNameOverride.empty())actual=q(canonicalWellName(options.wellNameOverride));
-    WellDataset well=makeWell(actual,out.path,options);LogSet set;set.logSetName=s(QFileInfo(q(out.path)).completeBaseName());…
```

每一行都被它的展开形式取代：新增部分受 `requireVdbLas2` 保护，对既有调用方行为不变。对应的 numstat 是 `text_parser.cpp +65 / −9`。如果删除行里出现 `canonicalWellName` 函数体或 `wellToken` 的签名，说明上面的补丁没有生效，停下来检查。

- [ ] **Step 4: 写 `vdb/CMakeLists.txt`**

<!-- file: vdb/CMakeLists.txt -->

```cmake
# VDB exchange engine, extracted unchanged from feature/vdb-data-exchange: the V2.7 protocol
# transport, the offline field catalogue (A01/A02) and the JSON/LAS/SEG-Y codec. Object stores,
# job stores, the workstation agent and its debug window stay on that branch.
paleo_find_base_qt(Network)

add_library(vdb_exchange STATIC
  transport.cpp exchange.cpp files.cpp peer_trust.cpp)
add_library(Paleo::vdb_exchange ALIAS vdb_exchange)
set_target_properties(vdb_exchange PROPERTIES AUTOMOC OFF)
target_compile_features(vdb_exchange PUBLIC cxx_std_20)
target_include_directories(vdb_exchange PUBLIC
  "$<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/../include>" "$<INSTALL_INTERFACE:include>"
  PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../src")
target_link_libraries(vdb_exchange PUBLIC paleo_data_service PRIVATE Qt6::Core Qt6::Network Qt6::Sql)
if(WIN32)
  target_link_libraries(vdb_exchange PRIVATE crypt32 advapi32)
endif()
if(MSVC)
  target_compile_options(vdb_exchange PRIVATE /W4)
endif()

if(PDS_BUILD_TESTS)
  # Engine-only contract tests. The fixture drives a scripted loopback helper and platform, so
  # no simulator, agent or object store is involved.
  function(paleo_add_vdb_test_binary target source)
    add_executable(${target} ${source})
    target_link_libraries(${target} PRIVATE vdb_exchange Qt6::Core Qt6::Network Qt6::Sql)
    set_target_properties(${target} PROPERTIES AUTOMOC OFF RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}")
  endfunction()

  paleo_add_vdb_test_binary(vdb_transport_tests transport_tests.cpp)
  add_test(NAME vdb_transport_contract COMMAND vdb_transport_tests)

  paleo_add_vdb_test_binary(vdb_tls_tests tls_tests.cpp)
  find_program(PDS_VDB_TEST_OPENSSL openssl)
  if(PDS_VDB_TEST_OPENSSL)
    add_test(NAME vdb_tls_contract COMMAND vdb_tls_tests "${PDS_VDB_TEST_OPENSSL}")
  else()
    add_test(NAME vdb_tls_contract COMMAND vdb_tls_tests)
  endif()
  set_tests_properties(vdb_tls_contract PROPERTIES SKIP_RETURN_CODE 77)
endif()

if(PDS_INSTALL)
  install(TARGETS vdb_exchange EXPORT PaleoDataServiceVdbTargets ARCHIVE DESTINATION lib)
  install(EXPORT PaleoDataServiceVdbTargets NAMESPACE Paleo:: DESTINATION lib/cmake/PaleoDataService)
endif()
```

- [ ] **Step 5: 改顶层 `CMakeLists.txt`**

三处改动。

`option(PDS_INSTALL …)` 那一行之后加：

```cmake
option(PDS_BUILD_VDB "Build the VDB exchange engine (protocol transport, field catalogue, codec)" OFF)
```

`if(PDS_BUILD_TESTS)` 里的 `foreach(test_name IN ITEMS …)` 那一行（main 上以 `horizon_window_semantics_tests)` 结尾），在末尾加三项，整行换成：

```cmake
foreach(test_name IN ITEMS horizon_grid_tile_tests section_horizons_tests well_plot_tests aux_parser_tests text_parser_tests seismic_service_tests seismic_hd_tests timeslice_batch_tests spreadsheet_xml_tests core_asset_tests format_compatibility_tests segyio_access_tests seismic_processing_tests import_performance_tests file_digest_tests stratigraphic_framework_tests horizon_window_semantics_tests vdb_field_catalog_tests vdb_standard_profile_tests vdb_binary_decode_tests)
```

main 上 `wellbore_identity_tests` **不在这一行里**：它在同一个 `if` 块靠后的位置单独 `add_executable`（测试名 `wellbore_identity_contract`）。往这一行里加它会重复定义目标，configure 直接报错——这是分支与 main 的一处差别（2026-12-11 在临时副本上回放 Task 6 时发现）。

`endif() # PDS_BUILD_TESTS` 之后、`file(GLOB STRATIGRAPHY_CORE_SOURCES …` 之前加：

```cmake
if(PDS_BUILD_VDB)
  add_subdirectory(vdb)
endif()
```

- [ ] **Step 6: README 加一节**

在 `README.md` 末尾追加（标题前留一个空行，与其他各节一致）：

````markdown
## VDB 交换引擎（可选组件）

`PDS_BUILD_VDB=ON` 编出静态库 `Paleo::vdb_exchange`：VDB V2.7 协议传输（取票、证书固定、下载、上传、分片）、离线字段目录（A01/A02）和 JSON/LAS/SEG-Y 编解码。对象库、任务库与工作站代理不在本组件内。它公开链接 `paleo_data_service`，要求 C++20。

```cmake
target_link_libraries(your_target PRIVATE Paleo::vdb_exchange)
```

随源码一起构建时直接链接上面的目标。`PDS_INSTALL=ON` 时它随 SDK 安装，使用方写 `find_package(PaleoDataService COMPONENTS vdb_exchange REQUIRED)`（需要 Qt Network）。

- 连接参数在 `paleo_data/vdb_transport.h` 的 `TransportSettings`。`helperPort` 是本机取票代理端口，默认 9876；`DevelopmentHttp` 只用于本机回环 HTTP，现场用 `SiteHttps` 并提供根证书与下级 CA。
- `Transport::setCancelCheck` 在数据块之间和等待应答期间轮询。取消抛 `TransportError`，`kind()` 为 `TransportFailure::Cancelled`，不发布半成品文件。谓词在通道线程上、请求的事件循环里执行：要便宜，不抛异常，不回调 `Transport`。
- `submit()` 的提交请求在途时失败或被取消，抛 `TransportError`，`kind()` 为 `TransportFailure::SubmissionUnknown`：平台可能已经受理，重试前先对账。
- JSON 读写用标准档案：`vdbStandardCodecProfile(typeCode, profile)`（`paleo_data/vdb_codec.h`）给出“每资源一个记录数组、ISO 日期、必填以字段目录为准”的档案；字段键名、类型、精度和枚举由目录校验。

配置时加 `-DPDS_BUILD_VDB=ON -DPDS_BUILD_TESTS=ON`，运行 `ctest -R vdb_ --output-on-failure`。
````

- [ ] **Step 7: 配置、构建、跑测试**

```bat
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build-extraction configure
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build-extraction build
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build-extraction test vdb_
C:\Users\wangj.KEVIN\projects\Data_service-tools\dsenv.cmd C:\Users\wangj.KEVIN\projects\Data_service C:\Users\wangj.KEVIN\projects\Data_service-build-extraction test . > C:\Users\wangj.KEVIN\projects\Data_service-tools\after-extraction-all.txt 2>&1
findstr /C:"Test  #" C:\Users\wangj.KEVIN\projects\Data_service-tools\after-extraction-all.txt
```

预期：

- `vdb_` 五个测试通过：`vdb_transport_contract`、`vdb_tls_contract`（或 77 跳过）、`vdb_field_catalog_tests`、`vdb_standard_profile_tests`、`vdb_binary_decode_tests`。
- 全量结果与 Task 5 的 main 基线逐项对比，没有新增失败。`text_parser_tests` 必须仍然通过，它证明 `parseLas` 的既有行为没变。

这三步成立就证明了设计文档要求的“抽取件脱离分支其余部分可独立编译；引擎测试通过；主线既有测试不回退”。任何一步不成立，停下来报告，不要扩大抽取范围。

安装路由另做一次实际验证（Step 2 带来的配置改动）：`cmake --install <构建目录> --prefix <临时前缀>`，再用一个只含 `find_package(PaleoDataService COMPONENTS vdb_exchange REQUIRED)` 和 `target_link_libraries(consumer PRIVATE Paleo::vdb_exchange)` 的小工程配置并链接通过。

实际执行记录（2026-12-11）：构建与测试在试回放树 `C:\Users\wangj.KEVIN\projects\vdb-work\ref\ds-remote\ds-trial-extraction` 的同级构建目录 `…-build` 里做（`dsrun.cmd` 的 `<which>=trial`），内容经 `task6_verify.py` 与计划逐项核对后原样落成提交。

- [ ] **Step 8: 逐字节一致性核对**

```bash
git diff --stat feature/vdb-data-exchange -- \
  include/paleo_data/vdb_transport.h include/paleo_data/vdb_codec.h include/paleo_data/vdb_field_catalog.h \
  src/parsers/vdb_codec.cpp src/parsers/vdb_projection.h src/parsers/vdb_projection.cpp \
  src/parsers/vdb_binary_readers.h src/parsers/vdb_standard_profile.cpp src/services/vdb_field_catalog.cpp \
  vdb/transport.cpp vdb/transport_p.h vdb/exchange.cpp vdb/files.cpp vdb/peer_trust.cpp \
  vdb/test_agent_factory.h vdb/transport_test_fixture.h vdb/transport_tests.cpp vdb/tls_tests.cpp \
  tests/vdb_field_catalog_tests.cpp tests/vdb_standard_profile_tests.cpp cmake/PaleoDataServiceConfig.cmake.in
```

预期：没有输出（21 个文件与分支零差异）。日后分支整体合并时，这些文件不会产生冲突。

- [ ] **Step 9: 提交、推送、开 PR**

```bash
git add -A
git status --short
git commit -m "feat(vdb): extract the exchange engine as Paleo::vdb_exchange"
git push -u origin codex/vdb-engine-extraction
gh pr create --repo changyanyanchang/Data_service --base main --head codex/vdb-engine-extraction \
  --title "feat(vdb): extract the exchange engine as Paleo::vdb_exchange" \
  --body-file C:/Users/wangj.KEVIN/projects/Data_service-tools/pr-body.md
```

`git status --short` 提交前必须只包含本任务列出的文件，不得出现 `build`、`*.obj`、机器路径。

`pr-body.md` 的内容：

```markdown
## 做了什么

- 新增静态库 `Paleo::vdb_exchange`（`PDS_BUILD_VDB`，默认关闭）：V2.7 协议传输、离线字段目录、JSON/LAS/SEG-Y 编解码。21 个文件取自 `feature/vdb-data-exchange`（<分支提交 SHA>），逐字节一致；其中 `cmake/PaleoDataServiceConfig.cmake.in` 让安装包的 `find_package(PaleoDataService COMPONENTS vdb_exchange)` 找得到目标。
- 既有文件只做向后兼容的新增：`model.h` +50/−4、`parser.h` +1、`parser.cpp` +8、`text_parser.cpp` +65/−9（`parseLas` 严格模式与 `parseVdbLas2`）。不带分支上 `canonicalWellName` 的行为变更。
- 分支先行补的三处引擎能力（已在分支提交 <四个 SHA>，Task 1、2、2b、3）：`TransportSettings::helperPort`、`Transport::setCancelCheck`、`vdbStandardCodecProfile`；另有一处审查后的修正——`submit()` 的提交请求在途时被取消，按 `SubmissionUnknown` 回报。
- 引擎测试：`vdb_transport_contract`、`vdb_tls_contract`、`vdb_field_catalog_tests`、`vdb_standard_profile_tests`，以及新增的 `vdb_binary_decode_tests`（严格 LAS 2.0 与 SEG-Y 解码；分支上覆盖它们的 `tests/vdb_codec_tests.cpp` 依赖任务库，这里只取与任务库无关的用例）。

## 本地验证

| 命令 | 结果 |
|---|---|
| `ctest -R vdb_`（抽取分支） | <通过/跳过数> |
| `ctest` 全量（main 基线） | <通过/失败数，失败清单> |
| `ctest` 全量（抽取分支） | <通过/失败数，与基线逐项一致> |
| 逐字节比对 | 21 个文件零差异 |
| 安装路由 | <安装 + find_package 小工程链接的结果> |

未覆盖项：<如实列出，例如 vdb_tls_contract 因缺 openssl 跳过>

## 不在本 PR

对象库、任务库、工作站代理、调试窗口留在 `feature/vdb-data-exchange`，是否整体合并另行决定。
```

PR 由用户合并，不自行合并。

---

## Task 7: 交付核对

执行记录（2026-12-11）：

- [x] 分支 `feature/vdb-data-exchange` 上有四个新提交并已推送（远端 `66ccd60..227d824`）：Task 1 `709df6c`、Task 2 `0fb5b62`、Task 2b `5444b7c`、Task 3 `227d824`。推送前在该分支上整树构建，`ctest -R vdb_` 16 通过、0 失败（基线 15 项同名全过，加 `vdb_standard_profile_tests`）。
- [x] 抽取 PR 已开：changyanyanchang/Data_service#31，base `main`，头提交 `09969e6c29346a6df855dc1b97ec0543cf763b31`，等待用户审阅合并。
- [x] 两个 SHA：抽取 PR 的头提交 `09969e6`（Paleo 子模块升级要用）；分支头提交 `227d824`。
- [x] main 基线没有失败项：`6efdd25` 全量 ctest 41 通过、0 失败。抽取分支全量 46 通过、0 失败（基线 41 项同名全过，加 5 个引擎测试）。
- [x] 逐字节比对：21 个文件与分支零差异。安装路由实测：`cmake --install` 到临时前缀，`find_package(PaleoDataService COMPONENTS vdb_exchange REQUIRED)` 的小工程配置、构建、运行通过。
- [x] 审查：Task 3 经规格审查与两轮质量审查；抽取提交经一次合并审查（规格通过，另补了安装包配置与二进制解码测试两处缺口）。
- [x] 合入（2026-12-13，用户要求）：#31 以 squash 合入 `main`，合并提交 `1d4bc23`。合入时 `main` 仍是开 PR 时的 `6efdd25`、头提交仍是做全量验证的 `09969e6`，合并后的树与它逐字节相同（`git diff 09969e6 1d4bc23` 为空）。Paleo 钉的是另一条分支 `codex/crosswell-links-v1`（`7d39f4c`，`main` 加一个提交，不在 `main` 上），所以另推了一个合并提交 `6913167d`（`7d39f4c` 合 `1d4bc23`，两边改的文件不重叠，无冲突），Paleo 的子模块指针改指它（见 Plan B Task 0 的补正）。

需要用户知悉的两件事：

- `vdb_tls_contract` 在宿主满负载时出现过一次 3600 秒超时挂起，随后 9 次都在 2 秒内通过，没有复现，原因未定位（已写进 PR 说明）。Paleo 进程内使用引擎，现场若遇到 TLS 握手无响应，先看这里。
- 引擎必填字段以编解码器实际强制的集合为准（A01 `Required` 与 A02“必填”合并），与计划 C/D 原先的表有出入，两份计划已订正：`Wellbore_Name` 在 VDB_3、VDB_4 必填；VDB_3、VDB_16 的 `MD` 必填；写出时层顶的键是 `MD`，`Top_MD` 只在读入时是别名。

---

## 与设计文档的差异（需用户知悉）

设计文档 §4.2 写的是“`model.h` 54 行 + `parser.h` 1 行”和“不带 `peer_trust.cpp`”。逐文件核实后实际是：还要带 `parser.cpp` 的 8 行和 `text_parser.cpp` 的 LAS 严格模式，并且必须带 `peer_trust.cpp`，否则链接失败。设计文档会同步修订，属于纯工程修正，不改变已确认的取舍。
