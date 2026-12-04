# issue 批次 2026-12-04（任务执行器）

分支 `codex/issues-preview-executor`。基线 `38219088`。本地验收，不看托管 CI。

## 命令

构建目录 `C:\b\paleo-prev`，CMake 3.29，Ninja，`-j2`。`BUILD_OK`。

```
ctest --test-dir C:\b\paleo-prev -j1 --output-on-failure -R "^(tst_synctaskexecutor|tst_previewdoc|tst_sectionhorizons|tst_taskservice|tst_jobrunner)$"
```

PATH 前置 `vendor\osgeo4w\bin`、`apps\Qt6\bin`、`apps\qgis\bin`，`QT_QPA_PLATFORM=offscreen`。5/5 通过：`tst_jobrunner` 1.63s，`tst_previewdoc` 10.59s，`tst_taskservice` 1.12s，`tst_synctaskexecutor` 0.20s，`tst_sectionhorizons` 2.19s。`tst_mappingworkbench` 287.21s 通过，含空执行器立即失败和注入同步执行器的转面路径。

```
python tools/check_file_budget.py --strict
python tools/check_layering.py --strict
python tools/check_qgis_spread.py --strict
```

file-budget 超标 328，baseline 328。`previewdoc.cpp` 1269→1257，基线同步下调。层检查无违规。qgis-spread 169，baseline 169。

## 本分支写了 Fixes 的 issue

### #975

空任务服务不再在当前线程跑剖面解码、LAS 解析、金字塔或相栅格转面。立即返回「没有任务服务，已拒绝在当前线程执行」。`SyncTaskExecutor` 与生产执行器共用 `runTaskBody` / `queueTaskFinish`。只读、忙、取消、失败由 `verdictFor` 给出同一结构。测试注入同步执行器，不再依赖空服务的内联兜底。
