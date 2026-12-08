# E7 第一刀：`paleo_workflow_stratigraphy`（2026-12-08）

## 摘要
按 #1190 RFC 落地：只改 CMake，把对比组 **15** 个 `.cpp`（5,125 行）+ 2 个 `Q_OBJECT` 头迁入新 STATIC `paleo_workflow_stratigraphy`；`paleo_workflow` **PUBLIC** 链子库。不挪目录、不改行为、不用 batchqueue 旁路语义。

## 源列表（与 RFC §4.1 一致）

### A `extra-data-service.cmake` → 子库（7）
- `stratigraphyworkflow.cpp`（+ `.h` AUTOMOC）
- `stratigraphyworkflow_edit.cpp` / `_versions.cpp`
- `stratigraphygeometry.cpp`
- `stratigraphyworkflow_settings.cpp` / `_templates.cpp`
- `stratigraphyworkflow_preview.cpp`

### B `extra-stratigraphy-web.cmake` → 子库（8）
- `stratigraphywebadapter.cpp` / `_anchor.cpp`
- `stratigraphysectionlinks.cpp`
- `stratigraphywebworkflow.cpp`（+ `.h` AUTOMOC）
- `stratigraphyworkflow_web.cpp` / `_seqref.cpp` / `_sequence.cpp` / `_crosswell.cpp`

## 链接
```
paleo_workflow_stratigraphy ──PUBLIC──► paleo_services / algorithms / io / store / domain
                                        Paleo::paleo_data_service / paleo_stratigraphy_service
                                        Qt6::Core
paleo_workflow ──PUBLIC──► paleo_workflow_stratigraphy
```
无 `paleo_workflow_stratigraphy → paleo_workflow` 边。

## 测例瘦链（3）
- `tst_stratigraphy_web_adapter` → `paleo_workflow_stratigraphy`
- `tst_stratigraphy_web_workflow` → `paleo_workflow_stratigraphy`
- `tst_stratigraphy_model` → `paleo_workflow_stratigraphy`
（`tst_stratigraphy_editing` 仍链 `paleo_ui`，未动）

## 盒子自检
- `python3 tools/check_module_sources.py --check` ✅（17 模块，含新键）
- `python3 tools/check_layering.py --link-audit` ✅
- **限制**：盒子无完整 Qt+QGIS configure / ninja / measure 墙钟；请 Windows 本机补跑
  `bash tools/measure_incremental.sh <build> src/workflow/stratigraphyworkflow_crosswell.cpp`

## 回滚
Revert 本 PR 即可。
