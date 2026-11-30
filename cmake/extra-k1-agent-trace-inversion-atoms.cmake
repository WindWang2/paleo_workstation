# 并行方向挂点：codex/paleo-k1-agent-trace-inversion-atoms-20261129（K1 受管单道相对阻抗反演原子）
# seismic.trace_relative_inversion @ 1（工具 paleo.trace_relative_inversion）与只读工具
# paleo.trace_inversion_inputs / paleo.trace_inversion_read。专属实现与测试在此登记。
target_sources(paleo_services PRIVATE
  src/services/traceinversioncapabilityspec.cpp
  src/services/traceinversioncontract.cpp
  src/services/traceinversionplan.cpp
  src/services/traceinversioninputs.cpp
  src/services/traceinversionresult.cpp)
target_sources(paleo_workflow PRIVATE
  src/workflow/traceinversionoperation.cpp
  src/workflow/aichattoolrunner_traceinversion.cpp)
target_sources(paleo_ai PRIVATE src/ai/chat/traceinversiontools.cpp)
target_sources(paleo_app PRIVATE src/app/traceinversionwiring.cpp)

add_paleo_test(tst_k1_trace_inversion_contract LIBS paleo_ai Paleo::paleo_data_service)
add_paleo_test(tst_k1_trace_inversion_inputs LIBS paleo_app paleo_ai Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_k1_trace_inversion_numeric LIBS paleo_services paleo_algorithms Paleo::paleo_data_service)
add_paleo_test(tst_k1_trace_inversion_operations LIBS paleo_app paleo_ai Paleo::paleo_data_service)
add_paleo_test(tst_k1_trace_inversion_read LIBS paleo_app paleo_ai Paleo::paleo_data_service)
add_paleo_test(tst_k1_trace_inversion_pi LIBS paleo_app paleo_ai Paleo::paleo_data_service)
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_k1_trace_inversion_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()
