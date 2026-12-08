# fix: measure 剔除 Git usr/bin（2026-12-08）

Git Bash 前置的 `usr/bin/link.exe` 会劫持 FreeXL 的 MSVC 链接。`paleo-dev.ps1 measure` 进入 MSVC 后、启动 bash 前从 PATH 去掉 `Git/usr/bin`。
