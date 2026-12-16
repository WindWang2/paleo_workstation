# 方向 47：多 realization / 不确定性——集合契约（catalog）+ 逐像元统计核
#（algorithms）+ 编排（workflow）+ 面板/图签（ui）。源文件与测试集中在此，
# 根 CMakeLists 只登记本文件，不改模块源列表。

# tst_ensemblestats 已并入 #980 第二十批 tst_analysis_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_store PRIVATE src/catalog/realizationset.cpp)
target_sources(paleo_algorithms PRIVATE src/algorithms/ensemblestats.cpp)

# 契约：集合/成员寻址 round-trip + 缺号诚实面 + 缺键兼容（无 epoch bump）。
# tst_realizationset 已并入 #980 第四批 tst_metadata_store_batch
#（cmake/paleo-tests.cmake），保留 ctest 逻辑名不变。
# 统计核：合成成员场 → 均值/总体标准差/分位数逐像元收敛；带式与整幅 parity。

target_sources(paleo_workflow PRIVATE src/workflow/realizationworkflow.cpp)
target_sources(paleo_ui PRIVATE src/ui/realization/realizationpanel.cpp)
# 编排：成员栅格→集合登记→统计派生→两集合差值 + provenance 断言。
add_paleo_test(tst_realizationworkflow LIBS paleo_workflow)
# 面板：intent 信号参数/不重复发射、缺号/单成员诚实态、动画帧序。
add_paleo_test(tst_realizationpanel LIBS paleo_ui)
add_paleo_test(tst_rastergeo LIBS paleo_workflow)
