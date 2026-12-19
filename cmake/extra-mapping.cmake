# cmake/extra-mapping.cmake — wave/mapping-editing 新增源文件/测试挂载点
#（CMakeLists.txt 模块表禁改，见 cmake/README.md）。

target_sources(paleo_qgis_map_obj PRIVATE src/qgis/topologicalindex.cpp src/qgis/mapfeaturepicker.cpp src/qgis/mapfeatureselection.cpp)

add_paleo_test(tst_mapping_async_explanation LIBS paleo_ui paleo_workflow paleo_ai Qt6::Network)
