# #978 里程碑批：`MappingReadCache` 窄状态组件抽取与独立窄依赖直测

日期：2026-12-22
分支：`codex/issue-978-mapping-read-cache`（栈在 PR3 之上，基于 `origin/master` `49bbb382` 的分支链）

> 里程碑定位：`Refs #978`（非 `Closes`）。`MappingWorkbench` 在 master 已抽出多个服务组件，但仍是持有大量松散状态的 facade；本批沿目录只读索引/产品列表/日志缓存这一内聚缝再收一个自带 generation 的窄状态组件，不宣称完成 god class 全部拆分。

## 基线现状与切口选择

核对 master `49bbb382`：
- `mappingworkbench.h` 已有 621 行，`MappingWorkbench` 已持有 `MappingEditingVersionService`、`MappingImpactAnalyzer`、`MappingComposeService`、`MappingPolygonizeService`、`MappingConstraintImportJob`、`MappingEvidenceIndexSync` 等 `unique_ptr` 组件（对应 `tst_mapping_components_batch` 中 5 个组件直测），但 private 段仍散落版本索引/产品列表/测井曲线只读缓存共 **9 个松散字段**（6 行声明 8 个字段 + `m_productsCache` 1 行），跨 3 个 `.cpp` 文件直接读写。
- 按值成员 `mutable LasDoc m_logCache` 迫使门面头 `mappingworkbench.h` 直接 `#include "../io/lasdoc.h"`——`MappingWorkbench` 公共签名中 `LasDoc` 只以按值返回（前置声明即可），其余 `CatalogVersion` 也以返回/引用/指针出现。其它消费方中仅 `src/workflow/wellpredictionreview.cpp` 同时 include `mappingworkbench.h` 并使用 `LasDoc`，且它自身已直接 include `io/projectwelllogread.h`（拿到完整 `LasDoc`），因此移除 `mappingworkbench.h` 的 `io/lasdoc.h` 不会破坏其它 TU 的完整类型解析。

## 本批改动

1. **新组件 `src/workflow/mappingreadcache.{h,cpp}`**（`// 层：功能`；`// io 角色` 不适用于 workflow；编入既有目标 `paleo_workflow_mapping_obj`，不新增 target）：
   - 收编 9 个字段：`m_indexValid`（原 `m_versionIndexValid`）、`m_indexSeq`（原 `m_versionIndexSeq`）、`m_indexRevision`（原 `m_versionIndexRevision`）、`m_aliasVersions`、`m_pathVersions`、`m_productsCache`、`m_productsValid`、`m_logVersion`、`m_logCache`。
   - 自带单调 `generation()` 计数与明确语义：仅在缓存失效（`invalidateProducts` / `invalidateIndexAndProducts`）、索引重建开始（`beginIndexRebuild`）或整体重置（`resetAll`）时递增；普通写入缓存值（`setProductsCache`/`setCachedLog`/`markIndexFresh`）不推进 generation。
   - 窄方法接口（无 `QString*` 出参、无 mutable 容器引用外泄）：把原 `ensureVersionIndex` 内 lambda 的「空键跳过 + 保留 `versionNumber` 最大版本」去重规则收敛进组件内部私有 `insertMax`（消除 lambda/重复拷贝逻辑），对外提供 `insertAliasMax`/`insertPathMax`、值返回 `aliasVersion`/`pathVersion`、`isIndexFresh(seq, revision)`、`markIndexFresh(seq, revision)`、`productsValid`/`productsCache`/`setProductsCache`/`invalidateProducts`、`cachedLogVersion`/`cachedLog`/`setCachedLog`、`resetAll`。
   - 保留原有语义细节不变：如 `invalidateProducts` 只置 `m_productsValid=false` 而不立即清 `productsCache`（与原 `m_productsValid = false` 一致）；`beginIndexRebuild` 清 alias/path 两张映射并置 `productsValid=false` 与原 `ensureVersionIndex` 第 564 行一致。
2. **`MappingWorkbench` facade 委托**：
   - `mappingworkbench.h`：用一行 `std::unique_ptr<MappingReadCache> m_readCache;` 替换原 7 行 9 字段；构造初始化列表按成员声明顺序在 `m_constraints` 后初始化 `m_readCache`（析构原本就在 `.cpp` 外联，`unique_ptr` 前置声明不完整类型安全）；前置声明 `class MappingReadCache;` 与 `struct LasDoc;`，**删除 `#include "../io/lasdoc.h"`**（`mappingworkbench.h` 不再直接 include `io/` 头）。
   - `mappingworkbench.cpp`、`mappingeditcontext.cpp`（原直接写 `m_productsValid = false` 一处改调 `m_readCache->invalidateProducts()`）、`wellpredictionreview.cpp` 三处 `.cpp` 显式 include `"mappingreadcache.h"` 并委托读写。`MappingWorkbench` 公共 API 签名零变化。
3. **CMake 与清单**：
   - `cmake/extra-domain-mapping.cmake`：把 `mappingreadcache.cpp/.h` 加入 `paleo_workflow_mapping_obj` 源列表（在既有 `mappingeditingversionservice` 旁），不新增 target/链接边。
   - 新增 `tests/workflow/tst_mappingreadcache.cpp`（类 `TestMappingReadCache`），加入**既有批次** `tst_mapping_components_batch`（`TESTS`/`SOURCES` 按序尾部各增 1 项，`MODULE workflow` / `LIBS paleo_workflow` 不变），**不新增物理测试可执行文件**。
   - 用仓库脚本重生成 `cmake/module-sources.json` 与 `tests/test-modules.json`：逻辑测试清单由 747 增至 **748**（仅新增 `tst_mappingreadcache` 1 条，原有 747 条全保留、owner 唯一）。

## 独立窄依赖测试覆盖（`tst_mappingreadcache`，不经 `MappingWorkbench`）

6 个业务槽全部通过（QtTest `Totals: 8 passed` 含 `initTestCase`/`cleanupTestCase`）：
- 初始空态与未命中索引；
- alias/path 最大版本插入规则、空键忽略、`beginIndexRebuild` 清表；
- `isIndexFresh` 对 seq/revision 严格匹配与 `invalidateIndexAndProducts` 失效；
- 产品缓存写入/仅置失效标记保留旧快照/`resetAll` 清空生命周期；
- 测井 `LasDoc` 与 `versionId` 成对缓存与更新；
- `generation` 只在失效/重建/重置时严格递增、普通写入不递增。

## 前后指标对账（同一脚本、同一口径实测）

| 指标 | 前（HEAD 提交版） | 后（本批） |
|---|---|---|
| `src/workflow/mappingworkbench.h` 行数 | 621 | **616** |
| `mappingworkbench.h` 直接 `#include "..."` 中含 `io/` 的头数 | 1（`../io/lasdoc.h`） | **0** |
| `mappingworkbench.h` private 段 `m_` 标识符去重数 | 52 | **44** |
| `mappingworkbench.h` 传递本地 include 闭包文件数（同一 BFS 脚本） | 30 | **28** |
| `src/workflow/mappingworkbench.cpp` 行数（file-budget 冻结值同步） | 1057 | **1046**（基线行仅下调 1057→1046） |
| 注册逻辑测试数（`test-modules.json`） | 747 | **748**（新增 `tst_mappingreadcache` 1 条，净增 1 保留全部） |
| `tst_mapping_components_batch` 内测试类数 | 5 | **6**（物理 runner exe 数不变） |

## 本地验证（实测命令与结果）

环境：Windows 11 / MSVC 2022 模块化 RelWithDebInfo（`.build/win-dev`），`CCACHE_DISABLE=1`、`SetConsoleOutputCP(65001)`（使 Ninja 记录 UTF-8 `/showIncludes` 头依赖），构建前删除 `mappingworkbench.h` 传递闭包内 65 个已存在的旧 `.obj`（闭包共 71 个 `.cpp`）确保 `MappingWorkbench` 成员偏移变化下零陈旧 ABI 对象混入。

1. **静态源码闸**：`run_all_static_gates.py` 71 项（ci.yml `Source gates` 全量 + `error_api --strict`（1094 基线不变、0 新增）+ `link-audit` + `layering` 族 + `file_budget --strict`（311 基线总数不变，仅上述 1 行下调）+ `module_sources --check` + `test_modules --check`（748 条）+ `giant_lib --strict`（61 源不变）+ `test_link_policy` / `ui_target_sources` + `transitive --strict`（`heavy_edges` 43 / `heavy_tus` 35 不变）等）：**71/71 PASS（fail=0）**。
2. **显式 CMake configure**：`cmake -S <worktree> -B .build/win-dev` rc=0（wall 44.6s），随后重生成两份 JSON 清单并通过 `--check`。
3. **编译**：`cmake --build .build/win-dev --parallel 8 --target <12 个目标>`（含 `paleo_workflow_mapping_obj`、`paleo` 及 15 个逻辑测试对应的物理测试目标）：rc=0，wall **184.42s**，Ninja 最后步 `[187/...]`（日志 `artifacts/cleanup-20261215/pr4-build.log`）。
4. **C++ 逻辑测试**：`ctest -R <15 名正则> -LE perf --output-on-failure -j1 --timeout 900`（`ctest -N -LE perf` 核实匹配 15/15）：**100% tests passed, 0 tests failed out of 15**（wall **507.52s**）。15 个测试 `Totals` 合计 **359 passed / 0 failed / 4 skipped**（4 个 skip 为既有已分类跳过，`qskip --strict` 绿）：
   - `tst_mappingreadcache` Passed（QtTest Totals 8 passed，含 6 个业务槽）；
   - 既有 5 个组件测试全 Passed：`tst_mappingimpactanalyzer`（1.69s）、`tst_mappingcomposeservice`（1.98s）、`tst_mappingeditingversionservice`（1.72s）、`tst_mappingpolygonizeservice`（2.21s）、`tst_mappingevidenceindexsync`（1.78s）；
   - 行为回归面全 Passed：`tst_mappingworkbench`（330.05s，大套件）、`tst_mappingpages`（6.52s）、`tst_mapping_async_explanation`（25.02s）、`tst_mappingconstraintimportjob`（3.97s）、`tst_mappingpredictionmetadata`（0.47s）、`tst_factorworkflow`（52.86s）、`tst_composeworkflow`（14.38s）、`tst_evidencee2e`（35.05s）、`tst_evidencesourcevalidation`（29.44s）。
5. **ctest 脚本闸抽查**：`ctest -R "^(test_modules|test_manifest|module_sources|layering_link_audit|file_budget_strict|error_api_strict)$" -j1 --output-on-failure` → **100% passed (6/6)**。

## 验收对照（里程碑）与剩余未做项

- **组件可通过窄依赖独立测试**：`MappingReadCache` 不依赖 `MappingWorkbench`、图层服务、DataCatalog 实例或 QGIS 即可独立实例化与直测（6 槽全过，且加入既有组件测试 runner 共享其瘦链接面）。
- **一项业务改动不再要求触及所有工作台状态**：版本索引最大版本去重规则、产品缓存有效位、日志缓存与版本配对规则、缓存 generation 变化收敛到单一组件，不再散在 facade 与多个 TU 直接改字段；新增一处缓存失效规则只改 `MappingReadCache` 与其窄方法。但工作台仍有其余状态（预测会话 `MappingPredictionSession` 结构体与 `m_predictionSession`、解释缓存 6 字段、`m_draftEvidence` 等）未在本批迁出，因此按里程碑 `Refs #978` 收口。
- **行为回归和分层预算无放宽**：公共 `MappingWorkbench` API 零变化；15 个逻辑测试 / 359 槽全绿；layering / link-audit / file_budget（阈值未动、基线仅下调）/ error_api / transitive / qgs-audit / qgis-spread 全绿且无任何豁免扩张。
- 未跑全量 839 个 ctest 项（Windows `-j1` 串行耗时过长）；托管 CI 未作为合并验收依据；worktree 无 `office-editor` 组件配置（本批不触碰 Office 代码）。
