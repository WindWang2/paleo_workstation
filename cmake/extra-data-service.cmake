# Data_service is the shared structured-data and artifact-catalog backend.
set(PDS_BUILD_DEMO OFF CACHE BOOL "" FORCE)
set(PDS_BUILD_TOOLS OFF CACHE BOOL "" FORCE)
set(PDS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(PDS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(PDS_INSTALL OFF CACHE BOOL "" FORCE)
set(PDS_SEISMIC_ENGINE_TARGET paleo_sbm CACHE STRING "" FORCE)
set(PDS_SEISMIC_INCLUDE_DIR "${CMAKE_SOURCE_DIR}/vendor/sbm/src" CACHE PATH "" FORCE)
add_subdirectory(vendor/Data_service EXCLUDE_FROM_ALL)

target_link_libraries(paleo_store PRIVATE Paleo::paleo_data_service)
target_link_libraries(paleo_qgis PRIVATE Paleo::paleo_data_service)
target_sources(paleo_store PRIVATE src/catalog/areawellprojection.cpp src/catalog/areasourceprojection.cpp
  src/catalog/externalsourceverification.cpp src/catalog/wellavailability.cpp)
add_paleo_test(tst_dataservice LIBS paleo_store paleo_io Paleo::paleo_data_service)
add_paleo_test(tst_dataservice_formats LIBS Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_dataservice_xml LIBS Paleo::paleo_data_service Qt6::Core)
add_paleo_test(tst_dataservice_wellplot LIBS Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_dataservice_seismic LIBS Paleo::paleo_data_service Qt6::Core)
add_paleo_test(tst_dataservice_coordinates LIBS Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_dataservice_hd LIBS paleo_domain Paleo::paleo_data_service)
add_paleo_test(tst_dataservice_batch LIBS paleo_domain Paleo::paleo_data_service)
add_paleo_test(tst_nativeimport LIBS paleo_io paleo_services Paleo::paleo_data_service)

target_sources(paleo_io PRIVATE src/io/nativemodel_prepare.cpp src/io/nativemodel_read.cpp src/io/nativemodel_tables.cpp src/io/wellfileread.cpp)
target_link_libraries(paleo_io PRIVATE Paleo::paleo_data_service)

target_sources(paleo_io PRIVATE src/io/areamodel.cpp src/io/areamodel_crs.cpp
  src/io/areamodel_import.cpp src/io/areamodel_log.cpp src/io/modelhorizonpreview.cpp src/io/areamodel_conventions.cpp)
target_sources(paleo_services PRIVATE src/services/previewdoc_area.cpp src/services/areawellchart.cpp)
target_sources(paleo_services PRIVATE src/services/areainventory.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/projectsetup_area.cpp)
target_sources(paleo_ui PRIVATE src/ui/dialogs/dataserviceimportwizard.cpp)
target_link_libraries(paleo_ui PRIVATE Paleo::paleo_data_service)
add_paleo_test(tst_dataserviceimportwizard LIBS paleo_ui paleo_workflow paleo_io Paleo::paleo_data_service)
target_link_libraries(paleo_services PRIVATE Paleo::paleo_data_service)
target_link_libraries(paleo_workflow PRIVATE Paleo::paleo_data_service)
add_paleo_test(tst_areamodel LIBS paleo_io paleo_services paleo_workflow Paleo::paleo_data_service)
# paleo_ui_link_reason: 依赖 wellsectionpanel（裸 paleo_ui）；地震 canvas 已在 seismic
add_paleo_test(tst_realprojectacceptance LIBS paleo_ui paleo_workflow Paleo::paleo_data_service)
add_paleo_test(tst_modelwellselection LIBS paleo_ui Paleo::paleo_data_service)
target_link_libraries(tst_wellcomposite PRIVATE Paleo::paleo_data_service)

target_sources(paleo_workflow PRIVATE src/workflow/stratigraphyworkflow.cpp src/workflow/stratigraphyworkflow.h)
target_sources(paleo_workflow PRIVATE src/workflow/stratigraphyworkflow_edit.cpp src/workflow/stratigraphyworkflow_versions.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/stratigraphygeometry.cpp src/workflow/stratigraphyworkflow_settings.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/stratigraphyworkflow_templates.cpp)
target_link_libraries(paleo_workflow PRIVATE Paleo::paleo_stratigraphy_service)
target_sources(paleo_ui PRIVATE src/ui/pages/stratigraphypage.cpp src/ui/pages/stratigraphypage.h)
target_sources(paleo_ui PRIVATE src/ui/pages/stratigraphypage_options.cpp)
target_sources(paleo_ui PRIVATE src/ui/pages/stratigraphypage_controls.cpp src/ui/pages/stratigraphypage_editors.cpp)
target_link_libraries(paleo_ui PRIVATE Paleo::paleo_data_service)
target_sources(paleo_ui PRIVATE src/ui/pages/stratigraphypage_settings.cpp)
target_sources(paleo_ui PRIVATE src/ui/pages/stratigraphypage_results.cpp src/ui/pages/stratigraphyresultplot.cpp)
target_sources(paleo_ui PRIVATE src/ui/pages/stratigraphypage_templates.cpp)
target_sources(paleo_ui PRIVATE src/ui/pages/stratigraphypage_view.cpp)

target_sources(paleo_services PRIVATE src/services/stratigraphymodel.cpp)
target_sources(paleo_services PRIVATE src/services/stratigraphyediting.cpp)
target_sources(paleo_services PRIVATE src/services/stratigraphyexport.cpp)
target_link_libraries(paleo_services PRIVATE Paleo::paleo_stratigraphy_service)
add_paleo_test(tst_stratigraphy_editing LIBS paleo_ui paleo_workflow paleo_services Paleo::paleo_stratigraphy_service)

add_paleo_test(tst_stratigraphy_core LIBS Paleo::paleo_stratigraphy_service Qt6::Core)

add_paleo_test(tst_stratigraphy_workflow LIBS Paleo::paleo_stratigraphy_service Qt6::Core)

add_paleo_test(tst_stratigraphy_quick_workflow LIBS Paleo::paleo_stratigraphy_service Qt6::Core)

add_paleo_test(tst_stratigraphy_endpoint_extrapolation LIBS Paleo::paleo_stratigraphy_service Qt6::Core)

add_paleo_test(tst_stratigraphy_template_guidance LIBS Paleo::paleo_stratigraphy_service Qt6::Core)

add_paleo_test(tst_stratigraphy_time_depth_selection LIBS Paleo::paleo_stratigraphy_service Qt6::Core)

add_paleo_test(tst_stratigraphy_storage LIBS Paleo::paleo_stratigraphy_service Qt6::Core)

target_include_directories(tst_stratigraphy_storage PRIVATE vendor/Data_service/src)
target_link_libraries(tst_stratigraphy_storage PRIVATE Qt6::Sql)
add_paleo_test(tst_stratigraphy_model LIBS paleo_workflow paleo_services Paleo::paleo_data_service)

target_sources(paleo_ui PRIVATE src/ui/pages/stratigraphypage_preview.cpp src/ui/wellcomposite/multiwellview_range.cpp)
target_sources(paleo_ui PRIVATE src/ui/pages/stratigraphysectionview.cpp src/ui/pages/stratigraphysectionview.h src/ui/pages/stratigraphysectionview_overlay.cpp src/ui/pages/stratigraphysectionview_links.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/stratigraphyworkflow_preview.cpp)

target_sources(paleo_services PRIVATE src/services/seismicworkspacepaths.cpp src/services/seismicdataaccess.cpp src/services/seismicdataprojection.cpp src/services/seismiclinecache.cpp)
target_sources(paleo_services PRIVATE src/services/seismictaskservice_data.cpp)
target_link_libraries(tst_seismic_index PRIVATE Paleo::paleo_data_service)
target_sources(paleo_services PRIVATE src/services/projectdata_timedepth.cpp src/services/wellreadiness.cpp)

# 地震层段体系（docs/STRATIGRAPHIC_SUBINTERVALS.md）：选择/分类值类型 + Data Service 适配
target_sources(paleo_domain PRIVATE src/domain/stratigraphicunit.cpp)
target_sources(paleo_services PRIVATE src/services/stratigraphicsubintervals.cpp)
add_paleo_test(tst_stratigraphic_intervals LIBS paleo_services paleo_linkage Paleo::paleo_data_service)

# 层段砂地比 / 井相 / 地震相成果与编图证据（docs/STRATIGRAPHIC_SUBINTERVALS.md §井相地震相）
target_sources(paleo_domain PRIVATE src/domain/subintervalfacies.cpp)
target_sources(paleo_services PRIVATE src/services/subintervalfactors.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/analysisresultsync.cpp src/workflow/wellfaciesworkflow_unit.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/analysisframework.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/seismicresultpublisher.cpp)
add_paleo_test(tst_analysisresultsync LIBS paleo_workflow Paleo::paleo_data_service)
add_paleo_test(tst_dataservice_framework LIBS Paleo::paleo_data_service Qt6::Core Qt6::Sql)
add_paleo_test(tst_dataservice_preferences LIBS Paleo::paleo_data_service Qt6::Core Qt6::Sql)
add_paleo_test(tst_dataservice_gridtile LIBS Paleo::paleo_data_service Qt6::Core Qt6::Sql)
target_include_directories(tst_dataservice_gridtile PRIVATE vendor/Data_service/src)
target_link_libraries(tst_wellfacies PRIVATE Paleo::paleo_data_service)
target_link_libraries(tst_factorworkflow PRIVATE Paleo::paleo_data_service)
target_link_libraries(tst_mappingworkbench PRIVATE Paleo::paleo_data_service)
target_link_libraries(paleo PRIVATE Paleo::paleo_data_service)

add_paleo_test(tst_dataservice_wellbores LIBS Paleo::paleo_data_service Qt6::Core Qt6::Sql)
