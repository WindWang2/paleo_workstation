# P7：paleo_qgis_layout
# 只下行依赖 paleo_qgis_map；INTERFACE paleo_qgis 聚合。

add_library(paleo_qgis_layout INTERFACE)
add_library(paleo_qgis_layout_obj OBJECT)

target_sources(paleo_qgis_layout_obj PRIVATE
  src/qgis/qgislayoutservice.cpp
  src/qgis/geologicalmaplayout.cpp
  src/qgis/layoutexport.cpp
  src/qgis/standardelements.cpp
  src/qgis/mapbooklayout.cpp
)

target_sources(paleo_qgis_layout_obj PRIVATE
  src/qgis/qgislayoutservice.h
  src/qgis/geologicalmaplayout.h
  src/qgis/layoutexport.h
  src/qgis/standardelements.h
  src/qgis/mapbooklayout.h
  src/qgis/mapbookrender.h
)

target_include_directories(paleo_qgis_layout_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_qgis_layout_obj
  PUBLIC
    paleo_qgis_map_obj
    paleo_store
    paleo_io
    Qt6::Core
)

target_link_libraries(paleo_qgis INTERFACE paleo_qgis_layout)

