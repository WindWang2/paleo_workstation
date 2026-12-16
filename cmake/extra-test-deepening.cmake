# goal/test-deepening — 方向52：测试深化——零测试头清零 + dataChanged 增量通道
# 新增测试集中在此，根 CMakeLists.txt 保持最小挂点，并行分支零冲突。

# A 线：原子写与防损坏测试套件 + 零测试头清零套件
# tst_metadata_atomicfile 已并入 #980 第四批 tst_metadata_store_batch
#（cmake/paleo-tests.cmake），保留 ctest 逻辑名不变。
# tst_inversion_volume 已并入 #980 第十四批 tst_inversion_algorithms_batch，保留 ctest 逻辑名不变。
# tst_io_ziparchive_unit 已并入 #980 第二十一批 tst_io_parse_format_batch，保留 ctest 逻辑名不变。
add_paleo_test(tst_io_atomicwrite LIBS paleo_io)
add_paleo_test(tst_io_pathsegment LIBS paleo_io)
add_paleo_test(tst_workflow_registration LIBS paleo_workflow)
# tst_catalog_catalogindex 已并入 #980 第二批 tst_catalog_store_batch
#（cmake/extra-catalog-sqlite.cmake），保留 ctest 逻辑名不变。
# 四个 domain 记录/数值测试已并入 #980 第九批 tst_domain_batch（cmake/paleo-tests.cmake），保留 ctest 逻辑名不变。
# tst_io_laswriter 已并入 #980 第十一批 tst_welllog_format_batch，保留 ctest 逻辑名不变。
add_paleo_test(tst_io_inflight LIBS paleo_io)
# tst_geostat_linsolve / tst_geostat_neighborhood 已并入 #980 第六批
# tst_geostat_algorithms_batch（cmake/paleo-tests.cmake），ctest 逻辑名不变。
# tst_singlefactor_cartographicsmooth / tst_singlefactor_structural_unit 已并入 #980 第三批
# tst_singlefactor_algorithms_batch（cmake/paleo-tests.cmake），保留 ctest 逻辑名不变。
if(PALEO_HAVE_ORT)
  add_paleo_test(tst_ai_horizonsuggest LIBS paleo_ai)
endif()

# B 线：增量更新通道与状态保留测试套件
add_paleo_test(tst_dataops_incremental LIBS paleo_ui)
