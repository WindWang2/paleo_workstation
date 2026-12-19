# Exact trace input uses the existing authenticated range index and controlled REPORT worker.
target_sources(paleo_services_pythonanalysis_obj PRIVATE
  src/services/pythonseismictrace_selection.cpp src/services/pythonseismictrace_materialize.cpp
  src/services/pythonseismictrace_metadata.cpp src/services/pythonseismictracereport.cpp src/services/pythonseismictracequery.cpp)
target_sources(paleo_services_query_obj PRIVATE src/services/projectquery_seismic_trace.cpp)
target_link_libraries(paleo_services_pythonanalysis_obj PUBLIC paleo_services_artifactreader_obj)
# P3d：seismic workflow 源已迁 paleo_workflow_seismic
target_sources(paleo_app_agentproviders PRIVATE src/app/pythonseismictracewiring.cpp)
# tst_pythonseismictrace 已并入 extra-agent-python-generated.cmake 的 #980 第四十一批 runner。
add_paleo_test(tst_pythonseismictracewiring LIBS paleo_app_agentproviders Qt6::Concurrent)
option(PALEO_TEST_PYTHON_SEISMIC_TRACE_NATIVE "Register real managed authenticated seismic-trace business acceptance" OFF)
if(PALEO_TEST_PYTHON_SEISMIC_TRACE_NATIVE)
  add_paleo_test(tst_pythonseismictrace_native LIBS paleo_app_agentproviders Qt6::Concurrent)
endif()
