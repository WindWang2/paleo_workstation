# Well sections reuse the engine and keep model / workflow / view dependencies separate.
target_sources(paleo_domain PRIVATE src/domain/seismic/sectiongeometry.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/sectionworkbench.cpp)
target_sources(paleo_services PRIVATE src/services/timedepthalignment.cpp)
target_sources(paleo_services PRIVATE src/services/wellpathpositions.cpp)
target_sources(paleo_services PRIVATE src/services/sectionwellgeometry.cpp)
target_sources(paleo_services PRIVATE src/services/projectdeviationsurvey.cpp)
target_sources(paleo_services PRIVATE src/services/seismicwelltrace.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/inversionwaveletpath.cpp src/workflow/inversionnative.cpp src/workflow/inversionnativestream.cpp)
target_sources(paleo_algorithms PRIVATE src/algorithms/inversion/volumestream.cpp)
# C2a：timedepthalignmentdialog / sectionsetupdialog* → paleo_ui_seismic；壳侧粘合留 paleo_ui
target_sources(paleo_ui PRIVATE src/ui/paleomainwindow_timedepth.cpp)
target_sources(paleo_ui PRIVATE src/ui/paleomainwindow_sections.cpp)
add_paleo_test(tst_sections_alignment LIBS paleo_ui_seismic)
add_paleo_test(tst_timedepthalignment LIBS paleo_ui_seismic Paleo::paleo_data_service)
# paleo_ui_link_reason: 测例调用 PaleoTheme::ensureApplicationFonts/bodyFont（符号在 paleo_ui）
add_paleo_test(tst_deviatedseismic LIBS paleo_ui paleo_workflow Paleo::paleo_data_service)
add_paleo_test(tst_inversion_native LIBS paleo_workflow Paleo::paleo_data_service)
