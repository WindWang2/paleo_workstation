# issue 批次 2026-12-04（快照准备与影响读取）

分支 `codex/issues-snapshot-impact`。基线 `38219088`。本地验收，不看托管 CI。

## 命令

构建目录 `C:\b\paleo-snap`，CMake 3.29，Ninja，`-j2`。

```
ctest --test-dir C:\b\paleo-snap -j1 --output-on-failure -R "^(tst_impactrecompute|tst_mapsnapshot_scale)$"
```

PATH 前置 `vendor\osgeo4w\bin`、`apps\Qt6\bin`、`apps\qgis\bin`，`QT_QPA_PLATFORM=offscreen`。

`tst_mapsnapshot_scale` 90.84s 通过，`tst_impactrecompute` 25.95s 通过。

```
python tools/check_file_budget.py --strict
python tools/check_layering.py --strict
```

两道闸退出码 0。file-budget 超标 328，baseline 328。影响分析文件行数未变，未改冻结值。

## 本分支写了 Fixes 的 issue

### #1098

`launchSaveSnapshot` 继续用 `QgsVectorLayerFeatureSource`，可编辑层 `dropFid`。`tst_mapsnapshot_scale` 记录 10k-long 与 100k 可编辑层的准备阶段耗时和内存增量，并断言增量低于整层要素拷贝。

### #1108

建索引时把几何放进 `infos`。像元循环先看 `seen`，再用已读几何做包含判断，不再对同一图斑调用 `getFeature`。`tst_impactrecompute` 既有结果保持通过，并断言多像元图斑只读一次。
