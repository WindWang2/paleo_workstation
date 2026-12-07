# Linux 受控 Python 强沙箱支持矩阵

本页描述 `paleo.python-sandbox-readiness.v1` 与 Linux 强沙箱后端的真实支持口径。
锁定快照以 `src/services/pythonprocess_linux_lock.h` 为唯一来源；本页只解释它，
不自行放行任何发行版或文件哈希。

## 支持范围

| 项目 | 要求 |
|---|---|
| 架构 | x86_64 |
| 内核 | 支持 user/PID/cgroup namespace、`memory.max`、`memory.swap.max`、`pids.max`、`cpu.max` |
| 用户会话 | 非 root；存在 `/run/user/<uid>/bus`，systemd user manager 可用 |
| 隔离工具 | `/usr/bin/bwrap`、`/usr/bin/systemctl`、`/usr/bin/systemd-run` |
| seccomp | `/usr/lib/libseccomp.so.2.6.0`，且符号与锁定快照一致 |
| 已锁定快照 | bubblewrap 0.12.0 + systemd 261 (261.2-1-arch)；bubblewrap 0.13.1 + systemd 262 (262.1-1-arch) |
| 资源限制 | MemoryMax/MemorySwapMax/TasksMax/CPUQuota/RuntimeMaxSec 在执行前和结束后复核 |

Ubuntu/Debian 默认路径或不同 libseccomp SONAME **不在当前支持矩阵内**。
它们会得到明确拒绝，不会退化为 trusted process，也不会跳过哈希校验。

## readiness 诊断

Linux readiness 在 `diagnostics.checks` 中分别报告：

- `bwrap`
- `systemdTools`
- `seccompLibrary`
- `helperHashMatched`
- `userManager`

`diagnostics.code` 与顶层 `code` 保持一致；任一必需项失败时 `ready=false`。
常见原因码：

- `python_linux_bwrap_missing`
- `python_linux_systemd_missing`
- `python_linux_seccomp_missing`
- `python_linux_helper_hash_mismatch`
- `python_linux_user_manager_missing`
- `python_linux_resource_limits_unenforced`

## 升级与重新锁定

系统升级改变任一锁定文件后，旧快照会 fail-closed。恢复支持的流程必须是：

1. 在目标宿主实际运行 readiness 与生成代码探针；
2. 复核 bwrap/systemd/libseccomp/共享库来源和哈希；
3. 更新 `pythonprocess_linux_lock.h` 的显式快照；
4. 重跑 `tst_pythonsandboxreadiness`、`tst_pythonprocess` 与真实执行车道；
5. 同步本页和 `README.md` 的支持口径。

禁止通过删除哈希、扩大目录信任范围或回退 trusted process 来“修复” readiness。
