# 组装根纪律

`src/app` 是唯一组装根。业务服务、Workflow、Controller、Store 的创建与生命周期归 `AppContext` / `main()`；`src/ui` 只创建视图对象并发信号。

## 现状与棘轮

历史原因，`src/ui` 仍有 22 处业务对象构造（主要是测试/小环境 fallback 与按需懒建）。`tools/check_composition_root.py` 以 `tools/composition-root-baseline.txt` 冻结这 22 处：

- 新增 `new *Workflow|Service|Controller|Store` 在 `src/ui` 即红；
- 删除一处后必须同步下调基线（只减不增）；
- 新功能需要业务对象时，优先在 `AppContext` 创建并经 `setSharedPreviewServices` / `attach*` 注入。

## 目标

1. 共享服务（PreviewDocService、SeismicTaskService、PythonEnvService、TaskService 等）由 `AppContext` 单点持有；
2. 视图只接收窄接口或 `std::function` 回调；
3. 移除 `WellCompositePanel::setSelectionContextProvider` / `setFaciesWorkflowFactory` 等进程级静态注入；
4. 用 `tst_aiwiring` / 组装根测试覆盖“无主窗也能构建业务依赖图”。

任何把业务对象重新 `new` 回 `src/ui` 的改动，必须先说明为什么不能进组装根，并更新基线评审。
