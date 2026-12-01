# 并行方向挂点：codex/paleo-m4-agent-curve-expression-atoms-20261201（M4 受管测井曲线受限表达式计算原子）
# well.curve_expression @ 1（工具 paleo.curve_expression）与只读 typed 读取
# paleo.curve_expression_read。专属实现与测试在此登记；共享注册缝仅限 CMakeLists.txt
# _paleo_extra_manifest 一行与少数装配入口。
target_sources(paleo_services PRIVATE
  src/services/curveexpressioncapabilityspec.cpp
  src/services/curveexpressioncompiler.cpp
  src/services/curveexpressioncontract.cpp
  src/services/curveexpressionplan.cpp
  src/services/curveexpressionsnapshot.cpp
  src/services/curveexpressioninputs.cpp
  src/services/curveexpressionresult.cpp
  src/services/curveexpressionread.cpp)
target_sources(paleo_workflow PRIVATE
  src/workflow/curveexpressionoperation.cpp
  src/workflow/aichattoolrunner_curveexpression.cpp)
target_sources(paleo_ai PRIVATE src/ai/chat/curveexpressiontools.cpp)
target_sources(paleo_app PRIVATE src/app/curveexpressionwiring.cpp)

add_paleo_test(tst_m4_curveexpression_contract LIBS paleo_ai paleo_services paleo_algorithms Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_m4_curveexpression_compiler LIBS paleo_ai paleo_services paleo_algorithms Paleo::paleo_data_service)
add_paleo_test(tst_m4_curveexpression_inputs LIBS paleo_app paleo_ai Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_m4_curveexpression_result LIBS paleo_app paleo_ai Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_m4_curveexpression_operations LIBS paleo_app paleo_ai Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_m4_curveexpression_pi LIBS paleo_app paleo_ai Paleo::paleo_data_service Qt6::Sql)
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_m4_curveexpression_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()
