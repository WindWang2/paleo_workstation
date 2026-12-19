# P3e：paleo_workflow_capability —— capability host / recovery / agent display 编排（workflow-ai）。

add_library(paleo_workflow_capability STATIC)

target_sources(paleo_workflow_capability PRIVATE
  src/workflow/capabilityseismicjob.cpp
  src/workflow/capabilityfrozenidw.cpp
  src/workflow/wellfaciesreplay.cpp
  src/workflow/wellfaciesagentrun_results.cpp
  src/workflow/wellfaciesagentrun_predict.cpp
  src/workflow/wellfaciesagentrun.cpp
  src/workflow/wellclusteroperation.cpp
  src/workflow/unitonnxservice.cpp
  src/workflow/traceinversionoperation.cpp
  src/workflow/tileoperationservice_prepare.cpp
  src/workflow/tileoperationservice.cpp
  src/workflow/synthetictraceoperation.cpp
  src/workflow/petrophysatomoperation.cpp
  src/workflow/geostatatomoperation.cpp
  src/workflow/geostatatomcontract.cpp
  src/workflow/geostatatominputs.cpp
  src/workflow/depthconversionworkflow.cpp
  src/workflow/curveexpressionoperation.cpp
  src/workflow/agentcapabilityinspection.cpp
  src/workflow/agentmapdisplay.cpp
  src/workflow/agentmapobservation.cpp
  src/workflow/agentnavigation.cpp
  src/workflow/agentoperationdirectory.cpp
  src/workflow/agentwelldisplay.cpp
  src/workflow/agentwellsectiondisplay.cpp
  src/workflow/capabilitychatprotocol.cpp
  src/workflow/capabilitychatprotocol_native.cpp
  src/workflow/capabilitygateway.cpp
  src/workflow/capabilityhost.cpp
  src/workflow/capabilityhost_async.cpp
  src/workflow/capabilityhost_native.cpp
  src/workflow/capabilityhost_plan.cpp
  src/workflow/capabilityhost_plan_v2.cpp
  src/workflow/capabilitynativeoperation.cpp
  src/workflow/capabilitynativeplan.cpp
  src/workflow/capabilitynativeplan_v2.cpp
  src/workflow/capabilityoperationcontrol.cpp
  src/workflow/capabilityoperationeffects.cpp
  src/workflow/capabilityops.cpp
  src/workflow/capabilityplan.cpp
  src/workflow/capabilityplan_outputs.cpp
  src/workflow/capabilityplanexecution.cpp
  src/workflow/capabilitypublication.cpp
  src/workflow/capabilityrecovery.cpp
  src/workflow/capabilityrecovery_commit.cpp
  src/workflow/capabilityrecovery_discovery.cpp
  src/workflow/capabilityrecovery_external.cpp
  src/workflow/capabilityrecovery_query.cpp
  src/workflow/capabilityrecovery_read.cpp
  src/workflow/capabilityrecovery_worker.cpp
  src/workflow/capabilitysourcepublication.cpp
  src/workflow/capabilitytaskrunner.cpp
)

target_sources(paleo_workflow_capability PRIVATE
  src/workflow/agentcapabilityinspection.h
  src/workflow/wellfaciesreplay.h
  src/workflow/wellfaciesagentrun.h
  src/workflow/wellclusteroperation.h
  src/workflow/unitonnxservice.h
  src/workflow/traceinversionoperation.h
  src/workflow/tileoperationservice.h
  src/workflow/synthetictraceoperation.h
  src/workflow/petrophysatomoperation.h
  src/workflow/geostatatomoperation.h
  src/workflow/geostatatomcontract.h
  src/workflow/geostatatominputs.h
  src/workflow/depthconversionworkflow.h
  src/workflow/curveexpressionoperation.h
  src/workflow/agentmapdisplay.h
  src/workflow/agentmapobservation.h
  src/workflow/agentnavigation.h
  src/workflow/agentoperationdirectory.h
  src/workflow/agentwelldisplay.h
  src/workflow/agentwellsectiondisplay.h
  src/workflow/capabilitygateway.h
  src/workflow/capabilityseismicjob.h
  src/workflow/capabilityhost.h
  src/workflow/capabilitynativeoperation.h
  src/workflow/capabilityplan.h
  src/workflow/capabilityplan_outputs.h
  src/workflow/capabilityplanexecution.h
  src/workflow/capabilityrecovery.h
  src/workflow/capabilitysourcepublication.h
  src/workflow/capabilitytaskrunner.h
  src/workflow/capabilityops_internal.h
  src/workflow/capabilitypublication_internal.h
  src/workflow/capabilityrecovery_internal.h
  src/workflow/nativecppadapter.h
  src/workflow/nativeinputs_facies.h
  src/workflow/nativeinputs_geostat.h
  src/workflow/nativeinputs_hztrack.h
  src/workflow/nativeinputs_inversion.h
  src/workflow/nativeinputs_wellsiting.h
  src/workflow/rastergeo_internal.h
)

target_include_directories(paleo_workflow_capability PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_workflow_capability
  PUBLIC
    paleo_workflow_session
    paleo_workflow_tile
    paleo_workflow_project
    paleo_workflow_mapping
    paleo_workflow_ops
    paleo_workflow_unitonnx
    paleo_ai
    paleo_services_well
    paleo_services_seismic
    paleo_services_capability
    paleo_services_preview
    paleo_services_pythonruntime
    paleo_services_pythonanalysis
    paleo_qgis_map
    paleo_store
    paleo_domain
    paleo_io
    Qt6::Core
)

target_link_libraries(paleo_workflow INTERFACE paleo_workflow_capability)

