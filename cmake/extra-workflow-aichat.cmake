# P3b：paleo_workflow_aichat —— AI 聊天编排生产 STATIC 切分。
# 只改 CMake 归属；capability*/agent*display/python* 仍暂留巨库或既有子库。

add_library(paleo_workflow_aichat STATIC)

target_sources(paleo_workflow_aichat PRIVATE
  src/workflow/aiassistworkflow.cpp
  src/workflow/aichatcontextprojection.cpp
  src/workflow/aichatcontroller.cpp
  src/workflow/aichatcontroller_import.cpp
  src/workflow/aichatcontroller_pi.cpp
  src/workflow/aichatcontroller_pythonenvironment.cpp
  src/workflow/aichatcontroller_toolloop.cpp
  src/workflow/aichatrecentsummaries.cpp
  src/workflow/aichattoolrunner.cpp
  src/workflow/aichattoolrunner_capabilities.cpp
  src/workflow/aichattoolrunner_curveexpression.cpp
  src/workflow/aichattoolrunner_display.cpp
  src/workflow/aichattoolrunner_facies.cpp
  src/workflow/aichattoolrunner_faciesinputs.cpp
  src/workflow/aichattoolrunner_models.cpp
  src/workflow/aichattoolrunner_navigation.cpp
  src/workflow/aichattoolrunner_observation.cpp
  src/workflow/aichattoolrunner_operationlist.cpp
  src/workflow/aichattoolrunner_operations.cpp
  src/workflow/aichattoolrunner_petrophys.cpp
  src/workflow/aichattoolrunner_plan.cpp
  src/workflow/aichattoolrunner_python.cpp
  src/workflow/aichattoolrunner_query.cpp
  src/workflow/aichattoolrunner_readiness.cpp
  src/workflow/aichattoolrunner_results.cpp
  src/workflow/aichattoolrunner_seismic3ddisplay.cpp
  src/workflow/aichattoolrunner_seismicdisplay.cpp
  src/workflow/aichattoolrunner_selection.cpp
  src/workflow/aichattoolrunner_synthetic.cpp
  src/workflow/aichattoolrunner_traceinversion.cpp
  src/workflow/aichattoolrunner_wellcluster.cpp
  src/workflow/aichattoolrunner_welldisplay.cpp
  src/workflow/aichattoolrunner_wellsectiondisplay.cpp
  src/workflow/aiconversationpresentation.cpp
  src/workflow/aioperationpresentation.cpp
  src/workflow/aiplanpresentation.cpp
  src/workflow/chatinvocationbinding.cpp
  src/workflow/chattoolselection.cpp
  src/workflow/pichatbridge.cpp
)

target_sources(paleo_workflow_aichat PRIVATE
  src/workflow/aiassistworkflow.h
  src/workflow/aichatcontroller.h
  src/workflow/aichatrecentsummaries.h
  src/workflow/aichattoolrunner.h
  src/workflow/aioperationpresentation.h
  src/workflow/aiplanpresentation.h
  src/workflow/pichatbridge.h
  src/workflow/toolreplybudget.h
)

target_include_directories(paleo_workflow_aichat PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_workflow_aichat
  PUBLIC
    paleo_workflow_capability
    paleo_workflow_results
    paleo_workflow_seismic
    paleo_workflow_project
    paleo_workflow_python
    paleo_workflow_ops
    paleo_ai
    paleo_services_piagent
    paleo_services_well
    paleo_qgis_map
    paleo_store
    paleo_domain
    paleo_io
    Qt6::Core
)

target_link_libraries(paleo_workflow INTERFACE paleo_workflow_aichat)
