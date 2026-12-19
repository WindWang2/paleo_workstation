# Bounded numerical input materialization stays outside the QtCore process/runtime library.
target_sources(paleo_services_pythonruntime_obj PRIVATE src/services/pythontrustedreadiness.cpp)
# tst_pythontrustedreadiness 已并入 extra-agent-python.cmake 的 #980 第三十九批 runner。
file(SHA256 "${CMAKE_SOURCE_DIR}/vendor/agent-python/templates/well_quality.py" _paleo_python_quality_sha)
file(SHA256 "${CMAKE_SOURCE_DIR}/vendor/agent-python/templates/attribute_correlation.py" _paleo_python_correlation_sha)
add_library(paleo_services_pythonanalysis INTERFACE)
add_library(paleo_services_pythonanalysis_obj OBJECT
  src/services/pythonanalysis.cpp src/services/pythonanalysis_materialize.cpp src/services/pythonanalysis_metadata.cpp
  src/services/pythonanalysisreport.cpp src/services/pythonanalysisselection.cpp)
target_include_directories(paleo_services_pythonanalysis_obj PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(paleo_services_pythonanalysis_obj PUBLIC paleo_services_artifactreader_obj paleo_services_pythonruntime_obj paleo_domain Paleo::paleo_data_service Qt6::Core)
set_property(SOURCE "${CMAKE_SOURCE_DIR}/src/services/pythonanalysis.cpp" APPEND PROPERTY COMPILE_DEFINITIONS
  PALEO_AGENT_PYTHON_WELL_QUALITY_SHA="${_paleo_python_quality_sha}"
  PALEO_AGENT_PYTHON_ATTRIBUTE_CORRELATION_SHA="${_paleo_python_correlation_sha}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/vendor/agent-python/templates/well_quality.py"
  "${CMAKE_SOURCE_DIR}/vendor/agent-python/templates/attribute_correlation.py")
target_sources(paleo_services_core_obj PRIVATE )
target_link_libraries(paleo_services INTERFACE paleo_services_pythonanalysis)
target_link_libraries(paleo_ai PUBLIC paleo_services_pythonanalysis)
target_sources(paleo_ai PRIVATE src/ai/chat/pythonanalysistools.cpp)
target_sources(paleo_services_query_obj PRIVATE src/services/projectquery_curves.cpp)
target_sources(paleo_app_agentproviders PRIVATE src/app/pythonanalysiswiring.cpp src/app/pythonenvironmentwiring.cpp)
# P3g：python workflow 源已迁 paleo_workflow_python
# #980 第四十批：3 个 Python analysis core/report/selection services QTest
# 共享一个 runner；ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再
# 重复链接 3 份 Python analysis 静态闭包。合并资格：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 __FILE__/applicationFilePath 夹具依赖、
# perf/RUN_SERIAL 属性或自定义 main。QFINDTESTDATA 以可执行文件所在目录为基准，
# runner 仍在同一构建根目录，路径语义不变。
add_paleo_test_batch(tst_pythonanalysis_services_batch
  MODULE services_pythonanalysis
  LIBS paleo_services_pythonanalysis paleo_ai
  TESTS
    tst_pythonanalysis
    tst_pythonanalysisreport
    tst_pythonanalysisselection
  SOURCES
    tests/services/tst_pythonanalysis.cpp
    tests/services/tst_pythonanalysisreport.cpp
    tests/services/tst_pythonanalysisselection.cpp)
target_compile_definitions(tst_pythonanalysis_services_batch PRIVATE
  PALEO_TEST_PYTHON_ANALYSIS_TEMPLATES="${CMAKE_SOURCE_DIR}/vendor/agent-python/templates")
# #980 第四十二批附组：2 个 project/curve query services QTest 共享一个 runner；
# 两个测试同属 services_query 模块，ctest 名称、逐项进程、输出文件、沙箱与
# label 不变。合并资格：测试类名唯一；helper 均在 anonymous namespace 或类/函数
# 局部；无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖、perf/RUN_SERIAL
# 属性或自定义 main。embedded well-query 附加源与 compile definition 在 runner 上原样保留。
add_paleo_test_batch(tst_services_query_batch
  MODULE services_query
  LIBS paleo_services_query Qt6::Sql
  TESTS
    tst_project_query
    tst_pythonanalysisquery
  SOURCES
    tests/services/tst_project_query.cpp
    tests/services/tst_pythonanalysisquery.cpp)
target_sources(tst_services_query_batch PRIVATE vendor/Data_service/tests/well_query_tests.cpp)
target_compile_definitions(tst_services_query_batch PRIVATE PALEO_EMBED_WELL_QUERY_TEST)
add_paleo_test(tst_wellbore_curve_window LIBS paleo_workflow paleo_services_pythonanalysis Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_pythonanalysiswiring LIBS paleo_app_agentproviders)
target_compile_definitions(tst_pythonanalysiswiring PRIVATE
  PALEO_TEST_PYTHON_ANALYSIS_TEMPLATES="${CMAKE_SOURCE_DIR}/vendor/agent-python/templates")
# #980 第二十九批：4 个 Python 执行/环境 workflow QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 4 份
# paleo_workflow 静态闭包。合并资格已审计：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath
# 夹具依赖、perf/RUN_SERIAL 属性或自定义 main。两个模板根 compile definition
# 原样挂到 runner，保持消费测试的 vendor 模板判定不变。tst_pythonenv 保持独立：
# createVenv 子进程对本机 loader/Python 环境敏感，迁移前先不扩大本批 blast radius。
add_paleo_test_batch(tst_python_workflow_batch
  MODULE workflow
  LIBS paleo_workflow
  TESTS
    tst_pythonanalysisoperations
    tst_pythonpreparation
    tst_pythonenvironment
    tst_pythonoperations
  SOURCES
    tests/workflow/tst_pythonanalysisoperations.cpp
    tests/workflow/tst_pythonpreparation.cpp
    tests/workflow/tst_pythonenvironment.cpp
    tests/workflow/tst_pythonoperations.cpp)
target_compile_definitions(tst_python_workflow_batch PRIVATE
  PALEO_TEST_PYTHON_ANALYSIS_TEMPLATES="${CMAKE_SOURCE_DIR}/vendor/agent-python/templates"
  PALEO_AGENT_PYTHON_TEMPLATE_ROOT="${CMAKE_SOURCE_DIR}/vendor/agent-python/templates")

if(PALEO_PYTHON3)
  add_test(NAME agent_python_scripts COMMAND ${PALEO_PYTHON3} ${CMAKE_SOURCE_DIR}/tools/check_agent_python_scripts.py)
  add_test(NAME agent_python_scripts_selftest COMMAND ${PALEO_PYTHON3} ${CMAKE_SOURCE_DIR}/tools/check_agent_python_scripts.py --selftest)
  set_tests_properties(agent_python_scripts agent_python_scripts_selftest PROPERTIES
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    ENVIRONMENT "PYTHONUTF8=1;PYTHONDONTWRITEBYTECODE=1")
endif()
