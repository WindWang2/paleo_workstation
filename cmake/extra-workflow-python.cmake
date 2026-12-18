# P3g：paleo_workflow_python —— Python 分析/脚本/环境编排生产 STATIC 切分。

add_library(paleo_workflow_python STATIC)

target_sources(paleo_workflow_python PRIVATE
  src/workflow/pythonseismictraceoperation.cpp
  src/workflow/pythonseismictraceenvironment.cpp
  src/workflow/pythonanalysisoperation.cpp
  src/workflow/pythonanalysisworker.cpp
  src/workflow/pythonconsolecontroller.cpp
  src/workflow/pythonenvironmentcontroller.cpp
  src/workflow/pythonenvironmentdiagnostics.cpp
  src/workflow/pythonenvironmentoperation.cpp
  src/workflow/pythongeneratedoperation.cpp
  src/workflow/pythongeneratedoutputoperation.cpp
  src/workflow/pythongeneratedoutputworker.cpp
  src/workflow/pythongeneratedworker.cpp
  src/workflow/pythonnumerictableenvironment.cpp
  src/workflow/pythonnumerictableoperation.cpp
  src/workflow/pythonoperationdiagnostics.cpp
  src/workflow/pythonscriptoperation.cpp
  src/workflow/pythonscriptworker.cpp
  src/workflow/pythontableoutputoperation.cpp
)

target_sources(paleo_workflow_python PRIVATE
  src/workflow/pythonanalysisoperation.h
  src/workflow/pythonconsolecontroller.h
  src/workflow/pythonenvironmentcontroller.h
  src/workflow/pythonenvironmentoperation.h
  src/workflow/pythongeneratedoperation.h
  src/workflow/pythongeneratedoutputoperation.h
  src/workflow/pythongeneratedworker.h
  src/workflow/pythonnumerictableoperation.h
  src/workflow/pythonoperationdiagnostics.h
  src/workflow/pythonscriptoperation.h
  src/workflow/pythontableoutputoperation.h
)

target_sources(paleo_workflow_python PRIVATE
  src/workflow/pythonseismictraceoperation.h
  src/workflow/pythonseismictraceoperation_internal.h
  src/workflow/pythonanalysisoperation_internal.h
  src/workflow/pythonenvironmentoperation_internal.h
  src/workflow/pythongeneratedoperation_internal.h
  src/workflow/pythongeneratedoutputoperation_internal.h
  src/workflow/pythonnumerictableoperation_internal.h
)

target_include_directories(paleo_workflow_python PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_workflow_python
  PUBLIC
    paleo_services_pythonruntime
    paleo_services_pythonanalysis
    paleo_services_capability
    paleo_services_core
    paleo_services_runtime
    paleo_qgis_map
    paleo_store
    paleo_io
    paleo_domain
    paleo_ai
    Qt6::Core
)

target_link_libraries(paleo_workflow INTERFACE paleo_workflow_python)

