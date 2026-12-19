# Data_service is the shared structured-data and artifact-catalog backend.
set(PDS_BUILD_DEMO OFF CACHE BOOL "" FORCE)
set(PDS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(PDS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(PDS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(PDS_INSTALL OFF CACHE BOOL "" FORCE)
set(PDS_BUILD_VDB ON CACHE BOOL "" FORCE)
set(PDS_SEISMIC_ENGINE_TARGET paleo_sbm CACHE STRING "" FORCE)
set(PDS_SEISMIC_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/vendor/sbm/src" CACHE PATH "" FORCE)
add_subdirectory(vendor/Data_service EXCLUDE_FROM_ALL)

target_link_libraries(paleo_store_obj PRIVATE Paleo::paleo_data_service)
target_link_libraries(paleo_qgis_map_obj PRIVATE Paleo::paleo_data_service)
target_sources(paleo_store_obj PRIVATE src/catalog/areawellprojection.cpp src/catalog/areasourceprojection.cpp
  src/catalog/externalsourceverification.cpp src/catalog/wellavailability.cpp)
add_paleo_test(tst_dataservice LIBS paleo_store paleo_io)
add_paleo_test(tst_dataservice_formats LIBS Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_dataservice_xml LIBS Paleo::paleo_data_service Qt6::Core)
add_paleo_test(tst_dataservice_wellplot LIBS Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_dataservice_seismic LIBS Paleo::paleo_data_service Qt6::Core)
add_paleo_test(tst_dataservice_coordinates LIBS Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_dataservice_hd LIBS paleo_domain Paleo::paleo_data_service)
add_paleo_test(tst_dataservice_batch LIBS paleo_domain Paleo::paleo_data_service)
add_paleo_test(tst_nativeimport LIBS paleo_io paleo_services)

target_sources(paleo_io_obj PRIVATE src/io/nativemodel_prepare.cpp src/io/nativemodel_read.cpp src/io/nativemodel_tables.cpp src/io/wellfileread.cpp)
target_link_libraries(paleo_io_obj PRIVATE Paleo::paleo_data_service)

target_sources(paleo_io_obj PRIVATE src/io/areamodel.cpp src/io/areamodel_crs.cpp
  src/io/areamodel_import.cpp src/io/areamodel_log.cpp src/io/modelhorizonpreview.cpp src/io/areamodel_conventions.cpp)
# P4c：well 源已迁 paleo_services_well
target_sources(paleo_services_core_obj PRIVATE src/services/areainventory.cpp)
target_sources(paleo_ui_shell_obj PRIVATE )
target_link_libraries(paleo_ui_shell_obj PRIVATE Paleo::paleo_data_service)
add_paleo_test(tst_dataserviceimportwizard LIBS paleo_domain paleo_io paleo_qgis_map paleo_store paleo_ui_common paleo_ui_data paleo_workflow_project paleo_workflow)
target_link_libraries(paleo_services_core_obj PRIVATE Paleo::paleo_data_service)
target_link_libraries(paleo_workflow_session_obj PRIVATE Paleo::paleo_data_service)
add_paleo_test(tst_areamodel LIBS paleo_io paleo_services paleo_workflow)
# paleo_ui_link_reason: 依赖 wellsectionpanel（裸 paleo_ui）；地震 canvas 已在 seismic
add_paleo_test(tst_realprojectacceptance LIBS paleo_domain paleo_io paleo_linkage paleo_qgis_map paleo_services_core paleo_services_preview paleo_services_projectdata paleo_services_runtime paleo_services_seismic paleo_services_stratigraphy paleo_services_well paleo_store paleo_ui_seismic paleo_ui_wellsection paleo_workflow_mapping paleo_workflow_ops paleo_workflow_seismic paleo_workflow_session paleo_workflow)
add_paleo_test(tst_modelwellselection LIBS paleo_io paleo_linkage paleo_services_preview paleo_store paleo_ui_common paleo_ui_data paleo_ui_mapping paleo_ui_preview paleo_workflow_mapping paleo_workflow_ops)

# stratigraphy workflow 源已迁 paleo_workflow_stratigraphy（见 cmake/extra-workflow-stratigraphy.cmake / E7）。
# Paleo::paleo_stratigraphy_service 由子库 PUBLIC 链入，经 paleo_workflow PUBLIC 传递。

# P2i：stratigraphy UI 源已迁 paleo_ui_stratigraphy
# P2i：stratigraphy UI 源已迁 paleo_ui_stratigraphy
# P2i：stratigraphy UI 源已迁 paleo_ui_stratigraphy
target_link_libraries(paleo_ui_shell_obj PRIVATE Paleo::paleo_data_service)
# P2i：stratigraphy UI 源已迁 paleo_ui_stratigraphy
# P2i：stratigraphy UI 源已迁 paleo_ui_stratigraphy
# P2i：stratigraphy UI 源已迁 paleo_ui_stratigraphy
# P2i：stratigraphy UI 源已迁 paleo_ui_stratigraphy

target_sources(paleo_services_core_obj PRIVATE )
target_sources(paleo_services_core_obj PRIVATE )
target_sources(paleo_services_core_obj PRIVATE )
target_link_libraries(paleo_services_core_obj PRIVATE Paleo::paleo_stratigraphy_service)
# tst_stratigraphy_core/workflow/endpoint_extrapolation/template_guidance 已并入
# cmake/paleo-tests.cmake 的 #980 第八批 tst_stratigraphy_service_batch。
add_paleo_test(tst_stratigraphy_editing LIBS paleo_io paleo_services_preview paleo_services_runtime paleo_services_stratigraphy paleo_ui_stratigraphy paleo_ui_theme paleo_ui_wellcomposite paleo_ui_wellsection paleo_workflow_stratigraphy paleo_workflow paleo_services)

add_paleo_test(tst_stratigraphy_quick_workflow LIBS Paleo::paleo_stratigraphy_service Qt6::Core)

add_paleo_test(tst_stratigraphy_time_depth_selection LIBS Paleo::paleo_stratigraphy_service Qt6::Core)

add_paleo_test(tst_stratigraphy_storage LIBS Paleo::paleo_stratigraphy_service Qt6::Core)

target_include_directories(tst_stratigraphy_storage PRIVATE vendor/Data_service/src)
target_link_libraries(tst_stratigraphy_storage PRIVATE Qt6::Sql)
add_paleo_test(tst_stratigraphy_model LIBS paleo_workflow_stratigraphy paleo_services)

# P2i：stratigraphy UI 源已迁 paleo_ui_stratigraphy
# E8-1：stratigraphysectionview* → paleo_ui_wellsection（cmake/extra-ui-wellsection.cmake）；stratigraphypage* 页壳仍留 paleo_ui
# stratigraphyworkflow_preview 已随 E7 #1193 归 paleo_workflow_stratigraphy，不再 target_sources 进 paleo_workflow

# tst_seismic_index 的 Paleo::paleo_data_service 链接已并入 #980 第四十三批 runner LIBS。

# 地震层段体系（docs/STRATIGRAPHIC_SUBINTERVALS.md）：选择/分类值类型 + Data Service 适配
target_sources(paleo_domain_obj PRIVATE src/domain/stratigraphicunit.cpp)
target_sources(paleo_services_core_obj PRIVATE )
add_paleo_test(tst_stratigraphic_intervals LIBS paleo_services paleo_linkage)

# 层段砂地比 / 井相 / 地震相成果与编图证据（docs/STRATIGRAPHIC_SUBINTERVALS.md §井相地震相）
target_sources(paleo_domain_obj PRIVATE src/domain/subintervalfacies.cpp)
target_sources(paleo_services_core_obj PRIVATE )
# P3h：ops 源已迁 paleo_workflow_ops
# P3h：ops 源已迁 paleo_workflow_ops
# P3d：seismic workflow 源已迁 paleo_workflow_seismic
add_paleo_test(tst_dataservice_framework LIBS Paleo::paleo_data_service Qt6::Core Qt6::Sql)
add_paleo_test(tst_dataservice_preferences LIBS Paleo::paleo_data_service Qt6::Core Qt6::Sql)
add_paleo_test(tst_dataservice_gridtile LIBS Paleo::paleo_data_service Qt6::Core Qt6::Sql)
target_include_directories(tst_dataservice_gridtile PRIVATE vendor/Data_service/src)

add_paleo_test(tst_dataservice_wellbores LIBS Paleo::paleo_data_service Qt6::Core Qt6::Sql)
