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
