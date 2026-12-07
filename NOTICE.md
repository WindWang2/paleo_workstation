# NOTICE — paleo_workstation 第三方组件归属清单

本文件登记 `paleo_workstation` 仓库内随源码一起流转的第三方材料及其许可状态，
是 `docs/PALEO_QGIS_PLAN.md`（QGIS 封装）与各 `vendor/*/README.md`（溯源/补丁）
之外**唯一**的许可归属汇总面。#738 立项时仓库根与 `vendor/mamcl` 均无任何许可文本，
本文件补齐「归属与状态」这一半。

## paleo_workstation 自身

本项目以 **GNU Affero General Public License v3.0 only（AGPL-3.0-only）** 分发，
完整文本见根目录 [LICENSE](LICENSE)。版权所有者在构建与分发时必须保留该许可
文本及本 NOTICE；通过网络提供修改后的服务时，还需按 AGPL-3.0 向用户提供对应
源码。第三方组件保持各自许可，不因本项目的 AGPL-3.0 选择而改变。

## 源码内 vendored 组件

| 组件 | 位置 | 上游 | 许可 | 依据 |
|---|---|---|---|---|
| SARibbon v2.9.5 | `vendor/saribbon/` | https://github.com/czyt1988/SARibbon | MIT | `vendor/saribbon/README.md`「许可」行 + 同目录 `LICENSE` |
| segyio（本地补丁版） | `vendor/segyio/` | https://github.com/equinor/segyio | LGPL | `vendor/segyio/License.md`（LGPL 全文） |
| glm（header-only） | `vendor/glm/` | https://github.com/g-truc/glm | MIT | `vendor/glm/copying.txt` |
| Seismic-Body-Management 引擎 | `vendor/sbm/` | https://github.com/changyanyanchang/Seismic-Body-Management（pinned `aae56c77…`） | **上游未发布顶层许可**——内部资产，勿外流 | `vendor/sbm/README.md`「License」节 |
| MAMCL 地震多属性智能分析 | `vendor/mamcl/` | 第三方交付的打包程序（`MAMCL_software_W04_v0.2.1_20260924.zip`） | **包内无任何许可文本**——许可状态待定 | `vendor/mamcl/NOTICE.md` |
| QGIS 属性表封装 | `vendor/qgis_attribute_table/` | QGIS 上游 | GPL-2.0-or-later | `vendor/qgis_attribute_table/README.md` + `COPYING` |
| 离线底图瓦片（MBTiles） | `vendor/basemap/` | Esri 公开瓦片服务抓取 |  Esri 服务条款（非入库产物，`.gitignore` 忽略） | `vendor/basemap/README.md` |
| Ranuts 文档编辑器 | `vendor/ranuts-document/` | 上游静态站点产物 | 编辑器本体许可状态待定。打包进 `share/paleo/licenses/office-editor/` 的 OnlyOffice WASM 为 **AGPL-3.0** | `vendor/ranuts-document/README.md`；`vendor/office-editor-NOTICE.txt` |
| FreeXL 2.0.0 | `vendor/Data_service/vendor/freexl/` | https://www.gaia-gis.it/fossil/freexl | 同目录 `NOTICE.txt` 写明 MPL-1.1 / GPL-2.0-or-later / LGPL-2.1-or-later；本树有 `LGPL-2.1.txt`。上游 `COPYING` 未随这份 source-only 树入库 | `NOTICE.txt`、`LGPL-2.1.txt`；打包到 `share/paleo/licenses/freexl/` |
| delaunator-cpp | `vendor/Data_service/vendor/delaunator/` | https://github.com/delfrrr/delaunator-cpp | MIT | 同目录 `LICENSE`（Copyright 2018 Volodymyr Bilonenko）。嵌在 Data_service 树内 |
| 字体（OFL） | `resources/fonts/` | 随仓字体文件 | SIL OFL-1.1 | `resources/fonts/OFL.txt`、`resources/fonts/OFL-IBMPlex.txt`；打包到 `share/paleo/licenses/fonts` |
| agent-python（可选运行时，非默认应用依赖） | `vendor/agent-python/` | CPython / NumPy | CPython PSF；NumPy BSD-3-Clause。其余见该目录 NOTICE | `vendor/agent-python/NOTICE.md` |

## 构建/运行期外部依赖（不入库，按锁文件取用）

| 依赖 | 取用处 | 许可 |
|---|---|---|
| QGIS / GDAL / PROJ / GEOS（deb 闭包） | `vendor/deb-closure.lock`、`vendor/fetch-deps.sh` | GPL-2.0+ / LGPL / MIT / GPL-3.0（各随包） |
| QGIS 栈（OSGeo4W） | `vendor/manifest.json` `deps.osgeo4w`、`vendor/fetch-deps.sh` | 同上 |
| ONNX Runtime | `vendor/onnxruntime/`（不入库归档）；打包到 `share/paleo/licenses/onnxruntime/` | MIT |
| Qt6（系统/发行版包，政策例外） | CI apt / 本机 deps；若随包则在 `share/paleo/licenses/qt/` | LGPL-3.0 / GPL-2.0+ / 商业 |
| QtKeychain（QGIS 既有依赖） | `cmake/extra-well-facies.cmake` | LGPL / BSD |
| PDAL Arrow 相关声明 | `vendor/patches/pdal-arrow-notices.txt`；打包为 `share/paleo/licenses/pdal-arrow.txt` | BSD-3-Clause 风格（全文以该补丁声明为准，此处不改写许可名称） |
| ca-certificates | Linux 打包时从发行版 copyright 复制到 `share/paleo/licenses/ca-certificates/`。文本不在 vendor 树内 | 以随包的发行版 copyright 为准 |

外部依赖的版本钉子在 `vendor/manifest.json`、`vendor/deb-closure.lock` 与
`vendor/osgeo4w` 安装树；一致性由 `tools/check_qgis_versions.py`、`tools/check_mamcl_lock.py` 逐轮看守。

## 维护纪律

- 新增 `vendor/<name>` 时**必须**在本表加一行（上游地址 + 许可 + 依据文件路径）。
- 「许可状态待定」条目不得静默外流；定稿或拿到许可文本后同步更新对应
  `vendor/<name>/README.md`（或新增 `NOTICE.md`）并删掉本行的待定标注。
- 上游无许可文本的组件（sbm / mamcl）在 README 里写清理由，不要凭空补一份
  看起来像许可的文件。
