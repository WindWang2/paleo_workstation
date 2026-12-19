# goal/sf-completion — 方向67：单因素域补完（协克里金 / 隔断感知变差函数 /
# SFPKG 写出 / 外委统计与因素候选 / 策略包 UI 接线）。
# 源文件与测试集中在此（根 CMakeLists 的模块源列表不改，并行分支零冲突）。

# tst_io_sfpkg_write 已并入 #980 第二十一批 tst_io_parse_format_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algorithms_obj PRIVATE
  src/algorithms/geostat/cokriging.cpp)

# tst_geostat_cokriging / tst_geostat_variogram_barrier 已并入 #980 第六批
# tst_geostat_algorithms_batch（cmake/paleo-tests.cmake），ctest 逻辑名不变。

# #1027：SFPKG 写出与外委统计读取同为纯格式字节读写，归入 paleo_io_parse。
target_sources(paleo_io_parse_obj PRIVATE
  src/io/sfpkgwriter.h
  src/io/sfpkgwriter.cpp)
add_paleo_test(tst_io_outsource_stats LIBS paleo_io_parse)
