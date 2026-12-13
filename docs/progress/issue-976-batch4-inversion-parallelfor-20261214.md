# issue #976 批4：反演任务内并行并入统一池预算（2026-12-14）

- 分支：`codex/issue-976-batch4`
- 基底：rebase 后 `origin/master` = `cb46c58f`（#1260）
- 关联：#976（异步编排与并发债务收敛）；批 3 已交付共享原语 `paleo::tasks::parallelFor` 与地震属性路径迁移。

## 本批交付边界

本批只收敛反演编排里的任务内嵌套裸线程：旧实现在外层 `PaleoTaskService` worker 内再建 `std::thread` 侧线程，池外线程不受统一预算约束。交付要点：

1. `src/services/parallelfor.h` 增补 `paleo::tasks::currentWorkerPool()` 与 `CurrentWorkerPoolScope`；`PaleoTaskService::TaskRunner` 在 worker 入口用 RAII 标记本任务所属池，退出 runner 后恢复旧值。workflow 三段式拿不到 service 指针时，可由线程上下文发现同一个服务池。
2. `InversionWorkflow::computeInversionJob` 增加尾随可选 `QThreadPool *workerPool`：显式参数优先，其次 `currentWorkerPool()`，再为空则按 `parallelFor` 契约在调用线程本地执行。生产 UI 调用点不改——它经 `SeismicTaskService::startBounded` 进入同一个 `PaleoTaskService` worker，自动继承池上下文。
3. legacy SEG-Y 路径（`inversionworkflow.cpp`）删除手写线程池、join guard 与 `WorkerExceptionSink` 脚手架，改为 `parallelFor(parallelPool, total, maxWorkers, invertRange)`。进度、逐道协作取消、失败计数与临时文件发布/回收协议不变；`part` 明确是固定分区号而不是线程号，lane-local 统计仍按分区归并。
4. DataService/native streaming 路径（`inversionnativestream.cpp`）把原来的 crossline 原子游标动态 stealing 改为 `parallelFor` 的静态连续 xl 分区。`output/stats/success/failures` 仍按 xl 独占槽写，主线程仍按 xl 顺序归并与 append；分组方式只影响调度，不改变数据所有权。
5. `maxThreads` 语义重述为“分区/借调 lane 上限”，不再是固定 fanout 或加速承诺：池忙时借不到 lane，调用线程仍确定完成全部工作；池外/无池调用不再隐式创建侧线程。
6. 测试同步迁移：显式池调用点传入本地 `QThreadPool`；`tst_taskservice` 断言任务内 `currentWorkerPool() == service.workerPool()`；`tst_inversion_workflow` 新增 `serviceWorkerPoolIsUsedForInversionParallelism` 集成回归，在真实 `PaleoTaskService` worker 内不传显式池运行小型反演，证明回调至少落在两个同属服务池的线程上。

## 显式未做事项

- 不改 `src/ui/**` 生产调用点；本批有意通过 worker 线程上下文接池，避免把 UI 编排签名扩散到视图层。
- 不动 `src/io`、`src/algorithms`、`src/petrophys`、vendored 算法内部线程、QtConcurrent/track、JobRunner/payload merge 会话债务或手工 async 链。
- 不给 `parallelFor` 增加任务取消所有权，也不实现强制线程中断；反演仍以逐道/逐 xl 的协作点响应取消。
- 不追求恢复 native streaming 旧原子 stealing 的动态负载均衡；本批接受批 3 原语的静态连续分区契约。
- 不重排测试 target、不新增/修改 CMake target 归属，不新增测试链接边；不改工作池大小、优先级或地震外层任务并发闸。
- 不在本批跑真实工区反演：`PALEO_REAL_PROJECT_AREA/PALEO_SEISMIC_REAL_SGY` 未设，`tst_inversion_realarea` 按既有 env 门控跳过。

## 关键设计说明

线程预算证明链是：生产反演任务由 `startBounded` 投入 `PaleoTaskService` 池；TaskRunner 在执行任务闭包前把该池写入 thread-local；`computeInversionJob` 发现同一个池后，`parallelFor` 只对这个池 `tryStart`。调用线程本身已经是池 worker，借调 lane 也只能来自该池，因此不再出现“外层池 worker + 池外 std::thread”的预算外计算参与者。显式 `workerPool` 是给测试/诊断和少量直接调用方的逃生口，生产调用若显式传池也必须传同一个服务池。

无池语义有意收紧而不是保留旧行为：在池外直接调用时，旧代码会隐式开侧线程；现在默认本地串行，绝不创建不受任何池预算约束的线程。需要并行但又不处于服务 worker 的调用方必须显式提供一个自己拥有生命周期的池，并接受该池的预算含义。

legacy 路径的统计等价性按“分区”而不是“线程”定义。`parallelFor` 对同一 `(count,maxWorkers)` 生成分区形状是确定的，lane 可机会性变化但 `part` 编号和每个分区覆盖的道集不变；每个分区内部顺序累加，parallelFor 返回后按分区号顺序合并，因此重复运行保持确定。它不承诺与旧手工 chunk 边界逐比特相同（余数分配形状不同），但每道输出独立，均值统计只存在浮点归加分组层面的实现定义差异。

native streaming 路径的等价性更强：每条 xl 的输出、统计、success 与 failure 槽位本来就按 xl 隔离，旧动态 stealing 只决定谁先拿哪条 xl；改静态连续分区后，主线程仍按 xl 顺序归并和写流，结果不依赖 lane 分配。代价是极端非均匀单道耗时下的负载均衡弱于 stealing，这是本批为统一预算接受的语义折衷。

异常边界沿用旧口径：`parallelFor` 捕获 lane/借调异常并等已接受 lane 退出后在调用线程重抛；legacy 路径把首个 `std::exception` 转为“反演工作线程异常：%1”，native streaming 保持“反演工作线程异常，未发布”。这不是强制取消：已开始的 lane 会执行到当前 `fn` 调用返回，单道反演仍是取消/异常收敛的原子粒度。

新增集成测试有一个刻意设计的探针：3×3 小体太小，调用 lane 可能在借调 lane 被调度前吃完全部分区，造成假阴；因此首条 lane 在 compute 阶段（以 progress ≥ 0.1 武装，排除 SEG-Y 读取复用同一取消回调的阶段）短暂自旋让渡，最多 2000ms，看到第二条线程后放行。2s 超时只是防死锁逃逸，正确实现下借调 lane 应远早于此进入。

## 文件预算收敛

本批没有抬高冻结值，只随真实函数长度下降收缩基线：

| 条目 | 批前 | 批后 |
|------|------|------|
| `src/workflow/inversionworkflow.cpp:fn:computeInversionJob` | 253 | 228 |

`layering-baseline.txt`、`qgs-audit-baseline.txt`、`qgis-spread-baseline.txt`、`transitive-baseline.txt` 均未变化。

## 本地验证

> 以下命令均在 `git fetch && git rebase origin/master` 后的工作树运行（rebase 目标
> `cb46c58f`，#1260）；源码/测试验证完成后仅补本 ledger、提交文本与 PR 文本。

- 构建：Windows MSVC/Ninja，vendored OSGeo4W/QGIS 依赖，exit 0：
  `cmake --build build --target paleo_services tst_inversion_workflow tst_inversion_native tst_inversion_perf tst_inversion_realarea tst_taskservice tst_inversion_panel tst_projectparsers tst_projectcoordinates --parallel 2`
  （经 Qt CMake/Ninja 与 VsDevCmd 环境；reconfigure 后 76/76，`paleo_services`、`paleo_workflow`、受影响测试、生产 UI 调用点所在 `paleo_ui_seismic` 依赖面及 #1260 邻近 io 测试均完成编译/链接）。
  构建现场备注：前一次 rebase 后两个陈旧 `.obj` 未被 ninja 自动重编导致旧符号 LNK2019；删除 `seismicsectiondock_inversion.cpp.obj` 与 `datalist_batch.cpp.obj` 后重跑 target 通过。未改 CMake，原因仍视为本地增量构建风险而非本批源码失败。
- 注册测试清单：`python tools/check_test_manifest.py --build build` exit 0（registered 795 ≥ floor 690，perf 35）。
- 聚焦测试（Qt offscreen，Windows ctest 串行；本地注入 vendored OSGeo4W/QGIS/Qt PATH 与 GDAL/PROJ 数据路径）：
  `ctest --test-dir build --output-on-failure --no-tests=error -j1 -R '^(tst_taskservice|tst_inversion_native|tst_inversion_workflow|tst_inversion_perf|tst_inversion_realarea|tst_inversion_panel|tst_projectparsers|tst_projectcoordinates)$'`
  → 8/8 通过（`tst_projectparsers` 1.13s、`tst_taskservice` 2.29s、`tst_projectcoordinates` 9.38s、`tst_inversion_native` 8.82s、`tst_inversion_workflow` 1.80s、`tst_inversion_panel` 0.59s、`tst_inversion_perf` 52.57s、`tst_inversion_realarea` 0.64s；总计 77.39s）。其中 realarea 的实工区槽位因 env 未设按 QSKIP 跳过；`tst_inversion_perf` 的既有 ≥1.5× 并行加速门槛通过。
- 并发重复验证：`tst_inversion_workflow` + `tst_taskservice` 连续 30/30 轮通过（每轮两个测试均绿；覆盖服务池上下文集成探针、恰好一次分区、饱和/借调退化和任务服务取消面）。
- 静态核验：`grep -RInE 'std::thread|#include <thread>|WorkerExceptionSink|QScopeGuard' src/workflow/inversionworkflow.cpp src/workflow/inversionnativestream.cpp src/workflow/inversionworkflow.h src/workflow/inversionnative.h` 无命中。
- 源码闸门（同一 rebase 后工作树，均 exit 0）：
  - `python tools/check_file_budget.py --strict`：超标 322 项（file 51 / fn 160 / long 111），baseline 322，新增 0，回升 0，可收紧 0，可收缩 0。
  - `python tools/check_module_sources.py --check`：40 模块 / 5 可执行目标，模块源 1380、可执行源 8、直接链接项 211；清单一致、`src/**/*.cpp` 全覆盖、无跨模块重复。
  - `python tools/check_layering.py --strict`：无层违规；paleo-data include 92/92，新增/可收缩 0。
  - `python tools/check_layering.py --qgs-audit --strict`：131/131，新增/可收缩 0。
  - `python tools/check_layering.py --link-audit`：通过。
  - `python tools/check_layering.py --transitive --strict --qgis-include C:/Users/wangj.KEVIN/projects/paleo_workstation/vendor/osgeo4w/apps/qgis/include`：功能层 QtWidgets 黄牌 0；视图层记录边 4；`heavy_edges` 45、受染 TU 36。
  - `python tools/check_qgis_spread.py --strict`：168/168（workflow 48 + ui 97 + 其他 23），新增/可收缩 0。
  - `python tools/check_ts_stale.py`：0 个 tr 字面量缺失（28 个自由 tr 仅 note）。
  - `python tools/sync_en_ts_skeleton.py --check`：zh/en 13101/13101，missing/extra 0。
  - `python tools/check_l10n.py`：PASS（unfinished/empty 0，占位符不匹配 0）。
  - `python tools/check_docs_drift.py`：通过（补入本 ledger 后亦复跑通过）。
  - `python tools/check_ui_target_sources.py --seismic-enforce`：相对 merge-base 新增/改挂 ui 源 0，seismic 源 55/55 归 `paleo_ui_seismic`。
  - `python tools/check_test_link_policy.py --level error`：逻辑测试 712 个，相对 merge-base 新增测试 0，无新增重链。
  - `git diff --check origin/master...HEAD` 与工作树 `git diff --check`：通过。

已知不覆盖：未跑全量 ctest；构建验证覆盖受影响 target 及其依赖闭包，并非 all target 全量构建；真实工区 perf/正确性因 env 未设未覆盖；master 既有红（`tst_commandshell`、`tst_datapreview` 若干子项、`tst_mappingworkbench::newMapStartsContinuousPainting(sidebar-preserves-existing-view)`、`tst_welllog_multiformat::timeBasisWithoutTdTableLabeledLinear` 等）不由本批处理。按仓库纪律未等待/查询托管 CI。

## 遗留风险与后续批次

- `parallelFor` 是 opportunistic borrowing：池饱和时反演并行度可降到调用线程本地执行。`maxThreads` 不再保证吞吐，只限制最大分区/借调 lane 数；性能容量需要后续由统一调度/预算策略解决。
- native streaming 放弃动态 stealing 后，极端非均匀 xl 成本下可能出现尾部分区不均衡；当前 ≤4 lane 且单道成本近似均匀，本批接受该折衷。
- 取消响应仍受单道反演原子计算耗时约束；更细取消需要算法内部协作点，超出本批范围。
- `currentWorkerPool()` 只覆盖经 `PaleoTaskService::TaskRunner` 入池的生产任务。手工 `QThreadPool`/测试直接调用若需要并行，必须显式传池；误传非发起任务所属池是调用方责任，头文件已声明。
- inversion 的会话守卫回归测试、QtConcurrent/track 统一、JobRunner/payload merge 债务和其他生产入口收敛仍是 #976 后续批次，不因本批关闭。
