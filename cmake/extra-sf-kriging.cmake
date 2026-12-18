# goal/sf-kriging — 方向41：克里金接入 singlefactor 本地方向插值面
# + 外委格式（SFPKG / XML / XLSX）批量读取 + 制图策略参数包词表。
# 源文件与测试集中在此（根 CMakeLists 的模块源列表不改，并行分支零冲突）。
# 数值核复用 algorithms/geostat（方向18 的变差函数与加边 LU 克里金求解器）；
# 这里只加「同一插值面出真克里金」的接入层、io 读取面与 domain 词表。

# tst_singlefactor_strategy 已并入 #980 第十三批 tst_domain_batch，保留 ctest 逻辑名不变。
# tst_singlefactor_kriging 已并入 #980 第十九批 tst_wellsiting_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algorithms_obj PRIVATE
  src/algorithms/singlefactor/krigingsurface.cpp)

# #1027：ZIP/SFPKG/外委工作簿都是纯格式字节读写，编入可独立链接的
# paleo_io_parse；zlib 链接与 PALEO_HAVE_ZLIB 编译定义随 ziparchive 收进该子库
# （cmake/paleo-modules-data.cmake）。
target_sources(paleo_io_parse_obj PRIVATE
  src/io/ziparchive.h
  src/io/ziparchive.cpp
  src/io/sfpkg_internal.h
  src/io/sfpkgreader.h
  src/io/sfpkgreader.cpp
  src/io/outsourceworkbook.h
  src/io/outsourceworkbook.cpp)

# tst_singlefactor_variogram_barrier 已并入 #980 第三批 tst_wellsiting_algorithms_batch（cmake/paleo-tests.cmake），ctest 逻辑名不变。
add_paleo_test(tst_io_sfpkg LIBS paleo_io_parse)
add_paleo_test(tst_io_outsource LIBS paleo_io_parse)

target_sources(paleo_domain_obj PRIVATE
  src/domain/singlefactorstrategy.cpp)
