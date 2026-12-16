# P3h：paleo_workflow_ops —— 原子操作/井/相/导出/资产编排生产 STATIC 切分。

add_library(paleo_workflow_ops STATIC)

target_sources(paleo_workflow_ops PRIVATE
  src/workflow/algorithmadapters.cpp
  src/workflow/algorithmpublish.cpp
  src/workflow/algorithmpublish_prepare.cpp
  src/workflow/analysisframework.cpp
  src/workflow/analysisresultsync.cpp
  src/workflow/assetassociation.cpp
  src/workflow/assetops.cpp
  src/workflow/atomicjob.cpp
  src/workflow/curveexpressionoperation.cpp
  src/workflow/dataexportworkflow.cpp
  src/workflow/datagraphworkflow.cpp
  src/workflow/depthconversionworkflow.cpp
  src/workflow/derivationworkflow.cpp
  src/workflow/derivedassets.cpp
  src/workflow/derivedassets_set.cpp
  src/workflow/evidenceinteraction.cpp
  src/workflow/evidencerecord.cpp
  src/workflow/evolutionworkflow.cpp
  src/workflow/faciesclassify.cpp
  src/workflow/geologicalexport.cpp
  src/workflow/geostatatomcontract.cpp
  src/workflow/geostatatominputs.cpp
  src/workflow/geostatatomoperation.cpp
  src/workflow/inversionnative.cpp
  src/workflow/inversionnativestream.cpp
  src/workflow/inversionwaveletpath.cpp
  src/workflow/inversionworkflow.cpp
  src/workflow/mamcltool.cpp
  src/workflow/offlinebasemapimport.cpp
  src/workflow/paleomapimport.cpp
  src/workflow/paleomaplibrary.cpp
  src/workflow/petrophysatomoperation.cpp
  src/workflow/petrophysbatch.cpp
  src/workflow/propertymodelworkflow.cpp
  src/workflow/realizationworkflow.cpp
  src/workflow/storagegovernancecontroller.cpp
  src/workflow/synthetictraceoperation.cpp
  src/workflow/tileoperationservice.cpp
  src/workflow/tileoperationservice_prepare.cpp
  src/workflow/traceinversionoperation.cpp
  src/workflow/unitonnxservice.cpp
  src/workflow/wellattachmentops.cpp
  src/workflow/wellclusteroperation.cpp
  src/workflow/wellfaciesagentrun.cpp
  src/workflow/wellfaciesagentrun_predict.cpp
  src/workflow/wellfaciesagentrun_results.cpp
  src/workflow/wellfaciesreplay.cpp
  src/workflow/wellfaciesworkflow.cpp
  src/workflow/wellfaciesworkflow_unit.cpp
  src/workflow/wellsitingworkflow.cpp
  src/workflow/welltopseditorworkflow.cpp
  src/workflow/welltrajectorylayer.cpp
)

target_sources(paleo_workflow_ops PRIVATE
  src/workflow/algorithmadapters.h
  src/workflow/algorithmpublish.h
  src/workflow/analysisresultsync.h
  src/workflow/assetassociation.h
  src/workflow/assetops.h
  src/workflow/atomicjob.h
  src/workflow/curveexpressionoperation.h
  src/workflow/dataexportworkflow.h
  src/workflow/datagraphworkflow.h
  src/workflow/depthconversionworkflow.h
  src/workflow/derivationworkflow.h
  src/workflow/derivedassets.h
  src/workflow/evidenceinteraction.h
  src/workflow/evidencerecord.h
  src/workflow/evolutionworkflow.h
  src/workflow/faciesclassify.h
  src/workflow/geologicalexport.h
  src/workflow/geostatatomcontract.h
  src/workflow/geostatatominputs.h
  src/workflow/geostatatomoperation.h
  src/workflow/inversionnative.h
  src/workflow/inversionworkflow.h
  src/workflow/mamcltool.h
  src/workflow/offlinebasemapimport.h
  src/workflow/paleomaplibrary.h
  src/workflow/petrophysatomoperation.h
  src/workflow/propertymodelworkflow.h
  src/workflow/realizationworkflow.h
  src/workflow/storagegovernancecontroller.h
  src/workflow/synthetictraceoperation.h
  src/workflow/tileoperationservice.h
  src/workflow/traceinversionoperation.h
  src/workflow/unitonnxservice.h
  src/workflow/wellattachmentops.h
  src/workflow/wellclusteroperation.h
  src/workflow/wellfaciesagentrun.h
  src/workflow/wellfaciesreplay.h
  src/workflow/wellfaciesworkflow.h
  src/workflow/wellsitingworkflow.h
  src/workflow/welltopseditorworkflow.h
  src/workflow/welltrajectorylayer.h
)

target_include_directories(paleo_workflow_ops PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_workflow_ops
  PUBLIC
    paleo_workflow_tile
    paleo_workflow_project
    paleo_workflow_session
    paleo_services
    paleo_algorithms
    paleo_qgis
    paleo_store
    paleo_io
    paleo_domain
    paleo_ai
    paleo_linkage
    Qt6::Core
)

target_link_libraries(paleo_workflow INTERFACE paleo_workflow_ops)

