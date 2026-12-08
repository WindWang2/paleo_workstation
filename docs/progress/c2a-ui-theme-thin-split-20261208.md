# C2a-theme：`paleo_ui_theme` 薄拆（2026-12-08）

## 问题
C3 测例只链 `paleo_ui_seismic` 时，GNU ld 单遍扫描拉不进仍留在 `paleo_ui.a` 的 `paleotheme.o`，出现 `undefined reference to PaleoTheme::*`。`#1178` 的 RESCAN 组只救「仍链 `paleo_ui`」的消费者，救不了纯 seismic 测例。

## 做法（优先级 1）
1. 新增 STATIC `paleo_ui_theme`（`cmake/extra-ui-theme.cmake`）：`paleotheme.{cpp,h}` + `resources/paleo_fonts.qrc`；PUBLIC 链 `Qt6::Widgets`。
2. `paleo_ui` 与 `paleo_ui_seismic` 均 PUBLIC 链 `paleo_ui_theme`；从 `paleo_ui` 源列表移除 theme/fonts。
3. 切断 `paleotheme` → `PaleoDecorationTheme::setDark` 反向依赖：`isDark()` 改读 `PaleoTheme::currentTheme()`；`setDark` 兼容保留为空操作。
4. 保留 `paleo_ui` ⇄ `paleo_ui_seismic` 的 RESCAN（壳侧粘合环，与 Theme 无关）。
5. 更新 `cmake/module-sources.json`；`check_module_sources --check` / `check_layering --link-audit` 绿。

## 链接图（最终）
```
paleo_ui_theme  ←── paleo_ui_seismic  ←── paleo_ui（PUBLIC）
       ↑                  ↑
       └──── C3 测例只链 seismic 即可经 PUBLIC 传递拿到 Theme
```
无 `paleo_ui_seismic → paleo_ui` CMake 边；无 Theme 相关环。

## 盒子限制
完整 Qt/QGIS configure/ninja 未在本盒跑。玩具工程 `/workspace/pw-theme-link-toy`：只链 seismic → 缺 Theme 符号失败；再链 theme → 解析成功。

## C3 变基
`refactor/c3-seismic-test-links-20261208` 已变基到含本提交的 C2a tip；14 个测例继续只链 `paleo_ui_seismic`（不回退伞式 `paleo_ui`）。过时注释「Theme 在 paleo_ui」已改为指向 `paleo_ui_theme`。
