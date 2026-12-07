# BatchQueue / BatchJobPanel 状态

`BatchQueue` 与 `BatchJobPanel` 是实验性批处理组件，当前**不是生产功能**：

- 不编入 `paleo_workflow`、`paleo_ui` 或 `paleo` 应用目标。
- 仅通过 `paleo_batchqueue` / `paleo_batchjobpanel` 静态库供契约测试链接。
- 没有生产 executor 注入、用户入口或端到端运行路径。

因此不能把“队列单元测试通过”当作“批处理功能可从成品应用使用”。接入生产前必须：

1. 在 `src/app` 组装根注入真实 executor；
2. 提供进度、取消、失败恢复入口；
3. 补一条从成品应用触发真实批任务的端到端测试；
4. 再把静态库并入生产目标。
