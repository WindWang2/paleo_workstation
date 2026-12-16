target_sources(paleo_services_core PRIVATE src/services/analysisunitcontext.cpp )
target_sources(paleo_qgis_map PRIVATE src/qgis/unitraster.cpp)
# P3d：seismic workflow 源已迁 paleo_workflow_seismic
add_paleo_test(tst_analysisunitcontext LIBS paleo_services Paleo::paleo_data_service)
# paleo_ui_link_reason: 依赖 PaleoMainWindow / mappingworkbench / layertreepanel 壳侧粘合
add_paleo_test(tst_mockseismicunit LIBS paleo_ui paleo_workflow Paleo::paleo_data_service)
add_paleo_test(tst_seismicclusterpatches LIBS paleo_qgis)

target_sources(paleo_qgis_map PRIVATE src/qgis/clusterassignmentgrid.cpp)
# P3d：seismic workflow 源已迁 paleo_workflow_seismic
