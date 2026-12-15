// 层：功能
#pragma once

// Workflows 窄入口（模块化 P1c）：值类型 + 工作流类前向声明。
// 需要完整 Q_OBJECT / 方法 / 信号时再包含 workflows.h。

#include "workflows_types.h"

class PredictionWorkflow;
class ConstraintWorkflow;
class CompositionWorkflow;
class ValidationWorkflow;
