# #1027 第十一批：SEG-Y 纯样点/判据 codec 入 `paleo_io_parse` 与边界验收直测

日期：2026-12-22
分支：`codex/issue-1027-segy-pure-codec`（栈在 PR4 `a6ab6bde` 之上）

> 里程碑定位：`Refs #1027`（非 `Closes`）。本批把 `segyreader` 中纯字节/样点/判据部分切进纯解析子库 `paleo_io_parse` 并用仅链 `paleo_io_parse` 的测试直测；`segyreader` 公有缓存门面（`openCached`/`snapshot`/`restore`/`resumeScan`）仍在 `paleo_io`（`paleo_runtime.dll`），完整 reader/磁盘缓存编排拆分留后续批次。

## 依据与范围

`src/io/README.md` 批 10 末尾明确写明下一批方向：「拆 `segyreader` 纯扫描 reader 与磁盘缓存编排……先抽纯字节口径」，批 3 裁决表中 `segyreader` 的阻塞点是「反向使用 `segyindexstore/segyindexvalidate` 缓存索引；需先切断缓存索引反依赖」。本批不伪造「reader 已迁完」，而是把不依赖缓存/文件句柄/`SegyReader` 状态的纯 codec 完整抽离并委托：

1. **新增 `src/io/segydecode.{h,cpp}` 编入 `paleo_io_parse_obj`**（文件头 `// 层：数据` + `// io 角色：解析` 两行机械标签，`check_layering.py --strict` 的 `io_role_forbidden_includes` 禁表核验通过）：
   - `ibmToIeeeFloat(quint32)`：IBM 370 fp32 → IEEE fp32（逐字继承原 `ibmToIeee`，含溢出 ±inf）；
   - `isEndTextHeaderRecord(QByteArray)`：ASCII（大小写不敏感）与 EBCDIC 所需子集的 `((SEG: ENDTEXT))` 标记判定（逐字继承原匿名函数）；
   - `classifyTraceNsValue(quint16, int)` → `TraceNsValue { TraceNsKind kind; int ns; }`：PW-070/071/125 道 `ns` 分类判据（`UseBinary`/`Normal`/`Variable`/`Corrupt`）；
   - `cornerSlotIndex(inlineNo, xlineNo, min/max...)`：四角槽位中点二分，64 位比较避免 32 位有符号溢出（继承 `#83` 规则）；
   - `decodeSampleBytes(const QByteArray &raw, int ns, int formatCode, bool littleEndian)` → `paleo::Result<DecodedSampleBlock>`：格式 1（默认分支 IBM fp32）/2/3/5/8 与大小端解码 + 非有限样点统一替换 `quiet_NaN()`、累计 `nonFiniteCount` 且下标只保留前 32 个（逐字继承原 `decodeTrace` 循环）。返回 `paleo::Result`（**不新增 mutable `QString*` 出参**，`error_api` 1094 基线零增量），短缓冲/负 `ns` 返回稳定错误码 `segy_decode_failed`（已登记 `docs/ERROR_CODES.md`「SEG-Y 纯样点解码边界（#1027 批11；internal）」节）。
   - 导出与链接方式与同目标兄弟 parse 件（`segytextheader`、`welllayerintervals`）一致：不加显式宏，由 `paleo_core_sdk` SHARED 的 `WINDOWS_EXPORT_ALL_SYMBOLS` 自动导出，`paleo_io_parse` INTERFACE 链接 `paleo_core_sdk`；`paleo_io` PUBLIC 链 `paleo_io_parse` 故 `paleo_runtime` 链接闭包完整（`link-audit` 与真实 DLL/测试链接均验证通过）。
2. **`src/io/segyreader.cpp` 改为薄委托（`segyreader.h` 公共头与 `SegyReader` 行为签名零改动）**：
   - 删除匿名命名空间 `ibmToIeee` 与原 `isEndTextRecord` 实现；调用点 `isEndTextRecord(record)` 改调 `paleo::segycodec::isEndTextHeaderRecord(record)`；
   - `cornerSlot` 改为调用 `paleo::segycodec::cornerSlotIndex` 的薄包装（调用点不动）；
   - `SegyReader::classifyTraceNs` 委托 `classifyTraceNsValue`（显式 switch 映射到原公共枚举 `TraceNsClass`，两个枚举定义相互独立、公共枚举值不变）；
   - `decodeTrace` 原样点 switch 与非有限循环（约 40 行）替换为调用 `decodeSampleBytes` 并回填 `t.samples`、`issue->traceOffset`（在 `*issue = SegySampleIssue{}` 之后写入，与原顺序一致）、`sampleCount`、`sampleIndices`；`decodeSampleBytes` 异常失败返回 `false`（对 `decodeTrace` 已按 `ns*sb` 读满 `raw` 的输入不可能触发，行为等价）。
   - `segyreader.cpp` 行数 **1744 → 1668**（-76 行）；`file-budget-baseline.txt` 对应行仅向下同步 `1744 → 1668`（`--strict` 绿，阈值 1000/200/180 不变）。
   - `segyreader.cpp` 仍保留在 `paleo_io_obj`（`openCached` 等缓存门面仍使用 `segyindexstore`），`vdbwellrecords.cpp` 保持 `paleo_io_obj` 不动（审计结论见下）。
3. **`vdbwellrecords.cpp` 归属审计（裁决保留 `paleo_io`，不盲迁）**：核查其符号依赖发现 `vdbwellrecords.cpp:498` 与 `:509` 调用 `welltable.h` 的 **`projectWellCoordinates`**（坐标投影编排，实现在 `paleo_io_obj` 的投影族、链接进 `paleo_runtime.dll`）。若把 `vdbwellrecords.cpp` 迁进 `paleo_io_parse`（`paleo_core_sdk.dll`），会引入 `paleo_core_sdk → paleo_runtime` 的逆向 DLL 依赖边（`paleo_runtime` 已链 `paleo_core_sdk`，成环）。因此保留在 `paleo_io` 并把审计理由如实记入 `src/io/README.md` 批 11。
4. **测试并入既有纯 parse 批次（不新增物理 exe）**：`tests/io/tst_segydecode.cpp`（类 `TestSegyDecode`，7 个业务槽）加入既有 `tst_io_parse_format_batch`（`MODULE io_parse`，`LIBS paleo_io_parse Qt6::Core ZLIB::ZLIB` —— **不含 `paleo_io` 编排/持久化库**），`TESTS` 与 `SOURCES` 按序尾部各增 1 项。重生成 `cmake/module-sources.json`（模块源 2016→2018）与 `tests/test-modules.json`（逻辑测试 748→**749**，新增 `tst_segydecode` 归属 `io_parse`，其余 748 条全保留）。
5. **顺带修复挡在共享批次编译上的 MSVC 既有语法错误（#955 同源）**：`tests/io/tst_areamodel.cpp:52` 原 C99 复合字面量 `(const char*[]){"Top","Mid","Base"}[i]` 在 MSVC 报 `C4576`（本批首次构建时在共享物理目标 `tst_ioservices_grp_batch` 上实测失败，与 pre-PR1 Windows CI `windows-shard (3)`/`(4)` 编译失败同一行）。改为标准 C++ `const char *const kBoundaryNames[3] = {"Top", "Mid", "Base"};` 循环内取 `kBoundaryNames[i]`，**纯语法符合性改动，字符串与 `order` 赋值语义零变化**，并在本批测试集中实跑 `tst_areamodel` 验证。PR7 将直接继承此修复（不再重复改同一行）。

## #1027 验收对账（里程碑口径）

| 验收标准 | 本批证据与状态 |
|---|---|
| 可独立构建和测试纯解析 | 新 `segydecode` 在 `paleo_io_parse`（`paleo_core_sdk`），`tst_segydecode` 所在的 `tst_io_parse_format_batch` 只链 `paleo_io_parse Qt6::Core ZLIB::ZLIB`（无 `paleo_io` 编排/持久化库）；7 个业务槽全部通过，且批次内其余 6 个原有纯 parse 测试全过。reader 的磁盘缓存编排部分仍在 `paleo_io`，如实记为剩余项（故用 `Refs`） |
| 持久化通过明确 store API | 约束 GPKG store 在 `src/metadata/constraintstore`（既有边界）；本批不改 store API；`tst_constraintstore` / `tst_constraintevidence` / `tst_constraintediting` 全过 |
| 导入失败回滚契约不变 | 本批不触碰 `dataimport_*` / `ingestplan` / `DataImportService` 导入编排与回滚代码；回滚与导入完整性测试 `tst_import`、`tst_p1_import_integrity`、`tst_io_importledger`、`tst_import_ux` 全过 |
| 不改变 GPKG schema | 脚本核验 `git status` 中无任何 `constraintstore` / `*.sql` / 迁移相关文件改动（`schema/migration file touches: []`） |

## 本地验证（实测命令与结果）

环境：Windows 11 / MSVC 2022 模块化 RelWithDebInfo（`.build/win-dev`），`CCACHE_DISABLE=1`、`SetConsoleOutputCP(65001)`。

1. **Python 静态源码闸**：`run_all_static_gates.py` 共 **71/71 PASS**（ci.yml Source gates 全量 + `error_api --strict`（1094 基线不变、新头 0 命中）+ `layering --strict`（含 `io 角色：解析` 禁表）+ `link-audit` + `module_sources --check`（93 模块、2018 模块源）+ `test_modules --check`（47 模块 / 749 逻辑测试）+ `file_budget --strict`（仅 `segyreader.cpp` 行 1744→1668 下调，基线总数 311 不变、阈值不变）+ `transitive --strict`（43/35 不变）+ `giant_lib --strict` 等），无任何豁免名单或阈值扩张。
2. **真 ctest 脚本闸**：`run_script_ctests_generic.py` 串行跑全部 **97 个非 `tst_` 脚本闸**（`ctest -N` 核实匹配 97/97，`ctest -j1 --output-on-failure --timeout 300`）→ **100% passed, 0 failed out of 97**（wall **146.88s**），含 `layering*`、`test_modules`、`test_manifest`、`module_sources`、`composition_root` 等 ctest 项。
3. **隔离 `/Zs` 预检**：改动在正式编译前已用同目标同伴 `compile_commands.json` 精确 flags 在隔离目录对 `segydecode.cpp`、`segyreader.cpp`、`tst_segydecode.cpp` 跑 `/Zs`（3/3 通过）；正式工作树上 `tests/io/tst_areamodel.cpp` 修复后 `/Zs` 1/1 通过，`qskip --strict` 绿。
4. **C++ 编译**：`cmake --build .build/win-dev --parallel 8 --target <16 个物理目标>`（含 `paleo_core_sdk`、`paleo_runtime`、`paleo` 主程序与 16 个测试物理目标；第一轮因上述既有 `tst_areamodel.cpp` `C4576` 在共享批次处中断，修复后增量续跑）最终 rc=0，续跑 wall **25.78s**（日志 `artifacts/cleanup-20261215/pr5-build.log`）。
5. **C++ 逻辑测试**：`ctest -R <18 名正则> -LE perf --output-on-failure -j1 --timeout 600`（`ctest -N` 核实匹配 18/18，`missing_requested_test_names` 为 `[]`）→ wall **256.89s**，**17 passed / 1 failed（`94% tests passed`）**：
   - **新 `tst_segydecode`**：QtTest `Totals: 9 passed, 0 failed`（7 个业务槽全过：`ibmFloatCodecAndFormat1Samples`、`ieeeAndIntegerFormatsRespectEndianness`、`shortBufferReturnsStableErrorCode`、`nonFiniteSamplesNormalizedWith32IndexCap`、`traceNsClassificationMatchesRules`、`endTextMarkerAsciiAndEbcdic`、`cornerSlotUses64BitBoundsWithoutOverflow`）——在只链 `paleo_io_parse` 的批次 runner 中独立跑通。
   - `tst_areamodel`：`Totals: 20 passed, 0 failed`（`C4576` 修复后 MSVC 编译与运行均绿）。
   - 纯 parse 批次其余 6 项全过：`tst_boundedread`、`tst_import_geoaffine`、`tst_io_parse_coverage`、`tst_io_sfpkg_write`、`tst_io_ziparchive_unit`、`tst_timedeptool`。
   - 回滚/store/完整性全过：`tst_import`（65 passed / 2 skipped）、`tst_p1_import_integrity`（39/39）、`tst_io_importledger`、`tst_import_ux`、`tst_constraintstore`、`tst_constraintevidence`、`tst_constraintediting`。
   - SEG-Y 委托链其它测试全过：`tst_segy_endian`、`tst_segy_lines`。
   - 上述 17 个通过测试 `Totals` 合计：**364 passed / 0 failed / 5 skipped**（5 个既有已分类跳过，`qskip --strict` 绿）。
   - **唯一失败 `tst_segy` 为已证实的 pre-existing master 基线红**：唯一失败槽为 `TestSegy::parallelScanIoErrorFallsBackToSequential`（`tests/tst_segy.cpp:758`，`Actual r.traceCount(): 12000`，`Expected keepTraces: 2400`，`tst_segy` `Totals: 14 passed, 1 failed`）；独立重跑 `ctest -R ^tst_segy$` 同槽同值确定性复现（184ms）。它假定首次 `progress` 回调发生在并行扫描中途以截断文件保留 2400 道，实测进度节流使首次回调发生在扫描完成后。持久基线记录（记忆 `known-baseline-reds-2026-11` 2026-12-10 在 master-built 可执行文件双 IL 复现清单）与 pre-PR1 CI Linux run（`50587591650` / `50589306112`）均明确记载该测试在 master 上失败；本批对 `scanParallel`/进度节流逻辑零改动（`decodeSampleBytes` 只被读样本的 `decodeTrace` 调用）。

## 未覆盖项与后续批次建议

- 未跑全量 839 项 ctest（Windows `-j1` 全量耗时过长）；覆盖了纯 parse 批次全量 7 项 + SEG-Y 3 项 + 导入回滚/store/完整性/areamodel 共 18 个逻辑测试及全量 97 个脚本闸。
- `segyreader` 公有缓存门面与 `openCached/snapshot/restore/resumeScan` 仍在 `paleo_io_obj`（`paleo_runtime.dll`），`segyreader.cpp` 仍 include `segyindexstore.h`/`segyindexvalidate.h`；完整切断 reader 公有 API 对缓存索引的依赖需后续独立设计批（已在 `src/io/README.md` 批 11 末尾写明）。`checkshotexchange`/`horizonnativegrid`/`lasalias`/`partialread` 维持批 3 裁决。
- 托管 CI 未作为本 PR 合并验收依据；`office-editor` 未配置与本批无关。
