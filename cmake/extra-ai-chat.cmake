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
add_library(paleo_workflow_results STATIC
  src/workflow/chatresultstore.cpp src/workflow/chatresultstore_pages.cpp)
target_link_libraries(paleo_workflow_results PUBLIC paleo_services_toolresults)
target_link_libraries(paleo_workflow INTERFACE paleo_workflow_results)
target_sources(paleo_ai PRIVATE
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
  target_sources(paleo_ai PRIVATE src/ai/onnxlocalpredictor.cpp)
endif()
target_include_directories(paleo_ai PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ai PUBLIC Qt6::Network paleo_services_toolresults paleo_services_hostcontext)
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
target_sources(paleo_app PRIVATE src/app/aiwiring.cpp src/app/capabilityhostwiring.cpp src/app/wellproviderwiring.cpp)
add_library(paleo_app_agentproviders STATIC src/app/agentproviderwiring.cpp)
target_include_directories(paleo_app_agentproviders PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_app_agentproviders PUBLIC paleo_workflow_aichat paleo_workflow_project paleo_services_core Paleo::paleo_data_service)
target_link_libraries(paleo_app PUBLIC paleo_app_agentproviders)
target_sources(paleo_services_core_obj PRIVATE src/services/trackinginput.cpp)
add_library(paleo_workflow_tile STATIC src/workflow/tileoperation.cpp src/workflow/tileoperation_compute.cpp)
target_include_directories(paleo_workflow_tile PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_workflow_tile PUBLIC paleo_services_capability paleo_services_runtime paleo_algorithms)
if(PALEO_HAVE_ORT)
  target_link_libraries(paleo_workflow_tile PUBLIC paleo_ai_onnx)
else()
  target_link_libraries(paleo_workflow_tile PUBLIC paleo_ai)
endif()
target_link_libraries(paleo_workflow INTERFACE paleo_workflow_tile)
add_paleo_test(tst_tracking_input LIBS paleo_app_agentproviders paleo_workflow Paleo::paleo_data_service)

# 视图层：助手 dock + 配置对话框（方向62）+ 工具结果结构化视图（方向93）。
target_sources(paleo_ui_shell PRIVATE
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
add_paleo_test_batch(tst_ai_ui_batch
  MODULE ui
  LIBS paleo_ui
  TESTS
    tst_aiassistdock
    tst_h2_sessioncombo
    tst_h5_plan_workbench
    tst_llmconfigdialog
  SOURCES
    tests/ui/tst_aiassistdock.cpp
    tests/ui/tst_h2_sessioncombo.cpp
    tests/ui/tst_h5_plan_workbench.cpp
    tests/ui/tst_llmconfigdialog.cpp)
# 方向93：工具结果结构化视图（分派/表格/键值对/血缘小图/兜底折叠）。
add_paleo_test(tst_aitoolresultview LIBS paleo_ui)
# 方向62：markdown 转换器（纯逻辑，无 UI）。
add_paleo_test(tst_aimarkdown LIBS paleo_ai)
add_paleo_test(tst_pythonenvironmentdialog LIBS paleo_ui)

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
