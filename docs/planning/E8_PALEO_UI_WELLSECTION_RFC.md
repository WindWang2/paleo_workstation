# E8 RFC：下一包 `paleo_ui_wellsection`（连井剖面 + 地层对比剖面视图）

- 状态：**RFC（只文档）**。本文件不改 CMake、不改源码、不改测试；落地另开 PR，需用户拍板方案与时机。
- 取证基线：`origin/master` `9ffd714c`（#1177 合入后）。C2a 相关事实取自开放 PR [#1178](https://github.com/WindWang2/paleo_workstation/pull/1178)（tip `1258c845`，含 `paleo_ui_theme` 薄拆），C3 取自 [#1181](https://github.com/WindWang2/paleo_workstation/pull/1181)，Gate 取自 [#1179](https://github.com/WindWang2/paleo_workstation/pull/1179)。
- 范围来源：详案附录 A「C2a 后：E8 wellsection 下一包」；方案骨架 C2b / C2-wellsection「打包 `ui/wellsection/**` + `pages/stratigraphysectionview*`（共享核消费者）」「先画依赖图，先 RFC 再 cmake」。
- 数字口径：下文行数均为 `wc -l` 源文件行数，**不是**墙钟、不是编译耗时；本 RFC 未做任何构建或 measure。

## 0. 一句话结论

建议 E8 走 **方案 B「共享核 + 消费者」**：把 `src/ui/wellsection/**`（14 cpp）与 `src/ui/pages/stratigraphysectionview*`（3 cpp）共 **17 个 cpp**，按 C2a 模式只改 CMake 归入新 STATIC `paleo_ui_wellsection`；主窗/Agent 适配器/地层页壳 `stratigraphypage*` 留在 `paleo_ui`。

但与 C2a 不同，wellsection 候选还**反向**依赖了三类仍挂在裸 `paleo_ui` 的公共小件（`PaleoIcons`、`PaleoNotify` 族、`WellComposite::PatternCatalog`），而 C2a 的地震子库只撞上了 Theme + `PaleoNotify`。因此 E8 不能简单复制 C2a 的「RESCAN 一把梭」，建议在 E8-1 切分前先做一个**公共 ui 小件下沉**的前置切片（E8-0b），或明确接受「测试测例继续链 `paleo_ui`」。详见 §4、§6。

## 1. 候选源清单与当前挂点

### 1.1 建议迁入 `paleo_ui_wellsection`（17 cpp）

| 挂点 | 文件 | 行数 | 角色 |
|---|---|---:|---|
| W `cmake/extra-wellsection.cmake` | `src/ui/wellsection/wellsectionstyle.cpp` | 397 | 样式/模板/层段色板（`zoneColor`） |
| W | `src/ui/wellsection/wellsectionscene.cpp` | 822 | `wellsectionui::View` 等共享渲染核 |
| W | `src/ui/wellsection/wellsectionscene_columns.cpp` | 664 | 井道绘制（引用 `PatternCatalog`） |
| W | `src/ui/wellsection/wellsectionscene_images.cpp` | 243 | 图片道（引用 `services/imagelod`） |
| W | `src/ui/wellsection/wellsectionscene_seismicgap.cpp` | 393 | 井间地震缝（include 地震 inline 色标头） |
| W | `src/ui/wellsection/wellsectionscene_faults.cpp` | 126 | 断层叠绘 |
| W | `src/ui/wellsection/wellsectionpanel.cpp` | 1502 | 连井剖面 dock 面板 |
| W | `src/ui/wellsection/wellsectionpanel_preferences.cpp` | 107 | 面板偏好键 |
| W | `src/ui/wellsection/wellsectiondialogs.cpp` | 788 | 井集/道配置对话框 |
| W | `src/ui/wellsection/fencewidget.cpp` | 746 | 栅状图容器（Qgs 日志、catalog、SelectionContext） |
| E `cmake/extra-section-horizons.cmake` | `src/ui/wellsection/wellsection_horizons.cpp` | 85 | 连井叠地震层位（include 地震 inline 层位头）；C2a 已明确把它留在 `paleo_ui` |
| M `cmake/extra-m2-agent-wellsection-display-atoms.cmake` | `src/ui/wellsection/wellsection_agentdisplay.cpp` | 581 | 面板侧 Agent 显示原子 |
| M | `src/ui/wellsection/wellsection_agentdisplay_ops.cpp` | 611 | 同上 |
| M | `src/ui/wellsection/wellsection_agentdisplay_inspect.cpp` | 447 | 同上 |
| D `cmake/extra-data-service.cmake` | `src/ui/pages/stratigraphysectionview.cpp` | 979 | 地层对比产品路径中央视图（#1177 起） |
| D | `src/ui/pages/stratigraphysectionview_overlay.cpp` | 575 | 对比叠绘 |
| D | `src/ui/pages/stratigraphysectionview_links.cpp` | 547 | 人工连线编辑 |

Q_OBJECT 头（需随子库显式登记，防 AUTOMOC 漏扫，沿用 C2a 做法）：`wellsectionscene.h`（2）、`wellsectionpanel.h`、`fencewidget.h`、`wellsectiondialogs.h`（2）、`wellsection_agentdisplay.h`、`pages/stratigraphysectionview.h`。其中 `wellsection_agentdisplay.h` 已在 M 挂点显式登记；其余目前靠 cpp include 被 AUTOMOC 扫到。

### 1.2 建议留在 `paleo_ui`（壳侧粘合）

| 文件 | 行数 | 留壳理由 |
|---|---:|---|
| `src/ui/paleomainwindow_wellsection.cpp` | 629 | `PaleoMainWindow::` 成员实现；include 主窗、QGIS 画布、工程库、地震 dock |
| `src/ui/paleomainwindow_agent_wellsectiondisplay.cpp` | 21 | 主窗上的适配器工厂 |
| `src/ui/agentwellsectiondisplayadapter.cpp` / `_ops.cpp` | 785 / 390 | 调用 `WorkspaceDockDocuments::stateFor`（`workspacedockdocuments.cpp` → `paleomainwindow.h`），与 C2a 把 seismic Agent 适配器留壳同理 |
| `src/ui/pages/stratigraphypage*.cpp`（10 个） | 1511 | 地层对比**页壳**：持有 `StratigraphySectionView *m_section`，接 Ribbon/流程命令/workflow；不是渲染核 |
| `src/ui/horizonchipbar.cpp` | — | 只调用 `wellsection::zoneColor`，属壳侧小件 |

### 1.3 domain / workflow / services / qgis 同名源（不在 E8 范围）

`src/domain/wellsection*.cpp`、`src/workflow/wellsectionworkflow.cpp`、`wellsectionexport.cpp`、`src/services/*wellsection*`、`src/qgis/wellsectionmapband.cpp`、`src/metadata/wellsectionstore.cpp` 分属 `paleo_domain` / `paleo_workflow` / `paleo_services` / `paleo_qgis` / `paleo_store`，**不**进 ui 子库（与 12-07 方案「不把 domain/workflow 的 wellsection 源混进 UI 库」一致）。

## 2. 共享核：`wellsectionui` 与 `StratigraphySectionView`

- 共享核 = `wellsectionui` 命名空间内的 `RenderState` / `View`（`QGraphicsView`）/ `HeaderWidget`（`QWidget`，Q_OBJECT）/ `ColumnItem` / `GapItem` / `FaultOverlayItem`，定义在 `src/ui/wellsection/wellsectionscene.{h,cpp}` 及 4 个分域 TU，样式在 `wellsectionstyle.*`。
- 消费者一：`WellSectionPanel`（连井剖面 dock）——`wellsectionpanel.cpp:76` 构造 `wellsectionui::View`。
- 消费者二：`StratigraphySectionView`（地层对比中央面）——`stratigraphysectionview.h:186-201` 持有 `wellsectionui::RenderState`、`View*`、`HeaderWidget*`、`ColumnItem*`、`GapItem*`；`stratigraphysectionview.cpp:64,70` 构造二者。
- 方向单向：`StratigraphySectionView` 不 include `stratigraphypage*`；`src/ui/wellsection/**` 不 include `pages/stratigraphy*`。页壳 `stratigraphypage*` 4 个 TU（`stratigraphypage.cpp` / `_controls` / `_preview` / `_view`）include `stratigraphysectionview.h`。
- 推论：把 `ui/wellsection/**` 与 `pages/stratigraphysectionview*` 放进同一个子库，**不会**把地层页壳拖进子库；反之若只拆 `ui/wellsection/**`，`StratigraphySectionView` 会成为子库的外部消费者，且它本身还要用 `PaleoIcons`/`PaleoNotify`（见 §4），收益变小。

## 3. 与 C2a（`paleo_ui_seismic`）模式对照

| 维度 | C2a `paleo_ui_seismic`（#1178） | E8 `paleo_ui_wellsection`（建议） |
|---|---|---|
| 做法 | 只改 CMake 归属，不挪目录 | 同 |
| 挂点数 | A–I 共 9 个挂点，41 cpp | W/E/M/D 共 4 个挂点，17 cpp |
| 壳侧留存 | 主窗 `paleomainwindow_timedepth/sections`、Agent 适配器、`wellsection_horizons` | 主窗 `paleomainwindow_wellsection`、Agent 适配器、`stratigraphypage*` 页壳 |
| Agent 面板侧原子 | `seismicsection_agentdisplay`、`seismic3d*agent` 进子库 | `wellsection/wellsection_agentdisplay*` 进子库（同类） |
| Theme | 子库引用 `PaleoTheme` → 薄拆 `paleo_ui_theme`，两侧 PUBLIC 链 | 同样引用 `PaleoTheme`（93 处）→ **直接复用** `paleo_ui_theme`，前提是 #1178 已合入 |
| 其它公共小件 | 地震子库内 5 个 cpp 引用 `PaleoNotify`（`notifications/paleonotify.h`），C3 第一撮未单独处理 | 候选引用 `PaleoIcons`（3 个 cpp）、`PaleoNotify`（2 个 cpp）、`PatternCatalog`（`wellsectionscene_columns.cpp`） |
| 静态符号环 | `paleo_ui` ⇄ `paleo_ui_seismic`，在 `paleo_ui` 上挂 `LINK_GROUP:RESCAN` | 预期同样存在（壳侧 include 候选头并 new 面板）+ 上述公共小件反向依赖；**RESCAN 只救「同时链 paleo_ui」的消费者** |
| 跨域头 | — | 候选 include 地震 inline 头（`seismiccolormap.h`、`sectionhorizoncontrols.h`、`sectionhorizonrender.h`），见 §4.3 |
| 测试瘦链 | C3 第一撮 14 个地震测例改链子库 | 候选测试见 §5，多数还 include 壳侧头 |

## 4. include / 链接风险

### 4.1 候选 → 裸 `paleo_ui` 的公共小件（**主要风险**）

| 公共小件 | 当前位置 | 候选中引用者 | 自身上游依赖（按 include / 符号） | 下沉难度（静态判断） |
|---|---|---|---|---|
| `PaleoTheme` | master：`paleo_ui`；#1178 后：`paleo_ui_theme` | 11 个候选文件 | Qt Widgets | 已由 C2a 解决 |
| `PaleoIcons` | `cmake/paleo-modules-ui.cmake` → `paleo_ui` | `fencewidget.cpp`、`wellsectionpanel.cpp`、`stratigraphysectionview.cpp` | `PaleoTheme`、`QgsApplication::getThemeIcon` | 低～中：只多一个 QGIS 依赖 |
| `PaleoNotify` + `NotificationCenter` + `ToastCard` | `paleo-modules-ui.cmake` → `paleo_ui` | `wellsectionpanel.cpp:360`、`stratigraphysectionview.cpp:282` | `ErrorHub`（services）、`PaleoTheme`、`windowsizing_internal.h`（只 include Qt 头） | 中：3 个 TU 一组迁 |
| `WellComposite::PatternCatalog` | `cmake/extra-wellcomposite.cmake` → `paleo_ui` | `wellsectionscene.cpp`（include）、`wellsectionscene_columns.cpp:446,455` | Qt + `wellcompositetrack.h`（include 但 cpp 内未见其符号引用）；另被 `wellcomposite/trackpatterns.cpp` 使用 | 中：下沉后 `trackpatterns.cpp` 变成壳→公共件的消费者，方向仍单向 |

后果：
- 应用侧（仍链 `paleo_ui`）：与 C2a 相同，可用 RESCAN 组解决 GNU ld 单遍扫描；MSVC 不支持 RESCAN，C2a 注释写「预期无害」，**未在 Windows 实测**。
- 测试侧（只链 `paleo_ui_wellsection`）：RESCAN 无效，会出现 `undefined reference to PaleoIcons::* / PaleoNotify::* / PatternCatalog::*`，与 C3 当初撞 Theme 同类。
- 注意：C2a 地震子库也引用 `PaleoNotify`，但 #1181 描述的 14 个改链测例在 PR 说明中未报告 `PaleoNotify` 缺符号（可能是测例未拉入相关 TU，也可能尚未完整链接实测）；不能据此推断 wellsection 测例安全。

可选处理（按推荐顺序）：
1. **E8-0b 公共 ui 小件下沉**（推荐先做）：把 `PaleoIcons`、`PaleoNotify` 族、`PatternCatalog` 作为 `paleo_ui_theme` 的同类薄拆，或并入一个 `paleo_ui_common`。之后 E8-1 不再需要为这些小件加 RESCAN，C3 后续撮也能受益。
2. E8-1 直接切分 + RESCAN（与 C2a 同样写法），测试瘦链延后，测例继续链 `paleo_ui` 并按 Gate 写 `# paleo_ui_link_reason`。
3. 只拆「渲染核」小库（方案 C，见 §6）：渲染核只撞 `PatternCatalog` + Theme，风险面最小，但包体也最小。

### 4.2 壳 → 候选（子库被壳消费，正常方向）

| 壳侧文件 | include | 符号 |
|---|---|---|
| `src/ui/paleomainwindow_docks.cpp:693` | `wellsection/wellsectionpanel.h` | `new WellSectionPanel(...)` |
| `src/ui/paleomainwindow_sections.cpp:391` | `wellsection/wellsectionpanel.h` | `WellSectionPanel::linkedSeismicSectionRequested` |
| `src/ui/paleomainwindow_attach_validate.cpp:59` | `wellsection/wellsectionpanel.h` | `WellSectionPanel::wellIds` |
| `src/ui/paleomainwindow_wellsection.cpp` | `fencewidget.h`、`wellsectionpanel.h` | `WellSectionFenceWidget::`（3）、`WellSectionPanel::`（21） |
| `src/ui/agentwellsectiondisplayadapter*.cpp` | `wellsection_agentdisplay.h`、`wellsectionpanel.h` | Agent 显示原子 |
| `src/ui/horizonchipbar.cpp:68` | `wellsection/wellsectionstyle.h` | `wellsection::zoneColor`（定义在 `wellsectionstyle.cpp`） |
| `src/ui/pages/stratigraphypage.cpp` / `_preview.cpp` / `_controls.cpp` / `_view.cpp` | `stratigraphysectionview.h` | 经 `m_section->…` 调用 `StratigraphySectionView` 方法并连接其信号 |

这些都由 `target_link_libraries(paleo_ui PUBLIC paleo_ui_wellsection)` 满足。候选自身**不**引用 `PaleoMainWindow` / `WorkspaceDockDocuments` / `StratigraphyPage`（已 `rg` 核对为 0），所以 CMake 目标图不会出现 `paleo_ui_wellsection → paleo_ui`。

### 4.3 跨域头：候选 include 地震头

- `wellsection_horizons.cpp` → `ui/seismicsection/sectionhorizoncontrols.h`、`sectionhorizonrender.h`（后者 → `sectionhorizonbands.h`）。
- `wellsectionscene_seismicgap.cpp`、`wellsectionpanel.cpp` → `../seismicsection/seismiccolormap.h`（→ `seismic3d/seismic3d_internal.h`）。
- 这些头内的函数均为 `inline` 或类内定义，无 Q_OBJECT；因此**只是 include 依赖，不产生对 `paleo_ui_seismic` 的链接依赖**。E8 不需要 `paleo_ui_wellsection → paleo_ui_seismic` 链接边。
- 代价：地震这些头一改，wellsection 的 3 个 TU 也会重编；若将来要隔离，可把这几个 inline 头挪到 `src/ui/common/`（目录治理另议，E8 不做）。

### 4.4 下游依赖（候选 → 功能层）

| 依赖 | 来源 | 归属 |
|---|---|---|
| `domain/wellsection.h`、`domain/mappinghorizons.h`、`domain/faciesclassification.h`、`domain/seismic/*` | scene/style/panel/sectionview | `paleo_domain` |
| `workflow/wellsectionworkflow.h`（`fencewidget.cpp:369`）、`workflow/wellsectionexport.h`（`exportTopsCsv`） | fence / panel / sectionview | `paleo_workflow` |
| `services/imagelod.h`（`FullImageCache`） | scene_images | `paleo_services` |
| `services/agentwellsectiondisplayaccess.h` | wellsection_agentdisplay* | services 头 |
| `metadata/wellsectionstore.h`（UI_LAYER_PLAN 白名单） | fencewidget | `paleo_store` |
| `linkage/selectioncontext.h`（`setSelection` 非 inline） | panel / fence | `paleo_linkage` |
| `catalog/datacatalog.h`（指针传给 workflow） | fencewidget | `paleo_store` |
| `<qgsmessagelog.h>` | fencewidget | QGIS（经 `paleo_ui_deps`） |

建议子库链接：`paleo_ui_theme`、`paleo_ui_deps`、`paleo_services`、`paleo_domain`、`paleo_store`、`paleo_workflow`、`paleo_linkage`（C2a 子库未显式写 `paleo_linkage`；E8 是否需要以实测链接为准，能 PRIVATE 则 PRIVATE）。

### 4.5 其它

- 资源：候选不引用 `.qrc`；`paleo_fonts.qrc` 已随 `paleo_ui_theme`。
- 清单：新 extra 文件必须登记进根 `CMakeLists.txt` 的 `_paleo_extra_manifest`（`paleo_validate_extra_manifest` 双向核对）；`cmake/module-sources.json` 需用 `tools/check_module_sources.py` 刷新（master 现为 16 个模块；#1178 新增 theme/seismic 后为 18，E8 再加 wellsection 后为 19）。
- `check_layering.py --link-audit` 需在拓扑变化后重跑。
- Gate（#1179）G1：新增具名 `paleo_ui_<domain>` 不报；若某候选回挂裸 `paleo_ui` 则 NOTE。Gate 的 `--seismic-enforce` 只针对地震路径，E8 不涉及。

## 5. 相关测试与瘦链候选（C3 后续撮参考）

| 测例 | 当前 LIBS | 直接 include 的 ui 头 | 瘦链判断 |
|---|---|---|---|
| `tst_wellsection_imagetrack` | `paleo_ui` | `ui/wellsection/wellsectionscene.h` | **首选**：只碰渲染核；受 `PatternCatalog`/Theme 约束 |
| `tst_wellsection_ui` | `paleo_ui` | fence/dialogs/panel/scene + `paleotheme.h` + `qgis/wellsectionmapband.h` | 候选：需确认 `paleo_qgis` 与公共小件 |
| `tst_sectionhorizons` | `paleo_ui paleo_workflow Paleo::paleo_data_service` | 另含 seismicsection、`datapreview/previewsectionpanel.h` | 不适合第一撮 |
| `tst_m2_wellsection_display_native` | `paleo_workflow paleo_ai paleo_ui` | 含 `agentwellsectiondisplayadapter.h`（壳侧） | 不适合 |
| `tst_m2_wellsection_display_lifecycle` | `… paleo_ui paleo_store` | 含适配器 + `workspacedockdocuments.h` | 不适合 |
| `tst_stratigraphy_editing` | `paleo_ui paleo_workflow paleo_services Paleo::paleo_stratigraphy_service` | 含 `stratigraphypage.h`、`wellcompositepanel.h` | 不适合 |
| `tst_chips` | `paleo_ui` | `horizonchipbar.h` + `wellsectionstyle.h` | 仅因 `zoneColor` 依赖子库，仍需壳侧 horizonchipbar |
| `tst_ui` / `tst_sectionlifecycle` / `tst_startupdatabases` / `tst_realprojectacceptance` | 伞式或含 `paleo_ui` | 主窗/多域 | 不适合 |

## 6. 方案对比

| 方案 | 内容 | cpp 数 | 优点 | 缺点 / 风险 |
|---|---|---:|---|---|
| **A** 只拆 `ui/wellsection/**` | 14 cpp | 14 | 目录边界最清晰，挂点 W/E/M | `StratigraphySectionView` 留壳，成为子库外部消费者；#1177 共享核红利只吃一半 |
| **B** 共享核 + 消费者（**推荐**） | A + `pages/stratigraphysectionview*` | 17 | 连井 dock 与地层对比中央视图同库；页壳不进核；与方案骨架 C2b 描述一致 | 同样撞 §4.1 三类公共小件；挂点多一个 D（`extra-data-service.cmake`） |
| **C** 无页壳渲染核 `paleo_ui_wellsection_render` | `wellsectionscene*.cpp` + `wellsectionstyle.cpp` | 6 | 体量最小；只撞 Theme + `PatternCatalog`；可作 spike | `HeaderWidget`/`View` 仍是 QWidget/QGraphicsView，并非「无 QWidget」；面板/对话框/fence/对比视图都留壳，增量收益有限 |

推荐：**B**。若 §4.1 的公共小件下沉短期不可接受，则先做 **C** 作为低风险 spike，验证 AUTOMOC 与 `PatternCatalog` 下沉，再扩到 B。

## 7. 建议 PR 切片

| 序 | PR | 内容 | 前置 |
|---|---|---|---|
| 0 | 本 RFC | 文档 | — |
| 1 | **E8-0b 公共 ui 小件下沉**（推荐，亦可并入 E8-1 视实测） | `PaleoIcons`、`PaleoNotify`+`NotificationCenter`+`ToastCard`、`PatternCatalog` 薄拆到公共子库（`paleo_ui_theme` 同类或新 `paleo_ui_common`）；只改 CMake + 必要的反向依赖切断 | #1178（`paleo_ui_theme`）合入 |
| 2 | **E8-1 `refactor(cmake): introduce paleo_ui_wellsection`** | 方案 B，17 cpp 迁入；`paleo_ui` PUBLIC 链；必要时 RESCAN；刷新 `module-sources.json`；登记 extra manifest | E8-0b 或接受测试不瘦链；#1178 合入 |
| 3 | **E8-2 测试瘦链**（C3 后续撮） | 先 `tst_wellsection_imagetrack`，再评估 `tst_wellsection_ui` | E8-1 + E8-0b |
| 4 | Gate 扩展（可选） | 为 `src/ui/wellsection/**`、`pages/stratigraphysectionview*` 增加类似 `--seismic-enforce` 的域断言 | E8-1 |

每个切片独立 PR、不混行为变更、不自动合并。

## 8. CMake 源清单草案（注释级，**不落地**）

```cmake
# ---- 草案：cmake/extra-ui-wellsection.cmake（E8-1，未落地）----
# 需登记进根 CMakeLists.txt _paleo_extra_manifest。
# add_library(paleo_ui_wellsection STATIC)
#
# target_sources(paleo_ui_wellsection PRIVATE
#   # ---- W extra-wellsection.cmake ----
#   src/ui/wellsection/wellsectionstyle.cpp
#   src/ui/wellsection/wellsectionscene.cpp
#   src/ui/wellsection/wellsectionscene_columns.cpp
#   src/ui/wellsection/wellsectionscene_images.cpp
#   src/ui/wellsection/wellsectionscene_seismicgap.cpp
#   src/ui/wellsection/wellsectionscene_faults.cpp
#   src/ui/wellsection/wellsectionpanel.cpp
#   src/ui/wellsection/wellsectionpanel_preferences.cpp
#   src/ui/wellsection/wellsectiondialogs.cpp
#   src/ui/wellsection/fencewidget.cpp
#   # ---- E extra-section-horizons.cmake（C2a 留在 paleo_ui 的那一个）----
#   src/ui/wellsection/wellsection_horizons.cpp
#   # ---- M extra-m2-agent-wellsection-display-atoms.cmake（面板侧 Agent 原子；adapter 留壳）----
#   src/ui/wellsection/wellsection_agentdisplay.h
#   src/ui/wellsection/wellsection_agentdisplay.cpp
#   src/ui/wellsection/wellsection_agentdisplay_ops.cpp
#   src/ui/wellsection/wellsection_agentdisplay_inspect.cpp
#   # ---- D extra-data-service.cmake（地层对比中央视图；stratigraphypage* 页壳留 paleo_ui）----
#   src/ui/pages/stratigraphysectionview.cpp
#   src/ui/pages/stratigraphysectionview.h
#   src/ui/pages/stratigraphysectionview_overlay.cpp
#   src/ui/pages/stratigraphysectionview_links.cpp
# )
#
# # Q_OBJECT 头显式登记（防 AUTOMOC 漏扫）
# target_sources(paleo_ui_wellsection PRIVATE
#   src/ui/wellsection/wellsectionscene.h
#   src/ui/wellsection/wellsectionpanel.h
#   src/ui/wellsection/fencewidget.h
#   src/ui/wellsection/wellsectiondialogs.h
# )
#
# target_include_directories(paleo_ui_wellsection PUBLIC ${CMAKE_SOURCE_DIR}/src)
#
# # 禁止链回 paleo_ui。公共小件（icons/notify/patterncatalog）若已下沉，改为链对应公共子库。
# target_link_libraries(paleo_ui_wellsection PUBLIC
#   paleo_ui_theme paleo_ui_deps paleo_services paleo_domain paleo_store paleo_workflow)  # paleo_linkage 视实测
#
# target_link_libraries(paleo_ui PUBLIC paleo_ui_wellsection)
#
# # 若公共小件未下沉且 GNU ld 报 undefined reference：沿用 C2a 的 RESCAN（只挂 paleo_ui 上）
# # set_property(TARGET paleo_ui APPEND PROPERTY INTERFACE_LINK_LIBRARIES
# #   "$<LINK_GROUP:RESCAN,$<TARGET_FILE:paleo_ui>,$<TARGET_FILE:paleo_ui_wellsection>>")
#
# 失败排查下一条：
#   ninja -t explain paleo_ui_wellsection
#   ninja -t targets all | rg 'paleo_ui_(wellsection|theme|seismic)'
#   nm -C libpaleo_ui.a | rg 'PaleoIcons::|PaleoNotify::|PatternCatalog::'   # 公共小件是否仍在裸 paleo_ui
#   python tools/check_module_sources.py --check
#   python tools/check_layering.py --link-audit
```

旧挂点需同步删行并留注释（C2a 做法）：`extra-wellsection.cmake:14-25`（保留 `paleomainwindow_wellsection.cpp`）、`extra-section-horizons.cmake:3` 中的 `wellsection_horizons.cpp`、`extra-m2-agent-wellsection-display-atoms.cmake:12-15`（保留 16-19 的 adapter 与主窗粘合）、`extra-data-service.cmake:82`。

## 9. 验收口径（落地 PR 用，本 RFC 不执行）

- Windows 本机可 configure + 编译（`PALEO_JOBS=4`）。
- `python tools/check_module_sources.py --check`、`python tools/check_layering.py --link-audit` 绿。
- 增量：`bash tools/measure_incremental.sh build src/ui/wellsection/wellsectionscene_columns.cpp <日志>`（#1180 合入后可看按 target 摘要）；对照 E8 前后 `paleo_ui` 归档/链接步骤。无实测不写数字。
- 行为：`tst_wellsection_ui`、`tst_wellsection_imagetrack`、`tst_stratigraphy_editing`、M2 连井显示测例绿；连井 dock 与地层对比中央视图显示不变。

## 10. 非目标

- 本 PR 不落任何切分代码、不改 CMake、不改测试。
- 不挪 `src/ui/**` 目录；不改连井/对比渲染语义；不改 open/promote、空条契约（E4）、对比面→可关文档（E5）。
- 不把 `stratigraphypage*` 页壳、主窗 TU、Agent 适配器塞进子库。
- 不把 domain/workflow/services/qgis 的 wellsection 源混进 ui 子库。
- 不做 `wellcomposite`（41 cpp）整体拆包；只讨论 `PatternCatalog` 作为公共小件。
- 不处理 E7 `paleo_workflow_stratigraphy`（另有 RFC）。
- 不引入 PCH、Unity、运行时插件。

## 11. 待拍板

1. E8 选方案 B 还是先做方案 C spike？
2. 是否先做 E8-0b 公共 ui 小件下沉（`PaleoIcons` / `PaleoNotify` 族 / `PatternCatalog`）？
3. E8 与 E7（workflow 拆包）谁先落地？（详案开放问题 6）
