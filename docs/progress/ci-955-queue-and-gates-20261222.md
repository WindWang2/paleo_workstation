# #955 修复批：CI 并发队列饥饿、脚本自测沙箱/跨平台、首轮与重跑证据留存

日期：2026-12-22
分支：`codex/issue-955-ci-queue-and-gates`（栈在 PR6 `codex/issue-980-test-org-batch36` `114ea604` 之上；`C4576` 修复与 `make_appimage_selftest` 修复分别已在 PR5 `719f3079` / PR3 `3f27cb0f` 中，本分支直接继承）

> 里程碑定位：`Refs #955`（**非 `Closes`**）。#955 第 1 条验收是「同一基线上 `lint`、`linux`、四个 `windows-shard`、聚合 `windows` 和 `ci-gate` 全部成功」。截至本台账落盘，托管 GitHub Actions 存在 **197 个 `queued` 积压 run**（只读 API 实测；master 最后一次 `success` CI 停在 2026-10-15），且 Linux 车道仍有约 30–40 个非豁免 C++ 测试失败（此前首轮 `FAIL!` 明细被后续 `-L core` 轮次覆盖删除，真实明细须待本 PR 的证据留存修复跑上 CI 后才能取回，**不猜测、不扩 redset**）。用户对本任务仅授权**只读**查询 CI 排障 #955，未授权取消积压 run 或执行 CI API 写操作。因此本 PR 只交付本地可实证且直接命中根因的一批确定性修复，并把托管 CI 全绿留作 #955 未闭合验收项。

## 根因实证与本批/前序批修复归属

1. **队列饥饿与 24h 整点超时（PR7 本批修）**
   - 只读 API 实测（2026-12-22）：`status=queued` 的 workflow run **197 个**，`in_progress` run 仅 2 个、其中真正在 runner 上跑的 job 约 5 个；典型 run（`50783173571`）的 `windows-shard (2)` 排队约 21.6 小时后才上 runner，另有 run（`50587591650`）多个分片在精确 **24h00m00s** 被系统以 `runner_name` 为空的 queued 超时杀掉。
   - 根因：`ci.yml` 原 concurrency 为 `group: ci-${{ github.ref }}-${{ github.event_name == 'pull_request' && 'pr' || github.sha }}`、`cancel-in-progress: ${{ github.event_name == 'pull_request' }}` —— master 每次直推按 sha 新起独立并发组且永不取消旧 run，FIFO 队列持续积压，master 每个提交的新鲜度也落后于最新代码。
   - 修复：`group: ci-${{ github.ref }}`、`cancel-in-progress: ${{ github.event_name != 'merge_group' }}`，更新 `#75` 注释说明实证（master 新提交包含旧提交，跑最新一次比积压全跑更有价值；`merge_group` ref 每批唯一且不取消；不同 PR 的 `refs/pull/<N>/merge` 互不相同、互不取消；同一 PR 新 push 只取消该 PR 旧 run，防止迭代自身制造积压）。
   - **边界如实披露**：修改 `ci.yml` 对未来新触发的事件生效；**已经排在队列里的 197 个历史 queued run 不会因为修改 YAML 自动消失**，仍需用户手动取消（或明确授权）或等其自然满 24h 超时清理。
2. **Windows 分片构建唯一编译错误 `C4576`（已在 PR5 修复，PR7 继承）**
   - 今日实测 `windows-shard (4)`（job `156970392749`）与早前 `windows-shard (3)`（job `156094189786`）完整日志，`ninja -k 0` 下唯一编译错误均为 `tests/io/tst_areamodel.cpp:52` 的 C99 复合字面量 `(const char*[]){"Top","Mid","Base"}[i]`（MSVC `C4576`），挡住共享批 runner。
   - PR5 已改为标准局部 `const char *const kBoundaryNames[3]`（纯语法符合性，语义零变化），并在 PR5、PR7 本机各实跑 `tst_areamodel` 验证通过。
3. **Windows OSGeo4W 钉版漂移现状（已由前置 PR 落盘，本批复核）**
   - issue 正文列出的 Qt `6.11.3-1` / `python3-six` / `pytz` / `dateutil` / `libpq` / `openjpeg` 钉版已由 #1043/#1176/#1186 更新进 `vendor/manifest.json`；今日 Windows CI 分片日志显示依赖安装通过并进入 `ninja` 全量编译（失败点是 `C4576` 源码语法而非装包/钉版校验失败）。本机 `osgeo4w` / `pin_osgeo4w` / `ci_gate_rules` / `ci_scripts` 等 ctest 项全部 PASS（见下）。托管 Windows CI 依赖步骤的最终绿灯仍需 runner 实际排上槽后观测。
4. **`ci_ctest_gate_selftest` 与 `python -I` 导入失败（PR7 本批修）**
   - Linux CI 报 `tools/check_env_redset.py:42 import build_gate_common as cmake_scan → ModuleNotFoundError`，导致 `ci_ctest_gate.sh` 因「缺少有效的本轮 CTest 测试记录」早退、自测预期的重跑未发生。
   - 根因一：`tools/test_ci_ctest_gate.py` 的 `FILES` 拷了 `check_env_redset.py` 却漏拷它 import 的 `tools/build_gate_common.py`。
   - 根因二：`python -I`（isolated）下 `sys.path` 不含脚本所在目录，`check_env_redset.py`、`check_test_modules.py`、`test_ci_ctest_gate.py` 直接 `import build_gate_common` 失败。
   - 修复：三脚本在 import 前 `sys.path.insert(0, str(Path(__file__).resolve().parent))`；`test_ci_ctest_gate.py` 的 `FILES` 补 `"tools/build_gate_common.py"`。
5. **`build_ps1_selftest` 在 Linux pwsh 调 `cmd.exe`（PR7 本批修）**
   - 原 `build_ps1_selftest.ps1` 用 `cmd.exe /d /c mklink /J`、`Join-Path ... 'nested\inner.txt'` 反斜杠路径，`scripts/build.ps1` 的 `Remove-BuildTree` 用 `cmd.exe /d /c rmdir` 删 junction —— Linux 无 `cmd.exe`。
   - 修复：`scripts/build.ps1` 非 Windows（`$env:OS -ne 'Windows_NT'`）分支用 `[IO.Directory]::Delete($link)` / `[IO.File]::Delete($link)` 非递归解除链接本身（不进入目标目录），Windows 分支保持 `cmd rmdir` 不变；`build_ps1_selftest.ps1` 非 Windows 分支改用 `New-Item -ItemType SymbolicLink`（Windows 仍走 junction 原路径），路径拼接全用 `Join-Path`。
6. **`make_appimage_selftest`（已在 PR3 修复，PR7 继承）**
   - PR3 已补 `prefix/share/doc/qgis/copyright` 合成夹具、内部探针显式 `--allow-unlicensed` 与**不带豁免的正式包负对照断言**（含 `SBM` 必须拒绝），与本批无文件冲突，本分支直接继承。
7. **首轮 JUnit / `FAIL!` 日志 / 重跑证据被覆盖丢失（PR7 本批修，命中 #955 验收第 3 条）**
   - 实证：`ci_ctest_gate.sh` 原先在**崩溃早退检查之后**才快照 `ctest-junit-initial.xml`；首轮出现 `SEGFAULT`（如 `tst_k1_trace_inversion_pi`）就在快照前 `exit 1`。随后 `ci.yml` 的 `Test (full-stack umbrella tests)`（`if: ${{ !cancelled() && steps.build.outcome == 'success' }}`，前步失败也跑）执行 `-L core` 轮，`ci_ctest_gate.sh` 开头删光 `qtest-first-run/*.txt` 并覆盖 `ctest-junit.xml`。下载 3 份历史 `test-logs-linux` artifact 均只剩 `-L core` 全绿的 20 个测试 JUnit 和残留 `LastTestsFailed.log` 测试名（无 `FAIL!` 明细）。这解释了 #955 原文「当前日志明细不足，不应猜测失败测试名」。
   - 修复：
     - `ci_ctest_gate.sh` 按选择器参数生成 `lane_slug`，在每轮 `ci_ctest_gate.sh` 调用时建独立目录 `build/Testing/ci-gate-evidence/<lane_slug>/`；第一轮 `./paleo-dev test` 一结束**立即**（在任何崩溃早退 / redset 早退 / 下一轮清理覆盖之前）拷贝 `first-run-ctest.log`、`first-run-junit.xml`、`first-run-failed.log`、`qtest-first-run/`，并维护既有 triage 使用的 `FirstRunFailed.log`（仅首轮 `rc==8` 写，绿则清旧残留）与 `ctest-junit-initial.xml`。
     - 串行重跑改为 `2>&1 | tee "$evidence_dir/rerun-ctest.log"` 并取 `rc2=${PIPESTATUS[0]}`（保留真实重跑退出码不被 `tee` 吞掉），另存 `rerun-junit.xml` 与 `rerun-failed.log`（在重跑全过清理 `LastTestsFailed.log` 前拷贝）。
     - `ci.yml` 原 `Stage test diagnostics` / `upload-artifact` 已上传整个 `build/Testing/`，故 `ci-gate-evidence/` 自动进入 `test-logs-linux` artifact，无需改上传配置；known-reds 判定、崩溃不重跑语义、`ci_gate_rules` 不变量保持不变。
     - `tools/test_ci_ctest_gate.py` 增加首轮/重跑 JUnit 与日志文件内容断言，且沙箱补齐 `build_gate_common.py` 后可在 `python -I` 下自包含运行。

## 本地验证（实测命令与结果）

环境：Windows 11 / MSVC 2022 RelWithDebInfo（`.build/win-dev`）+ 本机 WSL `Ubuntu`（bash + python3）真 Linux bash 环境。

1. **`python -I` 隔离模式直测（证明 `sys.path` 根因修复生效）**：
   - `python -I -B tools/check_test_modules.py --check` → rc=0；
   - `python -I -B tools/check_env_redset.py --selftest` → rc=0。
2. **Python 静态源码闸 71/71 PASS**：`run_all_static_gates.py <w> pr7-static` rc=0（ci.yml Source gates 全量 + `ci_gate_rules --check-consistency` / `--selftest` + `error_api` + `layering` + `file_budget` + `qgis_spread` 等全部通过；`docs_drift`、`ci_known_reds` 亦在其中）。
3. **真 ctest 脚本闸 97/97 PASS**：`run_script_ctests_generic.py`（全部非 `tst_` 脚本项，`ctest -N` 核实匹配 97/97，`ctest -j1 --output-on-failure --timeout 300`）→ **97 passed / 0 failed out of 97**（Total Test time **131.70s**，rc=0）。其中点名相关项：
  - build_ps1 相关：`build_ps1_selftest` (Passed    1.53 sec)、`build_ps1_windows_compat` (Passed    1.12 sec)
  - ci_gate_rules 相关：`ci_gate_rules` (Passed    0.12 sec)、`ci_gate_rules_selftest` (Passed    0.53 sec)
  - osgeo4w 相关：`pin_osgeo4w_selftest` (Passed    0.18 sec)、`osgeo4w_offline_selftest` (Passed    0.91 sec)、`osgeo4w_lock` (Passed    0.12 sec)
  - pin_osgeo4w 相关：`pin_osgeo4w_selftest` (Passed    0.18 sec)
   （注：本机 Windows 上 `ci_ctest_gate_selftest` 同时验证了改后的 `ci_ctest_gate.sh` 在 Windows Git Bash 下能正确跑通首轮/重跑与证据断言、`test_ci_ctest_gate.py` 沙箱自包含；`build_ps1_selftest` 在 Windows PowerShell 下走 Windows junction 分支通过。）
4. **`tst_areamodel.cpp` C++ 编译与运行直测**：`/Zs` 隔离语法检查通过；`cmake --build` 对应物理目标 `0`（增量 wall **1.61s**）；`ctest -j1 -R ^tst_areamodel$ -LE perf` → **rc=0**，`100% tests passed, 0 tests failed out of 1`，wall **7.38s**（`C4576` 修复在 MSVC 下编译与运行双绿）。
5. **WSL Ubuntu 真 Linux bash 冒烟（对真实工作树 `tools/ci_ctest_gate.sh` 原样执行）**：
   三分支全部按预期通过（WSL stdout 实测原文）：
   ```
   BRANCH1 rerun_pass + evidence OK
   BRANCH2 rerun_fail rc=8 PIPESTATUS OK
   BRANCH3 crash-early-exit evidence preserved OK
   ALL_WSL_REAL_TREE_PR7_CHECKS_PASSED
   ```
   - 分支 ① `rerun_pass`：脚本 exit 0，证据目录内 `first-run-junit.xml`（`sample_130` 为 fail、`sample_002` 为 pass）、`rerun-junit.xml`（`sample_130` 为 pass）、`first-run-ctest.log`、`rerun-ctest.log`、`qtest-first-run/sample_130.txt` 全部在盘且内容断言通过；
   - 分支 ② `rerun_fail`：脚本 exit **8**（证明 `PIPESTATUS[0]` 未被 `tee` 的 0 吞掉），`rerun-failed.log` 非空；
   - 分支 ③ 首轮 `SEGFAULT` 崩溃：脚本早退 exit **1**，`first-run-junit.xml`、`first-run-ctest.log`（含 `sample_130`）、`first-run-failed.log` 均在崩溃早退前快照成功。
6. **零基线/豁免扩张机械核验**：相对 PR6 基点 `114ea604`，`docs/ci/known-reds.json`、`tools/env_redset.json`、`tools/documented_redset.json`、`qskip`/`file-budget`/`error-api`/`layering`/`qgs-audit` 基线 **git diff 全部为空**（脚本断言强制检查）。

## #955 验收标准逐条状态

| #955 验收标准 | 当前状态 |
|---|---|
| 同一基线上 `lint`、四个 `windows-shard`、聚合 `windows`、`linux` 和 `ci-gate` 全部成功 | **未观测到，未宣称完成（故 `Refs`）**。PR7 修掉的是已查明的结构性根因（concurrency 队列饥饿、`C4576`、`ci_ctest_gate_selftest` 沙箱/import、`build_ps1_selftest` 跨平台、`make_appimage_selftest`（PR3）、证据丢失）。仍需：(a) 清理/超时消化 197 个历史 queued 积压（超出只读 CI 权限）；(b) PR7 跑上 Linux runner 后从保留的 `ci-gate-evidence` 取出剩余约 30–40 个非豁免 C++ 失败的真实 `FAIL!` 明细并逐个根因修复（其中含 `tst_k1_trace_inversion_pi` SEGFAULT，崩溃按规则不重跑直接判红） |
| Windows 依赖安装结果与清单一致，缺包和版本漂移均能被明确报告 | 钉版已由 #1043/#1176/#1186 更新进 `vendor/manifest.json`；本机 `osgeo4w` / `pin_osgeo4w` 锁文件/钉版闸 PASS，今日 Windows CI 已越过依赖安装进入编译（唯一编译错误 `C4576` 已在 PR5 修复）。缺包/版本漂移检查逻辑由既有 `paleo-dev.ps1` / `check_osgeo4w_lock.py` 把守，托管 Windows 分片全绿待 runner 实测 |
| 保留完整 JUnit、首轮失败与重跑日志，便于后续追踪 | **本地代码与测试层面已完成并双环境实证**（Windows ctest `ci_ctest_gate_selftest` PASS + WSL 真 bash 三分支含崩溃早退分支 PASS）；托管 CI artifact `test-logs-linux` 中实际带出 `ci-gate-evidence/` 待 PR7 的 Linux job 上 runner 后复核 |

## 未覆盖项

- 本机无 Linux `ctest`/完整 QGIS 运行栈（WSL Ubuntu 有 bash/python3，无 `ctest`/`pwsh`），因此：
  - Linux C++ 车道失败根因未修（也**未猜测失败原因**，等 `ci-gate-evidence` 首轮明细）；
  - `build_ps1_selftest.ps1` 的非 Windows symlink 分支只做了静态审阅，未在本机 Linux `pwsh` 实跑（WSL 无 `pwsh`）；Windows PowerShell 分支在本机 ctest 实跑 PASS；
  - Linux AppImage 完整 ELF 包 `make_appimage` 自测未在本机 Linux 跑（修复归属 PR3，已在 PR3 记录其本地模拟验证范围）。
- 未取消、未触发任何托管 CI run（严格遵守用户只读 CI 排障授权）；托管 CI 结果不作为 PR1–PR6 的合并验收依据。
- 栈式分支基线为前序 PR 分支而非直接 rebase `origin/master`；合入前按 AGENTS 在 rebase 后重跑 Source gates。

---

**Stacked 说明**：本 PR 基于 `codex/issue-980-test-org-batch36`（PR6，`114ea604`）。请按顺序合并 PR1 → … → PR7；前序合入后可 retarget 到 `master`。
