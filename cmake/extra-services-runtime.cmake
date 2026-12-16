# P4b：paleo_services_runtime —— 任务/错误/命令与快捷键治理生产 STATIC 切分。

# 任务基础设施是服务层最低公共底座；runtime 的命令/快捷键治理在上层依赖它。
target_sources(paleo_services_core PRIVATE
  src/services/jobrunner.cpp
  src/services/paleotaskservice.cpp
  src/services/jobrunner.h
  src/services/jobrunner_types.h
  src/services/paleotaskservice.h
)

add_library(paleo_services_runtime STATIC)

target_sources(paleo_services_runtime PRIVATE
  src/services/errorhub.cpp
  src/services/shortcutregistry.cpp
  src/services/commandspec.cpp
)

target_sources(paleo_services_runtime PRIVATE
  src/services/errorhub.h
  src/services/shortcutregistry.h
  src/services/commandspec.h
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
    paleo_services_core
    paleo_domain
    paleo_store
    paleo_io
    Qt6::Core
)

target_link_libraries(paleo_services INTERFACE paleo_services_runtime)

