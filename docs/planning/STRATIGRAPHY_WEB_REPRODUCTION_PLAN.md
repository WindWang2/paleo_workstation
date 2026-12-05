# 地层对比 Web 算法复现方案

日期：2026-12-05。Paleo 基线：master `177be71d`。状态：**主链已实施，工程对拍通过；地质精度与正式桌面验收待补**。

本方案把独立 Web 项目 `C:\Users\wangj.KEVIN\projects\独立Web项目_20261004` 的
“聚类 → 层序生成 → 连井”主链复现到 Paleo。生产实现采用 **C++20**；Python 原码只作为
开发期黄金对照和临时研究侧车，不进入默认运行时，也不替代 C++ 主线边界。

遵循[主架构](../PALEO_QGIS_PLAN.md)、[C++ 主线边界](../CPP_PRIMARY_BOUNDARY.md)、
[UI 分层契约](../UI_LAYER_PLAN.md)与[仓库规则](../../AGENTS.md)。需求状态维护在
[TODOS](../../TODOS.md)，逐批实现与验收证据写入 `docs/progress/`。

> **v2 修订说明**：v1 经 gstack CEO 与 Eng 评审（报告见文末），正文按评审结论和已拍板的决策修订。
> 新增 §0、§4.2、§4.4、§4.5、§4.6、§5.5、§6.4、§11；改写 §2、§5.3、§7、§8.1、§9、§10；
> 原 §11“待确认事项”改为 §12“已决策事项与递延项”，原 §12“实施记录”顺延为 §13。
> 决策清单见 §12。标“待填”的内容需要项目作者补充，实现者不得代填。
> 2026-12-05 补充：用户明确核心交互是拖动层序界线上下调整，写成 §4.5 和决策 D12。
> 2026-12-05 补充：用户要求复用本系统已有的井道图等代码，已有内容不重复造轮子。复用清单见 §4.6，
> §4.1、§6.1、§7.3、§8.1、§9.1 据此修订（决策 D13）。
> v1 原文备份：`~/.gstack/projects/WindWang2-paleo_workstation/master-stratigraphy-web-restore-20261205-120637.md`。

## 0. 问题、验收口径与上游角色

### 0.1 要解决什么问题

Paleo 已有一套原生地层对比（2026-10-29，#824），但它移植自另一份 ZIP 交付包，与 Web 工作台不是同一套算法：
层序是“多尺度事件 DP + 模板比例”，聚类是“64 分箱归一化 GR 的确定性 KMeans”，连井是“同名顶匹配”。
Web 工作台是“候选组 + 半马尔可夫 beam + 运行时路径重选”“人工旋回/GR/PACE 距离融合 + 平均链接层次聚类”
“FeatureBank + NW 区间匹配 + 不交叉路由”（逐项对照见 §3）。同一批井，两套引擎给出不同的分组、界面深度和连井关系。

需求：

1. 地质师在 Web 工作台上已经验证过的分组、层序和连井结果，能在 Paleo 内对同一批井算出来，
   并可保存、重算、追溯、人工修订，不必在两个工具之间来回倒数据。
2. 28 口人工解释井上已确认的成果，在 Paleo 内复现到 §0.2 声明的精度，而不是“另一套答案”。
3. 算法生成层序之后，直接拖动层序之间的界线上下调整；改一处不必重跑，也不必另开编辑器
   （用户 2026-12-05 明确，交互契约见 §4.5）。

需求方与地质验收人：**待填**。没有点名的验收人，不启动 W0.5 之后的工作包。

### 0.2 验收口径

三层，缺一层不算完成：

| 层 | 回答的问题 | 判据 | 何时量 |
|---|---|---|---|
| 工程对拍 | C++ 是否等于冻结的 Web 实现 | §6.3 | 每批 |
| 地质精度 | 新结果是否不比现有途径差 | 留一井盲测，见下 | W0.5 量基线；增量 3、增量 4 复测 |
| 用户可见行为 | 地质师能否按预期完成工作 | §9.3 桌面验收 | 每个带界面的增量 |

地质精度基线（上线条件）：

- 数据：28 口人工解释井。层序与连井做留一井盲测：每轮留一口井，不让它参与模板统计和参考井选择，
  只用它的曲线预测，再与该井的人工解释比较；轮换到每口井都被留出一次。聚类用全集计算后与人工分组比较。
- 指标：(a) 三级/四级层序界面落在人工界面 ±X m 内的比例，漏报和多报分别计数；
  (b) 聚类分组与人工分组的一致率（逐井标签和 ARI）；(c) 连井关系与人工连线的吻合率。
  X 由地质验收人定（**待填**），建议三级、四级各一档。
- 参比对象：同一份输入分别跑 Paleo 现有引擎、Web 冻结实现（Python）、C++ 新引擎，三列并排。
- 上线条件：C++ 新引擎在 (a)(b)(c) 上不劣于 Web 冻结实现（差值在井间波动范围内），且优于 Paleo 现有引擎。
  达不到，新路径不成为默认入口。
- 局限：28 口井同属一个工区，结论不外推；换工区要重做基线。

### 0.3 上游角色与权威实现

| 事项 | 决定 |
|---|---|
| 冻结身份 | 以 Web 原始仓库的提交号为准。交付目录不是 git 仓库；拿不到原始仓库提交号时，以交付快照清单（路径 + SHA-256 + 快照日期）冻结，并在清单里写明“与上游的差异未核对” |
| 权威实现 | C++ 通过工程对拍后，Paleo C++ 是唯一权威实现；Web 项目冻结为参考实现，只读，不再承载生产算法演进 |
| 后续演进 | 算法改进只在 Paleo 立项，结果按统一文档模型记版本。Web 上游的新改动不自动跟进；需要时作为新批次重新冻结、重新对拍 |
| 上游修改 | 只有 §5.5 的并列修复允许改上游，而且在原始仓库改、重新冻结后再对拍。交付目录不改 |
| 许可 | Web 目录没有 LICENSE 文件。参考源码入库前，由项目作者在 `tools/reference/stratigraphy-web/README.md` 写明权利人与使用范围（**待填**）；写明之前 W0 不把源码复制进仓库 |

## 1. 目标、范围与成功条件

### 1.1 用户目标

1. 按 Web 项目的聚类规则判断哪些井可以连接、哪些井应排除或单独分组。
2. 按 Web 项目的层序引擎生成三级／四级层序、界面候选、置信度和诊断。
3. 按 Web 项目的连井规则生成井间对应、处理缺失区间并解决显示交叉。
4. 结果可保存、可重算、可撤销、可追溯，并与 Paleo 现有解释版本和任务中心一致。
5. 算法生成的层序界面可以在井道里直接上下拖动调整，一次拖动对应一次撤销。

### 1.2 成功条件

- 工程对拍：相同冻结输入下，C++ 与 Python 黄金样例的聚类标签、距离矩阵、层序界面、匹配对和路由冲突一致；
  数值核在声明容差内一致；标签、顺序、冲突集合必须精确一致（并列的处理见 §5.5）。
- 地质精度：达到 §0.2 的上线条件。
- 不修改原始曲线、原始分层或来源声明；算法结果与人工解释分开保存。
- 计算在 `PaleoTaskService` 后台执行，支持取消、切工程代次失效和失败诊断。
- 视图只呈现结果并发送编辑意图；算法核心不依赖 QtWidgets 或 QGIS 控件。
- 不重复实现：本系统已有的井道图、连井剖面、工作流、持久化、数值核和对拍工具一律复用，清单见 §4.6。
  确需新写的，在清单里说明为什么已有代码不够用。
- 28 口井的真实资料（经环境变量提供，不入库）和合成边界用例均通过；性能预算以实测记录，不用提高超时掩盖回归。

### 1.3 本轮范围

| 纳入 | 暂不纳入 |
|---|---|
| `partition.py` 的 hybrid/manual/GR/PACE 四种聚类依据 | T70/T80 训练模型及 CatBoost/LightGBM/XGBoost/Torch 推理链 |
| 默认 `internal_sequence` 半马尔可夫/DTW 层序引擎，含运行时路径重选（§5.3） | `canonical_events` 试验路线（默认路线验收后单独排期） |
| `FeatureBank`、NW 区间匹配、连井路由 | 完整盲测工作流、地震图像自动追踪、区域背景渲染 |
| Paleo 解释版本、任务、UI 和连井图件接入 | Web 前端像素级复刻、Office/PDF 导出形态复刻 |
| 空间分区 `spatial_cells`（后置到增量 4，见 §7） | 层序引擎的试验分支（landmark、texture、cycle-consistency 等；被请求时明确报 unsupported） |

## 2. Web 源码基线与算法冻结

外部目录不作为运行路径引用。实施时把需要的 Python 原码、模板和测试以只读参考形式放入
`tools/reference/stratigraphy-web/`，记录来源、SHA-256 和许可；不复制到 `src/`，不进入默认安装。

### 2.1 入口文件

当前已核实的入口文件：

| 文件 | SHA-256 |
|---|---|
| `interpretation_workspace/partition.py` | `9c4b74e0ac669c3a9bc55479804e86eeafa413cf53f687e0ee7db40ebde5ed92` |
| `interpretation_workspace/internal_workflow.py` | `8bbc173877ac9a5d5979d7ed09fe7ae5e006ed17709e5a7282d71f0e90f880c8` |
| `interpretation_workspace/internal_events.py` | `d96e931847e28348be707f54d919f2029fa600d64cd38dc11700cefb38df8944` |
| `interpretation_workspace/segment_framework.py` | `f807683ed2183fc5c2c0c84ab4ae9ffca9ba55b77660a712ed2bf50dc4ccbb79` |
| `interpretation_workspace/adapters.py` | `626909b81786abbdc9cb22ed5dab6e196473568e540ea5cb86021089d34f66cd` |
| `interpretation_workspace/correlation_view.py` | `5f5e2eab73d7a6852844deb518a67d7f51589adb0257926537deb5630b23e607` |
| `interpretation_workspace/correlation_routing.py` | `7a7fa3b682923a1e910e17552f25ffe0bdb7bb658c89cf6f43d7f6a632e714b7` |
| `blind_correlation/internal_sequence.py` | `51445c5a07d02ffa86ed49f49237af862470b2033a5bbafa5d0f16b7789b982a` |
| `blind_correlation/formation_locator.py` | `c2ed704ad9e43ef0f931c42b52e1f74e2a7ab9fdee4e0576f157e781d84a101c` |
| `blind_correlation/pace_direction.py` | `02dba2399420f800fe56f7b1fe3615ae556979fa512ea176d81123a0c7d36434` |
| `blind_correlation/workflow/features.py` | `0eb55dedb81527aa4bc47fb6768d1dbcdf3235b9bf8a8c6bc06b40914566a3b6` |
| `blind_correlation/workflow/crosswell.py` | `4ed03b93c48c12e7d24aa2ace266cdb6fce564f31767a0e717860ef7b0277ee0` |
| `blind_correlation/workflow/regional.py` | `2c345149dedc71f344f64c59c0befaa7d6509c525983c4843ead1dac22dcf13d` |
| `algorithms.py` | `639a1b33bb8c87ca7c3c0582efce9540e572b44b6620a6a9cb596e63bdf4caa1` |
| `enping-correlation-integration/artifacts/development-v0.4/sequence_templates.json` | `b9c639ff1c9bfe194e8439f4905402400e8fdd3495047beecc5601bbce011cb2` |

### 2.2 传递闭包

上表是入口，不是闭包。入口文件直接或间接 import 的模块同样影响数值结果，必须一起冻结。
初步扫描到入口之外还有约 4,600 行相关代码；W0 用 import 追踪生成完整清单，每个模块归入三类之一：
需移植逻辑、仅 I/O 或文档模型（由 Paleo 对应物替代）、默认路径不经过。

| 模块 | 约行数 | 初步归类（以 W0 清单为准） |
|---|---|---|
| `blind_correlation/contracts.py` | 617 | 数值约定需移植；数据类不移植 |
| `blind_correlation/censoring.py` | 268 | 默认路径是否经过，待确认 |
| `blind_correlation/validation.py` | 226 | 参考井选择，待确认 |
| `blind_correlation/domains.py` | 222 | 待确认 |
| `blind_correlation/topology.py` | 174 | 待确认 |
| `blind_correlation/prefix_support.py` | 76 | 待确认 |
| `blind_correlation/data.py` | 约 490 | 仅 I/O；其中的输入归一化规则要移植（§5.1） |
| `blind_correlation/workflow/inputs.py` | 279 | 仅 I/O |
| `validation/dev0accuracy_wavelet_core.py` | 204 | 需移植：路径重选的小波证据（§5.3）；依赖 pandas、PyWavelets |
| `interpretation_workspace/` 下的 `model.py`、`data.py`、`internal_model.py`、`horizon_model.py`、`manual_results.py`、`paleontology_inventory.py`、`well_ids.py`、`spatial.py`、`config.py` | 合计约 1,400 | 多为文档模型与 I/O，待逐个归类 |
| `results.py` | 331 | 待确认 |

行数来自评审时的扫描。

### 2.3 冻结内容

- 输入字段、缺失值、深度轴、单位、T70/T80 框架和人工旋回优先级。
- 算法参数默认值、候选数量、beam 宽度、阈值、权重和舍入点。
- 输出 schema、状态词、置信度含义、诊断字段和冲突原因。
- 工作区生效配置（§2.4）：工作台调用引擎时实际传入的参数，不等于引擎类的库默认值。
- 输入归一化规则（§5.1）和并列裁决顺序（§5.5）。
- Python 依赖版本与执行环境（§2.5）；Windows 下统一 `PYTHONUTF8=1`，禁止依赖系统默认 GBK。

### 2.4 工作区生效配置

| 环节 | 生效配置 | 出处 |
|---|---|---|
| 层序引擎 | `InternalSequenceConfig(allow_partial_sequence=True, use_lithology_score=False)`，其余取类默认值 | `interpretation_workspace/adapters.py:399` |
| 路径重选 | 每段预测后调用 `refine_internal_path(pred, target, PredictionConfig())`：`log_points=8000`、`internal_selector="runtime_wavelet_fusion"`、`wavelet_weight=.25` | `adapters.py:400`；`blind_correlation/workflow/regional.py:33,39,40` |
| 聚类 | `run_partition`：组数取 `options['clusterCount']`（默认 0，自动阈值），灵敏度取 `options['sensitivity']`（默认 55），合法范围 0–8 和 0–100；朵叶体取 `spatial/朵叶体.geojson`；T70/T80 依次取项目拾取、组顶 CSV（恩平组）、已发布的人工 JSON，都没有则报错 | `interpretation_workspace/partition.py:265-269` |
| 连井 | 按剖面井序取相邻井对逐一匹配；路由优先级见 §5.4 | `adapters.py:436`；`correlation_routing.py:113` |
| 默认开启的开关 | `use_advanced_candidate_features`、`use_diverse_cycle_paths`、`conservative_projection_forced_top` 和 4 个诊断导出开关默认开启 | W0 把 `InternalSequenceConfig` 与 `PredictionConfig` 的全部字段逐项抄录成附录，C++ 配置结构一一对应 |

聚类依据 `method` 的函数默认值是 `pace`；工作台实际传入的值由 W0 核对 `internal_workflow.py` 的调用点后写进附录。

### 2.5 黄金环境

Web 目录里并存三套数值环境：系统 Anaconda、交付包自带的 `.venv`（Linux 布局，Python 3.14.7）、
`requirements.txt`（建议 Python 3.10）。本次评估在 Windows 上用的是系统 Anaconda Python 3.13.9：
NumPy 2.4.4、SciPy 1.16.3、scikit-learn 1.7.2、Shapely 2.1.2、pandas 2.3.3。它只是评估证据，不是最终锁。

- W0 与项目作者确认交付成果实际由哪套环境产生（**待填**），用带 sha256 的 `requirements.lock` 重建，
  虚拟环境建在仓库之外。
- 黄金 manifest 记录包版本和锁文件哈希；比对器直接复用 `tools/reference/singlefactor/compare_results.py`（§6.1）。
- NumPy 按 CPU 特性集选择不同内核，结果可能有末位差异。对拍机固定一套 CPU 特性集并记入 manifest；
  数值容差按 §6.3 的尺度相对口径，不要求绝对末位相等。

## 3. Paleo 现状与差距

| 能力 | Paleo 现状 | 与 Web 目标的差距 |
|---|---|---|
| PACE/INCOSIN | `vendor/Data_service/src/stratigraphy/core/signals.cpp` 已有 Burg、FFT/Hilbert、Fischer | 需对拍确认重采样、缺口、归一化和相位边界语义 |
| 层序划分 | `interpretation.cpp` 的多尺度事件 DP + 模板比例 | Web 默认是候选组 + DTW + 半马尔可夫 beam，二者不等价 |
| 聚类 | `workflow.cpp` 的 64 分箱归一化 GR 确定性 KMeans | Web 是人工旋回/GR/PACE 距离融合 + 平均链接层次聚类 |
| 连井 | `src/domain/wellsection.cpp` 同名顶匹配；地震缝按道端点连线 | 缺 FeatureBank、NW 区间匹配和不交叉路由 |
| 持久化 | Data_service `InterpretationDocument`、解释修订、模板和聚类 | 分区快照、连井关系和完整算法诊断需扩展契约 |
| 任务与 UI | `PaleoTaskService`、`StratigraphyPage`、`WellCorrelationPanel` | 可复用；需增加新结果模型和人工复核交互 |
| 数值基础 | 自研 FFT、KMeans/GMM、GEOS C API | 缺层次聚类、DTW、PCHIP、SciPy 滤波/找峰等价实现 |
| 通用聚类核 | `src/algorithms/cluster/cluster.h`：KMeans、GMM、凸包、点在多边形内 | 没有平均链接层次聚类、silhouette、ARI，需新写；点面判定可复用 |
| GEOS 薄封装 | `src/algorithms/singlefactor/geosutil.h`：reentrant 句柄、多边形构造、并集等，按 shapely 语义逐项等价 | 空间分区的裁剪和并集直接复用，不必经 QGIS |
| 引擎选择 | 没有引擎选择机制；模板推荐存在 `viewStateJson` 里（`stratigraphyworkflow.cpp:229-231`） | 需要算法版本字段和默认入口开关（§11）；解释事实迁到 SDK 字段（§4.3） |

## 4. 目标架构与职责

### 4.1 分层落点

| 层 | 拟议落点 | 职责 |
|---|---|---|
| 数据/算法 | `src/algorithms/stratigraphy/` | 纯数值核：归一化、重采样、滤波、找峰、PCHIP、mexh 小波、DTW、NW、PACE/Fischer 方向、层次聚类、路径重选、路由 |
| 数据 | `src/domain/stratigraphyweb/` | Web 兼容输入、结果、诊断、分区和连井关系值类型；不读文件、不画图 |
| 数据 | 现有 `src/services/stratigraphyediting.{h,cpp}`、`stratigraphyexport.*` | 在现有门面上加“把新引擎结果写进文档”的函数；不新建 store；不新增 `paleo_data/` include（§4.2） |
| 功能 | 现有 `StratigraphyWorkflow` 家族（`src/workflow/stratigraphyworkflow*`，新增 `stratigraphyworkflow_web*.cpp`） | 在现有类上加聚类、层序、连井的引擎入口；任务、取消、代次、版本、保存、撤销全部沿用 |
| QGIS 封装 | 增量 0–3 不新增 | 纯 GEOS 计算在 `src/algorithms`（有先例）；空间分区的地图图层渲染到增量 4 再定 |
| 视图 | 现有 `src/ui/pages/stratigraphypage_*`、`src/ui/wellcomposite/*`、`src/ui/correlation/*`、`src/ui/correlationpanel.*` | 全部复用现有井道图、分组对话框、结果表和连井剖面，只加控件和列，不新写图件；只发意图 |
| 组装根 | `src/app/*stratigraphy*` | 注入 Data_service、TaskService、存储和视图信号 |
| 测试壳 | `tools/reference/stratigraphy-web/`、`tests/tst_stratigraphy_web_*` | Python 黄金生成器、稳定性探针、C++ 对拍、集成和性能测试 |

约束：

- 不新增顶层模块词表；复用现有 `algorithms/domain/services/workflow/ui/app`。
- 每个 `src/` 文件头三行保留 `// 层：数据|功能|QGIS 封装|视图|组装根|测试壳`。
- 算法核只接受拥有的值类型，不直接打开文件、不访问 SQLite、不创建 QWidget。
- 视图不 include `algorithms/*`，不直接调用 Python，不写工程目录。
- 纯 GEOS 裁剪放 `src/algorithms`；`src/qgis` 只做 QGIS 对象转换。

### 4.2 接线约束

- **`paleo_data/` 直连冻结**：`tools/check_layering.py` 对新文件直接 include `<paleo_data/...>` 判失败（#970）。
  现有 93 个文件登记在 `tools/paleo-data-include-baseline.txt`，与地层相关的是 `stratigraphyediting.h`、
  `stratigraphyexport.h`、`stratigraphymodel.cpp`、`stratigraphygeometry.h`、`stratigraphyworkflow_edit.cpp`、
  `stratigraphyworkflow_versions.cpp`。新文件需要 Data_service 类型时走这些已在基线的门面（扩展现有文件），
  或经 `paleo_stratigraphy/` 头（`conventions.h`、`core.h`、`quick_workflow.h`、`time_depth_selection.h`、
  `workflow.h`，不在冻结范围）。基线只缩不涨。现有 `StratigraphyWorkflow` 就是这样接的
  （`stratigraphyworkflow_state.h` 走 `paleo_stratigraphy/quick_workflow.h`），新文件照此。
- **长任务走 `JobRunner`**（`src/services/jobrunner.h`）的 prepare、compute、commit 三段：compute 在后台线程，
  不碰可变的 `InterpretationDocument`；commit 回到界面线程；取消与切工程代次失效沿用 `PaleoTaskService`。
- **规模闸**：`tools/check_file_budget.py --strict` 限文件 1000 行、函数 200 行、长行 180。层序引擎的 `predict()`
  在 Python 侧约 1,187 行，C++ 必须按 §8.1 拆；`correlationpanel.cpp` 现 812 行，不再往里加逻辑。
- **构建登记**：新源文件显式登记到对应的 `cmake/extra-*.cmake`（地层页面现在 `cmake/extra-data-service.cmake`），
  不用 glob；新测试统一 `add_paleo_test(name LIBS ...)`。

### 4.3 与 Data_service 的边界

第一生产批次优先复用现有 `InterpretationDocument`：

- `wells[].boundaries/cycles/series` 保存层序结果。
- `clusterings[]` 保存井群成员；`parametersJson` 保存距离矩阵、诊断和输入摘要。
- `runs[].parametersJson/diagnosticsJson` 保存算法版本、参数、候选和路径诊断。
- `boundaries[].evidenceJson` 保存界面证据、替代候选和人工保护信息。

诊断 JSON 必须有版本和字节上限。超出上限的候选矩阵、路径池和数值数组保存为受管工件，
JSON 只保留摘要和工件引用；不得把无界路径诊断塞进解释修订。

以下内容需要独立 SDK 契约扩展，不能塞进视图状态：

- 分区快照：朵叶体、单元、软成员度、外推比例、来源 SHA 和人工修订。
- 连井关系：左右井、左右层序/界面、匹配分数、跳过原因、确认状态和路由冲突。
- 输入清单：实际消费的曲线版本、框架修订、模板 SHA 和分区输入。
- 受管工件：超过 JSON 上限的数值数组的存储、引用格式和生命周期。

SDK 契约的三条要求：

1. **对齐统一文档模型**（[UNIFIED_DOCUMENT_MODEL.md](../architecture/UNIFIED_DOCUMENT_MODEL.md)）：算法结果是一个
   ResultVersion（resultId + revision + inputManifestId），人工采用走 EditInterpretation/CommitResult；
   输入清单复用 `inputManifestId`，不另造一套来源记录。
2. **草案提前**：W0 产出 SDK 契约草案（字段、schema 版本、字节上限、工件引用格式）并提 SDK PR。
   W1–W4 的纯算法部分只依赖草案里的输入结构，不等 SDK 合入。
3. **版本守卫**：解释修订是整文档快照，解码时丢弃未知字段，旧版程序打开再保存会抹掉新字段。
   新字段必须随 schema 版本号一起引入；W0 核对存储层对未知 schema 的现行行为，要求是明确拒绝，不是静默丢弃。

若扩展落在 `vendor/Data_service`，先提独立 SDK PR 并更新 gitlink；主仓的持久化实现等待 SDK 合入。
未扩展前，生产入口对需要这些结构的能力返回明确 unavailable，不用 `viewStateJson` 冒充领域事实。

存量的 `uniformTemplatePlan`（`src/workflow/stratigraphyworkflow.cpp:229-231`）属于解释事实，随 W5 迁到 SDK 字段，
`viewStateJson` 只留视图状态。迁移涉及存量工程，单列递延项（§12），不在本方案内自动完成。

### 4.4 核的落点与复用规则

| 核 | 放哪 | 规则 |
|---|---|---|
| 层序引擎及其专属信号核（候选特征、转移矩阵、beam、路径重选的小波证据） | 主仓 `src/algorithms/stratigraphy/`，新写 | 对拍冻结的 Web 实现 |
| Burg 与余弦相位（INPEFA） | 先对拍，再决定 | Data_service `signals.cpp` 已有。它只用 Web `algorithms.py` 的 12 样本数组在 1e-9 下对拍过（`vendor/Data_service/docs/stratigraphy-algorithms.md:243`），样本太小。W1c 先用 Web 原码在 28 口井全数组上生成黄金，达到 §6.3 容差才复用；达不到就在主仓新写，并写明不复用的原因 |
| 平均链接层次聚类、silhouette、ARI | 主仓新写 | `src/algorithms/cluster/cluster.h` 没有；放 `stratigraphy/` 或 `cluster/` 在 W1a 定 |
| 点在多边形内 | 复用 `cluster::inPolygon` | 精确裁剪仍用 GEOS |
| EMD | 不移植 | 引擎路径调用 `calculate_incosin(gr, mode="inpefa", inpefa_data=pace_curve)`（`internal_sequence.py:922-925`），EMD 只在 `mode="emd_select"` 时计算（`algorithms.py:193-224`）。W0 的调用追踪若证明默认路径经过 EMD，再改这里 |

### 4.5 交互契约：拖动层序界面

用户明确的核心交互（2026-12-05）：算法生成层序之后，直接拖动层序之间的界线上下调整。
[DESIGN.md](../../DESIGN.md) 已经为地层页规定了这条交互：“井道图是人工解释的操作面……选中界线可拖动……
一次拖动产生一次撤销记录”。第一代引擎的结果现在就是这样工作的。新引擎的层序写进同一份
`InterpretationDocument` 的 `wells[].boundaries` 和 `cycles`，走同一条链路，不另做第二套编辑面：

| 步骤 | 现有实现 | 新引擎要补的 |
|---|---|---|
| 按下 | 编辑模式下命中界线即开始拖动，发出 `markerSelected`，页面选中该界面（`src/ui/wellcomposite/compositebody.cpp:290-308`） | 无 |
| 拖动中 | 被拖的界线高亮并跟随鼠标，只上下移动，吸附到深度整刻度（6 px 内）；此时不写文档、不进历史（`compositebody.cpp:338-365`） | 可拖范围由工作流给出，视图只负责不越界 |
| 松手 | 只提交一次：`boundaryDepthEdited` → `StratigraphyWorkflow::moveBoundary` → `refreshPreview()`（`src/ui/wellcomposite/paneledit.cpp:103-108`、`src/ui/pages/stratigraphypage_preview.cpp:24-29`） | 工作流先按吸附规则定最终深度，再提交；视图发的信号多带一个“是否自由放置” |
| 落盘 | `stratigraphy_edit::move` 调 SDK `moveBoundary`：写新深度，置 `source="manual"`、`locked=true`、`status="review"`，相邻旋回置 `review`；`validateInterpretation` 不过则整体拒绝，界面回到原位（`src/services/stratigraphyediting.cpp:57-63`、`vendor/Data_service/src/stratigraphy/core/interpretation.cpp:127-152`） | 无 |
| 撤销 | 一次拖动一条审计记录（`move_boundary`）、一条撤销记录（`src/workflow/stratigraphyworkflow_edit.cpp:35-56`） | 无 |

规则：

- **只动被拖的这一条界面**。层序通过 `topBoundaryId/bottomBoundaryId` 引用界面，上下两个层序随之变厚变薄，
  不需要重算；其它界面不动。Web 工作台也是这样。
- **吸附**：松手位置 6 m 以内有候选界面时，吸附到最近的候选，并列时取证据分高者；按住 Alt 拖动是自由放置，不吸附。
  吸附是业务规则，放在工作流；视图只发松手深度和是否自由放置。
- **可拖范围**：上下相邻界面之间，各留 2 m。范围由工作流按文档算出。`WellCompositeCanvas` 和数据预览共用，
  范围用可选的回调提供，不改变数据预览里拖动 TOP 的现有行为。
- **拖动之后**：界面变成人工、锁定、待复核。算法原来的深度留在 `originalMd`，证据留在 `evidenceJson`，
  审计记录里有调整前后的深度。重新计算时，锁定的界面作为硬约束锚点，引擎只在相邻锚点之间重排（§5.3 的逐段循环）。
- **解锁**：在右侧原生属性表里改保护状态（现有 `editBoundary`），不新增双击解锁手势。
- **候选与置信度**：选中界面时，右侧属性表列出该界面的候选深度和证据分（标明“非概率”），以及界面置信度。
- **哪些界面可拖**：层序之间的内部界面都可拖。区域界面（T70/T72/T73/T80）沿用现行规则，可拖，拖后提示复核相邻段。
  测井观测的顶底不是界面。

第一版不做，列在 §12.3：

- Web 的“局部自动修复”：锁定界面后用约束解码重排周边界面。它需要 `ConstrainedSqDecoder`、`AdaptiveAnchorBlock`
  和运行时候选图，是另一块移植；重算按钮能覆盖大部分需要。
- 井道上的候选刻度、悬浮候选卡片、拖动中的深度浮层。按 DESIGN.md 不新增界面元素。

交互参照是 Web 工作台前端的三个文件，取自 `web_prototype/`。它们不在 §2.1 的算法闭包里；
W0 把交互参数（吸附容差 6 m 见 `app.js:4362`，相邻余量 2 m 见 `correlation_editor.js:183-185`，
`nearestCandidate` 见 `constrained_sq_decoder.js:197-201`）抄进附录：

| 文件 | 行数 | SHA-256 |
|---|---|---|
| `correlation_editor.js`（界线手柄、拖动范围、松手回调） | 223 | `6917e6ff48c1c7bfb5640c3588a6ae52b33a1c4021a9d4869930f0f0a614c670` |
| `constrained_sq_decoder.js`（`nearestCandidate`） | 209 | `a5d3a9d6279be7bcce4ead9d6e85658ba07d1d8ecf1e8591a97f5025d00f264f` |
| `app.js`（`lockCorrelationBoundary`，`:4358-4418`） | 5,534 | `ef6bd04ec07aa58dfdc1916f14f0fb80b126339e29aebc04b6d690defb5f0e24` |

### 4.6 复用清单：已有代码不重写

用户要求（2026-12-05）：注意复用本系统已有的井道图等代码，已有的内容不重复造轮子。
下表是对仓库逐项核对的结果（基线 `177be71d`）。标“复用”的不得另起一套；“新写”才是实现工作量。

**工作流与持久化**

| 能力 | 已有 | 方案 |
|---|---|---|
| 解释文档的生命周期：打开工程、加载井、计算、版本、保存、撤销和重做 | `StratigraphyWorkflow`（`src/workflow/stratigraphyworkflow*`，8 个文件）。后台计算 `runCalculation` 走 `PaleoTaskService`，在文档副本上算 | 在这个类上加聚类、层序、连井的引擎入口，实现拆进新的 `stratigraphyworkflow_web*.cpp`。不新建并行的工作流类：两个对象改同一份文档，会有两套撤销栈 |
| 引擎选择 | `CorrelationAlgorithmProfile`（`document.profile`，已有 `setProfile()`） | 用它承载，不另造配置对象；字段怎么放随 W0 的 SDK 契约草案 |
| 聚类预览与保存 | `previewClustering(count)`、`saveClustering()`；SDK `clusterWells` | 同名入口加“依据、灵敏度”参数，结果仍存 `clusterings[]` |
| 编辑规则与审计 | `src/services/stratigraphyediting.{h,cpp}`；SDK `moveBoundary`、`validateInterpretation` | “把新引擎结果写进文档”的函数加在这个文件里，不新建 store |
| 导出 | `src/services/stratigraphyexport.{h,cpp}` | 复用 |
| 事务型编排（取消、进度、失败记入 run） | SDK `paleo_stratigraphy/workflow.h`：`calculateHorizons`、`deriveForSegments`、`propagateTemplates` | 新引擎沿用同一约定：输入不改，取消不返回半成品，编排函数不负责保存 |

**界面**

| 界面 | 已有 | 方案 |
|---|---|---|
| 井道图：曲线道、深度尺、标志层线、界线拖动、并排对比 | `WellCompositePanel`、`WellCompositeCanvas`、`MultiWellView`（`src/ui/wellcomposite/`）；地层页用 `m_section` 装载（`stratigraphypage_preview.cpp`） | 直接复用，不写第二套井道图。新引擎的层序写进文档后由 `refreshPreview()` 画出；拖动见 §4.5 |
| 分组 | `StratigraphyPage::showClustering()`（`stratigraphypage_settings.cpp:43-52`）：分组数输入、“井群分组与人工修订”表格、人工改组后保存 | 在原对话框上加“依据”和“灵敏度”，表格和人工修订不动 |
| 结果表与派生曲线图 | `StratigraphyPage::m_results`（7 列 `QTableWidget`）、`StratigraphyResultPlot` | 加列（置信度、状态），不另起表格 |
| 界面属性（名称、深度、保护） | 右侧原生属性表，`editBoundary` | 候选与置信度加在这里（§4.5） |
| 连井剖面：井柱、道、深度尺、标志层线及其拖动 | `WellCorrelationPanel`（`src/ui/correlationpanel.cpp`，812 行）；`HorizonMarkerSet` 与 `src/ui/correlation/` 下的 `correlationtrack`、`correlationwellcolumn`、`depthruler`、`horizonmarkers` | 绘制全部复用。新路由只决定画哪些连线、各走哪条 lane，结果交给现有场景；按 `horizonmarkers.cpp` 的组合方式加一个文件 |
| 连线模型 | `src/domain/wellsection.h`：`Link`（顶名、左右 MD）、`links()`、`LinkOverride`、`linkConnected()` | NW 匹配出的对应关系映射成同样的连线结构后再画；人工改接仍走 `LinkOverride` |
| 页面拆分与登记 | `stratigraphypage_*.cpp` 家族；`cmake/extra-data-service.cmake:48-55` | 新的界面代码作为家族的新拆分文件登记，不新建页面 |

**数值核**

| 核 | 已有 | 方案 |
|---|---|---|
| Burg、余弦相位（INPEFA） | SDK `paleo_stratigraphy::burgPace`、`cosinePhase` | 先在 28 井全数组上对拍，再复用（§4.4） |
| 曲线派生、旋回事件检测、Fischer 变换 | SDK `deriveCurves`、`detectCycleEvents`、`fischerCdmt` | 现有引擎继续用；Web 的 PACE/Fischer 区间方向对拍后决定 |
| 重采样（步长、缺口、填充） | 在 SDK `deriveCurves` 内部（`CorrelationAlgorithmProfile` 的 `sampleStep`、`maxGap`、`padding`），没有单独导出 | 不在主仓另写一套不同口径的重采样；需要独立函数时，随 W0 的 SDK 契约草案请 SDK 导出 |
| 墨西哥帽小波 | `src/algorithms/inversion/wavelet.h` 的 `makeRicker`（Ricker 就是墨西哥帽） | 路径重选的 4 个尺度先用它生成核再做卷积，对拍 PyWavelets 确认尺度换算和幅值常数；不另写小波族 |
| 分位数 | `paleo::ensemble::quantileOf`（`src/algorithms/ensemblestats.h`，type-7 线性插值，与 NumPy 默认方法一致） | 复用 |
| 点在多边形内 | `cluster::inPolygon`、`PreparedHull`（`src/algorithms/cluster/cluster.h`、`paleoalgorithms.h`） | 复用 |
| 多边形裁剪、并集 | `src/algorithms/singlefactor/geosutil.h`（GEOS 薄封装，按 shapely 语义逐项等价） | 复用；跨子域引用若受限，把它上提为共享头，不复制一份 |
| 滤波（Gaussian、percentile、maximum）、找峰、PCHIP、DTW、NW、平均链接、silhouette、ARI | 仓库里没有 | 新写，各几十到几百行 |

Web 的“IDW 软成员度”（`partition.py:145-172`）不是插值面：每个网格单元按 `1/((距离+10)²×重复井数)` 对各井加权，
取概率最大的组，是十几行算术。不要为此接 `ConstraintIDW`。

**工具与测试**

| 工具 | 已有 | 方案 |
|---|---|---|
| 数值对拍 | `tools/reference/singlefactor/compare_results.py`（64 行，通用） | 直接调用；黄金文件用它的格式（§6.1） |
| manifest、逐文件哈希、依赖锁 | `singlefactor/generate_reference.py`、`requirements.lock` | 沿用结构和做法 |
| 黄金生成器、稳定性探针 | 没有，它们要装载冻结的 Web 源码 | 新写 |
| 工作流、编辑、井道拖动、连井的测试 | `tests/tst_stratigraphy_workflow.cpp`、`tst_stratigraphy_editing.cpp`、`tst_wellcomposite_editing.cpp`、`tst_correlation*.cpp` | 新用例加进这些文件；只有纯数值核和黄金对拍新开测试文件 |

## 5. 算法契约

### 5.1 共用输入契约

`StratigraphyWebInput` 至少包含：

- 工程、方案、修订和稳定井 ID；井名仅作显示，不作为连接身份。
- 曲线：MD 轴、单位、GR 及其他可选通道、质量标记、来源版本和 SHA。
- 框架：T70/T72/T73/T80 的唯一点位、开放底界和人工保护状态。
- 人工三级/四级旋回：顶底、方向、来源、修订和优先级。
- 参考模板：标准井、段、实际顶底、相对比例、方向、父子关系和来源 SHA。
- 空间输入：井位、朵叶体多边形、剖面线、井序和配准结果。
- 算法配置：Web 默认参数的显式快照；未知字段拒绝，不静默采用默认值。

所有数组带 `axisKind/axisUnit`、缺失语义和输入指纹。跨井比较只使用同一已解释框架内的相对深度；
不把 MD 行号相等视为同层，不跨缺口插值，不修改原始值。

**输入归一化规则**（已核实，`blind_correlation/data.py`）。“相同冻结输入”指的是归一化之后的输入；
两侧各自从原始测井值出发走同一套规则：

| 步骤 | 规则 | 出处 |
|---|---|---|
| 读文件 | 依次尝试 `utf-8-sig`、`utf-8`、`gb18030`、`gbk` | `data.py:178-189` |
| 数值解析 | `float(str(value).strip())`；非有限值视为缺失；与 −999.0、−999.25、−9999.0、−99999.0 之差小于 1e-6 视为缺失；深度不允许负值 | `data.py:98-111` |
| 通道列选择 | 每个通道在别名表里按全井有效值个数选一列，并列时靠前的别名优先；零覆盖的列不选 | `data.py:122-167` |
| 通道有效范围 | 通道值须落在 `CHANNEL_VALID_RANGES` 的下开上闭区间内 | `data.py:114-119` |
| 丢行 | 深度或 GR 无效的行整行丢弃 | `data.py:216-220` |
| 排序去重 | 按深度稳定排序；与上一个保留样本的深度差小于 1e-8 时，后者覆盖前者 | `data.py:237-243` |
| 抽稀 | 多于 8000 点时按 `_uniform_indices` 抽稀：`step=(n-1)/(8000-1)`，取 `round(i*step)` 后去重排序；Python 的 `round` 是四舍六入五取偶 | `data.py:192-198` |

- 表外规则（别名表、各通道有效范围、NPHI 等通道的单位处理、TVD/TVDSS 的处理）由 W0 逐行抄录成完整规则表并生成黄金；
  没抄录的规则不得凭印象实现。
- Paleo 侧的起点是 Data_service 保留的原始测井值（`rawLogValues` 保留缺失哨兵，`include/paleo_data/interpretation.h:63`）。
  导入链若已做过单位换算或重采样，W0 查明并纳入规则表。
- 归一化输入以 UTF-8 JSON 加无 pickle 的 NPY 落盘为黄金。**输入等价测试**：Paleo 工程数据经 C++ 归一化后的
  每一个值与黄金逐值相等；这条测试不过，后续所有对拍都没有意义。

### 5.2 聚类契约

第一版支持 Web 的 `hybrid/manual/gr/pace` 四种依据：

1. `profile`：96 个相对深度分箱；箱内取中位数；仅允许相邻观测间距 ≤5 m 的局部插值；有效覆盖 ≥60%。
2. `manual_distance`（`partition.py:72-81`）：旋回序列的带间隙对齐动态规划（Needleman–Wunsch 式，不是经典 DTW）。
   逐对代价 = 0.50×相对厚度差 + 0.30×min(1.5, 绝对厚度比的对数绝对值) + 0.15×方向不同 + 0.05×相对位置差；
   总距离 = 0.78×对齐代价/较长序列长度 + 0.10×数量差比例 + 0.04×分布差 + 0.08×组厚比对数。
   间隙惩罚和截断常量由 W0 逐行抄录。
3. `shape_distance`：归一化曲线平均绝对差 0.8 + 一阶差平均绝对差 0.2。
4. `pair_matrix`：各证据在朵叶体内按中位数归一化；`hybrid` 权重为人工 0.6、GR 0.2、PACE 0.2；
   缺失共同证据的距离为 3，并计入缺失/部分证据诊断。
5. `cluster`（`partition.py:111-126`）：平均链接层次聚类；指定组数用 `cut_tree` 等价切分；
   自动阈值取距离分位数 `.78 - .72 * sensitivity / 100`；最多 8 组；组按大小和首次出现顺序重编号。
6. `diagnostics`：silhouette、组大小、单井组、留一井 ARI。
7. `spatial_cells`（`partition.py:145`）：40×40 网格、IDW 软成员度、30% 软概率 + 70% 硬标签、多边形精确裁剪和外推比例。
   它以聚类标签为输入，不改变标签，所以后置到增量 4；对拍单独做，不混入标签对拍。

输出必须包含距离矩阵、证据覆盖、排除井、警告、标准井候选和输入 SHA。颜色和分组不是沉积相真值。

### 5.3 默认层序契约

第一版复现 `InternalSequenceConfig` 的生产默认路径，不启用试验分支。数值参数：

- 网格步长 1.5 m；边界尺度 6/14/30 m；候选窗 22%，最小 45 m。
- 每界局部候选 16、全局候选 5、上限 22；剖面 40 点；全局扭曲 220 点。
- 转移权重：段形态 2.15、DTW 0.55、极性 0.48、持续时间 0.32、边界 0.72、平滑 0.24。
- PACE 阶数 24/60/120；启用 PACE/Fischer 区间方向；Web 工作区调用时关闭岩性评分。
- beam 宽度 96；每终端候选保留 5 条路径；替代路径 40；置信度温度 0.28。
- 启用多样路径和开放底界/右删失；不启用 physical texture、salient/boundary landmark、
  cycle-consistency、elastic corridor、lattice-guided、shared lattice 和 v12-A 试验目标。

流程固定为（按工作台的实际调用链，共九步；v1 漏了第 1 步、第 6 步里的保守投影强制置顶和第 8 步）：

1. **逐段循环**。工作台不是整井一次预测：按人工保护点把井段切成子区间，逐段构造硬约束
   `FormationBoundaryConstraint('hard', top, bottom, source='workspace_manual_framework', confirmed=False,
   bottom_is_observed_limit=…)` 并调用 `predict()`（`interpretation_workspace/adapters.py:390-400`）。
   整井结果由各段结果拼接。底界是否算观测限值的判定规则由 W0 抄录。
2. 在目标硬框架内采样 GR 和可选通道，构建多尺度边界特征。
3. 构建参考曲线、全局 DTW 扭曲和参考比例候选。
4. 为每个界面生成候选组，保留来源、证据和位置分数。
5. 计算相邻候选组的转移矩阵：段形态、DTW、极性、持续时间、边界和平滑。
6. 运行半马尔可夫 beam DP；开放底界按右删失重跑并收取未匹配层序惩罚。**保守投影强制置顶**在路径重打分时生效：
   `conservative_projection_forced_top` 默认开启，`use_v12a_geometry_objective` 关闭时，重打分不得把保守井的基线路径挤出首选（防回退），
   诊断键 `conservativeProjectionForcedTopEnabled`（`internal_sequence.py:185`、`:3338-3344`、`:4246-4250`）。
   这条规则会改变被选中的路径；确切机制由 W0 抄录。
7. 生成多样路径、概率、界面置信度、替代候选和完整诊断。
8. **运行时路径重选**。每段预测之后，工作台调用 `refine_internal_path(pred, target, PredictionConfig())`
   （`blind_correlation/workflow/regional.py:322-347`），用小波证据在保留的路径里重新选一条。这一步改变界面深度。
   - 不重选的四种情形，原样返回半马尔可夫结果并记录原因：选择器为 `semi_markov`；基线界面少于 3 个；
     诊断里 `censoringActive` 为真；没有与基线界面数相同且分数有限的路径假设。
   - 小波证据（`validation/dev0accuracy_wavelet_core.py:105-156`）：在段顶底之间按 0.5 m 建网格，缺口大于 2 m 处断开；
     每个连续区间（至少 3 个网格点）两端反射填充 `ceil(8×最大尺度)` 个点后做 mexh 连续小波（`pywt.cwt`，
     采样周期 0.5，4 个尺度 = `scale2frequency('mexh',1)×[4,8,16,32]/0.5`）；曲线按中位数和 5%–95% 分位距标准化；
     特征 = 0.5×各尺度归一化幅度的均值 + 0.5×峰持续度的均值；距区间边缘不足 `5×尺度×0.5` m 的点不参与，
     有效尺度数少于 2 的点特征置 0。
   - 选择（`select_fused`，`:201-204`）：路径的 `finalScore` 做 min–max 归一化，小波特征在路径内点处取均值，
     取 `round(归一化分数 + 0.25 × 小波均值, 12)` 最大的路径；并列时依次比较 `round(finalScore, 12)`（大者优先）
     和界面深度序列。
   - C++ 需要等价于 PyWavelets `cwt` 的 mexh 核，列入 W1c；先试现有的 `makeRicker`（§4.6）。
9. 返回有序界面和层序；单参考结果保持 `review`，不自动确认。

引擎输出必须带每个界面的候选列表（深度、证据分）和界面置信度：候选供拖动吸附，置信度供显示（§4.5）。

试验配置若被请求，第一版明确返回 unsupported，不能静默走近似分支。
舍入点和并列裁决见 §5.5。

### 5.4 连井与路由契约

连井分两步，不能混为一个“自动连线”布尔开关：

1. **区间对应**：`FeatureBank` 按 1 m 网格构建归一化 GR、一阶/二阶导、局部均值/方差、
   趋势、峰谷、PACE24/INPEFA60；`ordered_interval_matches` 使用 Needleman–Wunsch，
   匹配分数为 `0.85 * shape + 0.15 * relative`，跳过惩罚 0.08，匹配门槛 0.55。
   井对按剖面井序取相邻两口井（`interpretation_workspace/adapters.py:436`），不做全部两两匹配。
2. **显示路由**：只处理可见关系。布线优先级（`correlation_routing.py:113`，数值小者先布线）：
   0 已确认的人工链接；1 未确认的人工链接；2 非暂定的层位链接；3 四级旋回；4 其他层级旋回；
   5 其余（含暂定层位链接）。注意未确认的人工链接排在层位链接之前。严格交叉的关系进入
   `conflicts`，不移动解释点；人工弯曲受相邻顺序约束，超出边界时回退并记录 adjustment。

输出包含：

- 空间井对、距离、匹配区间、形态分数、置信度和 `review` 状态。
- 未匹配区间及原因：开放观测端点或无可靠有序形态匹配。
- 剖面自然井序、人工井序、同名层位链接、旋回端点链接和人工链接。
- 路由接受集合、冲突集合、弯曲调整和原语义端点。

当前 Paleo 的同名顶链接和地震缝端点链接保留为 legacy 路径；新路径由算法版本明确选择，
不能在同一结果里混合两套规则而不标注来源。

### 5.5 并列与舍入策略

Web 实现在若干处依赖不稳定的排序和浮点末位，同一个输入换一次运行顺序可能得到不同的离散结果。
C++ 必须照搬这些裁决顺序，上游则先把不稳定的地方修掉：

- **已知并列点**：`internal_sequence.py:719`、`:726`、`:760`、`:1393`、`:1618` 的 `np.argsort` 默认快速排序（不稳定）；
  `interpretation_workspace/partition.py:44-45`；`formation_locator.py:568`。W0.5 的探针给出完整清单。
- **上游修复**：在上游把这些排序改为稳定排序（`kind='stable'`），重新冻结后再生成黄金；修复点逐条写进冻结清单。
  这是 §0.3 允许的唯一上游修改。
- **概率键**：`round(float(candidate.depth), 3)`（`internal_sequence.py:605`）是候选身份的一部分，C++ 照搬；
  概率分布按分数降序排列，相等分数保持插入顺序（`:4475`），C++ 的容器插入顺序必须一致。
- **求和顺序**：浮点累加的次序影响末位。C++ 不改变 Web 的累加次序，也不启用会重排浮点运算的编译选项
  （`-ffast-math` 及等价选项）；并行化只用于顺序无关的步骤。
- **并列检测**：每次运行统计排序键在 1e-12 内相等的候选组数（§11 可观测性）。
  有并列的井在验收记录里单列。

## 6. Python 黄金对照工具

### 6.1 位置与运行

- 参考源码：`tools/reference/stratigraphy-web/`，只读、带来源清单和 SHA。
- 依赖锁：`tools/reference/stratigraphy-web/requirements.lock`，固定 Python 与包版本，带 sha256；格式沿用
  `tools/reference/singlefactor/requirements.lock`。
- 生成器：`tools/reference/stratigraphy-web/generate_golden.py`（要装载冻结的 Web 源码，必须新写）；
  稳定性探针：`stability_probe.py`。manifest 结构和逐文件哈希沿用 `singlefactor/generate_reference.py` 的做法。
- 数值核比对直接用现有的 `tools/reference/singlefactor/compare_results.py`，不另写。它是通用比对器
  （参数是黄金和候选两个文件，容差就是 §6.3 的 1e-9×S 和 1e-10×S）；黄金文件写成它的格式
  （`{"cases":[{"name","values","finite"}]}`）即可。
- 离散结果比对（标签、组序、匹配对、冲突集合）：现有脚本只比数值，补一个同格式的小脚本 `compare_exact.py`。
- 输出：`tests/fixtures/stratigraphy-web/` 下的 JSON 和无 pickle NPY；不保存 Python 对象。
- 运行环境：开发/测试工具链 Python，虚拟环境建在仓库之外；Windows 强制 `PYTHONUTF8=1`，数值库单线程。

### 6.2 黄金样例集

| 类别 | 覆盖内容 |
|---|---|
| 输入归一化 | 哨兵值、非有限值、乱序与重复深度、超过 8000 点的抽稀、多别名列、`round` 取偶的边界 |
| 数值核 | Burg、Hilbert、PCHIP、Gaussian/percentile/maximum filter、find_peaks、mexh 小波、DTW、NW |
| 聚类 | 相同输入、缺失证据、单井组、并列距离、指定组数、自动阈值、留一井 ARI |
| 空间分区 | 多边形孔洞、边界井、重复井位、远距外推、人工改组的重绘（增量 4） |
| 层序 | 合成曲线、非等厚模板、保护点、开放底界、右删失、无信号、候选不足；路径重选的四种不重选情形，以及重选改变和不改变结果各一例 |
| 连井 | 一对一、一对多、跳过、开放端点、reversed ties、人工优先级（含未确认人工先于层位）、长距离非相邻关系 |
| 并列 | 每一处已登记并列点至少一个构造用例 |
| 集成 | 28 口井真实资料的聚类、层序和连井结果；输入 SHA 与版本修订（经环境变量开关，§6.4） |

### 6.3 对拍容差

| 内容 | 容差/规则 |
|---|---|
| 归一化输入 | 逐值相等 |
| 聚类标签、组序、排除井、冲突 ID | 精确一致 |
| Burg/Hilbert/滤波/小波/DTW/NW 数值 | 尺度相对：最大绝对误差 ≤ 1e-9×S，RMSE ≤ 1e-10×S（S 为该数组的尺度），与 `tools/reference/singlefactor/` 先例一致；累计量另记录最大绝对误差 |
| 距离矩阵、轮廓系数、ARI | 1e-8 |
| 层序界面深度 | 1e-6 m；候选集合按 0.001 m 键精确一致；路径重选的取舍（选了哪条路径）精确一致 |
| 置信度、路径分数 | 1e-8；排序键并列时按 Web 的次级键裁决 |
| 路由接受/冲突/调整 | 精确一致；坐标数值 1e-7 |
| 空间分区（增量 4） | 软成员度 1e-8；裁剪结果不逐顶点比较，改比几何不变量（面积、周长、质心），相对 1e-6 |

空间分区改比几何不变量的原因：GEOS 版本差会让裁剪顶点漂移。单因素相先例里 GEOS 3.13.1 与 3.15.0
的差约为 0.3% 个网格步长，逐顶点比较过不去，也不说明结果错。

发现不一致时先定位输入采样、缺失值、排序或浮点累计顺序；不得通过放宽容差或改黄金输出掩盖差异。

### 6.4 真实资料治理

- 28 口井的曲线、分层和成果不进仓库。仓库只放合成夹具、输入清单（井名、版本、SHA-256）和结果摘要哈希。
- 真实资料对拍经环境变量开关，沿用 `tools/reference/singlefactor/` 的 `PALEO_ENPING_PACKAGE`、
  `PALEO_ENPING_GOLDEN` 做法，变量名在 W0 定。未设置时测试明确 skip 并打印原因；skip 不算通过。
- 验收记录把执行日志（命令、环境指纹、各段结果的摘要哈希）写入 `docs/progress/`。
- 地质精度基线的指标数字可以入库，里面只有指标，没有原始数据。

## 7. 增量交付与止损闸门

### 7.1 增量

每个增量独立可交付，也可以在此停下不做下一个。

| 增量 | 内容 | 工作包 | 出口 |
|---|---|---|---|
| 0 冻结与探针 | 闭包清单、冻结身份、生效配置附录、输入契约与规则表、黄金环境、SDK 契约草案；稳定性探针与三方基线 | W0、W0.5 | §7.2 |
| 1 聚类 | 归一化、聚类所需的数值核、四种聚类依据、分组页面 | W1a、W2 的聚类部分、薄的 W5/W6 | 28 井聚类标签、组序、排除井与黄金一致；页面可用 |
| 2 连井 | FeatureBank、NW 区间匹配、路由、连井图件 | W1b、W4、对应的 W5/W6 | 匹配对、跳过原因、路由接受与冲突集合一致 |
| 3 层序 | 层序引擎、保守投影、路径重选、拖动调整界面、候选与置信度显示 | W1c、W3a、W3b、对应的 W5/W6 | 界面深度、路径取舍、置信度一致；拖动调整按 §4.5 验收；地质精度达到上线条件（§0.2） |
| 4 收口 | 空间分区、真实资料全链路、性能基线、发布与回滚演练 | W2 的空间部分、W7 | §9.3 |

顺序的理由：聚类最小、独立可用；连井的核心只依赖共享数值核，不必等层序；层序占移植量一半以上、风险最高，
放在最后，并且要过 W0.5 的闸门。

### 7.2 增量 0 的出口与止损判据

W0.5 是新增的闸门包，在 W0 之后、任何移植之前：

1. **稳定性探针**（只在冻结环境里跑）：对输入做 1e-9 和 1e-6 两档扰动（深度、GR 分别扰动；打乱输入行序；
   打乱井序列表顺序），对 28 口井和合成样例重跑三段链。记录每个离散输出（聚类标签、组序、选中的候选、
   匹配对、路由冲突集合）在扰动下是否翻转，统计并列组数量。报告写入 `docs/progress/`：
   翻转清单、并列组清单、每处并列对应的源码行。
2. **并列修复后重跑探针**（§5.5），直到除已登记的并列组外扰动不改变离散输出。
3. **三方基线**：同一份 28 井输入分别跑 Paleo 现有引擎和 Web 冻结实现，对照人工解释，按 §0.2 的指标出数。
   C++ 新引擎出来后补第三列。
4. **PY2 评估**（半天）：评估用 Paleo 现有的 PY2 受信分析模板装冻结的 Web 链，作为本包的评测工具是否可行。
   只影响工具选型，不影响 §0.3 的权威实现决定。

止损判据，任一触发即回到方案层重议，不进入增量 1 之后的移植：

| 触发 | 含义 | 处置 |
|---|---|---|
| 并列修复后，Python 自身在 1e-9 扰动或重复运行下离散输出仍翻转 | “与黄金精确一致”只在固定环境和固定输入下成立 | §6.3 的标签精确一致改为“固定环境一致 + 并列无关 + 已登记分歧清单”，并取得需求方同意 |
| Web 冻结实现的地质精度不优于 Paleo 现有引擎 | 复现层序换不来精度 | 增量 3 不启动；范围收缩为聚类加连井，回到需求方确认是否继续 |
| 输入归一化在 Paleo 导入链上无法等价复现 | 两侧起点不同 | 先修导入契约，W1 之后的包暂停 |

### 7.3 工作包

| 包 | 优先级/规模 | 交付 | 前置 |
|---|---|---|---|
| W0 基线冻结与黄金工具 | P0/M | 传递闭包清单、冻结身份、生效配置附录、输入契约与规则表、依赖锁、合成与 28 井黄金生成器、差异报告、SDK 契约草案 | 无 |
| W0.5 稳定性探针与三方基线 | P0/S–M | 探针报告、并列修复后的上游重冻结、三方基线数字、止损裁定 | W0 |
| W1 共享数值核 | P0/L，按增量拆成 W1a 聚类所需、W1b 连井所需、W1c 层序所需 | 归一化、滤波、找峰、PCHIP、mexh 小波、DTW、NW、PACE/Fischer 方向、层次聚类；重采样和信号沿用 SDK（§4.6） | W0 |
| W2 聚类与空间分区 | P1/M | 距离矩阵、平均链接、诊断；空间分区的 IDW 软成员度与 GEOS 裁剪（增量 4） | W1a |
| W3 默认层序引擎 | P1/L，分两批 | W3a 候选、转移、beam、右删失；W3b 概率、置信度、保守投影、路径重选、诊断和人工采用 | W1c，且 W0.5 未触发止损 |
| W4 连井匹配与路由 | P1/M | FeatureBank、NW 区间匹配、剖面关系和冲突路由 | W1b |
| W5 Data_service 与工作流 | P1/L，按增量分批 | SDK 扩展；在 `StratigraphyWorkflow` 上加引擎入口，结果提交、版本、取消、恢复、查询沿用现有链路；受管工件 | SDK 草案在 W0 出；各批随所属增量 |
| W6 UI 接入 | P1/M，按增量分批 | 分组、候选、置信度、冲突、人工修订和连井图件 | 随所属增量的 W5 |
| W7 真实资料与性能收口 | P0/L | 28 井对拍、地质精度复测、性能基线、发布与回滚演练、全量源码闸门和 CTest | 增量 1–3 |

推荐顺序：**W0 → W0.5 → 增量 1 → 增量 2 → 增量 3 → 增量 4**。
W1b、W1c 可在 W1a 稳定后并行，人手允许时做。W3 不再依赖 W2；W4 的核心不依赖 W3，接线依赖所属增量的 W5。

### 7.4 工期量级

| 工作包 | Python 参考行数 | 人工团队 | CC + gstack |
|---|---|---|---|
| W0 + W0.5 | 工具与夹具 | 3–4 周 | 1–2 周 |
| W1 数值核 | 约 1,500 | 6–8 周 | 2–3 周 |
| W2 聚类与分区 | 约 800 | 3–4 周 | 1 周 |
| W3 层序引擎与路径重选 | 约 4,000 | 4–6 月 | 6–10 周 |
| W4 连井 | 约 900 | 3–4 周 | 1–2 周 |
| W5 持久化与工作流 | 无 | 4–6 周 | 1–2 周，另加 SDK 评审等待 |
| W6 页面 | 无 | 4–6 周 | 1–2 周 |
| W7 收口 | 无 | 3–4 周 | 1–2 周 |

合计约 7–10 个人月；CC 辅助下日历时间约 3–4 个月，长杆是对拍排障和跨仓评审。这是量级估计，不是承诺。
W0 结束时按 §0.1 的需求方做一次资源裁决。

每批独立编译、测试、跑源码门禁并记录证据；不因计划存在而自行合并分支。

## 8. 文件与构建接线

### 8.1 拟议新增文件

```text
src/algorithms/stratigraphy/            # 只有这一族是真正的新代码（纯数值核）
  normalize.h/cpp              # 输入归一化（§5.1 规则表）
  filters.h/cpp                # Gaussian/percentile/maximum filter、find_peaks；分位数用 ensemble::quantileOf
  interpolation.h/cpp          # PCHIP 与线性回退
  cwt.h/cpp                    # mexh 连续小波；核用现有 inversion/wavelet.h 的 makeRicker
  dtw.h/cpp                    # 带/无带 DTW 与稳定回溯
  nw.h/cpp                     # Needleman–Wunsch 对齐
  pace_direction.h/cpp         # PACE/Fischer 区间方向；信号用 SDK 的 burgPace、cosinePhase
  clustering.h/cpp             # 四种距离证据、融合、切分阈值
  hierarchical.h/cpp           # 平均链接、cut_tree/fcluster 等价
  metrics.h/cpp                # silhouette（预计算距离）、ARI
  crosswell.h/cpp              # FeatureBank、NW 区间匹配、路由
  spatial.h/cpp                # 空间分区的加权与网格（增量 4）；多边形运算用 singlefactor/geosutil.h
  sequence/
    config.h                   # 工作区生效配置（值类型，字段与附录一一对应）
    candidates.h/cpp           # 候选组与候选特征
    transitions.h/cpp          # 转移矩阵各分量
    beam.h/cpp                 # 半马尔可夫束搜索 DP
    censoring.h/cpp            # 开放底界与右删失
    confidence.h/cpp           # 多样路径、概率、界面置信度、保守投影
    pathselect.h/cpp           # 运行时路径重选（小波融合）
    diagnostics.h/cpp          # 诊断导出与字节上限
    engine.h/cpp               # 逐段循环的编排入口（纯函数）
    ties.h                     # 并列裁决顺序与舍入点（§5.5）
src/domain/stratigraphyweb/
  input.h                      # 冻结输入与算法配置
  result.h                     # 分区、层序、连井、诊断值类型
src/services/
  # 不新增文件：stratigraphyediting.{h,cpp} 加“写入新引擎结果”的函数
src/workflow/
  # 不新增工作流类：StratigraphyWorkflow 加引擎入口，实现拆在
  stratigraphyworkflow_webcluster.cpp
  stratigraphyworkflow_websequence.cpp
  stratigraphyworkflow_webcrosswell.cpp
src/ui/
  # 不新增图件
  pages/stratigraphypage_settings.cpp          # 现有分组对话框加“依据”“灵敏度”
  pages/stratigraphypage_sequence.cpp          # 页面家族的新拆分：候选、置信度、吸附设置
  correlation/correlationweblinks.cpp          # 把路由算出的连线交给现有场景，沿用 horizonmarkers.cpp 的组合方式
tests/
  tst_stratigraphy_web_numeric.cpp             # 新：纯数值核
  tst_stratigraphy_web_golden.cpp              # 新：黄金对拍
  # 其余用例扩现有文件：tst_stratigraphy_workflow.cpp、tst_stratigraphy_editing.cpp、
  # tst_stratigraphy_storage.cpp、tst_wellcomposite_editing.cpp、tst_correlation*.cpp
tools/reference/stratigraphy-web/
  README.md
  requirements.lock
  generate_golden.py
  compare_exact.py
  stability_probe.py
  # 数值比对直接调用 ../singlefactor/compare_results.py
```

实际文件名在实施时可按现有家族拆分规则调整；不得继续把新逻辑堆进
`stratigraphyworkflow.cpp`、`correlationpanel.cpp` 或与 `internal_sequence.py` 对应的单个 C++ 文件。

### 8.2 CMake 与门禁

- 新源文件显式登记到 `cmake/paleo-modules-data.cmake` 或对应 `extra-*.cmake`，不使用 glob。
- 新测试统一 `add_paleo_test(name LIBS ...)`，只链接最小模块集。
- Python 黄金生成器与稳定性探针仅在固定参考环境可用时登记为无标签 ctest；否则保持显式开发工具，
  不进入默认 CTest 和安装，不要求应用构建机预装 SciPy/sklearn/Shapely/PyWavelets。
- 每批运行的源码闸门（与 [AGENTS.md](../../AGENTS.md) 的清单一致）：`layering`、`layering_strict`、
  `layering_qgs_audit`、`qgis_spread` 族、`ui_invariants`、`ui_size`、`file_budget --strict`、`i18n`、`ui_tokens`、
  `qgis_versions`、`docs_drift`、`ci_known_reds`、`cpp_mainline`。本地全量另跑 `layering --transitive`，显式提供 `QGIS_PREFIX`。
- 若扩展 Data_service 公共头或存储，先完成 SDK 测试和主仓 gitlink 更新，再登记主仓目标。

## 9. 测试与验收

### 9.1 测试分层

1. **输入等价**：Paleo 工程数据归一化后与黄金逐值相等（§5.1）。
2. **数值单测**：每个纯核至少有一个独立解析/黄金断言，不依赖 UI；mexh 小波对拍 PyWavelets。
3. **Python 对拍**：自动比较黄金 JSON/NPY，输出首差异、输入摘要和容差；并列用例逐处覆盖（§5.5）。
4. **路径重选**：四种不重选情形各一例；重选改变和不改变结果各一例；保守投影生效的一例。
5. **持久化往返**：新字段保存后重读相等；旧 schema 程序遇新 schema 明确拒绝；工件引用失效时报明确错误。
6. **工作流测试**：任务取消、切工程、重复运行、输入变化、人工保护、保存/重读和撤销；拖动后锁定的界面在重算时保持不动。
7. **UI 测试**：分组表、候选采用、冲突提示、人工连线优先级（含未确认人工先于层位）和窄屏可用性。
   拖动调整：按下即选中、拖动中不写文档、松手只提交一次、6 m 内吸附、Alt 自由放置、不越过相邻界面、
   一次拖动一条撤销记录、区域界面拖动后给出复核提示。
8. **真实资料验收**：28 口井全链路；记录耗时、峰值内存、候选数、排除井、未匹配区间和并列组数。
9. **性能回归**：聚类距离矩阵、层序 beam、连井路由分别计时；W7 记下基线数字，之后不设未经验证的硬预算。

第 5、6、7 项的用例加进现有测试文件（`tst_stratigraphy_workflow.cpp`、`tst_stratigraphy_editing.cpp`、
`tst_stratigraphy_storage.cpp`、`tst_wellcomposite_editing.cpp`、`tst_correlation*.cpp`）；只有第 2、3 项新开测试文件（§8.1）。

### 9.2 每批退出条件

- 本批目标编译通过，新增与受影响 CTest 通过；被 skip 的真实资料测试单独列出，不计入通过。
- Python 黄金对拍达到声明容差；失败有可定位差异报告。
- `python tools/check_layering.py --strict` 无层违规。
- `python tools/check_file_budget.py --strict` 无新增/回升；基线只缩不涨。
- `python tools/check_ui_tokens.py --strict`、`python tools/check_i18n.py` 等适用门禁通过。
- `git diff --check` 通过；文档链接和状态口径更新。
- 未覆盖项、平台限制和实际命令写入 `docs/progress/`。

构建与测试并行度不超过 8；Windows CTest 按仓库规则保持串行。典型命令：

```bash
cmake --build <build> -j8 --target <affected-targets>
ctest --test-dir <build> -j8 --output-on-failure -R '<affected-tests>'
python tools/check_layering.py --strict
python tools/check_file_budget.py --strict
python tools/check_qgis_spread.py --strict
```

开 PR 或请求合入前，按 [AGENTS.md](../../AGENTS.md) 先 fetch/rebase，再重跑 Source gates；
`layering --transitive` 的全量源码检查显式提供 `QGIS_PREFIX`，不以普通 ctest 项代替。

### 9.3 最终完成定义

- 增量 0–4 全部交付并本地验收。
- 28 口井真实资料在固定输入下可重复得到相同分组、层序和连井结果；地质精度达到 §0.2 的上线条件。
- 算法生成的层序界面可以在井道里直接上下拖动调整，行为符合 §4.5。
- 所有算法结果带版本、输入 SHA、参数和诊断；人工修订不覆盖原始计算证据。
- 旧 C++ 层序引擎和同名顶连井路径在兼容开关下仍可读取历史结果。
- 无 Python 运行时时，生产 C++ 模块仍可构建、启动并完成全部复现范围。
- 用户可见行为经桌面验收；视觉决策遵循 [DESIGN.md](../../DESIGN.md)。

## 10. 风险与缓解

| 风险 | 影响 | 缓解 |
|---|---|---|
| Web 算法代际多 | 复现错版本 | W0 冻结 SHA、生效配置和输出 schema；试验分支显式禁用 |
| 工作台实际调用与引擎类默认值不同 | 复现错配置 | 生效配置附录（§2.4）；C++ 配置结构与附录一一对应 |
| 排序并列 | 结果取决于浮点末位或输入顺序 | W0.5 探针；上游改稳定排序（§5.5）；并列裁决计数（§11） |
| 输入归一化不一致 | C++ 与 Python 起点就不同 | 规则表加输入等价测试（§5.1） |
| 黄金环境不唯一 | 黄金不可复现 | 锁文件加 manifest 哈希；与作者确认实际环境（§2.5） |
| SciPy 并列/边界语义差异 | 标签或路径漂移 | 黄金用例覆盖并列、空输入、常量和缺口；保留稳定排序 |
| 外部 Python 环境不可移植 | 对比工具不可复现 | 锁依赖、UTF-8、单线程、无 pickle；记录实际版本 |
| 层序引擎规模大 | 周期和回归面失控 | W3a/W3b 分批；先默认路径，试验功能后置；按 §8.1 拆文件 |
| 复现出来的层序精度不如现有引擎 | 投入换不来结果 | W0.5 先量三方基线；层序放最后一个增量；止损判据（§7.2） |
| Data_service 扩展跨仓 | 主仓阻塞 | SDK 草案在 W0；未合入前生产入口 unavailable |
| 旧版程序抹掉新字段 | 数据丢失 | schema 版本守卫（§4.3） |
| 连井路由与解释编辑互相污染 | 显示调整改写地质点 | 路由只读；冲突报告，不改端点；人工修订独立保存 |
| 性能退化 | 28 井交互卡顿 | 后台任务、候选/beam 预算、距离矩阵复用、实测峰值 |
| 旧结果不兼容 | 历史工程不可读 | 保留 legacy 引擎和结果版本；新算法显式选择，不原地改写 |
| 新引擎与现有工作流并立 | 两个对象改同一份文档，两套撤销栈 | 不新建并行的工作流类和存储类，在 `StratigraphyWorkflow`、`stratigraphyediting` 上加入口（§4.6） |
| 拖动后的结果与算法证据脱节 | 不知道哪条界面是人工改的、原来在哪 | `originalMd`、`evidenceJson` 和 `move_boundary` 审计保留算法值，拖动只改深度和状态（§4.5） |

## 11. 发布、回滚与可观测性

- **算法版本**：每个结果记录 `engineVersion`、生效配置指纹和输入 SHA。新路径由这个字段选择，
  不存在“同一个版本号下悄悄换算法”。
- **默认入口**：上线条件（§0.2）达成之前，默认入口继续指向现有引擎，新路径只在显式选择时可用；
  达成之后切默认。
- **第一代引擎的去向**：新路径通过上线条件后，第一代引擎（Data_service 的 ZIP 版，`web-compatible-v1`）转只读——
  历史结果仍可打开、导出，不再出现在新计算入口。退役的判据和时间表写进 TODOS（§12 的递延项，未写入）。
- **发布**：每个增量独立可发；增量 N 发布不得改变增量 N 之前已经交付的结果。
- **回滚**：默认入口切回即回滚，不迁移数据。新字段只出现在用新引擎保存的结果里，旧版本程序按 §4.3 的版本守卫处理。
- **可观测性**（每次运行记录，可导出）：引擎版本、配置指纹、输入 SHA、耗时与峰值内存、
  并列裁决计数（排序键在 1e-12 内相等的候选组数）、路径重选是否改变结果及原因、未匹配区间数、排除井数。
  并列裁决计数用来发现“结果取决于浮点末位”的井。

## 12. 已决策事项与递延项

### 12.1 决策

| # | 事项 | 决定 | 状态 |
|---|---|---|---|
| D3 | 分期 | 增量交付加止损闸门；顺序为冻结与探针、聚类、连井、层序、收口 | 用户确认，2026-12-05 |
| D2 | 上游角色 | C++ 为唯一权威实现；Web 冻结为参考实现 | 用户确认，2026-12-05 |
| D1 | 验收口径 | 加 28 井地质精度基线，并设为上线条件 | 用户确认，2026-12-05 |
| D6 | 真实资料 | 不入库；合成夹具加摘要哈希；环境变量开关 | 用户确认，2026-12-05 |
| D4 | 范围 | `spatial_cells` 后置到聚类增量之后；四种聚类依据全做 | 按评审建议写入，未逐项确认 |
| D5 | 第一代引擎去向 | 新路径通过上线条件后转只读 | 同上 |
| D7 | 核的落点与复用 | 新核放主仓；Burg 与余弦相位先在 28 井全数组上对拍，再决定是否复用 | 同上 |
| D8 | 并列策略 | 允许在上游把不稳定排序改为稳定排序，并写进冻结清单 | 同上 |
| D9 | SDK 契约 | 对齐统一文档模型；草案提前到 W0 | 同上 |
| D10 | 空间分区对拍 | 改比几何不变量 | 同上 |
| D11 | PY2 评估 | 作为 W0.5 评测工具的候选，评估半天 | 同上 |
| D12 | 拖动调整 | 6 m 内吸附到最近候选，Alt 自由放置；只动被拖的界面；“局部自动修复”后置 | 用户说明了交互（2026-12-05）；细则按 Web 参照写入，未逐项确认 |
| D13 | 复用 | 井道图、连井剖面、工作流、持久化、数值核、对拍工具一律复用已有代码，清单见 §4.6 | 用户要求（2026-12-05）；哪些复用、哪些新写按代码审计写入，未逐项确认 |

“未逐项确认”的七项（D4、D5、D7–D11）是评审给出的建议，已按建议写入正文；有异议直接改对应章节。
D12 是用户说明交互之后按 Web 参照写的细则，同样没有逐项确认。
D13 是用户的复用要求；具体哪些复用、哪些新写，是按代码审计写的。

v1 的五条待确认事项至此都有了结论：只复现默认 `internal_sequence`；四种聚类依据全做；
连井关系允许持久化到 Data_service，SDK 先行；28 口井资料不入库；试验分支不支持，明确报错。

### 12.2 待填项

需要项目作者补充，W0 之前完成：

1. 需求方与地质验收人（§0.1）。
2. 精度容差 X，三级和四级各一档（§0.2）。
3. 交付成果实际由哪套数值环境产生（§2.5）。
4. 参考源码的权利人与使用范围（§0.3）。
5. Web 原始仓库的提交号，若可得（§0.3）。

### 12.3 递延项

不在本方案内。建议进 TODOS，尚未写入：

- 第一代地层引擎的退役判据与时间表。
- `viewStateJson` 里存量 `uniformTemplatePlan` 的迁出。
- 层序实验分支与多参考融合的后续批次。
- 新引擎的 Agent 工具声明（工具声明字节预算已紧张，另立项）。
- Web 的“局部自动修复”：锁定界面后用约束解码重排周边界面（需要 `ConstrainedSqDecoder`、`AdaptiveAnchorBlock`
  和运行时候选图，见 §4.5）。
- 井道上的候选刻度、悬浮候选卡片和拖动中的深度浮层（§4.5）。

## 13. 实施记录

2026-12-05：W0–W7 主链已按 TDD 实施，实际命令、测试、性能基线、发布/回滚检查和未覆盖项见
[地层对比 Web 算法复现实施记录](../progress/stratigraphy-web-reproduction-20261205.md)。
本轮未提交 Git、未创建 PR；地质精度验收人和容差 X 仍待项目作者补充，新入口不替换现有默认引擎。

## GSTACK REVIEW REPORT

评审日期：2026-12-05。基线：master `177be71d`（工作区另有未提交的 `TODOS.md`、`docs/README.md`、`docs/STRATIGRAPHY.md` 改动，本方案文件尚未入库）。评审方式：按 gstack `plan-ceo-review` 与 `plan-eng-review` 的流程顺序执行（CEO → Eng），每条发现都对照 Paleo 仓库和 Web 源码核实过；需要拍板的事项集中列在文末；评审时方案正文一字未改。评审前的原文备份：`~/.gstack/projects/WindWang2-paleo_workstation/master-stratigraphy-web-restore-20261205-120637.md`。

**修订后更新（2026-12-05）**：正文已按「五」的 T1–T12 修订为 v2，逐条对照见「十」。D1、D2、D3、D6 由用户拍板（均取建议项）；D4、D5、D7–D11 按评审建议写入正文，未逐项确认。本报告保留为对 v1 的评审记录，报告里的章节号指 v1 原文；下表的 Runs/Status 是修订前的评审状态，v2 没有重新走完整评审流程。

| Review | Trigger | Why | Runs | Status | Findings |
|---|---|---|---|---|---|
| CEO Review | `/plan-ceo-review` | Scope & strategy | 1 | ISSUES_OPEN | HOLD_SCOPE；9 项发现，3 个 P0 |
| Codex Review | `/codex review` | Independent 2nd opinion | 0 | NOT RUN | Codex CLI 未安装，改用同模型两个独立上下文子代理 |
| Eng Review | `/plan-eng-review` | Architecture & tests (required) | 1 | ISSUES_OPEN | 21 项发现，6 个 P0，4 个 CRITICAL GAP |
| Design Review | `/plan-design-review` | UI/UX gaps | 0 | NOT RUN | 方案含 UI 范围（W6），建议实施前补做 |
| DX Review | `/plan-devex-review` | Developer experience gaps | 0 | NOT RUN | 不适用 |

- **OUTSIDE VOICE:** 两个独立子代理（CEO 视角 9 条、技术找漏 15 条），主体结论与本评审一致，4 处分歧见「六」。
- **VERDICT:** CEO 与 ENG 均未通过，eng review required。不建议按原样进入实施：先完成「五」里的 T1–T6 并拍板文末决策，再开 W0。

**一、结论先行（按后果排序）**

| # | 结论 | 对应发现 | 改法 |
|---|---|---|---|
| 1 | 层序引擎的真实流程比 §5.3 多三段，照方案实现得不到 Web 的界面深度 | E1 | §5.3 补逐段循环、路径重选、投影回退；W1 补小波核 |
| 2 | 「相同冻结输入」目前不成立：输入归一化链既没冻结也没移植 | E4 | W0 定输入契约，加输入等价测试 |
| 3 | 冻结的 15 个文件不是传递闭包，漏约 4,600 行 | E2 | W0 用 import 追踪生成闭包清单 |
| 4 | 方案没有说解决什么问题，成功条件全是工程代理指标 | C1、C2 | 补问题陈述和 28 井地质精度基线 |
| 5 | Web 自身在并列处不稳定，「标签精确一致」未必做得到 | E7 | W0.5 先对 Python 做扰动实验 |
| 6 | 层序引擎核心在 §8.1 没有文件落点，且必然撞 200 行函数闸 | E5 | W3 先做模块拆分设计 |
| 7 | 新的 services、workflow 文件会撞 `paleo_data/` 直连冻结，要到 W5 才发现 | E6 | W0 定接线方式 |
| 8 | 移植后 Paleo 内两代引擎并存、Web 仍在演进，没有终局 | C3、C6 | 写明权威实现和退役计划 |

**二、系统审计（已核实的事实）**

- 方案规模：387 行、12 节、W0–W7 八个工作包，拟新增约 25 个文件。
- Web 冻结基线：14 个 `.py` 的 SHA-256 与方案表逐一吻合。`sequence_templates.json` 哈希吻合但方案没写路径，实际读取位置是 `enping-correlation-integration/artifacts/development-v0.4/`（`segment_framework.py:14`），v0.1、v0.2 下另有两份内容相同的副本。
- 待移植行数：14 个文件共 10,519 行。`blind_correlation/internal_sequence.py` 一个文件 5,290 行，其中 `predict()` 单个方法 1,187 行（3900–5086）、`_transition_matrix` 325 行（2408–2732）；默认路径约 3,600–3,700 行，实验分支约 1,450 行。方案点名的 7 个试验开关确认默认关闭（`internal_sequence.py:83,115,123,134,150,156,170,219,228,276`）。
- 算法参数：方案 §5 引用的约 40 个数值（网格步长、尺度、权重、beam 宽、聚类权重、NW 罚分等）全部在源码中确认无误。
- Web 出处：目录不是 git 仓库，没有 LICENSE。README 自述是「28口人工解释井独立交付版」，「完整资料仍保留在原始项目目录；本交付目录与原项目独立」。2026-12-04 之后除 matplotlib 缓存外没有文件变动。
- Web 数值环境有三套且互不相同：`requirements.txt`（Python 3.10，numpy 2.1.2、scipy 1.15.3）；包内 Linux `.venv`（Python 3.14.7，numpy 2.5.3、scipy 1.18.1、shapely 2.2.0）；方案 §6.1 的评估环境（Anaconda 3.13.9，numpy 2.4.4、scipy 1.16.3、shapely 2.1.2，GEOS 3.13.1）。本机 NumPy 运行时启用了 AVX512F 派发。
- Web 测试：210 个文件、约 17,263 行、1,384 个测试，全部是合成信号属性测试；当前这条链没有任何已存的黄金输出。
- Web 数据：`CSV_Output/` 28 口井 220 MB，CSV 格式，0.125 m 采样，`-9999.0` 哨兵；人工三级、四级旋回在 `data/manual_sequences/`；27 口井有登记模板。
- Paleo 现状：原生地层对比 2026-10-29 前后上线（#824），当时替换掉了内嵌的 Web 工作台（`docs/progress/facies-stratigraphy-20261029.md:17,70-72`）。引擎来自一个 ZIP，位于 Data_service 子模块（gitlink `6efdd256`），默认 profile 叫 `web-compatible-v1`（`include/paleo_data/interpretation.h:101`）。只有 Burg 在一个 12 样本数组上对过 Web 的 `algorithms.py`，容差 1e-9（`docs/stratigraphy-algorithms.md:243`）。验收记录写明「合成数据回归不能替代真实工区的地质划分质量验收」（`facies-stratigraphy-20261029.md:52`）。上线后该区域持续有修复提交（#895、#898、#1157、#1161 等）。
- 持久化：`InterpretationDocument` 存为 SQLite 不可变修订，每次提交整体序列化（`interpretation_store.cpp:31`）；读取按固定键集合解码，未知字段丢弃（`:64-125`）；输入预算 256 口井、1600 万样点。
- 仓库闸门：新文件不超过 1000 行、单函数不超过 200 行、行宽不超过 180 字符（`tools/check_file_budget.py:43-48`）；直接 `#include <paleo_data/...>` 按文件冻结，新增即 FAIL（`tools/check_layering.py:860-903`，基线 93 个文件）。
- 先例：`tools/reference/singlefactor/` 已有一套「冻结上游提交号、哈希锁依赖、生成与对拍脚本、真实资料不入库」的黄金对拍做法；`docs/CPP_PRIMARY_BOUNDARY.md:66` 明确 `tools/reference/` 是黄金对拍生成器的指定位置。
- 目标架构：`docs/architecture/UNIFIED_DOCUMENT_MODEL.md` 已定义 `ResultVersion = resultId + revision + inputManifestId`（:99）和 `EditInterpretation / CommitResult` 命令族（:308）。方案全文没有提及。

**三、CEO 视角**

**3.1 前提挑战**

| 前提 | 方案里的状态 | 判断 | 怎么证实 |
|---|---|---|---|
| Paleo 需要产出和 Web 工具一样的结果 | 隐含 | 合理，但没写出来。仓库历史支持它是真痛点：原生引擎与 Web 是不同算法 | 写明需求方和场景 |
| 「与 Python 精确一致」是目标 | 明写 | 这是工程手段，不是用户结果。Web 工具自己的准确率没有被度量过 | 加 28 井地质精度基线（C2） |
| Web 源码是稳定基线 | 隐含 | 只对了一半：交付快照没有版本历史，上游仍在演进 | 定上游角色（C3） |
| 必须全部 C++，Python 不进运行时 | 明写 | 与 `docs/CPP_PRIMARY_BOUNDARY.md` 一致，成立 | 无需动作 |
| 三个阶段必须一起交付 | 隐含 | 不成立：聚类和连井很小，层序引擎最大最险 | 分期（C5） |
| Web 用稳定排序，并列可复现 | 隐含 | 不完全成立，见 E7 | W0.5 扰动实验 |

如果什么都不做：Paleo 的地层对比和地质师验证过的 Web 工具继续给出两套结果，用户继续两个工具并用。痛点是真的，但方案没有把它写出来，也没有量化。

**3.2 已有代码能复用什么**

| 子问题 | 已有 | 方案是否复用 |
|---|---|---|
| Burg、余弦相位、重采样 | Data_service `paleo_stratigraphy::burgPace`、`cosinePhase`（`core/signals.cpp`，68 行） | §3 说「需对拍确认」，§8.1 又把 PACE、Fischer 列为新核，没说清 |
| 后台任务、取消、切工程失效 | `PaleoTaskService`；`JobRunner` 三段式（`src/services/jobrunner.h:232-239`） | 只提前者 |
| 解释修订、快照、聚类成员 | `InterpretationDocument` 与 `commitInterpretation` | 复用 |
| 页面拆分模式 | `stratigraphypage_*.cpp` 家族（`cmake/extra-data-service.cmake:48-55`） | 复用 |
| 黄金对拍工具 | `tools/reference/singlefactor/`（生成、对拍、锁、清单） | 另起炉灶，没说明理由 |
| 井聚类 | `src/algorithms/cluster/`（kmeans、gmm）和 Data_service `clusterWells` | 新增第三套 |
| 受控 Python 分析通道 | PY2 受信分析模板（提交 `df5cc507`） | 未评估 |

**3.3 梦想状态**

```
现状                                本方案                              12 个月理想
Web 交付包 = 事实上的算法来源        Paleo 得到一份快照的对拍移植        单一权威实现（C++）
（无版本库，持续演进）              + 一套对拍工具链                    + 对拍成为常驻契约测试
Paleo 原生 = ZIP 来源的第一代        Paleo 内两代引擎并存               28 井地质精度有基线、有回归
（只有合成测试，无地质验收）        Web 角色未定，继续演进              第一代已退役
两边结果不同，用户两套工具          三套实现待维护
```

本方案把「对拍工具链」这块地基打出来了，这是它最值钱的部分。但如果不同时定上游角色和第一代引擎的去向，只走完一半。

**3.4 备选方案**

| 方案 | 做法 | 规模 / 风险 | 优点 | 缺点 |
|---|---|---|---|---|
| A 原方案 | 三段全量忠实移植，新核放主仓 | XL / 高 | 结果可证一致；零运行时 Python | 首个可见增量在 W6 之后；W3 的价值未验证；三套实现并存 |
| B 分期切片（推荐） | W0+W0.5 → W1 → W2 与薄 W5、W6 → W4 → W3（过闸门后） | L / 中 | 每个增量可独立交付和止损；对拍方法先在小模块上验证 | 总工期略长于一次性并行 |
| C 先验证不移植 | 把冻结的 Web 链登记成 PY2 受信分析模板，在 Paleo 内先量出地质精度 | M / 低 | 零移植即完全一致；几周拿到基线；可当 W3 的评测工具 | 非默认安装；numpy、scipy、sklearn、shapely、PyWavelets 要进 agent-python 供货清单；与 10-29 移除内嵌 Web 的方向相反 |
| D 理想架构 | 新核与现有核同处一个库，对拍成为常驻契约测试，Web 冻结为参考实现 | XL / 中 | 一个算法家，长期最省 | 跨仓节奏慢 |

推荐 B，并吸收 D 的两条规则：信号核不重复写，对拍工具常驻。C 只建议当作 W0.5 的评测工具来评估，不建议作为产品形态。理由：B 用最小代价先回答「对拍方法到底行不行」和「Web 引擎值不值得移植」，这两个问题现在都没有答案。

**3.5 范围与分期**

Step 0 复杂度检查触发：方案新增约 25 个文件、十余个新类型，远超「超过 8 个文件或 2 个新类」的阈值。范围是否收缩属于决策（见文末 D3、D4）。建议的分期：

| 增量 | 内容 | 出口判据 |
|---|---|---|
| 0 | W0 修订 + W0.5 稳定性探针 + 28 井基线（现有引擎、Web、人工解释三方对比）+ SDK 契约草案 | 扰动实验结论、对比结论、闭包清单、生效配置、黄金环境锁 |
| 1 | W1 数值核 + W2 聚类（四种依据都做，成本小）+ 最小持久化与页面 | 28 井聚类标签一致；页面可用 |
| 2 | W4 连井匹配与路由（可消费任何引擎的旋回端点，不必等 W3） | 匹配对与冲突集合一致 |
| 3 | W3 层序引擎与路径重选（仅在对比显示 Web 引擎显著更优时启动） | 界面深度、置信度、路径一致 |
| 4 | 每个增量自带真实资料与性能收口，不设末尾的大 W7 | 实测记录进 `docs/progress/` |

W0.5 稳定性探针的做法：在写任何 C++ 之前，对冻结的 Python 链做扰动实验（BLAS 线程数、NumPy 小版本、关闭 AVX-512 派发），统计合成夹具和 28 井上聚类标签、候选集合、最终路径、匹配、路由的翻转次数，并在 16、5、22 个候选的截断点统计并列组数。kill 判据：若扰动本身就能翻转任何离散输出，「跨机器标签精确一致」在原理上不成立，成功条件必须改写为「固定黄金环境上一致 + 并列无关性 + 已知分歧清单」。

工期量级（评审人的估计，误差约 ±50%，不是实测）：

| 工作包 | Python 参考行数 | 人工团队 | CC + gstack |
|---|---|---|---|
| W0 + W0.5 | 工具与夹具 | 3–4 周 | 1–2 周 |
| W1 数值核 | 约 1,500 | 6–8 周 | 2–3 周 |
| W2 聚类与分区 | 约 800 | 3–4 周 | 1 周 |
| W3 层序引擎与路径重选 | 约 4,000 | 4–6 月 | 6–10 周 |
| W4 连井 | 约 900 | 3–4 周 | 1–2 周 |
| W5 持久化与工作流 | 无 | 4–6 周 | 1–2 周，另加 SDK 评审等待 |
| W6 页面 | 无 | 4–6 周 | 1–2 周 |
| W7 收口 | 无 | 3–4 周 | 1–2 周 |

合计约 7–10 个人月；CC 辅助下日历时间约 3–4 个月，长杆是对拍排障和跨仓评审。

**3.6 CEO 发现**

| 编号 | 级别 | 置信 | 发现 | 证据 | 建议 |
|---|---|---|---|---|---|
| C1 | P0 | 9 | 没有问题陈述：谁要的、现在哪里不行、做完之后用户少做什么，全篇没有 | §1.1 四条目标都以「按 Web 项目的规则」开头；`TODOS.md` 新条目同样没有需求方 | 开工前补「问题与需求」一节 |
| C2 | P0 | 9 | 成功条件只有与 Python 一致，没有地质精度验收；Web 有 28 口人工解释井，却没被用作真值 | `stratigraphy-algorithms.md:249`「当前没有自动地层精度标定」；`facies-stratigraphy-20261029.md:52` | 加留一井盲测指标：界面落在人工解释 ±X m 内的比例；新引擎优于现有引擎才上线 |
| C3 | P0 | 10 | 上游身份和移植后的权威实现未定义。这是同一上游的第三次摆动：内嵌 Web → ZIP 原生 → 再移植 | Web 目录非 git、无 LICENSE；README「独立交付版」；`facies-stratigraphy-20261029.md:70-72` | 冻结到原始仓库提交号或交付快照清单；声明移植后 C++ 为唯一权威、Web 冻结为参考实现；补许可声明 |
| C4 | P1 | 8 | W3 占移植量一半以上，没有任何止损闸门；最便宜的验证没做 | `internal_sequence.py` 5,290 行；§7 中 W3 的前置只有 W1、W2 | 增加 W0.5，写明 kill 判据 |
| C5 | P1 | 9 | 三段捆绑成一列发布列车，首个用户可见增量要等 W6；W4 被不必要地挂在 W3 后面 | §7 依赖表；连井匹配只用 FeatureBank 曲线 | 按 3.5 分期；W4 的核只依赖 W1 |
| C6 | P1 | 9 | 双引擎没有终局：Paleo 内两代引擎加 Web 共三套实现，用户无从选择 | §9.3「兼容开关下仍可读取」；仓库里没有引擎选择机制（`stratigraphyworkflow_edit.cpp:87`） | 写明第一代引擎的去向和退役判据 |
| C7 | P1 | 9 | 28 口井真实资料的治理没定：§11.4 倾向不入库，§6.2 的集成黄金却包含真实资料结果 | 先例 `tools/reference/singlefactor/README.md`：外包资料与其黄金都不入库，靠环境变量开关 | 沿用先例；仓库只放合成夹具和摘要哈希（见 D6） |
| C8 | P2 | 9 | 没有工期、人力和检查点；`TODOS.md` 里同时还有两条 P1 在抢同一批人 | §7 只有 S、M、L；`TODOS.md:20-34` | 每包给两档估计；W0 结束做一次资源裁决 |
| C9 | P2 | 7 | 备选 C（用现有 PY2 通道先量价值）没有评估 | `docs/CPP_PRIMARY_BOUNDARY.md` PY2 说明；提交 `df5cc507` | 当作 W0.5 的工具选项评估，半天量级 |

**四、Eng 视角**

**4.1 架构与依赖**

建议的目标依赖图（在方案 §4.1 基础上补了复用关系和输入桥）：

```
Python 侧（仅开发期）                                C++ 侧
──────────────────────                               ──────────────────────────────────────────────
冻结源（闭包清单）──┐                                 tools/reference/stratigraphy-web/
工作区生效配置 ─────┼─▶ generate_golden.py ─▶ 黄金夹具 ─▶ tst_stratigraphy_web_*（对拍，不需要 Python）
哈希锁环境 ─────────┘         ▲
                             │ 同一份输入 JSON + 输入指纹
StratigraphyWebInput.json ◄───┴── services 导出（Paleo 工程 → 冻结输入，含归一化核）

ui/pages/stratigraphypage_* ─意图信号─▶ workflow/stratigraphyweb* ─▶ algorithms/stratigraphy/*（新核）
ui/correlation/*                           │                       ├─▶ paleo_stratigraphy/core（复用 Burg、余弦相位）
                                           │                       └─▶ algorithms/cluster（层次聚类、silhouette、ARI）
                                           ▼
                            services 入口（已在 #970 基线内的文件）─▶ Data_service SDK（InterpretationDocument + 新契约）
                            JobRunner / PaleoTaskService（后台、取消、代次）
```

视图只发信号，功能层只编排，算法核只吃自有值类型，与方案的层表一致。差别在两处：信号核和通用聚类核走复用，SDK 访问走已在基线内的入口。

数据流四路径：

```
工程数据 ─▶ 导出冻结输入 ─▶ [核] ─▶ 结果 ─▶ 提交修订 ─▶ 页面
               │               │         │
  nil：井无曲线或无 T70–T80   空曲线、常数   保存冲突（已有 CAS：解释版本冲突）
  → 明确拒绝并说明缺什么      → 无信号拒绝   → 提示刷新或另存
  上游错误：输入指纹与黄金不符 → 报输入问题，不进算法比较
```

运行状态：

```
排队 ─▶ 计算中 ─┬─▶ complete
               ├─▶ partial（单井失败保留旧结果，必须展示诊断）
               └─▶ failed
任意状态：取消或切工程（会话号变化）→ 丢弃，不执行 commit（JobRunner 现有约定）
review ─用户确认─▶ confirmed ─人工拖动─▶ locked（保留 originalMd）
```

**4.2 Eng 发现**

| 编号 | 级别 | 置信 | 发现 | 证据 | 建议 |
|---|---|---|---|---|---|
| E1 | P0 | 10 | §5.3 流程与生产不符。其一，工作区按保护点切段、逐段调用引擎再拼接；其二，每段之后 `refine_internal_path` 用墨西哥帽小波证据重选路径（权重 0.25，舍入到 12 位）；其三，引擎内默认开启「保守投影强制置顶」及回退分支。方案未提 | `adapters.py:390-400`；`regional.py:39,322-345`；`validation/dev0accuracy_wavelet_core.py:118-132,201-203`；方案全文检索 wavelet、refine、select_fused 零命中 | §5.3 补这三段控制流；W1 增加 `pywt.cwt`（mexh）和 `maximum_filter1d` 的等价核；闭包清单补 `dev0accuracy_wavelet_core.py` |
| E2 | P0 | 10 | 15 个冻结文件不是传递闭包。默认路径还会执行清单外约 4,600 行项目内代码，其中有逻辑而非 I/O 的包括 `contracts.py` 617、`validation.py` 226、`censoring.py` 268、`domains.py` 222、`topology.py` 174、小波核心 204（引入 pandas、PyWavelets） | `internal_sequence.py:22,49`；`regional.py:13-25`；`partition.py:19,174-176` | W0 用 import 追踪实际跑一遍 `run_request`，按「需移植、仅 I/O、不需要」三类冻结闭包 |
| E3 | P0 | 10 | 「生产默认路径」按类库默认值冻结是错的。工作区实际传入 `allow_partial_sequence=True, use_lithology_score=False`；另有默认开启的 `use_advanced_candidate_features`、`use_diverse_cycle_paths`、`conservative_projection_forced_top` 和四个诊断导出开关，方案都没列 | `adapters.py:399`；`internal_sequence.py:101,185,209,236-243` | 附录逐字冻结 `InternalSequenceConfig` 与 `PredictionConfig` 全量字段，标出生产实际生效的集合 |
| E4 | P0 | 9 | 输入归一化链没冻结也没移植：四个哨兵值判空、GR 无效整行丢弃、深度排序去重、抽稀到 8000 点（对下标做舍入再去重）。Paleo 侧 `rawLogValues` 保留原始值和有限哨兵，没有这套抽稀。两侧输入不同，对拍通过也只证明「喂同一份数组时结果相同」 | `blind_correlation/data.py:107,196-198`；`regional.py:33`；`include/paleo_data/interpretation.h:63` | W0 定 `StratigraphyWebInput` 的序列化格式；把归一化做成 C++ 核并加「原始 CSV → 归一化输入」的逐字节等价测试；输入指纹作为对拍的前置条件 |
| E5 | P0 | 10 | 层序引擎核心在 §8.1 没有文件落点；`predict()` 1,187 行是单函数上限的 6 倍，拆分时还要保持求值顺序 | `internal_sequence.py:3900-5086`；`tools/check_file_budget.py:43-48` | W3 先出模块拆分设计（候选、特征、转移矩阵、束搜索、删失、置信度、诊断、路径重选），预计 10 个以上文件 |
| E6 | P0 | 9 | 新增的 `src/services/stratigraphywebstore.*` 和 `src/workflow/stratigraphyweb*` 只要直接 include `paleo_data/` 就判红，按方案写法要到 W5 才撞上 | `tools/check_layering.py:860-903`；`tools/paleo-data-include-baseline.txt`（93 个文件） | W0 定接线：经 `paleo_stratigraphy/*` 头或已在基线内的 services 入口访问 SDK；或显式裁决扩基线并写明理由 |
| E7 | P1 | 10 | 并列裁决：5 处 `np.argsort` 没指定稳定排序，且落在候选截断和曲线去重上；`round(x, 3)` 当身份键（银行家舍入，与 `std::round` 不同）；容差比较全是硬编码阈值；`sorted(...)` 的并列靠字典插入顺序。§6.3 只写了「按 Web 的次级键裁决」，这些位置没有次级键 | `internal_sequence.py:605,719,726,760,4475`；`partition.py:44-45,111`；`formation_locator.py:568`；`correlation_routing.py:62,76` | 一，在 28 井上做并列检测并记入 W0；二，与上游协商把这 5 处改成 `kind='stable'` 并写进冻结契约；三，C++ 按 Web 的舍入键比较分数 |
| E8 | P1 | 9 | 黄金环境不唯一（三套版本），且 NumPy 按 CPU 派发 SIMD，超越函数的结果跨机器可差最后一位 | `requirements.txt`；`.venv/lib/python3.14/site-packages`；NumPy issue #23523 | W0 定义黄金环境为交付包实际运行环境，用带 sha256 的锁；生成时固定或记录 CPU 特性集；容差沿用 singlefactor 的尺度相对口径 |
| E9 | P1 | 8 | 重复实现：信号核在 Data_service 已有，但只在 12 样本数组上对过，方案又列为新核；井聚类已有两套，再加第三套；对拍工具另起炉灶 | `stratigraphy-algorithms.md:243`；`src/algorithms/cluster/`；`tools/reference/singlefactor/` | 先在 28 井全数组上对拍 `burgPace`、`cosinePhase`，通过则复用，不通过另写并标算法版本；层次聚类、silhouette、ARI 作为通用核进 `cluster` 模块；对拍脚本沿用 singlefactor 模式 |
| E10 | P1 | 8 | 架构落点未论证：既有做法是地层数值核在 Data_service、编排在主仓；方案改放主仓 `src/algorithms/`，`docs/PALEO_QGIS_PLAN.md` 没有相关规定 | `docs/PALEO_QGIS_PLAN.md:111-113`；`docs/DATA_SERVICE_INTEGRATION.md:124-130` | 写明决策与理由（SDK 周期长）；在 `stratigraphy-algorithms.md` 加一句第二代引擎位置的指路 |
| E11 | P1 | 9 | 持久化三个问题。其一，「受管工件」没有任何设计，实际是第四个 SDK 扩展（`interpretation_payloads` 是存储内部表，没有暴露到 DataService）；其二，现有代码已把 `uniformTemplatePlan` 写进 `viewStateJson`，与新规则冲突；其三，旧版程序读含新字段的修订再保存，会静默丢字段 | `interpretation_store.cpp:36,64-125`；`stratigraphyworkflow.cpp:229-231` | 起草工件 API 和字节上限；给存量 `viewStateJson` 迁移办法；扩展时抬高 schema 版本，让旧程序拒读而不是丢数据，并加测试 |
| E12 | P1 | 9 | SDK 契约扩展没有草案、排在 W4 之后，却压着 W5–W7；也没对齐统一文档模型（`ResultVersion` 的 `inputManifestId` 正是方案要的「输入清单」） | §7 的 W5 行；`UNIFIED_DOCUMENT_MODEL.md:76,99,308`；方案全文零提及 | 契约草案（头文件、JSON schema、表结构增量、测试计划）提前到 W0，W1 期间提 PR |
| E13 | P1 | 8 | 测试缺口：输入等价、黄金再生成稳定性、并列覆盖断言、核内取消、同输入两次逐位一致、保存重读往返、unavailable 模式、MSVC 与 GCC 双编译器数值冒烟、夹具缺失必须 FAIL | §6.2、§9.1 | 全部补进 §9.1；前两项进 W0 出口 |
| E14 | P1 | 9 | 容差表没有空间分区这一行；多边形裁剪、`representative_point()`、`unary_union` 都随 GEOS 版本变化。先例里 shapely 自带的 GEOS 3.13.1 与 Paleo 的 3.15.0 让等值线偏移约 0.3% 网格步长 | `partition.py:161-169`；`tools/reference/singlefactor/README.md` | 用几何不变量做契约（各簇面积、格元数、外推比例、按自身质心判定标签），不逐顶点对拍 |
| E15 | P2 | 8 | 纯 GEOS C API 裁剪不含 QGIS 语义，按仓库惯例应在 algorithms（`src/algorithms/faciesmapping/faciesqa.cpp:31` 就在用），放 `src/qgis` 只会碰 qgs-audit 基线；每批闸门清单漏了 `layering_qgs_audit`、`ui_size`、`ui_invariants`、`qgis_versions`、`ci_known_reds` | `AGENTS.md` 闸门表；§8.2 | 几何适配移到 algorithms；闸门清单对齐 AGENTS.md |
| E16 | P2 | 8 | UI：没有引擎选择机制；没有置信度组件（状态列是纯文本，候选靠名字后缀）；DESIGN.md 要求状态胶囊永远带文字；`correlationpanel.cpp` 812 行，离上限 188 行；file-budget 冻结了 `stratigraphypage_*` 的过长行计数 | `stratigraphypage.cpp:107`；`DESIGN.md:117,321`；`tools/file-budget-baseline.txt:288-297` | W6 前做一次设计评审；新界面走新 TU |
| E17 | P2 | 7 | 新的长任务应走 `JobRunner` 三段式，而不是照抄 `stratigraphyworkflow.cpp` 手写的代次加 QPointer 写法 | `src/services/jobrunner.h:232-239`；`stratigraphyworkflow.cpp:66,146,245-247` | 新 workflow 从一开始就用 JobRunner |
| E18 | P2 | 7 | 没有性能基线；引擎默认导出全路径池、束搜索追踪和候选诊断，体积与耗时未知；每个修订整体序列化 | `internal_sequence.py:236-243`；`interpretation_store.cpp:31` | W0 在 28 井上实测 Web 耗时与诊断字节数；第一版明确诊断导出范围 |
| E19 | P2 | 8 | 没有发布与回滚：没有入口开关；SDK 若延迟，算法做完了入口只能报 unavailable | §4.2、§9.3 | 入口 flag（W0–W5 关）；算法版本字段；回滚就是关 flag，已存结果的读路径保持可用 |
| E20 | P2 | 7 | 可观测性只到「带诊断」。每次运行还应记录并列裁决次数、删失比例、束宽实际命中数 | §9.3 | 并列裁决次数是将来排查「与 Web 不一致」的第一指标 |
| E21 | P2 | 9 | 契约文字与代码有出入和小错：`manual_distance` 是带跳过的对齐 DP 而非 DTW，步代价权重 0.78、对数比的 1.5 截断、厚度的 0.1 下限都没写；连井配对规则没写（工作区用相邻井对）；路由优先级里未确认的人工链接排在层位之前；§7 表格说 W3 依赖 W2 而正文说可并行 | `partition.py:79-81`；`adapters.py:436`；`correlation_routing.py:113`；§7 | §5 的参数表改为从冻结代码生成 |

**4.3 错误与救援登记**

| 代码路径 | 可能出错 | 已有救援 | 用户看到 | 缺口 |
|---|---|---|---|---|
| 数值核对拍 | 超容差 | 方案：不得放宽容差 | 开发期差异报告 | 需补平台数值差异的升级路径 |
| 输入导出 | 指纹与黄金不符 | 无 | 无 | GAP：先报输入问题，不进算法比较 |
| 归一化核 | 空曲线、常数、全缺口 | 方案：不静默补造 | 结果表说明原因 | 需补黄金用例 |
| 层序引擎 | 并列翻转 | 无 | 无（结果与 Web 不同） | CRITICAL GAP（E7） |
| 全路径池诊断 | 内存与耗时超预期 | 无 | 界面卡顿或任务失败 | GAP（E18） |
| 诊断序列化 | 超字节上限 | 方案提到受管工件 | 未定义 | CRITICAL GAP（E11） |
| 任务取消、切工程 | 半成品提交 | `JobRunner` 现有约定 | 任务中心显示已取消 | 需核内取消检查点 |
| 提交修订 | 并发冲突 | 现有 CAS | 「解释版本冲突，请刷新或另存方案」 | OK |
| SDK 未合入 | 契约缺失 | 方案：返回明确 unavailable | 入口报不可用 | GAP：入口应收起（E19） |
| 旧版程序打开新修订 | 再保存丢新字段 | 无 | 无 | CRITICAL GAP（E11） |
| 连井路由 | 严格交叉 | 方案：只报告不移动端点 | 冲突清单 | 需给解决入口（W6） |
| 真实井资料不在本机 | 测试被跳过 | 先例：环境变量未设则跳过 | 无 | 验收必须附实际执行的日志 |

**4.4 失败模式登记**

| 代码路径 | 失败模式 | 有救援 | 有测试 | 用户可见 | 记日志 |
|---|---|---|---|---|---|
| 层序引擎并列 | 选出与 Web 不同的路径 | N | N | Silent | N |
| 输入归一化 | 两侧输入不同却对拍通过 | N | N | Silent | N |
| 修订读写 | 旧版程序丢新字段 | N | N | Silent | N |
| 诊断落盘 | 超限后截断或失败 | N | N | Silent | N |
| 路由 | 冲突关系没有解决入口 | 部分 | 计划中 | 是 | 是 |

四行「救援 N、测试 N、Silent」即 4 个 CRITICAL GAP。

**4.5 测试覆盖**

```
新增代码路径                                      方案已有的测试            缺口
[+] 数值核（重采样、滤波、找峰、PCHIP、DTW、NW、CWT） 数值单测 + 黄金对拍       核内取消；同输入两次逐位一致
[+] 归一化核（哨兵、丢弃、去重、抽稀）               无                        CRITICAL：输入等价测试（E4）
[+] 聚类与空间分区                                 黄金（并列、单井组、ARI） 并列覆盖断言；几何不变量（E14）
[+] 层序引擎与路径重选                             黄金（合成 + 28 井）      并列覆盖断言；诊断上限（E7、E18）
[+] 连井匹配与路由                                 黄金                      冲突解决入口
[+] 持久化（新契约、工件）                         工作流测试                保存重读往返；旧版程序拒读；超限溢出
[+] 任务（取消、切工程）                           工作流测试                unavailable 模式
[+] 页面（分组表、候选、置信度、冲突）               UI 测试（含窄屏）         DESIGN.md 状态胶囊；i18n
覆盖：0/8 组已存在（全部为新增代码）；方案计划覆盖约六成路径，缺口 11 项
```

金字塔形态健康：大量数值单测和黄金，少量工作流与 UI。不稳定性风险来自 Python 环境（E8）和并列（E7）。性能测试必须进 `cmake/paleo-test-labels.cmake` 的显式名单，否则会落入必过车道。

**4.6 性能**

- 聚类距离矩阵是 N²/2 个对齐 DP，28 井 378 对，可忽略；百井量级约 5,000 对，仍在秒级。
- 层序引擎是主要耗时点：beam 96、每界最多 22 个候选、默认导出全路径池与束搜索追踪，目前没有基线。
- 每个修订整体序列化文档，诊断进 `parametersJson` 会让每个后续修订都变大。
- 10 倍负载（280 井）下先坏的是修订体积和诊断导出，不是计算本身。

建议：W0 实测 Web 的耗时与诊断字节数；C++ 第一版只导出摘要级诊断。

**4.7 长期轨迹**

- 技术债：三套实现（第一代、第二代、Web）；`viewStateJson` 里的存量领域数据；Data_service 算法文档需要补第二代引擎的位置。
- 可逆性：4/5（纯新增代码加 flag，可整体关掉）。已按新契约保存的数据可逆性 3/5，取决于 schema 守卫（E11）。
- 一年后的新同事读这份方案：能明白做什么，不明白为什么，也不明白第一代引擎去哪了。

**五、实施前修订任务**（都是改方案，不是写代码）

- [ ] **T1 (P1, CC 约 2h)** — 补「问题与需求」「地质精度验收」「上游角色与权威实现」三节（C1、C2、C3）
- [ ] **T2 (P1, CC 约 3h)** — §5.3 补逐段循环、路径重选、投影回退；附录冻结全量生效配置（E1、E3）
- [ ] **T3 (P1, CC 约 2h)** — §2 改为闭包清单，补模板路径与许可（E2）
- [ ] **T4 (P1, CC 约 3h)** — 新增 W0.5 稳定性探针与三方对比，写明 kill 判据（C4、E7）
- [ ] **T5 (P1, CC 约 2h)** — 新增输入契约节：归一化规则、序列化格式、输入等价测试（E4）
- [ ] **T6 (P1, CC 约 2h)** — 新增接线节：`paleo_data` 冻结的处理、JobRunner、SDK 访问入口（E6、E17）
- [ ] **T7 (P2, CC 约 1h)** — §8.1 补层序引擎的文件家族（E5）
- [ ] **T8 (P2, CC 约 1h)** — §7 改分期，W4 脱离 W3，SDK 草案提前（C5、E12）
- [ ] **T9 (P2, CC 约 1h)** — §6.3 补空间分区一行；黄金环境改为哈希锁（E8、E14）
- [ ] **T10 (P2, CC 约 1h)** — 持久化节补工件设计、schema 守卫、`viewStateJson` 迁移（E11）
- [ ] **T11 (P2, CC 约 1h)** — 发布与回滚节、可观测性字段（E19、E20）
- [ ] **T12 (P3, CC 约 30min)** — 文字勘误（E21）；GEOS 适配移到 algorithms、闸门清单对齐（E15）

**六、外部声音与分歧**

| 议题 | 本评审 | 外部声音 | 处理 |
|---|---|---|---|
| 28 井夹具 | 沿用先例不入库，仓库只放摘要哈希 | 两个声音都倾向把归一化后的输入（几 MB）入库 | 用户决策 D6 |
| Data_service 的 Burg 是否复用 | 先在 28 井全数组上对拍，通过则复用 | 认为应另写，理由是 INCOSIN 路径带 EMD | 已核实引擎走 `mode="inpefa"`，EMD 不在默认路径（`internal_sequence.py:922-925`）；维持「对拍后复用」 |
| 四种聚类依据 | 全做（同一管线，边际成本小） | CEO 声音建议先做两种 | 维持全做，属口味问题 |
| 并列策略 | 改上游为稳定排序，加并列检测 | 同 | 一致 |

其余一致点：缺问题陈述、W3 无闸门、双引擎无终局、层序引擎无落点、SDK 在关键路径、GEOS 版本耦合、输入归一化缺失、黄金不可再生。

未运行项：Codex（未安装）；设计评审与 DX 评审（未要求）；gstack 升级提示（1.58.0.0 到 1.108.0.0）未处理。

**七、NOT in scope**（本评审明确不建议现在做）

- Web 的试验分支（physical texture、landmark、cycle-consistency、elastic corridor、lattice、v12-A、多参考融合、`canonical_events`）：等上游角色定了再排。
- 训练模型与 T70、T80 预测链：方案已排除，同意。
- 新引擎的 Agent 工具声明：工具声明字节预算已紧张，另立项。
- 空间分区的地图渲染是否进第一增量：见 D4。

**八、TODOS.md 建议项**（未写入，待确认）

- 第一代地层引擎的退役判据与时间表。
- `viewStateJson` 中存量 `uniformTemplatePlan` 的迁出。
- 层序实验分支与多参考融合的后续批次（依赖上游角色）。
- 新引擎的 Agent 工具声明（依赖工具预算）。

**九、完成度摘要**

| 项 | CEO | Eng |
|---|---|---|
| 模式 | HOLD_SCOPE（范围建议作为决策列出） | FULL_REVIEW，复杂度检查触发 |
| 发现 | 9 项（3 个 P0、4 个 P1、2 个 P2） | 21 项（6 个 P0、8 个 P1、7 个 P2） |
| 架构、质量、测试、性能 | 见 3.1–3.5 | 依赖图 1 张；发现 E5–E12、E15–E17；测试缺口 11 项；性能见 4.6 |
| 错误路径与失败模式 | 登记表 12 行 | 5 行，4 个 CRITICAL GAP |
| 必含产出 | NOT in scope、已有代码、梦想状态已写 | NOT in scope、已有代码、覆盖图已写 |
| 外部声音 | 两个独立子代理（单模型） | 同 |
| 未决决策（评审时） | 11 项；其中 4 项已由用户拍板，7 项按建议写入 v2，见文末 | 同 |

**十、v2 修订落实对照**（2026-12-05）

用户已就 D1、D2、D3、D6 拍板，均取建议项；D4、D5、D7–D11 按评审建议写入了 v2 正文；
D12 是用户之后说明的拖动交互，D13 是用户的复用要求。
正文按下表修订。这是逐条对照，不是重新评审：v2 没有再走一遍完整的评审流程。

| 任务 | 对应发现 | 落在 v2 哪里 |
|---|---|---|
| T1 | C1–C3 | §0.1 问题与需求、§0.2 验收口径、§0.3 上游角色 |
| T2 | E1、E3 | §5.3 九步流程（逐段循环、保守投影、路径重选）；§2.4 生效配置 |
| T3 | E2 | §2.1 模板路径、§2.2 传递闭包；§0.3 许可 |
| T4 | C4、E7 | §7.2 W0.5 探针与止损判据；§5.5 |
| T5 | E4 | §5.1 归一化规则表与输入等价测试；§9.1 第 1 项 |
| T6 | E6、E17 | §4.2 接线约束 |
| T7 | E5 | §8.1 `sequence/` 文件家族；§4.2 规模闸 |
| T8 | C5、E12 | §7.1 增量表、§7.3 依赖；§4.3 三条要求 |
| T9 | E8、E14 | §2.5 黄金环境；§6.3 尺度相对口径与空间分区一行 |
| T10 | E11 | §4.3 受管工件、版本守卫、`uniformTemplatePlan` 迁移；§12.3 |
| T11 | E19、E20 | §11 发布、回滚与可观测性 |
| T12 | E21、E15 | §5.2 `manual_distance`、§5.4 井对与优先级；§4.1 GEOS 落点；§8.2 闸门清单 |
| 另 | E9、E10 | §4.4 核的落点与复用规则 |
| 另 | E13 | §6.2 样例集、§9.1 测试分层 |
| 另 | C8、C9 | §7.4 工期量级；§7.2 第 4 点 |
| 用户补充 | E16 | §4.5 交互契约：拖动层序界面（用户 2026-12-05 明确） |
| 用户要求 | — | §4.6 复用清单；§4.1、§6.1、§7.3、§8.1、§9.1 据此修订：不另起工作流类、存储类、页面、图件和对拍脚本 |

没有落实、仍然开着的：

- E16 界面设计：核心交互（拖动层序界面）已由用户明确，写成 v2 §4.5，沿用 DESIGN.md 已规定的井道拖动。引擎切换入口只有 §11 的原则，置信度只定了“放在右侧属性表”，都没有落到控件级。W6 之前仍需要一次 design review。
- E18 性能：只安排了在 W7 记基线，没有预算判断。
- 五个待填项（v2 §12.2）需要项目作者补充。

**UNRESOLVED DECISIONS:**
- D4 范围减法：`spatial_cells` 后置、四种聚类依据全做，已按建议写入 v2 §1.3、§5.2、§7.1，未逐项确认。
- D5 第一代引擎去向：通过上线条件后转只读，已写入 v2 §11，未逐项确认。
- D7 核的落点与复用：新核放主仓，Burg 与余弦相位先对拍再决定，已写入 v2 §4.4，未逐项确认。
- D8 并列策略：允许在上游把不稳定排序改为稳定排序，已写入 v2 §5.5、§0.3，未逐项确认。
- D9 SDK 契约：对齐统一文档模型、草案提前到 W0，已写入 v2 §4.3，未逐项确认。
- D10 空间分区对拍改比几何不变量，已写入 v2 §6.3，未逐项确认。
- D11 PY2 受信分析模板作为 W0.5 评测工具候选，已写入 v2 §7.2，未逐项确认。
- D12 拖动调整的细则：6 m 内吸附到最近候选、Alt 自由放置、只动被拖的界面、“局部自动修复”后置。交互由用户说明，细则按 Web 参照写入 v2 §4.5，未逐项确认。
- D13 复用落点：不新建并行的工作流类和存储类，在 `StratigraphyWorkflow`、`stratigraphyediting` 上加入口；
  界面只加控件、不新写图件；数值对拍直接用 `compare_results.py`。复用是用户要求，具体落点按代码审计写入 v2 §4.6、§8.1，未逐项确认。
- 待填项（需要项目作者）：需求方与地质验收人；精度容差 X；交付成果的实际运行环境；参考源码的权利人与使用范围；Web 原始仓库提交号（若可得）。
