# vendor/licenses — 许可证据与机器可读库存

本目录保存 #967 的**证据 corpus**。它是审计/打包输入，不是法律意见，也不能把
`NOASSERTION`、专有条款或责任人尚未裁决的组件“解释成已授权”。根 `NOTICE.md`
给人类摘要；`docs/licensing.md` 给发布纪律；这里的 JSON/hash 文件给检查器与复核者。

## 入口

| 文件/目录 | 内容 | 使用口径 |
|---|---|---|
| `components.json` | `paleo.component-license-inventory.v1`：直接 vendored/捆绑/远程服务组件总表，含上游、版本、许可、修改证据、状态 | 顶层库存；状态为 `blocked-*`、`needs-*` 的条目不得视为可正式外发 |
| `osgeo4w/index.json` + `osgeo4w/texts/` | `paleo.osgeo4w-license-inventory.v1`：116 个 pinned Windows OSGeo4W 包的版本、上游、许可表达式、copyleft 分类、source 参考与 hash 化许可文本 | Windows 打包时还要生成 `share/paleo/licenses/osgeo4w-runtime-map.json`，把实际复制文件逐个映射到 OSGeo4W 包 |
| `office-fonts/index.json` + `office-fonts/texts/` | ranuts/ONLYOFFICE 字体 wire-format 解码后的字体内嵌版权/许可证据；209 faces / 203 catalog files + 2 ran-fonts | 是**原始证据**，不是全部字体的清仓结论；`unclear`/review-needed 行必须继续审 |
| `office-webjs/index.json` + `office-webjs/texts/` | ranuts/document pinned production npm 依赖闭包的保守超集：199 个包名 / 207 个 exact instances，许可元数据、package.json hash 与 115 份去重许可/notice 文本 | 由 `tools/build_office_webjs_license_index.py` 可重复生成；两个 npm artifact 使用上游许可补充，nested/tree-shaken 对应关系仍需复核，不是清仓结论 |
| `mamcl/index.json` | MAMCL requirements lock 中 64 个 Python 包的 exact-version PyPI 许可元数据快照及扫描修正说明 | 只覆盖间接依赖元数据；MAMCL ZIP 本体仍无许可。专有/NOASSERTION NVIDIA/CUDA 行不得忽略 |
| `appimage-runtime/` | AppImage type2-runtime 20251108 的 pinned binary hash、上游 LICENSE 及 composite 许可说明 | 上游 LICENSE 只列 nested 项目链接，未提供完整 SBOM；仍标记 needs-license-review |
| `embedded/zstd/` | zstd 1.5.7 上游 BSD/GPL 双许可文本 | zstd 库按 BSD-3-Clause 路径使用；双文本均保留 |
| `embedded/sheetjs/` | SheetJS CE 0.20.1 的 Apache-2.0 文本与归属说明 | ranuts dist 中的 minified artifact 只保留版权头，不完整携带 Apache 文本；随包中央许可目录必须补这份证据 |
| `embedded/webjs-upstream/` | `@lit-labs/ssr-dom-shim` 与 `standardwebhooks` 的上游许可补充文本 | 这些 npm artifact 自身缺包根许可文件；生成 `office-webjs` 时会明确标为 upstream supplement，而不是伪装成 artifact 内文件 |

## 状态语义

`components.json` 的 `releaseStatus` 是机器可读口径，含义写在该文件的
`statusLegend` 中。简要规则：

- `conditional-redistribution`：许可文本存在，但必须满足对应 notice/source/attribution
  义务；同时不能忽略同一 artifact 内其它 blocker。
- `blocked-no-license` / `blocked-owner-decision` / `blocked-proprietary-unreviewed`：
  正式外发禁止；`PALEO_ALLOW_UNLICENSED=1` 只能做内部诊断包。
- `needs-license-review` / `needs-owner-validation`：证据或授权链仍不完整。
- `excluded-current-closure`：供应前缀/历史包中存在，但当前打包规则应排除；
  必须用新生成的 runtime map 或实际包验证，而不是凭本文件假设。
- `service-use-*`：远程服务/数据使用约束，不等同于把瓦片或数据再分发的授权。

## 更新纪律

1. 修改任何组件版本、hash、补丁或许可判断时，同步更新：
   `components.json`、对应详细 inventory、根 `NOTICE.md`、`docs/licensing.md` 以及
   `tools/check_release_licenses.py` 的随包文件与索引引用/hash 校验要求。
2. 不手工改写 hash 化 `texts/<sha256>.txt` 文件；更正来源时新增正确文本并更新 index。
3. OSGeo4W inventory 覆盖**供应前缀**。是否进入 release 以生成的
   `osgeo4w-runtime-map.json` 为准。该 map 由 `tools/package_portable.py` 在实际打包时生成，
   未映射或一对多映射必须失败。
4. 本机临时取证输出不是可提交证据源。需要长期保留的事实必须提炼到本目录或
   docs，并写明方法/限制。
5. Office Web JS inventory 用同一钉版上游重建：
   `python tools/build_office_webjs_license_index.py <ranuts-document-checkout>`；
   它会执行 `pnpm licenses list --prod --json` 并重抓包内许可/notice 文本。
   Office 字体 inventory 的生成脚本当前仍未产品化；若重建，先把生成器转为
   `tools/` 下的可重复工具，再更新 index，不得只覆盖结果。
