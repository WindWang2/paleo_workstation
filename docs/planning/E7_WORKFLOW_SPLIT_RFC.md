# E7 RFC：`paleo_workflow` 分包 / 减重

> 状态：**RFC（只写文档）**，2026-12-08。对应 2026-12-08 实施方案附录 A 的 E7
> 「workflow 拆包 RFC」（时机：C2a + C3 之后；落地可与 E8 wellsection 并行规划、择序）。
> 基线：origin/master `9ffd714c`（#1177）。
> 本文**不改 CMake、不改 C++、不挪目录**。所有数字来自对 master 的静态盘点
> （脚本：解析 `add_library` / `target_sources` 里 `paleo_workflow*` 的源条目；
> 正则扫描 `#include`），**没有**构建或墙钟数据；增量收益需在 Windows/Linux 本机用
> `tools/measure_incremental.sh` 实测后才能下结论。

---

## 0. 结论先行

1. **可复制的先例已经在仓里**：`paleo_workflow_results` / `paleo_workflow_tile` /
   `paleo_workflow_unitonnx` 三个生产小 STATIC，都是「子库只链下层 → 主库
   `paleo_workflow` PUBLIC 链子库 → 子库自己的测试只链子库」。E7 的下一刀照这个模式做。
2. **主库规模**：`paleo_workflow` 挂 **250** 个 `.cpp`（约 8.8 万行），分散在
   **62** 个 cmake 文件（基座 `cmake/paleo-modules-ui.cmake` 88 个 + 61 个 `extra-*.cmake`）。
   **180** 个测试的 `LIBS` 含裸 `paleo_workflow`。
3. **推荐下一刀**：`paleo_workflow_stratigraphy`——15 个 `.cpp`（5,125 行），只挂在 2 个
   extra 文件；组内**不 include 任何其它 workflow 头**，其它 workflow 文件**也不 include
   对比组头**（按 include 与类型引用两路核查均为 0）。它也是实施方案里点名的
   `C2-stratigraphy-workflow` 候选。
4. **备选小刀**：`dataops`（5 cpp）与 `llm 诊断`（3 cpp）同样是组内闭合的，但体量小、
   收益有限，列为可选，不作为第一刀。
5. **近程不做**：capability / aichat-toolrunner / mapping-workbench / 单因素等大而互耦的簇；
   挪目录；PCH / Unity / C++20 modules；workflow 侧 Gate；`paleo_batchqueue` 旁路语义。见 §7。

---

## 1. 背景与目标

- 增量构建的痛点之一是「改一个功能层 cpp → 重归档整个 `paleo_workflow.a` → 重链所有
  链它的测试/应用」。主库 250 cpp、180 个测试直链它，归档与链接闭包都偏大。
- C2a 已在 ui 侧用 `paleo_ui_seismic` 验证了「按域拆生产 STATIC」的路线；E7 问的是
  **workflow 侧下一刀切哪里、怎么切、怎么证明有效**。
- 目标：给出基于代码事实的候选排序、推荐方案的挂点清单、验收/止损实验、近程不做项。

---

## 2. 现状：`paleo_workflow` 与三个小 STATIC

### 2.1 源规模对账

| 项 | 数量 | 说明 |
|---|---|---|
| 磁盘 `src/workflow/*.cpp` | 257 | `git ls-files` |
| 主库 `paleo_workflow` 挂源 `.cpp` | **250** | 基座 88 + extra 162；另有 `stratigraphyworkflow.h` 1 个头被显式列入 `target_sources`（AUTOMOC） |
| `paleo_workflow_results` | 2 | `chatresultstore.cpp`、`chatresultstore_pages.cpp`（419 行） |
| `paleo_workflow_tile` | 2 | `tileoperation.cpp`、`tileoperation_compute.cpp`（189 行） |
| `paleo_workflow_unitonnx` | 2 | `unitonnxcontract.cpp`、`unitonnxoperation.cpp`（491 行） |
| `paleo_batchqueue` | 1 | `batchjobqueue.cpp`——**实验性、故意不进生产**（`cmake/extra-batch.cmake:5-8`） |

250 + 2 + 2 + 2 + 1 = 257，对账吻合。实施方案里写的「主目标 ~251」含那个被列入的头。
主库源分布在 62 个 cmake 文件里，这是落地切片时要逐一核对的挂点面（C2a 的 A–I 挂点教训）。

### 2.2 三个小 STATIC 的模式（可复制）

| 子库 | 定义 | 子库自身依赖 | 主库链接子库 | 只链子库的测试 |
|---|---|---|---|---|
| `paleo_workflow_results` | `cmake/extra-ai-chat.cmake:17` | `paleo_services_toolresults`（`:19`） | `PUBLIC`（`:20`） | `tst_chatresults`（`:98`） |
| `paleo_workflow_tile` | `cmake/extra-ai-chat.cmake:73` | `paleo_services` + `paleo_ai[_onnx]`（`:75-79`） | `PUBLIC`（`:81`） | `tst_tile_operation`（`:137`） |
| `paleo_workflow_unitonnx` | `cmake/extra-i2-agent-unit-onnx-atoms.cmake:12` | `paleo_services` + `paleo_ai[_onnx]`（`:17-21`） | `PUBLIC`（`:23`） | `tst_unit_onnx_operation`（`:34`） |

共同特征：

- **方向单一**：子库 → 下层（services / ai / domain）；**没有**子库 → 主库 `paleo_workflow` 的边。
  主库 include 子库头（例如 `unitonnxservice.cpp` 编在主库、include `unitonnxcontract.h`），
  反过来没有。
- **主库 PUBLIC 链子库**，所以经 `paleo_workflow` → `paleo_ui`（`cmake/paleo-modules-ui.cmake:320`）
  → `paleo_app`（`:326`）进入应用链接闭包，产品行为不变。
- **测试可以直接链子库**，不拖 250 cpp 的主库。

**不要混用的语义**：`paleo_batchqueue` / `paleo_batchjobpanel` 是「故意不进 app」的实验旁路。
E7 的子库是生产切分，必须进应用闭包。

### 2.3 C2a 的教训（对本 RFC 的约束）

`paleo_ui_seismic`（#1178）在 linux-perf 上暴露 `paleo_ui ⇄ paleo_ui_seismic` 静态库互相依赖
（PaleoTheme），先用 `LINK_GROUP:RESCAN` 兜底，后薄拆 `paleo_ui_theme` 才让只链子库的 C3
测例解析到符号。**结论：切之前先证明候选组不反向依赖主库**，不要默认靠 RESCAN。

---

## 3. 主库挂源按域盘点（文件名前缀启发式分组）

> 分组按文件名前缀归类，只用于盘点，不代表已有的模块边界。
> 「组内→其它 workflow 组」= 本组 `.cpp/.h` include 了其它组的 `src/workflow` 头的次数；
> 「其它组→组内」= 其它组中 include 了本组头的文件数。两列都为 0 即**组内闭合**。

| 组 | cpp | 行数 | cmake 挂点文件数 | 组内→其它 workflow 组 | 其它组→组内（文件数） | 闭合？ |
|---|---|---|---|---|---|---|
| aichat / toolrunner | 38 | 9,540 | 24 | results、tile、capability、agent-atoms、python-ops、… 多处 | 少量 | 否 |
| 其它（未归类散件） | 34 | 14,246 | 19 | capability、export、tile、unitonnx… | 多 | 否 |
| capability（宿主/计划/恢复） | 32 | 6,350 | 10 | other、export、constraint、documentsession | 被 7 个组引用（中枢） | 否 |
| mapping / workbench | 30 | 15,840 | 5 | constraint、other、export、wellfacies、documentsession | 多 | 否 |
| documentsession / project | 20 | 4,617 | 4 | other、mapping | 多 | 否 |
| python-ops | 18 | 1,903 | 7 | capability（6） | aichat | 否 |
| agent-atoms | 16 | 7,646 | 14 | capability（16）、documentsession… | aichat | 否 |
| **stratigraphy（对比）** | **15** | **5,125** | **2** | **0** | **0** | **是** |
| constraint / 单因素 | 13 | 10,466 | 3 | other、export、mapping、capability | 多 | 否 |
| wellfacies / prediction | 13 | 4,905 | 7 | other、export、capability、mapping… | 多 | 否 |
| export / data | 7 | 1,921 | 1 | mapping、other | 多（被多组引用） | 否 |
| **dataops** | **5** | **1,888** | **1** | **0** | **0** | **是** |
| inversion | 4 | 1,328 | 2 | export、other | 0 | 否 |
| **llm 诊断** | **3** | **1,097** | **1** | **0** | **0** | **是** |
| wellsection | 2 | 1,306 | 1 | documentsession、other | constraint、wellfacies | 否 |
| **合计** | **250** | **88,178** | — | | | |

「其它」34 个散件：`aiplanpresentation`、`algorithmadapters`、`algorithmpublish(+_prepare)`、
`analysisframework`、`analysisresultsync`、`boundaryeditrules`、`commanddispatcher`、
`depthconversionworkflow`、`evidenceinteraction`、`evidencerecord`、`evolutionworkflow`、
`faultinterpretationcontroller`、`faultsurfaceworkflow`、`mamcltool`、`mockseismicinputs`、
`officepreviewsession`、`petrophysbatch`、`propertymodelworkflow`、`realizationworkflow`、
`sectionworkbench`、`seismicresultpublisher`、`seismicwellintervals`、`surfacegridding`、
`tileoperationservice(+_prepare)`、`unitonnxservice`、`wellattachmentops`、`wellsitingworkflow`、
`welltopseditorworkflow`、`welltracksourcesession`、`welltrajectorylayer`、`workflows`、
`xmlpreviewsession`。

**读法**：主库里大部分体量集中在互耦的 capability / aichat / mapping / 单因素簇；
可以「干净切出来」的只有对比、dataops、llm 三组。三个已有小 STATIC 本身也是闭合的
（只被主库引用），说明先例模式成立。

---

## 4. 候选下一刀

### 4.1 候选 A（推荐）：`paleo_workflow_stratigraphy`

**源（15 cpp，5,125 行）与现挂点**

| 挂点文件 | 源 |
|---|---|
| `cmake/extra-data-service.cmake:43-46,83` | `stratigraphyworkflow.cpp`（+ `stratigraphyworkflow.h`）、`stratigraphyworkflow_edit.cpp`、`stratigraphyworkflow_versions.cpp`、`stratigraphygeometry.cpp`、`stratigraphyworkflow_settings.cpp`、`stratigraphyworkflow_templates.cpp`、`stratigraphyworkflow_preview.cpp` |
| `cmake/extra-stratigraphy-web.cmake:3-11` | `stratigraphywebadapter.cpp`、`stratigraphywebadapter_anchor.cpp`、`stratigraphysectionlinks.cpp`、`stratigraphywebworkflow.cpp`、`stratigraphyworkflow_web.cpp`、`stratigraphyworkflow_seqref.cpp`、`stratigraphyworkflow_sequence.cpp`、`stratigraphyworkflow_crosswell.cpp` |

对应头：`stratigraphygeometry.h`、`stratigraphysectionlinks.h`、`stratigraphywebadapter.h`、
`stratigraphywebadapter_internal.h`、`stratigraphywebanchor.h`、`stratigraphywebworkflow.h`、
`stratigraphyworkflow.h`、`stratigraphyworkflow_seqref.h`、`stratigraphyworkflow_state.h`。
其中 `stratigraphyworkflow.h:99`、`stratigraphywebworkflow.h:21` 含 `Q_OBJECT`，
AUTOMOC 归属要随源一起迁到子库（C2a 的做法是显式把 Q_OBJECT 头列入子库 `target_sources`）。

**闭合性证据**

- 组内 15 cpp + 9 头：include 的 `src/workflow` 头全部是对比组自己的（0 个外部 workflow 头）。
- 其它 `src/workflow` 文件 include 对比组头：0。按类型名（`StratigraphyWorkflow` /
  `StratigraphyWebWorkflow` / `StratigraphyWebAdapter` / `StratigraphySectionLinks` /
  `StratigraphyGeometry` 等在 workflow 头里定义的类型）反查其它 workflow 文件：0。
- 向下依赖（include）：`domain/`、`catalog/`、`io/`、`metadata/`、`services/`、
  `algorithms/stratigraphy/`、vendor `paleo_data/`、`paleo_stratigraphy/`；Qt 只用 Core 类
  （`QObject`/`QJson*`/`QFile`…），无 `Qgs*`、无 Widgets。

**组外消费者（只 include，不反向）**

- `src/ui/pages/stratigraphypage*.cpp`（10 个 TU）、`src/ui/paleomainwindow.cpp`、
  `paleomainwindow_attach.cpp`、`paleomainwindow_docks.cpp`、`src/app/main.cpp`。
  它们经 `paleo_ui` / `paleo_app` PUBLIC 链 `paleo_workflow`，主库再 PUBLIC 链子库即可拿到符号，
  不需要改 ui/app 的链接行。

**测试侧**

`LIBS` 含裸 `paleo_workflow` 的测试共 180 个；其中测试源**只** include 对比组 workflow 头的有 4 个：

| 测试 | 现 LIBS | 只链子库的可能性 |
|---|---|---|
| `tst_stratigraphy_web_adapter`（`cmake/extra-stratigraphy-web.cmake:56`） | `paleo_workflow paleo_algorithms Paleo::paleo_stratigraphy_service Qt6::Core` | **高**：只 include 对比组头 + services + vendor |
| `tst_stratigraphy_web_workflow`（`:59`） | `paleo_workflow paleo_algorithms paleo_services …` | **高**：同上 |
| `tst_stratigraphy_model`（`cmake/extra-data-service.cmake:79`） | `paleo_workflow paleo_services Paleo::paleo_data_service` | **高**：只 include `stratigraphyworkflow.h` + services/domain/io |
| `tst_stratigraphy_editing`（`:61`） | `paleo_ui paleo_workflow …` | 低：include 了 `ui/pages` 等 ui 头，仍需 `paleo_ui` |

#1177 的 `extra-stratigraphy-web.cmake` 里 9 个测试有 7 个本来就不链 `paleo_workflow`
（只链 `paleo_algorithms` + vendor），利好。

**建议链接草案（落地 PR 再定，按实测 include 校准）**

```cmake
# cmake/extra-stratigraphy-web.cmake（或新建 extra-workflow-stratigraphy.cmake，
# 新建时必须登记到根 CMakeLists.txt 的 _paleo_extra_manifest）
add_library(paleo_workflow_stratigraphy STATIC)
target_sources(paleo_workflow_stratigraphy PRIVATE
  # extra-data-service 7 个 + extra-stratigraphy-web 8 个，见上表；
  # Q_OBJECT 头 stratigraphyworkflow.h / stratigraphywebworkflow.h 一并列入
)
target_include_directories(paleo_workflow_stratigraphy PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_workflow_stratigraphy PUBLIC
  paleo_services paleo_algorithms paleo_io paleo_store
  Paleo::paleo_data_service Paleo::paleo_stratigraphy_service Qt6::Core)
# 生产切分：主库 PUBLIC 链子库，子库进入 paleo_ui / paleo_app 链接闭包
target_link_libraries(paleo_workflow PUBLIC paleo_workflow_stratigraphy)
```

同时从 `extra-data-service.cmake` / `extra-stratigraphy-web.cmake` 删除这 15 个源在
`paleo_workflow` 上的挂点，并刷新 `cmake/module-sources.json`。

### 4.2 候选 B（可选小刀）：`paleo_workflow_dataops`

- 5 cpp（1,888 行），单挂点 `cmake/extra-p1-data-commands.cmake:3-8`；只 include 自己的
  `dataopscommandservice.h`（含 `Q_OBJECT`）与 `catalog/datacatalog.h`、`services/dataopsstores.h`。
- 其它 workflow 组不引用；组外消费者是 `src/ui/pages/datalist*.cpp`、`entitypanel.h`。
- 测试 `tst_dataops_commands` / `tst_dataops_receipts`（`LIBS paleo_workflow paleo_store`）只
  include dataops 头 + catalog/services，可改链子库。
- 体量小（主库 2%），收益有限；可作为「第二次复刻先例」的低风险练习，或与 A 合并评估。

### 4.3 候选 C（可选小刀）：`paleo_workflow_llmdiagnostics`

- 3 cpp（1,097 行），单挂点 `cmake/extra-h6-agent-model-diagnostics.cmake:6-9`；只 include
  `ai/chat/*`。组外消费者 `src/ui/ai/aiconfigurationwiring.cpp`、`llmconfigdialog.h`。
- 测试 `tst_h6_modeldiagnostics`（`LIBS paleo_workflow paleo_ai`）只 include llm 头。
- 体量最小，优先级低于 A、B。

### 4.4 不推荐近期切的

| 组 | 原因 |
|---|---|
| capability | 中枢：被 agent-atoms、aichat、python-ops 等 7 个组引用；切出来后大量主库源仍依赖它，但子库自身也会反向依赖其它组 |
| aichat / toolrunner | 24 个挂点文件、依赖 capability/agent-atoms/results/tile 等 |
| mapping / workbench、constraint / 单因素 | 与 other/export/documentsession 互耦（双向 include） |
| python-ops | include `capabilityhost.h` / `capabilityrecovery.h` |
| wellsection（workflow 侧） | 与 documentsession/other 有依赖；E8 是 ui 侧 wellsection 下一包，二者不要混为一谈 |

---

## 5. 候选排序

| 序 | 候选 | 规模 | 闭合 | 挂点数 | 可瘦测试 | 判定 |
|---|---|---|---|---|---|---|
| 1 | `paleo_workflow_stratigraphy` | 15 cpp / 5,125 行（6%） | 是 | 2 | 3 个高可能 | **推荐下一刀** |
| 2 | `paleo_workflow_dataops` | 5 cpp / 1,888 行 | 是 | 1 | 2 | 可选，A 之后 |
| 3 | `paleo_workflow_llmdiagnostics` | 3 cpp / 1,097 行 | 是 | 1 | 1 | 可选，低优先 |

---

## 6. 求证实验（落地前必须做，可否证）

1. **闭合性复核（静态）**：重跑本文的 include / 类型引用扫描；若发现对比组 include
   其它 workflow 头，或其它 workflow 源 include 对比组头，先评估是否需要把被引用者一起迁入。
2. **链接闭合（构建）**：在独立分支把 15 源迁到子库，configure + 构建；再单独构建
   `tst_stratigraphy_web_adapter`、`tst_stratigraphy_web_workflow`、`tst_stratigraphy_model`
   只链 `paleo_workflow_stratigraphy`。若出现 `undefined reference` 指向主库符号 →
   记录缺失符号归属；**不要**先上 RESCAN，优先把缺失定义薄拆到下层或子库（C2a-theme 做法）。
   MSVC 与 GNU ld 都要看（GNU ld 单遍扫描更易暴露顺序问题）。
3. **增量可感（C0/E1 measure）**：同一台机器、同一配置，基线 vs 分支各跑：
   ```bash
   bash tools/measure_incremental.sh <build> src/workflow/stratigraphyworkflow_crosswell.cpp
   ```
   看「按 target 分组」摘要里：重归档的库是 `paleo_workflow_stratigraphy`（小）还是
   `paleo_workflow`（250 cpp）；重链了哪些测试/应用。**没有本机数字前不宣称收益。**
4. **审计**：`python tools/check_module_sources.py --check`、
   `python tools/check_layering.py --link-audit` 必须绿；`cmake/module-sources.json` 需出现
   新子库键（C2a 的 `paleo_ui_seismic` 即如此登记，注意脚本只解析 `target_sources`，
   `add_library(... 源列表)` 写法不会进清单）。
5. **行为不变**：聚焦测试 `tst_stratigraphy_*` 全绿；不改产品语义。

**止损**：实验 2 出现无法薄拆的反向依赖，或实验 3 增量集合没有缩小 → 放弃该刀，记录原因，
回到 RFC 重新排序候选。

---

## 7. 近程不做（明确）

- **不在本 PR 落地任何 CMake 拆分**：本 PR 只是 RFC 文档。
- 不切 capability / aichat-toolrunner / mapping-workbench / 单因素 / python-ops 等互耦大簇。
- 不挪 `src/workflow` 目录（顺应目录治理；与 C2a「不挪目录」同口径）。
- 不做 PCH（T6 默认不做）、Unity、C++20 named modules、运行时插件。
- 不把 Gate（#1179）扩展到 workflow 源归属——如需，另开切片评估。
- 不复制 `paleo_batchqueue` / `paleo_batchjobpanel` 「不进 app」的旁路语义。
- 不改 #1177 对比功能行为，不改测试断言。
- E8（ui wellsection 下一包）与 E7 并行规划、落地择序，不在本 RFC 内决定先后。

---

## 8. 待用户拍板

1. 下一刀是否选 `paleo_workflow_stratigraphy`（本文推荐），还是先做体量更小的 dataops 练手？
2. E7 落地与 E8（ui wellsection）谁先？

---

## 9. 盘点方法（可复现）

- 源归属：对 `CMakeLists.txt` + `cmake/*.cmake`（排除 `cmake/verify-*.cmake` 自检夹具）解析
  `add_library(paleo_workflow…)` / `target_sources(paleo_workflow…)` 的源条目，`${CMAKE_CURRENT_LIST_DIR}/../`
  前缀归一化。
- 组间耦合：对 `src/workflow/*.{h,cpp}` 的 `#include` 取 basename，若命中 `src/workflow` 下的头且
  归属组不同则计一条边；另按 workflow 头中**定义**的类型名（排除前向声明）反查候选组文件。
- 测试：解析 `add_paleo_test(...)` 的 `LIBS`，测试源按同名 `tests/**/<name>.cpp` 匹配后看其 include。
- 局限：静态 include 分析看不到宏/模板间接依赖与链接期符号；最终以 §6 实验 2 的链接结果为准。
