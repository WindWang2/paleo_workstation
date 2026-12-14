# goal/test-deepening — 方向52：测试深化——零测试头清零 + dataChanged 增量通道
# 新增测试集中在此，根 CMakeLists.txt 保持最小挂点，并行分支零冲突。

# A 线：原子写与防损坏测试套件 + 零测试头清零套件
# tst_metadata_atomicfile 已并入 #980 第四批 tst_metadata_store_batch
#（cmake/paleo-tests.cmake），保留 ctest 逻辑名不变。
add_paleo_test(tst_io_atomicwrite LIBS paleo_io)
add_paleo_test(tst_io_pathsegment LIBS paleo_io)
add_paleo_test(tst_workflow_registration LIBS paleo_workflow)
# tst_catalog_catalogindex 已并入 #980 第二批 tst_catalog_store_batch
#（cmake/extra-catalog-sqlite.cmake），保留 ctest 逻辑名不变。
add_paleo_test(tst_domain_wellsitingplan LIBS paleo_domain)
add_paleo_test(tst_domain_faciesclassification LIBS paleo_domain)
add_paleo_test(tst_domain_importrows LIBS paleo_domain)
add_paleo_test(tst_domain_sectiontrace LIBS paleo_domain)
add_paleo_test(tst_io_laswriter LIBS paleo_io_parse) # #1027 批3：LAS 写出纯格式瘦链
add_paleo_test(tst_io_inflight LIBS paleo_io)
add_paleo_test(tst_io_ziparchive_unit LIBS paleo_io_parse)
# tst_geostat_linsolve / tst_geostat_neighborhood 已并入 #980 第六批
# tst_geostat_algorithms_batch（cmake/paleo-tests.cmake），ctest 逻辑名不变。
add_paleo_test(tst_inversion_volume LIBS paleo_algorithms)
# tst_singlefactor_cartographicsmooth / tst_singlefactor_structural_unit 已并入 #980 第三批
# tst_singlefactor_algorithms_batch（cmake/paleo-tests.cmake），保留 ctest 逻辑名不变。
if(PALEO_HAVE_ORT)
  add_paleo_test(tst_ai_horizonsuggest LIBS paleo_ai)
endif()

# B 线：增量更新通道与状态保留测试套件
add_paleo_test(tst_dataops_incremental LIBS paleo_ui)
