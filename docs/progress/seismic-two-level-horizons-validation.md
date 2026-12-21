# 地震层位两级体系实测验证记录（2026-12-21）

针对 `D:\HY测试数据\地震层位数据\地震层位数据`（只读访问，`copySources=false`）完成了从领域解析、SQLite 持久化、地层框架构建、`readAreaInventory` 自动定序到 `readSectionHorizons` 剖面查询的端到端实测验证。

## PR 栈（替代历史 S1–S4 四等分）

| PR | 内容 | 仓库 / 分支 |
|----|------|-------------|
| `Data_service#32` | `horizons` 增层级列、一级专属建框架、`16384` 行分块入库、`readSectionHorizons` 层级过滤 | `codex/seismic-two-level-horizons` |
| PR1 `#1537` | `src/domain/horizonhierarchy.{h,cpp}` 两级分类、共同格点 TWT 拓扑定序、二级子层段派生 | `codex/seismic-two-level-pr1-domain` |
| PR2 `#1538` | 清理现役 S1–S4 入口与提示语、暴露清单层级元数据 | `codex/seismic-two-level-pr2-inventory` |
| PR3 `#1539` | `vendor/Data_service` 子模块指针推进（`6913167 → 66106ec`） | `codex/seismic-two-level-pr3-dataservice` |
| PR4 `#1540` | 数据树一级/二级分组与 `SubIntervalSelectorBar` 二级层段选择 | `codex/seismic-two-level-pr4-tree-selector` |
| PR5 `#1541` | 地震剖面与连井剖面默认隐藏二级、开启后虚线叠加与 `secondaryHorizonToggle` | `codex/seismic-two-level-pr5-overlays` |
| PR6 | `areainventory.cpp` 接入有界共同格点 TWT 定序（带 DB 时间戳缓存）与真实数据验收 | `codex/seismic-two-level-pr6-twt-validation` |

## 数据集实测规模

- `New_horizom/`（一级，14 个文件：`T30..T85, Tg`）：`823,071,360 B`（`0.77 GiB`），`10,288,392` 行，严格 `80 B/行`（CRLF）。
- `horizon_charisma/`（二级，29 个文件：`(<top>-<bottom>)<index>_charisma`）：`2,561,177,220 B`（`2.39 GiB`），`30,490,205` 行，严格 `84 B/行`（CRLF，4 尾随空格），常见步距 `IL=2, XL=4`。
- 小写 `tg`（如 `(85-tg)1_charisma`）需按一级层位名单规范化至 `Tg`。
- 文件尾号不等于地层深浅顺序：全量探针实测 `(70-72)` 为 `1<2<3<7<4<8<5<9<6`（99.86%），`(72-73)` 为 `4<1<5<2<3`（100%）。

## 端到端实测结果（`14 L1 + 7 L2`）

验证入口：`tests/services/tst_areainventory.cpp::realHorizonHierarchyValidationWhenRequested`（通过 `PALEO_REAL_HORIZON_VALIDATION_DIR` 等环境变量触发；CI 默认 `QSKIP`）。临时库置于工作树外，源盘 `D:` 全程只读。

### 导入耗时与内存

| 文件 | 层级 | 解析 (ms) | 入库 (ms) | 总耗时 (ms) |
|------|------|-----------|-----------|-------------|
| `T30` (149.1 MB) | L1 | 2,883 | 59,105 | 62,596 |
| `T32` (48.8 MB) | L1 | 925 | 8,497 | 9,498 |
| `T35` (150.4 MB) | L1 | 2,911 | 62,125 | 65,241 |
| `T40` (54.7 MB) | L1 | 1,084 | 11,085 | 12,259 |
| `T50` (55.7 MB) | L1 | 1,081 | 11,052 | 12,216 |
| `T60` (55.7 MB) | L1 | 1,072 | 11,260 | 12,416 |
| `T70` (44.7 MB) | L1 | 847 | 8,412 | 9,331 |
| `T72` (46.4 MB) | L1 | 931 | 8,787 | 9,854 |
| `T73` (74.0 MB) | L1 | 1,446 | 16,344 | 17,900 |
| `T80` (35.9 MB) | L1 | 688 | 6,423 | 7,179 |
| `T83` (29.5 MB) | L1 | 580 | 5,044 | 5,674 |
| `T84` (28.2 MB) | L1 | 557 | 4,876 | 5,484 |
| `T85` (12.1 MB) | L1 | 240 | 1,866 | 2,139 |
| `Tg` (38.0 MB) | L1 | 753 | 6,820 | 7,637 |
| `(70-72)1_charisma` (93.6 MB) | L2 | 1,832 | 43,496 | 45,476 |
| `(70-72)4_charisma` (92.6 MB) | L2 | 1,785 | 42,556 | 44,473 |
| `(70-72)7_charisma` (97.6 MB) | L2 | 1,870 | 47,465 | 49,474 |
| `(85-tg)1_charisma` (71.0 MB) | L2 | 1,364 | 19,602 | 21,132 |
| `(72-73)1_charisma` (92.5 MB) | L2 | 1,735 | 38,963 | 40,832 |
| `(72-73)3_charisma` (91.6 MB) | L2 | 1,706 | 37,402 | 39,236 |
| `(72-73)4_charisma` (99.7 MB) | L2 | 1,842 | 50,469 | 52,450 |

- **峰值内存**：14 L1 + 2 L2 连续导入期间，`WorkingSet64 = 95.5 MB`（`PrivateMemorySize64 = 94.3 MB`），`16384` 行分块 flush 消除了单文件 `200+ MB` 的临时缓冲峰值。
- **落盘库体积**：`1,963.66 MB`（`14 L1 + 7 L2`，含 `horizon_line` B-tree 索引，约 `114 B/行`）。

### 语义与查询验收

- `buildSeismicStratigraphicFramework`（`materializeWellTracks=false`）：`ok=true`，耗时 `9,490 ms`，**`boundaries=14, intervals=13`**，二级层位零混入。
- `readAreaInventory`：`1,351 ms`（冷查询，`16×16`、`interpolationRadius=4` 采样；热命中走 DB 时间戳缓存），`primary=14, groups=3, unresolved=0`。
  - `T70–T72` => **`(70-72)1(#0) < (70-72)7(#1) < (70-72)4(#2)`**（正确还原倒置顺序，非文件尾号 `1 < 4 < 7`）
  - `T72–T73` => **`(72-73)4(#0) < (72-73)1(#1) < (72-73)3(#2)`**（正确还原倒置顺序，非文件尾号 `1 < 3 < 4`）
  - `T85–Tg` => **`(85-tg)1(#-1)`**（小写 `tg` 规范化命中 `Tg`）
- `readSectionHorizons`（`IL=2800, XL=3600..4400, step=4, radius=4`）：
  - `includeSecondary=false`：`13` 条一级曲线、`11` 条色带、`0` 条二级曲线，耗时 **`12 ms`**。
  - `includeSecondary=true`：`20` 条曲线（`13` 一级 + `7` 二级）、**`11` 条色带（不变）**，耗时 **`13 ms`**。

## 发现与后续优化建议

1. **批量导入吞吐瓶颈**：`store` 阶段占总导入耗时约 `96%` 且随库规模呈超线性增长（`T85`: `80k 行/s`；`(72-73)4`: `23k 行/s`），根因为逐批插入时 `horizon_line` B-tree 索引的随机页分裂/刷盘。若需一次性导入全部 `29` 个二级文件（估算库体积约 `4.4 GiB`），当前串行耗时约 `25 min`；建议后续在 `Data_service` 批量导入阶段改为先写裸表再建索引。
2. **未覆盖项**：本轮使用合成同范围体积元数据（`XJ30_META`）验证框架与剖面查询，尚未在桌面 GUI 内挂载 `D:\HY测试数据\bj_hxn\023_XJ30_2000_4500_Interpolated.sgy`（`3.80 GB`）做交互点击截图；也未导入 `bj_hxn/horizon_custom`（无 `_charisma` 后缀）。
