# P6：paleo_algorithms_qgs —— 依赖 Qgs 头的算法适配 TU。
# 纯数值核留 paleo_algorithms。QGIS 头经 paleo_deps→paleo_qgis_core_deps 提供，
# 不链 paleo_qgis STATIC，避免 paleo_algorithms_qgs ⇄ paleo_qgis ⇄ paleo_services 环。

add_library(paleo_algorithms_qgs STATIC)

target_sources(paleo_algorithms_qgs PRIVATE
  src/algorithms/processingspecs.cpp      # Processing spec/provider/工厂单一绑定表
  src/algorithms/constraintbarriers.cpp
  src/algorithms/distancetransform.cpp
  src/algorithms/faciespolygonize.cpp
  src/algorithms/mincurvature.cpp
  src/algorithms/paleoalgorithms.cpp
  src/algorithms/singlefactor/constraintparse.cpp
  src/algorithms/singlefactor/localdirectionalgorithm.cpp
  src/algorithms/singlefactor/structuralalgorithm.cpp
  src/algorithms/specdrivenalgorithm.cpp
  src/algorithms/welldist.cpp
)

target_sources(paleo_algorithms_qgs PRIVATE
  src/algorithms/constraintbarriers.h
  src/algorithms/paleoalgorithms.h
  src/algorithms/welldistance_internal.h
  src/algorithms/singlefactor/cartographicworkfile.h
  src/algorithms/singlefactor/singlefactor_internal.h
)

target_include_directories(paleo_algorithms_qgs PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_algorithms_qgs
  PUBLIC
    paleo_algorithms
    paleo_domain
    paleo_deps
)

# 与 paleo_algorithms 并列进入 services 闭包（注册/Processing 适配）。
target_link_libraries(paleo_services INTERFACE paleo_algorithms_qgs)
