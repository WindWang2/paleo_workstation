# VDB V2.0 数据底座对齐（2026-12-29）

对齐《岩相古地理-VDB数据项表-V2.xlsx》（`Data_service（数据底座）` 247 行 `4..250`，`Sheet1` 30 项业务数据集 + `exchangeMetadata` = 31 定义）。

## 跨仓变更顺序
1. `Data_service`（`changyanyanchang/Data_service` PR `#37` 已合入 `main`，squash 提交 `1e4102df710f86415362c1f13cbb07351eba05b2`）：
   - `VdbFieldCatalogVersion` → `A01-V2.247rows+A02-V2.3/2`（31 数据集 / 247 行）。
   - 新增 `VDB_316`（`Xline`）、`VDB_302`/`VDB_304`（正整数 `Index`）、`VDB_2268`（保留原文拼写 `Welborel_No`、`Sample_Rate ∈ {1,2,4}`、`Vec_Value <= 2000`）。
   - `VDB_314` `Z` 单位更新为 `m`（2dp），移除 `VDB_Z_UNIT_CONFLICT` 告警及 `projectRow == 142` 的 `ValueRuleRequired` 覆写；保留 `26e34f28` 的 `Inline`/`Crossline`/`Survey_Name` `string` 类型标注。
   - `VDB_305`/`VDB_306` 切换为 `ZmapGrid`/`OriginalZmapGrid`，新增 `src/parsers/vdb_zmap_grid.cpp` 与 `tests/vdb_zmap_grid_tests.cpp`。
   - 仅登记 `钻井基础`、`单井相证据表`、`VDB_504`（沉积相）定义，保持 `MissingDatasetCode` / `FormatPending`。
2. `VDB-simulator`（本地提交 `2522337`，分支 `codex/vdb-v2-catalog`；`WindWang2` 对 `changyanyanchang/VDB-simulator` 仅 READ 权限，待写权限或 fork 推送后更新子模块指针）：
   - 补充 `VDB_316`/`VDB_302`/`VDB_304`/`VDB_2268` schema 与 `zmap+grid` 校验器（`test_v2_completed.py`）。
   - 保持 `site_fixtures.py` 的 GeoScope 手册第 5 页原始目录名称不变（`test_geoscope_catalog.py` 通过）。
3. `paleo_workstation`（本分支 `codex/vdb-v2-alignment`，基于 `codex/vdb-coord-fallback` `e0f4f130` / PR `#1728`）：
   - 子模块 `vendor/Data_service` 指向 `1e4102df710f86415362c1f13cbb07351eba05b2`。
   - `VdbGateway` 新增 `supportsZmapGrid`、`decodeZmapGrid`、`encodeZmapGrid`（#970 唯一 `paleo_data/*` 入口）。
   - `vdbgeologyrecords` / `vdb3dfaultrecords` / `vdbwellrecords` 对齐 `VDB_316` `Xline`、`VDB_302`/`304` 整数 `Index`、`VDB_2268` `Welborel_No` 与 `Vec_Value <= 2000`、`Surface_Elevation`、`zmap+grid` 转换（保留旧 JSON 本地夹具回退）。
   - `previewdoc_area` 的 `waveletPreviewAt()` 支持 `VDB_2268` 标准 JSON（含数组根）与旧版格式。
   - `vdbexchangeworkflow_{prefill,download,upload}` 默认子波切换 `VDB_2268`、识别 `.grid`/`.zmap`、拦截 `VDB_504` 上传、下载端对 `VDB_302`/`304`/`316`/`2268` 走 `VdbGateway::decode()`、对 `VDB_305`/`306` 走 `zmap+grid` 并对 `VDB_1/302/304/316` 统一 `EPSG:4326` 坐标请求。
   - `vdbdatasettree` / `vdberrortext` 对齐 `Sheet1` 一级分类与 `VDB_2268` / `VDB_2217` / `VDB_504` 显示名。
   - 修复 `tests/tst_vdbshellwiring.cpp` 缺失 `#include <QDockWidget>`。
