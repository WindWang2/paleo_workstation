# 并行方向挂点：codex/paleo-l2-agent-seismic-display-atoms-20261130（L2 原生地震剖面导航与显示原子）
# 七个工具：paleo.seismic_view_list / paleo.seismic_view_get（恒 Read）与
# paleo.seismic_view_select_slice / paleo.seismic_view_set_render / paleo.seismic_view_set_gain /
# paleo.seismic_view_set_viewport / paleo.seismic_view_clear_overrides（Read|Presentation，
# contract paleo.seismic-display.v1）。
# 专属实现文件与测试都在本文件登记；共享注册缝只有根 manifest 一行与本文件内的
# target_sources 追加（约定见 CMakeLists.txt「并行开发挂点」）。
#
# 目标归属：
#   · ai/chat/seismicdisplaytools — 七工具描述、嵌套 schema、严格参数校验、精确名称集合；
#   · workflow/agentseismicdisplay — 单在途 select + 迟到回执按代次丢弃的编排；
#   · workflow/aichattoolrunner_seismicdisplay — runner 精确名分支（效果门复核 + 委托）；
#   · ui/seismicsection/seismicsectioncanvas_agent — 画布 typed 批量应用（一次 patch 恰一次重建）；
#   · ui/seismicsection/seismicsectiondock_agentdisplay — 主剖面 Agent 显示层（字段归属/
#     基线、控件同步、typed 取片导航；与 dock 主体 TU 的耦合只有头里声明的八个一行钩子）；
#   · ui/agentseismicdisplayadapter — Access 实现（视图表、临时句柄、state_token、JSON 边界）；
#   · ui/paleomainwindow_agent_seismicdisplay — 主窗侧适配器工厂；
#   · app/agentseismicdisplaywiring — 产品装配。
target_sources(paleo_ai PRIVATE
  src/ai/chat/seismicdisplaytools.cpp)
target_sources(paleo_workflow PRIVATE
  src/workflow/agentseismicdisplay.cpp
  src/workflow/aichattoolrunner_seismicdisplay.cpp)
# C2a：seismicsection*agent* → paleo_ui_seismic；adapter/主窗粘合留 paleo_ui
target_sources(paleo_ui PRIVATE
  src/ui/agentseismicdisplayadapter.cpp
  src/ui/paleomainwindow_agent_seismicdisplay.cpp)
target_sources(paleo_app PRIVATE
  src/app/agentseismicdisplaywiring.cpp)

# 合同层（纯值 + Fake Access + 真实 runner 分派：工具表/schema/严格校验/精确分派/
# 单在途 select 与回调代次；不碰任何 QWidget）。
add_paleo_test(tst_l2_seismic_display_contract LIBS paleo_workflow paleo_ai paleo_store)
# 真实主剖面：真实 SEG-Y（非连续 IL/XL、非零首样、零道、NaN）+ 真实 SeismicTaskService +
# SeismicSectionDockWidget + 生产适配器与编排（apply/回读、一次 patch 一次重建、
# state_stale、用户接管、清除、视窗换算、线号取片、预算限额）。
# paleo_ui_link_reason: 依赖 ui/agentseismicdisplayadapter（adapter/主窗粘合仍在裸 paleo_ui）
add_paleo_test(tst_l2_seismic_display_native LIBS paleo_workflow paleo_ai paleo_ui)
# 生命周期：关闭重开/换体/适配器销毁/阻塞原因与取消收口。
# paleo_ui_link_reason: 依赖 agentseismicdisplayadapter + workspacedockdocuments（裸 paleo_ui）
add_paleo_test(tst_l2_seismic_display_lifecycle LIBS paleo_workflow paleo_ai paleo_ui)
# 真实 Pi 进程完整回合：随构建交付的锁定 Pi/Node 运行时 + 回环受控模型端点 →
# 生产工具列表/Controller/Runner/Host → 真实地震主剖面。
# paleo_ui_link_reason: Pi 回合依赖 paleo_app/qgis + agentseismicdisplayadapter（裸 paleo_ui）
add_paleo_test(tst_l2_seismic_display_pi LIBS paleo_app paleo_workflow paleo_qgis paleo_ai paleo_ui
  Paleo::paleo_data_service)
target_compile_definitions(tst_l2_seismic_display_pi PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_l2_seismic_display_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()
