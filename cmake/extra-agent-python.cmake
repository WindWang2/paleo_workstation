# Optional, out-of-process Agent Python. No Python application code is installed.
file(SHA256 "${CMAKE_SOURCE_DIR}/vendor/agent-python/runtime.lock.json" _paleo_python_lock_sha)
file(SHA256 "${CMAKE_SOURCE_DIR}/vendor/agent-python/templates/summary.py" _paleo_python_summary_sha)
file(SHA256 "${CMAKE_SOURCE_DIR}/vendor/agent-python/templates/well_quality.py" _paleo_delivery_quality_sha)
file(SHA256 "${CMAKE_SOURCE_DIR}/vendor/agent-python/templates/attribute_correlation.py" _paleo_delivery_correlation_sha)
add_library(paleo_services_pythonruntime INTERFACE)
add_library(paleo_services_pythonruntime_obj OBJECT
  src/services/pythonruntime.cpp
  src/services/pythonruntime_probe.cpp)
target_sources(paleo_services_pythonruntime_obj PRIVATE
  src/services/pythondelivery.cpp src/services/pythondelivery_manifest.cpp
  src/services/pythondelivery_files.cpp src/services/pythondelivery_store.cpp)
target_sources(paleo_services_pythonruntime_obj PRIVATE
  src/services/pythonenvironmentconfig.cpp src/services/pythonenvironmentconfig_io.cpp
  src/services/pythonenvironmentconfig_validate.cpp src/services/pythonenvironmentregistry.cpp)
set_property(SOURCE "${CMAKE_SOURCE_DIR}/src/services/pythondelivery_manifest.cpp" APPEND PROPERTY COMPILE_DEFINITIONS
  PALEO_DELIVERY_SUMMARY_SHA="${_paleo_python_summary_sha}"
  PALEO_DELIVERY_QUALITY_SHA="${_paleo_delivery_quality_sha}"
  PALEO_DELIVERY_CORRELATION_SHA="${_paleo_delivery_correlation_sha}")
# 离线部署工具只依赖 Qt6::Core 的最小闭包：环境/交付源独立编译进本 exe，
# 不链 paleo_runtime DLL（DLL 化后 paleo_services_pythonruntime INTERFACE 会
# 拖入整条 QGIS/GDAL 栈）。目标名不带 paleo_ 前缀：源码 owner 仍是
# paleo_services_pythonruntime_obj（module-sources 单一归属，不重复登记）。
add_library(pythonenv_core_obj OBJECT
  src/services/pythonruntime.cpp
  src/services/pythonruntime_probe.cpp
  src/services/pythondelivery.cpp src/services/pythondelivery_manifest.cpp
  src/services/pythondelivery_files.cpp src/services/pythondelivery_store.cpp
  src/services/pythonenvironmentconfig.cpp src/services/pythonenvironmentconfig_io.cpp
  src/services/pythonenvironmentconfig_validate.cpp src/services/pythonenvironmentregistry.cpp
  src/services/pythoninputbundle.cpp src/services/pythonprocess.cpp
  src/services/pythonsandboxprovider.cpp src/services/pythontrustedreadiness.cpp)
if(WIN32)
  target_sources(pythonenv_core_obj PRIVATE
    src/services/pythonprocess_windows.cpp src/services/pythonprocess_windows_job.cpp
    src/services/pythonprocess_windows_launch.cpp src/services/pythonsandbox_windows.cpp
    src/services/pythonsandbox_windows_security.cpp src/services/pythonsandbox_windows_journal.cpp
    src/services/pythonsandbox_windows_snapshot.cpp src/services/pythonsandbox_windows_view.cpp
    src/services/pythonsandbox_windows_view_logic.cpp)
  target_link_libraries(pythonenv_core_obj PRIVATE advapi32 ole32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND Qt6_VERSION VERSION_GREATER_EQUAL "6.7")
  target_sources(pythonenv_core_obj PRIVATE
    src/services/pythonprocess_linux.cpp src/services/pythonprocess_linux_helpers.cpp
    src/services/pythonsandbox_linux.cpp src/services/pythonsandbox_linux_image.cpp)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_sources(pythonenv_core_obj PRIVATE src/services/pythonprocess_linux_unsupported.cpp)
endif()
if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR Qt6_VERSION VERSION_LESS "6.7")
  target_sources(pythonenv_core_obj PRIVATE src/services/pythonsandbox_linux_unsupported.cpp)
endif()
target_include_directories(pythonenv_core_obj PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(pythonenv_core_obj PUBLIC Qt6::Core)
add_executable(paleo_python_environment EXCLUDE_FROM_ALL src/app/pythonenvironment_main.cpp)
target_link_libraries(paleo_python_environment PRIVATE pythonenv_core_obj)
if(NOT WIN32)
  set_target_properties(paleo_python_environment PROPERTIES
    INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
    INSTALL_RPATH_USE_LINK_PATH FALSE)
endif()
install(TARGETS paleo_python_environment RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  COMPONENT AgentPythonDeployment EXCLUDE_FROM_ALL)
target_sources(paleo_services_pythonruntime_obj PRIVATE src/services/pythoninputbundle.cpp src/services/pythonprocess.cpp
  src/services/pythonsandbox_windows.cpp)
if(WIN32)
  target_sources(paleo_services_pythonruntime_obj PRIVATE src/services/pythonprocess_windows.cpp
    src/services/pythonprocess_windows_job.cpp src/services/pythonprocess_windows_launch.cpp
    src/services/pythonsandbox_windows_security.cpp src/services/pythonsandbox_windows_journal.cpp
    src/services/pythonsandbox_windows_snapshot.cpp)
  target_link_libraries(paleo_services_pythonruntime_obj PRIVATE advapi32 ole32)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND Qt6_VERSION VERSION_GREATER_EQUAL "6.7")
  target_sources(paleo_services_pythonruntime_obj PRIVATE src/services/pythonprocess_linux.cpp src/services/pythonprocess_linux_helpers.cpp
    src/services/pythonsandbox_linux.cpp src/services/pythonsandbox_linux_image.cpp)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_sources(paleo_services_pythonruntime_obj PRIVATE src/services/pythonprocess_linux_unsupported.cpp)
endif()

if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR Qt6_VERSION VERSION_LESS "6.7")
  target_sources(paleo_services_pythonruntime_obj PRIVATE src/services/pythonsandbox_linux_unsupported.cpp)
endif()

# P4b：巨库吸干
target_sources(paleo_services_pythonruntime_obj PRIVATE
  src/services/pythonenv.cpp
  src/services/pythonrepl.cpp
  src/services/scriptprocessscope.cpp
  src/services/scriptprotocol.cpp
  src/services/scriptrunner.cpp
)
target_sources(paleo_services_pythonruntime_obj PRIVATE
  src/services/pythonenv.h
  src/services/pythonrepl.h
  src/services/scriptprocessscope.h
  src/services/scriptprotocol.h
  src/services/scriptrunner.h
)

target_sources(paleo_services_pythonruntime_obj PRIVATE
  src/services/pythonnumerictable.h
  src/services/pythonsandbox.h
  src/services/pythonseismictrace.h
)
target_include_directories(paleo_services_pythonruntime_obj PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(paleo_services_pythonruntime_obj PUBLIC paleo_domain Paleo::paleo_data_service Qt6::Core)
set_property(SOURCE "${CMAKE_SOURCE_DIR}/src/services/pythonruntime.cpp" APPEND PROPERTY COMPILE_DEFINITIONS
  PALEO_AGENT_PYTHON_SOURCE_LOCK_SHA="${_paleo_python_lock_sha}")
# pythoncapabilityspec.cpp 归属 extra-domain-core.cmake（晚于本文件加载），
# 但 summary.py 摘要在本文件顶部统一计算，保留在此注入避免重复读取。
set_property(SOURCE "${CMAKE_SOURCE_DIR}/src/services/pythoncapabilityspec.cpp" APPEND PROPERTY COMPILE_DEFINITIONS
  PALEO_AGENT_PYTHON_SUMMARY_SHA="${_paleo_python_summary_sha}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/vendor/agent-python/runtime.lock.json"
  "${CMAKE_SOURCE_DIR}/vendor/agent-python/templates/summary.py")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/vendor/agent-python/templates/well_quality.py"
  "${CMAKE_SOURCE_DIR}/vendor/agent-python/templates/attribute_correlation.py")
target_link_libraries(paleo_services INTERFACE paleo_services_pythonruntime)
# #980 第四十二批：2 个 Python delivery/sandbox-readiness services QTest
# 共享一个 runner；ctest 名称、逐项进程、输出文件、沙箱与 label 不变，
# 只是不再重复链接 2 份 paleo_services_pythonruntime 静态闭包。合并资格：测试
# 类名唯一；helper 均在 anonymous namespace 或类/函数局部；无 QFINDTESTDATA/
# __FILE__/applicationFilePath 夹具依赖、perf/RUN_SERIAL 属性或自定义 main。
# PALEO_DELIVERY_SOURCE_ROOT compile definition 在 runner 上原样保留。
add_paleo_test_batch(tst_python_delivery_services_batch
  MODULE services_pythonruntime
  LIBS paleo_services_pythonruntime Qt6::Concurrent
  TESTS
    tst_pythondelivery
    tst_pythonsandboxreadiness
  SOURCES
    tests/services/tst_pythondelivery.cpp
    tests/services/tst_pythonsandboxreadiness.cpp)
target_compile_definitions(tst_python_delivery_services_batch PRIVATE
  PALEO_DELIVERY_SOURCE_ROOT="${CMAKE_SOURCE_DIR}")
add_paleo_test(tst_pythonenvironmentconfig LIBS paleo_services_pythonruntime MODULE services_pythonruntime)
add_paleo_test(tst_pythonenvironmentoperation LIBS paleo_workflow MODULE workflow)
add_paleo_test(tst_pythonenvironmentcontroller LIBS paleo_workflow MODULE workflow)
add_paleo_test(tst_pythonprocess LIBS paleo_services_pythonruntime MODULE services_pythonruntime)
# #980 第三十九批：4 个 Python runtime/input/readiness/journal services QTest
# 共享一个 runner；ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再
# 重复链接 4 份 paleo_services_pythonruntime 静态闭包。合并资格：测试类名唯一；
# helper 均在 anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/
# applicationFilePath 夹具依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_pythonruntime_services_batch
  MODULE services_pythonruntime
  LIBS paleo_services_pythonruntime
  TESTS
    tst_pythonruntime
    tst_pythoninputbundle
    tst_pythontrustedreadiness
    tst_pythonsandbox_view_journal
  SOURCES
    tests/services/tst_pythonruntime.cpp
    tests/services/tst_pythoninputbundle.cpp
    tests/services/tst_pythontrustedreadiness.cpp
    tests/services/tst_pythonsandbox_view_journal.cpp)
if(WIN32)
  add_paleo_test(tst_python_windows_sandbox LIBS paleo_services_pythonruntime MODULE services_pythonruntime)
  # AppContainer profiles are registered in the native user hive by Windows.
  # These probes use the real profile; neither suite uses application QSettings.
  set_property(TEST tst_pythonruntime tst_python_windows_sandbox APPEND PROPERTY
    ENVIRONMENT_MODIFICATION "PALEO_TEST_REGISTRY_HIVE=set:native")
  target_link_libraries(tst_python_windows_sandbox PRIVATE ws2_32)
else()
endif()
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND Qt6_VERSION VERSION_GREATER_EQUAL "6.7")
  add_paleo_test(tst_pythonsandbox_linux LIBS paleo_services_pythonruntime MODULE services_pythonruntime)
else()
endif()
option(PALEO_TEST_PYTHON_LINUX_NATIVE "Register native Linux sandbox acceptance with an explicit locked fixture" OFF)
set(PALEO_TEST_PYTHON_LINUX_NATIVE_ROOT "" CACHE PATH "Native acceptance runtime generation root")
set(PALEO_TEST_PYTHON_LINUX_NATIVE_SHA256 "" CACHE STRING "Host-approved native acceptance manifest SHA-256")
if(PALEO_TEST_PYTHON_LINUX_NATIVE)
  if(NOT CMAKE_SYSTEM_NAME STREQUAL "Linux" OR Qt6_VERSION VERSION_LESS "6.7")
    message(FATAL_ERROR "Native Linux sandbox acceptance requires Linux and Qt >= 6.7")
  endif()
  string(LENGTH "${PALEO_TEST_PYTHON_LINUX_NATIVE_SHA256}" _paleo_native_sha_length)
  if(NOT IS_DIRECTORY "${PALEO_TEST_PYTHON_LINUX_NATIVE_ROOT}" OR
      NOT _paleo_native_sha_length EQUAL 64 OR NOT PALEO_TEST_PYTHON_LINUX_NATIVE_SHA256 MATCHES "^[0-9a-f]+$")
    message(FATAL_ERROR "Native Linux sandbox acceptance requires a runtime directory and host SHA-256")
  endif()
  add_paleo_test(tst_pythonsandbox_linux_native LIBS paleo_services_pythonruntime MODULE services_pythonruntime)
  set_property(TEST tst_pythonsandbox_linux_native APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PYTHON_LINUX_NATIVE_ROOT=${PALEO_TEST_PYTHON_LINUX_NATIVE_ROOT}"
    "PALEO_TEST_PYTHON_LINUX_NATIVE_SHA256=${PALEO_TEST_PYTHON_LINUX_NATIVE_SHA256}")
endif()
target_compile_definitions(tst_pythonprocess PRIVATE PALEO_PROCESS_FIXTURE_PYTHON="${PALEO_PYTHON3}")
if(PALEO_PYTHON3)
  add_test(NAME agent_python_supply COMMAND ${PALEO_PYTHON3} ${CMAKE_SOURCE_DIR}/tools/check_agent_python_runtime.py)
  add_test(NAME agent_python_supply_selftest COMMAND ${PALEO_PYTHON3} ${CMAKE_SOURCE_DIR}/tools/check_agent_python_runtime.py --selftest)
  add_test(NAME agent_python_delivery COMMAND ${PALEO_PYTHON3} ${CMAKE_SOURCE_DIR}/tools/check_agent_python_delivery.py)
  add_test(NAME agent_python_delivery_selftest COMMAND ${PALEO_PYTHON3} ${CMAKE_SOURCE_DIR}/tools/check_agent_python_delivery.py --selftest)
  set_tests_properties(agent_python_supply agent_python_supply_selftest agent_python_delivery agent_python_delivery_selftest PROPERTIES
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    ENVIRONMENT "PYTHONUTF8=1;PYTHONDONTWRITEBYTECODE=1")
endif()

# ==== absorbed from cmake/extra-python-scripting.cmake ====
# Python 脚本面（方向68：脚本运行服务 / JSON 行协议 / REPL 会话桥 / 控制台面板 / 结果落地通道）。
# 契约与示例：tools/reference/scripts/README.md。
# PR-3.2: paleomainwindow_attach_python.cpp -> paleo_ui_shell_workflow_obj

add_paleo_test(tst_scriptrunner LIBS paleo_services MODULE services)
target_compile_definitions(tst_scriptrunner PRIVATE
  SCRIPT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/scripts")
add_paleo_test(tst_pythonconsole LIBS paleo_services_pythonruntime paleo_ui_pythonconsole paleo_ui_theme paleo_workflow_pythonconsole paleo_workflow paleo_services MODULE services_pythonruntime)
target_compile_definitions(tst_pythonconsole PRIVATE
  SCRIPT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/scripts")
# 方向81：configure 钉了 PALEO_TEST_PYTHON → 两个进程级测试断言 ctest 注入的
# PALEO_PYTHON 就是它且 findBasePython() 选中它（不静默退回 PATH / QSKIP）。
# tst_pythonrepl 已合入 paleo-tests.cmake 的 tst_svcperf_grp_batch（#980）。
if(PALEO_TEST_PYTHON_NORM)
  foreach(_t tst_scriptrunner tst_svcperf_grp_batch)
    target_compile_definitions(${_t} PRIVATE PALEO_TEST_PYTHON="${PALEO_TEST_PYTHON_NORM}")
  endforeach()
endif()
