# 测试组织与构建成本

## 现状

`tests/` 仍以扁平 `tst_*.cpp` 为主，`add_paleo_test` 默认一测试一可执行文件。这样隔离清楚，但静态链接 `paleo_ui`/`paleo_core` 的测试目标会放大链接时间和产物体积。

## 迁移口径（#980）

新增测试优先按模块归组：

```cmake
add_paleo_test(tst_<module>_<topic>
  SOURCES tests/<module>/tst_<topic>.cpp tests/<module>/helper.cpp
  LIBS paleo_<module>
  MODULE <module>)
```

- `SOURCES`：允许一个 runner 汇总多个测试源；默认仍回退 `tests/<name>.cpp`。
- `MODULE`：显式 ctest label，不再依赖 `LIBS` 首项顺序。
- 新目录 `tests/<module>/` 对应 `src/<module>`；旧扁平文件按模块逐步迁移，不一次性移动 700+ 文件。
- 迁移前后需记录同配置构建时间、链接体积和 CTest 清单对账；不得删测试或放宽断言。

## 不允许

- 用减少测试注册、跳过断言或扩大 redset 来降低构建成本；
- 新增长期无模块归属的测试；
- 把 `LIBS` 顺序当作模块标签的长期方案。
