# 组装根纪律

`src/app` 是唯一组装根。业务服务、Workflow、Controller、Store 的创建与生命周期归 `AppContext` / `main()`；`src/ui` 只创建视图对象并发信号。

## 现状与棘轮

历史原因，`src/ui` 仍有 22 处以 `new` 表达式构造的业务对象（主要是测试/小环境 fallback 与按需懒建）。`tools/check_composition_root.py` 以 `tools/composition-root-baseline.txt` 冻结这 22 处：

- 新增 `new *Workflow|Service|Controller|Store` 在 `src/ui` 即红（含带命名空间限定的写法，如 `new seismic::SeismicTaskService`；`composition_root_selftest` 钉住这一形态）；
- 删除一处后必须同步下调基线（只减不增）；
- 新功能需要业务对象时，优先在 `AppContext` 创建并经 `setSharedServices` / `attach*` 注入。

闸门边界：只数 `new` 表达式（含命名空间限定名；注释与字符串里的字样不算）。`std::make_unique` / `std::make_shared` 与栈构造不在闸内——`src/ui` 现有 11 处（`make_unique` 4 处、栈构造 7 处），扩闸前要先定这些存量是登记初冻还是先迁出。

2026-12-10（#973 第一批）：`SeismicTaskService` / `PetroPhysTaskService` 的窗口自建兜底已移除，两服务由 `AppContext` 持有并经 `setSharedServices` 注入；窗口未收到注入时不再自建：测井计算面板禁用，地震体装载与剖面提取入口不接线（剖面设置框此时提示「工区未找到可加载的地震体」，不单独区分原因）。

## 目标

1. 共享服务（PreviewDocService、SeismicTaskService、PetroPhysTaskService、PythonEnvService、TaskService 等）由 `AppContext` 单点持有；
2. 视图只接收窄接口或 `std::function` 回调；
3. 移除 `WellCompositePanel::setSelectionContextProvider` / `setFaciesWorkflowFactory` 等进程级静态注入；
4. 用 `tst_aiwiring` / 组装根测试覆盖“无主窗也能构建业务依赖图”。

任何把业务对象重新 `new` 回 `src/ui` 的改动，必须先说明为什么不能进组装根，并更新基线评审。
