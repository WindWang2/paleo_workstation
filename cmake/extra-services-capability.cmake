# services capability 注册表是高层投影：它汇总各特征库的 algorithm/capability
# 契约，因此必须位于 runtime/well/seismic/python 特征库之上，不能让低层 runtime
# 反向依赖这些库。

add_library(paleo_services_projectdata STATIC)

target_sources(paleo_services_projectdata PRIVATE
  src/services/crossplotsources.cpp
  src/services/projectdata.cpp
  src/services/projectdata_relation.cpp
  src/services/projectdata_timedepth.cpp
  src/services/projectdatafactors.cpp
  src/services/projectdeviationsurvey.cpp
)

target_include_directories(paleo_services_projectdata PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_projectdata
  PUBLIC
    paleo_services_core
    paleo_services_well
    paleo_services_stratigraphy
    paleo_domain
    paleo_seismic_sbm_facade
    paleo_store
    paleo_io
    Qt6::Core
)

target_link_libraries(paleo_services INTERFACE paleo_services_projectdata)

add_library(paleo_services_capability INTERFACE)
add_library(paleo_services_capability_obj OBJECT)

target_sources(paleo_services_capability_obj PRIVATE
  src/services/wellclustercapabilityspec.cpp
  src/services/petrophyscapabilityspec.cpp
  src/services/curveexpressioncapabilityspec.cpp
  src/services/traceinversioncapabilityspec.cpp
  src/services/synthetictracecapabilityspec.cpp
  src/services/pythonseismictracespec.cpp
  src/services/pythontableoutputspec.cpp
  src/services/pythonnumerictablespec.cpp
  src/services/pythongeneratedspec.cpp
  src/services/pythongeneratedoutputspec.cpp
  src/services/pythonanalysiscapabilityspec.cpp
  src/services/commandspec.cpp
  src/services/algorithmcontract.cpp
  src/services/algoparamschema.cpp
  src/services/algorithmspec.cpp
  src/services/algorithmspec_pilots.cpp
  src/services/algorithmspec_tile.cpp
  src/services/algorithmspec_unitonnx.cpp
  src/services/capabilitydescription.cpp
  src/services/capabilityspec.cpp
  src/services/geostaticapabilityspec.cpp
  src/services/pythoncapabilityspec.cpp
  src/services/unitonnxcapabilityspec.cpp
)

target_sources(paleo_services_capability_obj PRIVATE
  src/services/capabilitydescription.h
  src/services/wellclustercapabilityspec.h
  src/services/petrophyscapabilityspec.h
  src/services/curveexpressioncapabilityspec.h
  src/services/traceinversioncapabilityspec.h
  src/services/synthetictracecapabilityspec.h
  src/services/pythonseismictracespec.h
  src/services/pythontableoutputspec.h
  src/services/pythonnumerictablespec.h
  src/services/pythongeneratedspec.h
  src/services/pythongeneratedoutputspec.h
  src/services/pythonanalysiscapabilityspec.h
  src/services/commandspec.h
  src/services/capabilityspec.h
  src/services/geostaticapabilityspec.h
  src/services/pythoncapabilityspec.h
  src/services/unitonnxcapabilityspec.h
)

target_include_directories(paleo_services_capability_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_capability_obj
  PUBLIC
    paleo_services_core_obj
    paleo_algorithms_qgs_obj
    paleo_services_pythonanalysis_obj
    paleo_services_pythonruntime_obj
    paleo_domain
    paleo_store_obj
    paleo_io_obj
    Qt6::Core
)

target_link_libraries(paleo_services INTERFACE paleo_services_capability)
