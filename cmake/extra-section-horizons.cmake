target_sources(paleo_domain PRIVATE src/domain/wellsection_horizons.cpp)
target_sources(paleo_services PRIVATE src/services/seismicsectionhorizons.cpp src/services/wellsectioncorrelation.cpp)
# C2a：seismicsection_horizons/welltracks → paleo_ui_seismic
# E8-1：wellsection_horizons → paleo_ui_wellsection（cmake/extra-ui-wellsection.cmake）
add_paleo_test(tst_dataservice_sectionhorizons LIBS Paleo::paleo_data_service Qt6::Core)
# paleo_ui_link_reason: 依赖 datapreview/previewsectionpanel 与 wellsectionpanel（仍在裸 paleo_ui）
add_paleo_test(tst_sectionhorizons LIBS paleo_ui paleo_workflow Paleo::paleo_data_service)
