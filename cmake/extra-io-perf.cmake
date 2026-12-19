# wave/io-perf-cache (P4) — IO/服务层性能与缓存体系。
# 根 CMakeLists 的模块源列表不动（并行开发纪律）：新源/测试全部挂这里。
#
# 布线：
#   paleo_io        + cachecore/cachebudget/lrucache/lascache/lasalias/
#                    inflight/partialread/pathcanon/
#                    shacache/perffixtures/benchreport/segyindexstore/rasterpyramid
#   paleo_io_parse  + encodingdetect（纯字节解码；#1027 解析子库）
#                    + streaming（批3：流式行扫描字节基础设施）
#   paleo_store     + catalog/catalogindex
#   paleo_selfcheck + perfgroup（perf 组，QCoreApplication 即可）
#   zstd 可用则 paleo_io 链 zstd（D2.4/D1 压缩；缺失降级未压缩路径）

if(PALEO_ZSTD_TARGET)
  message(STATUS "io-perf: zstd cache compression (${PALEO_ZSTD_TARGET})")
  target_compile_definitions(paleo_io_obj PUBLIC PALEO_HAVE_ZSTD)
  target_link_libraries(paleo_io_obj PRIVATE ${PALEO_ZSTD_TARGET})
else()
  message(STATUS "io-perf: zstd not found — caches fall back to uncompressed payload")
endif()

target_sources(paleo_io_obj PRIVATE
  src/io/cachecore.h
  src/io/cachecore.cpp
  src/io/cachebudget.h
  src/io/cachebudget.cpp
  src/io/lrucache.h
  src/io/inflight.h
  src/io/lascache.h
  src/io/lascache.cpp
  src/io/lasalias.h
  src/io/lasalias.cpp
  src/io/pathcanon.h
  src/io/partialread.h
  src/io/partialread.cpp
  src/io/shacache.h
  src/io/shacache.cpp
  src/io/segyindexstore.h
  src/io/segyindexstore.cpp
  src/io/segyindexvalidate.h
  src/io/segyindexvalidate.cpp
  src/io/rasterpyramid.h
  src/io/rasterpyramid.cpp
  src/io/perffixtures.h
  src/io/perffixtures.cpp
  src/io/benchreport.h
  src/io/benchreport.cpp
)

target_sources(paleo_io_parse_obj PRIVATE
  src/io/encodingdetect.h
  src/io/encodingdetect.cpp
  src/io/streaming.h      # #1027 批3：流式行/GeoJSON 增量扫描（字节读基础设施）
  src/io/streaming.cpp
)

target_sources(paleo_store_obj PRIVATE
  src/catalog/catalogindex.h
  src/catalog/catalogindex.cpp
)

target_sources(paleo_selfcheck PRIVATE
  src/selfcheck/perfgroup.h
  src/selfcheck/perfgroup.cpp
)
target_link_libraries(paleo_selfcheck PRIVATE paleo_io paleo_store)

# ---- 测试（命名匹配 ctest -R 'perf|cache|catalog|import|index|layering'）----
# #980 第一批：8 个 cache/io QTest 共享一个 runner；ctest 名称、逐项进程、
# 输出文件、沙箱、label 与 RUN_SERIAL/perf 属性不变，只是不再重复链接 8 份
# paleo_io 静态闭包。合并资格已审计：无跨 TU 非静态符号冲突、无文件作用域
# 状态夹具；后续批次加入前也必须做同样审计。
add_paleo_test_batch(tst_cache_io_batch
  MODULE io
  LIBS paleo_io
  TESTS
    tst_cache_core
    tst_cache_las
    tst_perf_las
    tst_cache_segyindex
    tst_perf_segyindex
    tst_cache_pyramid
    tst_cache_pyramid_perf
    tst_cache_io
  SOURCES
    tests/io/tst_cache_core.cpp
    tests/io/tst_cache_las.cpp
    tests/io/tst_perf_las.cpp
    tests/io/tst_cache_segyindex.cpp
    tests/io/tst_perf_segyindex.cpp
    tests/io/tst_cache_pyramid.cpp
    tests/io/tst_cache_pyramid_perf.cpp
    tests/io/tst_cache_io.cpp)
# #980 第二十一批：5 个 io_parse 纯格式/字节边界 QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 5 份
# paleo_io_parse 静态闭包。合并资格已审计：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath
# 夹具依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。
# SFPKG/外委读取、workbook edges、welllogtext 与 projectparsers 依赖源树相对
# 夹具或 compile definitions，不进本批。
add_paleo_test_batch(tst_io_parse_format_batch
  MODULE io_parse
  LIBS paleo_io_parse Qt6::Core ZLIB::ZLIB
  TESTS
    tst_import_geoaffine
    tst_io_parse_coverage
    tst_io_sfpkg_write
    tst_io_ziparchive_unit
    tst_boundedread
    tst_timedeptool
  SOURCES
    tests/io/tst_import_geoaffine.cpp
    tests/io/tst_io_parse_coverage.cpp
    tests/io/tst_io_sfpkg_write.cpp
    tests/io/tst_io_ziparchive_unit.cpp
    tests/io/tst_boundedread.cpp
    tests/io/tst_timedeptool.cpp)
# #980 第二十二/二十四批：14 个 io 核心格式/容器/并发边界 QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 10 份
# paleo_io 静态闭包。合并资格已审计：测试类名唯一；helper 均在 anonymous
# namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖、
# compile definitions、perf/RUN_SERIAL 属性或自定义 main。fixture/perf/UI/编排项不进本批。
add_paleo_test_batch(tst_io_core_batch
  MODULE io
  LIBS paleo_io Qt6::Core
  TESTS
    tst_io_atomicwrite
    tst_io_pathsegment
    tst_io_inflight
    tst_sattrio
    tst_projectfile_safety
    tst_segy_endian
    tst_io_importrows_derivation
    tst_snapshot_dedup
    tst_shacache
    tst_arearules
    tst_deviation_import
    tst_coldstart
    tst_constraintevidence
    tst_singlefactor_store
  SOURCES
    tests/io/tst_io_atomicwrite.cpp
    tests/io/tst_io_pathsegment.cpp
    tests/io/tst_io_inflight.cpp
    tests/io/tst_sattrio.cpp
    tests/io/tst_projectfile_safety.cpp
    tests/io/tst_segy_endian.cpp
    tests/io/tst_io_importrows_derivation.cpp
    tests/io/tst_snapshot_dedup.cpp
    tests/io/tst_shacache.cpp
    tests/io/tst_arearules.cpp
    tests/io/tst_deviation_import.cpp
    tests/io/tst_coldstart.cpp
    tests/io/tst_constraintevidence.cpp
    tests/io/tst_singlefactor_store.cpp)
# tst_import_geoaffine 已并入下方 #980 第二十一批 tst_io_parse_format_batch，保留 ctest 逻辑名不变。
# RUN_SERIAL：cold<50ms/warm<5ms 墙钟预算在并行 IO 负载下偶发超限——
# 计时抖动关回串行基线（同 CMakeLists tst_perf 先例）。
set_tests_properties(tst_cache_las PROPERTIES RUN_SERIAL TRUE)
# #758：LRU 命中墙钟比率门（warmMs < coldMs/2.0，零余量）从
# tst_cache_pyramid::tileLruHitFast 拆出独立成 perf 标签测试（perf + RUN_SERIAL
# 由 cmake/paleo-test-labels.cmake 统一登记）——功能测试只留字节一致性与命中计数
# 等语义断言，-LE perf 不再丢瓦片金字塔的功能覆盖。
add_paleo_test(tst_perf_catalog LIBS paleo_io)
# tst_cache_async 已并入 extra-well-logset.cmake 的 #980 第四十四批 runner。
add_paleo_test(tst_perf_regress LIBS paleo_io paleo_store)
# 审计 01 M5：基线按源码树绝对路径找（构建目录在源码树外也能命中）。
target_compile_definitions(tst_perf_regress PRIVATE PALEO_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
