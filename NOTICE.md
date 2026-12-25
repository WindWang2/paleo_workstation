# NOTICE — paleo_workstation 第三方组件归属清单

本文件登记 `paleo_workstation` 仓库内随源码一起流转的第三方材料及其许可状态。
合规主文档见 [docs/licensing.md](docs/licensing.md)（打包为
`share/paleo/licenses/licensing.md`）；机器可读总表见
[`vendor/licenses/components.json`](vendor/licenses/components.json)（打包为
`share/paleo/licenses/components.json`），详细证据在 `vendor/licenses/`。
三者必须同步更新；本文件是人类摘要，不把 `NOASSERTION` 或 review-needed 解释成已授权。

## paleo_workstation 自身

本项目以 **GNU Affero General Public License v3.0 only（AGPL-3.0-only）** 分发，
完整文本见根目录 [LICENSE](LICENSE)。任何构建与再分发都必须保留该许可文本及
本 NOTICE；通过网络提供修改后的服务时，还需按 AGPL-3.0 向用户提供对应源码。
第三方组件保持各自许可，不因本项目的 AGPL-3.0 选择而改变。

## 当前正式外发限制

- `Data_service`、`sbm`、`mamcl` 没有可核验的本体再分发许可；未取得书面授权、
  替换或责任人明确裁决前，按**仅内部使用**处理，不进入正式外发产物。
  2026-12-22 #967 责任人裁决再次确认 `sbm` 与 `mamcl` **仅内部使用**（`PALEO_ALLOW_UNLICENSED=1`
  仅限内部诊断构建，正式外发产物一律不得使用）。
- `ranuts-document`（Ranuts 文档编辑器及 `office-editor` 载荷，上游标 AGPL-3.0）：
  按 #967 责任人 2026-12-22 裁决为**仅内部使用**（`blocked-owner-decision`），正式
  外发包一律拒绝携带 `office-editor` 或 `libexec/office-editor` 载荷；开发构建内的
  Office 预览能力不受影响。源码仓声明与正式二进制包内容一致：正式包不含这些内部组件。
- MAMCL Python 闭包含专有/`NOASSERTION` NVIDIA/CUDA 行；不能把多数依赖是
  BSD/MIT/Apache 误写成整个闭包可再分发。
- Office 字体（`office-fonts`）与 Web JS 传递闭包（`office-webjs`）仍有
  review-needed 行；Microsoft VC++ runtime、AppImage type2 runtime 也需责任人复核。
  详见 `docs/licensing.md`。
- `PALEO_ALLOW_UNLICENSED=1` 只用于内部诊断包，不产生外发授权，也不豁免缺失
  许可文件。

## 源码内 vendored 组件

| 组件 | 位置 | 上游 | 许可 | 依据 |
|---|---|---|---|---|
| Data_service 数据服务 | `vendor/Data_service/` | https://github.com/changyanyanchang/Data_service（pinned `6913167…`） | **NOASSERTION：无本体 LICENSE/授权**——内部资产，勿正式外流 | `vendor/Data_service/THIRD_PARTY_NOTICES.md`；打包证据在 `share/paleo/licenses/data-service/` |
| segyio（本地补丁版） | `vendor/segyio/` | https://github.com/equinor/segyio | LGPL-3.0-or-later | `vendor/segyio/License.md` + `PATCHES.md` |
| glm（header-only） | `vendor/glm/` | https://github.com/g-truc/glm | MIT 或 Happy Bunny 二选一；paleo 按 MIT 路径 | `vendor/glm/copying.txt` |
| Qlementine v1.6.0 | `vendor/qlementine/` | https://github.com/oclero/qlementine（pinned `ed5dafb1…`） | MIT | `vendor/qlementine/LICENSE`、`vendor/manifest.json`（已裁剪 `branding/docs/sandbox/showcase/scripts`） |
| qlementine-icons v1.16.1 | `vendor/qlementine-icons/` | https://github.com/oclero/qlementine-icons（pinned `e7cf96d0…`） | MIT | `vendor/qlementine-icons/LICENSE`、`vendor/manifest.json`（已裁剪 `docs/sandbox/scripts`） |
| Qt Advanced Docking System v5.1.1 | `vendor/qt-advanced-docking-system/` | https://github.com/githubuser0xFFFF/Qt-Advanced-Docking-System（pinned `023ce959…`） | LGPL-2.1 | `vendor/qt-advanced-docking-system/LICENSE`、`gnu-lgpl-v2.1.md`、`vendor/manifest.json`（已裁剪 `doc/demo/examples/sip/persist`） |
| QWindowKit 1.5.0-91-g60c2f42 | `vendor/qwindowkit/` | https://github.com/stdware/qwindowkit（pinned `60c2f421…`，仅 Windows 构建） | Apache-2.0 | `vendor/qwindowkit/LICENSE`、`vendor/manifest.json`（已裁剪 `docs/examples/tests`） |
| Seismic-Body-Management 引擎 | `vendor/sbm/` | https://github.com/changyanyanchang/Seismic-Body-Management（pinned `aae56c77…`） | **上游未发布顶层许可**——内部资产，勿正式外流 | `vendor/sbm/README.md`「License」节 + `PATCHES.md` |
| MAMCL 地震多属性智能分析 | `vendor/mamcl/` | 第三方交付的打包程序（`MAMCL_software_W04_v0.2.1_20260924.zip`） | **包内无任何许可文本**——许可状态未定，勿正式外流 | `vendor/mamcl/NOTICE.md`、`vendor/licenses/mamcl/index.json` |
| QGIS 属性表封装 | `vendor/qgis_attribute_table/` | QGIS 上游 final-4_2_2 | GPL-2.0-or-later | `vendor/qgis_attribute_table/README.md` + `COPYING` |
| FreeXL 2.0.0 | `vendor/Data_service/vendor/freexl/` | https://www.gaia-gis.it/fossil/freexl | MPL-1.1 / GPL-2.0-or-later / LGPL-2.1-or-later；paleo 按 LGPL 路径并保留补丁 | `NOTICE.txt`、`LGPL-2.1.txt`、`freexl-2.0.0/COPYING`、`spreadsheet_compat.patch`；打包到 `share/paleo/licenses/freexl/` |
| delaunator-cpp | `vendor/Data_service/vendor/delaunator/` | https://github.com/delfrrr/delaunator-cpp | MIT | 同目录 `LICENSE`、`NOTICE.txt`、`THIRD-PARTY-NOTICES` |
| paleo_io ZIP 读取器 | `vendor/Data_service/vendor/paleo_io/` | paleo_workstation 历史拷贝 | AGPL-3.0-only（项目自有代码）；保留 provenance | `vendor/Data_service/vendor/paleo_io/NOTICE.txt` |
| zstd | 构建依赖/嵌入库证据 | https://github.com/facebook/zstd | BSD-3-Clause 或 GPL-2.0-only；paleo 使用 BSD 路径 | `vendor/licenses/embedded/zstd/LICENSE` 与 `COPYING` |
| Ranuts 文档编辑器 | `vendor/ranuts-document/`（gitignored 构建产物） | https://github.com/ranuts/document v0.0.6 | **AGPL-3.0**（上游标注）；#967 裁决**仅内部使用**（`blocked-owner-decision`，不进正式外发包）；嵌入 OnlyOffice WASM 同为 AGPL-3.0 且带 Section 7 附加条款 | `vendor/fetch-ranuts-document.sh`、`vendor/office-editor-NOTICE.txt`、`vendor/ONLYOFFICE-AGPL-3.0.txt`、`vendor/ONLYOFFICE-NOTICE.txt` |
| OnlyOffice 字体闭包 | `vendor/ranuts-document/fonts/`、`ran-fonts/` | 多上游字体项目 | OFL/GPL-font-exception/Ubuntu/IPA/Liberation/其他混合；review-needed 行未清 | `vendor/licenses/office-fonts/index.json` 与 `texts/` |
| SheetJS CE 0.20.1 | `vendor/ranuts-document/libs/sheetjs/` | https://sheetjs.com/ / https://github.com/SheetJS/sheetjs | Apache-2.0 | `vendor/licenses/embedded/sheetjs/LICENSE`、`ATTRIBUTION.txt` |
| Monaco Editor | `vendor/ranuts-document/web-apps/vendor/monaco/` | Microsoft Monaco Editor | MIT + third-party notices | editor payload 内 `monaco/monaco/LICENSE`、`monaco/monaco/ThirdPartyNotices.txt`（另有 monaco-for-ie 副本） |
| ranui / ranuts / Web JS 依赖 | ranuts/document 打包闭包 | chaxus/ran 等 | MIT/ISC/BSD/Apache/MPL-or-Apache/Unlicense 混合，另有 jschardet LGPL-2.1+；2 个 artifact 使用上游许可补充，nested/tree-shaken 对应关系待复核 | `vendor/licenses/office-webjs/index.json` 与 `texts/`（`office-webjs`） |
| 离线底图瓦片（MBTiles） | `vendor/basemap/` | Esri 公开瓦片服务抓取 | Esri 服务条款（非入库产物，`.gitignore` 忽略）；不得系统性抓取/再分发 | `vendor/basemap/README.md` |
| 字体（OFL） | `resources/fonts/` | 随仓字体文件 | SIL OFL-1.1 | `resources/fonts/OFL.txt`、`resources/fonts/OFL-IBMPlex.txt`；打包到 `share/paleo/licenses/fonts` |
| agent-python（可选运行时，非默认应用依赖） | `vendor/agent-python/` | CPython / NumPy | CPython PSF；NumPy BSD-3-Clause。其余见该目录 NOTICE | `vendor/agent-python/NOTICE.md` |

## 构建/运行期外部依赖（不入库，按锁文件取用）

| 依赖 | 取用处 | 许可/再分发口径 |
|---|---|---|
| QGIS / GDAL / PROJ / GEOS（deb 闭包） | `vendor/deb-closure.lock`、`vendor/fetch-deps.sh` | GPL-2.0+ / LGPL / MIT / EPSG 数据条款等各随包；Linux 包内 `share/paleo/licenses/deb/*/copyright` |
| QGIS 栈（OSGeo4W） | `vendor/manifest.json`、`vendor/osgeo4w-offline.lock.json` | 116 个 pinned 包的详细表达式在 `vendor/licenses/osgeo4w/index.json`；Windows 实际文件由 `osgeo4w-runtime-map`（包内 JSON）逐文件映射 |
| QGIS 源码构建链 | `vendor/superbuild/` | zlib/zstd/sqlite/GEOS/PROJ/GDAL/QGIS 许可和补丁进入 `share/paleo/licenses/source-build/` |
| ONNX Runtime | `vendor/onnxruntime/`（不入库归档）；打包到 `share/paleo/licenses/onnxruntime/` | MIT |
| Qt6 | CI apt / OSGeo4W / superbuild 前缀；若随包则在 `share/paleo/licenses/qt/` 或 deb copyright | LGPL-3.0 / GPL-2.0+ / GPL-3.0 / 商业的模块依赖混合；QtWebEngine 含 Chromium composite。按动态链接与可重链接口径外发 |
| QtKeychain / QCA | QGIS 既有依赖 | LGPL / BSD；证书 PEM 另见 MPL-2.0 口径 |
| PDAL Arrow 相关声明 | `vendor/patches/pdal-arrow-notices.txt`；打包为 `share/paleo/licenses/pdal-arrow.txt` | BSD-3-Clause / MIT nested（全文以该声明为准） |
| Pi agent runtime | `vendor/pi/` lock 与生成 runtime | pi MIT；Node MIT+third-party composite；esbuild/typebox MIT。generation 内 `licenses/` 必须完整 |
| ca-certificates | Linux 打包时从发行版 copyright 复制到 `share/paleo/licenses/ca-certificates/`；Windows 为 OSGeo4W/qca rootcerts.pem | MPL-2.0 + Debian packaging notices |
| OpenCL headers/loader | `vendor/opencl-source.lock.json`、OSGeo4W 前缀 | Apache-2.0 |
| Microsoft VC++ runtime | OSGeo4W `msvcrt2019` / Visual Studio redistributable | Microsoft proprietary redistributable terms；责任人验证前不算清仓 |
| Oracle/MySQL 客户端 | OSGeo4W 供应前缀中存在 | 当前打包只保留 SQLite SQL driver，二者应排除；若重新进入包必须重审 Oracle FUTC / GPL-2.0-only+FOSS exception |
| AppImage type2 runtime | `tools/make_appimage.sh` pinned binary | composite license；证据在 `vendor/licenses/appimage-runtime/`，nested SBOM 仍待复核 |

外部依赖的版本钉子在 `vendor/manifest.json`、`vendor/deb-closure.lock`、
`vendor/osgeo4w-offline.lock.json` 与各 source lock；一致性由
`tools/check_qgis_versions.py`、`tools/check_mamcl_lock.py`、打包 receipt 与
`RUNTIME_SOURCES.json` 逐轮看守。

## 维护纪律

- 新增 `vendor/<name>` 或新增随包运行时组件时**必须**在本表加一行（上游地址 +
  许可 + 依据文件路径），并同步 `vendor/licenses/components.json` 与
  `docs/licensing.md`。
- 「许可状态待定」、`blocked-*`、`needs-*` 条目不得静默外流；定稿或拿到许可文本后
  同步更新对应 `vendor/<name>/README.md`（或 `NOTICE.md`）、详细 inventory 和发布闸门。
- 上游无许可文本的组件（Data_service / sbm / mamcl）在 README/NOTICE 里写清理由，
  不要凭空补一份看起来像许可的文件。
- 打包脚本新增的 `share/paleo/licenses/<component>` 必须能通过
  `tools/check_notice_coverage.py`；正式包必须通过 `tools/check_release_licenses.py`。
