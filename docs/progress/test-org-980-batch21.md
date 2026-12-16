# #980 第二十一批：io_parse 格式/字节边界测试合并 runner

日期：2026-12-16
分支：`codex/issue-980-batch21`
基线：`origin/master` `36f8b9e8`（#1328 合入后）

## 范围

迁移 5 个 io_parse 纯格式/字节边界 QTest 到 `tests/io/`，新建 `tst_io_parse_format_batch`：

- `tst_import_geoaffine`
- `tst_io_sfpkg_write`
- `tst_io_ziparchive_unit`
- `tst_boundedread`
- `tst_timedeptool`

逻辑测试仍逐项一个进程。

## 合并资格

- 测试类名唯一：`TestGeoAffineGuard`、`SfPackageWriteTests`、`TestIoZipArchiveUnit`、`TestBoundedRead`、`TestTimeDepthTool`。
- helper 均在类内、函数局部或 anonymous namespace；合并编译未发现跨 TU 符号冲突。
- 无 `QFINDTESTDATA` / `__FILE__` / `applicationFilePath` 夹具依赖，无 target compile definitions、perf/RUN_SERIAL 属性或自定义 main。
- `tst_io_sfpkg`、`tst_io_outsource`、`tst_io_outsource_stats`、`tst_io_workbook_edges`、`tst_welllogtext`、`tst_projectparsers` 依赖源树相对夹具或 compile definitions，不进本批。
- 原独立注册全部移除：5 个同名逻辑 ctest 全部由 batch 注册，runner 自身不注册。

## 对账

- 迁移前后逻辑测试净 delta 为 0：恰 5 条独立 `add_paleo_test` 移除、恰 5 个同名项进 batch TESTS。
- `tests/` 根目录独立 `tst_*.cpp`：**613 → 608**；模块子目录测试源：**117 → 122**。
- 编译单元形状：5 个独立 exe 的 10 个 test/moc TU → 1 个 runner 的 8 个 TU
  （5 个测试源 + runner/registry + 1 个聚合 moc）；链接 edge：**5 → 1**。
- Linux 本地 runner 二进制：3,501,776 bytes。未伪造 before 体积对照——迁移前 5 个独立 exe
  未在同一依赖闭包中重新构建。

## 本地验证

验证提交：`9acd89b7`（实现提交；本 ledger 补记不改动源码/测试）。

- configure：`cmake --preset linux-dev -DCMAKE_LIBRARY_ARCHITECTURE=x86_64-linux-gnu` rc=0。
- 编译：`cmake --build --preset linux-dev --target tst_io_parse_format_batch -j8` rc=0。
- ctest 对账：registered=815，`tst_io_parse_format_batch` 未注册，5 个逻辑测试均注册。
- `python3 tools/check_test_manifest.py --build .build/linux-dev`：registered=815 ≥ floor 691，perf=35。
- 逐项直接运行 runner（与 ctest 命令同形，独立 HOME/XDG/TMP 沙箱）：5 项合计 **55 passed / 0 failed / 0 skipped**。

| 逻辑测试 | 结果 |
|---|---|
| `tst_import_geoaffine` | 13 passed / 0 failed / 0 skipped |
| `tst_io_sfpkg_write` | 11 passed / 0 failed / 0 skipped |
| `tst_io_ziparchive_unit` | 13 passed / 0 failed / 0 skipped |
| `tst_boundedread` | 7 passed / 0 failed / 0 skipped |
| `tst_timedeptool` | 11 passed / 0 failed / 0 skipped |

## 未覆盖

未跑全量 ctest；本批只重组织既有测试，不修改生产代码、fixture、断言或测试选择。未等待、查询或重跑托管 CI。
