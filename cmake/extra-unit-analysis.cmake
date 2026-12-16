target_sources(paleo_services PRIVATE src/services/analysisunitcontext.cpp src/services/seismicunitinput.cpp src/services/wellpredictioninput.cpp)
target_sources(paleo_qgis PRIVATE src/qgis/unitraster.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/mappingworkbench_seismicunit.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/mockseismicinputs.cpp)
add_paleo_test(tst_analysisunitcontext LIBS paleo_services Paleo::paleo_data_service)
# paleo_ui_link_reason: 依赖 PaleoMainWindow / mappingworkbench / layertreepanel 壳侧粘合
add_paleo_test(tst_mockseismicunit LIBS paleo_ui paleo_workflow Paleo::paleo_data_service)
add_paleo_test(tst_seismicclusterpatches LIBS paleo_qgis)

target_sources(paleo_qgis PRIVATE src/qgis/clusterassignmentgrid.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/seismicwellintervals.cpp src/workflow/mappingworkbench_clusterwells.cpp)
