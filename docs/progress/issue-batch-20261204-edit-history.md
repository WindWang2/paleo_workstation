# issue 批次 2026-12-04（编辑历史与样式）

分支 `codex/issues-edit-history`。基线 `38219088`。本地验收，不看托管 CI。

## 命令

构建目录 `C:\b\paleo-edit`，CMake 3.29，Ninja，`-j2`。`tst_p6_mapsave.cpp` 先因 `changeGeometry` / `addFeatures` 需要左值而失败，改成具名对象后重编，退出码 0。

```
ctest --test-dir C:\b\paleo-edit -j1 --output-on-failure -R "^tst_p6_mapsave$"
```

PATH 前置 `vendor\osgeo4w\bin`、`apps\Qt6\bin`、`apps\qgis\bin`，`QT_QPA_PLATFORM=offscreen`。`tst_p6_mapsave` 23.64s 通过。

```
python tools/check_file_budget.py --strict
python tools/check_layering.py --strict
```

file-budget 超标 328，baseline 328。`mappingworkbench_edit.cpp` 1153→1143，`mappingevidencereview.cpp` 1319→1308，基线同步下调。`registerEditingVersion` 与 `styleLayer` 行数未变。

## 本分支写了 Fixes 的 issue

### #1014

连续几轮各改一次几何。每一版 `spatial_edit_events` 只有本轮一条，父链接是 `paleo_spatial_edit_delta_v1`。沿父版本可以重建全部事件。失败重试不追加第二条。

### #1015

样式签名未变时不再读 footprint sidecar。把 sidecar 换成垃圾后，再次 `styleLayer`、编辑命令结束和撤销/重做都不报错，已安装的编辑器仍有效。

### #1016

局部网格门只留在 `workflows_internal.h`。编辑导入和证据复核共用 `acceptsLocalGrid`。同一组工程网格、工程 CRS、地理坐标、投影坐标和无效坐标断言两边结果一致。`wellAttributeUpdates` 仍是原来那一份。
