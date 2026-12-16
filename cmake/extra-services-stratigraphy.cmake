# P4d：paleo_services_stratigraphy —— 地层服务生产 STATIC 切分。

add_library(paleo_services_stratigraphy STATIC)

target_sources(paleo_services_stratigraphy PRIVATE
  src/services/analysisunitcontext.cpp
  src/services/stratigraphicsubintervals.cpp
  src/services/stratigraphyediting.cpp
  src/services/stratigraphyexport.cpp
  src/services/stratigraphymodel.cpp
  src/services/subintervalfactors.cpp
)

target_sources(paleo_services_stratigraphy PRIVATE
  src/services/analysisunitcontext.h
  src/services/stratigraphicsubintervals.h
  src/services/stratigraphyediting.h
  src/services/stratigraphyexport.h
  src/services/stratigraphymodel.h
  src/services/subintervalfactors.h
)

target_include_directories(paleo_services_stratigraphy PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_stratigraphy
  PUBLIC
    paleo_domain
    paleo_store
    paleo_io
    paleo_algorithms
    Qt6::Core
)

target_link_libraries(paleo_services INTERFACE paleo_services_stratigraphy)

