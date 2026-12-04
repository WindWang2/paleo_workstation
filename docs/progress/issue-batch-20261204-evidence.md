# issue 批次 2026-12-04（#1004 单因素证据）

分支 `codex/issues-evidence-1004`。基线 `38219088`。本地验收，不看托管 CI。

构建目录 `C:\b\paleo-ev`。CMake 3.29（`C:\Qt\Tools\CMake_64\bin\cmake.exe`），Ninja，`-j2`，`QGIS_PREFIX=C:/Users/wangj.KEVIN/projects/paleo_workstation/vendor/osgeo4w`，`PALEO_PYTHON3=C:/ProgramData/anaconda3/python.exe`。

## 行为

有效单元下，`publishMappingEvidence` 在主绑定确认后把 `extra.evidence_ref` 写成 `catalog.<versionId>`。版本带 `qc_path` 时另登记 `catalog.<versionId>/qc`，并写 `extra.qc_evidence_ref`。没有 QC 旁路时不另建绑定。

注入的 Data Service 故障发生在投影之前：已提交版本和 `evidence_pending` 留在盘上，不回滚。井点提取不发 `wellFactorsExtracted` 并返回失败。`declareFactorResult` 在证据未确认时不发 `factorGenerated`、不抬发布代次，作业成功布尔为假。`retryPendingEvidence` 仍是一次投影加逐版本核验，不新建版本、不重复绑定。

`runConstraintIDW` 在证据未确认时同样不发 `factorDone` 并返回失败。替换同长度的注释，`constraintworkflow.cpp` 仍是 2007 行，冻结值不动。重编后 `tst_p3_factor_evidence` 7.41s 通过。

## 命令与结果

```
cmake -S . -B C:\b\paleo-ev -G Ninja -DCMAKE_BUILD_TYPE=Release -DQGIS_PREFIX=C:/Users/wangj.KEVIN/projects/paleo_workstation/vendor/osgeo4w -DPALEO_PYTHON3=C:/ProgramData/anaconda3/python.exe
cmake --build C:\b\paleo-ev --target tst_p3_factor_evidence -j 2
```

首次编译在 `QObject::setProperty` 需要 `const char *` 处失败。改成字符串字面量后同一目标重编，退出码 0。

PATH 前置 `vendor\osgeo4w\bin`、`apps\Qt6\bin`、`apps\qgis\bin`，`QT_QPA_PLATFORM=offscreen`：

```
ctest --test-dir C:\b\paleo-ev -R "^tst_p3_factor_evidence$" -j1 --output-on-failure
```

`tst_p3_factor_evidence` 7.01s 通过。未改 `tst_factorworkflow.cpp`。

```
python tools/check_file_budget.py --strict
python tools/check_layering.py --strict
```

两道闸退出码 0。file-budget：超标 328，baseline 328，新增 0，回升 0，可收紧 0。冻结下调（仍超标）：`constraintfactorjobs_factor.cpp` file 1587→1586；`constraintwellfactors.cpp` file 1412→1411、`extractWellFactorsImpl` 239→238。`generateFactor` 294 与 `generateStructuralFactor` 403 未改。
