# P3：paleo_workflow_mapping —— 相编图 / mapping workbench 生产 STATIC 切分。
# 只改 CMake 归属，不挪 src/workflow/mapping* 目录；不改产品行为。
# 语义对照：paleo_workflow_stratigraphy / paleo_ui_seismic。

add_library(paleo_workflow_mapping STATIC)

target_sources(paleo_workflow_mapping PRIVATE
  src/workflow/geologicalexport.cpp
  src/workflow/evidenceinteraction.cpp
  src/workflow/workflows.cpp
  # ---- 原 paleo-modules-ui.cmake（paleo_workflow 基座）----
  src/workflow/mappingeditcontext.cpp
  src/workflow/mappingevidenceindexsync.cpp
  src/workflow/mappingconstraintimportjob.cpp
  src/workflow/mappingimpactanalyzer.cpp
  src/workflow/mappingcomposeservice.cpp
  src/workflow/mappingeditingversionservice.cpp
  src/workflow/mappingpolygonizeservice.cpp
  src/workflow/mappingexplanationservice.cpp
  src/workflow/mappingbasemaps.cpp
  src/workflow/mappingworkbench.cpp
  src/workflow/mappingworkbench_unit.cpp
  src/workflow/mappingworkbench_constraintimport.cpp
  src/workflow/mappingworkbench_impactadapter.cpp
  src/workflow/mappingworkbench_composeadapter.cpp
  src/workflow/mappingworkbench_polygonizeadapter.cpp
  src/workflow/mappingworkbench_clusterpatches.cpp
  src/workflow/mappingworkbench_readiness.cpp
  src/workflow/mappingworkbench_predict.cpp
  src/workflow/mappingworkbench_edit.cpp
  src/workflow/mappingworkbench_compose.cpp
  src/workflow/mappingworkbench_polygonize.cpp
  src/workflow/mappingworkbench_consistency.cpp
  src/workflow/mappingworkbench_impact.cpp
  src/workflow/mappingworkflow.cpp
  # ---- 原 extra-unit-analysis / facies-automapping / prediction-facies ----
  src/workflow/mappingworkbench_seismicunit.cpp
  src/workflow/mappingworkbench_clusterwells.cpp
  src/workflow/faciesmappingworkflow.cpp
  src/workflow/mappinghierarchy.cpp
  src/workflow/mappingevidencereview.cpp
  src/workflow/mappingeditsave.cpp
)

target_sources(paleo_workflow_mapping PRIVATE
  src/workflow/mappingworkbench.h
  src/workflow/mappingworkflow.h
  src/workflow/faciesmappingworkflow.h
  src/workflow/mappingcomposeservice.h
  src/workflow/mappingimpactanalyzer.h
  src/workflow/mappingpolygonizeservice.h
  src/workflow/mappingeditingversionservice.h
  src/workflow/mappingconstraintimportjob.h
  src/workflow/mappingexplanationservice.h
  src/workflow/mappingevidenceindexsync.h
)


# P3f：从 paleo_workflow 吸干的编图/约束/预测/验证编排
target_sources(paleo_workflow_mapping PRIVATE
  src/workflow/boundaryeditrules.cpp
  src/workflow/compositionworkflow.cpp
  src/workflow/constraintanalysisidentity.cpp
  src/workflow/constraintfactorjobs_contours.cpp
  src/workflow/constraintfactorjobs_factor.cpp
  src/workflow/constraintfactorjobs_geostat.cpp
  src/workflow/constraintfactorjobs_interpretive.cpp
  src/workflow/constraintfactorjobs_localdirection.cpp
  src/workflow/constraintimport.cpp
  src/workflow/constraintuseplan.cpp
  src/workflow/constraintwellfactors.cpp
  src/workflow/constraintworkflow.cpp
  src/workflow/constraintworkflow_batch.cpp
  src/workflow/factorevidenceconfirmation.cpp
  src/workflow/horizonbatchexport.cpp
  src/workflow/layouttemplatelibrary.cpp
  src/workflow/mappingpredictionmetadata.cpp
  src/workflow/mapbook.cpp
  src/workflow/mapbookqueue.cpp
  src/workflow/mapexport.cpp
  src/workflow/mapversioncontroller.cpp
  src/workflow/mapversioncontroller_async.cpp
  src/workflow/predictionpublication.cpp
  src/workflow/predictionworkflow.cpp
  src/workflow/surfacegridding.cpp
  src/workflow/validationworkflow.cpp
  src/workflow/wellpredictionreview.cpp
  src/workflow/wellpredictionservice.cpp
  src/workflow/mapediteventhistory.cpp
)

target_sources(paleo_workflow_mapping PRIVATE
  src/workflow/boundaryeditrules.h
  src/workflow/constraintanalysisidentity.h
  src/workflow/constraintimport.h
  src/workflow/constraintuseplan.h
  src/workflow/factorevidenceconfirmation.h
  src/workflow/horizonbatchexport.h
  src/workflow/layouttemplatelibrary.h
  src/workflow/mapbook.h
  src/workflow/mapbookqueue.h
  src/workflow/mapediteventhistory.h
  src/workflow/mapexport.h
  src/workflow/mapversioncontroller.h
  src/workflow/mappingpredictionmetadata.h
  src/workflow/predictionpublication.h
  src/workflow/surfacegridding.h
  src/workflow/wellpredictionservice.h
  src/workflow/boundarysemantics.h
  src/workflow/closureeditstack.h
  src/workflow/constraintfactorjobs_internal.h
  src/workflow/constraintjobs.h
  src/workflow/constraintworkflow_internal.h
  src/workflow/faciesmappinginputs.h
  src/workflow/mappingsamples.h
  src/workflow/mappingworkbench_types.h
  src/workflow/mapversionvalidation_internal.h
  src/workflow/workflows_api.h
  src/workflow/workflows_internal.h
  src/workflow/workflows_types.h
)
target_include_directories(paleo_workflow_mapping PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_workflow_mapping
  PUBLIC
    paleo_workflow_project
    paleo_workflow_seismic
    paleo_workflow_ops
    paleo_services_projectdata
    paleo_services_preview
    paleo_services_capability
    paleo_algorithms
    paleo_qgis_map
    paleo_qgis_edit
    paleo_qgis_layout
    paleo_io
    paleo_store
    paleo_domain
    paleo_ai
    Qt6::Core
)

target_link_libraries(paleo_workflow INTERFACE paleo_workflow_mapping)

add_paleo_test(tst_mappingpredictionmetadata
  LIBS paleo_workflow_mapping Qt6::Core
  SOURCES tests/workflow/tst_mappingpredictionmetadata.cpp
  MODULE workflow
)
