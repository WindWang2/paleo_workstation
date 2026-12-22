# #1027 第十二批（最终收口）：切断 `segyreader` 纯扫描与磁盘索引缓存，闭合 `io` 纯解析/持久化/导入编排边界

日期：2026-12-22
分支：`codex/issue-1027-io-boundary-close`（基于已合入 PR1–PR7 后的 `origin/master` `137ada81`）

> 收口定位：`Closes #1027`。依据仓库自身在 `src/io/README.md` 批 1–11 固化的边界章程：纯解析子库 `paleo_io_parse`（`paleo_core_sdk.dll`）的「独立」口径是脱离 `paleo_io` 的编排/持久化/磁盘缓存闭包；`io` 模块自身的三项正当职责（格式解析与写出、经 staging/journal 合约的导入编排、文件/路径/缓存与工程适配）中，只有**纯解析字节/记录层**属于 `paleo_io_parse`。批 3–11 反复指出唯一剩下的解析迁移阻塞就是「`segyreader` 纯扫描 reader 与磁盘缓存编排未拆开」。本批把这一唯一剩余阻塞切断，并用 `io 角色` 禁表机械锁死，同时满足 #1027 四条验收标准。

## 改动内容（纯函数体机械搬迁，行为与公共签名零变化）

1. **`segyreader` 三向拆分（`segyreader.h` 公共头逐字节未改）**：
   - `src/io/segyreader.cpp`（`// io 角色：解析`，由 `paleo_io_obj` 移入 `paleo_io_parse_obj` → `paleo_core_sdk.dll`）：`parseSegyHeaders` / `probeDialect` / `scanTracesSequential` / `finalizeOrdinalIndexing` / `open` / `resetState` / `rebuildLineHashes` / 四角与 `classifyTraceNs`，**1668 → 682 行**，不再引用 `segyindexstore.h`/`segyindexvalidate.h`/`SegyIndexStore`/`SegyIndexAudit`。
   - `src/io/segyreader_traces.cpp`（`// io 角色：解析`，新入 `paleo_io_parse_obj`）：`readInlineCoordinates` / `decodeTrace`（委托 `segycodec::decodeSampleBytes`）/ `readByIndexList` / `traces` / `inlineNumbers` / `crosslineNumbers` / `readInline` / `readCrossline`（267 行）。
   - `src/io/segyreadercache.cpp`（`// io 角色：持久化`，入 `paleo_io_obj` → `paleo_runtime.dll`）：`adoptIndexLineRange` / `adoptStartTimeFromOffset` / `snapshot` / `restore` / `indexStats` / `scanParallel` / `resumeScan` / `openCached`（667 行，全部缓存/索引持久化耦合收敛在这一个 TU）。跨 DLL 私有成员调用沿用 `WINDOWS_EXPORT_ALL_SYMBOLS`/`__create_def` 全符号导出机制，`paleo_runtime` PUBLIC 链 `paleo_core_sdk`，链接闭包已实测通过。
   - 原匿名命名空间 9 个辅助函数原样提取到 `src/io/segyreader_internal.h` 的 `namespace segydetail`（`inline`，116 行，**0 个 `QString*` 出参**），三个 `.cpp` 用 `using namespace segydetail;` 保持调用点代码逐字不变。
   - 切分脚本按大括号配对与函数名全集断言提取（27 个 `SegyReader::` 方法定义全集 = 11+8+8，9 个辅助函数全集断言），无手抄改动、无函数体逻辑重写、`openCached` 保持原行数 ≤200。
2. **CMake 目标源迁移（不加 target、不改任何链接边、不加新 `extra-*.cmake`）**：`cmake/paleo-modules-data.cmake` 去掉 `paleo_io_obj` 里的 `segyreader.cpp`，`cmake/extra-domain-data-preview.cmake` 用 `target_sources` 挂上述纯解析 3 源入 `paleo_io_parse_obj`、缓存 1 源入 `paleo_io_obj`。`module-sources.json` 已重生成并过 `--check`（93 模块，`paleo_io_parse_obj` 源 62→65，`paleo_io_obj` 源数不变，`links` 数组全不变）。
3. **`io 角色` 禁表收紧（堵规则漏洞）**：`segyreader.cpp` 原先标 `解析` 却包含 `segyindexstore.h` 是因为禁表漏列。现 `解析` 禁表补入 `segyindexstore.h`、`segyindexvalidate.h`、`shacache.h`、`welltable.h`、`checkshotexchange.h`、`horizonbinner.h`、`rasterpyramid.h`、`paleoprojectstore.h`、`mapversionstore.h`、`layermanifest.h`、`metastore.h`、`datacatalog.h`、`importledger.h`；`持久化` 禁表补齐 `dataimport_internal.h`、`welltableimport.h`；`segyindexstore.{h,cpp}` 与 `segyindexvalidate.{h,cpp}` 标 `// io 角色：持久化`。
   - 结果不变量（脚本机械核验）：`paleo_io_parse_obj` 的 **32/32 个 `.cpp` 全部标 `解析`**；`paleo_io_obj` 中带 `解析` 标签的 `.cpp` 数为 **0**。（注：本行首次合入时因统计脚本误读 `module-sources.json` 顶层键名把计数打印成 `0/0`，此处按 `ms['modules']` 实算真值更正并加非零断言；代码归属与分层闸自始为该真值。）
4. **批 3 裁决保留项最终定性（写进 `src/io/README.md` 批 12）**：`checkshotexchange`（`managedpath` 工程临时目录 + vendor parser）、`horizonnativegrid`（`horizonbinner` catalog/GDAL 网格门面）、`partialread`（部分读混合 `.tmp/.partial` 清扫和 PID `.wlock` 文件锁 OS 卫生）、`lasalias`（非字节流的字符串助记符归一）、`vdbwellrecords`（依赖 `projectWellCoordinates` 投影编排，迁 `paleo_core_sdk` 会成逆向 DLL 环）均属 `io` 职责内的路径/文件/OS/工程适配器，留在 `paleo_io` 而非纯解析子库，也无需进 `src/metadata` store。另修正 README 批 2 一处过时举例（`tst_projectparsers` 现已入链 `paleo_io` 的 `tst_iox_grp_batch`，示例改指 `tst_io_parse_coverage` / `tst_welllog_format_batch`）。
5. **纯解析直测（零新增逻辑测试名、零新增物理 exe）**：在只链 `paleo_io_parse` 的 `tst_io_parse_format_batch` 内的 `tests/io/tst_io_parse_coverage.cpp` 增 2 个业务槽：
   - `testSegyReaderPureOpenAndLineReads`（自造 3×4 IEEE fp32 合成 SEG-Y 字节，直调 `SegyReader::open`、12 道全量 `traces` 样点值、inline 11 与 crossline 102 读线及顺序、`readInlineCoordinates` 坐标差与键集合）；
   - `testSegyReaderPureOpenFailureIsHonest`（不存在路径与 100 字节截断文件诚实失败并给出错误、`traceCount()==0`、同实例重开合法文件成功无残留）。
   `tst_io_parse_coverage` 本次实测 **全部槽通过（ctest 单测通过，0 failed）**（纯解析组 16 个逻辑测试全过）。

## #1027 验收标准逐条实证

| 验收标准 | 本地实测证据 |
|---|---|
| **可独立构建和测试纯解析** | ① 纯解析代码在 `paleo_io_parse_obj` → `paleo_core_sdk.dll`；实测 PE 导入表：`paleo_core_sdk.dll` 导入的 `paleo_*.dll` 列表为 **`[]`**（不依赖 `paleo_runtime`），`tst_io_parse_format_batch.exe` Ninja `LINK_LIBRARIES` 只有 `paleo_core_sdk.lib`、PE 依赖含 `paleo_core_sdk.dll` **不含 `paleo_runtime.dll`**。② **把 `paleo_runtime.dll` 物理改名移走（`try/finally` 保证恢复，已验证恢复成功）后，实跑全部 16 个 `io_parse` 模块逻辑测试 → 100% tests passed, 0 tests failed out of 16（wall 8.49s）**——运行期彻底不加载也不需要 `paleo_runtime.dll`，纯解析独立可构建、可测试。 |
| **持久化通过明确 store API** | ① 结构事实：`ConstraintStore` / `MapVersionStore` / `PaleoprojectStore` / `MetaStore` / `LayerManifest` 均在 `src/metadata`（`paleo_store_obj` → `paleo_runtime.dll`，`paleo_store` 门面），`src/io` 内 `ConstraintStore` 引用 0、无 DDL/写 SQL（唯一 `QSqlQuery` 在 `projectcopylayers.cpp` 只读连接 `SELECT`）；`LayerManifest`/`PaleoProjectStore` 写队列强制生效。② 本次把 SEG-Y 磁盘索引缓存从标 `解析` 的文件里彻底移出并标 `持久化`，`持久化` 禁表封住导入编排头；收紧后 `layering --strict` 绿。③ Store 测试 `6/6` 全过（wall 78.77s）：`tst_constraintstore`、`tst_constraintevidence`、`tst_layermanifest`、`tst_faultsetstore`、`tst_metastore`、`tst_versions`（含写队列、工作线程直写拒绝/经 `enqueueWrite` 放行、只读拒绝写、迁移回滚槽）。 |
| **导入失败回滚契约不变** | ① 机械改动面证明：`dataimportservice.*`、`dataimport_*.cpp`、`dataimport_internal.h`、`ingestplan.*`、`importrecovery.*`、`welltableimport.*` 及 `src/catalog/` 相对基点 **git diff 为空**（脚本强制断言）。② 回滚与导入完整性测试 **5/5 全过**（wall 127.29s，仅排除 `perf`、**不排除 `heavy`**）：`tst_import`（65+ 槽含失败 commit 回滚、中途取消一致性、staging 清理、碰撞回滚重试等，既有已分类 skip 保持 `qskip --strict` 绿）、`tst_p1_import_integrity`、`tst_io_importledger`、`tst_import_ux`（文件移动/碰撞/取消回滚）、`tst_areamodel`（20/20）。 |
| **不改变 GPKG schema** | 非空证明（非仅靠 `.sql` glob，本仓 0 个跟踪 `.sql`，schema 由 `constraintstore.cpp` OGR 字段定义决定）：① `src/metadata/`、`src/catalog/`、`src/domain/`、`docs/SCHEMA_MIGRATION.md` **git diff 全部为空**（`constraintstore.cpp` 字节未动 → GPKG 字段与 CRS 迁移逻辑逐字节未变）；② `src/` 全部新增 diff 行扫描 `CREATE TABLE`/`ALTER TABLE`/`DROP TABLE`/`OGR_L_CreateField`/`ensureField`/`schema_version`/`user_version`/`application_id` 等 **匹配 0 行**；③ 运行时 schema 契约测试 `tst_constraintstore`、`tst_metastore` 全过。 |

## 本地验证汇总（Windows 11 / MSVC 2022 RelWithDebInfo，`.build/win-dev`）

1. **隔离 `/Zs` 早期语法预检**：4 个受影响 C++ TU（`segyreader.cpp`、`segyreader_traces.cpp`、`segyreadercache.cpp`、`tst_io_parse_coverage.cpp`）在正式构建前 `/Zs` **4/4 通过**（配合 `SetConsoleOutputCP(65001)` 与 `CCACHE_DISABLE=1`）。
2. **增量编译与链接**：`cmake -S -B` rc=0（27.7s）；一次 `cmake --build --parallel 8` 构建 `27` 个物理目标（含 `paleo_core_sdk`、`paleo_runtime`、`paleo` 及全部相关测试物理目标）rc=0，wall **89.65s**。链接后 `paleo_runtime.dll` 已在 `try/finally` 中原样恢复。
3. **C++ 逻辑测试（`ctest -j1 -LE perf`）**：
   - 纯解析 16 个（且 `paleo_runtime.dll` 不在场）：**16 passed / 0 failed**（wall 8.49s）。
   - Store API 6 个：**6 passed / 0 failed**（wall 78.77s）。
   - 导入回滚与完整性 5 个（含 `heavy` 标签的 `tst_import`）：**5 passed / 0 failed**（wall 127.29s）。
   - SEG-Y/缓存回归 9 个：**8 passed / 1 failed**——唯一红为 **`tst_segy`** 的 `parallelScanIoErrorFallsBackToSequential`（`tests/tst_segy.cpp:758`，`Actual traceCount=12000` vs `Expected keepTraces=2400`）。该失败在**改动前未修改的 `137ada81` 同一 worktree 上刚实测复现出同一槽位、同一数值**（`parallelScanIoErrorFallsBackToSequential` 进度节流时序基线红，master 基线已记录；本批把 `scanParallel` 函数体逐字未动原样搬到另一 TU，本批不动该测试也不加 skip）。其余 8 个（`tst_segy_endian`、`tst_segy_lines`、`tst_segy_fixture`、`tst_cache_segyindex`、`tst_io_robustness`、`tst_wellfileparsers`、`tst_projectparsers`、`tst_arearules`）全部通过。
4. **Python 静态源码闸 71/71 PASS**：ci.yml Source gates 全量 + `layering --strict`（收紧词表后 0 违规）+ `layering --transitive --strict`（`heavy_edges`/`heavy_tus` 未涨）+ `file_budget --strict`（基线 **311 → 310**，仅删 `segyreader.cpp` 一行回阈值内，新增/回升/可收紧/可收缩全 0，阈值 1000/200/180 不变）+ `error_api --strict`（1094 不变，新头 0 命中）+ `giant_lib --strict` + `module_sources --check` + `test_modules --check`（749 不变）+ `link-audit` 等共 71 项全 PASS。
5. **真 ctest 脚本闸 97/97 PASS**：全部非 `tst_` 脚本项 `ctest -j1 --output-on-failure --timeout 300` → **97 passed / 0 failed out of 97**（wall **94.17s**），含 `test_manifest`（默认注册减少 0 项，count 不变）、`test_modules`、`qskip_reasons_strict`、`layering*`、`file_budget_strict`。
6. **零基线/豁免扩张**：`known-reds.json`、`env_redset.json`、`documented_redset.json`、`error-api`（1094）、`transitive`、`layering`（0 条）、`qgs-audit`、`qgis-spread`、`giant-lib-sources`、`test-manifest-baseline`、`build-gate-baseline` 相对基点 `git diff` **全部为空**；`file-budget` 仅向下删 1 行（311→310）。

## 未覆盖与说明

- 托管 CI 不作为本 PR 合并验收依据（按 AGENTS 本地验证为合并权威）；当前 GitHub Actions 仓库级队列仍有大量历史 `queued` run 积压（#955 范围）。
- `tst_segy` 的 `parallelScanIoErrorFallsBackToSequential` 进度节流基线红为 master 既有项，已在改动前基线与改动后两次实测中给出同值证据，未通过 skip 或改断言隐藏。
- 全仓全量 838 项 ctest 未全跑（Windows 串行需数小时）；覆盖了 `io_parse` 模块 100% 的 16 个逻辑测试、SEG-Y/缓存、store、导入回滚与全部静态/脚本闸。
