# 组装根纪律

`src/app` 是唯一组装根。业务服务、Workflow、Controller、Store 的创建与生命周期归 `AppContext` / `main()`；`src/ui` 只创建视图对象并发信号。

## 现状与棘轮

历史原因，`src/ui` 曾残留以 `new` 表达式构造的业务对象（主要是测试/小环境 fallback 与按需懒建）。`tools/check_composition_root.py` 以 `tools/composition-root-baseline.txt` 冻结回升（当前 0 处；数量以基线文件为准）：

- 新增 `new *Workflow|Service|Controller|Store` 在 `src/ui` 即红（含带命名空间限定的写法，如 `new seismic::SeismicTaskService`；`composition_root_selftest` 钉住这一形态）；
- 删除一处后必须同步下调基线（只减不增）；
- 新功能需要业务对象时，优先在 `AppContext` 创建并经 `setSharedServices` / `attach*` / `IPaleoAppContext` 注入。

闸门边界（2026-12-10 第二批扩闸）：数 `new` 表达式与 `std::make_unique` / `std::make_shared`；视图自有类豁免须同时满足「定义在 `src/ui`」与「在评审白名单内」（`WellCompositeStore`、`ConstraintDrawController` 等 6 个）；白名单之外的 `src/ui` 新定义业务类照计，仅前置声明在 `src/ui`、定义在别层的仍算；找不到定义的保守计违规。栈构造的临时对象不在闸内（`src/ui` 现有 7 处，同步即用即毁、无生命周期问题，属「视图直接调业务 API」的另一类收敛，另列）。

2026-12-10（#973 第二批）：`WellSectionStore` / 剖面用 `FaultSetStore` 迁为 `AppContext` 值成员，随 `projectOpened` 重绑、关闭会话复位，主窗改持非拥有指针不再自建；`WellTopsEditorWorkflow` 改经 workflow 层工厂 `WellTopsEditorWorkflow::create` 创建（对话框级会话对象所有权不变，构造表达式移出视图）。基线 22 → 17 条：5 处被点名的类本就定义在 src/ui（ConstraintDrawController 等），属视图自有类型，按新口径合法收缩。

2026-12-10（#973 第一批）：`SeismicTaskService` / `PetroPhysTaskService` 的窗口自建兜底已移除，两服务由 `AppContext` 持有并经 `setSharedServices` 注入；窗口未收到注入时不再自建：测井计算面板禁用，地震体装载与剖面提取入口不接线（剖面设置框此时提示「工区未找到可加载的地震体」，不单独区分原因）。

2026-12-12（#973 存储治理收口批）：`DataListPanel` 删除 `StorageGovernanceController` 本地兜底；生产链继续使用 `AppContext → PaleoMainWindow::setStorageGovernanceController → DataPage` 的既有注入。未注入的小环境不再隐式自建：存储治理扫描直接经 `statusMessage` 报告「服务未注入」，可回收清单里的物理删除入口按原因禁用（程序化请求同样只报失败）；软删恢复等不依赖该控制器的入口保持可用。基线 17 → 16 条。

2026-12-13（#973 批2/批3）：`SurfaceGriddingWorkflow` 与 `RegistrationWorkflow` 改由 `AppContext` 持有并在 `attachWorkflows` 前显式注入；主窗删除 objectName 寻址/懒构造，未注入时网格化、面运算与临时配准入口明确失败。基线 16 → 14 条。

2026-12-14（#973 批4）：`RealizationWorkflow` 改由 `AppContext` 持有并经 `setRealizationWorkflow` 显式注入；workflow 级 busy/error/产物上图接线集中在 setter，工程打开后仍重绑 catalog/projectDir。未注入时集合统计派生/差值入口明确失败，不再在约束页接线内隐式自建。基线 14 → 13 条。

2026-12-16（#973 MAMCL 批）：`PythonEnvService` 与 `MamclTool` 改由 `AppContext` 持有，`main()` 在 `attachWorkflows` 前经 `setMamclTool` 显式注入；主窗删除预测页接线内的环境/编排隐式自建。未注入时 MAMCL 启动入口明确报告服务未注入，其余预测页接线不变。基线 13 → 12 条。

2026-12-18（#973 stratigraphy 批）：`StratigraphyWorkflow` 改由 `AppContext` 持有并在主窗构造时显式注入；主窗删除 dock 组装段隐式自建，工程打开/关闭重绑与分类结果联动不变。未注入的测试/小环境不再装配地层对比页，其余壳功能保持可用。基线 12 → 11 条。

2026-12-18（#973 project-open 批）：`FolderImportWorkflow` 与 `ProjectOpenWorkflow` 改由 `AppContext` 持有并在 `attachWorkflows` 前显式注入；主窗删除首次使用点懒构造，工程打开/新建、文件夹/原件包导入、AI 附件导入与 VDB 下载沿用同一实例。未注入时打开/导入入口明确失败，不再隐式自建。基线 11 → 9 条。

2026-12-18（#973 datagraph 批）：`DataGraphWorkflow` 改由 `AppContext` 持有，经主窗/DataPage 注入唯一资料图谱页；页面不再自建，查询/导出在未注入时明确失败。图谱 catalog、任务服务与展示口径仍在使用点按当前预览门面重绑。基线 9 → 8 条。

2026-12-18（#973 derivation 批）：`DerivationWorkflow` 改由 `AppContext` 持有，经主窗/DataPage 注入唯一实体面板；面板不再自建，血缘段在未注入时明确降级。catalog/taskSvc 仍随每次查询注入，工程切换语义不变。基线 8 → 7 条。

2026-12-18（#973 projectsetup 批）：新建/补充工程资料的 `ProjectSetupWorkflow` 仍按每次操作创建，但构造改由 `AppContext` 工厂统一装配工程服务、导入编排、图层导入服务与任务服务；主窗只注入工厂并承接完成/层位信号，未注入时入口明确失败。基线 7 → 6 条。

2026-12-18（#973 wellsection 批）：主连井剖面的 `WellSectionWorkflow` 仍是逐面板对象，但构造改由 `AppContext` 工厂统一装配共享任务/地震任务服务；逐次对象工厂实现拆入 `appcontext_factories.cpp`，主窗未注入工厂时连井剖面接线明确失败。fence 内逐节对象仍留下一批。基线 6 → 5 条。

2026-12-18（#973 wellsection-fence 批）：栅状图逐节 `WellSectionWorkflow` 同走主窗注入的组装根工厂；`WellSectionFenceWidget` 只经 `Params` 接收工厂，未注入时提示行明确降级。基线 5 → 4 条。

2026-12-18（#973 layerprofile 批）：`QgisLayerProfileService` 改为 `AppContext` 工程级共享服务并装配图层服务；主窗经 setter 非拥有注入，只接图层树模型与 profileApplied 刷新。基线 4 → 3 条。

2026-12-18（#973 datapreview 批）：`DataPreviewTabs` 删除 `setImportService` 视图内自建门面路径，只保留 `setDocService` 非拥有注入；测试/小环境改由夹具显式持有 `PreviewDocService` 后注入。基线 3 → 2 条。

2026-12-18（#973 correlation 批）：连井剖面异步 LAS 不再自建 `PreviewDocService`，改注入壳共享预览门面；请求按 consumer 与 correlation 前缀键隔离，工程复位/析构只释放本面板在途键。未注入时异步入口明确失败。基线 2 → 1 条。

2026-12-18（#973 shell-preview 批）：`PaleoMainWindow` 删除按 `importSvc` 兜底自建 `PreviewDocService` 的路径，只接受组装根/测试夹具共享实例；缺注入保持空并走消费点既有降级/显式失败。基线 1 → 0 条。

2026-12-18（#973 wellcomposite-wiring 批）：`WellCompositePanel` 删除进程级静态 selection/factory 注入；生产预览面板改由 `DataPreviewTabs` 的窄 configurator 回调按实例接线，未显式注入的对比预览明确保持未接入。进程级 provider 剩余 `WellCompositeDerivedSink` 留待下一批。
2026-12-19（#973 selector-wiring 批）：`main.cpp` 不再经 `findChild<SubIntervalSelectorBar>` 直查壳内视图；壳在装配 selector 时持有实例句柄并提供 `refreshSubIntervalProjectResults` 窄出口，分类结果刷新经信号直连该出口。壳内三处层位/工程重载同步改用实例句柄。

2026-12-19（#973 derivedsink 批）：`WellCompositeDerivedSink` 删除进程级 `defaultSink/setDefault/registerPanel` 单例与活跃面板注册表；壳持有一个实例，预览面板创建时经 configurator 链显式 `watchPanel`（幂等），对齐刷新只遍历本实例已接线面板。sink 装配提前到 `attachSections` 之前，剖面时深对齐 provider 接线不再因装配序静默缺席。`tst_ui` 新增壳内 XML 预览自动喂表集成回归。


2026-12-19（#973 appcontext 批）：工程切换验收下沉组装根层——`tst_appcontext_drain::projectSwitchingRebindsWithoutMainWindow` 直证无 PaleoMainWindow 时 A→B→A 工程切换下 catalog 同实例重开、路径换绑；`check_layering` 新增 `nonapp-app-include` 禁令，app/* 只许组装根/测试壳 include，服务定位器泄出由闸门机械防回升（现扫描面零违规）。

## 目标

1. 共享服务与工程级存储（PreviewDocService、SeismicTaskService、PetroPhysTaskService、WellSectionStore、FaultSetStore、PythonEnvService、TaskService 等）由 `AppContext` 单点持有；
2. 视图只接收窄接口或 `std::function` 回调；
3. 移除 `WellCompositePanel::setSelectionContextProvider` / `setFaciesWorkflowFactory` 等进程级静态注入；
4. 用 `tst_aiwiring` / 组装根测试覆盖“无主窗也能构建业务依赖图”。

任何把业务对象重新 `new` 回 `src/ui` 的改动，必须先说明为什么不能进组装根，并更新基线评审。
