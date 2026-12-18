# goal/time-depth-velocity：时深转换与速度建模（algorithms 核 / workflow 执行器 / 测试）
# tst_timedepthmodel 已并入 #980 第十二批 tst_domain_batch，保留 ctest 逻辑名不变。
# tst_velocitymodel 已并入 #980 第二十批 tst_analysis_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algorithms_obj PRIVATE src/algorithms/velocitymodel.cpp)
# P3h：ops 源已迁 paleo_workflow_ops

add_paleo_test(tst_depthconversion LIBS paleo_workflow)
target_compile_definitions(tst_depthconversion PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
add_paleo_test(tst_timedepthperf LIBS paleo_workflow)
