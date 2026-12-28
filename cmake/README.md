# cmake/extra-*.cmake — 并行开发源文件挂载点

每个业务域一个清单文件（如 `extra-domain-seismic.cmake`，已从早先 146 个碎片归并为 14 个），内容为：

```cmake
target_sources(paleo_ui_seismic_obj PRIVATE src/ui/foo.cpp)  # 新源文件进所属 *_obj 模块
add_paleo_test(tst_foo LIBS paleo_domain)                    # 必须显式给最小 LIBS
target_compile_definitions(tst_foo PRIVATE ...)              # 测试宏
```

常用 owner target：paleo_domain paleo_algorithms paleo_store paleo_qgis paleo_io_parse
paleo_io paleo_services paleo_linkage paleo_workflow paleo_ui paleo_app paleo_ai(条件)，
以及已登记的具名域子库（paleo_ui_seismic / paleo_ui_wellsection /
paleo_workflow_dataops / paleo_services_pythonanalysis 等）。
`paleo_io_parse` 只收 #1027 界定的纯格式解析/字节读写源；导入编排、持久化适配、
缓存索引与 areamodel 仍归 `paleo_io`。

## 模块源码归属（#979）

`cmake/module-sources.json` 是唯一枚举入口，由
`python tools/check_module_sources.py` 生成，`module_sources` ctest 项校验。
口径：源码 owner 是直接编译它的 first-party target；具名域子库是独立 owner，
不折叠回裸模块；`paleo` / `paleo_mkproject` / `paleo_selfcheck` / 树外
`paleo_office_renderer` 等可执行文件单独列在 `executables`，不算模块 owner。
清单也记录每个模块的**直接** `target_link_libraries` 依赖。它是配置无关的
静态并集（例如 ORT 条件分支仍在册），用于归属审计，不表示某次 configure
必然生成全部条件 target。新增/移动源码或调整链接后必须重新生成；
`module_sources_selftest` 以合成夹具看守解析器正反路径。

## 根 CMakeLists.txt 的结构拆分（paleo-*.cmake）

根 `CMakeLists.txt` 只保留工程头、`enable_testing()` 与 `_paleo_extra_manifest`
清单，其余按原顺序 `include()` 以下文件（纯结构拆分，target/flag/测试注册不变）：

| 文件 | 内容 |
|---|---|
| `paleo-compiler-launcher.cmake` | 可选编译缓存 launcher（ccache/sccache）；**在 `project()` 之前** include，其余文件都在之后 |
| `paleo-build-options.cmake` | sanitizer / LTO / unity 开关 |
| `paleo-dependencies.cmake` | QGIS/Qt/GDAL/GEOS/QScintilla 探测、4 层依赖伞、vendored 库（segyio/glm/sbm/ORT） |
| `paleo-onnxruntime.cmake` | 钉版 ONNX Runtime 探测，置 `PALEO_LOCKED_ORT`（由 `paleo-dependencies.cmake` 单点映射为 `PALEO_HAVE_ORT`） |
| `paleo-deb-prefix.cmake` / `paleo-project-prefix.cmake` / `paleo-windows-runtime.cmake` | 平台依赖前缀定位与 Windows 运行时 DLL 部署辅助 |
| `paleo-shared-module.cmake` | 共享库与插件目标统一宏（`paleo_add_core_shared` 等） |
| `paleo-core-shared.cmake` | 7 个核心运行时 `SHARED` DLL 装配（`paleo_core_sdk` / `paleo_store` / `paleo_io` / `paleo_python_runtime` / `paleo_runtime_host` / `paleo_data_gis` / `paleo_ui_kit`；`paleo_runtime` 为兼容 `INTERFACE` 伞） |
| `paleo-domain-shared.cmake` | 7 个域级 `SHARED` DLL 装配（另含 7 个 `MODULE` 插件） |
| `paleo-modules-data.cmake` | `paleo_deps` + 数据层 + QGIS 封装层模块库 |
| `paleo-modules-ui.cmake` | 功能层 + 视图层 + 组装根 + 兼容伞 |
| `paleo-test-infra.cmake` | 测试沙箱、`add_paleo_test()`、层边界护栏 |
| `paleo-tests.cmake` | 主测试注册清单 |
| `paleo-test-labels.cmake` | perf/golden/env 红名单/heavy 标签（须在所有 extra-*.cmake 之后） |
| `paleo-compile-commands-sync.cmake` | `compile_commands.json` 同步到源码根供 clangd（须在全部目标定义之后） |
| `prepare-pi-runtime.cmake` | 构建期校验并暂存内置 Pi 运行时生成物 |

`include()` 不开新作用域，`CMAKE_SOURCE_DIR` 仍是仓库根。这些文件**不用**
`extra-` 前缀：`extra-*.cmake` 受 `_paleo_extra_manifest` 防漏对账约束。
并行方向新增源文件/测试仍然只走 `extra-<方向>.cmake`。构建目录统一由根
`CMakePresets.json` 固定到 `.build/<preset>/`（见 BUILDING.md「统一构建预设」）。

已知未做（范围外）：`paleo_domain` / `paleo_algorithms` 经 `paleo_deps` 间接链接
QGIS，分层契约尚未落到构建依赖上——解耦需要改源码依赖，不属于本次纯结构拆分。

## 树外消费的片段：CalligraRenderer.cmake（#874）

`CalligraRenderer.cmake` **故意不被**本仓任何 CMakeLists `include()`：真正的消费者
是 `vendor/fetch-calligra.sh`，它把 `include("${PALEO_WORKSTATION_SOURCE}/cmake/CalligraRenderer.cmake")`
追加进解压后的 Calligra 顶层 CMakeLists，在 Calligra 自身库（komain/kopageapp/…）
就位后编出独立进程 `paleo_office_renderer`（源 `src/app/officepreviewrenderer.cpp`）。
从本树看它是「零引用」，但**不要删、也不要挪进根 CMakeLists**（本树没有那些
Calligra target）。改它或改 `officepreviewrenderer.cpp` 时须手动跑一次
`vendor/fetch-calligra.sh` 验证——该路径无 CI 车道（见 BUILDING.md Calligra 段）。
