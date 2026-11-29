// 层：组装根
#include "agentmapobservationwiring.h"
#include "../qgis/agentmapobservationadapter.h"
#include "../workflow/aichattoolrunner.h"

AgentMapObservationAdapter *installAgentMapObservation(AiChatToolRunner *runner,
                                                     QgisProjectService *projectSvc,
                                                     QgisLayerService *layerSvc,
                                                     QgisCanvasController *canvasCtl,
                                                     PaleoTaskService *taskSvc,
                                                     QObject *owner) {
  if (!runner || !owner)
    return nullptr;
  auto *adapter = owner->findChild<AgentMapObservationAdapter *>(
      QStringLiteral("agentMapObservationAdapter"));
  if (!adapter) {
    adapter = new AgentMapObservationAdapter(projectSvc, layerSvc, canvasCtl, taskSvc, owner);
    adapter->setObjectName(QStringLiteral("agentMapObservationAdapter"));
  }
  runner->setMapObservation(adapter, owner);
  return adapter;
}
