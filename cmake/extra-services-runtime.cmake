# P4b：paleo_services_runtime —— 任务/错误/命令与快捷键治理生产 STATIC 切分。

add_library(paleo_services_runtime INTERFACE)
add_library(paleo_services_runtime_obj OBJECT)

target_sources(paleo_services_runtime_obj PRIVATE
  src/services/jobrunner.cpp
  src/services/paleotaskservice.cpp
  src/services/errorhub.cpp
  src/services/shortcutregistry.cpp
)

target_sources(paleo_services_runtime_obj PRIVATE
  src/services/jobrunner.h
  src/services/jobrunner_types.h
  src/services/paleotaskservice.h
  src/services/errorhub.h
  src/services/shortcutregistry.h
)


# P4b：巨库吸干
target_sources(paleo_services_runtime_obj PRIVATE
  src/services/crashreport.cpp
  src/services/toolavailability.cpp
  src/services/startuptrace.cpp
  src/services/synctaskexecutor.cpp
)
target_sources(paleo_services_runtime_obj PRIVATE
  src/services/crashreport.h
  src/services/toolavailability.h
  src/services/startuptrace.h
  src/services/synctaskexecutor.h
)

# P4c：巨库吸干
target_sources(paleo_services_runtime_obj PRIVATE
  src/services/faciesdisplaysettings.cpp
)
target_sources(paleo_services_runtime_obj PRIVATE
  src/services/faciesdisplaysettings.h
  src/services/futuretask.h
  src/services/agentnavigationaccess.h
  src/services/canonicalfilepath.h
  src/services/fspathutils.h
  src/services/dataopsstores.h
  src/services/jsonsidecar.h
  src/services/mapobservationcontract.h
  src/services/parallelfor.h
  src/services/result.h
  src/services/singlefactordef.h
  src/services/workerexceptionsink.h
)
target_include_directories(paleo_services_runtime_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_runtime_obj
  PUBLIC
    paleo_domain
    paleo_store_obj
    paleo_io_obj
    Qt6::Core
)

# services_core 的影像 LOD 等低层共享实现使用任务服务；runtime 不再反向依赖 core。
target_link_libraries(paleo_services_core_obj PUBLIC paleo_services_runtime_obj)

target_link_libraries(paleo_services INTERFACE paleo_services_runtime)

# #980 第四十五批：8 个算法/catalog/命令/崩溃/采样/能力/脚本作用域/快捷键
# services QTest 共享一个 runner；ctest 名称、逐项进程、输出文件、沙箱与 label
# 不变，只是不再重复链接 8 份 paleo_services 静态闭包。合并资格：测试类名唯一；
# helper 均在 anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/
# applicationFilePath 夹具依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。
# tst_errorhub_storm 因 RUN_SERIAL 压力属性保持独立；tst_horizontracksvc 因同一源
# 另编 perf lane 保持独立。
add_paleo_test_batch(tst_services_infra_contract_batch
  MODULE services
  LIBS paleo_services
  TESTS
    tst_algorithm_contract
    tst_cataloghealth
    tst_commandregistry
    tst_crashreport
    tst_crossplot_samples
    tst_i5_capabilitydescription
    tst_scriptprocessscope
    tst_shortcutregistry
  SOURCES
    tests/services/tst_algorithm_contract.cpp
    tests/services/tst_cataloghealth.cpp
    tests/services/tst_commandregistry.cpp
    tests/services/tst_crashreport.cpp
    tests/services/tst_crossplot_samples.cpp
    tests/services/tst_i5_capabilitydescription.cpp
    tests/services/tst_scriptprocessscope.cpp
    tests/services/tst_shortcutregistry.cpp)

