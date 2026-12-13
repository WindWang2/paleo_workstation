# issue #976 批3：地震属性任务内并行并入统一池预算（2026-12-13）

- 分支：`codex/issue-976-batch3`
- 基底：rebase 后 `origin/master` = `2149b772`（#1249）
- 关联：#976（异步编排与并发债务收敛）；批 1 为任务服务守卫/会话归属，批 2 为 constraint 长任务取消直查。

## 本批交付边界

本批只收敛同一模式的地震属性任务内嵌套列分片：原来在外层 `PaleoTaskService` 工作线程里裸建 `std::thread`，会让一个外层业务任务额外占 3 个不受池预算约束的线程。交付要点：

1. 新增共享原语 `src/services/parallelfor.h`（`paleo::tasks::parallelFor`）：
   - 只做静态连续范围分区，范围 `[0,count)` 恰好覆盖一次；
   - 用 `QThreadPool::tryStart` 机会性借用调用方同一个池的空位；
   - 借不到就在当前调用线程本地执行，绝不 `pool->start()` 后同步等待，因此外层任务占满池时不会自死锁；
   - 用 `WorkerExceptionSink` 汇集 lane 异常，等待已借 lane 退出后把首个异常重抛给外层任务；
   - 明确不拥有 `PaleoTask` 取消语义，需要协作取消的计算必须在细粒度循环内自查任务取消位。
2. 迁移三处地震属性生产路径：
   - `startTimeSliceAttribute` 的逐道族扫描；
   - `startAttributeVolume` 的逐 inline 写出扫描；
   - `startAttributeSlice`。
   三处都改为 `parallelFor(workerPool, <剖面列数>, 4, ...)`，不再创建侧线程，也不再保留每处一份的 join guard / 异常转运脚手架。
3. 保留并补齐取消边界：`startAttributeSlice` 原有逐列取消检查保留；两个扫描路径的分片列循环也统一逐列检查 `task->cancelRequested()`。取消粒度是“一道计算之间”，不能中断单道 FFT/滤波等最长原子计算，这一点写入原语契约。
4. 验证暴露的两个并发实患一并收口：
   - `parallelFor` 初版在 lane 计数解锁后再 `notify_one()`，等待方可先观察到计数完成并析构条件变量，竞争窗内构成 use-after-free；现已把 notify 收进最后一次同步状态访问的锁内，并在代码注释钉住该生命周期约束；
   - 并发同 key 扫描压测稳定复现 Windows `MoveFileEx` 双替换相撞返回 `ERROR_ACCESS_DENIED`（不是 sharing/lock violation），`paleoReplaceFile` 的有界重试现在覆盖这一瞬时错误。持久 ACL/只读拒绝仍在 5×5ms 后如实失败，不改变成功/失败语义。
5. 修正 issue 评论点名的 `PaleoTaskService` 池注释漂移：初始上限是 `[4,8]`、可调 `[1,8]`，不是旧注释的固定 `≤4`；只改注释，不改池配置。

## 显式未做事项

- 不迁移 `src/workflow/inversionworkflow*`：它还有显式线程数请求、行/道失败归并和进度协议，属于后续单独批次。
- 不动 `src/algorithms` / vendored 算法内部线程；不整合 QtConcurrent / track 面；不动 ui 手工 async 链。
- 不迁移地图/目录/io 回避区，也不碰 payload merge 会话债务；`paleoReplaceFile` 只补并发替换的瞬时错误重试，不重写原子写/事务协议。
- 不补地震 session-guard 回归测试；issue 评论中该项仍属后续小债务。
- 不改变 `SeismicTaskService::startBounded` 的外层地震任务并发闸，也不改工作池大小或优先级。

## 关键设计说明

`parallelFor` 的“并行”是 opportunistic，而不是固定线程数承诺：忙池时调用线程仍确定地完成全部范围，只是并行度下降。这牺牲了局部峰值吞吐，换取统一预算和免死锁。三处调用都传 `maxWorkers=4`，沿用旧裸线程 `≤4` 分片宽度且不放大单任务并发；调用线程本身若是池 worker（任务内嵌套并行的目标场景），总计算参与者仍受同一个池上限约束。池外直接调用时，调用线程当然是预算外参与者，头文件注释已明确。

范围分区不是按“线程号”预绑定。lane 通过原子游标消费分区，因此回调拿到的 `part` 是分区号；同一 lane 可顺序执行多个分区。调用方捕获的可变状态仍需自行同步，本次生产迁移只写各自独占列段，统计仍在主线程汇总。

取消不是原语所有者的原因很直接：`parallelFor` 不认识 `PaleoTask`。若以后把 inversion 一类带自定义 `cancelled()` 回调的计算迁过来，也不能假定取消位形状相同。因此本批把取消检查放在生产计算的列循环里，而不是把任务类型耦合进通用原语。

## 文件预算收敛

本批没有抬高冻结值，只随真实行数下降收缩基线：

| 条目 | 批前 | 批后 |
|------|------|------|
| `seismictaskservice_attr.cpp:file` | 1210 | 1165 |
| `fn:startAttributeVolume` | 496 | 474 |
| `fn:startTimeSliceAttribute` | 460 | 438 |
| `seismictaskservice_slice.cpp:file` | 1104 | 1077 |
| `fn:startAttributeSlice` | 411 | 384 |

`layering-baseline.txt`、`qgs-audit-baseline.txt`、`qgis-spread-baseline.txt`、`transitive-baseline.txt` 均未变化。

## 本地验证

> 以下命令均在 `git fetch && git rebase origin/master` 后的工作树运行（rebase 目标
> `2149b772`，#1249）；后续未再改源码/测试，仅补本 ledger 与提交/PR 文本。

- 构建：Windows MSVC/Ninja，vendored OSGeo4W/QGIS 依赖，`--parallel 4`：
  `cmake --build build --target paleo_services tst_seismicattrscan tst_seismicattrsvc tst_seismicattrperf tst_taskservice tst_metadata_atomicfile --parallel 4`
  exit 0（reconfigure 后 298/298；`paleo_services.lib`、五个地震/任务/atomicfile 测试 exe 均重链，
  master #1249 的 io 拆分也使 `paleo_store` / `paleo_io` / `paleo_qgis` / `paleo_workflow` 等依赖面一并重编或重链）。
- 注册测试清单：`python tools/check_test_manifest.py --build build` exit 0
  （registered 794 ≥ floor 690，perf 35）。
- 聚焦测试（Qt offscreen，Windows ctest 串行；本地注入 vendored OSGeo4W/QGIS/Qt PATH 与 GDAL/PROJ 数据路径）：
  `ctest --test-dir build --output-on-failure --no-tests=error -R '^(tst_seismicattrscan|tst_taskservice|tst_seismicattrsvc|tst_seismicattrperf|tst_metadata_atomicfile)$'`
  → 5/5 通过（`tst_seismicattrscan` 3.35s、`tst_taskservice` 2.67s、
  `tst_seismicattrsvc` 1.46s、`tst_seismicattrperf` 1.35s、
  `tst_metadata_atomicfile` 1.27s；总计 10.28s）。
- 并发重复验证：
  - `tst_seismicattrscan` 连续 30/30 通过（0 失败；覆盖同 key 并发缓存发布与 Windows 原子替换重试面）；
  - `tst_taskservice` 连续 30/30 通过（0 失败；覆盖饱和池本地退化、恰好一次分区、借调 lane 异常转运与完成通知生命周期）。
- 静态核验：`grep -RInE 'std::thread|#include <thread>' src/services/seismictaskservice_attr.cpp src/services/seismictaskservice_slice.cpp`
  无命中；`src/workflow/inversionworkflow*` 仍有既有裸线程栈，按本批边界保留。
- 源码闸门（同一 rebase 后工作树，均 exit 0）：
  - `python tools/check_file_budget.py --strict`：323 项，超限 0，可收缩 0。
  - `python tools/check_module_sources.py --check`：40 模块 / 5 可执行目标，模块源 1375、可执行源 8、直接链接项 211；清单一致、`src/**/*.cpp` 全覆盖、无跨模块重复。
  - `python tools/check_layering.py --strict`：无层违规；paleo-data include 92/92，新增/可收缩 0。
  - `python tools/check_layering.py --qgs-audit --strict`：131/131，新增/可收缩 0。
  - `python tools/check_layering.py --link-audit`：通过。
  - `python tools/check_layering.py --transitive --strict --qgis-include C:/Users/wangj.KEVIN/projects/paleo_workstation/vendor/osgeo4w/apps/qgis/include`：
    功能层 QtWidgets 黄牌 0；视图层记录边 4；`heavy_edges` 45、受染 TU 36。
  - `python tools/check_qgis_spread.py --strict`：168/168（workflow 48 + ui 97 + 其他 23），新增/可收缩 0。
  - `python tools/check_ts_stale.py`：0 个 tr 字面量缺失（28 个自由 tr 仅 note）。
  - `python tools/sync_en_ts_skeleton.py --check`：zh/en 13077/13077，missing/extra 0。
  - `python tools/check_l10n.py`：PASS（unfinished/empty 0，占位符不匹配 0）。
  - `python tools/check_docs_drift.py`：通过（补入本 ledger 后亦复跑通过）。
  - `python tools/check_ui_target_sources.py --seismic-enforce`：相对 merge-base 新增/改挂 ui 源 0，seismic 源 55/55 归 `paleo_ui_seismic`。
  - `python tools/check_test_link_policy.py --level error`：逻辑测试 711 个，相对 merge-base 新增测试 0，无新增重链。
  - `git diff --check origin/master...HEAD`：通过。

已知不覆盖：未跑全量 ctest；构建验证按前两批口径覆盖受影响 target 及其依赖闭包，并非 all target 全量构建；master 既有红（`tst_commandshell::englishCatalogCoversEveryCommand`、四个 `tst_datapreview` 子项、`tst_mappingworkbench::newMapStartsContinuousPainting(sidebar-preserves-existing-view)`）不由本批处理。按仓库纪律未等待/查询托管 CI。

## 遗留风险与后续批次

- 本原语只限制机会性借用，不提供公平调度或保底加速；调用方不得把吞吐模型建立在必定借满 lane 上。
- 任一分区/借调异常会终止外层任务，但已经启动的其他 lane 会执行到当前 `fn` 调用返回；这不是强制线程取消。
- 取消响应仍受单道计算耗时约束；若要更细，需要算法内部协作点，超出本批并发预算收敛范围。
- inversion 迁移时应复用 `part` 分区号做 lane-local 统计，而不是把它误当线程号；这是本原语为后续批次预留的用途。
