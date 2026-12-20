# E2：编译门禁 Gate warn → error 日历（2026-12-08）

> **进度（2026-12-20，C4-3）：** S2（`--seismic-enforce`）与 S4（`test_link_policy --level error`）均已上线，本文保留为历史升档日历；当前实测基线与工具现状以 `AGENTS.md` 及 `tools/*-baseline.*` 为准。


> 对应 2026-12-08 gstack 范围锁定的 **E2「Gate 翻 error 时间表」**：
> 「C2a + 第一撮 C3 之后再定日历；先 warn」。本文把这句落成可执行的阶段、
> 进入条件与验证命令。
>
> **本文只定日历，不改默认档。** Gate 的默认实现仍是 warn：
> #1179 在 `cmake/paleo-test-infra.cmake` 注册的 `ui_target_sources` /
> `test_link_policy` 两项不加 `--level error`，`--seismic-enforce` 也不打开；
> 本 PR 不改任何 cmake 或脚本。
>
> Gate 脚本与规则本体在 PR [#1179](https://github.com/WindWang2/paleo_workstation/pull/1179)
> （分支 `chore/build-gate-warn-20261208`，截至 2026-12-08 未合入 master）。
> master 上还没有 `docs/build-gate.md` 与 `tools/check_ui_target_sources.py` 等脚本，
> 所以本文独立成页；#1179 合入后，建议在 `docs/build-gate.md`「升档（warn → error）」
> 一节加一行指向本文。

## 1. 三个开关，三种范围

| 开关 | 所在脚本 | 作用范围 | 对存量 |
|---|---|---|---|
| 默认 warn（现状） | G1 `tools/check_ui_target_sources.py`、G2 `tools/check_test_link_policy.py` | 相对基线**新增**的 ui 源归属 / 新增测试重链，只打 `NOTE`，exit 0 | 不闸 |
| `--seismic-enforce` | 仅 G1 | 地震路径 `src/ui/seismic3d/**`、`src/ui/seismicsection/**` 的**全部**已登记源（含存量）断言 owner == `paleo_ui_seismic`，**error 级** | 只闸地震路径存量；不涉及测试链接 |
| `--level error` / `PALEO_BUILD_GATE_LEVEL=error` | G1、G2 各自 | 把该脚本对**新增**的 NOTE 升为 `FAIL`，exit 1 | 不闸 |

要点：

- `--seismic-enforce` 与 `--level error` 是两件事。打开 `--seismic-enforce`
  **不会**把 G2（新测试链接）或 G1 非地震新增升成 error。
- `--level error` 是**按脚本**传参的：只给 `test_link_policy` 加，就只升 G2；
  环境变量 `PALEO_BUILD_GATE_LEVEL=error` 对两个脚本同时生效，不适合只升一项时使用。
- 豁免注释（`# paleo_ui_source_reason:` / `# paleo_ui_link_reason:` /
  `# paleo_core_link_reason:`）在 error 级同样生效，带豁免的条目不计违规。
- 「存量 155」= 以 G3 口径（`\bpaleo_ui\b` 精确匹配，排除 `paleo_ui_*`）统计的
  `add_paleo_test(... LIBS …)` 中含裸 `paleo_ui` 的测试数。

## 2. 现状证据（盒子上用 #1179 的脚本只读试跑，2026-12-08）

| 被测树 | G1 warn | G1 `--seismic-enforce` | 地震路径归属 | G2 warn / `--level error` | `LIBS paleo_ui` 存量 |
|---|---|---|---|---|---|
| origin/master `9ffd714c` | exit 0 | **exit 1（44 条）** | 已登记 44，全部在裸 `paleo_ui`；`paleo_ui_seismic` 未引入 | exit 0 / exit 0 | 155 |
| C2a [#1178](https://github.com/WindWang2/paleo_workstation/pull/1178) `1258c845` | exit 0 | **exit 0** | 已登记 55，全部归 `paleo_ui_seismic` | exit 0 / exit 0 | 155 |
| C3 第一撮 [#1181](https://github.com/WindWang2/paleo_workstation/pull/1181) `300e83fd`（叠在 #1178 上） | exit 0 | exit 0 | 同 C2a | exit 0 / exit 0 | **141** |

结论：

1. C2a 合并前**不能**打开 `--seismic-enforce`（master 上 44 条地震源仍在裸 `paleo_ui`）。
2. C2a 合并后打开 `--seismic-enforce` 不会让干净 master 变红。
3. G2 升 error 对干净树也是 exit 0：G2 只看相对基线的新增，存量 155 / 141 不在范围。
4. C3 第一撮让 `LIBS paleo_ui` 从 155 降到 141（−14）。

## 3. 日历

不写死日期，按**前置条件**推进；建议观察期长度写在表内，可按实际节奏调整。

| 阶段 | 进入条件 | 动作 | G1 默认 | G2 默认 | `--seismic-enforce` |
|---|---|---|---|---|---|
| **S0 现状** | master `9ffd714c`；#1179 / #1178 / #1181 均未合 | 无 | （无 Gate） | （无 Gate） | （无） |
| **S1 Gate 上线** | [#1179](https://github.com/WindWang2/paleo_workstation/pull/1179) 合入 master | 无升档 | warn | warn | 关 |
| **S2 地震路径存量断言** | [#1178](https://github.com/WindWang2/paleo_workstation/pull/1178) C2a 合入 master，**且** #1179 已合入 | 单独小 PR：给 `ui_target_sources` 追加 `--seismic-enforce`（见 §4.1） | warn | warn | **开** |
| **S3 观察期** | [#1181](https://github.com/WindWang2/paleo_workstation/pull/1181) C3 第一撮合入 master | 保持 warn；收集新测试重链 NOTE 与豁免（见 §4.2） | warn | warn | 开 |
| **S4 G2 升 error** | S3 观察期结束（建议约 1 周或 1–2 个近程切片），且 §4.2 进入条件全部满足 | 单独小 PR：只给 `test_link_policy` 追加 `--level error` | warn | **error** | 开 |
| **S5 G1 新增升 error（另议）** | 下一个域子库（如 E8 `paleo_ui_wellsection`）落地，新 ui 源有明确的具名去处 | 届时再定，不在本日历承诺 | 待定 | error | 开 |

S2 与 S3 的先后取决于 #1178 / #1181 的合并顺序（#1181 叠在 #1178 上，正常是 #1178 先合）。
若 C2a 先于 Gate（#1179）合入，S2 顺延到 #1179 合入之后——脚本不存在时无从打开。

## 4. 各阶段细则

<a id="s2-seismic-enforce"></a>
### 4.1 S2：C2a 合并后开启 `--seismic-enforce`

**时机**：C2a（`paleo_ui_seismic`）与 Gate（#1179）都已在 master。**不要**把开关塞进 C2a 或 Gate 本身的 PR——单独一个只改 `cmake/paleo-test-infra.cmake` 一行的小 PR，便于归咎与回滚。

**开启前核对**（在最新 `origin/master` 上）：

```bash
git fetch origin master
python tools/check_ui_target_sources.py --seismic-enforce   # 期望 exit 0
python tools/check_ui_target_sources.py --inventory         # 可选：逐文件列地震路径归属
```

进入条件（看 `--seismic-enforce` 输出里的「地震路径 …」摘要行）：

- 写着「`paleo_ui_seismic` 已存在」，且「owner 含裸 paleo_ui」为 0
  （C2a 分支 `1258c845` 上为：已登记 55，owner 含裸 paleo_ui 0，归 paleo_ui_seismic 55）；
- `--seismic-enforce` 最终 exit 0。

若 exit 1：先把列出的地震源改挂 `target_sources(paleo_ui_seismic PRIVATE <源>)`，
或对确须留在 `paleo_ui` 的源写 `# paleo_ui_source_reason: <理由>`，再开开关。

**开启方式**（`cmake/paleo-test-infra.cmake`）：

```cmake
add_test(NAME ui_target_sources COMMAND ${PALEO_PYTHON3}
         ${CMAKE_SOURCE_DIR}/tools/check_ui_target_sources.py --seismic-enforce)
```

只改这一项，`test_link_policy` 不动；需要重新 configure 才会生效。

**回滚**：去掉 `--seismic-enforce`。

<a id="s3-s4-g2-error"></a>
### 4.2 S3 → S4：新测试 `paleo_ui` / `paleo_core` 链升 error（与 C3 进度挂钩）

**为什么挂 C3**：G2 升 error 后，新测试若必须链 `paleo_ui` / `paleo_core`，作者要么改链最小库，
要么写豁免理由。C3 第一撮（#1181，14 个纯地震测例改链 `paleo_ui_seismic`）提供了
「地震类测试可以不链伞式 `paleo_ui`」的现成范本和豁免写法；在它合入前升 error，
作者缺少可参照的替代链接。

**S3 观察期做什么**：

- 每个新增 `add_paleo_test` 的 PR，看 Gate G2 是否打了 `NOTE [G2]`，以及作者是否
  改链或补了 `# paleo_ui_link_reason:` / `# paleo_core_link_reason:`。
- PR 模板「构建组件归属（Gate）」栏（E9，#1179）是否填写了测试链接理由。
- 记录 C3 后续批次（第二撮等）对 `LIBS paleo_ui` 存量的影响。

**S4 进入条件**（全部满足）：

1. C3 第一撮 #1181 已合入 master；
2. 观察期内，新增测试若出现未豁免的 `NOTE [G2]`，已被改链或补豁免，没有遗留未处理的条目；
3. 在最新 `origin/master` 上：

```bash
python tools/check_test_link_policy.py --level error          # 期望 exit 0
python tools/check_test_link_policy.py --inventory           # 记录存量 LIBS paleo_ui / paleo_core 计数
```

**开启方式**（只升 G2）：

```cmake
add_test(NAME test_link_policy COMMAND ${PALEO_PYTHON3}
         ${CMAKE_SOURCE_DIR}/tools/check_test_link_policy.py --level error)
```

不要用环境变量 `PALEO_BUILD_GATE_LEVEL=error` 来做这一步——它会连 G1 一起升 error，
而 G1 新增升 error 属于 S5，另议。

**回滚**：去掉 `--level error`，回到 warn。

### 4.3 存量 155 不在本阶段清零

- 本文所有升档都**只针对新增**（`--seismic-enforce` 例外：它闸地震路径源的存量归属，
  但也不涉及测试链接存量）。
- 存量 `LIBS paleo_ui`（master 155，C3 第一撮后 141）交给 C3 逐批消化，每 PR 5–15 个测试，
  目标是「只降不升」，不追求单 PR 清零。
- 需要 Widgets 壳 / 全壳的真实 UI 测试可以保留 `paleo_ui`，写豁免理由；
  禁止为了降计数把测试改成伞式 `paleo_core`。

## 5. 本 PR 不做

- 不改 Gate 默认档（仍 warn），不改 `cmake/paleo-test-infra.cmake`。
- 不打开 `--seismic-enforce`，不给任何项加 `--level error`。
- 不清理存量 155。
- 不改 #1179 分支上的 `docs/build-gate.md`（避免与该 PR 冲突）。
