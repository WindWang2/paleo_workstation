# fix: MSVC 跳过 LINK_GROUP:RESCAN（2026-12-08）

## 现象
Windows `paleo-dev.ps1 measure` preflight 重跑 CMake 时 Generate 失败：
`Feature 'RESCAN' ... is not supported for the 'CXX' link language`
（影响 `paleo_app` 与所有经 `paleo_ui` INTERFACE 传递的测例）。

## 原因
`extra-ui-seismic.cmake` / `extra-ui-wellsection.cmake` 无条件把
`$<LINK_GROUP:RESCAN,...>` 挂进 `paleo_ui` 的 `INTERFACE_LINK_LIBRARIES`。
注释写「MSVC 退化为普通罗列」，但 CMake 3.27+ 在不支持时是硬错误。

## 修复
仅当 `CMAKE_CXX_LINK_GROUP_USING_RESCAN_SUPPORTED` 为真时挂接。
