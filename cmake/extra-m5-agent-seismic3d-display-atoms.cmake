# M5：已加载三维地震场景显示与缓存平面检查原子
# 八个精确工具：paleo.seismic3d_view_list / view_get / view_inspect（Read）与
# view_set_camera / view_set_render / view_set_transfer / view_set_overlays /
# view_clear_overrides（Read|Presentation），contract paleo.seismic3d-display.v1。
# 专属源文件与测试在此登记；共享接缝仅根 manifest 一行及既有 Runner/主窗装配。
target_sources(paleo_services PRIVATE
  src/services/agentseismic3ddisplaycontract.cpp
  src/services/agentseismic3ddisplaycontract.h
  src/services/agentseismic3ddisplayaccess.h)
target_sources(paleo_ai PRIVATE
  src/ai/chat/seismic3ddisplaytools.cpp)
target_sources(paleo_workflow PRIVATE
  src/workflow/agentseismic3ddisplay.cpp
  src/workflow/aichattoolrunner_seismic3ddisplay.cpp)
# C2a：seismic3d*agent* → paleo_ui_seismic；adapter/主窗粘合留 paleo_ui
target_sources(paleo_ui PRIVATE
  src/ui/agentseismic3ddisplayadapter.h
  src/ui/agentseismic3ddisplayadapter.cpp
  src/ui/agentseismic3ddisplayadapter_apply.cpp
  src/ui/paleomainwindow_agent_seismic3ddisplay.cpp)
target_sources(paleo_app PRIVATE
  src/app/agentseismic3ddisplaywiring.cpp)

add_paleo_test(tst_m5_seismic3d_contract LIBS paleo_workflow paleo_ai paleo_services)
# paleo_ui_link_reason: 依赖 ui/agentseismic3ddisplayadapter（adapter 仍在裸 paleo_ui）
add_paleo_test(tst_m5_seismic3d_native LIBS paleo_ui paleo_workflow paleo_services paleo_domain)
# paleo_ui_link_reason: 依赖 ui/agentseismic3ddisplayadapter（adapter 仍在裸 paleo_ui）
add_paleo_test(tst_m5_seismic3d_render LIBS paleo_ui paleo_workflow paleo_services paleo_domain)
target_compile_definitions(tst_m5_seismic3d_render PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
# paleo_ui_link_reason: Pi 回合依赖 paleo_app/qgis + agentseismic3ddisplayadapter（裸 paleo_ui）
add_paleo_test(tst_m5_seismic3d_pi LIBS paleo_app paleo_workflow paleo_qgis paleo_ai paleo_ui
  Paleo::paleo_data_service)
target_compile_definitions(tst_m5_seismic3d_pi PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_m5_seismic3d_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()
