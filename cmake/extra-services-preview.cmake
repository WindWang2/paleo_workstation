# P4：paleo_services_preview —— PreviewDoc 预览门面生产 STATIC 切分。

add_library(paleo_services_preview STATIC)

target_sources(paleo_services_preview PRIVATE
  src/services/previewdoc.cpp
  src/services/previewdoc_area.cpp
  src/services/previewdoc_catalogquery.cpp
  src/services/previewdoc_survey.cpp
  src/services/previewdoc_xml.cpp
  src/services/previewwellbases.cpp
  src/services/previewwelltops.cpp
)

target_sources(paleo_services_preview PRIVATE
  src/services/previewdoc.h
  src/services/previewdoc_api.h
  src/services/previewdoc_types.h
)

target_include_directories(paleo_services_preview PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_preview
  PUBLIC
    paleo_services_runtime
    paleo_services_well
    paleo_services_projectdata
    paleo_services_core
    paleo_services_seismic
    paleo_io
    paleo_store
    paleo_domain
    Qt6::Core
)

target_link_libraries(paleo_services INTERFACE paleo_services_preview)
