# fix: paleo_ui_shortcuts 薄库（2026-12-09）

## 现象
Windows measure preflight 链接 `tst_seismic_3d.exe`：
`LNK2019` 无法解析 `paleo::shortcuts::bindShortcut`，来自 `paleo_ui_seismic` 的 `seismicsectiondock_setup.cpp`。

## 原因
`shortcutcatalog.cpp` 仍在裸 `paleo_ui`。C3 瘦链测例只链 `paleo_ui_seismic`，MSVC 不会像 Linux RESCAN 那样回扫壳库。

## 修复
只改 CMake：新建 `paleo_ui_shortcuts` STATIC，挂 `shortcutcatalog`，`paleo_ui` 与 `paleo_ui_seismic` 都 PUBLIC 链它。
