# `qgs-audit` / `qgis-spread` 批 2 与批 3 收口台账（2026-12-21）

按 [AGENTS.md](../../AGENTS.md)「闸门基线纪律（#539 裁决）」记录批 2（`workflow/`/`services/`/`linkage/` 下沉）与批 3（`ui/` 非原生泄漏下沉 + 原生控件/Processing 适配器显式裁决）的每批删行数、剩余条目数与遗留项。

## 总体收敛结果

| 基线 / 豁免表 | 批 2 起点（`c6` 后） | 当前值 | 变化 | 说明 |
|---|---:|---:|---:|---|
| `tools/qgs-audit-baseline.txt` | 126 | **13** | **-113** | `services` / `workflow` / `linkage` / `ui/workbench` / `algorithms` 均归零；余 13 个主窗宿主接线文件如实留册 |
| `tools/qgis-spread-baseline.txt` | 165 | **14** | **-151** | `services` / `workflow` / `linkage` / `ui/workbench` / `algorithms` 均归零；余 14 个主窗宿主接线文件如实留册 |
| `tools/layering_vocab.json` `qgs_audit_whitelist` | 3 | **88** | +85 | 显式裁决：`algorithms`（`paleo_algorithms_qgs_obj`）18 条 + 经核实的 QGIS 原生视图控件 67 条 |

## 分批 PR 台账（`#1518`–`#1535`）

| PR | 内容概要 | `qgs-audit` 删行（余） | `qgis-spread` 删行（余） |
|---|---|---:|---:|
| `#1518` | 批 2：WKT 折线解析下沉 `src/qgis` | -3（123） | -3（162） |
| `#1519` | 批 2：演化样式与相层编辑封装 | -3（120） | -3（159） |
| `#1520` | 批 2：配准 / 实现 / 测井相 / 布井图层封装 | -4（116） | -5（154） |
| `#1521` | 批 2：编图作业封装并清 `workflows` 死 include | -4（112） | -4（150） |
| `#1522` | 批 2：新增 `OwnedMapLayer` 并清理单因素 / 预测 4 文件 | -4（108） | -4（146） |
| `#1523` | 批 2：草稿相图 / 一致性 / 证据定位封装 | -3（105） | -3（143） |
| `#1524` | 批 2：断层切割 / 约束导入 / 单因素井点封装 | -3（102） | -4（139） |
| `#1525` | 批 2：地图版本 / 提交证明 / 变更监听封装 | -3（99） | -3（136） |
| `#1526` | 批 2：`mappingworkbench` 影响分析与编辑版本封装 | -2（97） | -2（134） |
| `#1527` | 批 2：合成编图与因子作业封装 | -2（95） | -2（132） |
| `#1528` | 批 2：地统计与约束工作流封装 | -2（93） | -2（130） |
| `#1529` | 批 2：`mappingworkbench` / `mappingevidencereview` 收口（**`src/workflow/` `qgs-audit = 0`**） | -3（90） | -4（126） |
| `#1530` | D1a：`crashreport.cpp` 改由 CMake 生成 `paleo_runtime_qgis_ver.h`（`services = 0`）；`workflows.h` 去死前置声明；`layouttemplatelibrary` / `mapexport` 接口 `QObject *` 化 | -1（89） | -6（120） |
| `#1531` | D1b：`horizonbatchexport` / `mapbookqueue` 与 `mapbookcontroller.{h,cpp}` `QObject *` 化（**`src/workflow/` `qgis-spread = 0`**） | 0（89） | -6（114） |
| `#1532` | D2：新增 `src/qgis/maplinkops.{h,cpp}`，`wellmaplink` / `seismicmaplink` 去 Qgs（**`src/linkage/ = 0`**）；顺带收紧 `appcontext.cpp` 预算（1024→1023 / 350→348） | -4（85） | -4（110） |
| `#1533` | D3a：新增 `src/qgis/qgisuiutils.{h,cpp}` 与 `GeoPatterns::previewImage`，清理 9 个轻量 `src/ui/` 文件（含 `datapreviewtab{seismic,welllog}.cpp` 删 26×2 条死 include） | -9（76） | -9（101） |
| `#1534` | D3b：`mappingworkbenchcommandcontroller.cpp` 与 `paleomainwindow_status.cpp` 下沉（**`src/ui/workbench/ = 0`**） | -2（74） | -2（99） |
| `#1535` | D4：`qgs_audit_whitelist` 显式裁决（+85：`algorithms` 18 + QGIS 原生视图控件 67） | -61（13） | -85（14） |

## `qgs_audit_whitelist` 裁决口径与未豁免残留

已显式裁决入 `tools/layering_vocab.json` 的 88 条（原 3 条 + D4 新增 85 条）：
- `src/algorithms/**`（19，含既有 `specdrivenalgorithm.cpp`）：全部归属 `paleo_algorithms_qgs_obj` Processing 算法适配目标。
- `src/ui/{maptools,decorations,locator,edittools}/**`（21，含既有 `identifytool.{h,cpp}`）：原生 `QgsMapTool*` / `QgsMapDecoration` / `QgsLocatorFilter` / `QgsVertexMarker` 与编辑栏/撤销栈控件。
- `src/ui/layout/**` + `src/ui/layoutdesignershell.{h,cpp}`（14）：原生 `QgsLayoutDesignerInterface` / `QgsLayoutItemBaseWidget` / `QgsLayoutModel` / `QgsLayoutUndoStack` / `QgsLayoutExporter` 控件。
- `src/ui/datapreview/**`（19）：原生 `QgsMapCanvas` / `QgsRasterLayer` / `QgsVectorLayer` 预览标签页、TOC、识别与剖面控件。
- `src/ui/{attributetablepanel,layers,faults,pages/mappingreferencepanel,constraintdrawcontroller,typedconstraintdrawcontroller,paleoicons.cpp}`（15）：原生属性表、图层树/属性页、CAD 停靠框、参考画布与轻量 `paleo_ui_icons`（不引入 `paleo_qgis_map` 重依赖）。

**刻意未入白名单、如实留在基线的宿主接线残留（13 / 14）：**
`src/ui/paleomainwindow.cpp`、`paleomainwindow.h`（仅 spread）、`paleomainwindow_attach.cpp`、`paleomainwindow_attach_compose.cpp`、`paleomainwindow_attach_constraint.cpp`、`paleomainwindow_attach_data.cpp`、`paleomainwindow_attach_mapping.cpp`、`paleomainwindow_attach_predict.cpp`、`paleomainwindow_attach_shell.cpp`、`paleomainwindow_docks.cpp`、`paleomainwindow_sections.cpp`、`paleomainwindow_workbench.cpp`、`paleomainwindow_workbench_wells.cpp`、`ribbonpanels.cpp`。

## 实测待跟进的其他主干门禁（不在本批修改范围）

2026-12-21 于 `1f2ab5d1`（Windows `win-dev`，`--qgis-include vendor/osgeo4w/apps/qgis/include`）实测：
- `tools/check_giant_lib_sources.py`（exit 1）：`paleo_ui_shell` 相对基线 `d6ffc33269b5` 多出 12 个 `src/ui/workspace/*` 文件（`datatableview` / `imagerefview` / `map2dview` / `officedocumentview` / `stratigraphycorrview` / `workspaceviewloaders` 的 `.h`/`.cpp`），属于既有工作区视图拆分遗留。
- `tools/check_layering.py --transitive --strict`（exit 1）：
  - `ui_qtwidgets_notes`: `5 > 4`（新增记录 `ui/workspace/map2dview.cpp:5 -> qgis/map2dviewhost.h`）。
  - `heavy_edges`: `46 > 45`、`heavy_tus`: `39 > 36`（除既有链外，`qgis/compositionlayerops.cpp -> algorithms/faciesmapping/faciesqa.h -> candidateboundaries.h` 与 `qgis/mappingjobops.cpp -> algorithms/singlefactor/cartographicworkfile.h -> types.h` 在下沉期间把 `algorithms/` 重头引入 `src/qgis/`；后续应把纯值 DTO 抽离重头或改前置声明，将 `heavy_edges` / `heavy_tus` 收回基线以下）。
- `tools/check_docs_drift.py`（exit 0）：三项检查通过。
