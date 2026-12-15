# P4：paleo_services_seismic —— 地震任务/数据访问生产 STATIC 切分。

add_library(paleo_services_seismic STATIC)

target_sources(paleo_services_seismic PRIVATE
  src/services/agentseismic3ddisplayaccess.h
  src/services/agentseismic3ddisplaycontract.cpp
  src/services/agentseismic3ddisplaycontract.h
  src/services/capabilityseismicinput.cpp
  src/services/pythonseismictracespec.cpp
  src/services/seismicclusterlabels.cpp
  src/services/seismicdataaccess.cpp
  src/services/seismicdataprojection.cpp
  src/services/seismichorizoncluster.cpp
  src/services/seismichorizonscatter.cpp
  src/services/seismiclinecache.cpp
  src/services/seismicmapping.cpp
  src/services/seismicsectionhorizons.cpp
  src/services/seismictaskservice.cpp
  src/services/seismictaskservice_attr.cpp
  src/services/seismictaskservice_data.cpp
  src/services/seismictaskservice_interp.cpp
  src/services/seismictaskservice_slice.cpp
  src/services/seismictaskservice_transcode.cpp
  src/services/seismictaskservice_viz.cpp
  src/services/seismicunitinput.cpp
  src/services/seismicwelltrace.cpp
  src/services/seismicworkspacepaths.cpp
)

target_sources(paleo_services_seismic PRIVATE
  src/services/seismictaskservice.h
)

target_include_directories(paleo_services_seismic PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_seismic
  PUBLIC
    paleo_io
    paleo_store
    paleo_domain
    paleo_algorithms
    Qt6::Core
)

target_link_libraries(paleo_services PUBLIC paleo_services_seismic)
