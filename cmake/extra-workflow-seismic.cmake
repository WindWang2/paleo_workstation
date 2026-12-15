# P3d：paleo_workflow_seismic —— 地震/断层/剖面/连井剖面编排生产 STATIC 切分。
# 只改 CMake 归属；UI adapter / 主窗粘合仍留 paleo_ui。

add_library(paleo_workflow_seismic STATIC)

target_sources(paleo_workflow_seismic PRIVATE
  src/workflow/agentseismic3ddisplay.cpp
  src/workflow/agentseismicdisplay.cpp
  src/workflow/capabilityseismicjob.cpp
  src/workflow/faultinterpretationcontroller.cpp
  src/workflow/faultsurfaceworkflow.cpp
  src/workflow/mockseismicinputs.cpp
  src/workflow/pythonseismictraceenvironment.cpp
  src/workflow/pythonseismictraceoperation.cpp
  src/workflow/sectionworkbench.cpp
  src/workflow/seismicresultpublisher.cpp
  src/workflow/seismicwellintervals.cpp
  src/workflow/wellsectionexport.cpp
  src/workflow/wellsectionworkflow.cpp
  src/workflow/wellsectionworkflow_previewdoc.cpp
)

target_sources(paleo_workflow_seismic PRIVATE
  src/workflow/agentseismic3ddisplay.h
  src/workflow/agentseismicdisplay.h
  src/workflow/capabilityseismicjob.h
  src/workflow/faultinterpretationcontroller.h
  src/workflow/faultsurfaceworkflow.h
  src/workflow/mockseismicinputs.h
  src/workflow/pythonseismictraceoperation.h
  src/workflow/sectionworkbench.h
  src/workflow/seismicresultpublisher.h
  src/workflow/seismicwellintervals.h
  src/workflow/wellsectionexport.h
  src/workflow/wellsectionworkflow.h
)

target_include_directories(paleo_workflow_seismic PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_workflow_seismic
  PUBLIC
    paleo_services_seismic
    paleo_services
    paleo_qgis
    paleo_store
    paleo_io
    paleo_domain
    paleo_linkage
    paleo_algorithms
    paleo_ai
    Qt6::Core
    Qt6::Gui
)

target_link_libraries(paleo_workflow INTERFACE paleo_workflow_seismic)

