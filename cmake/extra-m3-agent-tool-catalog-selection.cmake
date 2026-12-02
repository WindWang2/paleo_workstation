# 并行方向挂点：codex/paleo-m3-agent-tool-catalog-selection-20261201（M3 有预算的工具目录与按需声明）
# paleo.select_tools 工具声明与静态校验、快照规范摘要与预算规划器、
# Runner 声明切换分支、UI 工具声明摘要，以及四组 M3 独立验收测试。
target_sources(paleo_ai PRIVATE
  src/ai/chat/toolselectiontools.cpp)
target_sources(paleo_workflow PRIVATE
  src/workflow/chattoolselection.cpp
  src/workflow/aichattoolrunner_selection.cpp)
target_sources(paleo_ui PRIVATE
  src/ui/ai/aitoolselectionstatus.cpp)

add_paleo_test(tst_m3_tool_selection_planner LIBS paleo_workflow paleo_ai paleo_services)
add_paleo_test(tst_m3_tool_selection_controller LIBS paleo_ui paleo_workflow paleo_ai paleo_services paleo_store Qt6::Widgets Qt6::Network)
add_paleo_test(tst_m3_tool_selection_pi_protocol LIBS paleo_workflow paleo_ai paleo_services paleo_services_piagent)
add_paleo_test(tst_m3_tool_selection_pi_e2e LIBS paleo_workflow paleo_ai paleo_services paleo_store paleo_services_piagent Qt6::Network)

if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_m3_tool_selection_pi_protocol tst_m3_tool_selection_pi_e2e APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()
