# BatchQueue / BatchJobPanel 状态

> **更新（2026-12-20，C4-3）：** 二者对象库现已编入共享库（`paleo_batchqueue_obj` → `paleo_domain_workflow`，`paleo_batchjobpanel_obj` → `paleo_domain_ui_wells`，见 `cmake/paleo-domain-shared.cmake`），但仍**未接入生产功能入口**：

- 没有生产 executor 注入、用户入口或端到端运行路径。
- 契约测试仍通过 `paleo_batchqueue` / `paleo_batchjobpanel` 接口目标链接。

因此不能把“队列单元测试通过”当作“批处理功能可从成品应用使用”。接入生产前必须：

1. 在 `src/app` 组装根注入真实 executor；
2. 提供进度、取消、失败恢复入口；
3. 补一条从成品应用触发真实批任务的端到端测试。
