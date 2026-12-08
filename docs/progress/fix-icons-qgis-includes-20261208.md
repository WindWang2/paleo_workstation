# fix: paleo_ui_icons 补 QGIS include（2026-12-08）

## 现象
Windows measure preflight：`paleoicons.cpp` → `qgsapplication.h` C1083。

## 原因
E8-0b 把 Icons 拆到 `paleo_ui_icons` 后只 PUBLIC 链了 `paleo_ui_deps`。
该 INTERFACE 挂的是裸 `qgis_gui` 库路径，**不传播** QGIS 头目录；头在 `paleo_qgis_core_deps`。

## 修复
改为 PUBLIC `paleo_qgis_iface`（= core_deps + ui_deps）。
