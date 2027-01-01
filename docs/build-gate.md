# 编译门禁 Gate（PR-4.4 起阻断档）：新 ui 源归属 + 新测试链接 + 插件自包含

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
| `plugin_self_containment` / `plugin_self_containment_selftest` | `tools/check_plugin_self_containment.py` | PR-4.4 插件自包含 / `paleo_shell` 隔离 / `paleo_runtime` 四分拆防回流 |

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
| 裸 `paleo_ui` | 过渡允许但未豁免即 FAIL（阻断档）；PR 描述「target 归属」栏须写明为何不能进子包 |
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

默认 error 档（PR-4.4 起）未豁免违规行以 `FAIL [G1]` / `FAIL [G2]` 开头；显式 `--level warn` 仅供本地诊断，以 `NOTE` 开头且不改变 CI/ctest 的阻断。
每条包含：违规文件/测试与 cmake 位置、当前 owner / 当前 LIBS、期望 target / 期望最小链接、
下一条命令（改挂写法）、豁免注释格式、文档锚点。已带豁免注释的条目标「已豁免」，不计违规。

| 退出码 | 含义 |
|---|---|
| 0 | 无违规，或仅已豁免条目（显式 `--level warn` 诊断时 NOTE 也 exit 0） |
| 1 | 默认 error 档有未豁免违规（或 `--seismic-enforce` 发现地震路径未归地震域 owner） |
| 2 | 基线不可解析（git 基线与 baseline 文件都不可用） |

## 升档（warn → error）——PR-4.4 已完成

- **E2 S2（2026-12-08）已打开** `--seismic-enforce`（`cmake/paleo-test-infra.cmake` -> `ui_target_sources`）。阶段日历：[BUILD_GATE_E2_CALENDAR](planning/BUILD_GATE_E2_CALENDAR.md)。
- **E2 S4（2026-12-08）已打开** `test_link_policy --level error`（仅 G2；不用 PALEO_BUILD_GATE_LEVEL）。
- **PR-4.4 已升格**：`check_ui_target_sources.py` 与 `check_test_link_policy.py` 的**默认档位改为 error**，直接调用即阻断；`PALEO_BUILD_GATE_LEVEL` 不再参与默认值。CI lint 与 ctest 均显式传 `--level error`（G1 同时保留 `--seismic-enforce`）。`--level warn` 只保留为本地诊断开关。
- G1 地震 owner 口径：`paleo_ui_seismic`、`paleo_ui_seismic_obj`，以及 PR-4.1 拆给 `paleo_plugin_seismic` 的内部对象库 `paleo_ui_seismic_sectionobj_obj`（及其 INTERFACE 包装 `paleo_ui_seismic_sectionobj`）。裸 `paleo_ui` 仍不算。

## 用法速查

```bash
python tools/check_ui_target_sources.py                 # G1 error（默认阻断）
python tools/check_test_link_policy.py                  # G2 error（默认阻断）
python tools/check_plugin_self_containment.py --strict  # PR-4.4 插件自包含（阻断）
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

<a id="plugin-self-containment"></a>
## 插件自包含与壳隔离（PR-4.4）

`tools/check_plugin_self_containment.py` 读取 `cmake/module-sources.json` 的 `links`，并直接扫描
cmake（复用 `check_module_sources.py` 解析器，覆盖清单会丢弃的无源插件，如 `paleo_plugin_mapping`）；
`${var}` 形式的链接列表按 `set()` / `list(APPEND)` 展开。始终阻断，无 warn 档。

| 规则 | 判定 |
|---|---|
| R1 插件互不链接 | `paleo_plugin_*` 不得链接另一个 `paleo_plugin_*`，也不得链接另一个插件的内部 `*_obj` 或其 `$<TARGET_OBJECTS:>` INTERFACE 包装 |
| R2 壳不链插件内部 | `paleo_shell` 及其 OBJECT_LIBS 内的 `*_obj` 不得链接 `paleo_plugin_*` 或插件内部 target |
| R3 壳共享库直链棘轮 | `paleo_shell` 直接 Paleo SHARED 链接只允许基线 `shell_shared_links`（#1713：`paleo_core_sdk`、`paleo_runtime_host`、`paleo_ui_kit`、`paleo_domain_ui_workspace`） |
| R4 运行时四分拆锁定 | `paleo_runtime` 必须保持 INTERFACE 伞；`paleo_store` / `paleo_io` / `paleo_python_runtime` / `paleo_runtime_host` 必须存在且为 SHARED，TU 不超过 `runtime_sublib_max_tu`（#1713：58 / 61 / 60 / 82） |

插件内部 target = 插件直接 OBJECT_LIBS/链接的 `*_obj`，以及把它们暴露给测试的 INTERFACE 包装
（如 `paleo_ui_vdb`、`paleo_workflow_stratigraphy`、`paleo_ui_seismic_sectionobj`）。

**存量冻结**：#1713（PR-4.1 栈，未含 PR-4.2）上 `paleo_ui_shell_wells_obj` 与
`paleo_ui_shell_workflow_obj` 仍链接 stratigraphy 插件的 `paleo_ui_stratigraphy` /
`paleo_workflow_stratigraphy`。这两条记入基线 `shell_allowed_plugin_internal`，只缩不涨；
解除后运行 `--write-baseline` 删除。

基线 `tools/plugin-self-containment-baseline.json` 只缩不涨：`--write-baseline` 拒绝任何上涨；
`--strict` 在基线可收缩时报红。

```bash
python tools/check_plugin_self_containment.py
python tools/check_plugin_self_containment.py --strict
python tools/check_plugin_self_containment.py --selftest
python tools/check_plugin_self_containment.py --write-baseline   # 仅在收缩后
```

## 基线棘轮规则（PR-4.4 封顶）

所有 `tools/*baseline*` 只缩不涨：当前值高于冻结值即红；低于冻结值时 `--strict` 要求同 PR 下调。
PR-4.4 按 #1713 实测收紧 `file-budget-baseline.txt` 3 项
（`src/app/appcontext.cpp` file 1012→1010、fn:AppContext 348→347、`src/app/main.cpp` fn:main 457→454）；
`giant-lib-sources-baseline.json`、`qgis-spread-baseline.txt`、`qss-budget-baseline.txt`、
`ui-dialogs-baseline.txt`、`ui-token-baseline.txt`、`layering` / `qgs-audit` / `paleo-data-include` /
`transitive` 基线已与实测一致。PR-1.1 遗留的未接线 `check_header_fanout.py` 与
`header-fanout-baseline.json` 已移除（基线自 e1cef996 起漂移：master 1521 TU vs 冻结 1473 TU，
10 个 catalog 头超基线；头文件传递扇出防增长由 `check_layering.py --transitive` 的
`heavy_*` 指标承担）。
新增真实违规不得靠补登基线换绿。
