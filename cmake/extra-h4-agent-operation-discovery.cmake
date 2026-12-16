# H4：当前 Agent 作用域的持久 operation 发现与关系分页（paleo.operation_list）。
# 新增源码经 target_sources 挂入分层库（不动共享清单）；测试用最小链接集。
# P3e：operation discovery 归 paleo_workflow_capability（与 recovery/operation log 同层）
target_sources(paleo_workflow_capability PRIVATE
  src/workflow/operationdiscovery.cpp)
target_sources(paleo_ai PRIVATE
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
