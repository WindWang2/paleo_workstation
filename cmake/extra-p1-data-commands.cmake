# P1（data-commands 2026-11-08）：数据操作编排服务化与可信执行回执。
# 功能层命令服务 + 无 QtWidgets 的真实存储/故障注入测试。
#
# E7 第二刀（#1190 RFC §4.2 候选 B）：dataops 组迁入独立生产 STATIC paleo_workflow_dataops。
# 模式同 paleo_workflow_{results,tile,unitonnx} 与 #1193 paleo_workflow_stratigraphy：
# 子库只链下层 → 主库 paleo_workflow PUBLIC 链子库（经 paleo_ui → paleo_app 进入应用闭包）。
# 不挪 src/workflow 目录；不套用 paleo_batchqueue「故意不进 app」的旁路语义。
add_library(paleo_workflow_dataops STATIC)
target_sources(paleo_workflow_dataops PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}/../src/workflow/dataopscommandservice.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/workflow/dataopscommandservice_undo.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/workflow/dataopscommandservice_catalog.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/workflow/dataopscommandservice_sidecars.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/workflow/dataopscommandservice_entities.cpp)
# 显式挂 Q_OBJECT 头（DataOpsSession / DataOpsUndoStack），避免 AUTOMOC 漏扫。
target_sources(paleo_workflow_dataops PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}/../src/workflow/dataopscommandservice.h)
target_include_directories(paleo_workflow_dataops PUBLIC ${CMAKE_SOURCE_DIR}/src)
# 子库只链下层：catalog/* → paleo_store；services/dataopsstores.h（header-only）→ paleo_services。
# 禁止链回 paleo_workflow（防环；C2a PaleoTheme 教训）。
target_link_libraries(paleo_workflow_dataops PUBLIC paleo_store paleo_services_core paleo_services_runtime Qt6::Core)
# 生产切分：主库 PUBLIC 链子库。
target_link_libraries(paleo_workflow INTERFACE paleo_workflow_dataops)

# 测例瘦链：两个测例只 include workflow/dataopscommandservice.h + catalog/services（header-only）。
# #980 第二十五批：2 个 dataops 命令/回执 workflow QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 2 份
# paleo_workflow_dataops/paleo_store 静态闭包。合并资格已审计：测试类名唯一；
# helper 均在 anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/
# applicationFilePath 夹具依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_dataops_workflow_batch
  MODULE workflow_dataops
  LIBS paleo_workflow_dataops paleo_store
  TESTS
    tst_dataops_commands
    tst_dataops_receipts
  SOURCES
    tests/workflow/tst_dataops_commands.cpp
    tests/workflow/tst_dataops_receipts.cpp)
# tst_dataops_ui_receipts（P1-W8 原生数据页交互级回执验证）已并入 paleo-tests.cmake 的 #980 第四十九批 runner。
