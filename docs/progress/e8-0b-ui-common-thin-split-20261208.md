# E8-0b：公共 ui 小件薄拆（2026-12-08）

## 依据
[#1189](https://github.com/WindWang2/paleo_workstation/pull/1189) E8 RFC §4 / §6：wellsection 候选反向依赖仍挂在裸 `paleo_ui` 的 `PaleoIcons`、`PaleoNotify` 族、`WellComposite::PatternCatalog`；C2a seismic 亦引用 `PaleoNotify`。先做与 `paleo_ui_theme` 同类的 CMake 薄拆。

基线：叠 [#1178](https://github.com/WindWang2/paleo_workstation/pull/1178) tip `1258c845`（含 `paleo_ui_theme`）。

## 做法（只改 CMake + module-sources.json + 本文档）
| 新 STATIC | TU | PUBLIC 依赖 | 生产闭包 |
|---|---|---|---|
| `paleo_ui_icons` | `paleoicons.{cpp,h}` | `paleo_ui_theme` + `paleo_ui_deps`（QGIS GUI） | `paleo_ui` PUBLIC 链 |
| `paleo_ui_notify` | `paleonotify` + `notificationcenter` + `toastcard`（各 .cpp/.h） | `paleo_ui_theme` + `paleo_services`（ErrorHub）+ `Qt6::Widgets` | `paleo_ui` 与 `paleo_ui_seismic` PUBLIC 链 |
| `paleo_ui_patterns` | `patterncatalog.{cpp,h}` | `Qt6::Widgets` | `paleo_ui` PUBLIC 链 |

- 目录不挪；`errorhistorypanel` 仍留 `paleo_ui`。
- 从 `paleo-modules-ui.cmake` / `extra-wellcomposite.cmake` 去掉对应源行，改注释指向新 extra。
- `_paleo_extra_manifest` 顺序：`theme → icons → notify → patterns → seismic`（保证目标先于 seismic 存在）。
- 无 `* → paleo_ui` 回边；无新增 CMake 环。

## 链接图
```
paleo_ui_theme ──┬── paleo_ui_icons ──────────────┐
                 ├── paleo_ui_notify ──┐           │
                 │                     ├── paleo_ui_seismic ──┐
                 │                     │                      │
paleo_ui_patterns ─────────────────────┴──────────────────────┴──► paleo_ui
```
C3 只链 `paleo_ui_seismic` 时经 PUBLIC 可解析 Theme + Notify。未来 `paleo_ui_wellsection` 再 PUBLIC 链 icons/notify/patterns。

## 验收
- `python3 tools/check_module_sources.py --check` → 21 模块，清单一致，无跨模块重复
- `python3 tools/check_layering.py --link-audit` → 无环，跨模块 include 有显式边

## 盒子限制
完整 Qt/QGIS configure/ninja 未在本盒跑（与 C2a-theme 相同）。
