# Paleo Workbench

[![License: AGPL-3.0-only](https://img.shields.io/badge/License-AGPL--3.0--only-blue.svg)](LICENSE)

古地理/地质解释与编图工作台。Qt6 Widgets 桌面应用，vendored QGIS 4.2.x LTS 提供 GIS 底座（渲染/图层/CRS/编辑/符号化/布局），地质业务（井-震-平面联动、约束建模、AI 预测、验证、发布）由本项目实现。主程序与原生业务模块以 **C++20** 实现，不依赖 PyQGIS 或 Python GUI 作为主程序运行基础；开发工具链与用户显式启用的可选脚本功能（脚本控制台/REPL/MAMCL）使用独立 Python 环境；脚本与历史原件的边界详见 [docs/CPP_PRIMARY_BOUNDARY.md](docs/CPP_PRIMARY_BOUNDARY.md)。

## Quickstart

```bash
git clone https://github.com/WindWang2/paleo_workstation.git && cd paleo_workstation
./paleo-dev bootstrap    # preflight -> vendor deps -> selfcheck（尾跑，输出 map.png）
```

成功标志：`SELFCHECK OK` + `vendor/logs/map.png` 是一张真的地图。

**宿主要求**：Linux x86_64 或 Windows x86_64。当前 Linux 二进制闭包要求 glibc ≥ 2.43，较低版本宿主需在目标系统源码构建；Windows 依赖和运行库须使用同一条 Qt/QGIS 链。各路线的磁盘与工具链要求见 [BUILDING.md](BUILDING.md)。

**Linux 强沙箱快照**（`src/services/pythonprocess_linux_lock.h`）：代码只接受两套已经哈希锁定的宿主，不按发行版名称放行。其一是 bubblewrap 0.12.0 与 systemd 261 (261.2-1-arch)；其二是 bubblewrap 0.13.1 与 systemd 262 (262.1-1-arch)。两套都钉住 `/usr/lib/libseccomp.so.2.6.0`。bwrap、systemctl/systemd-run、libseccomp 缺失，或任一锁定文件哈希不符时，就绪检查给出对应原因并保持 fail-closed。不会为了覆盖更多发行版去掉哈希校验。完整支持矩阵、内核/cgroup 要求和 readiness 分项诊断见 [Linux 受控 Python 强沙箱](docs/linux-python-sandbox.md)。

## 开发入口

日常构建与测试统一走根目录预设，构建树在源码树内的 `.build/<preset>/`
（见 [BUILDING.md「统一构建预设」](BUILDING.md#统一构建预设)）：

```bash
cmake --preset linux-dev && cmake --build --preset linux-dev && ctest --preset linux-dev   # Linux
pwsh -File scripts/build.ps1 -Test                                                        # Windows
```

依赖引导（bootstrap）、自检（selfcheck）等仍走 `./paleo-dev`：

| verb | 作用 |
|------|------|
| `bootstrap` | preflight + vendor + 自动尾跑 selfcheck |
| `build` | ninja 增量构建（RelWithDebInfo，使用 `build/`；日常请用上面的统一预设） |
| `test` | `QT_QPA_PLATFORM=offscreen` ctest（使用 `build/`） |
| `selfcheck` | provider/srs.db/渲染 自检 → map.png |
| `clean-vendor [dep]` | 清 vendor 构建物（留下载包） |

构建/依赖/升级细节见 [BUILDING.md](BUILDING.md)；架构与评审决策见 [docs/PALEO_QGIS_PLAN.md](docs/PALEO_QGIS_PLAN.md)；C++ 主线与 Python 边界见 [docs/CPP_PRIMARY_BOUNDARY.md](docs/CPP_PRIMARY_BOUNDARY.md)。

构建与测试并行度上限为 8（统一预设已钉死；手工调用时 `cmake --build -j8`、
`ctest -j8 --output-on-failure`，Windows ctest 串行）。
独立 worktree 的 vendor 接线与 `QGIS_PREFIX` 见
[BUILDING.md 的 worktree 说明](BUILDING.md#独立-worktree-开发)。

## 地震层位窗聚类（Mock）

在「智能预测」选择当前层位、一个地震体及「地震层位窗聚类 → 分布图（Mock）」。
「层位文件」可直接选择 SMI DAT（X、Y、时间 ms、Inline、Crossline，含测网文件头）；
留空时自动使用工程中对应层位的原始数据或已有时间栅格。
原始 DAT 按每个有效点的道号和时间直接提取 ±12 ms 反射窗，无需先生成时间栅格。
均值振幅、RMS、过零率聚类后按原测网分辨率生成分布图，缺测位置保留为空值。
任务支持进度与取消，保存实际使用的原始文件快照及输入谱系；相类别映射仍是 Mock，需地质复核。

## Windows 开发

```powershell
./paleo-dev.ps1 bootstrap
./paleo-dev.ps1 build
./paleo-dev.ps1 test
```

已有本机依赖时，按 [Windows 环境说明](BUILDING.md#windows-本机开发localdeps-统一链方向-72)
配置同链 Qt/QGIS，再使用 `build` / `test`。不要混用不同 Qt 版本的头文件和运行库。

## 许可

本项目采用 [AGPL-3.0-only](LICENSE)；第三方组件归属与再分发条件见
[NOTICE.md](NOTICE.md) 和 [许可合规文档](docs/licensing.md)。随包许可文件位于
`share/paleo/licenses/`。当前正式外发仍受 Data_service/SBM/MAMCL 等未授权
组件阻断；Ranuts 文档编辑器（`office-editor` 载荷）按 #967 裁决仅内部使用、
同样不进正式外发包（`PALEO_ALLOW_UNLICENSED=1` 仅限内部诊断构建），详见合规文档的当前结论。

## 文档

[文档索引](docs/README.md) 汇总使用说明、数据契约和开发入口。
[TODOS.md](TODOS.md) 只登记未完成事项；历史任务书和执行账本见
[历史记录索引](docs/ledger-archive/README.md)。
