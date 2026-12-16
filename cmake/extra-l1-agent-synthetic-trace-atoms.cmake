# 并行方向挂点：codex/paleo-l1-agent-synthetic-trace-atoms-20261130（L1 受管井曲线合成地震记录原子）
# well.synthetic_trace @ 1（工具 paleo.synthetic_trace）与只读工具
# paleo.synthetic_inputs / paleo.synthetic_trace_read。专属实现与测试在此登记。
target_sources(paleo_algorithms PRIVATE
  src/algorithms/synthetictrace.cpp)
target_sources(paleo_services PRIVATE
  src/services/synthetictracecapabilityspec.cpp
  src/services/synthetictracecontract.cpp
  src/services/synthetictraceplan.cpp
  src/services/synthetictraceinputs.cpp
  src/services/synthetictraceresult.cpp)
target_sources(paleo_workflow PRIVATE
  src/workflow/documentsession_timedepth.cpp
  src/workflow/synthetictraceoperation.cpp
  src/workflow/aichattoolrunner_synthetic.cpp)
target_sources(paleo_ai PRIVATE src/ai/chat/synthetictools.cpp)
target_sources(paleo_app PRIVATE src/app/synthetictracewiring.cpp)

add_paleo_test(tst_l1_synthetic_kernel LIBS paleo_algorithms paleo_services)
add_paleo_test(tst_l1_synthetic_inputs LIBS paleo_app paleo_ai Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_l1_synthetic_operations LIBS paleo_app paleo_ai Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_l1_synthetic_runner LIBS paleo_app paleo_ai Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_l1_synthetic_pi LIBS paleo_app paleo_ai Paleo::paleo_data_service Qt6::Sql)
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_l1_synthetic_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()
