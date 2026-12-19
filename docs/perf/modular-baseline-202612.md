# 模块化架构基线采样记录（Phase 0 · 2026-12）

> **采集基线**：`codex/modular-phase0-complete`（基于 `fb9a4469` + Phase 0 PR #1 `7565ea80`）  
> **构建预设**：`win-dev`（MSVC 19.38 RelWithDebInfo、`/Z7` / Embedded、`INCREMENTAL:NO`、`ccache 4.14.4`、`-j8`、`PALEO_HAVE_ORT=FALSE`）

## 1. 二进制与归档体积基线（`.build/win-dev`）

| 产物指标 | Phase 0 基线实测 | Phase 4 目标（对比占位） |
|---|---:|---|
| 主程序 `paleo.exe` | **99,977,728 B（95.35 MB）** | `< 10 MB`（薄宿主壳） |
| 符号库 `paleo.pdb` | **681,504,768 B（649.93 MB）** | 待 Phase 4 实测回填 |
| UI 集成测试壳 `tst_commandshell.exe` | **98,338,304 B（93.78 MB）** | 按域拆解/动态加载后大幅下降 |
| 顶层静态归档（69 个 `.lib` 合计） | **4,962,009,020 B（4,732.14 MB）** | 核心 4 共享库 + 7 域插件 |
| 一方运行期共享库 / 插件（`bin/*.dll` / `plugins/*`） | **0 个** | **4 核心 DLL + 7 领域插件** |

### 顶层前 15 大静态归档（`.lib`）

| 排名 | 目标归档 | 字节数 | MB | Phase 4 目标去向 |
|---:|---|---:|---:|---|
| 1 | `paleo_qgis_map.lib` | 422,866,336 | 403.28 | `paleo_data_gis` |
| 2 | `paleo_workflow_mapping.lib` | 367,321,004 | 350.30 | `paleo_plugin_mapping` |
| 3 | `paleo_ui_shell.lib` | 366,899,992 | 349.90 | 瘦身留驻 `paleo` 薄主壳 |
| 4 | `paleo_ui_preview.lib` | 240,555,772 | 229.41 | `paleo_plugin_data_preview` |
| 5 | `paleo_ui_seismic.lib` | 174,292,272 | 166.22 | `paleo_plugin_seismic` |
| 6 | `paleo_ui_data.lib` | 170,787,950 | 162.88 | `paleo_plugin_data_preview` |
| 7 | `paleo_ui_mapping.lib` | 170,543,810 | 162.64 | `paleo_plugin_mapping` |
| 8 | `paleo_workflow_capability.lib` | 169,857,774 | 161.99 | `paleo_plugin_ai_agent` / `paleo_runtime` |
| 9 | `paleo_io.lib` | 159,620,750 | 152.23 | `paleo_data_gis` |
| 10 | `paleo_workflow_ops.lib` | 152,586,816 | 145.52 | `paleo_runtime` |
| 11 | `paleo_algorithms.lib` | 142,621,288 | 136.01 | `paleo_core_sdk` |
| 12 | `paleo_store.lib` | 138,515,304 | 132.10 | `paleo_data_gis` |
| 13 | `paleo_ui_wellcomposite.lib` | 136,310,982 | 130.00 | `paleo_plugin_stratigraphy` |
| 14 | `paleo_services_well.lib` | 120,864,644 | 115.27 | `paleo_plugin_stratigraphy` |
| 15 | `paleo_workflow_aichat.lib` | 116,283,478 | 110.90 | `paleo_plugin_ai_agent` |

*(注：`vendor/Data_service/paleo_data_service.lib` 另占 211,402,666 B / 201.61 MB。)*

## 2. 单 UI 文件修改增量重链基线

触碰 `src/ui/vdb/vdbexchangedialog.cpp` 时间戳（内容不变、`ccache` 预热命中）后重跑 `pwsh -File scripts/build.ps1 -QgisPrefix ...\vendor\osgeo4w -Targets paleo`：

| 阶段 | 耗时 / 产物（Phase 0 基线） | `.ninja_log` 区间（ms） | Phase 4 目标（对比占位） |
|---|---|---|---|
| 端到端 `scripts/build.ps1 -Targets paleo` | **61.64 s**（7 个 ninja 步骤） | — | 待 Phase 4 实测回填 |
| `vdbexchangedialog.cpp.obj` 编译 | **0.151 s** | `1881 → 2032` | — |
| `paleo_ui_vdb.lib` 归档 | **0.264 s** | `2034 → 2298` | — |
| `paleo.exe` 链接 + 650 MB PDB 写入 | **15.034 s**（重链 95.35 MB 单体） | `2298 → 17332` | 仅重链 `paleo_plugin_vdb.dll` |

## 3. 结构门禁与解耦健康度基线（Phase 0 退出点）

| 门禁 / 结构指标 | Phase 0 实测 | Phase 1–4 退出目标 |
|---|---:|---|
| `check_composition_root.py`（`tools/composition-root-baseline.txt`） | **0 处**（已归零） | 保持 **0** |
| `paleo_ui_* -> paleo_ui_shell` 反向 `#include` | **0 处**（已归零） | 保持 **0** |
| `check_ts_stale.py` 缺失词条 | **0 条**（已归零） | 保持 **0** |
| `!PALEO_LOCKED_ORT` 分支 `paleo_ai` 链接 `Qt6::Gui` | **已移除** | 保持洁净并在 Phase 2 插件化 |
| `cmake/extra-*.cmake` 碎片文件数 | **145 个** | **`≤ 18` 个**（Phase 4 按域归并） |
| 生产库依赖总伞数（`services`/`workflow`/`qgis`/`ui`） | **68 处**（33+16+16+3） | **0 处**（Phase 1 完成清零） |
| 测试 `LIBS` 含 `paleo_ui` / `paleo_core` | **123（显式）+ 19（`paleo_core`）** | 最小精准链接（Phase 5 清零/豁免记录） |
