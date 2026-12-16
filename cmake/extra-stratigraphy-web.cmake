# Stratigraphy Web-compatible numeric kernel and golden tests.
target_sources(paleo_store PRIVATE src/metadata/stratigraphywebstore.cpp)
# stratigraphy web/adapter/crosswell workflow 源已迁 paleo_workflow_stratigraphy
# （见 cmake/extra-workflow-stratigraphy.cmake / E7）。
target_sources(paleo_ui PRIVATE src/ui/pages/stratigraphypage_web.cpp)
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

# #980 第七批：numeric/cluster/spatial/sequence/crosswell/real 六个算法核测试
# 集中登记在 cmake/paleo-tests.cmake 的 tst_stratigraphy_web_algorithms_batch；
# 此处不再重复链接六份相同闭包。

add_paleo_test(tst_stratigraphy_web_store LIBS paleo_store Qt6::Sql)

add_paleo_test(tst_stratigraphy_web_adapter
  LIBS paleo_workflow_stratigraphy paleo_algorithms Paleo::paleo_stratigraphy_service Qt6::Core)

add_paleo_test(tst_stratigraphy_web_workflow
  LIBS paleo_workflow_stratigraphy paleo_algorithms paleo_services Paleo::paleo_stratigraphy_service Paleo::paleo_data_service Qt6::Sql Qt6::Widgets)
