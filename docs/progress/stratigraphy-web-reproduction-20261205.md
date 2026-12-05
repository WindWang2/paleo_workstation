# 地层对比 Web 算法复现实施记录（2026-12-05）

## 状态

W0–W7 的 C++ 主链已按 TDD 落地，并通过冻结 Web 输入的工程对拍。生产运行时不需要 Python；Python 只用于生成黄金输入和对照结果。

当前完成的是**工程等价性验收**。方案 §0.2 的地质精度验收仍待项目作者补充验收人和界面容差 X，正式桌面验收也未由地质师签署；因此新入口保持显式可用，不替换现有默认引擎。

## 冻结输入

- Web 参考根目录：`C:\Users\wangj.KEVIN\projects\独立Web项目_20261004`
- 源码清单：`tools/reference/stratigraphy-web/reference_manifest.json`
- 28 井工作区登记表 SHA-256：`b9c639ff1c9bfe194e8439f4905402400e8fdd3495047beecc5601bbce011cb2`
- 生成的 C++ 验收输入 SHA-256：`e909f93aae47f5800e680ef1d001ae606ba704e13b4fa203eb8c2b3d0714dec6`
- 黄金环境：Python 3.13.9、NumPy 2.4.4、SciPy 1.16.3；BLAS/OpenMP 单线程，Windows 下 `PYTHONUTF8=1`。

真实 CSV、人工分层和成果文件未入库。仓库只保留合成黄金、生成工具、输入/结果摘要哈希和本记录。

## 已交付范围

- 共享数值核：重采样、稳健标准化、Gaussian/percentile filter、找峰、PCHIP、DTW、NW、PACE/Fischer 区间方向。
- 聚类：`hybrid/manual/gr/pace` 四种依据、平均链接、silhouette/ARI、GEOS 空间分区。
- 层序：默认 `internal_sequence` 候选组、全局 warp、半马尔可夫 beam、右删失、置信度、保守投影和诊断。
- 连井：FeatureBank、NW 区间匹配、确定性空间 MST、不交叉路由和冲突报告。
- 持久化与工作流：Data_service 解释修订 CAS、扩展结果 SHA-256、任务取消、切工程代次失效、重复运行和恢复查询。
- UI：Web 聚类/层序/连井入口、分组人工修订、置信度列、候选证据、6 m 吸附与 Alt 自由放置、连井冲突复核对话框。
- 旧引擎和既有井道图、连井剖面、版本与撤销链路保持可用；新路径只在显式入口运行。

## 实际验证

### Python 与黄金

```bash
PYTHONUTF8=1 PYTHONWARNINGS=ignore \
python -m unittest tests.test_lobe_partition tests.test_internal_sequence_correlator tests.test_correlation_routing
```

结果：30 个 Web 聚焦测试通过。

```bash
PYTHONUTF8=1 PYTHONWARNINGS=ignore OPENBLAS_NUM_THREADS=1 OMP_NUM_THREADS=1 MKL_NUM_THREADS=1 \
python tools/reference/stratigraphy-web/generate_golden.py \
  --reference "C:/Users/wangj.KEVIN/projects/独立Web项目_20261004" \
  --out tests/fixtures/stratigraphy-web/numeric_golden.json \
  --manifest tools/reference/stratigraphy-web/reference_manifest.json --check
```

结果：13 个合成黄金用例逐字节一致。

### C++ 测试

```bash
cmake --build build -j8 --target \
  tst_stratigraphy_web_numeric tst_stratigraphy_web_cluster \
  tst_stratigraphy_web_spatial tst_stratigraphy_web_sequence \
  tst_stratigraphy_web_crosswell tst_stratigraphy_web_store \
  tst_stratigraphy_web_adapter tst_stratigraphy_web_workflow \
  tst_stratigraphy_web_real tst_stratigraphy_editing tst_wellcomposite_depth

TMP="$PWD/build" TEMP="$PWD/build" TMPDIR="$PWD/build" \
PATH="$PWD/vendor/osgeo4w/bin:$PWD/vendor/osgeo4w/apps/Qt6/bin:$PWD/vendor/osgeo4w/apps/qgis/bin:$PATH" \
QT_QPA_PLATFORM=offscreen \
"C:/Qt/Tools/CMake_64/bin/ctest.exe" --test-dir build \
  -R '^(tst_stratigraphy_web_(numeric|cluster|spatial|sequence|crosswell|store|adapter|workflow|real)|tst_stratigraphy_editing|tst_wellcomposite_depth)$' \
  --output-on-failure
```

结果：11 个受影响 CTest 全部通过。真实资料测试覆盖 28 口井、28 个层序用例和 27 个相邻井对；聚类距离/标签、层序界面/序列 ID/置信度/路径分数、连井匹配和路由集合均与 Web 黄金一致。

### 28 井性能基线

`build/stratigraphy-real/report.json`：

| 指标 | 实测 |
|---|---:|
| 聚类 | 0.091 s |
| 层序（28 井） | 6.593 s |
| 连井与路由（27 井对） | 0.031 s |
| 总耗时 | 6.716 s |
| 峰值工作集 | 42,766,336 bytes（约 40.8 MiB） |
| 接受路由 | 204 |
| 路由冲突 | 0 |

这是当前 Windows 开发机上的单次基线，不是跨平台硬预算；后续回归应比较同一输入和同一构建配置下的变化。

### 源码闸门

本批执行：

```bash
. ./build-env.local.sh && cmake --build build -j8
python tools/check_layering.py --strict
python tools/check_layering.py --transitive --strict \
  --qgis-include "$PWD/vendor/osgeo4w/apps/qgis/include"
python tools/check_file_budget.py --strict
python tools/check_qgis_spread.py --strict
python tools/check_test_manifest.py --build build
python tools/check_ui_tokens.py --strict
python tools/check_ui_invariants.py
python tools/check_ui_size.py
python tools/check_i18n.py
python tools/check_qgis_versions.py
python tools/check_qskip_reasons.py --strict
python tools/check_ts_stale.py
python tools/check_l10n.py
python tools/sync_en_ts_skeleton.py --check
python tools/ci_triage_reds.py --validate
python tools/check_docs_drift.py
git diff --check
```

最终结果：

- 全量构建完成；11 个受影响 CTest 全部通过，真实资料测试未跳过。
- `layering`、`layering --transitive`、`file_budget`、`qgis_spread`、`ui_tokens`、
  `ui_invariants`、`ui_size`、`test_manifest`、`i18n`、`qgis_versions`、
  `qskip_reasons`、`ts_stale`、`l10n`、英文骨架同步、known-reds 结构校验和
  `docs_drift` 均通过；`git diff --check` 无错误。
- `test_manifest` 实测 `registered=767 >= floor 690`；`ts_stale` 缺失文案数 0；
  层传递重头出闸维持 `47` 条边、`40` 个受染 TU，未上调基线。
- 全量 CTest 首轮：非 core 656/691 通过、35 项失败；core 40/41 通过，
  `tst_shell_chrome` 段错误。失败项集中在既有 Pi/地图/导入/UI 测试；补齐本机
  GDAL/PROJ 数据路径后复跑失败集，`qskip_reasons`、`qskip_reasons_strict`、
  `check_ts_stale` 和 `tst_seismicattrscan` 已转绿。其余 31 项仍失败，其中包括
  `paleo_dev_ps1_selftest`/`paleo_dev_ps1_windows_compat` 的 OSGeo4W Python
  标准库定位问题、`tst_segy` 的 Windows 截断时序、既有 Pi 工具预算/路由失败和
  既有 UI 段错误；这些不在本批算法范围内，需独立排查，不能把本轮 11 项聚焦通过
  写成全仓全绿。
- `generate_real_golden.py` 的 provenance 路径变量遮蔽已修复；重新生成后
  `reference` 为参考根目录，输入 SHA-256 仍为
  `e909f93aae47f5800e680ef1d001ae606ba704e13b4fa203eb8c2b3d0714dec6`。

## 发布与回滚

- 新算法结果带 `stratigraphy-web/v1`、方法名、输入指纹和诊断；旧解释修订仍由原读取路径打开。
- 默认入口仍指向现有引擎，Web 复现入口显式选择；回滚不需要迁移数据，只需停止使用新入口。
- 新字段不写入 `viewStateJson`；扩展结果存独立表并按解释 ID + revision 查询。
- C++ 生产算法和测试不调用 Python；黄金生成器是独立开发工具。

## 未覆盖与递延

- `canonical_events`、landmark/texture/cycle-consistency 实验分支、多参考融合未移植，入口保持 unsupported。
- Web“局部自动修复”、井道候选刻度/悬浮卡片/拖动浮层未实现。
- 28 井测试证明 C++ 与冻结 Web 工程输出一致，不等于已经通过地质精度上线条件；人工真值指标、现有引擎三方对比和地质师桌面验收仍待补。
- 新引擎 Agent 工具声明、第一代引擎退役时间表、存量 `uniformTemplatePlan` 迁出仍为递延项。
- 全量 CTest 仍有 31 个非本批失败和 1 个 core 段错误；W7 的算法对拍、性能基线和
  源码闸门已收口，但“全仓 CTest 全绿”尚未达成，不能据本轮结果宣称整体验收完成。
- 本次未提交 Git、未创建 PR；工作区原有未跟踪文件未纳入本实现。
