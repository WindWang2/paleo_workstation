# 并行方向挂点：codex/paleo-k2-agent-well-display-atoms-20261129（K2 原生单井曲线视图与显示原子）
# 七个工具：paleo.well_view_list / paleo.well_view_get / paleo.open_curve_view（恒 Read）与
# paleo.well_view_set_tracks / paleo.well_view_set_curve_display / paleo.well_view_set_depth_view /
# paleo.well_view_clear_overrides（Read|Presentation，contract paleo.well-display.v1）。
# 专属实现文件与测试都在本文件登记；共享注册缝只有根 manifest 一行与本文件内的
# target_sources 追加（约定见 CMakeLists.txt「并行开发挂点」）。
#
# 目标归属：
#   · ai/chat/welldisplaytools — 七工具描述、嵌套 schema、严格参数校验、精确名称集合；
#   · workflow/agentwelldisplay — 受信 catalog 目标解析、单在途 open + 有限截止的编排；
#   · workflow/aichattoolrunner_welldisplay — runner 精确名分支（效果门复核 + 委托）；
#   · ui/wellcomposite/panelagentdisplay{,_persist} — WellCompositePanel 的临时覆盖层
#     （应用/按值对账移交 | 持久基底投影/道配置对话框接管），typed 值合同在同目录
#     wellcompositeagentdisplay.h；
#   · ui/datapreview/datapreviewtabs_welldisplay — 视图登记/代次/失效与窄打开接缝；
#   · ui/agentwelldisplayadapter — Access 实现（视图表、临时句柄、state_token、JSON 边界）；
#   · ui/paleomainwindow_agent_welldisplay — 主窗侧适配器工厂；
#   · app/agentwelldisplaywiring — 产品装配。
target_sources(paleo_ai PRIVATE
  src/ai/chat/welldisplaytools.cpp)
target_sources(paleo_workflow PRIVATE
  src/workflow/agentwelldisplay.cpp
  src/workflow/aichattoolrunner_welldisplay.cpp)
target_sources(paleo_ui PRIVATE
  src/ui/wellcomposite/panelagentdisplay.cpp
  src/ui/wellcomposite/panelagentdisplay_persist.cpp
  src/ui/agentwelldisplayadapter.cpp
  src/ui/datapreview/datapreviewtabs_welldisplay.cpp
  src/ui/paleomainwindow_agent_welldisplay.cpp)
target_sources(paleo_app PRIVATE
  src/app/agentwelldisplaywiring.cpp)

# 合同层（纯值 + Fake Access + 真实目录：工具表/schema/严格校验/精确分派/受信目标
# 解析/打开的截止与回调代次；不碰任何 QWidget）。
add_paleo_test(tst_k2_well_display_contract LIBS paleo_workflow paleo_ai paleo_store)
# 面板临时覆盖层：真实 WellCompositePanel/Canvas（offscreen）——应用/回读、持久
# 基底投影（会话道配置/道宽集/sidecar/析构保存）、用户按值接管、清除、只读 sidecar。
add_paleo_test(tst_k2_well_display_panel LIBS paleo_ui)
# 受管 LAS 文件预览路径端到端：真实 DataPreviewTabs + 主干导入的 A1.Las + 生产适配器
# 与编排器（open/get/轨道/曲线/测深/stale token/用户接管/清除/关闭重开/只读 SHA/
# 未保存编辑/非 MD/截断/兄弟来源/异步截止与关闭收口）。
add_paleo_test(tst_k2_well_display_views LIBS paleo_workflow paleo_qgis paleo_ai paleo_ui)
target_compile_definitions(tst_k2_well_display_views PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
# current RAW 的 Data_service 模型预览支路 + 生产 runner/Host 装配：LAS → Data_service →
# registerAreaWells/Sources，经 installAgentWellDisplayAccess/bindChatToolRunner/
# CapabilityHost 走 startNext 全链（readiness、只读工程的 Presentation 门、坏 sidecar
# 只读策略、持久基底）。
add_paleo_test(tst_k2_well_display_model LIBS paleo_app paleo_workflow paleo_qgis paleo_ai paleo_ui
  Paleo::paleo_data_service)
# 真实 Pi 进程完整回合：随构建交付的锁定 Pi/Node 运行时 + 回环受控模型端点 →
# 生产工具列表/Controller/Runner/Host → 真实原生井曲线视图。
add_paleo_test(tst_k2_well_display_pi LIBS paleo_app paleo_workflow paleo_qgis paleo_ai paleo_ui
  Paleo::paleo_data_service)
foreach(k2_target tst_k2_well_display_model tst_k2_well_display_pi)
  target_compile_definitions(${k2_target} PRIVATE
    PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
endforeach()
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_k2_well_display_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()
