# 编译门禁 Gate（警告档）：新 ui 源归属 + 新测试链接

> 对应实施方案 §4.2 Gate 与附录 A「挂 Gate」E9（PR 模板强制 target 归属）。
> 本门禁**只闸相对基线的新增**，存量（例如 `LIBS paleo_ui` = 155 处）不在本 PR 清零，
> 交给 C3 测试最小链接瘦身逐批消化。

## 为什么

#1177 一类改动继续把新源灌进巨库 `paleo_ui`、新测试顺手伞式链接 `paleo_ui`/`paleo_core`，
增量构建就会「绿但无感」。Gate 把这两件事机械化：**新增**时提示并给出下一条命令，
PR 模板要求作者写明 target 归属。

## 检查项

| ctest 项 | 脚本 | 规则 |
|---|---|---|
| `ui_target_sources` / `ui_target_sources_selftest` | `tools/check_ui_target_sources.py` | G1 新 ui 源归属 |
| `test_link_policy` / `test_link_policy_selftest` | `tools/check_test_link_policy.py` | G2 新测试链接 |

注册位置：`cmake/paleo-test-infra.cmake`（与 `module_sources` / `test_modules` 并列，
无标签 ctest 项，随 `ctest -LE 'core|perf'` 跑）。

扫描面：`CMakeLists.txt` + `cmake/**/*.cmake`，**含基座 `cmake/paleo-modules-ui.cmake`**
与全部 `cmake/extra-*.cmake`（排除 `cmake/verify-*.cmake` 自检夹具里的合成文本）。
注意 `tools/check_module_sources.py` 只扫生产构建图的固定基座文件与 `extra-*.cmake`
（`cmake/verify-*.cmake` 自检夹具不算）；Gate 的扫描面更宽。

## 基线：什么算「新增」

- 默认：`git merge-base(origin/master, HEAD)` 上的 cmake 与 `src/ui` 文件集合。
  已提交的分支改动、工作区改动、untracked 新文件都算「相对基线的变化」。
  与 `check_tidy` 不同：merge-base == HEAD（直推 master）时**不**回退 HEAD~1，
  否则干净 master 会把上一个提交当成新增。
- 回落：git 基线 ref 不可用（浅克隆、无 origin/master）时读
  `tools/build-gate-baseline.json`（入库的回落快照，`generated_from` 记录生成提交）。
  刷新：`python tools/check_ui_target_sources.py --write-baseline`。
- 两者都不可用 → exit 2，并打印下一条命令。

<a id="g1-新-ui-源归属"></a>
## G1 新 ui 源归属

对象：新增的 `src/ui/**/*.{cpp,h}`（磁盘新文件，或新出现在某个 `add_library` /
`target_sources` 里的源），以及既有源被**改挂**到裸 `paleo_ui` 的情况。

| 归属 | 判定 |
|---|---|
| `paleo_ui_<domain>`（具名域子库，如 C2a 的 `paleo_ui_seismic`） | 鼓励，不报 |
| 裸 `paleo_ui` | 过渡允许 → NOTE；PR 描述「target 归属」栏须写明为何不能进子包 |
| 新增 `.cpp` 未登记到任何 target | NOTE（构建也会漏编） |
| 新增 `.h` 未登记 | 不闸（多数头文件不进 `target_sources`，AUTOMOC 经 cpp 收录） |

**地震路径** `src/ui/seismic3d/**`、`src/ui/seismicsection/**`：
C2a 合并后必须归 `paleo_ui_seismic`。当前（C2a 前）存量 44 个已登记地震源都在裸
`paleo_ui`，warn 档**不**因此报红；只有相对基线**新增**的地震源才提示。
C2a 合并后打开存量断言：

```bash
python tools/check_ui_target_sources.py --seismic-enforce   # 全部地震路径断言 owner == paleo_ui_seismic（error 级）
python tools/check_ui_target_sources.py --inventory         # 只列地震路径当前归属（C2a 对账）
```

G1 豁免写法（cmake 源行行尾、`target_sources(` 行尾或其紧邻上方注释）：

```cmake
# paleo_ui_source_reason: 壳侧主窗粘合，依赖 paleo_ui 内部符号
target_sources(paleo_ui PRIVATE src/ui/xxx.cpp)
```

<a id="g2-新测试链接策略"></a>
## G2 新测试链接策略

对象：相对基线**新增**的 `add_paleo_test(...)` / `add_paleo_test_batch(...)`，
以及既有测试**新加上**的重库链接。`add_paleo_test_batch` 的 `TESTS` 列表在
Gate 内逐项展开；runner target 名本身不是测试，重链归因到每个逻辑 ctest。

- LIBS 含裸 `paleo_ui` 或 `paleo_core` → NOTE。省略 `LIBS` 的旧式单参调用按
  `add_paleo_test` 默认值算 `paleo_core`（`cmake/paleo-test-infra.cmake`）。
- 优先顺序：`paleo_algorithms` / `paleo_services` / `paleo_workflow_*` /
  `paleo_ui_seismic`（C2a 后） > `paleo_ui` > `paleo_core`。

G2 豁免写法（`add_paleo_test` 同行尾、调用体内或紧邻上方注释）：

```cmake
# paleo_ui_link_reason: needs Widgets shell for SeismicSectionDockWidget
add_paleo_test(tst_xxx LIBS paleo_ui)
add_paleo_test(tst_yyy)  # paleo_core_link_reason: <为何必须伞式 paleo_core>
```

## 测试模块归属（#980）

`test_modules` / `test_modules_selftest` 维护 `tests/test-modules.json`：
`MODULE` 显式归属优先，旧式调用暂按首个 `paleo_<module>` 链接库推导；
`add_paleo_test_batch` 的 `TESTS` 与单测使用同一份 owner 清单。清单要求
每个测试只有一个 owner，同模块条件分支重复注册会去重，跨模块冲突即红。
`verify-*.cmake` 自检夹具里的合成 `add_paleo_test` 文本不算注册。

<a id="g3-口径"></a>
## G3 口径

统计重链面时 `\bpaleo_ui\b` **精确匹配**，排除 `paleo_ui_*`：`paleo_ui_deps`、
`paleo_ui_seismic` 不算重链，不计入 `LIBS paleo_ui` = 155。

```bash
python tools/check_test_link_policy.py --inventory
```

## 输出模板与退出码

warn 档（默认）违规行以 `NOTE [G1]` / `NOTE [G2]` 开头；error 档以 `FAIL` 开头。
每条包含：违规文件/测试与 cmake 位置、当前 owner / 当前 LIBS、期望 target / 期望最小链接、
下一条命令（改挂写法）、豁免注释格式、文档锚点。已带豁免注释的条目标「已豁免」，不计违规。

| 退出码 | 含义 |
|---|---|
| 0 | 无违规，或 warn 档仅 NOTE |
| 1 | error 档有未豁免违规（或 `--seismic-enforce` 发现地震路径未归 `paleo_ui_seismic`） |
| 2 | 基线不可解析（git 基线与 baseline 文件都不可用） |

## 升档（warn → error）

- **E2 S2（2026-12-08）已打开** `--seismic-enforce`（`cmake/paleo-test-infra.cmake` -> `ui_target_sources`）。阶段日历：[BUILD_GATE_E2_CALENDAR](planning/BUILD_GATE_E2_CALENDAR.md)。
- **E2 S4（2026-12-08）已打开** `test_link_policy --level error`（仅 G2；不用 PALEO_BUILD_GATE_LEVEL）。

时机按 E2：C2a + C3 之后再定日历。升档方法二选一：

1. `cmake/paleo-test-infra.cmake` 中给 `ui_target_sources` / `test_link_policy` 两项命令追加 `--level error`；
2. 环境变量 `PALEO_BUILD_GATE_LEVEL=error`（本地或 CI）。

## 用法速查

```bash
python tools/check_ui_target_sources.py                 # G1 warn
python tools/check_test_link_policy.py                  # G2 warn
python tools/check_ui_target_sources.py --base origin/master
python tools/check_ui_target_sources.py --baseline-mode file   # 强制用 baseline 文件
python tools/check_ui_target_sources.py --selftest
python tools/check_test_link_policy.py --selftest
python tools/check_giant_lib_sources.py             # 巨库源冻结
python tools/check_algorithms_pure.py
python tools/check_ui_rescan.py                       # P5 前哨：UI RESCAN 配对只缩不涨                 # P6：algorithms 无 Qgs include（白名单外）
python tools/check_giant_lib_sources.py --selftest
```



<a id="巨库源冻结"></a>
## 巨库源冻结（模块化 P0）

禁止把**新**源文件再 `target_sources` 追加进裸巨库：

| target | 说明 |
|--------|------|
| `paleo_ui` | 视图巨库（具名域子库 `paleo_ui_*` 不在此列） |
| `paleo_workflow` | 编排巨库（`paleo_workflow_*` 不在此列） |
| `paleo_services` | 服务巨库（`paleo_services_*` 不在此列） |

机制：`tools/giant-lib-sources-baseline.json` **初冻基线**（与 qgs-audit / file-budget 同纪律）——

- 相对基线**新增** → 红（新功能源须进 `paleo_*_<feature>`）；
- 基线有、当前无 → 可收缩；非 strict 提示，`--strict` 红（逼 `--write-baseline` 删行）；
- `--write-baseline` **拒绝上涨**（只缩不涨）。

扫描与 `tools/check_module_sources.py` 同源，避免两套 CMake 解析。

```bash
python tools/check_giant_lib_sources.py
python tools/check_giant_lib_sources.py --strict
python tools/check_giant_lib_sources.py --selftest
python tools/check_giant_lib_sources.py --write-baseline   # 仅在迁出源后收缩
```

ctest：`giant_lib_sources` / `giant_lib_sources_strict` / `giant_lib_sources_selftest`。

## E9：PR 模板

`.github/pull_request_template.md` 增加「构建组件归属（Gate）」清单：新 ui 源进哪个
`paleo_*`、新测试为何链 `paleo_ui`/`paleo_core`、构建拓扑变化时本地需重跑的命令与回滚。
