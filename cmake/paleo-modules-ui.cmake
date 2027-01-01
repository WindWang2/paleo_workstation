# cmake/paleo-modules-ui.cmake — 模块库：功能层 + 视图层 + 组装根 + 兼容伞 + unity 开关
# 由根 CMakeLists.txt 按顺序 include()（纯结构拆分，语义与拆分前逐行一致）。
# 注意：include() 不开新作用域，CMAKE_SOURCE_DIR 仍是仓库根。
# 文件名刻意不用 extra- 前缀——extra-*.cmake 受 _paleo_extra_manifest 防漏对账。

# ---- 功能层 ----
add_library(paleo_linkage INTERFACE)
add_library(paleo_linkage_obj OBJECT
  src/linkage/selectioncontext.cpp
  src/linkage/unitselectionbridge.cpp
  src/linkage/wellmaplink.cpp
  src/linkage/seismicmaplink.cpp
  src/linkage/threewaylocator.cpp                  # 问题→三视图联动
  src/linkage/timedepthbridge.h
  src/linkage/timedepthbridge.cpp
  src/linkage/viewlinkagehub.h
  src/linkage/viewlinkagehub.cpp
)
target_include_directories(paleo_linkage_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_linkage_obj PUBLIC paleo_deps paleo_services_seismic_obj paleo_services_runtime paleo_services_host paleo_qgis_map paleo_domain paleo_seismic_sbm_facade)

add_library(paleo_workflow_session INTERFACE)
add_library(paleo_workflow_session_obj OBJECT
  # P3i：会话壳（DocumentSession/Workflows 聚合）；功能源已迁各 paleo_workflow_*
  # P3：mapping* → paleo_workflow_mapping（cmake/extra-domain-mapping.cmake）
  # P3b：aichat* → paleo_workflow_aichat（cmake/extra-domain-ai-agent.cmake）
  # P3c：project/session/import → paleo_workflow_project
  # P3d：seismic/fault/section/wellsection → paleo_workflow_seismic（cmake/extra-domain-seismic.cmake）
  src/workflow/xmlpreviewsession.cpp
  src/workflow/welltracksourcesession.cpp
  # 证据链组装 workflows.cpp 随 mapping 编译（god workflows.h 的 moc 与具体实现同归档）
  # WS-C：约束 SHP 角色化导入（方向/打断）
  # 方向20 轮4：④验证（按类边界析出）
  # 方向20 轮4：③综合编图（按类边界析出）
  # 方向20 轮4：①智能预测（按类边界析出）
  # 方向20 轮4：②约束与单因素（按类边界析出）
  # #989：批量通知延迟/失败清空
  # 方向57：基础因子生成族（idw/isopach/welldist/structural/surfer）
  # 方向57：局部方向族三段式
  # 方向57：克里金/SGS 族三段式
  # 方向57：分析等值线族 + 制图工作场
  # 方向57：解释性等值线族三段式
  # 层位图 PDF 导出
  # 版式模板库编排（qpt→catalog 版本 + 库表）
  # 按层位组批量出图（快照换图+登记 OUTPUT）
  # 地图册：AOI 格序列 + 模板变量（纯编排）
  # 地图册：批量导出队列（任务服务 + 逐版记账）
  # 保存版本/发布编排
  # 派生产物 + DERIVED 版本登记
  # algo-atom P1：publishArtifacts 统一发布面
  # algo-atom：Processing run+publish 薄助手
  # algo-atom P2：Processing/NativeCpp 适配器
  # 原生事实/聊天传输与有界引用
  # 试点能力准备/执行
  # 无副作用 DAG 预检及端口适配
  # 文档固定地震体的有界单道能力
  # operation 身份与进程预算
  # 持锁 v2 意图/状态 CAS/事件
  # 方向 32：分层编辑版本化提交/回滚/合并编排
  # 方向34：井网辅助编排（诊断/候选/方案/planned）
  # 方向30：版本回滚/对比 + 物理清理 + 未决归位
  # 方向39：相界类型编辑规则（赋类/带域/开放端）
  # 方向79：井附件锚深后补编辑编排（校验/列表面）
)
target_include_directories(paleo_workflow_session_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_workflow_session_obj PUBLIC paleo_workflow_project_obj paleo_deps paleo_qgis_map paleo_store paleo_io paleo_services_preview paleo_services_runtime paleo_domain paleo_ai)

# P3i：兼容旧链接名的 INTERFACE 伞——PUBLIC/INTERFACE 聚合 session + 功能子库
add_library(paleo_workflow INTERFACE)
target_link_libraries(paleo_workflow INTERFACE paleo_workflow_session)

# ---- 视图层 ----
add_library(paleo_ui_shell INTERFACE)
add_library(paleo_ui_shell_obj OBJECT
  # PR-3.2：核心壳（主窗本体/布局/页签/工程生命周期/快捷键/状态栏/撤销组/启动页）
  src/ui/paleomainwindow.cpp
  src/ui/paleomainwindow_docks.cpp               # 壳构建：中央面与 dock 族（方向83）
  src/ui/paleomainwindow_status.cpp              # 状态栏族（方向83）
  src/ui/paleomainwindow_errorhub.cpp            # 错误呈现域（方向64/83）
  src/ui/paleomainwindow_menus.cpp              # ribbon 骨架与面板菜单（方向83）
  src/ui/paleomainwindow_shortcuts.cpp           # 页快捷键注册（方向63/83）
  src/ui/paleomainwindow_pages.cpp               # 页切换域（方向83）
  src/ui/paleomainwindow_project.cpp             # 工程打开/导入编排入口（方向83）
  src/ui/paleomainwindow_undogroup.cpp           # #748 主窗口撤销组
  src/ui/paleomainwindow_unsaved.cpp             # 未保存编辑收口
  src/ui/paleostartupscreen.cpp
  src/ui/chrome/contexttoolbaractions.cpp                        # W4 ribbon 命令组构建迁出
  src/ui/workspacefocus.cpp
)
target_include_directories(paleo_ui_shell_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_shell_obj PUBLIC
  paleo_deps paleo_ui_deps paleo_ui_kit paleo_ui_host
  paleo_qgis_map paleo_qgis_edit paleo_domain paleo_seismic_sbm_facade paleo_qgis_attribute_table
  paleo_linkage paleo_services_seismic paleo_services_preview
  paleo_workflow_capability paleo_workflow_seismic paleo_workflow_project paleo_workflow_mapping paleo_workflow_ops)

# PR-3.2：按功能域拆出的主窗适配器与独立面板子模块（由 paleo_shell 聚合，解耦核心壳依赖）
add_library(paleo_ui_shell_agent_obj OBJECT
  src/ui/paleomainwindow_agent_navigation.cpp
  src/ui/paleomainwindow_agent_seismic3ddisplay.cpp
  src/ui/paleomainwindow_agent_seismicdisplay.cpp
  src/ui/paleomainwindow_agent_welldisplay.cpp
  src/ui/paleomainwindow_agent_wellsectiondisplay.cpp
  src/ui/paleomainwindow_agentimport.cpp
)
target_include_directories(paleo_ui_shell_agent_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_shell_agent_obj PUBLIC
  paleo_deps paleo_ui_deps paleo_ui_kit paleo_ui_ai paleo_ui_preview paleo_ui_seismic
  paleo_ui_wellsection paleo_linkage paleo_domain paleo_ai)

add_library(paleo_ui_shell_seismic_obj OBJECT
  src/ui/paleomainwindow_seismic.cpp
  src/ui/paleomainwindow_sections.cpp
  src/ui/paleomainwindow_faults.cpp
  src/ui/paleomainwindow_timedepth.cpp
  src/ui/paleomainwindow_attach_predict_seismic.cpp
)
target_include_directories(paleo_ui_shell_seismic_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_shell_seismic_obj PUBLIC
  paleo_deps paleo_ui_deps paleo_ui_kit paleo_ui_seismic paleo_ui_mapping
  paleo_qgis_map paleo_workflow_seismic paleo_workflow_mapping paleo_services_seismic
  paleo_linkage paleo_domain paleo_seismic_sbm_facade paleo_sbm)

add_library(paleo_ui_shell_wells_obj OBJECT
  src/ui/paleomainwindow_wellsection.cpp
  src/ui/paleomainwindow_wellsectiontabs.cpp
  src/ui/paleomainwindow_workbench_wells.cpp
  src/ui/paleomainwindow_sources.cpp
)
target_include_directories(paleo_ui_shell_wells_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_shell_wells_obj PUBLIC
  paleo_deps paleo_ui_deps paleo_ui_kit paleo_ui_wellsection paleo_ui_wellcomposite
  paleo_ui_preview paleo_ui_mapping
  paleo_qgis_map paleo_workflow_seismic paleo_workflow_mapping
  paleo_services_preview paleo_services_well paleo_store paleo_domain paleo_seismic_sbm_facade)

add_library(paleo_ui_shell_mapping_obj OBJECT
  src/ui/paleomainwindow_workbench.cpp
  src/ui/paleomainwindow_workbench_editflow.cpp
  src/ui/paleomainwindow_workbench_evidence.cpp
  src/ui/paleomainwindow_paleomaps.cpp
  src/ui/paleomainwindow_references.cpp
  src/ui/paleomainwindow_attach_mapping.cpp
  src/ui/paleomainwindow_attach_compose.cpp
  src/ui/paleomainwindow_attach_constraint.cpp
  src/ui/paleomainwindow_attach_models.cpp
)
target_include_directories(paleo_ui_shell_mapping_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_shell_mapping_obj PUBLIC
  paleo_deps paleo_ui_deps paleo_ui_kit paleo_ui_mapping paleo_ui_layout paleo_ui_edittools
  paleo_ui_data paleo_ui_preview paleo_ui_seismic paleo_ui_common
  paleo_qgis_map paleo_qgis_edit paleo_qgis_layout
  paleo_workflow_mapping paleo_workflow_ops paleo_workflow_seismic
  paleo_services_projectdata paleo_services_seismic paleo_store paleo_linkage paleo_domain paleo_seismic_sbm_facade)

add_library(paleo_ui_shell_workflow_obj OBJECT
  src/ui/paleomainwindow_attach.cpp
  src/ui/paleomainwindow_attach_data.cpp
  src/ui/paleomainwindow_attach_linkage.cpp
  src/ui/paleomainwindow_attach_predict.cpp
  src/ui/paleomainwindow_attach_validate.cpp
  src/ui/paleomainwindow_attach_shell.cpp
)
target_include_directories(paleo_ui_shell_workflow_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_shell_workflow_obj PUBLIC
  paleo_deps paleo_ui_deps paleo_ui_kit paleo_ui_data paleo_ui_mapping paleo_ui_preview
  paleo_ui_ai paleo_ui_layout paleo_ui_edittools paleo_ui_seismic
  paleo_ui_wellcomposite paleo_ui_wellsection paleo_ui_common paleo_ui_patterns
  paleo_qgis_map paleo_qgis_edit paleo_qgis_layout
  paleo_workflow_mapping paleo_workflow_project paleo_workflow_seismic
  paleo_workflow_ops paleo_workflow_aichat paleo_workflow_session
  paleo_services_core paleo_services_runtime paleo_services_preview paleo_services_seismic
  paleo_services_well paleo_services_projectdata
  paleo_store paleo_linkage paleo_domain paleo_seismic_sbm_facade paleo_io paleo_ai paleo_sbm)

add_library(paleo_ui_shell_panels_obj OBJECT
  src/ui/dialogs/geologicalexportdialog.cpp
  src/ui/dialogs/offlinebasemapdialog.cpp
  src/ui/dialogs/projectmapsettingsdialog.cpp
  src/ui/dialogs/projectsetupdialog.cpp
  src/ui/layers/layerpropertiesdialog.cpp
  src/ui/layers/layertreepanel.cpp
  src/ui/locator/paleolocatorfilters.cpp
  src/ui/maptools/identifypopup.cpp
  src/ui/symbols/symbolpickerpanel.cpp
  src/ui/releasepanel.cpp
  src/ui/taskpanel.cpp
)
target_include_directories(paleo_ui_shell_panels_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_shell_panels_obj PUBLIC
  paleo_deps paleo_ui_deps paleo_ui_kit paleo_ui_common paleo_ui_patterns paleo_ui_data
  paleo_qgis_map paleo_qgis_edit paleo_qgis_attribute_table
  paleo_workflow_project paleo_workflow_ops paleo_services_core paleo_services_runtime
  paleo_store paleo_linkage paleo_domain paleo_io)

# P5：兼容旧链接名的 INTERFACE 伞
add_library(paleo_ui INTERFACE)
target_link_libraries(paleo_ui INTERFACE paleo_ui_shell)

# ---- 组装根 ----
add_library(paleo_app INTERFACE)
add_library(paleo_app_obj OBJECT src/app/appcontext.cpp src/app/appcontext_factories.cpp) # factories：#973 逐次操作对象工厂
# appcontext_layers：图层刷新簇析出（core-deepening A-R2）；onnxwiring：模型注册表装配（方向83 装配根瘦身）
target_sources(paleo_app_obj PRIVATE src/app/appcontext_layers.cpp src/app/onnxwiring.cpp src/app/portableenvironment.cpp src/app/pluginhostwiring.h src/app/pluginhostwiring.cpp)
target_include_directories(paleo_app_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_app_obj PUBLIC paleo_ui_shell_obj paleo_ui_docking paleo_ui_ai paleo_ui_wellcomposite paleo_workflow_capability paleo_workflow_python paleo_workflow_tile paleo_workflow_unitonnx paleo_workflow_results paleo_services_query paleo_services_fusion paleo_services_pythonanalysis paleo_services_pythonruntime paleo_services_capability paleo_services_toolresults paleo_qgis_map paleo_linkage
  paleo_io paleo_store paleo_domain paleo_ai)

# ---- 兼容伞：旧链接方零改动，实际分派各模块 ----
add_library(paleo_core INTERFACE)
target_link_libraries(paleo_core INTERFACE
  paleo_app paleo_ui paleo_workflow paleo_linkage paleo_services paleo_io
  paleo_qgis paleo_store paleo_algorithms paleo_domain paleo_ai
  paleo_sbm paleo_segyio paleo_glm ${GDAL_LIB} paleo_ui_deps)
target_include_directories(paleo_core INTERFACE ${CMAKE_SOURCE_DIR}/src ${GDAL_INCLUDE_DIR})

# ---- 实验性 unity build（devex T6）：PALEO_UNITY_BUILD=ON 逻辑已迁至 ----
# CMakeLists.txt（在全部 extra-*.cmake 与 paleo_*_obj 目标创建之后执行）。
# 此前本文件在 INTERFACE 伞目标上遍历导致空转，详见 CMakeLists.txt。
