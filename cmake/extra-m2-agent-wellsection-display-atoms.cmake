# 并行方向挂点：codex/paleo-m2-agent-wellsection-display-atoms-20261201（M2 已加载连井图件显示与结构化检查原子）
# 八个工具：paleo.section_view_list / paleo.section_view_get / paleo.section_view_inspect（恒 Read）与
# paleo.section_view_set_layout / paleo.section_view_set_tracks / paleo.section_view_set_datum /
# paleo.section_view_set_window / paleo.section_view_clear_overrides（Read|Presentation，
# contract paleo.wellsection-display.v1）。
target_sources(paleo_ai PRIVATE
  src/ai/chat/wellsectiondisplaytools.cpp)
target_sources(paleo_workflow PRIVATE
  src/workflow/agentwellsectiondisplay.cpp
  src/workflow/aichattoolrunner_wellsectiondisplay.cpp)
target_sources(paleo_ui PRIVATE
  src/ui/wellsection/wellsection_agentdisplay.h
  src/ui/wellsection/wellsection_agentdisplay.cpp
  src/ui/wellsection/wellsection_agentdisplay_ops.cpp
  src/ui/wellsection/wellsection_agentdisplay_inspect.cpp
  src/ui/agentwellsectiondisplayadapter.h
  src/ui/agentwellsectiondisplayadapter.cpp
  src/ui/agentwellsectiondisplayadapter_ops.cpp
  src/ui/paleomainwindow_agent_wellsectiondisplay.cpp)
target_sources(paleo_app PRIVATE
  src/app/agentwellsectiondisplaywiring.cpp)

add_paleo_test(tst_m2_wellsection_display_contract LIBS paleo_workflow paleo_ai paleo_store)
add_paleo_test(tst_m2_wellsection_display_native LIBS paleo_workflow paleo_ai paleo_ui)
add_paleo_test(tst_m2_wellsection_display_lifecycle LIBS paleo_workflow paleo_ai paleo_ui paleo_store)
add_paleo_test(tst_m2_wellsection_display_pi LIBS paleo_app paleo_workflow paleo_qgis paleo_ai paleo_ui
  Paleo::paleo_data_service)
target_compile_definitions(tst_m2_wellsection_display_pi PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_m2_wellsection_display_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()
