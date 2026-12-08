# fix: measure 把 MSVC Hostx64 提前（2026-12-08）

Git Bash 仍会插入 `usr/bin`；仅在 PowerShell 侧剔 PATH 不够。
`tools/measure_incremental.sh` 在检测到 `VCToolsInstallDir` 时把
`bin/Hostx64/x64` 插到 PATH 最前，避免 FreeXL 命中 Unix `link`。
