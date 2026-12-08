# E8-1：paleo_ui_wellsection CMake 第一刀（2026-12-08）

## 依据
- [#1189](https://github.com/WindWang2/paleo_workstation/pull/1189) E8 RFC：推荐方案 B（共享核 + 消费者）
- [#1192](https://github.com/WindWang2/paleo_workstation/pull/1192) E8-0b：`paleo_ui_icons` / `paleo_ui_notify` / `paleo_ui_patterns` 已拆（叠 #1178 theme+seismic）

基线：叠 #1192 tip `f6b8c3c6`。

## 做法（只改 CMake + module-sources.json + 本文档）
新 STATIC `paleo_ui_wellsection`，**不挪目录、不改行为**。

### 迁入源（17 cpp + Q_OBJECT 头）

| 原挂点 | 文件 |
|---|---|
| W `extra-wellsection` | `wellsectionstyle/scene/scene_columns/scene_images/scene_seismicgap/scene_faults/panel/panel_preferences/dialogs/fencewidget`（10） |
| E `extra-section-horizons` | `wellsection_horizons.cpp`（1） |
| M `extra-m2-…` | `wellsection_agentdisplay{.h,.cpp,_ops,_inspect}`（3 cpp + 头） |
| D `extra-data-service` | `pages/stratigraphysectionview{.cpp,.h,_overlay,_links}`（3 cpp + 头） |

显式 Q_OBJECT 头：`wellsectionscene.h`、`wellsectionpanel.h`、`fencewidget.h`、`wellsectiondialogs.h`（`agentdisplay.h` / `stratigraphysectionview.h` 已随对应挂点登记）。

### 留壳（仍 `paleo_ui`）
- `paleomainwindow_wellsection.cpp`
- `agentwellsectiondisplayadapter*` + `paleomainwindow_agent_wellsectiondisplay.cpp`
- `stratigraphypage*` 页壳、`horizonchipbar.cpp`

### PUBLIC 依赖
`paleo_ui_theme` + `paleo_ui_icons` + `paleo_ui_notify` + `paleo_ui_patterns` + `paleo_ui_deps` + `paleo_services` + `paleo_domain` + `paleo_store` + `paleo_workflow` + `paleo_linkage`

- 无 `paleo_ui_wellsection → paleo_ui` 回边；无 `→ paleo_ui_seismic`（跨域地震头均为 inline）。
- `paleo_ui` PUBLIC 链子库；另挂 `LINK_GROUP:RESCAN` 覆盖壳⇄子库静态符号环（与 C2a 同写法）。

## 链接图
```
paleo_ui_theme ──┬── paleo_ui_icons ──────────────┐
                 ├── paleo_ui_notify ──┐           │
                 │                     ├── paleo_ui_seismic ──┐
paleo_ui_patterns ─────────────────────┤                      │
                 │                     └── paleo_ui_wellsection ──► paleo_ui
                 └─────────────────────────────(+ deps/services/domain/store/workflow/linkage)
```

## 测试瘦链（≤1，稳妥）
- `tst_wellsection_imagetrack`：`paleo_ui` → `paleo_ui_wellsection`（只碰渲染核 + imagelod；经 PUBLIC 解析公共小件）
- `tst_wellsection_ui` / M2 / stratigraphy 测例：**不改**（仍含壳侧或跨域头）

## 验收
- `python3 tools/check_module_sources.py --check`
- `python3 tools/check_layering.py --link-audit`

## 盒子限制
完整 Qt/QGIS configure/ninja 未在本盒跑（与 C2a / E8-0b 相同）。

## 合并
- **Base = #1192 分支**（`refactor/e8-0b-ui-common-20261208`）。请先合 #1178 → #1192，再合本 PR（或保持 stack）。
- 建议下一刀：E8-2 继续评估 `tst_wellsection_ui` 瘦链。
