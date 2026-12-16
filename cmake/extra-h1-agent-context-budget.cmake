# H1（agent-context-budget，2026-11-22）：长会话上下文投影与请求预算专属
# 接线。生产改动在既有 paleo_workflow 源内（aichatcontextprojection 新组件 +
# aichatcontroller 装配接缝），此处挂新源与测试。
target_sources(paleo_workflow PRIVATE
  src/workflow/aichatcontextprojection.cpp
)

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
