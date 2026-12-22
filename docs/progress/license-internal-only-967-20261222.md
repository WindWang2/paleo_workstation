# #967 收口批：Ranuts / SBM / MAMCL 仅内部使用裁决与正式打包闸闭环

日期：2026-12-22
分支：`codex/issue-967-internal-licensing`（栈在 PR2 之上）

## 责任人裁决（2026-12-22，用户明确选择）

`vendor/sbm`、`vendor/mamcl`、`vendor/ranuts-document` 三者均**仅内部使用**，不得进入正式外发包：
- 项目自身许可保持 `AGPL-3.0-only`（根 `LICENSE` 全文自 #1176 已在库）；
- `PALEO_ALLOW_UNLICENSED=1`（及 `--allow-unlicensed`）仅限内部诊断构建，正式外发产物一律不得使用；
- `NOTICE.md`、`docs/licensing.md`、`README.md` 与 `vendor/licenses/components.json` 同步写明同一裁决。

## 本批改动与边界事实

1. **`vendor/licenses/components.json`**（diff 仅 5 行修改、无整文件重排）：
   - `ranuts-document-editor`：`releaseStatus` 由 `conditional-redistribution` 改为 `blocked-owner-decision`，`statusLegend["blocked-owner-decision"]` 文案更新为「责任人裁决仅内部使用、不进正式外发产物，`PALEO_ALLOW_UNLICENSED=1` 仅内部诊断」，并在 `notes` 记录该载荷含内嵌 OnlyOffice WASM、字体与 Web JS 闭包一并按仅内部处理；外发须另获责任人明确书面放行并履行义务。
   - `sbm` / `mamcl`：维持 `releaseStatus: "blocked-no-license"`（上游确无许可文本的事实不变），在 `notes` 追加 2026-12-22 仅内部使用裁决与 `PALEO_ALLOW_UNLICENSED=1` 内部诊断限定。
   - `data-service` 维持既有 `blocked-no-license` 与 NOTICE 已载的仅内部使用处理（静态编入 `paleo` 二进制，正式包同样阻断）。
2. **`tools/check_release_licenses.py`**：
   - `BLOCKED_PATHS` 新增 `"office-editor"` 与 `"libexec/office-editor"`（理由均含 `Ranuts`），按 `payload_base`（普通便携包根或 AppDir 的 `usr/`）解析，覆盖 `<base>/office-editor` 与 `<base>/libexec/office-editor`（含 AppDir `usr/libexec/office-editor`）。
   - selftest 新增三组路径（`office-editor`、`libexec/office-editor`、`usr/libexec/office-editor`）验证：① 正式检查抛出 `ReleaseLicenseError` 且消息含 `Ranuts`；② `allow_unlicensed=True` 内部诊断模式可通过阻断项；③ 删除 `share/paleo/licenses/office-editor/NOTICE.txt` 后即使 `allow_unlicensed=True` 仍失败（内部豁免绝不豁免缺失许可文件）。
3. **源码与二进制包声明一致**：
   - `NOTICE.md` 既有条目明确「仅内部使用、不进正式外发产物」，补充 2026-12-22 对 `sbm`/`mamcl` 裁决确认、Ranuts 仅内部条目与正式包一致性说明（正式包不含这些内部组件，源码 `NOTICE` 的声明与正式包内容一致）；更新第三方表中 Ranuts 行的裁决状态。
   - `docs/licensing.md` §4.2 与 `README.md` 许可段同步上述口径与 `PALEO_ALLOW_UNLICENSED=1` 限定。
   - 边界事实披露：由于 SBM 与 `Data_service` 静态编入 `paleo` 二进制，`check_release_licenses.py` 的 `COMPILED_UNLICENSED` 对任何含 `paleo` 二进制的正式包都会阻断（内部诊断豁免除外）——因此本批落地后，未清除这些内嵌未授权组件的 `paleo` 二进制**仍不能作为正式外发二进制发布**（正式闸拒绝即「不进入正式外发包」的执行机制）；让正式二进制外发真正放行的前提是取得授权/替换/从正式构建剥离这些静态组件，本条不虚假宣称正式二进制已可外发。`ranuts-document` 不进正式包后，`office-editor` 载荷目录同样被阻断，开发构建内 Office 预览功能不受影响（AGENTS 构建产物要求不变）。
4. **`tools/test_make_appimage.py` 与 master CI 既有 2 个失败的根因修复**（#1224 加 `COMPILED_UNLICENSED` 后该测试未同步，CI Linux `make_appimage_selftest` 在 pre-PR 日志 `50587591650` / `50589306112` 中确认失败）：
   - `test_vendored_prefix_stage_only_smoke_and_missing_prefix_rejected`：
     - 失败 1（`strict` 的 `assertIn("SBM", ...)` 处报 `'SBM' not found`）：`strict` 非零退出确实发生了，但先失败在 `share/paleo/licenses/deb/*/copyright` 缺失，没到 SBM/Ranuts 阻断检查。按 `make_appimage.sh` 真实复制路径 `copy_deb_copyrights "$PREFIX"`（`find "$PREFIX/share/doc" ... -name copyright`）在合成前缀夹具补 `share/doc/qgis/copyright`，使 deb copyright 条件满足后走到许可阻断闸；断言 `strict` 输出同时含 `SBM`、`Data_service`、`Ranuts`（正式阻断信息点名三者）。
     - `res`（`--allow-unlicensed` 构建的内部诊断包）之后的 `verify --verify-appdir` 原先不带 `--allow-unlicensed` 会撞上同一许可闸：改为对内部 staged 树用匹配的 `--allow-unlicensed` 验证。
   - 合成 ELF 资产探针自测（`test_unresolved_elf_dependency_blocks_packaging`、`test_missing_key_provider_or_qt_plugin_fails`）在 `--verify-appdir` 中显式传 `--allow-unlicensed`（它们只用 hello-world 合成 ELF 测试 ELF 依赖闭包与资产探针，不测试许可闸）；并在 `test_unresolved_elf_dependency_blocks_packaging` 中**新增正向负对照**：不带豁免调 `--verify-appdir` 必须返回非零且输出含 `SBM`（证明 `--verify-appdir` 默认正式闸未被削弱）。
   - 文件 docstring 提及的内部构建豁免语义与 `check_release_licenses.py` 既有规则一致；未修改 `check_release_licenses.py` 任何阻断条件使其变松（只新增阻断项）。

## #967 验收对账

- 项目及所有随包第三方组件都有明确、可核验的许可与再分发依据：项目 `AGPL-3.0-only`；`sbm`/`mamcl`/`ranuts-document`/`data-service` 明确裁决仅内部使用并被正式闸阻断，因此「随包（正式外发包）」组件集合不含它们；其余随包组件由 `NOTICE.md` 20 项覆盖闸、证据 JSON 哈希校验和 `check_release_licenses` 共同核验。
- 源码仓和二进制包中的许可声明一致：源码 `NOTICE.md` / `licensing.md` / `README.md` 声明这些组件仅内部使用、不进正式包；正式二进制/安装包不含它们，内部诊断包靠显式 `PALEO_ALLOW_UNLICENSED=1` 生成并打印豁免警告，不与正式声明混淆。
- 正式打包在缺少必需许可文件时失败：既有 `missing_exact` / corpus sha256 硬校验保持原样，新 selftest 明确钉住「内部豁免下缺许可文件仍失败」。

## 本地验证（实测命令与结果）

- `python -B tools/check_release_licenses.py --selftest`：PASS（含新增 Ranuts 三组路径用例）。
- `python -B tools/check_notice_coverage.py`：`项目 AGPL-3.0-only；随包组件 20，缺条目 0` rc=0；`--selftest` PASS（5 夹具）。
- `python -B tools/test_package_portable.py`：Ran 12 tests，OK（skipped=1，为 Linux ELF SONAME symlink 测试 `@skipIf(os.name == "nt")`）；11 个执行用例全过。
- 真实 `ctest`：`ctest --test-dir .build/win-dev -R "^(release_licenses_selftest|notice_coverage|notice_coverage_selftest|portable_package_selftest)$" -j1 --output-on-failure` 全部 Passed（见提交前输出）。
- 全量静态源码闸 `run_all_static_gates.py`（ci.yml `Source gates` 全量 + error_api / layering / file_budget / module_sources / test_modules / l10n / release_licenses 等 71 项）：**71/71 PASS**（零 C++ 改动，`error_api`/`file_budget`/`transitive` 基线零变化）。
- 许可语料自洽：真实复制 `vendor/licenses/office-fonts`、`office-webjs`、`appimage-runtime` 后调用真实 `validate_evidence_corpora(..., office_required=True, windows_payload=False, appimage=True)` 通过（哈希匹配）。
- AppImage 许可闸模拟 staging（真实 `check_release_licenses` 函数）：带 `usr/bin/paleo` + `usr/libexec/office-editor` + 全量许可文件 + `deb/qgis/copyright` + `AppRun` 的 AppDir，正式检查抛错且消息同时含 `SBM`、`Data_service`、`Ranuts`，`allow_unlicensed=True` 通过。

## 未覆盖项（如实披露）

- `test_make_appimage.py` 的 4 个 Linux ELF 自测在 Windows 主机上按测试自带 `@skipIf(os.name == "nt")` 全部跳过（本地运行输出 `Ran 4 tests ... OK (skipped=4)`）：本机 WSL `Ubuntu` 无 `cc`/`gcc`/`clang` 与 `patchelf`，无法在本机编译合成 ELF 运行完整 AppImage stage 自测（不在未获许可下改动用户 WSL 安装软件包）。已做的本地替代核验：WSL Linux 下 `bash -n tools/make_appimage.sh` 语法检查 rc=0；上述真实 `check_release_licenses` 模拟 staging 与语料哈希核验全过；测试断言与 `make_appimage.sh` 源码（`copy_deb_copyrights`、`usr/libexec/office-editor` 拷贝、`ALLOW_UNLICENSED` 分支、`--verify-appdir` 参数解析在参数循环之后统一调用 `verify_appdir`）逐行核对一致。完整 `make_appimage_selftest` 将在后续 #955 PR 的 Linux CI 上实测观察（#955 已获用户只读 CI 排障授权）。
- 未做上游 zip 迁移 Git LFS（issue 标为「可评估」的仓库卫生建议，且原文明确「迁移本身不能替代许可闭环」）；许可闭环已由清单、NOTICE 与正式阻断闸完成。
