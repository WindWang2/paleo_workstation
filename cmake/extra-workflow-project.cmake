# P3c：paleo_workflow_project —— 工程打开/会话/导入编排
add_library(paleo_workflow_project STATIC)

target_sources(paleo_workflow_project PRIVATE
  src/workflow/documentsession.cpp
  src/workflow/documentsession_bindings.cpp
  src/workflow/documentsession_jobs.cpp
  src/workflow/documentsession_relations.cpp
  src/workflow/documentsession_relocation.cpp
  src/workflow/documentsession_timedepth.cpp
  src/workflow/documentsession_wellbores.cpp
  src/workflow/folderimport.cpp
  src/workflow/folderimport_agent.cpp
  src/workflow/folderimport_originals.cpp
  src/workflow/projectareasummary.cpp
  src/workflow/projectlayerrefresh.cpp
  src/workflow/projectopen.cpp
  src/workflow/projectsetup.cpp
  src/workflow/projectsetup_area.cpp
  src/workflow/projectsetupmaps.cpp
  src/workflow/registration.cpp
)

target_sources(paleo_workflow_project PRIVATE
  src/workflow/documentsession.h
  src/workflow/documentsession_internal.h
  src/workflow/folderimport.h
  src/workflow/importledger.h
  src/workflow/projectlayerrefresh.h
  src/workflow/projectopen.h
  src/workflow/projectsetup.h
  src/workflow/registration.h
  src/workflow/wellboresourceconfirmation.h
)

target_include_directories(paleo_workflow_project PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_workflow_project PUBLIC paleo_workflow_ops paleo_services_projectdata paleo_services_preview paleo_store paleo_io paleo_domain paleo_qgis_map Qt6::Core)

target_link_libraries(paleo_workflow INTERFACE paleo_workflow_project)
