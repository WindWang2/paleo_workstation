# paleo_workstation 源码与编译产物双模块化正式实施方案

> **历史快照声明（2026-12-20，C4-3）：** 本文 §1 基线数据（`fb9a4469`：69 模块 / 146 `extra-*.cmake` / 0 自研 DLL）为实施前快照，已随 Phase 3–4 与 C0–C4 落地而过期；现行实际构建为 **93 个模块目标 / 13 个 `extra-*.cmake` / 11 个 `SHARED` DLL + 7 个生产 `MODULE` 插件**（见 `cmake/paleo-core-shared.cmake`、`cmake/paleo-domain-shared.cmake`、`cmake/extra-plugin-host.cmake`、`cmake/extra-vdb.cmake`）。
>
> **基线快照**：`origin/master` `fb9a4469`（2026-12-19 实测）  
> **适用范围**：延续 [AGENTS.md](../../AGENTS.md)、[UI_LAYER_PLAN.md](../UI_LAYER_PLAN.md) 与 [build-gate.md](../build-gate.md) 现有机械门禁，指导后续从小 PR 重构到**编译产物（二进制 DLL / SO + 动态插件）全面模块化**的渐进迁移。

---

## 1. 现状诊断与实测基线（`origin/master` `fb9a4469`）

对 [module-sources.json](../../cmake/module-sources.json)、[paleo-modules-ui.cmake](../../cmake/paleo-modules-ui.cmake)、[paleo-modules-data.cmake](../../cmake/paleo-modules-data.cmake)、[extra-install.cmake](../../cmake/extra-install.cmake) 及 `.build/win-dev` 构建产物实测核查结果如下：

### 1.1 已有成果与被高估的风险

| 维度 | 仓库实测现状（`fb9a4469`） | 工程判断 |
|---|---|---|
| CMake 模块拆分规模 | **69 个模块（1,808 源）+ 5 个可执行目标**（`paleo`, `paleo_mkproject`, `paleo_office_renderer`, `paleo_python_environment`, `paleo_selfcheck`），安装树另有 `paleo_data_snapshot_worker`；`146` 个 `cmake/extra-*.cmake` | 物理源切分已完成主体 |
| CMake 静态库符号环 | [check_layering.py](../../tools/check_layering.py) `--link-audit` 验证 **SCC 环数 = 0**；[ui-rescan-baseline.json](../../tools/ui-rescan-baseline.json) 已清零（`"pairs": []`） | 无环基座已成型 |
| UI 子库反向依赖壳 | 全仓 `paleo_ui_*`（17 个非壳子库）仅剩 **1 处**反向 include `paleo_ui_shell`：[workspacedockdocuments.cpp](../../src/ui/workspacedockdocuments.cpp#L4) → `paleomainwindow_fwd.h` | 仅余 1 条边即可彻底清零 |
| `#973` 组装根收口 | `#1363–#1372` 后，[composition-root-baseline.txt](../../tools/composition-root-baseline.txt) 仅剩 **1 处**（`src/ui/paleomainwindow_attach.cpp:515:PreviewDocService`） | 距离归零仅差 1 个小 PR |

### 1.2 真正阻塞“全仓与编译产物模块化”的四大结构债

1. **伞库假解耦（De-Umbrella 尚未收口）**  
   `paleo_services`、`paleo_workflow`、`paleo_qgis`、`paleo_ui` 虽已改为 `INTERFACE` 伞，但生产模块仍在大量依赖总伞：
   - **33 个模块** 链接 `paleo_services`
   - **16 个模块** 链接 `paleo_workflow`
   - **16 个模块** 链接 `paleo_qgis`
   - **3 个模块** 链接 `paleo_ui`（`paleo_app`, `paleo_batchjobpanel`, `paleo_core`）
   - 测试侧 733 个逻辑测试中仍有 **136 个** 链接裸 `paleo_ui`、**19 个** 链接 `paleo_core`。  
   只要生产模块继续挂着总伞，改任何一个子头文件都会扇出全仓重编，也无法切分出独立的动态库/插件边界。

2. **编译产物完全单体化（`BUILD_SHARED_LIBS=OFF`）**  
   实测 `.build/win-dev`（MSVC RelWithDebInfo）：
   - 主程序 `paleo.exe` **95.34 MB**，UI 测试壳 `tst_commandshell.exe` **93.77 MB**；
   - 中间静态归档巨无霸：`paleo_qgis_map.lib`（403.28 MB）、`paleo_ui_shell.lib`（355.60 MB）、`paleo_workflow_mapping.lib`（350.30 MB）、`paleo_ui_preview.lib`（229.52 MB）、`paleo_ui_data.lib`（162.88 MB）、`paleo_ui_mapping.lib`（162.64 MB）、`paleo_ui_seismic.lib`（161.78 MB）；
   - 安装树 [extra-install.cmake](../../cmake/extra-install.cmake) 除随附可执行工具外 **0 个自研 `.dll` / `.so` / 插件模块**。任意模块改动都触发 ~95 MB 可执行文件整包重链。

3. **底层反向边与双分支编译漂移**  
   - **最热底座被重三方污染**：`paleo_domain`（全仓入度第一，被 **44 个模块** 依赖）直接链接 `paleo_sbm`（35 个 `.cpp`，强制 `/Zc:char8_t-` / `-fno-char8_t`）和 `paleo_segyio`，根源是 `src/domain/seismic/sgy*.h` 8 个转发头直接 `#include "Data/Sgy/*.h"`；
   - **GIS 封装反向依赖服务总伞**：`paleo_qgis_map` 链接了 `paleo_services` 整伞，实测 `src/qgis/` 真正引用的仅有 `errorhub.h`、`paleotaskservice.h`、`canonicalfilepath.h`、`futuretask.h` 及 5 个轻量纯值契约头（`agentnavigationaccess.h`、`mapobservationcontract.h`、`faciesdisplaysettings.h`、`seismicclusterlabels.h`、`seismicunitinput.h`、`seismichorizoncluster.h`、`singlefactordef.h`）；
   - **`PALEO_HAVE_ORT` 条件编译漂移**：[paleo-dependencies.cmake](../../cmake/paleo-dependencies.cmake#L270-L271) 在 `PALEO_LOCKED_ORT=FALSE` 时将 `paleo_ai` 退化为只编 `remotepredictionservice.cpp` 并错误链接 `Qt6::Gui`。

4. **热点巨文件、巨库冻结线与遗留接口债**  
   - `MappingWorkbench` 仍聚合 **18 个 `.cpp`** 于 `paleo_workflow_mapping`（86 源），最高扇出主壳 `paleo_ui_shell` 聚合 **62 源 / 24 链接**；
   - 领域接入仍以向 `PaleoMainWindow` 加成员函数方式挂进 `paleo_ui_shell`（会立即触犯 [giant-lib-sources-baseline.json](../../tools/giant-lib-sources-baseline.json) 冻结红线）；
   - [error-api-baseline.txt](../../tools/error-api-baseline.txt) 存量冻结 **294 个头文件 / 1,100 处 `QString *` 错误出参**；上游 `#1364–#1370` 在 `origin/master` 留下 **11 条** `check_ts_stale` 缺失词条。

---

## 2. 目标架构：4+1 逻辑分层 × 两级编译产物拓扑

### 2.1 为什么采用“两级架构”而非“69 库全局 `BUILD_SHARED_LIBS=ON`”

直接将 69 个精细目标全部变为 DLL/SO 会立刻引入四类工程灾难：
1. **MSVC 符号导出爆炸**：Windows 默认隐藏所有符号，69 个 DLL 需要维护 69 套 `*_EXPORT` 宏；且 `WINDOWS_EXPORT_ALL_SYMBOLS` 对 `Q_OBJECT::staticMetaObject` 与 `paleotheme.h` 中的全局 `inline const QColor kColor*` 数据符号不可靠；
2. **进程级单例分裂风险**：一旦静态基础代码被多方静态打包或在多 DLL 间重复初始化，导致 `ErrorHub::global()`、`PaleoTheme::tokens()`、`CommandRegistry`、`AreaRules::active()`、`QgsProject::instance()` 出现双份实例与信号断连；
3. **加载器开销**：Windows 启动时加载 ~70 个细粒度自定义 DLL 会明显劣化冷启动时间；
4. **跨库 ABI 脆弱**：内部 DTO/模型频繁改字段会频繁破坏细粒度 DLL ABI。

因此采用**「源码期 69 个细粒度静态模块 + 产物期 4 核心共享库 + 7 动态领域插件 + 进程外 Worker」**两级架构：
- **开发 / 测试阶段**：保持细粒度静态目标不变，C++ 单测按最小闭包静态链接（毫秒级构建、无 DLL 部署包袱）；
- **产品运行时与增量交付阶段**：汇聚为 4 个无环线性核心共享库 + 7 个只需导出单个工厂符号的领域插件 DLL/SO + 进程外高隔离 Worker。

### 2.2 目标编译产物拓扑图

```mermaid
flowchart TB
    subgraph Core["核心运行时共享库（bin/*.dll / lib/*.so，严格无环堆叠）"]
        C1["paleo_core_sdk（Pure Core + 基础运行时：domain/algorithms/io_parse/ErrorHub/TaskService/AreaRules/CommandRegistry）"]
        C2["paleo_data_gis（Data & GIS：store/io/algorithms_qgs/qgis_map/edit/layout/attr，唯一持有 QGIS 单例）"]
        C3["paleo_runtime（App Runtime：services_core/projectdata/capability/query/hostcontext/linkage/workflow_project/ops/session）"]
        C4["paleo_ui_kit（UI 基座：ui_theme/notify/icons/patterns/common/shortcuts + IPaleoAppHost/IPaleoShellHost/IPaleoFeaturePlugin）"]
        C1 --> C2
        C2 --> C3
        C1 --> C3
        C3 --> C4
        C1 --> C4
    end

    Shell["paleo.exe（薄主壳 < 10 MB：main + AppContext + PaleoMainWindow 骨架 + PaleoPluginHost）"]
    Core --> Shell

    subgraph Plugins["动态加载领域插件（plugins/paleo_plugin_*.dll/.so，仅导出单工厂符号）"]
        P1["paleo_plugin_vdb（VDB 数据交换 · 试点 #2）"]
        P2["paleo_plugin_onnx（ONNX 推理 · 试点 #1，消灭 ORT 双分支）"]
        P3["paleo_plugin_data_preview（数据管理与多格式预览）"]
        P4["paleo_plugin_stratigraphy（地层对比/连井/综合柱状图）"]
        P5["paleo_plugin_seismic（2D/3D/断层/剖面对象，静态封死 paleo_sbm/segyio）"]
        P6["paleo_plugin_ai_agent（AI 对话/Pi Agent/Python 桥）"]
        P7["paleo_plugin_mapping（单因素/预测/约束/编图/版面）"]
    end

    Core --> Plugins
    Shell -. "Qt Plugin 发现与 ABI 校验" .-> Plugins

    subgraph Bypass["旁路工具与进程隔离（libexec/ + bin/）"]
        W1["paleo_selfcheck / paleo_mkproject"]
        W2["paleo_data_snapshot_worker（数据快照进程）"]
        W3["paleo_python_environment / pi-agent（沙箱计算）"]
        W4["paleo_office_renderer / office-editor（AGPL-3.0 WASM）"]
    end
    C2 --> W1
```

### 2.3 目标模块归属映射矩阵

| 产物目标 | 产物类型 | 收编的原静态目标 | 允许下游依赖 | 核心隔离边界与职责 |
|---|---|---|---|---|
| `paleo_core_sdk` | `SHARED` (`bin/`) | `paleo_domain`（剥离 `sbm` 后）、`paleo_algorithms`、`paleo_io_parse`、`paleo_services_runtime`、`CommandSpec`/`AreaRules` | `Qt6::Core`, `Qt6::Xml`, `Paleo::paleo_stratigraphy_core` | **零 QGIS、零 QtWidgets**，纯值对象、数学内核与格式解析 |
| `paleo_data_gis` | `SHARED` (`bin/`) | `paleo_store`、`paleo_io`、`paleo_algorithms_qgs`、`paleo_qgis_{map,edit,layout,attribute_table}` | `paleo_core_sdk`, `QGIS`, `GDAL`, `Paleo::paleo_data_service`, `Qt6::Sql/Widgets` | **进程唯一 QGIS 单例与 SQLite 连接池托管者** |
| `paleo_runtime` | `SHARED` (`bin/`) | `paleo_services_{core,projectdata,capability,query,hostcontext,artifactreader,toolresults}`、`paleo_linkage`、`paleo_workflow_{project,ops,session}` | `paleo_core_sdk`, `paleo_data_gis` | 工程生命周期、作业编排、三向联动、Capability 宿主持有者 |
| `paleo_ui_kit` | `SHARED` (`bin/`) | `paleo_ui_{theme,notify,icons,patterns,common,shortcuts}`、插件宿主抽象头 | `paleo_runtime`, `paleo_core_sdk`, `SARibbon`, `Qt6::Widgets/Svg` | **唯一主题与通知单例**，对外暴露稳定 UI 宿主契约 |
| `paleo` | `EXECUTABLE` | `src/app/main.cpp`、`AppContext` 装配根、`PaleoMainWindow` 骨架、`PaleoPluginHost` | 4 个核心共享库 | 目标体积 **< 10 MB**，不含任何业务对话框与算法实现 |
| `paleo_plugin_onnx` | `MODULE` (`plugins/`) | `paleo_ai_onnx` | `paleo_core_sdk`, `ort_vendored` | 运行时发现 `onnxruntime` 与本地推理后端，缺失即诚实降级 |
| `paleo_plugin_vdb` | `MODULE` (`plugins/`) | `paleo_services_vdb` + `paleo_workflow_vdb` + `paleo_ui_vdb` + `vdbwiring` | `paleo_ui_kit`, `paleo_runtime`, `Paleo::vdb_exchange` | 首个全三层端到端插件试点 |
| `paleo_plugin_data_preview` | `MODULE` (`plugins/`) | `paleo_services_preview` + `paleo_workflow_dataops` + `paleo_ui_data` + `paleo_ui_preview` | `paleo_ui_kit`, `paleo_runtime`, `paleo_data_gis` | 资料入库、图谱与多视口预览 |
| `paleo_plugin_stratigraphy` | `MODULE` (`plugins/`) | `paleo_services_{well,stratigraphy}` + `paleo_workflow_stratigraphy` + `paleo_ui_{stratigraphy,wellsection,wellcomposite}` | `paleo_ui_kit`, `paleo_runtime`, `paleo_data_gis` | 地层对比、连井剖面与综合柱状图 |
| `paleo_plugin_seismic` | `MODULE` (`plugins/`) | `paleo_services_seismic` + `paleo_workflow_seismic` + `paleo_ui_seismic` + `paleo_sbm` + `paleo_segyio` | `paleo_ui_kit`, `paleo_runtime`, `paleo_data_gis`, `Qt6::OpenGLWidgets` | **内部静态封死 SBM `/Zc:char8_t-` 与 SEG-Y 依赖** |
| `paleo_plugin_ai_agent` | `MODULE` (`plugins/`) | `paleo_ai` + `paleo_services_{piagent,pythonruntime,pythonanalysis}` + `paleo_workflow_{aichat,python,llmdiagnostics}` + `paleo_ui_ai` + `paleo_app_agentproviders` | `paleo_ui_kit`, `paleo_runtime` | 对话助手、Pi Agent 与脚本桥接 |
| `paleo_plugin_mapping` | `MODULE` (`plugins/`) | `paleo_services_fusion` + `paleo_workflow_{mapping,capability,results,tile,unitonnx}` + `paleo_ui_{mapping,layout,edittools}` | `paleo_ui_kit`, `paleo_runtime`, `paleo_data_gis`, `paleo_core_sdk` | 预测、单因素、约束编辑、编图工作台与版面导出 |

---

## 3. 核心工程规范与跨库 ABI / Qt / QGIS / Windows 硬约束

### 3.1 CMake 共享库与插件构建封装（`cmake/paleo-shared-module.cmake`）

新增统一辅助模块封装跨平台导出头、符号可见性、输出目录与 `RPATH`：

```cmake
include(GenerateExportHeader)

function(paleo_add_core_shared TARGET_NAME)
  cmake_parse_arguments(ARG "" "EXPORT_MACRO" "SOURCES;LINKS" ${ARGN})
  add_library(${TARGET_NAME} SHARED ${ARG_SOURCES})
  set_target_properties(${TARGET_NAME} PROPERTIES
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin"
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
  )
  generate_export_header(${TARGET_NAME}
    BASE_NAME ${TARGET_NAME}
    EXPORT_FILE_NAME "${CMAKE_BINARY_DIR}/generated/${TARGET_NAME}_export.h"
  )
  target_include_directories(${TARGET_NAME} PUBLIC "${CMAKE_BINARY_DIR}/generated")
  target_link_libraries(${TARGET_NAME} PUBLIC ${ARG_LINKS})
  if(NOT WIN32)
    set_target_properties(${TARGET_NAME} PROPERTIES INSTALL_RPATH "$ORIGIN")
  endif()
endfunction()

function(paleo_add_feature_plugin TARGET_NAME)
  cmake_parse_arguments(ARG "" "" "SOURCES;LINKS" ${ARGN})
  add_library(${TARGET_NAME} MODULE ${ARG_SOURCES})
  set_target_properties(${TARGET_NAME} PROPERTIES
    PREFIX ""
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins"
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/plugins"
  )
  target_link_libraries(${TARGET_NAME} PRIVATE ${ARG_LINKS})
  if(NOT WIN32)
    set_target_properties(${TARGET_NAME} PROPERTIES INSTALL_RPATH "$ORIGIN/../lib:$ORIGIN/../bin")
  endif()
endfunction()
```

### 3.2 Windows MSVC / Qt6 / QGIS 与三方库硬约束

1. **Windows ABI 铁律**：严禁混合 `/MD` 与 `/MDd`；所有共享库与插件必须统一走 `win-dev`（RelWithDebInfo + `/Z7` + `/INCREMENTAL:NO`），与 `vendor/osgeo4w` 保持二进制一致。
2. **`Q_OBJECT` 与全局常量禁止跨 DLL 数据符号**：
   - 所有跨越 4 个核心共享库边界被 `connect` 或 `qobject_cast` 的类必须加 `PALEO_*_EXPORT`（含 `Q_OBJECT`）；
   - [paleotheme.h](../../src/ui/paleotheme.h#L44-L55) 中 `inline const QColor kColorPrimary = ...` 等跨 DLL 常量需迁为函数导出（如 `PALEO_UI_KIT_EXPORT const QColor &colorPrimary();` 或统一走已导出的 `tokens()`）。
3. **进程级单例唯一归属表**：

| 单例 / 全局注册表 | 唯一定义与链接归属 | 禁止行为 |
|---|---|---|
| `AreaRules::active()` | `paleo_core_sdk` | 任何上层目标或插件不得再次编译 `arearules.cpp` |
| `ErrorHub::global()`、`StartupTrace`、`CommandRegistry` | `paleo_core_sdk` | 通过 `ErrorHub` 导出单例与安装器，插件只引用指针 |
| `QgsApplication` / `QgsProject::instance()` / `MetaStore` 连接池 | `paleo_data_gis` | 插件与无头测试必须通过 `paleo_data_gis` 统一夹具启停 |
| `PaleoTheme` 字体与配色槽、`PaleoNotify`、`WellCompositeDerivedSink` | `paleo_ui_kit` | 禁止插件静态链接 `paleo_ui_theme`（必须动态链 `paleo_ui_kit`） |

4. **QRC 资源与翻译在插件中的初始化**：每个插件 DLL/SO 在 `initialize()` 内显式调用 `Q_INIT_RESOURCE(...)`（`unload`/退出时 `Q_CLEANUP_RESOURCE(...)`），并向宿主注册模块 `.qm` 翻译器，防止 Windows 下静态转 `MODULE` 后图标/着色器/中文词条丢失。
5. **`vendor/sbm` 隔离与 `#967` 许可边界**：`/Zc:char8_t-` / `-fno-char8_t` 严格限制在 `paleo_sbm`（仅进入 `paleo_plugin_seismic`），禁止任何 `.h` 对外暴露 `std::u8string`；`vendor/Data_service` 维持钉版 submodule，所有模块与安装变更必须过 `tools/check_notice_coverage.py` 与 `tools/check_release_licenses.py`。
6. **跨 DLL 错误契约**：4 个核心库与 7 个插件公共边界全面遵循 `#982`，强制 `paleo::Result<T>` / `VoidResult` + 稳定 `ErrorCode`，禁止 C++ 异常跨越 DLL 或 Qt 信号槽边界。

### 3.3 宿主与插件最小 C++ 契约草案

放在 `paleo_ui_kit`（与 `paleo_runtime`）中的纯虚接口头（无实现依赖）：

```cpp
// src/ui/host/ipaleoshellhost.h  (belonging to paleo_ui_kit)
inline constexpr int PALEO_PLUGIN_ABI_VERSION = 1;

class IPaleoShellHost {
public:
  virtual ~IPaleoShellHost() = default;
  virtual void registerRibbonAction(const QString &panelObjectName, QAction *action,
                                    const QString &commandId, bool large = true) = 0;
  virtual void registerDockWidget(Qt::DockWidgetArea area, QDockWidget *dock,
                                  bool tabifyWithRight = true) = 0;
  virtual void bindCommand(const QString &commandId,
                           std::function<void(const QVariantMap &)> handler,
                           std::function<QString()> disabledReason = {}) = 0;
  virtual void openWorkspaceDock(QDockWidget *dock) = 0;
  virtual void showPage(const QString &pageId) = 0;
  virtual QgisCanvasController *canvasController() const = 0;
  virtual WorkspaceDockDocuments *workspaceDocuments() const = 0;
  virtual QWidget *mainWindowWidget() const = 0;
};

class IPaleoFeaturePlugin {
public:
  virtual ~IPaleoFeaturePlugin() = default;
  virtual int abiVersion() const = 0;          // 必须 == PALEO_PLUGIN_ABI_VERSION
  virtual QString pluginId() const = 0;        // 例如 "paleo.vdb" / "paleo.seismic"
  virtual QStringList dependsOn() const { return {}; }
  virtual paleo::VoidResult initialize(IPaleoAppContext *appCtx) = 0;
  virtual void attachWindow(IPaleoShellHost *shellHost) = 0;
  virtual void detachWindow(IPaleoShellHost *shellHost) = 0;
  virtual void shutdown() = 0;
};
Q_DECLARE_INTERFACE(IPaleoFeaturePlugin, "com.paleo.IPaleoFeaturePlugin/1.0")
```

> **收益示例**：以刚合并进体系的地震剖面对象为例，实现 `IPaleoShellHost` 后，类似 `paleomainwindow_sectionobjects.cpp` 的挂接逻辑不再需要作为 `PaleoMainWindow` 成员塞进 `paleo_ui_shell`，直接随 `paleo_plugin_seismic` 注册 dock、命令与 Ribbon 按钮，从根上消除 `giant-lib-sources` 增长压力。

---

## 4. 分阶段实施路线图与 PR 切片清单（Phase 0 – Phase 5）

> **协作铁律**：纯结构搬移 PR **≤ 20 个文件**；严禁与 `#982` Result 化或功能改动混提；任意阶段导致主干红灯超过 24 小时直接单 PR `git revert`，禁止“fix forward”堆叠。所有构建与测试严格限制在 `-j8` 以内。

### 总览路线

| 阶段 | 周期估算 | PR 切片数 | 核心产出 | 退出红线（DoD） |
|---|---|---|---|---|
| **Phase 0** | 1 周 | 3–4 PR | 清零 `#973`/反向头/`!ORT` 漂移/上游 TS 缺口 + 固定基线度量 | `composition-root=0`, `ui_*->ui_shell=0`, `!ORT` 无 `Qt6::Gui`, `ts_stale=0` |
| **Phase 1** | 2–3 周 | 8–10 PR | 斩断 `domain->sbm` / `qgis->services` 反向边 + 去伞化 + `IPaleoShellHost` + `MappingWorkbench` 拆解 | 生产模块依赖 `INTERFACE` 伞归零，`--link-audit` 禁伞闸上线 |
| **Phase 2** | 2 周 | 4–5 PR | 插件宿主基础设施 + 试点 ① `paleo_plugin_onnx` + 试点 ② `paleo_plugin_vdb` | 改 VDB 代码不重链 `paleo.exe`；缺失 ORT DLL 正常启动降级 |
| **Phase 3** | 3–4 周 | 4–6 PR | 4 个核心运行时共享库（`core_sdk` → `data_gis` → `runtime` → `ui_kit`）正式切换 | 双端 4 核心 DLL 全绿，跨 DLL 单例唯一性校验测试通过 |
| **Phase 4** | 4–6 周 | 12–15 PR | 其余 5 域全面插件化 + `extra-*.cmake` 按域归并（146 → ~15） | `paleo.exe < 10 MB`，单域增量链接提速见实测账 |
| **Phase 5** | 并行持续 | 持续微批 | `#982` 跨边界 Result 化 + `#980` 测试去重链 + `#967` 打包与许可审计闭环 | 跨 DLL 接口零 `QString*`、测试去 `paleo_core`、安装树可独立运行 |

---

### Phase 0：现状尾账清零与构建基准线固化（1 周）

| PR 编号 | 改动内容 | 目标文件 | 验证方式 |
|---|---|---|---|
| **P0-1** | 彻底清零 `#973` 最后 1 处 UI 业务 `new`：由 `AppContext` 唯一注入 `PreviewDocService` 并删除 [paleomainwindow_attach.cpp](../../src/ui/paleomainwindow_attach.cpp#L515) 兜底构造；清空 `composition-root-baseline.txt` | `src/app/appcontext*`, `src/ui/paleomainwindow_attach.cpp`, `tools/composition-root-baseline.txt` | `check_composition_root.py --strict` 输出 0；`tst_commandshell` 通过 |
| **P0-2** | 消除最后 1 条 `ui_* → ui_shell` 引用：拆分 `workspacedockdocuments.cpp` 依赖的信号/接口，移除 `#include "paleomainwindow_fwd.h"` | `src/ui/workspacedockdocuments.cpp`, `cmake/extra-ui-common.cmake` | `python` 扫描 `ui_sublib → ui_shell` = 0；`check_ui_rescan.py` = 0 |
| **P0-3** | 修复 `!ORT` `paleo_ai` 误链 `Qt6::Gui`（[paleo-dependencies.cmake](../../cmake/paleo-dependencies.cmake#L271)）；补齐 `#1364–#1370` 留下的 11 条 `translations/*.ts` 缺失词条 | `cmake/paleo-dependencies.cmake`, `translations/paleo_{zh_CN,en}.ts` | `check_ts_stale.py` 归零；`PALEO_ONNXRUNTIME=OFF/AUTO` 双分支编译通过 |
| **P0-4** | 在 `tools/` 增加基线采样记录：`paleo.exe` 大小、单 UI `.cpp` 改动重链耗时（`ninja -d stats`）、全门禁回归 | `docs/perf/modular-baseline-202612.md` | 产出可供 Phase 4 对比的基准数据表 |

---

### Phase 1：底层解耦、全仓去伞化（De-Umbrella）与宿主接口抽象（2–3 周）

#### Stage 1A · 解开底层两条致命反向污染边（2–3 PR）
1. **将 `src/domain/seismic/sgy*.h` 8 个 SBM 转发头迁出 `paleo_domain`**：
   - 将 `sgyvolume.h` / `sgyindex.h` / `sgyio.h` / `sgydatacache.h` / `sgycoordinatemapper.h` / `sgyindexbuilder.h` / `sgyindexcache.h` / `sgysectionbuilder.h` 移至独立的 `paleo_seismic_sbm_facade`（或直归 `paleo_services_seismic` / `paleo_ui_seismic` 域），仅让需要读 SEG-Y 体的模块引用；
   - **收益**：`paleo_domain`（入度 44）立刻脱离 `paleo_sbm` + `paleo_segyio` + `/Zc:char8_t-` 传递污染，彻底成为 Pure Core 基石。
2. **断开 `paleo_qgis_map → paleo_services` 总伞依赖**：
   - 核查 `src/qgis/` 引用的 `ErrorHub` / `PaleoTaskService` / `CanonicalFilePath` 下沉进基础层（后续进 `paleo_core_sdk`），剩余 7 个轻量纯 DTO 头文件下沉进 `paleo_domain` 或 `paleo_qgis_map` 自身契约头；
   - 将 `cmake/paleo-modules-data.cmake:176` 中 `paleo_qgis_map` 的依赖由 `paleo_services` 替换为精确基础子库，**确认 `paleo_qgis_*` 零依赖 `paleo_services_*`**。

#### Stage 1B · 生产模块去伞化与 `--link-audit` 禁伞闸（3–4 PR）
按层分批（每 PR ≤ 12 个 cmake/模块），把全部生产目标里的伞依赖替换为精确静态子库：
- **第 1 批**：16 个链 `paleo_qgis` 的生产模块 → 精确改为 `paleo_qgis_map` / `paleo_qgis_edit` / `paleo_qgis_layout`；
- **第 2 批**：16 个链 `paleo_workflow` 的模块 → 精确改为 `paleo_workflow_<domain>` / `paleo_workflow_ops`；
- **第 3 批**：33 个链 `paleo_services` 的模块 → 精确改为实际消费的 `paleo_services_<domain>`；
- **第 4 批（上闸）**：升级 `tools/check_layering.py --link-audit`，**禁止任何非可执行/非兼容测试生产模块继续 `target_link_libraries` 链接 `paleo_services`/`paleo_workflow`/`paleo_qgis`/`paleo_ui`/`paleo_core` 5 个总伞**。

#### Stage 1C · 宿主接口抽象与热点拆解（3 PR）
- 落地 `IPaleoAppContext`、`IPaleoShellHost`、`IPaleoFeaturePlugin`（在 `paleo_ui_common` / `paleo_runtime` 先以纯头文件 + 壳侧适配器落地，不破坏既有单测）；
- 将 `paleomainwindow_sectionobjects.cpp` 等新增领域接线改为走 `IPaleoShellHost` 注册，同步消化 `giant-lib-sources`；
- 按计划拆解 `MappingWorkbench`（18 `.cpp` → `PredictionSession` / `EditingVersionService` / `ImpactAnalyzer` / `ComposeService` / `ConstraintImportJob`，`#978`）并确立 `paleo_io_parse` 无 QGIS 独立单测套件（`#1027`）。

---

### Phase 2：产物模块化基础设施与两个低风险插件试点（2 周）

1. **P2-1 · 构建与加载基础设施**：
   - 新增 `cmake/paleo-shared-module.cmake`；
   - 实现 `PaleoPluginHost`（扫描 `<app>/../plugins` 或同级 `plugins/`、`QPluginLoader` 加载、`abiVersion()` 与 `dependsOn()` 拓扑校验、失败通过 `ErrorHub` 上报）；
   - 升级 `tools/check_module_sources.py` 支持 `kind = static | shared | plugin | interface` 及对应校验规则。
2. **P2-2 · 试点 ① `paleo_plugin_onnx.dll/.so`**：
   - 为本地 ONNX 推理后端定义极窄纯接口 `ILocalOnnxBackend`；
   - 将 `paleo_ai_onnx`（9 `.cpp`）编为 `plugins/paleo_plugin_onnx.dll/.so`（单工厂导出）；
   - 删除 `CMake` 中的 `PALEO_HAVE_ORT` 源码双分支，改为运行时探测加载。
3. **P2-3 · 试点 ② `paleo_plugin_vdb.dll/.so`**：
   - 将 `services_vdb` + `workflow_vdb` + `ui_vdb` + `vdbwiring` + `PaleoMainWindow` VDB 接线迁移到 `IPaleoFeaturePlugin` + `IPaleoShellHost`；
   - 在 Windows `.build/win-dev` 与 Linux `.build/linux-dev` 验证：不重链 `paleo.exe` 只重编 `paleo_plugin_vdb`，弹窗、`VDB-simulator` 联调、命令壳 `Ctrl+K`、翻译与卸载全部正常；
   - 增加首个 **ABI 校验测试 `tst_plugin_loader`**。

---

### Phase 3：4 个核心运行时共享库（`bin/*.dll` / `lib/*.so`）正式切换（3–4 周）

严格按「由底向上、一库一 PR + 全量验证」顺序切换：

1. **P3-1 · `paleo_core_sdk` 共享库化**：
   - 先梳理 `domain` / `algorithms` / `io_parse` / `services_runtime` 导出类与 `generate_export_header`；
   - 新增跨 DLL 单例测试：验证插件与主壳拿到的 `ErrorHub::global()`、`AreaRules::active()`、`CommandRegistry::all()` 指针地址完全一致。
2. **P3-2 · `paleo_data_gis` 共享库化**：
   - 为 `QgsProject::instance()`、`QgsCoordinateTransformContext`、`MetaStore` SQLite 连接池补齐统一导出与 `QgsHeadlessTestFixture`；
   - 验证 QGIS 图层树、GeoPackage 读写、`tst_faultsectionui` 等 GIS 集成测试。
3. **P3-3 · `paleo_runtime` 共享库化**：
   - 导出核心工作流会话、SelectionContext、MappingWorkbench 协调接口。
4. **P3-4 · `paleo_ui_kit` 共享库化**：
   - 将 `PaleoTheme::kColor*` 等跨 DLL 数据常量替换为函数访问器，迁移全局 QSS 与图标资源注册；
   - 校验全仓所有插件共享同一套 `PaleoTheme` 浅/深色切换信号与 `PaleoNotify` 通道。

---

### Phase 4：其余 5 大业务域逐域插件化 + `extra-*.cmake` 收敛（4–6 周）

按耦合度由低到高逐域迁出 `paleo.exe`，**每完成 1 个域即归并该域全部零散 `extra-*.cmake` 并刷新 `check_module_sources.py`**：

1. **第 1 域：`paleo_plugin_data_preview`**（归并 `extra-data*.cmake`、`extra-import-ux.cmake`、`extra-batch.cmake` 等）
2. **第 2 域：`paleo_plugin_stratigraphy`**（归并 `extra-stratigraphy*.cmake`、`extra-well*.cmake`、`extra-ui-well*.cmake`）
3. **第 3 域：`paleo_plugin_seismic`**（内包 `paleo_sbm` + `paleo_segyio`，归并 `extra-seismic*.cmake`、`extra-fault*.cmake`、`extra-sections-alignment.cmake`、`extra-ui-seismic.cmake`）
4. **第 4 域：`paleo_plugin_ai_agent`**（归并 `extra-ai-chat.cmake`、`extra-*agent*.cmake`、`extra-*python*.cmake`）
5. **第 5 域：`paleo_plugin_mapping`**（归并 `extra-mapping.cmake`、`extra-prediction*.cmake`、`extra-geostat.cmake`、`extra-property*.cmake`、`extra-facies*.cmake`、`extra-surfaceops.cmake`）

- 全部 7 个插件迁出后，主壳 `paleo.exe` 只保留 `main.cpp`、`AppContext`、`PaleoMainWindow` 骨架（Dock/Ribbon/DocumentTab 框架）与 `PaleoPluginHost`。
- 同配置重跑 Phase 0 定义的基线采样（`paleo.exe` 体积、改 1 个领域 UI 文件的重链时间、`ninja -d stats`），输出实测前后对照报告。

---

### Phase 5：持续棘轮、测试瘦身与可交付安装包闭环（并行贯穿）

1. **`#982` 跨边界 Error Result 收敛**：所有新增跨 DLL / 插件公共方法禁用 `QString *error` 出参，随每次业务改造顺带消化 [error-api-baseline.txt](../../tools/error-api-baseline.txt) 存量（当前 294 文件 / 1,100 处，只降不升）。
2. **`#980` 测试链接瘦身**：配合各域插件化，按域把 `136` 个 `LIBS paleo_ui` 与 `19` 个 `LIBS paleo_core` 测试替换为精确子库（测试继续静态直连内部库或按需链接核心 DLL，跑出毫秒级测试构建）。
3. **`#967` 安装包与许可闭环**：
   - 更新 [extra-install.cmake](../../cmake/extra-install.cmake)，按 `bin/`（主程序 + 4 核心 DLL + Qt/OSGeo4W 运行时）、`plugins/`（7 个领域插件）、`libexec/`（进程隔离 worker 与 `office-editor`）、`share/paleo/licenses/`（随每个插件自动校验 LICENSE/NOTICE）交付；
   - 运行 `tools/check_notice_coverage.py` 与 `tools/check_release_licenses.py` 验证每个分发组件许可对齐。

---

## 5. 门禁体系演进与量化验收指标

### 5.1 必须同步新增 / 升级的 4 项机械门禁

| 门禁 / 工具 | 改造要点 | 阶段生效点 |
|---|---|---|
| `tools/check_layering.py --link-audit` | 新增**禁伞检查**：禁止生产库目标依赖 `paleo_services`、`paleo_workflow`、`paleo_qgis`、`paleo_ui`、`paleo_core` | Phase 1B |
| `tools/check_module_sources.py` | 扩展清单 `module-sources.json` 至 v3：记录 `kind`（`static`/`shared`/`plugin`/`interface`），校验 `plugin` 仅链接核心共享库且禁止插件互链 | Phase 2 |
| `tst_plugin_abi`（新增无头 CTest） | 检查所有 `plugins/paleo_plugin_*.dll/.so`：仅导出单工厂符号、无未解析导入、不含重复的 `ErrorHub`/`PaleoTheme`/`AreaRules` 静态符号 | Phase 2 |
| 安装树可移植与许可自检 | 校验 `cmake --install` 产物中 `paleo.exe` + 4 DLL + 7 插件可离线无损启动，`check_notice_coverage` 全绿 | Phase 4 / 5 |

### 5.2 量化对比验收仪表盘

| 验收指标 | 当前基线（`fb9a4469`） | Phase 2 里程碑目标 | 最终目标（Phase 4 完成） |
|---|---|---|---|
| 主可执行程序 `paleo.exe` 体积 | `95.34 MB` | `< 90 MB`（VDB + ONNX 迁出） | **`< 10 MB`（薄宿主壳）** |
| 产生物（一方共享库 + 插件）数量 | `0` DLL/SO（仅 2 个旁路 EXE） | `2` 插件 + 核心骨架 | **`4` 核心共享库 + `7` 领域插件 + Worker** |
| 修改单个 UI 业务文件的链接目标与重链体积 | 链接整个 `paleo.exe`（`95.34 MB`） | 试点域仅重链对应插件 | **仅重链单个插件（`3–12 MB`）** |
| 生产模块依赖 `INTERFACE` 伞数量 | `68` 处（`33+16+16+3`） | **`0`（Phase 1 完成清零）** | **`0`** |
| `ui_* → ui_shell` 反向 include / `#973` 残留 | `1` 处 / `1` 处 | **`0` / `0`（Phase 0 清零）** | **`0` / `0`** |
| `cmake/extra-*.cmake` 碎片数 | `146` 个 | `~140` 个 | **`≤ 18` 个（按域归并）** |
| 测试 `LIBS` 含 `paleo_ui` / `paleo_core` | `136` / `19` | `< 110` / `< 12` | **`0`（特殊壳测试加注豁免）** |

---

## 6. 高发风险矩阵与回滚预案

| 风险项 | 触发场景 | 预防与机械拦截措施 | 回滚预案 |
|---|---|---|---|
| **Windows MSVC 符号导出遗漏** | 静态转共享库后 `LNK2019`（尤其 `Q_OBJECT` / 模板特化 / 静态成员） | 先加导出宏、保留静态单测跑通后再切 `SHARED`；在 CI 同时编译 `paleo` 与全量 `tst_*` | 单 PR 秒级 `git revert`，恢复 `STATIC` 不阻塞主干 |
| **QRC / Qt 翻译跨插件丢失** | 插件内 `.qrc` 图标、QSS、3D Shader 或 `.qm` 未加载 | 在 `IPaleoFeaturePlugin::initialize()` 显式模板化注册资源与独立 `.qm`；由 `tst_plugin_loader` 在无头模式下校验资源可读 | 在插件工厂入口补回 `Q_INIT_RESOURCE` |
| **跨 DLL 单例分裂 / 析构崩溃** | Windows 全局静态对象或 `QgsApplication::exitQgis()` 跨 DLL 析构次序错乱 | 所有单例强制放进唯一核心共享库并在 `AppContext::drainTasks()` 之后按依赖逆序卸载所有插件再调 `exitQgis()` | 插件加载器强制逆序 `detachWindow()` → `shutdown()` → `unload()` |
| **并行 PR 导致 `module-sources.json` 冲突** | 多人并行改 `extra-*.cmake` | 严格限制纯搬移 PR ≤ 20 文件，合入前统一 `git rebase origin/master` 并自动重跑 `check_module_sources.py` + `check_test_modules.py` | 冲突后直接 `--ours` + 重新运行脚本生成，严禁手工改 JSON |
| **未经过完整 QGIS 构建合入跨库搬移** | 类似历史 `#1310 → #1338` 回归事故 | `QGIS_PREFIX` 作为物理搬移 PR 的强制验证门槛；双端红灯 > 24h 无条件整 PR `revert` | 直接 `git revert` 该单一小 PR |
