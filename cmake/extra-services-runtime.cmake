# P4b：paleo_services_runtime —— 任务/错误/命令与快捷键治理生产 STATIC 切分。

add_library(paleo_services_runtime STATIC)

target_sources(paleo_services_runtime PRIVATE
  src/services/jobrunner.cpp
  src/services/paleotaskservice.cpp
  src/services/errorhub.cpp
  src/services/shortcutregistry.cpp
  src/services/commandspec.cpp
)

target_sources(paleo_services_runtime PRIVATE
  src/services/jobrunner.h
  src/services/jobrunner_types.h
  src/services/paleotaskservice.h
  src/services/errorhub.h
  src/services/shortcutregistry.h
  src/services/commandspec.h
)

target_include_directories(paleo_services_runtime PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_runtime
  PUBLIC
    paleo_domain
    paleo_store
    paleo_io
    Qt6::Core
)

target_link_libraries(paleo_services PUBLIC paleo_services_runtime)

