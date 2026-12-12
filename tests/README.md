# 测试组织与构建成本

## 现状

`tests/` 仍以扁平 `tst_*.cpp` 为主，旧式 `add_paleo_test` 默认一测试一个静态链接可执行文件。隔离清楚，但同模块测试会重复链接同一份 `paleo_*` 静态库闭包，放大链接时间、PDB/exe 体积和全量构建成本。

## 迁移口径（#980）

新增测试优先按模块归组到 `tests/<module>/`，并用显式 `MODULE` 归属：

```cmake
add_paleo_test(tst_<module>_<topic>
  SOURCES tests/<module>/tst_<module>_<topic>.cpp tests/<module>/helper.cpp
  LIBS paleo_<module>
  MODULE <module>)
```

- `SOURCES`：允许单测目标使用模块内 helper；默认仍回退 `tests/<name>.cpp`。
- `MODULE`：显式 ctest label 与模块 owner，不再依赖 `LIBS` 首项顺序。
- 新目录 `tests/<module>/` 对应 `src/<module>`；旧扁平文件按模块逐步迁移，不一次性移动 700+ 文件。

## 合并 QTest runner

同一模块内**小、同质、已审计无冲突**的 QTest 可用 `add_paleo_test_batch` 合并链接：

```cmake
add_paleo_test_batch(tst_cache_io_batch
  MODULE io
  LIBS paleo_io
  TESTS tst_cache_core tst_cache_io
  SOURCES tests/io/tst_cache_core.cpp tests/io/tst_cache_io.cpp)
```

约束：

- 每个 `TESTS` 项仍注册同名独立 ctest；总数、名称、输出文件、环境、label、perf/RUN_SERIAL 等测试属性不变。
- runner 的第一个参数选择逻辑测试；**一个 ctest 进程一次只执行一个测试类**，不在进程内串跑多个类，QTest 的 `-o`、`-functions` 等参数语义不变。无参数或 `-list` 只列出可用逻辑测试名。
- 被合并的测试源把 `QTEST_MAIN` / `QTEST_GUILESS_MAIN` / `QTEST_APPLESS_MAIN` 换成同形 `PALEO_QTEST_*` 宏。非 batch 编译时这些宏仍生成原来的单测 `main`，batch 编译时只做 constructor-time 注册。含 application 的入口会在 app 创建前把 `applicationName` 恢复为逻辑测试名，避免 Qt 默认临时/设置路径随 runner exe 名漂移。
- 源文件迁入 `tests/<module>/` 后，测试 helper 头文件也要改成显式相对 include（例如 `#include "../perfbudget_relax.h"`、`#include "../support/paleo_qtest_batch.h"`）；不要靠给 runner 加宽泛 include 目录掩盖路径漂移。
- 合并前必须审计跨编译单元符号冲突、文件作用域状态夹具和 `QFINDTESTDATA` / `__FILE__` 等依赖源码路径的数据夹具解析；有全局可变 fixture、进程级互斥资源、同名非 static helper 或隐式路径假设的测试不要进同一 runner。runner 会恢复 `applicationName` 并把逻辑测试名放进 `argv[0]`，但 `applicationFilePath()` 仍是合并 runner 的物理路径；依赖该精确 exe 路径的测试不要合并。Windows 注册表沙箱在静态初始化期启用：ctest 仍按逻辑测试注入独立 hive，直接运行且未显式设置 `PALEO_TEST_REGISTRY_HIVE` 时则按物理 runner 名共享 hive；依赖直跑独立 hive 的测试不要合并。
- `MODULE` 是 batch 的必填项；同一逻辑测试名或同一测试源不能登记进多个 batch（CMake configure 期拒绝）。`SOURCES` 目前只接受与 `TESTS` 一一对应的测试编译单元；跨测试共享 helper 保持头文件内联，或另行建成独立辅助库后链接，不混进 batch `SOURCES`。`tests/test-modules.json` 由 `tools/check_test_modules.py` 生成并要求每个测试只有一个 owner。
- 迁移前后需记录同配置构建时间、链接体积和 CTest 清单对账；不得删测试或放宽断言。

## 不允许

- 用减少测试注册、跳过断言或扩大 redset 来降低构建成本；
- 新增长期无模块归属的测试；
- 把 `LIBS` 顺序当作模块标签的长期方案。
