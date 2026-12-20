# P5：打破 paleo_ui ⇄ 子库 RESCAN（已收口，历史说明）

> **状态更新（2026-12-20，C4-3）：** 静态符号环（SCC）已归零，`tools/check_ui_rescan.py` 与空基线 `tools/ui-rescan-baseline.json` 已于 Phase C0-4 删除；两级共享库（11 `SHARED` + 7 生产 `MODULE` 插件）无环组装。以下仅保留历史说明。

## 现状（模块化栈至 P6）
下列 CMake 在支持 `LINK_GROUP:RESCAN` 的生成器上挂了静态符号环扫描：

- `paleo_ui` ⇄ `paleo_ui_seismic`
- `paleo_ui` ⇄ `paleo_ui_wellsection`
- `paleo_ui` ⇄ `paleo_ui_wellcomposite`
- `paleo_ui` ⇄ `paleo_ui_preview`

闸门：`tools/check_ui_rescan.py` + `tools/ui-rescan-baseline.json`（只缩不涨）。

## 为何本步未删除 RESCAN
去掉 RESCAN 需要把壳侧对子面板的硬符号依赖改为工厂/插件式注册，并在 **完整链接**（至少 GNU ld）上验证。当前执行环境无可用 QGIS 前缀，无法做链接实证；贸然删除会导致缺符号。

## 建议后续（需 CI/本地完整构建）
1. 为各子库面板引入窄工厂接口（app/shell 组装注册）。
2. 去掉子库对 `PaleoMainWindow` 私有符号的反向依赖。
3. 逐个删除 RESCAN 配对，`ninja`/`ld` 链接通过后 `check_ui_rescan.py --write-baseline` 收缩。
