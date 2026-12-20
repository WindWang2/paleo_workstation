# Consolidated modular domain manifest: extra-domain-ai-agent.cmake
# ==== merged from cmake/extra-ai-chat.cmake ====
# 并行方向挂点：goal/ai-assist-20261006（方向51）
# 可信宿主、推理 provider、持久操作与 LLM 地质对话工具接线。
#
# 约定见 CMakeLists.txt「并行开发挂点」：新增源文件/测试一律在这里登记，
# 不直接改根 CMakeLists 的模块源列表（并行分支在此汇合零冲突）。
#
# 方向51 的四件事：
#   ① src/app/aiwiring.cpp —— 装配根：MappingWorkbench 的预测服务来自
#      RemotePredictionRouter（替身 Mock 已从生产装配路径退场）。
#   ② src/ai/remotepredictrouter.{h,cpp} —— 传输改为异步信号链（零 QEventLoop）。
#   ③ src/ai/chat/* —— 对话域模型 / 会话持久化 / LLM 客户端 / 领域工具表。
#   ④ src/ui/ai/* + src/workflow/aichatcontroller.* —— 助手 dock 与其编排。
add_library(paleo_services_toolresults INTERFACE)
add_library(paleo_services_toolresults_obj OBJECT src/services/toolresultprotocol.cpp)
target_link_libraries(paleo_services_toolresults_obj PUBLIC Qt6::Core)
target_include_directories(paleo_services_toolresults_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_services INTERFACE paleo_services_toolresults)
add_library(paleo_workflow_results INTERFACE)
add_library(paleo_workflow_results_obj OBJECT
  src/workflow/chatresultstore.cpp src/workflow/chatresultstore_pages.cpp)
target_link_libraries(paleo_workflow_results_obj PUBLIC paleo_services_toolresults)
target_link_libraries(paleo_workflow INTERFACE paleo_workflow_results)
target_sources(paleo_ai_obj PRIVATE
  src/ai/remotepredictrouter.cpp
  src/ai/remotepredictconfig.cpp
  src/ai/chat/chatmessage.cpp
  src/ai/chat/chatsession.cpp
  src/ai/chat/llmclient.cpp
  src/ai/chat/llmkeystore.cpp
  src/ai/chat/domaintools.cpp
  src/ai/chat/operationtools.cpp
  src/ai/chat/markdown.cpp
)
# ORT 本地降级引擎：TU 里用到 PaleoOnnxService 的符号，只在 ORT 构建里编。
if(PALEO_HAVE_ORT)
  target_sources(paleo_ai_obj PRIVATE src/ai/onnxlocalpredictor.cpp)
endif()
target_include_directories(paleo_ai_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ai_obj PUBLIC Qt6::Network paleo_services_toolresults paleo_services_hostcontext)
add_library(paleo_services_query INTERFACE)
add_library(paleo_services_query_obj OBJECT
  src/services/artifactversioncapability.cpp
  src/services/querywellprojection.cpp
  src/services/projectquerycapability.cpp
  src/services/projectquery_lists.cpp
  src/services/projectquery_wells.cpp
  src/services/projectquery_lineage.cpp
)
target_link_libraries(paleo_services_query_obj PUBLIC paleo_store_obj Paleo::paleo_data_service Qt6::Core Qt6::Sql)
target_link_libraries(paleo_services INTERFACE paleo_services_query)

# 编排面（功能层）：会话 + 客户端 + 工具分发/执行回路的对外那一层。
# P3h：ops 源已迁 paleo_workflow_ops

# 装配根：远端预测装配（唯一的装配入口，产品与测试同源）。
target_sources(paleo_app_obj PRIVATE src/app/aiwiring.cpp src/app/capabilityhostwiring.cpp src/app/wellproviderwiring.cpp)
add_library(paleo_app_agentproviders INTERFACE)
add_library(paleo_app_agentproviders_obj OBJECT src/app/agentproviderwiring.cpp)
target_include_directories(paleo_app_agentproviders_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_app_agentproviders_obj PUBLIC paleo_workflow_aichat paleo_workflow_project paleo_services_core Paleo::paleo_data_service)
target_link_libraries(paleo_app_obj PUBLIC paleo_app_agentproviders_obj)
target_sources(paleo_services_core_obj PRIVATE src/services/trackinginput.cpp)
add_library(paleo_workflow_tile INTERFACE)
add_library(paleo_workflow_tile_obj OBJECT src/workflow/tileoperation.cpp src/workflow/tileoperation_compute.cpp)
target_include_directories(paleo_workflow_tile_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_workflow_tile_obj PUBLIC paleo_services_capability paleo_services_runtime paleo_algorithms)
if(PALEO_HAVE_ORT)
  target_link_libraries(paleo_workflow_tile_obj PUBLIC paleo_ai_onnx)
else()
  target_link_libraries(paleo_workflow_tile_obj PUBLIC paleo_ai)
endif()
target_link_libraries(paleo_workflow INTERFACE paleo_workflow_tile)
add_paleo_test(tst_tracking_input LIBS paleo_app_agentproviders paleo_workflow)

# 视图层：助手 dock + 配置对话框（方向62）+ 工具结果结构化视图（方向93）。
target_sources(paleo_ui_shell_obj PRIVATE
  src/ui/paleomainwindow_agentimport.cpp
)

# ---- 测试 ----
add_paleo_test(tst_chatresults LIBS paleo_workflow_results)
# 刻意不走 ORT 门：异步路由/降级语义用桩 LocalPredictor 即可覆盖，
# 有无 ONNX 运行库的构建都跑同一套断言。
add_paleo_test(tst_aichat LIBS paleo_ai)
# 方向77：工程上下文只读工具（query_project / asset_lineage）——纯 catalog 面，
# 无 ORT 依赖，有无运行库的构建都跑同一套断言。
add_paleo_test(tst_aichatprojectquery LIBS paleo_workflow paleo_ai)
# tst_project_query 已并入 extra-agent-python-analysis.cmake 的 #980 第四十二批 services_query runner；
# 其 embedded well-query 附加源与 compile definition 在该 runner 上原样保留。
add_paleo_test(tst_aichatcapability LIBS paleo_workflow paleo_ai)
# 装配断言：产品与测试同源（app/aiwiring.cpp）。用 paleo_app 最小链接集，
# 绕开伞式 paleo_core 在本机的 0xc0000139（见 ledger「宿主红项」）。
add_paleo_test(tst_aiwiring LIBS paleo_app)
# 方向95：换工程重绑段吃 mkproject mini 夹具（QProcess 全链产物）——第二源
# + 生成器表达式对齐 tst_mkprojectfixture 口径；RUN_SERIAL 同先例（QProcess
# 子进程 + QGIS init 资源面防抖）。
target_sources(tst_aiwiring PRIVATE tests/fixtures/mkprojectfixture.cpp)
target_compile_definitions(tst_aiwiring PRIVATE
  MKPROJECT_BIN="$<TARGET_FILE:paleo_mkproject>"
  MKPROJECT_MINI_DIR="${CMAKE_SOURCE_DIR}/tools/reference/mkproject/mini")
add_dependencies(tst_aiwiring paleo_mkproject)
set_tests_properties(tst_aiwiring PROPERTIES RUN_SERIAL TRUE)
add_paleo_test(tst_aichatcontroller LIBS paleo_workflow paleo_ai)
# #980 第四十七批：4 个 AI 助手/会话/计划/配置 UI QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 4 份
# paleo_ui 静态闭包。合并资格：测试类名唯一；helper 均在 anonymous namespace
# 或类/函数局部（pichattestcontroller 仍为 header-only fixture）；无
# QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖、compile definitions、
# perf/RUN_SERIAL 属性或自定义 main。迁移后仅修正 ../src 与 fixture 相对包含层级；
# 同名 FakeLlmServer 测试 fixture 按文件重命名，行为不变。tst_aitoolresultview 与
# tst_g5_conversation_workbench 在独立对照二进制下也有既有失败，保持独立不纳入。
add_paleo_test_batch(tst_ai_ui_batch MODULE ui LIBS paleo_ai paleo_services_hostcontext paleo_services_runtime paleo_store paleo_ui_ai paleo_ui_theme paleo_workflow_aichat paleo_workflow_capability TESTS tst_aiassistdock tst_h2_sessioncombo tst_h5_plan_workbench tst_llmconfigdialog SOURCES tests/ui/tst_aiassistdock.cpp tests/ui/tst_h2_sessioncombo.cpp tests/ui/tst_h5_plan_workbench.cpp tests/ui/tst_llmconfigdialog.cpp)
# 方向93：工具结果结构化视图（分派/表格/键值对/血缘小图/兜底折叠）。
add_paleo_test(tst_aitoolresultview LIBS paleo_ai paleo_services_toolresults paleo_store paleo_ui_ai paleo_ui_data paleo_ui_theme paleo_workflow_aichat)
# 方向62：markdown 转换器（纯逻辑，无 UI）。
add_paleo_test(tst_aimarkdown LIBS paleo_ai)
add_paleo_test(tst_pythonenvironmentdialog LIBS paleo_ui_ai)

# 方向61：工具调用闭环（tools 上送→tool_calls 执行→role=tool 回灌→终答）。
# 真 ORT 执行面（夹具小模型 + catalog 声明断言），只在 ORT 构建跑。
if(PALEO_HAVE_ORT)
  add_paleo_test(tst_aichattoolloop LIBS paleo_workflow paleo_ai)
  add_paleo_test(tst_pinned_inference LIBS paleo_ai_onnx)
  add_paleo_test(tst_modelcontractquery LIBS paleo_ai_onnx)
  add_paleo_test(tst_tile_operation LIBS paleo_workflow_tile)
  add_paleo_test(tst_agent_readiness LIBS paleo_workflow paleo_ai_onnx)
  add_paleo_test(tst_tile_agent LIBS paleo_app paleo_ai_onnx)
  # POSIX 侧 ORT 运行库路径前置（同根 CMakeLists 的 ORT 测试口径；属性放在
  # 本文件是因为测试注册在这里——根文件的 set_tests_properties 先于本 include
  # 执行，放那边会因测试不存在而 configure 失败）。
  set_tests_properties(tst_aichattoolloop PROPERTIES ENVIRONMENT_MODIFICATION
    "LD_LIBRARY_PATH=path_list_prepend:${CMAKE_SOURCE_DIR}/vendor/onnxruntime/lib")
  set_tests_properties(tst_pinned_inference PROPERTIES ENVIRONMENT_MODIFICATION
    "LD_LIBRARY_PATH=path_list_prepend:${CMAKE_SOURCE_DIR}/vendor/onnxruntime/lib")
  set_tests_properties(tst_modelcontractquery PROPERTIES ENVIRONMENT_MODIFICATION
    "LD_LIBRARY_PATH=path_list_prepend:${CMAKE_SOURCE_DIR}/vendor/onnxruntime/lib")
else()
  add_paleo_test(tst_agent_noort LIBS paleo_workflow)
endif()

# ==== merged from cmake/extra-ui-ai.cmake ====
# P2e：paleo_ui_ai —— AI dock / 配置 UI 生产 STATIC 切分。
# 叶子面板：不引入新 RESCAN；壳侧主窗粘合仍留 paleo_ui。

add_library(paleo_ui_ai INTERFACE)
add_library(paleo_ui_ai_obj OBJECT)

target_sources(paleo_ui_ai_obj PRIVATE
  src/ui/ai/aiassistdock.cpp
  src/ui/ai/aiassistdock_import.cpp
  src/ui/ai/aiassistdock_layout.cpp
  src/ui/ai/aiassistdock_sessions.cpp
  src/ui/ai/aiassistdock_transcript.cpp
  src/ui/ai/aiconfigurationwiring.cpp
  src/ui/ai/aicontextbar.cpp
  src/ui/ai/aiconversationcard.cpp
  src/ui/ai/aioperationdetailwidget.cpp
  src/ui/ai/aiplanreviewwidget.cpp
  src/ui/ai/aitoolresultview.cpp
  src/ui/ai/aitoolselectionstatus.cpp
  src/ui/ai/llmconfigdialog.cpp
  src/ui/ai/llmdiagnosticspanel.cpp
  src/ui/ai/pythonenvironmentdialog.cpp
)

target_sources(paleo_ui_ai_obj PRIVATE
  src/ui/ai/aiassistdock.h
  src/ui/ai/aiconfigurationwiring.h
  src/ui/ai/aicontextbar.h
  src/ui/ai/aiconversationcard.h
  src/ui/ai/aioperationdetailwidget.h
  src/ui/ai/aiplanreviewwidget.h
  src/ui/ai/aitoolresultview.h
  src/ui/ai/aitoolselectionstatus.h
  src/ui/ai/llmconfigdialog.h
  src/ui/ai/llmdiagnosticspanel.h
  src/ui/ai/pythonenvironmentdialog.h
)


# P4b：巨库吸干
target_sources(paleo_ui_ai_obj PRIVATE
  src/ui/agentnavigationadapter.cpp
  src/ui/agentwelldisplayadapter.cpp
)
target_sources(paleo_ui_ai_obj PRIVATE
  src/ui/agentnavigationadapter.h
  src/ui/agentwelldisplayadapter.h
)

# P4c：巨库吸干
target_sources(paleo_ui_ai_obj PRIVATE
  src/ui/python/pythonconsolepanel.cpp
  src/ui/python/pythonreplpanel.cpp
)
target_sources(paleo_ui_ai_obj PRIVATE
  src/ui/python/pythonconsolepanel.h
  src/ui/python/pythonreplpanel.h
)
target_include_directories(paleo_ui_ai_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_ai_obj PUBLIC
    paleo_ui_preview_obj
    paleo_ui_wellcomposite
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_workflow_aichat
    paleo_workflow_llmdiagnostics
    paleo_ai
    paleo_services_piagent
    paleo_services_preview
    Qt6::Widgets
    Qt6::Network
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_ai)

# ==== merged from cmake/extra-workflow-aichat.cmake ====
# P3b：paleo_workflow_aichat —— AI 聊天编排生产 STATIC 切分。
# 只改 CMake 归属；capability*/agent*display/python* 仍暂留巨库或既有子库。

add_library(paleo_workflow_aichat INTERFACE)
add_library(paleo_workflow_aichat_obj OBJECT)

target_sources(paleo_workflow_aichat_obj PRIVATE
  src/workflow/aiassistworkflow.cpp
  src/workflow/aichatcontextprojection.cpp
  src/workflow/aichatcontroller.cpp
  src/workflow/aichatcontroller_import.cpp
  src/workflow/aichatcontroller_pi.cpp
  src/workflow/aichatcontroller_pythonenvironment.cpp
  src/workflow/aichatcontroller_toolloop.cpp
  src/workflow/aichatrecentsummaries.cpp
  src/workflow/aichattoolrunner.cpp
  src/workflow/aichattoolrunner_capabilities.cpp
  src/workflow/aichattoolrunner_curveexpression.cpp
  src/workflow/aichattoolrunner_display.cpp
  src/workflow/aichattoolrunner_facies.cpp
  src/workflow/aichattoolrunner_faciesinputs.cpp
  src/workflow/aichattoolrunner_models.cpp
  src/workflow/aichattoolrunner_navigation.cpp
  src/workflow/aichattoolrunner_observation.cpp
  src/workflow/aichattoolrunner_operationlist.cpp
  src/workflow/aichattoolrunner_operations.cpp
  src/workflow/aichattoolrunner_petrophys.cpp
  src/workflow/aichattoolrunner_plan.cpp
  src/workflow/aichattoolrunner_python.cpp
  src/workflow/aichattoolrunner_query.cpp
  src/workflow/aichattoolrunner_readiness.cpp
  src/workflow/aichattoolrunner_results.cpp
  src/workflow/aichattoolrunner_seismic3ddisplay.cpp
  src/workflow/aichattoolrunner_seismicdisplay.cpp
  src/workflow/aichattoolrunner_selection.cpp
  src/workflow/aichattoolrunner_synthetic.cpp
  src/workflow/aichattoolrunner_traceinversion.cpp
  src/workflow/aichattoolrunner_wellcluster.cpp
  src/workflow/aichattoolrunner_welldisplay.cpp
  src/workflow/aichattoolrunner_wellsectiondisplay.cpp
  src/workflow/aiconversationpresentation.cpp
  src/workflow/aioperationpresentation.cpp
  src/workflow/aiplanpresentation.cpp
  src/workflow/chatinvocationbinding.cpp
  src/workflow/chattoolselection.cpp
  src/workflow/pichatbridge.cpp
)

target_sources(paleo_workflow_aichat_obj PRIVATE
  src/workflow/aiassistworkflow.h
  src/workflow/aichatcontroller.h
  src/workflow/aichatrecentsummaries.h
  src/workflow/aichattoolrunner.h
  src/workflow/aioperationpresentation.h
  src/workflow/aiplanpresentation.h
  src/workflow/pichatbridge.h
  src/workflow/toolreplybudget.h
)

target_include_directories(paleo_workflow_aichat_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_workflow_aichat_obj PUBLIC
    paleo_workflow_capability_obj
    paleo_workflow_results
    paleo_workflow_seismic
    paleo_workflow_project
    paleo_workflow_python
    paleo_workflow_ops
    paleo_ai
    paleo_services_piagent
    paleo_services_well
    paleo_qgis_map
    paleo_store
    paleo_domain
    paleo_io
    Qt6::Core
)

target_link_libraries(paleo_workflow INTERFACE paleo_workflow_aichat)

# ==== merged from cmake/extra-agent-python-analysis.cmake ====
# Bounded numerical input materialization stays outside the QtCore process/runtime library.
target_sources(paleo_services_pythonruntime_obj PRIVATE src/services/pythontrustedreadiness.cpp)
# tst_pythontrustedreadiness 已并入 extra-agent-python.cmake 的 #980 第三十九批 runner。
file(SHA256 "${CMAKE_SOURCE_DIR}/vendor/agent-python/templates/well_quality.py" _paleo_python_quality_sha)
file(SHA256 "${CMAKE_SOURCE_DIR}/vendor/agent-python/templates/attribute_correlation.py" _paleo_python_correlation_sha)
add_library(paleo_services_pythonanalysis INTERFACE)
add_library(paleo_services_pythonanalysis_obj OBJECT
  src/services/pythonanalysis.cpp src/services/pythonanalysis_materialize.cpp src/services/pythonanalysis_metadata.cpp
  src/services/pythonanalysisreport.cpp src/services/pythonanalysisselection.cpp)
target_include_directories(paleo_services_pythonanalysis_obj PUBLIC "${CMAKE_SOURCE_DIR}/src")
target_link_libraries(paleo_services_pythonanalysis_obj PUBLIC paleo_services_artifactreader_obj paleo_services_pythonruntime_obj paleo_domain Paleo::paleo_data_service Qt6::Core)
set_property(SOURCE "${CMAKE_SOURCE_DIR}/src/services/pythonanalysis.cpp" APPEND PROPERTY COMPILE_DEFINITIONS
  PALEO_AGENT_PYTHON_WELL_QUALITY_SHA="${_paleo_python_quality_sha}"
  PALEO_AGENT_PYTHON_ATTRIBUTE_CORRELATION_SHA="${_paleo_python_correlation_sha}")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
  "${CMAKE_SOURCE_DIR}/vendor/agent-python/templates/well_quality.py"
  "${CMAKE_SOURCE_DIR}/vendor/agent-python/templates/attribute_correlation.py")
target_sources(paleo_services_core_obj PRIVATE )
target_link_libraries(paleo_services INTERFACE paleo_services_pythonanalysis)
target_link_libraries(paleo_ai_obj PUBLIC paleo_services_pythonanalysis)
target_sources(paleo_ai_obj PRIVATE src/ai/chat/pythonanalysistools.cpp)
target_sources(paleo_services_query_obj PRIVATE src/services/projectquery_curves.cpp)
target_sources(paleo_app_agentproviders_obj PRIVATE src/app/pythonanalysiswiring.cpp src/app/pythonenvironmentwiring.cpp)
# P3g：python workflow 源已迁 paleo_workflow_python
# #980 第四十批：3 个 Python analysis core/report/selection services QTest
# 共享一个 runner；ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再
# 重复链接 3 份 Python analysis 静态闭包。合并资格：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 __FILE__/applicationFilePath 夹具依赖、
# perf/RUN_SERIAL 属性或自定义 main。QFINDTESTDATA 以可执行文件所在目录为基准，
# runner 仍在同一构建根目录，路径语义不变。
add_paleo_test_batch(tst_pythonanalysis_services_batch
  MODULE services_pythonanalysis
  LIBS paleo_services_pythonanalysis paleo_ai
  TESTS
    tst_pythonanalysis
    tst_pythonanalysisreport
    tst_pythonanalysisselection
  SOURCES
    tests/services/tst_pythonanalysis.cpp
    tests/services/tst_pythonanalysisreport.cpp
    tests/services/tst_pythonanalysisselection.cpp)
target_compile_definitions(tst_pythonanalysis_services_batch PRIVATE
  PALEO_TEST_PYTHON_ANALYSIS_TEMPLATES="${CMAKE_SOURCE_DIR}/vendor/agent-python/templates")
# #980 第四十二批附组：2 个 project/curve query services QTest 共享一个 runner；
# 两个测试同属 services_query 模块，ctest 名称、逐项进程、输出文件、沙箱与
# label 不变。合并资格：测试类名唯一；helper 均在 anonymous namespace 或类/函数
# 局部；无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖、perf/RUN_SERIAL
# 属性或自定义 main。embedded well-query 附加源与 compile definition 在 runner 上原样保留。
add_paleo_test_batch(tst_services_query_batch
  MODULE services_query
  LIBS paleo_services_query Qt6::Sql
  TESTS
    tst_project_query
    tst_pythonanalysisquery
  SOURCES
    tests/services/tst_project_query.cpp
    tests/services/tst_pythonanalysisquery.cpp)
target_sources(tst_services_query_batch PRIVATE vendor/Data_service/tests/well_query_tests.cpp)
target_compile_definitions(tst_services_query_batch PRIVATE PALEO_EMBED_WELL_QUERY_TEST)
add_paleo_test(tst_wellbore_curve_window LIBS paleo_workflow paleo_services_pythonanalysis Qt6::Sql)
add_paleo_test(tst_pythonanalysiswiring LIBS paleo_app_agentproviders)
target_compile_definitions(tst_pythonanalysiswiring PRIVATE
  PALEO_TEST_PYTHON_ANALYSIS_TEMPLATES="${CMAKE_SOURCE_DIR}/vendor/agent-python/templates")
# #980 第二十九批：4 个 Python 执行/环境 workflow QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 4 份
# paleo_workflow 静态闭包。合并资格已审计：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath
# 夹具依赖、perf/RUN_SERIAL 属性或自定义 main。两个模板根 compile definition
# 原样挂到 runner，保持消费测试的 vendor 模板判定不变。tst_pythonenv 保持独立：
# createVenv 子进程对本机 loader/Python 环境敏感，迁移前先不扩大本批 blast radius。
add_paleo_test_batch(tst_python_workflow_batch
  MODULE workflow
  LIBS paleo_workflow
  TESTS
    tst_pythonanalysisoperations
    tst_pythonpreparation
    tst_pythonenvironment
    tst_pythonoperations
  SOURCES
    tests/workflow/tst_pythonanalysisoperations.cpp
    tests/workflow/tst_pythonpreparation.cpp
    tests/workflow/tst_pythonenvironment.cpp
    tests/workflow/tst_pythonoperations.cpp)
target_compile_definitions(tst_python_workflow_batch PRIVATE
  PALEO_TEST_PYTHON_ANALYSIS_TEMPLATES="${CMAKE_SOURCE_DIR}/vendor/agent-python/templates"
  PALEO_AGENT_PYTHON_TEMPLATE_ROOT="${CMAKE_SOURCE_DIR}/vendor/agent-python/templates")

if(PALEO_PYTHON3)
  add_test(NAME agent_python_scripts COMMAND ${PALEO_PYTHON3} ${CMAKE_SOURCE_DIR}/tools/check_agent_python_scripts.py)
  add_test(NAME agent_python_scripts_selftest COMMAND ${PALEO_PYTHON3} ${CMAKE_SOURCE_DIR}/tools/check_agent_python_scripts.py --selftest)
  set_tests_properties(agent_python_scripts agent_python_scripts_selftest PROPERTIES
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    ENVIRONMENT "PYTHONUTF8=1;PYTHONDONTWRITEBYTECODE=1")
endif()

# ==== merged from cmake/extra-h6-agent-model-diagnostics.cmake ====
# 并行方向挂点：H6 agent-model-diagnostics（2026-11-22 批次）
# 模型接入诊断与兼容探测：有界模型目录发现（GET /models，可缺席）、
# 文本/流式探测（复用生产 LlmClient，不改 G1 状态机）、工具往返内存协议
# 探测（诊断专用 echo，零业务副作用）、有界脱敏报告、原生配置流程装配。
# 约定见 CMakeLists.txt「并行开发挂点」：本任务新增源文件/测试在这里登记。
# E7 第三刀（RFC #1190 候选 C）：llmdiagnostics 组迁入 paleo_workflow_llmdiagnostics。
# 模式同 paleo_workflow_{results,tile,unitonnx,stratigraphy,dataops}。
# 不挪目录；子库只链下层（paleo_ai / Qt），主库 PUBLIC 链子库。
add_library(paleo_workflow_llmdiagnostics INTERFACE)
add_library(paleo_workflow_llmdiagnostics_obj OBJECT)
target_sources(paleo_workflow_llmdiagnostics_obj PRIVATE
  src/workflow/llmconnectiondiagnostics.cpp  # 功能层：诊断协调器（W2/W4/W5）
  src/workflow/llmmodelinventory.cpp         # 功能层：有界目录发现（W3）
  src/workflow/llmdiagnosticreport.cpp       # 功能层：报告渲染（W6）
)
# 显式挂 Q_OBJECT 头，避免 AUTOMOC 漏扫。
target_sources(paleo_workflow_llmdiagnostics_obj PRIVATE
  src/workflow/llmconnectiondiagnostics.h
  src/workflow/llmmodelinventory.h
  src/workflow/llmdiagnosticreport.h
  src/workflow/llmdiagnosticcontract.h
)
target_include_directories(paleo_workflow_llmdiagnostics_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
# llmcredentialguard 在 paleo_ai；网络诊断用 Qt Network。禁止链回 paleo_workflow。
target_link_libraries(paleo_workflow_llmdiagnostics_obj PUBLIC paleo_ai Qt6::Core Qt6::Network)
target_link_libraries(paleo_workflow INTERFACE paleo_workflow_llmdiagnostics)
# P2e：ai UI 源已迁 paleo_ui_ai

# 诊断服务回归（QTcpServer 假服务器：目录/文本/流式/工具往返/取消/迟到/
# 凭据防回显/重定向/预算；真实生产入口，无外部账号）。
add_paleo_test(tst_h6_modeldiagnostics LIBS paleo_workflow_llmdiagnostics paleo_ai)
# 配置对话框诊断接缝与草稿字段一致性（真实 LlmConfigDialog +
# openAiConfiguration 闭环；totalTimeoutMs 保留、maxTokens 域守卫、
# 凭据来源判定、模型选择只填草稿）。
add_paleo_test(tst_h6_llmconfiguration LIBS paleo_ai paleo_ui_ai paleo_ui_theme paleo_workflow_aichat paleo_workflow_llmdiagnostics paleo_workflow)

# deb 闭包路线（Linux）：传递依赖（QGIS/Qt 全链）按前缀序解析——只注入测试
# 进程（ENVIRONMENT_MODIFICATION），ctest 本体不带该 LD_LIBRARY_PATH（系统
# expat/ctest 与前缀 expat 不同源，父进程注入会符号冲突；同 ORT 测试先例）。
if(PALEO_DEB_PREFIX)
  set(_paleo_h6_deb_libs
    "${CMAKE_SOURCE_DIR}/vendor/prefix/usr/${PALEO_DEB_MULTIARCH}"
    "${CMAKE_SOURCE_DIR}/vendor/prefix/usr/lib")
  list(GET _paleo_h6_deb_libs 0 _paleo_h6_deb_libs_0)
  list(GET _paleo_h6_deb_libs 1 _paleo_h6_deb_libs_1)
  set(_paleo_h6_deb_plugins
    "${CMAKE_SOURCE_DIR}/vendor/prefix/usr/${PALEO_DEB_MULTIARCH}/qt6/plugins")
  set_tests_properties(tst_h6_modeldiagnostics tst_h6_llmconfiguration PROPERTIES
    ENVIRONMENT_MODIFICATION
    "LD_LIBRARY_PATH=path_list_prepend:${_paleo_h6_deb_libs_0};LD_LIBRARY_PATH=path_list_prepend:${_paleo_h6_deb_libs_1};QT_PLUGIN_PATH=path_list_prepend:${_paleo_h6_deb_plugins}")
  unset(_paleo_h6_deb_plugins)
  unset(_paleo_h6_deb_libs)
endif()

# ==== merged from cmake/extra-i2-agent-unit-onnx-atoms.cmake ====
# I2（agent-unit-onnx-atoms，2026-11-24 批次）：地层单元 RMS → 本地 ONNX
# 推理原子（unit.onnx_predict v1 / paleo.unit_onnx_predict）。
# 专属实现文件（contract/operation/service/tools/wiring）+ 专属测试都挂这里；
# 共享注册缝只有根 manifest 一行与本文件内的 target_sources 追加。
#
# · paleo_workflow_unitonnx：冻结计划/物化/推理（数据+ai 依赖，两种构建
#   都编——无 ORT 构建里相关入口返回 ort_unavailable，测试断言结构化不可用）。
# · unitonnxservice.cpp 编入 paleo_workflow（需要 capabilityhost.h；与
#   paleo_workflow_unitonnx 的依赖方向一致）。
# · unitonnxtools.cpp 编入 paleo_ai（工具表族）；unitonnxwiring.cpp 编入
#   paleo_app（组装根）。
add_library(paleo_workflow_unitonnx INTERFACE)
add_library(paleo_workflow_unitonnx_obj OBJECT
  src/workflow/unitonnxcontract.cpp
  src/workflow/unitonnxoperation.cpp
)
target_include_directories(paleo_workflow_unitonnx_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_workflow_unitonnx_obj PUBLIC paleo_services_seismic paleo_services_capability paleo_services_runtime)
if(PALEO_HAVE_ORT)
  target_link_libraries(paleo_workflow_unitonnx_obj PUBLIC paleo_ai_onnx)
else()
  target_link_libraries(paleo_workflow_unitonnx_obj PUBLIC paleo_ai)
endif()
target_link_libraries(paleo_workflow INTERFACE paleo_workflow_unitonnx)
# P3h：ops 源已迁 paleo_workflow_ops
target_sources(paleo_ai_obj PRIVATE src/ai/chat/unitonnxtools.cpp)
target_sources(paleo_app_obj PRIVATE src/app/unitonnxwiring.cpp)

# 契约/物化/推理的单元级回归：真实 SeismicUnitInput + 受控 ORT 夹具模型，
# 不依赖 QGIS 视图/宿主。两种构建都注册（无 ORT 构建断言 ort_unavailable）。
add_paleo_test(tst_unit_onnx_operation LIBS paleo_workflow_unitonnx)

# Agent 级回归：真实工具解码 → 宿主适配器 → 持久 operation 链
# （prepare/compute-only/publish/重放/冲突/取消/恢复；documentsourcefixture
# + 单元/地震夹具，走生产 bindChatToolRunner 装配）。
if(PALEO_HAVE_ORT)
  add_paleo_test(tst_unit_onnx_agent LIBS paleo_app paleo_ai_onnx Paleo::paleo_data_service)
  set_tests_properties(tst_unit_onnx_operation tst_unit_onnx_agent PROPERTIES ENVIRONMENT_MODIFICATION
    "LD_LIBRARY_PATH=path_list_prepend:${CMAKE_SOURCE_DIR}/vendor/onnxruntime/lib")
else()
  # 无 ORT 构建档：就绪委托与有宿主的 readiness 路径按阶段给结构化不可用
  # （publish/列表不设门）；工具表保留静态路由。同 tst_agent_noort 口径。
  add_paleo_test(tst_unit_onnx_noort LIBS paleo_workflow)
endif()

# ==== merged from cmake/extra-i1-agent-geostat-atoms.cmake ====
# 并行方向挂点：codex/paleo-i1-agent-geostat-atoms-20261123（I1 地统计计算原子）
# 普通克里金与 SGS 的 Agent 面开放：v2 精确算法契约 + capability 行 + 严格
# 解码/受管样本物化 + CapabilityExecutionAdapter（capture/restore）+ 聊天
# 工具与产品装配。约定见 CMakeLists.txt「并行开发挂点」：新增源/测试一律
# 在本文件登记，不改根模块源列表。
#
# 目标归属：
#   · services/geostaticapabilityspec — v2 算法描述 + capability 行工厂；
#   · qgis/geostatsamplereader — 受管点样本的有界读取口（QgsVectorLayer
#     封装在 QGIS 层，workflow 不散布 qgs* 头）；
#   · workflow/geostatatom{contract,inputs,operation} — 严格解码/快照物化/
#     执行适配器（复用 Host/Recovery/TaskService 与 NativeCppAdapter 核）；
#   · ai/chat/geostatictools — paleo.geostat_kriging / paleo.geostat_sgs 工具
#     描述与嵌套 schema；
#   · app/geostaticwiring — 产品装配（aiwiring 单点调用）。

target_sources(paleo_services_core_obj PRIVATE )
target_sources(paleo_qgis_map_obj PRIVATE src/qgis/geostatsamplereader.cpp)
# P3h：ops 源已迁 paleo_workflow_ops
target_sources(paleo_ai_obj PRIVATE src/ai/chat/geostatictools.cpp)
target_sources(paleo_app_obj PRIVATE src/app/geostaticwiring.cpp)

# W2：严格解码/资源预算/冻结计划往返/注册表一致性（纯值，无 QGIS 运行时）。

# W3-W8：生产链端到端——真实 tool decode → Host adapter（capture）→
# TaskService → NativeCppAdapter 数值核 → OperationRecovery/receipt/发布。
# 与 tst_capability_recovery_native 同口径的模块面。
add_paleo_test(tst_geostat_atom_operation LIBS paleo_workflow paleo_services paleo_store paleo_algorithms)

# ==== merged from cmake/extra-agent-python-generated.cmake ====
# Generated programs use the same SDK input, task/operation and publication contracts.
target_sources(paleo_services_pythonanalysis_obj PRIVATE src/services/pythonoutputjson.cpp
  src/services/pythongenerated.cpp src/services/pythongeneratedreport.cpp)
target_sources(paleo_services_pythonanalysis_obj PRIVATE
  src/services/pythonnumericoutput.cpp src/services/pythonnumericoutput_csv.cpp)
target_sources(paleo_services_pythonruntime_obj PRIVATE src/services/pythonsandboxprovider.cpp)
target_sources(paleo_services_core_obj PRIVATE )
# P3g：python workflow 源已迁 paleo_workflow_python
# tst_pythonsandboxreadiness 已并入 extra-agent-python.cmake 的 #980 第四十二批 runner。
# #980 第四十一批：5 个 Python generated/output services QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 5 份
# paleo_services_pythonanalysis 静态闭包。合并资格：测试类名唯一；helper 均在
# anonymous namespace、fixture 命名空间或类/函数局部；无 QFINDTESTDATA/__FILE__/
# applicationFilePath 夹具依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_python_generated_services_batch
  MODULE services_pythonanalysis
  LIBS paleo_services_pythonanalysis Qt6::Gui
  TESTS
    tst_pythongenerated
    tst_pythonimageoutput
    tst_pythonnumericoutput
    tst_pythonnumerictable
    tst_pythonseismictrace
  SOURCES
    tests/services/tst_pythongenerated.cpp
    tests/services/tst_pythonimageoutput.cpp
    tests/services/tst_pythonnumericoutput.cpp
    tests/services/tst_pythonnumerictable.cpp
    tests/services/tst_pythonseismictrace.cpp)

# #980 第三十二批：3 个 Python 生成/输出编排 workflow QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 3 份
# paleo_workflow+QtConcurrent 静态闭包。tst_pythonnumerictableoperations 因
# QFINDTESTDATA 夹具查找暂留独立，不扩大本批 blast radius。
add_paleo_test_batch(tst_python_generated_ops_batch
  MODULE workflow
  LIBS paleo_workflow Qt6::Concurrent
  TESTS
    tst_pythongeneratedoperations
    tst_pythongeneratedoutputs
    tst_pythontableoutputoperations
  SOURCES
    tests/workflow/tst_pythongeneratedoperations.cpp
    tests/workflow/tst_pythongeneratedoutputs.cpp
    tests/workflow/tst_pythontableoutputoperations.cpp)

# ==== merged from cmake/extra-agent-python-numeric-table.cmake ====
# Explicit SDK table projection input; REPORT v1 and old generated-curve restorers remain separate.
target_sources(paleo_services_pythonanalysis_obj PRIVATE
  src/services/pythongeneratedreportcontent.cpp
  src/services/pythonnumerictable_selection.cpp src/services/pythonnumerictable_materialize.cpp
  src/services/pythonnumerictable_metadata.cpp src/services/pythonnumerictablereport.cpp
  src/services/pythonnumerictablequery.cpp src/services/pythontableoutputschema.cpp)
target_sources(paleo_services_query_obj PRIVATE src/services/projectquery_numeric_table.cpp)
target_link_libraries(paleo_services_query_obj PUBLIC paleo_services_pythonanalysis_obj)
target_sources(paleo_services_core_obj PRIVATE )
# P3g：python workflow 源已迁 paleo_workflow_python
target_sources(paleo_app_agentproviders_obj PRIVATE src/app/pythoninputbinding_internal.cpp src/app/pythonnumerictablewiring.cpp)
# tst_pythonnumerictable 已并入 extra-agent-python-generated.cmake 的 #980 第四十一批 runner。
add_paleo_test(tst_pythonnumerictablewiring LIBS paleo_app_agentproviders)
add_paleo_test(tst_pythonnumerictableoperations LIBS paleo_workflow Qt6::Concurrent)
option(PALEO_TEST_PYTHON_NUMERIC_TABLE_NATIVE "Register real managed numeric table and legacy-v1 business acceptance" OFF)
if(PALEO_TEST_PYTHON_NUMERIC_TABLE_NATIVE)
  add_paleo_test(tst_pythonnumerictable_native LIBS paleo_app_agentproviders Qt6::Concurrent)
  add_paleo_test(tst_pythontableoutput_native LIBS paleo_app_agentproviders Qt6::Concurrent)
endif()

# ==== merged from cmake/extra-agent-python-seismic-trace.cmake ====
# Exact trace input uses the existing authenticated range index and controlled REPORT worker.
target_sources(paleo_services_pythonanalysis_obj PRIVATE
  src/services/pythonseismictrace_selection.cpp src/services/pythonseismictrace_materialize.cpp
  src/services/pythonseismictrace_metadata.cpp src/services/pythonseismictracereport.cpp src/services/pythonseismictracequery.cpp)
target_sources(paleo_services_query_obj PRIVATE src/services/projectquery_seismic_trace.cpp)
target_link_libraries(paleo_services_pythonanalysis_obj PUBLIC paleo_services_artifactreader_obj)
# P3d：seismic workflow 源已迁 paleo_workflow_seismic
target_sources(paleo_app_agentproviders_obj PRIVATE src/app/pythonseismictracewiring.cpp)
# tst_pythonseismictrace 已并入 extra-agent-python-generated.cmake 的 #980 第四十一批 runner。
add_paleo_test(tst_pythonseismictracewiring LIBS paleo_app_agentproviders Qt6::Concurrent)
option(PALEO_TEST_PYTHON_SEISMIC_TRACE_NATIVE "Register real managed authenticated seismic-trace business acceptance" OFF)
if(PALEO_TEST_PYTHON_SEISMIC_TRACE_NATIVE)
  add_paleo_test(tst_pythonseismictrace_native LIBS paleo_app_agentproviders Qt6::Concurrent)
endif()

# ==== merged from cmake/extra-agent-python-outputs.cmake ====
# Versioned three-port output sets; host alone encodes PNG. Runtime/deploy stays QtCore.
target_sources(paleo_services_pythonanalysis_obj PRIVATE
  src/services/pythonimageoutput.cpp src/services/pythongeneratedoutputschema.cpp)
target_link_libraries(paleo_services_pythonanalysis_obj PRIVATE Qt6::Gui)
target_sources(paleo_services_core_obj PRIVATE )
# P3g：python workflow 源已迁 paleo_workflow_python
# tst_pythonimageoutput 已并入 extra-agent-python-generated.cmake 的 #980 第四十一批 runner。
option(PALEO_TEST_PYTHON_GENERATED_OUTPUTS_NATIVE "Register real SDK/Python three-port output acceptance" OFF)
if(PALEO_TEST_PYTHON_GENERATED_OUTPUTS_NATIVE)
  add_paleo_test(tst_pythongeneratedoutputs_native LIBS paleo_app_agentproviders Qt6::Concurrent Qt6::Gui)
endif()
option(PALEO_TEST_PI_GENERATED_OUTPUTS_NATIVE "Register actual Pi/Host/SDK/Python output acceptance" OFF)
if(PALEO_TEST_PI_GENERATED_OUTPUTS_NATIVE)
  add_paleo_test(tst_pigeneratedoutputs_native LIBS paleo_app_agentproviders Qt6::Concurrent Qt6::Gui Qt6::Network)
  if(WIN32)
    # AppContainer creates its ephemeral profile in the real per-user registry.
    set_property(TEST tst_pigeneratedoutputs_native APPEND PROPERTY
      ENVIRONMENT_MODIFICATION "PALEO_TEST_REGISTRY_HIVE=set:native")
  endif()
endif()

# ==== merged from cmake/extra-g1-agent-model-transport.cmake ====
# 并行方向挂点：G1 agent-model-transport（2026-11-21）
# 模型通信：有界传输（attempt 冻结/双时限/字节预算）、SSE 流式协议
# （按字节边界分帧、工具调用完整性、统一终态裁决）、配置提交一致性
# 与对外内容凭据边界。
#
# 约定见 CMakeLists.txt「并行开发挂点」：本任务新增的源文件/测试在这里
# 登记；对已有模块（paleo_ai/paleo_workflow）只追加私有 TU，不动既有清单。
target_sources(paleo_ai_obj PRIVATE
  src/ai/chat/llmstreamparser.cpp    # SSE 解析器实现（自 llmclient.cpp 拆出）
  src/ai/chat/llmcredentialguard.cpp # 结构化凭据防回显（llmclient/runner 共用）
  src/ai/chat/llmconfigcommit.cpp    # applyConfig 串行提交/补偿协议
)

# 直连 LlmClient 的传输回归（QTcpServer 假服务器 + QNetworkReply 替身）。
add_paleo_test(tst_g1_modeltransport LIBS paleo_ai)
# 配置提交协议（注入式存储钩子）与 applyConfig 接线。
add_paleo_test(tst_g1_configcommit LIBS paleo_workflow paleo_ai)
# 凭据边界：runFaciesModels 两出口 + LlmClient 诊断脱敏（真实 HTTP 夹具）。
add_paleo_test(tst_g1_credentialboundary LIBS paleo_app)

# ==== merged from cmake/extra-g2-agent-turn-execution.cmake ====
# G2（agent-turn-execution，2026-11-21）：回合执行闭环专属测试接线。
# 原生/受控 Pi 两引擎的落盘边界与终态一致性；生产改动在既有
# paleo_workflow 源内（aichatcontroller* / pichatbridge*），此处只挂测试。
add_paleo_test(tst_g2_turncheckpoint LIBS paleo_workflow paleo_ai)

# ==== merged from cmake/extra-h7-agent-result-retrieval.cmake ====
# H7（agent-result-retrieval，2026-11-22）：临时工具结果在最终应答配额下的
# 连续检索与完整性。生产改动在既有 chatresultstore* / aichattoolrunner* /
# aichatcontroller_toolloop / toolresultprotocol 源内，此处只挂本任务测试：
#   · tst_h7_resultbudget    纯值/存储：最终 envelope 计价、连续分页、TTL。
#   · tst_h7_resultwire      真实 controller/runner/loopback（原生 + 受控 Pi）。
add_paleo_test(tst_h7_resultbudget LIBS paleo_workflow_results)
add_paleo_test(tst_h7_resultwire LIBS paleo_workflow paleo_ai)

# ==== merged from cmake/extra-xplot-sup-supervised.cmake ====
# 方向46 交会有监督分类：监督分类核（LDA/QDA/kNN + 交叉验证）。
# 归口 agent-A；并行方向惯例——只在本文件追加 target_sources/add_paleo_test。
# tst_supervised 已并入 #980 第十八批 tst_cluster_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algorithms_obj PRIVATE src/algorithms/cluster/supervised.cpp)

# ==== merged from cmake/extra-xplot-sup-em.cmake ====
# 方向46 交会有监督分类：GMM 分块 EM（超内存预算自动分块）。
# cluster.cpp 本体已在 extra-crossplot-facies.cmake 登记，本文件只补测试。
# tst_gmm_chunked 已并入 #980 第十八批 tst_cluster_algorithms_batch，保留 ctest 逻辑名不变。
set_tests_properties(tst_gmm_chunked PROPERTIES RUN_SERIAL TRUE)

# ==== merged from cmake/extra-xplot-sup-som.cmake ====
# 方向46 交会有监督分类：SOM 自组织图（第二无监督族）。
# 归口 agent-C；并行方向惯例——只在本文件追加 target_sources/add_paleo_test。
# tst_som 已并入 #980 第十八批 tst_cluster_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algorithms_obj PRIVATE src/algorithms/cluster/som.cpp)

# ==== merged from cmake/extra-xplot-sup-service.cmake ====
# 方向46 交会有监督分类：domain/services/workflow 集成（训练集/监督分支/置信度伴生栅格）。
# 归口 agent-D；并行方向惯例——只在本文件追加 target_sources/add_paleo_test。
target_sources(paleo_services_core_obj PRIVATE )
add_paleo_test(tst_faciessupervised LIBS paleo_workflow)

# ==== merged from cmake/extra-xplot-sup-ui.cmake ====
# 方向46 交会有监督分类：交会页 UI（标注/训练/推理/质量展示）。
# 归口 agent-E；并行方向惯例——只在本文件追加 target_sources/add_paleo_test。

# ==== merged from cmake/extra-p4-onnx-prediction.cmake ====
# P4（2026-11-19）：原生 ONNX 预测准入、血缘与发布闭环。
# · onnxruntimeprobe：ORT C API 准入探测（首包装对象前），编入 paleo_ai_onnx
#   （无 ORT 构建该目标不存在——探测语义由编译期 PALEO_HAVE_ORT=0 表达，
#   target_sources 仅在有目标时生效）。
# · predictionpublication：预测发布协调（提交事实查询），编入 paleo_workflow。
# · tst_p4_onnx_prediction：两种构建都注册——无 ORT 构建断言「明确不可用」
#   （不是 QSKIP 也不是成功推理）。
if(TARGET paleo_ai_onnx)
  target_sources(paleo_ai_onnx PRIVATE src/ai/onnxruntimeprobe.cpp)
endif()
# P3f：mapping 编排已迁 paleo_workflow_mapping
add_paleo_test(tst_p4_onnx_prediction LIBS paleo_workflow)
if(PALEO_HAVE_ORT)
  # 与 paleo-tests.cmake 的 onnx 族同口径：受控 ORT 运行库前置进
  # LD_LIBRARY_PATH（path_list_prepend 不吞 paleo-dev 注入的 deb 前缀）。
  set_tests_properties(tst_p4_onnx_prediction PROPERTIES ENVIRONMENT_MODIFICATION
    "LD_LIBRARY_PATH=path_list_prepend:${CMAKE_SOURCE_DIR}/vendor/onnxruntime/lib")
endif()

# ==== merged from cmake/extra-g3-agent-tool-contracts.cmake ====
# G3/agent-tool-contracts — Agent 工具声明、参数准入与上下文资格一致性
#（2026-11-21，docs/progress/g3-agent-tool-contracts-20261121.md）。
# query_project 主题字段契约单源（services/projectquerytopics）：工具表
# （paleo_ai 的 domaintools）与服务查询（paleo_services_query）共用一份；
# paleo_ai 显式链接查询契约所在库表达该依赖（功能层 → 数据层，无环）。
target_sources(paleo_services_query_obj PRIVATE src/services/projectquerytopics.cpp)
target_link_libraries(paleo_ai_obj PUBLIC paleo_services_query)
add_paleo_test(tst_agent_tool_contracts LIBS paleo_workflow paleo_ai)
# 层位建议资格夹具需真 ORT 小模型的用例在文件内 #if PALEO_HAVE_ORT 守卫，
# 其余快照/枚举/主题收敛用例在无 ORT 构建同样注册运行。
if(PALEO_HAVE_ORT)
  add_paleo_test(tst_agent_tool_readiness LIBS paleo_workflow paleo_ai_onnx)
else()
  add_paleo_test(tst_agent_tool_readiness LIBS paleo_workflow paleo_ai)
endif()

# ==== merged from cmake/extra-g4-agent-operation-recovery.cmake ====
# G4：持久 operation 记录完整性、私有命名空间与恢复边界。
# 新增源码经 target_sources 挂入分层库（不动共享清单）；测试用最小链接集。
target_sources(paleo_store_obj PRIVATE
  src/metadata/operationnamespace.cpp)
target_sources(paleo_workflow_session_obj PRIVATE
  src/workflow/operationprivatedir.cpp)
add_paleo_test(tst_agent_operation_namespace LIBS paleo_store)
add_paleo_test(tst_agent_operation_integrity LIBS paleo_workflow paleo_services paleo_store)

# ==== merged from cmake/extra-g5-agent-conversation-workbench.cmake ====
# 并行方向挂点：G5 agent-conversation-workbench（2026-11-21 批次）
# AI 助手原生会话工作台：上下文归属、实时+历史统一工具卡、operation 三轴
# 状态/详情/控制（经既有 CapabilityRecovery）、草稿与键盘生命周期、有界呈现。
# 约定见 CMakeLists.txt「并行开发挂点」：新增源文件/测试一律在这里登记，
# 不直接改根 CMakeLists 的模块源列表（并行分支在此汇合零冲突）。
# P2e：ai UI 源已迁 paleo_ui_ai
target_sources(paleo_app_obj PRIVATE
  src/app/aiconversationwiring.cpp             # 组装根：adapter 注入（幂等重挂）
)

# G5 纯投影单测（无 UI）：envelope/raw/坏 JSON 归一、历史关联、UTF-8 边界。
# G5 adapter 单测：真实 CapabilityHost/CapabilityRecovery/OperationLog 本地
# 工程（tst_capability_recovery 的 Host 夹具口径），覆盖门禁/去重/代次。
# G5 dock 级测试（FakeLlmServer loopback）：历史卡恢复、草稿/键盘生命周期、
# 上下文条、有界卡窗口（paleo_ui 最小链接集）。
add_paleo_test(tst_g5_conversation_workbench LIBS paleo_ai paleo_services_toolresults paleo_ui_ai paleo_ui_theme paleo_workflow_aichat paleo_workflow_capability)
# G5 真实装配测试：AppContext + PaleoMainWindow + attachAiAssistant +
# installConversationPresentation 全链（真实主窗 AI 页签证据，W9）。
add_paleo_test(tst_g5_assembly LIBS paleo_ai paleo_app paleo_io paleo_qgis_map paleo_ui_ai paleo_ui_common paleo_ui_shell paleo_ui_theme paleo_workflow_aichat)
if(TARGET paleo_lrelease)
  target_compile_definitions(tst_g5_assembly PRIVATE PALEO_TEST_HAS_TRANSLATIONS)
endif()

# ==== merged from cmake/extra-h1-agent-context-budget.cmake ====
# H1（agent-context-budget，2026-11-22）：长会话上下文投影与请求预算专属
# 接线。aichatcontextprojection 已归 paleo_workflow_aichat（extra-workflow-aichat.cmake）；
# 此处只保留测试 batch，不再 target_sources 回 paleo_workflow 伞。

# #980 第三十一批：4 个 agent 上下文预算/会话归档 workflow QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 4 份
# paleo_workflow+paleo_ai 静态闭包。合并资格：测试类名唯一；helper 均在类内、
# 函数局部或 anonymous namespace；无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具
# 依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_agent_context_archive_batch
  MODULE workflow
  LIBS paleo_workflow paleo_ai
  TESTS
    tst_h1_contextprojection
    tst_h1_requestassembly
    tst_h2_capacitygates
    tst_h2_recentarchives
  SOURCES
    tests/workflow/tst_h1_contextprojection.cpp
    tests/workflow/tst_h1_requestassembly.cpp
    tests/workflow/tst_h2_capacitygates.cpp
    tests/workflow/tst_h2_recentarchives.cpp)

# ==== merged from cmake/extra-h3-agent-plan-outputs.cmake ====
# H3｜版本化 DAG 的显式多成果（v2 plan exports）。
# 源码进 paleo_workflow；测试走 add_paleo_test 的最小链接集
#（与 tst_capability_recovery_native 同口径，含 catalog/lock 夹具所需模块）。
# P3e：capability 源已迁 paleo_workflow_capability
add_paleo_test(tst_h3_plan_outputs LIBS paleo_workflow paleo_services paleo_store paleo_algorithms)
add_paleo_test(tst_h3_plan_publication LIBS paleo_workflow paleo_services paleo_store paleo_algorithms)

# ==== merged from cmake/extra-h5-agent-plan-workbench.cmake ====
# 并行方向挂点：H5 agent-plan-workbench（2026-11-22 批次）
# Agent v1 计算计划的提案、原生审阅与显式执行闭环：纯预检提案工具
# （paleo.workflow_plan_preview，decode+validatePlan 零执行）、计划展示/
# 执行 adapter（aiplanpresentation，经既有 CapabilityHost::preparePlan →
# start → CapabilityRecovery）、原生审阅面板与主窗装配。
# 约定见 CMakeLists.txt「并行开发挂点」：新增源文件/测试一律在这里登记，
# 不直接改根 CMakeLists 的模块源列表（并行分支在此汇合零冲突）。
target_sources(paleo_ai_obj PRIVATE
  src/ai/chat/planpreviewtool.cpp           # 功能层：工具声明/schema/契约常量
)
# P2e：ai UI 源已迁 paleo_ui_ai
target_sources(paleo_app_obj PRIVATE
  src/app/aiplanwiring.cpp                  # 组装根：计划 adapter 注入（幂等重挂）
)

# H5 严格边界单测（无 UI）：解码矩阵、提案契约、digest/请求身份、工具表
# 声明与分派、runner 入口（无宿主纯路径）。
add_paleo_test(tst_h5_plan_preview LIBS paleo_workflow paleo_ai)
# H5 adapter 单测：真实 CapabilityHost/CapabilityRecovery/OperationLog 本地
# 工程（tst_capability_recovery_native 的 Host 夹具口径），覆盖门禁/幂等/
# accept 后调度失败 lookup/已知身份恢复/取消矩阵。
add_paleo_test(tst_h5_plan_presentation LIBS paleo_workflow paleo_services paleo_store)
# H5 面板级测试：审阅面板打开/编辑/重新预检/按钮判定（paleo_ui 最小链接集）。
# tst_h5_plan_workbench 已并入 extra-ai-chat.cmake 的 #980 第四十七批 runner。
# H5 真实装配测试：AppContext + PaleoMainWindow + installConversationPresentation
# → 计划 presenter/dock/面板接线（真实主窗证据，W9）。
add_paleo_test(tst_h5_plan_assembly LIBS paleo_ai paleo_app paleo_ui_ai paleo_ui_shell paleo_ui_theme paleo_workflow_aichat)

# ==== merged from cmake/extra-h2-agent-session-archive.cmake ====
# H2（agent-session-archive，2026-11-22）：私有会话档案有界读写、容量准入
target_sources(paleo_ai_obj PRIVATE
  src/ai/chat/chatsessionarchive.cpp
  src/ai/chat/chatsessionindex.cpp)
# P3b/P3d：原 paleo_workflow 源已迁子库（此处不再 target_sources）
# P2e：ai UI 源已迁 paleo_ui_ai
add_paleo_test(tst_h2_sessionarchive LIBS paleo_ai)
# tst_h2_sessioncombo 已并入 extra-ai-chat.cmake 的 #980 第四十七批 runner。

# ==== merged from cmake/extra-h4-agent-operation-discovery.cmake ====
# H4：当前 Agent 作用域的持久 operation 发现与关系分页（paleo.operation_list）。
# 新增源码经 target_sources 挂入分层库（不动共享清单）；测试用最小链接集。
# P3e：operation discovery 归 paleo_workflow_capability（与 recovery/operation log 同层）
target_sources(paleo_workflow_capability_obj PRIVATE
  src/workflow/operationdiscovery.cpp)
target_sources(paleo_ai_obj PRIVATE
  src/ai/chat/operationdiscoverytools.cpp)
add_paleo_test(tst_h4_operation_list_tool LIBS paleo_workflow paleo_ai)

# #980 第三十六批：operation discovery/presentation workflow 两个 QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 2 份
# paleo_workflow+paleo_services+paleo_store 静态闭包。合并资格：测试类名唯一；
# helper 均在类内、函数局部或 anonymous namespace；无 QFINDTESTDATA/__FILE__/
# applicationFilePath 夹具依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_operation_workflow_batch
  MODULE workflow
  LIBS paleo_workflow paleo_services paleo_store
  TESTS
    tst_g5_operation_presentation
    tst_h4_operation_discovery
  SOURCES
    tests/workflow/tst_g5_operation_presentation.cpp
    tests/workflow/tst_h4_operation_discovery.cpp)

# ==== merged from cmake/extra-i3-agent-map-display-atoms.cmake ====
# I3：受管图层与地图显示原子（paleo.map_layer* 五工具）。
# 新增源码经 target_sources 挂入分层库（不动共享清单）；测试用最小链接集。
target_sources(paleo_ai_obj PRIVATE
  src/ai/chat/mapdisplaytools.cpp)
# P3e：capability 源已迁 paleo_workflow_capability
target_sources(paleo_qgis_map_obj PRIVATE
  src/qgis/agentmapdisplayadapter.cpp)
target_sources(paleo_app_obj PRIVATE
  src/app/agentmapdisplaywiring.cpp)
# GUI 证据走真实 LayerTreePanel/属性业务页（手动 PALEO_I3_GUI_EVIDENCE_DIR
# 触发；offscreen 车道只跑断言），故链接 paleo_ui。
add_paleo_test(tst_i3_map_display_atoms LIBS paleo_workflow paleo_qgis paleo_ai paleo_qgis_map paleo_services_runtime paleo_store paleo_ui_shell paleo_workflow_aichat paleo_workflow_capability)

# ==== merged from cmake/extra-j2-agent-map-observation-atoms.cmake ====
# J2：受管地图只读观测与空间证据原子（paleo.map_observation_schema /
# paleo.map_identify_features / paleo.map_feature_get / paleo.map_sample_raster）。
target_sources(paleo_ai_obj PRIVATE
  src/ai/chat/mapobservationtools.cpp)
# P3e：capability 源已迁 paleo_workflow_capability
target_sources(paleo_qgis_map_obj PRIVATE
  src/qgis/agentmapobservationadapter.cpp
  src/qgis/agentmapobservation_vector.cpp
  src/qgis/agentmapobservation_raster.cpp)
target_sources(paleo_app_obj PRIVATE
  src/app/agentmapobservationwiring.cpp)

add_paleo_test(tst_j2_map_observation_atoms LIBS paleo_workflow paleo_qgis paleo_ai paleo_linkage paleo_qgis_map paleo_services_hostcontext paleo_services_runtime paleo_store paleo_workflow_aichat paleo_workflow_capability)
add_paleo_test(tst_j2_map_observation_pi_wire LIBS paleo_workflow paleo_qgis paleo_ai paleo_app paleo_qgis_map paleo_services_hostcontext paleo_services_piagent paleo_services_runtime paleo_store paleo_workflow_aichat paleo_workflow_capability)
target_sources(tst_j2_map_observation_pi_wire PRIVATE src/app/agentmapobservationwiring.cpp)
if(PALEO_TEST_PI_NATIVE)
  target_compile_definitions(tst_j2_map_observation_pi_wire PRIVATE PALEO_TEST_PI_NATIVE=1)
endif()

# ==== merged from cmake/extra-i5-agent-capability-discovery.cmake ====
# 并行方向挂点：I5 agent-capability-discovery（2026-11-23 批次）
# Agent 使用的原子能力发现、精确契约解释与纯候选参数预检：
# paleo.capability_inspect（list/describe/check 封闭三模式）。
# services 层只读投影 + AlgorithmSpecRegistry 全版本枚举接缝；workflow 层
# 纯检查服务与 runner 分支；ai/chat 工具声明。零业务副作用：不 prepare/
# start、不占 Host 票据、不触发 provider/模型/文件读取/UI。
# 约定见 CMakeLists.txt「并行开发挂点」：新增源文件/测试一律在这里登记。
target_sources(paleo_ai_obj PRIVATE
  src/ai/chat/capabilityinspectiontool.cpp     # 功能层：工具声明/schema/契约常量
)
# P3e：agentcapabilityinspection → paleo_workflow_capability

# I5 严格边界单测（无 UI）：services 投影逐字段对照注册表、多版本无遗漏/
# 不合并；检查服务反例矩阵（contours/wellfacies/AiToolSpec-only/View 命令）、
# 伪造 authority 不授予任何权限、纯策略判定与 not_checked 语义。
# tst_i5_capabilitydescription 已并入 extra-services-runtime.cmake 的 #980 第四十五批 runner。
add_paleo_test(tst_i5_capabilityinspection LIBS paleo_workflow paleo_ai paleo_services)
# I5 接线测试：runner 精确分支/readiness 纯路径/availableTools 登记/预算与
# 世代守卫；真实 controller + loopback 模型端点上的 list→describe→check→
# 显式原工具调用闭环（检查阶段零执行计数，最后真实执行走原链）。
add_paleo_test(tst_i5_capabilityinspection_wire LIBS paleo_workflow paleo_ai paleo_services paleo_store)

# ==== merged from cmake/extra-i4-agent-semantic-navigation-atoms.cmake ====
# I4：基于业务身份的井、地震与地图导航原子（六个 paleo.navigation*/
# select_wells/clear_well_selection/map_locate/open_well_view/open_seismic_line）。
# 新增源码经 target_sources 挂入分层库（不动共享清单）；测试用最小链接集。
target_sources(paleo_ai_obj PRIVATE
  src/ai/chat/navigationtools.cpp)
# P3e：capability 源已迁 paleo_workflow_capability
target_sources(paleo_qgis_map_obj PRIVATE
  src/qgis/agentmapnavigation.cpp)
target_sources(paleo_ui_shell_obj PRIVATE
  src/ui/paleomainwindow_agent_navigation.cpp)
target_sources(paleo_app_obj PRIVATE
  src/app/agentnavigationwiring.cpp)
# 导航原子覆盖真实选择总线/主画布/预览页与 runner 分派：链 paleo_ui +
# paleo_qgis + paleo_workflow（offscreen 断言；真实可见窗口验证走手动
# PALEO_I4_GUI_EVIDENCE_DIR 流程，同 I3 先例）。
add_paleo_test(tst_i4_navigation_atoms LIBS paleo_workflow paleo_qgis paleo_ai paleo_io paleo_linkage paleo_qgis_map paleo_services_preview paleo_services_runtime paleo_store paleo_ui_ai paleo_ui_preview paleo_workflow_capability)
target_compile_definitions(tst_i4_navigation_atoms PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")

# ==== merged from cmake/extra-k1-agent-trace-inversion-atoms.cmake ====
# 并行方向挂点：codex/paleo-k1-agent-trace-inversion-atoms-20261129（K1 受管单道相对阻抗反演原子）
# seismic.trace_relative_inversion @ 1（工具 paleo.trace_relative_inversion）与只读工具
# paleo.trace_inversion_inputs / paleo.trace_inversion_read。专属实现与测试在此登记。
# P4c：源已迁出 paleo_services
# P3h：ops 源已迁 paleo_workflow_ops
target_sources(paleo_ai_obj PRIVATE src/ai/chat/traceinversiontools.cpp)
target_sources(paleo_app_obj PRIVATE src/app/traceinversionwiring.cpp)

add_paleo_test(tst_k1_trace_inversion_contract LIBS paleo_ai)
add_paleo_test(tst_k1_trace_inversion_inputs LIBS paleo_app paleo_ai Qt6::Sql)
add_paleo_test(tst_k1_trace_inversion_numeric LIBS paleo_services paleo_algorithms)
add_paleo_test(tst_k1_trace_inversion_operations LIBS paleo_app paleo_ai)
add_paleo_test(tst_k1_trace_inversion_read LIBS paleo_app paleo_ai)
add_paleo_test(tst_k1_trace_inversion_pi LIBS paleo_app paleo_ai)
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_k1_trace_inversion_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()

# ==== merged from cmake/extra-l1-agent-synthetic-trace-atoms.cmake ====
# 并行方向挂点：codex/paleo-l1-agent-synthetic-trace-atoms-20261130（L1 受管井曲线合成地震记录原子）
# well.synthetic_trace @ 1（工具 paleo.synthetic_trace）与只读工具
# paleo.synthetic_inputs / paleo.synthetic_trace_read。专属实现与测试在此登记。
target_sources(paleo_algorithms_obj PRIVATE
  src/algorithms/synthetictrace.cpp)
# P4c：源已迁出 paleo_services
# P3h：ops 源已迁 paleo_workflow_ops
target_sources(paleo_ai_obj PRIVATE src/ai/chat/synthetictools.cpp)
target_sources(paleo_app_obj PRIVATE src/app/synthetictracewiring.cpp)

add_paleo_test(tst_l1_synthetic_kernel LIBS paleo_algorithms paleo_services)
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_l1_synthetic_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()

# ==== merged from cmake/extra-m3-agent-tool-catalog-selection.cmake ====
# 并行方向挂点：codex/paleo-m3-agent-tool-catalog-selection-20261201（M3 有预算的工具目录与按需声明）
# paleo.select_tools 工具声明与静态校验、快照规范摘要与预算规划器、
# Runner 声明切换分支、UI 工具声明摘要，以及四组 M3 独立验收测试。
target_sources(paleo_ai_obj PRIVATE
  src/ai/chat/toolselectiontools.cpp)
# P3b/P3d：原 paleo_workflow 源已迁子库（此处不再 target_sources）
# P2e：ai UI 源已迁 paleo_ui_ai
add_paleo_test(tst_m3_tool_selection_planner LIBS paleo_workflow paleo_ai paleo_services)
add_paleo_test(tst_m3_tool_selection_controller LIBS paleo_ai paleo_services_runtime paleo_store paleo_ui_ai paleo_workflow_aichat paleo_workflow_capability paleo_workflow_results paleo_workflow paleo_services Qt6::Widgets Qt6::Network)
add_paleo_test(tst_m3_tool_selection_pi_protocol LIBS paleo_workflow paleo_ai paleo_services paleo_services_piagent)
add_paleo_test(tst_m3_tool_selection_pi_e2e LIBS paleo_workflow paleo_ai paleo_services paleo_store paleo_services_piagent Qt6::Network)

if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_m3_tool_selection_pi_protocol tst_m3_tool_selection_pi_e2e APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()

# ==== merged from cmake/extra-m4-agent-curve-expression-atoms.cmake ====
# 并行方向挂点：codex/paleo-m4-agent-curve-expression-atoms-20261201（M4 受管测井曲线受限表达式计算原子）
# well.curve_expression @ 1（工具 paleo.curve_expression）与只读 typed 读取
# paleo.curve_expression_read。专属实现与测试在此登记；共享注册缝仅限 CMakeLists.txt
# _paleo_extra_manifest 一行与少数装配入口。
# P4c：well 源已迁 paleo_services_well
# P3h：ops 源已迁 paleo_workflow_ops
target_sources(paleo_ai_obj PRIVATE src/ai/chat/curveexpressiontools.cpp)
target_sources(paleo_app_obj PRIVATE src/app/curveexpressionwiring.cpp)

add_paleo_test(tst_m4_curveexpression_contract LIBS paleo_ai paleo_services paleo_algorithms Qt6::Sql)
add_paleo_test(tst_m4_curveexpression_compiler LIBS paleo_ai paleo_services paleo_algorithms)
add_paleo_test(tst_m4_curveexpression_operations LIBS paleo_app paleo_ai Qt6::Sql)
add_paleo_test(tst_m4_curveexpression_pi LIBS paleo_app paleo_ai Qt6::Sql)
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_m4_curveexpression_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()

# ==== merged from cmake/extra-m1-agent-cluster-model-atoms.cmake ====
# 并行方向挂点：codex/paleo-m1-agent-cluster-model-atoms-20261201（M1 受管多曲线原生聚类模型拟合与应用原子）
# well.cluster_model @ 1（工具 paleo.well_cluster）与只读工具 paleo.well_cluster_read。
# 把既有 cluster::kmeans / 对角 GMM / predict 数值核接入生产 Agent；专属实现与测试在此登记。
# P4c：well 源已迁 paleo_services_well
# P3h：ops 源已迁 paleo_workflow_ops
target_sources(paleo_ai_obj PRIVATE src/ai/chat/wellclustertools.cpp)
target_sources(paleo_app_obj PRIVATE src/app/wellclusterwiring.cpp)

add_paleo_test(tst_m1_cluster_contract LIBS paleo_ai)
add_paleo_test(tst_m1_cluster_model LIBS paleo_services paleo_algorithms)
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_m1_cluster_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()

# 9 个 agent 原子集成测试（l1 合成地震记录/m1 聚类/m4 曲线表达式的 inputs/operations/pi/runner）
# 已并入共享 runner——ctest 逻辑名、逐项进程、输出文件、沙箱与 label 不变，只是不再
# 重复链接 9 份 paleo_app+paleo_ai+Qt6::Sql 静态闭包。合并资格已审计：测试类名唯一；
# 无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖；main 均为标准 QTEST_* 形态。
# tst_k1_trace_inversion_inputs 与 m4 operations/pi 是 runHostTest 自定义 main
# （QgisRuntime 初始化包裹），不进本批。
add_paleo_test_batch(tst_agent_atoms_l1m1m4_batch
  MODULE workflow
  LIBS paleo_app paleo_ai Qt6::Sql
  TESTS
    tst_l1_synthetic_inputs
    tst_l1_synthetic_operations
    tst_l1_synthetic_runner
    tst_l1_synthetic_pi
    tst_m4_curveexpression_inputs
    tst_m4_curveexpression_result
    tst_m1_cluster_inputs
    tst_m1_cluster_operations
    tst_m1_cluster_pi
  SOURCES
    tests/ai/tst_l1_synthetic_inputs.cpp
    tests/ai/tst_l1_synthetic_operations.cpp
    tests/ai/tst_l1_synthetic_runner.cpp
    tests/ai/tst_l1_synthetic_pi.cpp
    tests/ai/tst_m4_curveexpression_inputs.cpp
    tests/ai/tst_m4_curveexpression_result.cpp
    tests/ai/tst_m1_cluster_inputs.cpp
    tests/ai/tst_m1_cluster_operations.cpp
    tests/ai/tst_m1_cluster_pi.cpp)

# 7 个 agent 显示原子 e2e 测试（k2 井显示 model/panel/pi/views + l2 地震显示 pi +
# m2 连井剖面显示 pi + m5 三维 pi）并入共享 runner——ctest 逻辑名、逐项进程、输出文件、
# 沙箱不变，不再重复链接 7 份高度重叠的 ui/app 静态闭包。LIBS 取并集：各测试静态链接
# 未用符号不进入产物，每逻辑测试仍是独立进程，无全局态互染。合并资格已审计：类名唯一；
# 无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖；main 全部是同一
# QgisRuntime::initialize→qExec→shutdown 形态（新增 PALEO_QTEST_QGIS_MAIN 批次宏承载——
# initialize 必须先于任何 QCoreApplication，不能用建 app 的普通批次宏）。
# 显示原子族横跨 ui/workflow 两面，label 取被测主体模块 ui。
add_paleo_test_batch(tst_agent_display_atoms_batch
  MODULE ui
  LIBS paleo_app paleo_workflow paleo_qgis paleo_ai paleo_domain paleo_io paleo_linkage paleo_qgis_map paleo_services_piagent paleo_services_preview paleo_services_runtime paleo_services_seismic paleo_store paleo_ui_ai paleo_ui_preview paleo_ui_seismic paleo_ui_shell paleo_ui_wellcomposite paleo_ui_wellsection paleo_workflow_aichat paleo_workflow_capability paleo_workflow_project paleo_workflow_seismic
  TESTS
    tst_k2_well_display_model
    tst_k2_well_display_panel
    tst_k2_well_display_pi
    tst_k2_well_display_views
    tst_l2_seismic_display_pi
    tst_m2_wellsection_display_pi
    tst_m5_seismic3d_pi
  SOURCES
    tests/ai/tst_k2_well_display_model.cpp
    tests/ai/tst_k2_well_display_panel.cpp
    tests/ai/tst_k2_well_display_pi.cpp
    tests/ai/tst_k2_well_display_views.cpp
    tests/ai/tst_l2_seismic_display_pi.cpp
    tests/ai/tst_m2_wellsection_display_pi.cpp
    tests/ai/tst_m5_seismic3d_pi.cpp
)
