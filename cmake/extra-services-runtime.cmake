# P4b：paleo_services_runtime —— 任务/错误/命令与快捷键治理生产 STATIC 切分。

add_library(paleo_services_runtime STATIC)

target_sources(paleo_services_runtime PRIVATE
  src/services/jobrunner.cpp
  src/services/paleotaskservice.cpp
  src/services/errorhub.cpp
  src/services/shortcutregistry.cpp
)

target_sources(paleo_services_runtime PRIVATE
  src/services/jobrunner.h
  src/services/jobrunner_types.h
  src/services/paleotaskservice.h
  src/services/errorhub.h
  src/services/shortcutregistry.h
)


# P4b：巨库吸干
target_sources(paleo_services_runtime PRIVATE
  src/services/crashreport.cpp
  src/services/toolavailability.cpp
  src/services/startuptrace.cpp
  src/services/synctaskexecutor.cpp
)
target_sources(paleo_services_runtime PRIVATE
  src/services/crashreport.h
  src/services/toolavailability.h
  src/services/startuptrace.h
  src/services/synctaskexecutor.h
)

# P4c：巨库吸干
target_sources(paleo_services_runtime PRIVATE
)
target_sources(paleo_services_runtime PRIVATE
)
target_include_directories(paleo_services_runtime PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_runtime
  PUBLIC
    paleo_domain
    paleo_store
    paleo_io
    Qt6::Core
)

# services_core 的影像 LOD 等低层共享实现使用任务服务；runtime 不再反向依赖 core。
target_link_libraries(paleo_services_core PUBLIC paleo_services_runtime)

target_link_libraries(paleo_services INTERFACE paleo_services_runtime)

