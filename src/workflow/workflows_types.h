// 层：功能
#pragma once

// Workflows 公开值类型（模块化 P1c）：与 Q_OBJECT 工作流类拆开。
// 完整 Prediction/Constraint/Composition/ValidationWorkflow 仍在 workflows.h。

#include <QPointer>
#include <QString>

class QgisProcessingService;
class QgisLayerService;
class PaleoProjectStore;
class DataCatalog;
class PaleoOnnxService;

struct WorkflowExecutionContext
{
  QPointer<QgisProcessingService> proc;
  QPointer<QgisLayerService> layers;
  QPointer<PaleoProjectStore> store;
  QPointer<DataCatalog> catalog;
  QString projectDir;
#if PALEO_HAVE_ORT
  QPointer<PaleoOnnxService> onnx;
#endif
};
