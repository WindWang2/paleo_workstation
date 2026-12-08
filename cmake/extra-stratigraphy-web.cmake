# Stratigraphy Web-compatible numeric kernel and golden tests.
target_sources(paleo_store PRIVATE src/metadata/stratigraphywebstore.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/stratigraphywebadapter.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/stratigraphywebadapter_anchor.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/stratigraphysectionlinks.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/stratigraphywebworkflow.cpp)
target_sources(paleo_ui PRIVATE src/ui/pages/stratigraphypage_web.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/stratigraphyworkflow_web.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/stratigraphyworkflow_seqref.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/stratigraphyworkflow_sequence.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/stratigraphyworkflow_crosswell.cpp)
target_sources(paleo_algorithms PRIVATE
  src/algorithms/stratigraphy/resample.cpp
  src/algorithms/stratigraphy/filters.cpp
  src/algorithms/stratigraphy/interpolation.cpp
  src/algorithms/stratigraphy/normalize.cpp
  src/algorithms/stratigraphy/dtw.cpp
  src/algorithms/stratigraphy/pace_direction.cpp
  src/algorithms/stratigraphy/clustering.cpp
  src/algorithms/stratigraphy/spatial_partition.cpp
  src/algorithms/stratigraphy/sequence_features.cpp
  src/algorithms/stratigraphy/sequence_engine.cpp
  src/algorithms/stratigraphy/sequence_refinement.cpp
  src/algorithms/stratigraphy/sequence_orchestration.cpp
  src/algorithms/stratigraphy/wavelet.cpp
  src/algorithms/stratigraphy/crosswell.cpp
  src/algorithms/stratigraphy/routing.cpp)

target_link_libraries(paleo_algorithms PUBLIC Paleo::paleo_stratigraphy_core)

add_paleo_test(tst_stratigraphy_web_numeric
  LIBS paleo_algorithms Paleo::paleo_stratigraphy_service Qt6::Core)
target_compile_definitions(tst_stratigraphy_web_numeric PRIVATE
  PALEO_STRATIGRAPHY_WEB_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/stratigraphy-web")

add_paleo_test(tst_stratigraphy_web_cluster
  LIBS paleo_algorithms Paleo::paleo_stratigraphy_service Qt6::Core)
target_compile_definitions(tst_stratigraphy_web_cluster PRIVATE
  PALEO_STRATIGRAPHY_WEB_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/stratigraphy-web")

add_paleo_test(tst_stratigraphy_web_spatial
  LIBS paleo_algorithms Paleo::paleo_stratigraphy_service Qt6::Core)

add_paleo_test(tst_stratigraphy_web_sequence
  LIBS paleo_algorithms Paleo::paleo_stratigraphy_service Qt6::Core)
target_compile_definitions(tst_stratigraphy_web_sequence PRIVATE
  PALEO_STRATIGRAPHY_WEB_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/stratigraphy-web")

add_paleo_test(tst_stratigraphy_web_crosswell
  LIBS paleo_algorithms Paleo::paleo_stratigraphy_service Qt6::Core)
target_compile_definitions(tst_stratigraphy_web_crosswell PRIVATE
  PALEO_STRATIGRAPHY_WEB_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/stratigraphy-web")

add_paleo_test(tst_stratigraphy_web_store LIBS paleo_store Qt6::Sql)

add_paleo_test(tst_stratigraphy_web_adapter
  LIBS paleo_workflow paleo_algorithms Paleo::paleo_stratigraphy_service Qt6::Core)

add_paleo_test(tst_stratigraphy_web_workflow
  LIBS paleo_workflow paleo_algorithms paleo_services Paleo::paleo_stratigraphy_service Paleo::paleo_data_service Qt6::Sql Qt6::Widgets)

add_paleo_test(tst_stratigraphy_web_real
  LIBS paleo_algorithms Paleo::paleo_stratigraphy_service Qt6::Core)
set_tests_properties(tst_stratigraphy_web_real PROPERTIES TIMEOUT 600)
