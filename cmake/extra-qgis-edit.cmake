# P7：paleo_qgis_edit
# 只下行依赖 paleo_qgis_map；INTERFACE paleo_qgis 聚合。

add_library(paleo_qgis_edit STATIC)

target_sources(paleo_qgis_edit PRIVATE
  src/qgis/qgiseditingservice.cpp
  src/qgis/qgisconstrainteditsession.cpp
  src/qgis/faciespartitioneditor.cpp
  src/qgis/faciespartitiontool.cpp
  src/qgis/faciesmapboundary.cpp
  src/qgis/topologygesture.cpp
)

target_sources(paleo_qgis_edit PRIVATE
  src/qgis/qgiseditingservice.h
  src/qgis/qgisconstrainteditsession.h
  src/qgis/faciespartitioneditor.h
  src/qgis/faciespartitiontool.h
  src/qgis/faciesmapboundary.h
  # layereditrollback.h 属 paleo_qgis_map（P7 窄回滚接口），edit 经 PUBLIC 链入即可
  src/qgis/constraintcrs.h
  src/qgis/faciespartitionstate.h
  src/qgis/mappingfeatureidentity.h
  src/qgis/topologygesture.h
)

target_include_directories(paleo_qgis_edit PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_qgis_edit
  PUBLIC
    paleo_qgis_map
    paleo_store
    paleo_domain
    Qt6::Core
)

target_link_libraries(paleo_qgis INTERFACE paleo_qgis_edit)

