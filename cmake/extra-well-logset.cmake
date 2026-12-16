# goal/well-logset — 多文件井曲线并集读面。
target_sources(paleo_services PRIVATE src/services/welllogset.cpp)

add_paleo_test(tst_welllogset LIBS paleo_services)
add_paleo_test(tst_welllogset_perf LIBS paleo_services)
set_tests_properties(tst_welllogset_perf PROPERTIES RUN_SERIAL TRUE)
# #980 第二十八批：4 个井轨迹/井曲线/断层面 workflow QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 4 份
# paleo_workflow 静态闭包。合并资格已审计：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath
# 夹具依赖（3 个测试的根目录 helper 头已随迁移改为 ../ 引用）、compile definitions、
# perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_geometry_workflow_batch
  MODULE workflow
  LIBS paleo_workflow
  TESTS
    tst_welllog_consumers
    tst_welllog_multiformat
    tst_sectiontrajectory
    tst_faultsurfaceworkflow
  SOURCES
    tests/workflow/tst_welllog_consumers.cpp
    tests/workflow/tst_welllog_multiformat.cpp
    tests/workflow/tst_sectiontrajectory.cpp
    tests/workflow/tst_faultsurfaceworkflow.cpp)
add_paleo_test(tst_welllog_ui LIBS paleo_ui)
# 方向44：混格式并集 + 深度基准对齐（Oracle 2/5）
