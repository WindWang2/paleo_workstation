# Crossplot / unsupervised facies. Existing module targets preserve layering.
# tst_cluster 已并入 #980 第十八批 tst_cluster_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algorithms_obj PRIVATE src/algorithms/cluster/cluster.cpp)
target_sources(paleo_services_core_obj PRIVATE src/services/crossplotsamples.cpp)
# tst_crossplot_samples 已并入 extra-services-runtime.cmake 的 #980 第四十五批 runner。
target_sources(paleo_ui_shell PRIVATE )
add_paleo_test(tst_crossplotpanel LIBS paleo_ui)
target_sources(paleo_services_core_obj PRIVATE )
# P3h：ops 源已迁 paleo_workflow_ops
add_paleo_test(tst_faciesclassify LIBS paleo_workflow)
target_sources(paleo_qgis_map_obj PRIVATE src/qgis/crossplotmaplink.cpp)
target_sources(paleo_app PRIVATE src/app/crossplotcontroller.cpp)
add_paleo_test(tst_crossplot_perf LIBS paleo_services)
set_tests_properties(tst_crossplot_perf PROPERTIES RUN_SERIAL TRUE)
add_paleo_test(tst_crossplot_controller LIBS paleo_app)
