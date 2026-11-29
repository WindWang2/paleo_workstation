// 层：组装根
#pragma once

class AiChatToolRunner;
class QgisProjectService;
class QgisLayerService;
class QgisCanvasController;
class PaleoTaskService;
class QObject;
class AgentMapObservationAdapter;

// app/agentmapobservationwiring.h — J2：受管地图只读观测与空间证据原子装配。
//
// 把 qgis/agentmapobservationadapter 接到 AiChatToolRunner，沿用宿主现有
// QgisProjectService / QgisLayerService / QgisCanvasController / PaleoTaskService。
// 幂等装配（objectName 定位既有实例），owner 与 AppContext 同寿命。
AgentMapObservationAdapter *installAgentMapObservation(AiChatToolRunner *runner,
                                                     QgisProjectService *projectSvc,
                                                     QgisLayerService *layerSvc,
                                                     QgisCanvasController *canvasCtl,
                                                     PaleoTaskService *taskSvc,
                                                     QObject *owner);
