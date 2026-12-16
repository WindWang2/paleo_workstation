# Generated programs use the same SDK input, task/operation and publication contracts.
target_sources(paleo_services_pythonanalysis PRIVATE src/services/pythonoutputjson.cpp
  src/services/pythongenerated.cpp src/services/pythongeneratedreport.cpp)
target_sources(paleo_services_pythonanalysis PRIVATE
  src/services/pythonnumericoutput.cpp src/services/pythonnumericoutput_csv.cpp)
target_sources(paleo_services_pythonruntime PRIVATE src/services/pythonsandboxprovider.cpp)
target_sources(paleo_services PRIVATE src/services/pythongeneratedspec.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/pythongeneratedoperation.cpp src/workflow/pythongeneratedworker.cpp)
add_paleo_test(tst_pythongenerated LIBS paleo_services_pythonanalysis)
add_paleo_test(tst_pythonnumericoutput LIBS paleo_services_pythonanalysis)
add_paleo_test(tst_pythonsandboxreadiness LIBS paleo_services_pythonruntime Qt6::Concurrent)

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
