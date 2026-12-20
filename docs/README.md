# 项目文档

当前架构以 [PALEO_QGIS_PLAN.md](PALEO_QGIS_PLAN.md) 为准，未完成事项集中在
[TODOS.md](../TODOS.md)。`progress/`、`phase0/`、`evidence/` 与
[ledger-archive/](ledger-archive/README.md) 保存对应日期和提交的交付证据，不能用旧测试数或当时的缺口推断当前状态。

## 开发与维护

- [构建、依赖与 worktree](../BUILDING.md)
- [许可与第三方组件分发合规](licensing.md)
- [仓库分层与质量约束](../AGENTS.md)
- [C++ 主线与可选 Python 边界](CPP_PRIMARY_BOUNDARY.md)
- [结构化错误码登记](ERROR_CODES.md)
- [UI 分层契约](UI_LAYER_PLAN.md)
- [设计系统（现行权威版，2026-12-20）](../DESIGN.md)
- [两级模块化架构实施记录（历史快照 `fb9a4469`）](planning/MODULAR_ARCHITECTURE_IMPLEMENTATION_PLAN.md)
- [UI-IA U2：右栏选中上下文检查器试点（2026-12-08）](progress/ui-ia-u2-inspector-20261208.md)
- [平台与依赖来源](PLATFORM_MATRIX.md)
- [结构审查与整理记录（2026-11-13）](progress/structure-review-20261113.md)
- [合并后的平台审查与整理（2026-11-14）](progress/platform-review-20261114.md)
- [操作结果分页完整性与成本](architecture/OPERATION_RESULT_READ_INTEGRITY.md)
- [大工件分页整改与验证（2026-11-14）](progress/operation-read-integrity-20261114.md)

## 后续实施规划

- [地层对比 Web 算法复现方案](planning/STRATIGRAPHY_WEB_REPRODUCTION_PLAN.md)
- [地层对比 Web 算法复现实施记录](progress/stratigraphy-web-reproduction-20261205.md)
- [视图统一管理与标签页实施方案](planning/VIEW_DOCUMENT_TABS_PLAN.md)
- [视图统一管理与标签页实施记录](progress/view-document-tabs-20261205.md)
- [UI-IA U3：命令 → 中央「面 / 文档」路由登记（2026-12-08）](progress/ui-ia-u3-cmd-routing-20261208.md)
- [UI-IA 近程对账：U0 身份文案 + E11 预览最大化可见性（2026-12-08）](progress/ui-ia-u0-e11-20261208.md)
- [Agent 调用可靠性整改计划](planning/AGENT_CALL_READINESS_PLAN.md)
- [受控 Python Agent 环境实施计划](planning/CONTROLLED_PYTHON_AGENT_PLAN.md)
- [Python 交付、数据成果扩展与 Pi Agent 后续计划（待实施）](planning/PYTHON_DELIVERY_AND_PI_AGENT_PLAN.md)
- [Agent 入口迁移清单](architecture/AGENT_CAPABILITY_MIGRATION.md)
- [实施计划与验收条件](planning/task_plan.md)
- [现状依据与待核实事项](planning/findings.md)
- [规划与实施进度](planning/progress.md)
- [E2 编译门禁 Gate warn → error 日历](planning/BUILD_GATE_E2_CALENDAR.md)

需求是否关闭以 TODOS 为准；planning files 记录批次、证据和实际执行结果。

## 工程与数据

- [工程文件、新建向导与坐标设置](PROJECT_FILE_DESIGN.md)
- [工区参数配置](AREA_PARAMETERS.md)
- [统一文档来源与会话（第一批）](progress/document-sources-20261105.md)
- [文档关系与对象修订（第二阶段）](progress/document-contexts-20261105.md)
- [统一文档与数据模型重设计](architecture/UNIFIED_DOCUMENT_MODEL.md)
- [文件到模型的高性能接口契约](architecture/FILE_MODEL_IO_CONTRACTS.md)
- [原子能力、算法组合与 Agent 调用](architecture/ATOMIC_CAPABILITIES_AND_AGENT.md)
- [模型迁移与验收计划](architecture/MODEL_MIGRATION_AND_VALIDATION.md)
- [本轮数据与源码设计依据](progress/data-model-redesign-20261106.md)
- [窗口读取、增量投影与发布恢复实施](progress/document-model-io-20261106.md)
- [测井资料导入](import-well-logs.md)
- [测井相预测](WELL_FACIES_PREDICTION.md)
- [井矢量属性](WELL_VECTOR_ATTRIBUTES.md)
- [数据操作的未完成接缝](dataops/GAPS.md)
- [数据关系图](dataops/DATA_GRAPH.md)
- [原生地层对比](STRATIGRAPHY.md)

## 编图与解释

- [单因素工作流](workflows/SINGLE_FACTOR.md)
- [编图工作台](workflows/MAPPING_WORKBENCH.md)
- [沉积相编图](FACIES_MAPPING.md)
- [单井综合柱状图](wellcomposite/USER_GUIDE.md)
- [地震与剖面架构](seismic/ARCHITECTURE.md)
- [属性优选与融合客户端](seismic/ATTRIBUTE_FUSION_CLIENT.md)
- [版本与发布状态](VERSION_PUBLISH_STATE_MACHINE.md)
- [Schema 迁移](SCHEMA_MIGRATION.md)
- [Data_service 模型接入与迁移](DATA_SERVICE_INTEGRATION.md)

## 历史记录

[历史记录索引](ledger-archive/README.md) 收纳旧任务账本、旧审计报告和清理前的待办快照。
历史任务书保留在 [goal-loop-prompts/](../goal-loop-prompts/README.md)，供追溯原始需求；
其中的机器路径、预算和“在飞”状态不作为当前执行指令。
