# 组装根纪律

`src/app` 是唯一组装根。业务服务、Workflow、Controller、Store 的创建与生命周期归 `AppContext` / `main()`；`src/ui` 只创建视图对象并发信号。

## 现状与棘轮

历史原因，`src/ui` 仍残留以 `new` 表达式构造的业务对象（主要是测试/小环境 fallback 与按需懒建）。`tools/check_composition_root.py` 以 `tools/composition-root-baseline.txt` 冻结这些残留（当前 10 处；数量以基线文件为准）：

- 新增 `new *Workflow|Service|Controller|Store` 在 `src/ui` 即红（含带命名空间限定的写法，如 `new seismic::SeismicTaskService`；`composition_root_selftest` 钉住这一形态）；
- 删除一处后必须同步下调基线（只减不增）；
- 新功能需要业务对象时，优先在 `AppContext` 创建并经 `setSharedServices` / `attach*` 注入。

闸门边界（2026-12-10 第二批扩闸）：数 `new` 表达式与 `std::make_unique` / `std::make_shared`；视图自有类豁免须同时满足「定义在 `src/ui`」与「在评审白名单内」（`WellCompositeStore`、`ConstraintDrawController` 等 6 个）；白名单之外的 `src/ui` 新定义业务类照计，仅前置声明在 `src/ui`、定义在别层的仍算；找不到定义的保守计违规。栈构造的临时对象不在闸内（`src/ui` 现有 7 处，同步即用即毁、无生命周期问题，属「视图直接调业务 API」的另一类收敛，另列）。

2026-12-10（#973 第二批）：`WellSectionStore` / 剖面用 `FaultSetStore` 迁为 `AppContext` 值成员，随 `projectOpened` 重绑、关闭会话复位，主窗改持非拥有指针不再自建；`WellTopsEditorWorkflow` 改经 workflow 层工厂 `WellTopsEditorWorkflow::create` 创建（对话框级会话对象所有权不变，构造表达式移出视图）。基线 22 → 17 条：5 处被点名的类本就定义在 src/ui（ConstraintDrawController 等），属视图自有类型，按新口径合法收缩。

2026-12-10（#973 第一批）：`SeismicTaskService` / `PetroPhysTaskService` 的窗口自建兜底已移除，两服务由 `AppContext` 持有并经 `setSharedServices` 注入；窗口未收到注入时不再自建：测井计算面板禁用，地震体装载与剖面提取入口不接线（剖面设置框此时提示「工区未找到可加载的地震体」，不单独区分原因）。

2026-12-12（#973 存储治理收口批）：`DataListPanel` 删除 `StorageGovernanceController` 本地兜底；生产链继续使用 `AppContext → PaleoMainWindow::setStorageGovernanceController → DataPage` 的既有注入。未注入的小环境不再隐式自建：存储治理扫描直接经 `statusMessage` 报告「服务未注入」，可回收清单里的物理删除入口按原因禁用（程序化请求同样只报失败）；软删恢复等不依赖该控制器的入口保持可用。基线 17 → 16 条。

2026-12-13（#973 批2/批3）：`SurfaceGriddingWorkflow` 与 `RegistrationWorkflow` 改由 `AppContext` 持有并在 `attachWorkflows` 前显式注入；主窗删除 objectName 寻址/懒构造，未注入时网格化、面运算与临时配准入口明确失败。基线 16 → 14 条。

2026-12-14（#973 批4）：`RealizationWorkflow` 改由 `AppContext` 持有并经 `setRealizationWorkflow` 显式注入；workflow 级 busy/error/产物上图接线集中在 setter，工程打开后仍重绑 catalog/projectDir。未注入时集合统计派生/差值入口明确失败，不再在约束页接线内隐式自建。基线 14 → 13 条。

2026-12-14（#973 批5）：`PreviewDocService` 三处视图侧副本/兜底拆除——主窗只取 `setSharedServices` 注入的组装根共享门面，`DataPreviewTabs` 删除 `setImportService` 自建路径（测试改为显式持有门面后 `setDocService`），`WellCorrelationPanel` 改经 `setDocService` 注入并按 A-W2 consumer 口径认领 LAS 回包；reset/析构只 release 本消费者请求键，不再对共享门面做全局 `resetProjectState()`。未注入时数据导入/预览与连井异步 LAS 入口明确失败。共享门面的任务执行器归组装点配置，视图侧兼容装配顺序时只补空缺、不覆盖/清空；catalog 打开失败与 projectOpened 恢复都会重算中央工程门。基线 13 → 10 条。

## 目标

1. 共享服务与工程级存储（PreviewDocService、SeismicTaskService、PetroPhysTaskService、WellSectionStore、FaultSetStore、PythonEnvService、TaskService 等）由 `AppContext` 单点持有；
2. 视图只接收窄接口或 `std::function` 回调；
3. 移除 `WellCompositePanel::setSelectionContextProvider` / `setFaciesWorkflowFactory` 等进程级静态注入；
4. 用 `tst_aiwiring` / 组装根测试覆盖“无主窗也能构建业务依赖图”。

任何把业务对象重新 `new` 回 `src/ui` 的改动，必须先说明为什么不能进组装根，并更新基线评审。
