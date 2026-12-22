# 许可与第三方组件分发合规（#967）

本文是 paleo_workstation 的许可合规主文档：说明项目自身许可姿态、随源码/二进制
分发的第三方组件、copyleft 约束和正式外发闸门。它是工程合规口径，不是法律意见；
它不把「找到一张许可证文本」误写成「已经完成授权清仓」。机器可读证据以
[`vendor/licenses/components.json`](../vendor/licenses/components.json) 及其详细索引为准，
人类摘要以根 [NOTICE.md](../NOTICE.md) 为准；两者必须同步更新。

## 1. 当前结论

### 1.1 项目自身

- paleo_workstation 以 **GNU Affero General Public License v3.0 only
  （AGPL-3.0-only）** 分发，完整文本在根 [LICENSE](../LICENSE)。
- 任何源码或二进制再分发都必须保留 `LICENSE`、`NOTICE.md`、版权/许可声明以及
  适用的第三方许可文本。通过网络向用户提供修改后的服务时，还必须按 AGPL-3.0
  第 13 条向这些用户提供对应源码。
- 第三方组件不因并入本产品而改许可；每个组件仍按其自身许可分发。项目的 AGPL
  选择解决的是 paleo 自身代码的外发授权，不替代第三方授权。

### 1.2 正式外发状态

**当前任何包含 paleo 程序的正式外发产物都不得视为许可已清仓。** 这不是说许可证
文本缺失，而是以下硬性阻断/复核项尚未由责任人关闭：

| 项 | 当前结论 | 影响 |
|---|---|---|
| `vendor/Data_service/` | 上游无 `LICENSE`/版权授权；本仓库只有第三方通知，不构成 Data_service 本体授权 | 静态编入 paleo；正式外发阻断 |
| `vendor/sbm/` | 上游无顶层许可，本地补丁很多 | 静态编入 paleo；正式外发阻断 |
| `vendor/mamcl/` | ZIP 75 个条目无 `LICENSE`/`COPYING`/`NOTICE`；本体 `NOASSERTION` | 随包/解包外发阻断 |
| MAMCL Python 闭包 | 多数依赖为 BSD/MIT/Apache/PSF 类，但至少 16 个 CUDA/NVIDIA 行为专有或 `NOASSERTION` | AppImage/venv 若实际带 wheel，必须单独审查或移除；当前阻断 |
| Office 字体与 Web JS 运行闭包 | 字体内嵌证据已解码，但仍有 review-needed/GPL 精确版本与字体例外待核行；Web JS production 依赖保守超集已冻结（其中 2 个 npm artifact 的上游许可补充已另存），nested notice 与 tree-shaken 精确子集仍待复核 | 不作为正式清仓依据 |
| Microsoft VC++ runtime | 再分发权取决于 Microsoft Distributable Code/REDIST 条款和构建方授权 | 责任人验证前不得当作已清仓 |
| AppImage type2 runtime | 上游 LICENSE 只列嵌套项目，未给完整 SBOM | AppImage 形态仍需 nested-license review |

在未取得书面授权、替换组件或责任人明确记录可外发口径之前，保守裁决为：
**SBM / Data_service / MAMCL 仅内部使用，不进入正式外发产物。**
`PALEO_ALLOW_UNLICENSED=1` 或打包器 `--allow-unlicensed` 只用于内部诊断包；
它不会补齐授权，也不会豁免缺失许可文件。

### 1.3 ranuts / OnlyOffice 的裁决口径

`vendor/fetch-ranuts-document.sh` 钉住 ranuts/document v0.0.6
（`82cb9f68617383c1b3a00865a5880069cbdf2d92`），上游 `package.json` 与根许可均为
**AGPL-3.0**。因此编辑器本体不再按「许可未知」处理，而按 **AGPL-3.0 强 copyleft**
处理：它与项目 AGPL 方向一致，但只有同时满足下列条件才可外发：

1. 保留 AGPL-3.0 全文、ONLYOFFICE notice、版权与修改说明；
2. 遵守 ONLYOFFICE 按 AGPL 第 7 条附加的条件：保留产品 Logo/Appropriate Legal
   Notices，不授予商标权，不暗示 Ascensio System SIA 背书；
3. GUI 元素、插图、图标和技术文字按 CC BY-SA 4.0 保留 attribution/share-alike 条件；
4. 对用户提供对应源码（含 ranuts/document 钉版、OnlyOffice 版本/构建与 paleo 集成修改）；
5. 完成上表所列字体和 Web JS 传递闭包复核。

## 2. 证据层级与随包文件

| 证据 | 位置 | 作用 |
|---|---|---|
| 项目许可 | `LICENSE` | AGPL-3.0 全文 |
| 人类摘要 | `NOTICE.md` | 组件归属、状态和硬阻断摘要 |
| 合规主文档 | `docs/licensing.md` | 本文；分发条件、copyleft 分析和发布纪律 |
| 顶层机器库存 | `vendor/licenses/components.json` | 直接 vendored/捆绑/服务组件的状态机读表；随包为 `share/paleo/licenses/components.json` |
| OSGeo4W 详细库存 | `vendor/licenses/osgeo4w/index.json` + `texts/` | 116 个 pinned Windows 包的版本、许可表达式、copyleft 分类、source 参考和 hash 化许可文本 |
| Windows 实际映射 | 打包生成 `share/paleo/licenses/osgeo4w-runtime-map.json` | 把实际复制的每个 OSGeo4W 文件映射到 pinned 包；未映射/一对多即打包失败 |
| Office 字体证据 | `vendor/licenses/office-fonts/index.json` + `texts/` | XOR wire-format 解码后的字体内嵌版权/许可证据；209 faces / 203 catalog files + 2 ran-fonts |
| Office Web JS 证据 | `vendor/licenses/office-webjs/index.json` + `texts/` | pinned production npm 依赖保守超集：199 个包名 / 207 exact instances、package.json hash 与 115 份去重许可/notice 文本 |
| MAMCL Python 元数据 | `vendor/licenses/mamcl/index.json` | 64 个 locked Python 包的 exact-version PyPI 许可元数据快照；不替代 MAMCL 本体授权 |
| AppImage runtime 证据 | `vendor/licenses/appimage-runtime/` | pinned binary hash、上游 LICENSE 和 composite 许可说明 |
| Linux deb 证据 | 包内 `share/paleo/licenses/deb/*/copyright` | Debian/Ubuntu/QGIS 包闭包逐包 copyright |
| source-build 证据 | 包内 `share/paleo/licenses/source-build/` | superbuild 源码构建的 zlib/zstd/sqlite/GEOS/PROJ/GDAL/QGIS 许可与补丁 |
| 字节来源 | `RUNTIME_SOURCES.json` | 便携包文件级来源、大小和 SHA-256；不是许可清单，但用于核对许可映射的实际载荷 |

`vendor/licenses/README.md` 解释 `releaseStatus` 状态语义。`blocked-*` 与
`needs-*` 都不是「已授权」；正式外发前必须收敛为可由证据支持的
`conditional-redistribution`，或者从产品中排除对应组件。

## 3. Copyleft 约束分析

### 3.1 AGPL/GPL 强 copyleft

- paleo 自身为 AGPL-3.0-only；QGIS 与 `vendor/qgis_attribute_table/` 为
  GPL-2.0-or-later。GPL-2.0-or-later 可按 GPLv3 路径使用，GPLv3 与 AGPLv3 通过
  各自第 13 条衔接；因此方向上与 AGPL 项目兼容，但外发时必须按最严格适用条件
  提供对应源码、许可文本、版权与修改说明。
- OSGeo4W 运行候选中还包括 GPL 族组件，例如 `qgis`、`qgis-common`、`poppler`、
  `exiv2`、`gsl`、`librttopo`、`sfcgal`（其 CGAL 组合按 GPLv3+ 保守处理）等。
  不能把「QGIS 是 GPL」简化为只提供 QGIS 一个仓库；对应源码闭包必须覆盖实际
  分发的 GPL/LGPL 二进制。
- 动态链接、插件加载或压缩进同一便携包不是规避 copyleft 的技术手段。本项目的
  合规口径按保守的组合作品/整体分发处理。
- 「对应源码」至少应能定位到：paleo 精确 commit、QGIS/依赖 exact version 或 source
  tarball、全部本地补丁、构建脚本和依赖锁。仅给一个会移动的分支 URL 不是合格的
  source-correspondence 说明。

### 3.2 LGPL 弱 copyleft

- Qt、GEOS、libiconv、segyio、FreeXL（选择 LGPL-2.1-or-later 路径时）等适用
  LGPL 或含 LGPL 选择。基本要求是保留许可/版权、提供库本身及修改源码，并允许
  用户替换或重新链接库。
- 当前 Qt/QGIS/GEOS 等按共享库分发；不要改成静态 Qt/LGPL 闭包，除非重新完成
  relink/offer 或商业许可审查。
- `vendor/segyio/` 是 vendored 源码并有本地补丁。若继续静态编入，仅靠二进制包
  中的 LGPL 文本不够；必须保留补丁、对应源码和可重建/可重链接路径。项目源码开放
  有助于满足该义务，但打包说明仍必须明确。
- FreeXL 本地兼容补丁按原 MPL-1.1 / GPL-2.0-or-later / LGPL-2.1-or-later
  替代许可提供；`spreadsheet_compat.patch` 必须随包。
- Office Web JS 闭包中的 `jschardet` 为 LGPL-2.1+。浏览器内分发的是压缩后的
  JavaScript，不等于提供可修改/可替换源码；ranuts/document 钉版源码、构建脚本和
  `office-webjs` inventory 必须一起保留，复核 tree-shaken 精确闭包前不得忽略该义务。

### 3.3 Qt / QtWebEngine 混合许可

Qt 不是单一许可证。常见模块在 LGPLv3 / GPLv3 / GPLv2 或商业许可之间选择，部分
工具或模块为 GPL-only/commercial；QtWebEngine 还嵌入 Chromium 及大量 nested
BSD/LGPL/other 许可。合规要求：

1. 随包保留 Qt 模块许可文本、SPDX SBOM（存在时）或发行版 copyright；
2. 不静态链接 Qt，不删除 QtWebEngine/Chromium notice；
3. 对外发用的 Qt 精确版本、模块和动态链接机制做 release record；
4. 如使用商业 Qt，另行记录商业授权，不用它掩盖其他 GPL 组件义务。

### 3.4 permissive / notice-only 许可

MIT、BSD、Apache-2.0、Zlib、PostgreSQL、curl 等许可通常允许再分发，但必须保留
版权与许可文本；Apache-2.0 还要求处理专利 grant、修改标记和 NOTICE（如有）。
这些许可不会把 paleo「洗」成 permissive 项目；整体仍受 AGPL/GPL 强 copyleft 约束。

### 3.5 字体、数据和文档许可

- 项目字体主要为 SIL OFL-1.1。OFL 允许嵌入/再分发，但要求保留许可、版权和
  Reserved Font Name 规则；Office 字体中 GPL-family 行还必须核对精确版本及字体例外。
  字体例外通常避免排版文档本身继承 GPL，但不取消字体文件再分发的 notice/源码义务。
- ONLYOFFICE GUI 元素、插图、图标和技术文字为 CC BY-SA 4.0；需要 attribution，
  衍生分享时按相同许可，并保留许可链接/文本。
- PROJ/EPSG 数据含 EPSG Terms of Use：需要 acknowledgment/downstream notice；
  修改数据有 numeric-equivalence 限制，且不得把利润归因于 EPSG Dataset 本身。
  商业定价与营销口径发布前应由责任人复核。
- 在线底图服务（Esri、OSM、OpenTopoMap、NASA GIBS）是运行时远程服务，不等于
  离线瓦片再分发授权。应用只按服务条款流式显示并保留 attribution；系统性抓取、
  打包或再销售瓦片需要单独授权。

## 4. 组件清单摘要

详细字段、哈希和证据路径以 `vendor/licenses/components.json` 为准。

### 4.1 源码树内 vendored / 静态编入组件

| 组件 | 许可 | 分发条件与状态 |
|---|---|---|
| Data_service | `NOASSERTION` | 无本体授权；静态编入；**blocked-no-license** |
| SBM | `NOASSERTION` | 无上游顶层许可；`PATCHES.md` 记录本地修改；**blocked-no-license** |
| SARibbon | MIT | 保留 `LICENSE`；可条件再分发 |
| segyio | LGPL-3.0-or-later | 保留 LGPL、patch/provenance；保证重建/重链接路径 |
| glm | MIT 或 Happy Bunny 二选一 | paleo 按 MIT 路径；完整 `copying.txt` 随包 |
| QGIS attribute table subset | GPL-2.0-or-later | 强 copyleft；对应源码和嵌入修改说明必须提供 |
| FreeXL | MPL-1.1 / GPL-2.0-or-later / LGPL-2.1-or-later | 选 LGPL 路径；`NOTICE.txt`、`LGPL-2.1.txt`、上游 `COPYING`、兼容补丁随包 |
| delaunator-cpp | MIT | `LICENSE`、`NOTICE.txt`、`THIRD-PARTY-NOTICES` 随包 |
| paleo_io ziparchive | AGPL-3.0-only（项目自有历史拷贝） | 保留 provenance；不是第三方授权替代品 |
| zstd | BSD-3-Clause 或 GPL-2.0-only | paleo 使用 BSD 路径；双文本均随包 |
| 项目字体 | OFL-1.1 | OFL 文本、README 和锁文件随包 |
| agent-python（可选） | CPython PSF、NumPy BSD-3-Clause 等 | 非默认应用依赖；按该目录 NOTICE/lock 单独核验 |

### 4.2 Office 编辑器闭包

| 组件 | 许可 | 分发条件与状态 |
|---|---|---|
| ranuts/document editor | AGPL-3.0（上游标注） | #967 裁决**仅内部使用**（**blocked-owner-decision**）：`office-editor` / `libexec/office-editor` 载荷进入正式外发包即被 `check_release_licenses.py` 阻断；内部诊断包用 `PALEO_ALLOW_UNLICENSED=1`（不得用于正式发布）；外发须另获责任人书面放行并履行 §1.3 全部义务 |
| OnlyOffice x2t/WASM、sdkjs、web-apps | AGPL-3.0 + Section 7 附加条款 | 保留 Logo、Appropriate Legal Notices、商标限制、修改说明和对应源码 |
| ONLYOFFICE GUI/图标/技术文字 | CC BY-SA 4.0 | attribution + share-alike；`CC-BY-SA-4.0.txt` 随包 |
| SheetJS CE 0.20.1 | Apache-2.0 | 保留版权/许可；`share/paleo/licenses/office-editor/sheetjs-Apache-2.0.txt` 随包 |
| Monaco Editor | MIT + third-party notices | 许可文件随 editor payload 原路径分发；纳入复核 |
| Office 字体 | OFL/GPL-font-exception/Ubuntu/IPA/Liberation/其他混合 | 209 faces 证据已建；review-needed 行未清，**needs-license-review** |
| ranui/ranuts/pwa-install 等 Web JS 依赖 | MIT/ISC/BSD/Apache/MPL-or-Apache/Unlicense 混合，另有 jschardet LGPL-2.1+ | `office-webjs` 已冻结 production 依赖保守超集；2 个 artifact 使用上游许可补充，nested/tree-shaken 对应关系待复核；**needs-license-review** |

### 4.3 GIS/运行时依赖闭包

| 组件 | 许可 | 分发条件与状态 |
|---|---|---|
| QGIS | GPL-2.0-or-later（qgis-common 另含 cpt-city 数据许可） | 强 copyleft；对应源码、资源内 copying/license 文件必须保留 |
| Qt6 | LGPL/GPL/commercial 模块依赖 + QtWebEngine/Chromium composite | 动态链接、SBOM/copyright、relink 路径；不得静态化规避 |
| GDAL | MIT-style + GDAL composite | 保留 composite license；注意其驱动传递依赖各自许可 |
| PROJ/proj.db | MIT-style + EPSG Terms of Use | attribution/downstream notice；商业口径复核 |
| GEOS | LGPL-2.1-or-later | 弱 copyleft；动态库/源码/修改义务 |
| OSGeo4W Windows 闭包 | 116 包混合：permissive、weak/strong copyleft、proprietary runtime 等 | 以 `osgeo4w/index.json` 和实际 `osgeo4w-runtime-map.json` 为准 |
| ONNX Runtime | MIT | `LICENSE`、`ThirdPartyNotices.txt` 随包 |
| OpenCL headers/loader | Apache-2.0 | Windows bootstrap pinned；许可证据随 OSGeo4W/doc 面保留 |
| PDAL Arrow 插件 | BSD-3-Clause + MIT nested | `pdal-arrow.txt` 与 runtime map 随包 |
| Pi agent runtime | pi MIT；Node MIT+composite；esbuild/typebox MIT | generation 内 `licenses/` 必须完整；Node 官方哈希/签名证据继续复核 |
| ca-certificates | MPL-2.0 + Debian packaging notices | Debian copyright 随 Linux 包；Windows rootcerts.pem 归 qca/MPL 证据 |
| Microsoft VC++ runtime | Microsoft proprietary redistributable terms | **needs-owner-validation**；不是开源许可 |
| Oracle/MySQL 客户端 | Oracle FUTC / GPL-2.0-only+FOSS exception | 当前打包只保留 SQLite SQL driver，二者应被排除；若重新出现必须重审 |

### 4.4 MAMCL / AI 运行闭包

MAMCL 本体没有许可文本，不能因仓库中保存 ZIP 或运行时只在用户本机解包就推断
可再分发。`requirements.lock` 中 PyTorch、NumPy、scikit-learn 等多数包的开放许可
只覆盖这些包自身；NVIDIA/CUDA wheel 的专有或 `NOASSERTION` 行不会被这些许可覆盖。
任何形式把 venv/wheel 打进 AppImage、便携包或离线介质，都是实际再分发。

## 5. 打包形态要求

### Windows portable

1. `tools/package_portable.py` 生成 `RUNTIME_SOURCES.json` 与
   `share/paleo/licenses/osgeo4w-runtime-map.json`；后者必须把每个 OSGeo4W 文件
   精确映射到一个 pinned 包，未映射或一对多即失败。
2. Qt SQL 只携带 SQLite driver（`qsqlite.dll`）；Oracle/MySQL/ODBC/PostgreSQL
   客户端不应进入当前闭包。出现时不默认继承旧结论，必须重新审查。
3. `share/paleo/licenses/` 必须包含项目、静态 vendored、Office/`office-fonts`/
   `office-webjs`、ONNX、OSGeo4W/Qt/QGIS 和 pdal-arrow 证据；
   `tools/check_release_licenses.py` 缺一项即失败。
4. MSVC runtime 进入包前由责任人验证 Visual Studio Distributable Code/REDIST 权利链。

### Linux portable

1. `tools/package_runtime_linux.py` 从 CMake install 树取项目和 vendored 许可，
   并复制 deb copyright / source-build / ca-certificates 证据。
2. Qt SQL 只携带 `libqsqlite.so`；其它数据库 client plugin 被有意排除。
3. superbuild 的 `install-upstream-licenses.cmake` 会在源码构建依赖安装后收集
   license/copyright 到 `share/paleo-source-licenses`；缺许可文件会使对应
   ExternalProject 步骤失败。
4. 正式包由 `check_release_licenses.py` 硬校验；内部诊断才允许
   `--allow-unlicensed` / `PALEO_ALLOW_UNLICENSED=1`。

### AppImage

1. `tools/make_appimage.sh` 不经过普通 Linux install 打包链，因此显式复制同一套
   license evidence，并额外携带 `appimage-runtime` 证据。
2. AppImage type2 runtime 是最终 artifact 的第一段可执行代码；其 musl/libfuse/
   squashfuse/zstd/zlib nested-license 对应关系未完整 SBOM 前仍为 review 项。
3. MAMCL venv 若打入 AppImage，会实际分发 NVIDIA/CUDA wheel；在未授权/未替换前
   正式打包必须失败。

## 6. 闸门与验收纪律

- `python3 tools/check_notice_coverage.py`：根 AGPL/LICENSE 与 NOTICE 覆盖检查；
  打包脚本新增的 `share/paleo/licenses/<component>` 必须在 NOTICE 有归属。
- `python3 tools/check_release_licenses.py --selftest`：许可闸门自测。
- Windows/Linux/AppImage 打包器在产出阶段调用 `check_release_licenses.py`；
  缺许可文件永远失败；Office fonts/Web JS、OSGeo4W 和 AppImage runtime 索引
  会被解析，引用的证据文本缺失或 SHA-256 不匹配同样失败；已编码的未授权/专有
  闭包组件默认失败。
- 机器闸门是底线，不是法律清仓证明：`components.json` 里的 `needs-*` 行即使尚未全部
  编码进 checker，也必须在 release review 中逐项关闭或排除后才能正式外发。
- `PALEO_ALLOW_UNLICENSED=1` 只绕过「未授权组件阻断」这一项，且不产生外发授权；
  它不能绕过缺失 `LICENSE`、NOTICE、组件文本或 runtime map。
- `components.json` 中 `blocked-*` / `needs-*` 行是发布决策表的机器可读面。
  改变状态必须同时引用新证据（授权文本、替换 commit、复核记录或排除验证），不能只改状态字。

## 7. 更新清单

每次新增、升级或删除第三方组件时，至少同步：

1. 上游来源、exact version/commit、artifact hash 和本地补丁记录；
2. 根 `NOTICE.md`、`docs/licensing.md`、`vendor/licenses/components.json`；
3. 相应详细 inventory（OSGeo4W、Office fonts、MAMCL、AppImage、Pi 等）；
4. `cmake/extra-install.cmake`、Windows/Linux/AppImage 打包拷贝清单；
5. `tools/check_release_licenses.py` 和 `tools/check_notice_coverage.py` 的期望；
6. 对 GPL/LGPL/AGPL 组件的对应源码说明与修改清单。

如果某项无法完成，就保持 `blocked-*` 或 `needs-*` 并阻止正式外发；不要用
「用户本机解包」「依赖大多开源」「上游公开可下载」替代授权依据。
