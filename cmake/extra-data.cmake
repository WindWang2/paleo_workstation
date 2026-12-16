# wave/data-foundation —— 本方向新增源文件/测试的挂载点（见 CMakeLists.txt
# 「并行开发挂点」段；禁止直接改根 CMakeLists 的模块源列表）。
target_sources(paleo_algorithms PRIVATE src/algorithms/welldist.cpp) # T11 welldist 单因素核

# T10 ingestplan 幂等压力（重复执行/中断续跑/部分失败）+ 快照等价性
add_paleo_test(tst_ingestplan LIBS paleo_qgis)
target_compile_definitions(tst_ingestplan PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")

target_sources(paleo_io PRIVATE src/io/originalpackage.cpp src/io/checkshotexchange.cpp)
# #1027 批3：层位格点交换 CSV 是纯格式字节读写（SHA 校验自包含），编入 paleo_io_parse。
target_sources(paleo_io_parse PRIVATE src/io/horizongridexchange.cpp)
# #1027 批4：剖面分层交换 CSV 只依赖纯 WellTable 记录类型，编入 paleo_io_parse。
target_sources(paleo_io_parse PRIVATE src/io/sectiontopscsv.h src/io/sectiontopscsv.cpp)
add_paleo_test(tst_originalpackage LIBS paleo_services paleo_io Paleo::paleo_data_service)
target_compile_definitions(tst_originalpackage PRIVATE PALEO_ORIGINAL_FIXTURES="${CMAKE_SOURCE_DIR}")
add_paleo_test(tst_horizonexchange LIBS paleo_services paleo_io)

# #980 第三十五批：5 个 Data_service-backed workflow QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 5 份
# paleo_workflow+Paleo::paleo_data_service 静态闭包。合并资格：测试类名唯一；
# helper 均在类内、函数局部或 anonymous namespace；无 QFINDTESTDATA/__FILE__/
# applicationFilePath 夹具依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_dataworkflow_batch
  MODULE workflow
  LIBS paleo_workflow Paleo::paleo_data_service
  TESTS
    tst_sectiontopsexchange
    tst_commanddispatcher
    tst_inversion_native
    tst_capability_gateway
    tst_analysisresultsync
  SOURCES
    tests/workflow/tst_sectiontopsexchange.cpp
    tests/workflow/tst_commanddispatcher.cpp
    tests/workflow/tst_inversion_native.cpp
    tests/workflow/tst_capability_gateway.cpp
    tests/workflow/tst_analysisresultsync.cpp)
