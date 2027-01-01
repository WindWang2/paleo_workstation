# cmake/paleo-tests.cmake — 测试注册（主清单）
# 由根 CMakeLists.txt 按顺序 include()（纯结构拆分，语义与拆分前逐行一致）。
# 注意：include() 不开新作用域，CMAKE_SOURCE_DIR 仍是仓库根。
# 文件名刻意不用 extra- 前缀——extra-*.cmake 受 _paleo_extra_manifest 防漏对账。

# ---- 测试注册（devex T1 链接瘦身：LIBS = 各测试 include 面的最小闭包，见
# docs/progress/devex.md 对比表；单参 = 伞式旧式契约，保留 5 个作为兼容样本）----
# tst_document_sources / tst_document_relocation / tst_document_sources_hy /
# tst_document_relations / tst_document_relation_session / tst_welltracksourcesession
# 已并入下方 #980 第五批 tst_document_workflow_batch。
add_paleo_test(tst_dataservice_prepared_import LIBS Paleo::paleo_data_service Qt6::Sql MODULE data_service)
add_paleo_test(tst_dataservice_horizon_semantics LIBS Paleo::paleo_data_service Qt6::Sql MODULE data_service)
add_paleo_test(tst_dataservice_objects LIBS Paleo::paleo_data_service Qt6::Sql MODULE data_service)
add_paleo_test(tst_dataservice_curve_windows LIBS Paleo::paleo_data_service Qt6::Sql MODULE data_service)
add_paleo_test(tst_dataservice_model_changes LIBS Paleo::paleo_data_service Qt6::Sql MODULE data_service)
add_paleo_test(tst_dataservice_correlation_inputs LIBS Paleo::paleo_data_service Qt6::Sql MODULE data_service)
target_include_directories(tst_dataservice_model_changes PRIVATE ${CMAKE_SOURCE_DIR}/vendor/Data_service/src)
target_include_directories(tst_dataservice_curve_windows PRIVATE ${CMAKE_SOURCE_DIR}/vendor/Data_service/src)
add_paleo_test(tst_sf3p_directory LIBS paleo_sbm MODULE sbm)
add_paleo_test(tst_area_model_publication LIBS paleo_io Qt6::Sql
  SOURCES tests/io/tst_area_model_publication.cpp
  MODULE io
)
# #980 第三十三批：3 个算法产物/适配器 workflow QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 3 份
# paleo_workflow 静态闭包。合并资格：测试类名唯一；helper 均在类内、函数局部
# 或 anonymous namespace；无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖、
# compile definitions、perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_algorithm_workflow_batch
  MODULE workflow
  LIBS paleo_workflow
  TESTS
    tst_algorithm_output_set
    tst_artifact_version_capability
    tst_algorithm_adapters
  SOURCES
    tests/workflow/tst_algorithm_output_set.cpp
    tests/workflow/tst_artifact_version_capability.cpp
    tests/workflow/tst_algorithm_adapters.cpp)
add_paleo_test(tst_dataservice_snapshot LIBS Paleo::paleo_data_service Qt6::Sql MODULE data_service)
add_paleo_test(tst_runtime LIBS paleo_qgis MODULE qgis)                 # metadata,qgis
add_paleo_test(tst_background_open LIBS paleo_workflow MODULE workflow)
add_paleo_test(tst_officepreview LIBS paleo_services_preview paleo_ui_preview paleo_ui_theme MODULE store)
add_paleo_test(tst_identifybrowse LIBS paleo_ui_shell MODULE ui_shell)
# #980 第九/十/十二/十三批：23 个 domain 纯记录/数值、证据/相域、地震/井轨迹与断层/单因素契约
# QTest 共享一个 runner；ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 23 份
# paleo_domain 静态闭包。
# 合并资格已审计：测试类名唯一；helper 均在类内/函数局部；无 QFINDTESTDATA/__FILE__/
# applicationFilePath 夹具依赖；tst_fspath 的唯一夹具经显式 SEGY_FIXTURE_PATH 宏注入并随 runner 转移。
# 后续 domain 小测试进同一 runner，不再新增独立 runner。
add_paleo_test_batch(tst_domain_batch
  MODULE domain
  LIBS paleo_domain Qt6::Core
  TESTS
    tst_domain
    tst_domain_faciesclassification
    tst_domain_importrows
    tst_domain_sectiontrace
    tst_domain_wellsitingplan
    tst_faciescatalog
    tst_faciesconsistency
    tst_predictionevidence
    tst_receiptsemantics
    tst_evidenceconflict
    tst_interpretationevidence
    tst_deviation
    tst_wellref
    tst_timedepthmodel
    tst_wellsection
    tst_faultset
    tst_singlefactor_constraintuse
    tst_singlefactor_contract
    tst_singlefactor_strategy
  SOURCES
    tests/domain/tst_domain.cpp
    tests/domain/tst_domain_faciesclassification.cpp
    tests/domain/tst_domain_importrows.cpp
    tests/domain/tst_domain_sectiontrace.cpp
    tests/domain/tst_domain_wellsitingplan.cpp
    tests/domain/tst_faciescatalog.cpp
    tests/domain/tst_faciesconsistency.cpp
    tests/domain/tst_predictionevidence.cpp
    tests/domain/tst_receiptsemantics.cpp
    tests/domain/tst_evidenceconflict.cpp
    tests/domain/tst_interpretationevidence.cpp
    tests/domain/tst_deviation.cpp
    tests/domain/tst_wellref.cpp
    tests/domain/tst_timedepthmodel.cpp
    tests/domain/tst_wellsection.cpp
    tests/domain/tst_faultset.cpp
    tests/domain/tst_singlefactor_constraintuse.cpp
    tests/domain/tst_singlefactor_contract.cpp
    tests/domain/tst_singlefactor_strategy.cpp)

# #980 + Stage 1A-1：依赖 SBM / SEG-Y 转发头的 4 个 domain/sbm 测试拆入独立批，
# 验证 pure paleo_domain 不再链接 paleo_sbm / paleo_segyio。
add_paleo_test_batch(tst_domain_sbm_batch
  MODULE domain
  LIBS paleo_domain paleo_seismic_sbm_facade Qt6::Core
  TESTS
    tst_sgycoordmapper
    tst_seismic_core
    tst_fspath
    tst_welltracelocate
  SOURCES
    tests/domain/tst_sgycoordmapper.cpp
    tests/domain/tst_seismic_core.cpp
    tests/domain/tst_fspath.cpp
    tests/domain/tst_welltracelocate.cpp)
# tst_fspath 原独立 target 的夹具宏随逻辑测试迁入 runner；对其他 batch 源无行为影响。
target_compile_definitions(tst_domain_sbm_batch PRIVATE
  SEGY_FIXTURE_PATH="${CMAKE_SOURCE_DIR}/testdata/project_area/mini_seismic.sgy")
add_paleo_test(tst_jobrunner LIBS paleo_services paleo_qgis_core_deps Qt6::Widgets MODULE services)  # 方向20：JobRunner 三段式框架断言
# tst_algorithm_contract 已并入 extra-domain-core.cmake 的 #980 第四十五批 runner。
# #980 第十五批：4 个 depth/seisattr/dsp/contour 纯数值核 QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 4 份
# paleo_algorithms 静态闭包。合并资格已审计：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath
# 夹具依赖。perf 标签项、QGIS/workflow 编排测试不进本批。
add_paleo_test_batch(tst_numeric_algorithms_batch
  MODULE algorithms
  LIBS paleo_algorithms
  TESTS
    tst_depth_batch
    tst_seisattr_group
    tst_dsp_fft
    tst_contourlevels
  SOURCES
    tests/algorithms/tst_depth_batch.cpp
    tests/algorithms/tst_seisattr_group.cpp
    tests/algorithms/tst_dsp_fft.cpp
    tests/algorithms/tst_contourlevels.cpp)
# #980 第十六批：4 个网格化/栅格代数/面体积/剖面轴纯数值核 QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 4 份
# paleo_algorithms 静态闭包。合并资格已审计：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath
# 夹具依赖。perf/workflow/QGIS 编排测试不进本批。
add_paleo_test_batch(tst_surface_algorithms_batch
  MODULE algorithms
  LIBS paleo_algorithms
  TESTS
    tst_gridsolver
    tst_rasteralgebra
    tst_surfacevolumes
    tst_sectionaxis
  SOURCES
    tests/algorithms/tst_gridsolver.cpp
    tests/algorithms/tst_rasteralgebra.cpp
    tests/algorithms/tst_surfacevolumes.cpp
    tests/algorithms/tst_sectionaxis.cpp)
# #980 第十七批：5 个 stratgrid 属性建模纯数值核 QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 5 份
# paleo_algorithms 静态闭包。合并资格已审计：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath
# 夹具依赖。upscale 因 fixture/link 集含 paleo_io、perf/workflow 项不进本批。
add_paleo_test_batch(tst_property_algorithms_batch
  MODULE algorithms
  LIBS paleo_algorithms
  TESTS
    tst_stratgrid
    tst_propfill
    tst_faultoffset
    tst_sgsfill
    tst_objectmodel
  SOURCES
    tests/algorithms/tst_stratgrid.cpp
    tests/algorithms/tst_propfill.cpp
    tests/algorithms/tst_faultoffset.cpp
    tests/algorithms/tst_sgsfill.cpp
    tests/algorithms/tst_objectmodel.cpp)
# #980 第十八批：4 个 cluster 无监督/监督纯数值核 QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 4 份
# paleo_algorithms 静态闭包。合并资格已审计：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath
# 夹具依赖。性能/服务/UI 项不进本批。
add_paleo_test_batch(tst_cluster_algorithms_batch
  MODULE algorithms
  LIBS paleo_algorithms
  TESTS
    tst_cluster
    tst_som
    tst_supervised
    tst_gmm_chunked
  SOURCES
    tests/algorithms/tst_cluster.cpp
    tests/algorithms/tst_som.cpp
    tests/algorithms/tst_supervised.cpp
    tests/algorithms/tst_gmm_chunked.cpp)
# #980 第四十六批：6 个 curve/facies/faciessliver/horizontrack/petrophys/
# singlefactor-acquisition 纯数值核 QTest 共享一个 runner；ctest 名称、逐项进程、
# 输出文件、沙箱与 label 不变，只是不再重复链接 6 份 paleo_algorithms 静态闭包。
# 合并资格：测试类名唯一；helper 均在 anonymous namespace 或类/函数局部；无
# QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖、compile definitions、
# perf/RUN_SERIAL 属性或自定义 main。faultsurface 因 RUN_SERIAL 保持独立；
# parity 因 __FILE__ 源树夹具保持独立。
add_paleo_test_batch(tst_kernel_algorithms_batch
  MODULE algorithms
  LIBS paleo_algorithms
  TESTS
    tst_curveexpr
    tst_faciesmapping_algorithms
    tst_faciessliver
    tst_horizontrack
    tst_petrophys
    tst_singlefactor_acquisition
  SOURCES
    tests/algorithms/tst_curveexpr.cpp
    tests/algorithms/tst_faciesmapping_algorithms.cpp
    tests/algorithms/tst_faciessliver.cpp
    tests/algorithms/tst_horizontrack.cpp
    tests/algorithms/tst_petrophys.cpp
    tests/algorithms/tst_singlefactor_acquisition.cpp)
add_paleo_test(tst_operation_control LIBS paleo_workflow paleo_store MODULE workflow)
add_paleo_test(tst_authenticatedartifactreader LIBS paleo_services_artifactreader
  SOURCES tests/services/tst_authenticatedartifactreader.cpp
  MODULE services_artifactreader
)
add_paleo_test(tst_capability_recovery LIBS paleo_workflow paleo_services paleo_store MODULE workflow)
add_paleo_test(tst_linkage LIBS paleo_linkage Qt6::Widgets MODULE linkage)
add_paleo_test(tst_faciescoverage LIBS paleo_algorithms paleo_qgis_core_deps Qt6::Widgets
  SOURCES tests/algorithms/tst_faciescoverage.cpp
  MODULE algorithms
) # 转面覆盖范围及共享弧回归
# tst_faciessliver（A11 新旧实现对拍）已并入上方 #980 第四十六批 runner。
# tst_seismicattrscan 已并入 extra-domain-seismic.cmake 的 #980 第四十三批 runner。
# #980 第三批：8 个 singlefactor/algorithms 小 QTest 共享一个 runner；ctest 名称、逐项进程、
# 输出文件、沙箱与 label 不变，只是不再重复链接 8 份 paleo_algorithms 静态闭包。
# 合并资格已审计：测试类名唯一；helper 均在 anonymous namespace 或类/函数局部；
# 无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖。parity/perf/kriging 等
# 不同风险项不并入本批。相关测试集中登记在此，零散旧注册不再重复链接。
add_paleo_test_batch(tst_singlefactor_algorithms_batch
  MODULE algorithms
  LIBS paleo_algorithms
  TESTS
    tst_singlefactor_variogram_barrier
    tst_singlefactor_cartographicsmooth
    tst_singlefactor_samples
    tst_singlefactor_structural_unit
    tst_singlefactor_buffer
    tst_singlefactor_avoidance
    tst_singlefactor_faultpath
    tst_singlefactor_regional
  SOURCES
    tests/algorithms/tst_singlefactor_variogram_barrier.cpp
    tests/algorithms/tst_singlefactor_cartographicsmooth.cpp
    tests/algorithms/tst_singlefactor_samples.cpp
    tests/algorithms/tst_singlefactor_structural_unit.cpp
    tests/algorithms/tst_singlefactor_buffer.cpp
    tests/algorithms/tst_singlefactor_avoidance.cpp
    tests/algorithms/tst_singlefactor_faultpath.cpp
    tests/algorithms/tst_singlefactor_regional.cpp)
# #980 第十九批：5 个 singlefactor/wellsiting 纯数值核 QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 5 份
# paleo_algorithms 静态闭包。合并资格已审计：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/applicationFilePath 夹具依赖。
# `tst_singlefactor_parity_completion` 依赖 `__FILE__` 相对路径且语义为 parity，
# perf/RUN_SERIAL 项与 acquire/编排项不进本批。
add_paleo_test_batch(tst_wellsiting_algorithms_batch
  MODULE algorithms
  LIBS paleo_algorithms
  TESTS
    tst_singlefactor_kernel
    tst_wellsiting_kernel
    tst_singlefactor_corridor
    tst_singlefactor_partition
    tst_singlefactor_kriging
  SOURCES
    tests/algorithms/tst_singlefactor_kernel.cpp
    tests/algorithms/tst_wellsiting_kernel.cpp
    tests/algorithms/tst_singlefactor_corridor.cpp
    tests/algorithms/tst_singlefactor_partition.cpp
    tests/algorithms/tst_singlefactor_kriging.cpp)
# #980 第四批：8 个 metadata/catalog 持久化 QTest 共享一个 runner；ctest 名称、逐项进程、
# 输出文件、沙箱与 label 不变，只是不再重复链接 8 份 paleo_store 静态闭包。
# 合并资格已审计：测试类名唯一；helper 均在类内/anonymous namespace/函数局部；
# 无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖。tst_metastore 因自起
# applicationFilePath 子进程不进 batch。相关测试集中登记在此，零散旧注册不再重复链接。
add_paleo_test_batch(tst_metadata_store_batch
  MODULE store
  LIBS paleo_store
  TESTS
    tst_metadata_atomicfile
    tst_release
    tst_layermanifest
    tst_roles
    tst_commitcoord
    tst_entityview
    tst_realizationset
    tst_faultsetstore
  SOURCES
    tests/store/tst_metadata_atomicfile.cpp
    tests/store/tst_release.cpp
    tests/store/tst_layermanifest.cpp
    tests/store/tst_roles.cpp
    tests/store/tst_commitcoord.cpp
    tests/store/tst_entityview.cpp
    tests/store/tst_realizationset.cpp
    tests/store/tst_faultsetstore.cpp)
# #980 第五批：6 个 DataService-backed document source/relation/session QTest 共享一个
# runner；ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 6 份
# paleo_workflow + paleo_data_service 静态闭包。合并资格已审计：测试类名唯一；
# 共享 fixture 的自由函数/成员函数均为 inline；其余 helper 在类内或 anonymous namespace；
# 无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖。tst_document_relation_reader
# 直接实例化 MappingWorkflow，按 mapping 热区纪律继续独立。相关测试集中登记在此。
add_paleo_test_batch(tst_document_workflow_batch
 MODULE workflow
 LIBS paleo_workflow Qt6::Sql
 TESTS
 tst_document_sources
 tst_document_relocation
 tst_document_sources_hy
 tst_document_relations
 tst_document_relation_session
 tst_welltracksourcesession
 SOURCES
 tests/workflow/tst_document_sources.cpp
 tests/workflow/tst_document_relocation.cpp
 tests/workflow/tst_document_sources_hy.cpp
 tests/workflow/tst_document_relations.cpp
 tests/workflow/tst_document_relation_session.cpp
 tests/workflow/tst_welltracksourcesession.cpp)
# #980 第六批：10 个 geostat 数值核 QTest 共享一个 runner；ctest 名称、逐项进程、
# 输出文件、沙箱与 label 不变，只是不再重复链接 10 份 paleo_algorithms 静态闭包。
# 合并资格已审计：测试类名唯一；helper 均在 anonymous namespace 或类/函数局部；
# 无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖，无 RUN_SERIAL/perf 属性。
# tst_geostat_perf（perf 比率门）、tst_geostat_realarea（链接集多 paleo_io）、
# tst_geostat_workflow（paleo_workflow）、tst_geostat_covariate_sampling（paleo_qgis
# 自定义 main）不并入本批。相关测试集中登记在此，零散旧注册不再重复链接。
add_paleo_test_batch(tst_geostat_algorithms_batch
  MODULE algorithms
  LIBS paleo_algorithms
  TESTS
    tst_geostat_barrier_partition
    tst_geostat_cokriging
    tst_geostat_faultpath
    tst_geostat_kriging
    tst_geostat_linsolve
    tst_geostat_neighborhood
    tst_geostat_sgs
    tst_geostat_sgs3
    tst_geostat_variogram
    tst_geostat_variogram_barrier
  SOURCES
    tests/algorithms/tst_geostat_barrier_partition.cpp
    tests/algorithms/tst_geostat_cokriging.cpp
    tests/algorithms/tst_geostat_faultpath.cpp
    tests/algorithms/tst_geostat_kriging.cpp
    tests/algorithms/tst_geostat_linsolve.cpp
    tests/algorithms/tst_geostat_neighborhood.cpp
    tests/algorithms/tst_geostat_sgs.cpp
    tests/algorithms/tst_geostat_sgs3.cpp
    tests/algorithms/tst_geostat_variogram.cpp
    tests/algorithms/tst_geostat_variogram_barrier.cpp)
# #980 第二十批：4 个分析数值核 QTest 共享一个 runner；ctest 名称、逐项进程、
# 输出文件、沙箱与 label 不变，只是不再重复链接 4 份 paleo_algorithms 静态闭包。
# 合并资格已审计：测试类名唯一；helper 均在 anonymous namespace 或类/函数局部；
# 无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖，无 compile definitions、
# perf/RUN_SERIAL 属性或自定义 main。workflow/UI/perf 与外部夹具项不进本批。
add_paleo_test_batch(tst_analysis_algorithms_batch
  MODULE algorithms
  LIBS paleo_algorithms
  TESTS
    tst_ensemblestats
    tst_evolution_kernel
    tst_velocitymodel
    tst_seismicattr
  SOURCES
    tests/algorithms/tst_ensemblestats.cpp
    tests/algorithms/tst_evolution_kernel.cpp
    tests/algorithms/tst_velocitymodel.cpp
    tests/algorithms/tst_seismicattr.cpp)

# #980 第十四批：6 个 inversion 纯数值/体积/时深核 QTest 共享一个 runner；ctest 名称、逐项进程、
# 输出文件、沙箱与 label 不变，只是不再重复链接 6 份 paleo_algorithms 静态闭包。
# 合并资格已审计：测试类名唯一；helper 均在 anonymous namespace 或类/函数局部；
# 无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖。inversion workflow/paleoworkflow
# 编排测试不进本批。相关测试集中登记在此。
add_paleo_test_batch(tst_inversion_algorithms_batch
  MODULE algorithms
  LIBS paleo_algorithms
  TESTS
    tst_inversion_volume
    tst_inversion_wavelet
    tst_inversion_lowfreq
    tst_inversion_bandlimit
    tst_inversion_sparse
    tst_inversion_welltd
  SOURCES
    tests/algorithms/tst_inversion_volume.cpp
    tests/algorithms/tst_inversion_wavelet.cpp
    tests/algorithms/tst_inversion_lowfreq.cpp
    tests/algorithms/tst_inversion_bandlimit.cpp
    tests/algorithms/tst_inversion_sparse.cpp
    tests/algorithms/tst_inversion_welltd.cpp)

# #980 第七批：6 个 stratigraphy web 数值核/golden QTest 共享一个 runner；ctest 名称、
# 逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 6 份 paleo_algorithms +
# stratigraphy service 静态闭包。合并资格已审计：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath
# 夹具依赖。tst_stratigraphy_web_real 仍是 env 门控真实数据/性能测试，保留 600s timeout；
# adapter/workflow/store 因链接集与职责不同不进本批。相关测试集中登记在此。
add_paleo_test_batch(tst_stratigraphy_web_algorithms_batch
  MODULE algorithms
  LIBS paleo_algorithms Paleo::paleo_stratigraphy_service Qt6::Core
  TESTS
    tst_stratigraphy_web_numeric
    tst_stratigraphy_web_cluster
    tst_stratigraphy_web_spatial
    tst_stratigraphy_web_sequence
    tst_stratigraphy_web_crosswell
    tst_stratigraphy_web_real
  SOURCES
    tests/algorithms/tst_stratigraphy_web_numeric.cpp
    tests/algorithms/tst_stratigraphy_web_cluster.cpp
    tests/algorithms/tst_stratigraphy_web_spatial.cpp
    tests/algorithms/tst_stratigraphy_web_sequence.cpp
    tests/algorithms/tst_stratigraphy_web_crosswell.cpp
    tests/algorithms/tst_stratigraphy_web_real.cpp)
target_compile_definitions(tst_stratigraphy_web_algorithms_batch PRIVATE
  PALEO_STRATIGRAPHY_WEB_GOLDEN_DIR="${CMAKE_SOURCE_DIR}/tests/fixtures/stratigraphy-web")
set_tests_properties(tst_stratigraphy_web_real PROPERTIES TIMEOUT 600)

# #980 第八批：4 个纯数值/文档契约的 Data_service stratigraphy vendor QTest wrapper
# 共享一个 runner；ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复
# 链接 4 份 stratigraphy service 静态闭包。合并资格已审计：原 wrapper 的 QObject 类名
# 与 main 改名宏在四件中完全同名，迁入时已分别改成唯一符号；vendor helper 均在各
# 测试匿名 namespace；4 件 main 均为无参纯函数，不自行构造 QCoreApplication，无
# QFINDTESTDATA/__FILE__/applicationFilePath/QProcess/qputenv 夹具依赖。quick_workflow、
# time_depth_selection、storage 的 vendor main 内部自行构造 QCoreApplication，不能安全
# 放入已有 QTest app 的 runner，保留独立测试。相关测试集中登记在此。
add_paleo_test_batch(tst_stratigraphy_service_batch
  MODULE stratigraphy_service
  LIBS Paleo::paleo_stratigraphy_service Qt6::Core
  TESTS
    tst_stratigraphy_core
    tst_stratigraphy_workflow
    tst_stratigraphy_endpoint_extrapolation
    tst_stratigraphy_template_guidance
  SOURCES
    tests/stratigraphy_service/tst_stratigraphy_core.cpp
    tests/stratigraphy_service/tst_stratigraphy_workflow.cpp
    tests/stratigraphy_service/tst_stratigraphy_endpoint_extrapolation.cpp
    tests/stratigraphy_service/tst_stratigraphy_template_guidance.cpp)

# tst_singlefactor_faultpath / tst_singlefactor_buffer / tst_singlefactor_regional / tst_singlefactor_avoidance 已并入上方 #980 第三批 batch。
add_paleo_test(tst_constraint_draw LIBS paleo_qgis_map paleo_store paleo_ui_edittools paleo_ui_mapping paleo_workflow_mapping
  SOURCES tests/qgis/tst_constraint_draw.cpp
  MODULE qgis_map
)
add_paleo_test(tst_singlefactor_perf LIBS paleo_algorithms MODULE algorithms)
add_paleo_test(tst_singlefactor_contours LIBS paleo_qgis paleo_services
  SOURCES tests/qgis/tst_singlefactor_contours.cpp
  MODULE qgis
)
add_paleo_test(tst_singlefactor_contourbudget LIBS paleo_algorithms paleo_qgis paleo_services MODULE algorithms)
add_paleo_test(tst_singlefactor_guilatency LIBS paleo_algorithms paleo_services MODULE algorithms)
add_paleo_test(tst_singlefactor_parity LIBS paleo_algorithms MODULE algorithms)
# tst_singlefactor_acquisition 已并入上方 #980 第四十六批 runner。
add_paleo_test(tst_singlefactor_parity_completion LIBS paleo_algorithms MODULE algorithms)
# tst_singlefactor_samples 已并入上方 #980 第三批 batch。

add_paleo_test(tst_sourcesink_model LIBS paleo_domain MODULE domain)
add_paleo_test(tst_sourcesink_store LIBS paleo_store paleo_domain MODULE store)
add_paleo_test(tst_sourcesink_qgis LIBS paleo_qgis_map paleo_qgis_gui paleo_store paleo_domain MODULE qgis)
add_paleo_test(tst_spatialcompanionregistry LIBS paleo_linkage paleo_qgis_map paleo_qgis_gui paleo_store paleo_domain Qt6::Widgets MODULE qgis)
add_paleo_test(tst_snapping_topology_tools LIBS paleo_ui_edittools paleo_qgis_edit paleo_qgis_editing paleo_qgis_map paleo_ui_common paleo_ui_theme paleo_store paleo_domain MODULE ui)
add_paleo_test(tst_sourcesink_workflow LIBS paleo_workflow_mapping paleo_qgis_map paleo_store paleo_domain MODULE workflow)
add_paleo_test(tst_sourcesink_ui LIBS paleo_ui_mapping paleo_ui_data paleo_workflow_mapping paleo_services_core paleo_qgis_map paleo_store paleo_domain MODULE ui)  # 源汇系统 P3/P4/P5 绘制控制器/Ribbon命令/数据列表「源汇系统」  # 源汇系统 P3/P6 工作流/发布/导出/只读门闩  # 源汇系统 P2 QGIS 图层/箭头符号/CRS/渲染  # 源汇系统 P1 受管 GPKG 读写/工程往返/矢量导出  # 源汇系统 P0 模型/方位属性/格架绑定/WKT/JSON
add_paleo_test(tst_sequenceframework LIBS paleo_services MODULE services)  # 方向28：格架 CRUD/诊断/建议（零写入）断言
add_paleo_test(tst_symbolpicker LIBS paleo_qgis_map paleo_ui_shell paleo_qgis paleo_domain MODULE qgis_map) # 方向31：符号选择器面板（缩略/过滤/patternPicked）
add_paleo_test(tst_mappingworkbench LIBS paleo_ai paleo_app paleo_domain paleo_io paleo_linkage paleo_qgis_attribute_table paleo_qgis_edit paleo_qgis_map paleo_services_core paleo_services_runtime paleo_services_stratigraphy paleo_store paleo_ui_common paleo_ui_data paleo_ui_edittools paleo_ui_mapping paleo_ui_shell paleo_ui_theme paleo_ui_wellcomposite paleo_workflow_mapping paleo_workflow_ops paleo_workflow_seismic MODULE ai) # 伞式 + #410 属性表宿主回归
target_compile_definitions(tst_mappingworkbench PRIVATE PALEO_SOURCE_DIR="${CMAKE_SOURCE_DIR}") # H1：命令登记表 ↔ 分派源码一致性
if(WIN32)
  # Windows OSGeo4W ran the full QGIS/provider fixture in about 470 seconds.
  set_tests_properties(tst_mappingworkbench PROPERTIES TIMEOUT 600)
endif()
add_paleo_test(tst_ui LIBS paleo_ai paleo_app paleo_domain paleo_io paleo_linkage paleo_qgis_edit paleo_qgis_map paleo_services_preview paleo_services_runtime paleo_store paleo_ui_common paleo_ui_data paleo_ui_edittools paleo_ui_layout paleo_ui_mapping paleo_ui_preview paleo_ui_seismic paleo_ui_shell paleo_ui_stratigraphy paleo_ui_theme paleo_ui_wellcomposite paleo_ui_wellsection paleo_workflow_mapping paleo_workflow_ops MODULE ai)                                      # 伞式（app 面全栈，兼容样本）
target_sources(tst_ui PRIVATE tests/desktopiomapcase.cpp)
add_paleo_test(tst_panels LIBS paleo_domain paleo_io paleo_qgis_map paleo_services_preview paleo_store paleo_ui_data paleo_ui_shell paleo_ui_theme paleo_workflow_mapping paleo_workflow_ops paleo_workflow_project MODULE domain)                                  # 伞式（全栈，兼容样本）
# RUN_SERIAL 独占机器跑：dataops_d2_filterPerformance10k 的 100ms 墙钟断言
# 在 -j8 并行负载下偶发超限（108ms 实测）——同 tst_perf/tst_correlation_full
# 的计时抖动关回串行基线先例（根治归 TEST-02 类递延）。
set_tests_properties(tst_panels PROPERTIES RUN_SERIAL TRUE)
# #503：tst_panels dataops 族（D1–D10，92 用例）拆分为独立目标——原 5337 行
# 巨型测试文件瘦 relink 面 + 失败定位；用例逐字搬运（共享夹具
# tests/helpers/dataopsfixture.h）。RUN_SERIAL 同 tst_panels（d2 计时断言）。
add_paleo_test(tst_panels_dataops LIBS paleo_domain paleo_io paleo_qgis_map paleo_services_preview paleo_store paleo_ui_data paleo_ui_shell paleo_ui_theme paleo_workflow_mapping paleo_workflow_ops paleo_workflow_project MODULE domain)                     # 伞式（dataops 族，逐字搬运）
set_tests_properties(tst_panels_dataops PROPERTIES RUN_SERIAL TRUE)
add_paleo_test(tst_data_organization LIBS paleo_domain paleo_io paleo_qgis_map paleo_services_preview paleo_store paleo_ui_data paleo_ui_shell paleo_ui_theme paleo_workflow_ops paleo_workflow_project Paleo::paleo_data_service MODULE ui)
# tst_mappingpages 无条件引用 PaleoOnnxService（源含 onnxpredictionservice.h），
# 仅在 PALEO_HAVE_ORT 时注册——无 ORT 构建 paleo_ai_onnx 目标不存在。
if(PALEO_HAVE_ORT)
  add_paleo_test(tst_mappingpages LIBS paleo_ai_onnx paleo_domain paleo_linkage paleo_qgis_map paleo_services_capability paleo_store paleo_ui_data paleo_ui_mapping paleo_ui_theme paleo_workflow_mapping MODULE ai_onnx)
endif()
add_paleo_test(tst_wellattributes LIBS paleo_qgis_map paleo_store paleo_ui_mapping paleo_ui_theme paleo_ui_wellcomposite paleo_workflow_mapping paleo_workflow_ops MODULE qgis_map)
add_paleo_test(tst_project_wellinputs LIBS paleo_domain paleo_io paleo_io_parse paleo_qgis_map paleo_services_projectdata paleo_services_well paleo_store paleo_workflow_mapping paleo_workflow_seismic Qt6::Widgets MODULE domain)
add_paleo_test(tst_factorworkflow LIBS paleo_workflow Qt6::Widgets MODULE workflow) # m2(B)：单因素生成链真实栈（tst_workflows 模式）
add_paleo_test(tst_composeworkflow LIBS paleo_app paleo_linkage paleo_qgis_map paleo_store paleo_ui_edittools paleo_ui_shell paleo_workflow_mapping MODULE app) # m2(C)：相属性回写 edit buffer + 壳自动编辑态（tst_ui 模式；伞式兼容样本）
add_paleo_test(tst_startupdatabases LIBS paleo_app paleo_qgis_map paleo_store paleo_ui_shell paleo_ui_wellsection MODULE app) # 空用户 CRS 库迁移及连井剖面工程绑定生命周期（直接用 AppContext：closure 即需 paleo_app，伞式=真实最小）
add_paleo_test(tst_perf LIBS paleo_qgis paleo_services paleo_algorithms Qt6::Concurrent MODULE qgis)
set_tests_properties(tst_perf PROPERTIES RUN_SERIAL TRUE)
add_paleo_test(tst_locator LIBS paleo_ui_shell MODULE ui_shell)
add_paleo_test(tst_manifestproj LIBS paleo_qgis MODULE qgis)
add_paleo_test(tst_import LIBS paleo_io paleo_services paleo_qgis Qt6::Pdf MODULE io) # 方向44：并集可达断言；方向94：转换 round-trip 页数断言用 QtPdf
# 方向 95：mini 夹具扩散段——整工程生产产物上的导入域不变量（受管 SHA
# 对拍/只读锁/外链 sha 冻结/A3 双 LAS 并集）。第二源 + 生成器表达式对齐
# tst_mkprojectfixture 手动注册口径；RUN_SERIAL 同先例（QProcess 子进程 +
# QGIS init 资源面，CI 并行负载下防抖）。
target_sources(tst_import PRIVATE tests/fixtures/mkprojectfixture.cpp)
target_compile_definitions(tst_import PRIVATE
  MKPROJECT_BIN="$<TARGET_FILE:paleo_mkproject>"
  MKPROJECT_MINI_DIR="${CMAKE_SOURCE_DIR}/tools/reference/mkproject/mini")
add_dependencies(tst_import paleo_mkproject)
set_tests_properties(tst_import PROPERTIES RUN_SERIAL TRUE)
# tst_imagelod（方向79：图片道 LOD/EXIF/LRU）已并入 extra-domain-stratigraphy.cmake 的 #980 第四十四批 runner。
add_paleo_test(tst_wellattachmentpanel LIBS paleo_store paleo_ui_data MODULE store)        # 方向79：井附件面板 CRUD offscreen
# #763：井附件锚深输入解析矩阵（parseDepthInput 纯函数直接锁定：.5/1,5/空串/
# 单位后缀/非正数/溢出/reasonText 有无契约）——此前只被视图层测试间接覆盖。
# #980 第二十七批：6 个项目资产/附件治理 workflow QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 6 份
# paleo_workflow 静态闭包。合并资格已审计：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath
# 夹具依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_asset_workflow_batch
  MODULE workflow
  LIBS paleo_workflow
  TESTS
    tst_assetassociation
    tst_assetops
    tst_derivedassets
    tst_storagegovernance
    tst_wellattachmentops
    tst_agentattachmentimport
  SOURCES
    tests/workflow/tst_assetassociation.cpp
    tests/workflow/tst_assetops.cpp
    tests/workflow/tst_derivedassets.cpp
    tests/workflow/tst_storagegovernance.cpp
    tests/workflow/tst_wellattachmentops.cpp
    tests/workflow/tst_agentattachmentimport.cpp)
# #977：资料关联门面直接测试——视图层改经门面写 catalog 后，锁逐参转发的目录终态
# （挂接不夺主/置未决/升主降旧主/新建实体）、拒绝原因透传与空目录指针拒绝。
add_paleo_test(tst_procdialog LIBS paleo_qgis MODULE qgis)
# tst_release 已并入上方 #980 第四批 tst_metadata_store_batch。
add_paleo_test(tst_sequenceframework_ui LIBS paleo_domain paleo_services_core paleo_store paleo_ui_stratigraphy MODULE domain)  # 方向28：格架面板/柱状视图无头断言
# #980 第四十八批：6 个 dock/notification/release/ribbon/task UI QTest 共享
# 一个 runner；ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复
# 链接 6 份 paleo_ui 静态闭包。合并资格：测试类名唯一；helper 均在 anonymous
# namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具
# 依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。迁移后仅修正
# ../src、perfbudget_relax 与 uipolish fixture 相对包含层级。
add_paleo_test_batch(tst_shell_task_ui_batch MODULE ui LIBS paleo_services_capability paleo_services_runtime paleo_store paleo_ui_common paleo_ui_notify paleo_ui_shell paleo_ui_theme TESTS tst_dockmanager tst_notifications tst_releasepanel tst_taskpanel tst_taskservice SOURCES tests/ui/tst_dockmanager.cpp tests/ui/tst_notifications.cpp tests/ui/tst_releasepanel.cpp tests/ui/tst_taskpanel.cpp tests/ui/tst_taskservice.cpp)
# ---- merged worktree waves ----
# 方向50：IO 容错、导入诊断、SDK 消费与工作簿边角回归。
add_paleo_test(tst_wellfileparsers LIBS paleo_io MODULE io)
add_paleo_test(tst_io_importledger LIBS paleo_workflow MODULE workflow)
add_paleo_test(tst_io_robustness LIBS paleo_io paleo_algorithms MODULE io)
add_paleo_test(tst_io_seismicquality LIBS paleo_services paleo_algorithms MODULE services)
# tst_seismichorizoncluster 已并入 extra-domain-seismic.cmake 的 #980 第四十三批 runner（取窗契约锚 f0e7b10d ±12ms）。
add_paleo_test(tst_io_workbook_edges LIBS paleo_io_parse MODULE io_parse)
# 方向 95：mini 数据集对拍槽（SpreadsheetML/岩屑 CSV 实文件直读，零 QProcess
#——不走 fixtures/mkprojectfixture.cpp；#1027 瘦链到 paleo_io_parse）。
target_compile_definitions(tst_io_workbook_edges PRIVATE
  MKPROJECT_MINI_DIR="${CMAKE_SOURCE_DIR}/tools/reference/mkproject/mini")
add_paleo_test(tst_segy LIBS paleo_io MODULE io)
# #980 第十一批：4 个 LAS/DLIS/LIS 格式 QTest 共享一个 runner；ctest 名称、逐项进程、
# 输出文件、沙箱与 label 不变，只是不再重复链接 4 份 paleo_io_parse 静态闭包。
# 合并资格已审计：测试类名唯一；fixture 均写 QTemporaryDir；无 QFINDTESTDATA/__FILE__/
# applicationFilePath 夹具依赖。DLIS/LIS 共用 welllogfixturewriters.h，其命名空间级
# header-only 定义已改 inline，消除同 runner 内多重定义。
add_paleo_test_batch(tst_welllog_format_batch
  MODULE io_parse
  LIBS paleo_io_parse Qt6::Core
  TESTS
    tst_las
    tst_dlisparser
    tst_lisparser
    tst_io_laswriter
  SOURCES
    tests/io/tst_las.cpp
    tests/io/tst_dlisparser.cpp
    tests/io/tst_lisparser.cpp
    tests/io/tst_io_laswriter.cpp)
add_paleo_test(tst_constraintediting LIBS paleo_algorithms_qgs paleo_qgis_edit paleo_qgis_editing paleo_qgis_map paleo_store paleo_ui_edittools paleo_workflow_mapping MODULE algorithms_qgs)
add_paleo_test(tst_attributetablehost LIBS paleo_qgis paleo_qgis_attribute_table
  SOURCES tests/qgis/tst_attributetablehost.cpp
  MODULE qgis
)
add_paleo_test(tst_native_editing LIBS paleo_qgis paleo_qgis_editing paleo_qgis_attribute_table
  SOURCES tests/qgis/tst_native_editing.cpp
  MODULE qgis
) # §2.1 vendored original QGIS edit tools + factory enable rules + merge/paste
add_paleo_test(tst_edit_gesture_journal LIBS paleo_qgis paleo_qgis_editing paleo_qgis_attribute_table
  SOURCES tests/qgis/tst_edit_gesture_journal.cpp
  MODULE qgis
) # §2.2 gesture journal + cross-layer participation policy # FD-004/R2-SF-04：ask seam 契约（独立文件避开 PR #521 冲突面）
add_paleo_test(tst_faciespartition LIBS paleo_qgis MODULE qgis)
add_paleo_test(tst_layoutexport LIBS paleo_qgis_layout paleo_qgis_map paleo_qgis_gui paleo_services_runtime paleo_ui_layout paleo_ui_theme MODULE qgis_layout)
add_paleo_test(tst_layoutdesigner_full LIBS paleo_qgis_map paleo_ui_layout MODULE qgis_map)
# ---- wave/data-foundation ----
# tst_catalog / tst_catalogroles 已并入 #980 第二批 tst_catalog_store_batch
#（cmake/extra-domain-data-preview.cmake），ctest 逻辑名不变。
add_paleo_test(tst_segy_lines LIBS paleo_io MODULE io)
target_compile_definitions(tst_segy_lines PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
# tst_seismic_index 已并入 extra-domain-seismic.cmake 的 #980 第四十三批 runner。
# tst_seismic_reads 已并入 #980 批 tst_services_misc_batch（rebase 语义合并：不再独立注册）。
add_paleo_test(tst_seismic_3d LIBS paleo_ui_seismic MODULE ui_seismic)
target_compile_definitions(tst_seismic_3d PRIVATE
  SEGY_FIXTURE_PATH="${CMAKE_SOURCE_DIR}/testdata/project_area/mini_seismic.sgy"
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
add_paleo_test(tst_seismic_section LIBS paleo_ui_seismic MODULE ui_seismic)
target_compile_definitions(tst_seismic_section PRIVATE
  SEGY_FIXTURE_PATH="${CMAKE_SOURCE_DIR}/testdata/project_area/mini_seismic.sgy"
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
target_compile_definitions(tst_import PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
add_paleo_test(tst_previewmap_assets LIBS paleo_domain paleo_io paleo_qgis_map paleo_services_preview paleo_services_runtime paleo_store paleo_ui_common paleo_ui_preview paleo_ui_theme MODULE domain)
target_compile_definitions(tst_previewmap_assets PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
add_paleo_test(tst_onlinebasemap LIBS paleo_qgis MODULE qgis) # 在线预设/URI/主图叠加/工程持久化（不联网）
add_paleo_test(tst_basemap_rendering LIBS paleo_qgis_map paleo_services_runtime paleo_ui_preview
  SOURCES tests/qgis/tst_basemap_rendering.cpp
  MODULE qgis_map
) # 可见预览/底图互斥与实际出图（不联网）
# 墙钟预算断言（D6.7）——共享机负载下抖动关回串行基线（tst_correlation_full 先例）。
add_paleo_test(tst_datapreview LIBS paleo_io paleo_qgis_map paleo_services_preview paleo_services_runtime paleo_store paleo_ui_common paleo_ui_preview paleo_ui_theme paleo_ui_wellcomposite MODULE io)
target_compile_definitions(tst_datapreview PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
# W4：预览页进中央标签（docs/planning/VIEW_DOCUMENT_TABS_W4_PLAN.md）
# #980 第四十九批：6 个资产分页/资料图谱/数据操作/预览与工作区文档 UI QTest
# 共享一个 runner；ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再
# 重复链接 6 份 paleo_ui 静态闭包。合并资格：测试类名唯一；helper 均在 anonymous
# namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具
# 依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。迁移后仅修正
# ../src 与 helper fixture 相对包含层级。tst_assetpaging 原独立目标的 CMAKE_DL_LIBS
# 链接在 runner 上原样保留。
add_paleo_test_batch(tst_data_document_ui_batch MODULE ui LIBS paleo_io paleo_services_core paleo_services_preview paleo_store paleo_ui_common paleo_ui_data paleo_ui_dashboard paleo_ui_preview paleo_ui_theme paleo_workflow_ops TESTS tst_assetpaging tst_datagraphpage tst_dataops_incremental tst_dataops_ui_receipts tst_datapreview_documents tst_workspace_dashboard tst_workspacedocuments SOURCES tests/ui/tst_assetpaging.cpp tests/ui/tst_datagraphpage.cpp tests/ui/tst_dataops_incremental.cpp tests/ui/tst_dataops_ui_receipts.cpp tests/ui/tst_datapreview_documents.cpp tests/ui/tst_workspace_dashboard.cpp tests/ui/tst_workspacedocuments.cpp)
target_link_libraries(tst_data_document_ui_batch PRIVATE ${CMAKE_DL_LIBS})
# ---- W7 新接缝测试（docs/UI_LAYER_PLAN.md）----
# ---- 方向 30：工区数据管线与健康管理 ----
# tst_assetpaging 及其 CMAKE_DL_LIBS 链接已并入上方 #980 第四十九批 runner。
# tst_cataloghealth（体检召回）已并入 extra-domain-core.cmake 的 #980 第四十五批 runner。
add_paleo_test(tst_dataexport LIBS paleo_workflow MODULE workflow)
add_paleo_test(tst_exportpipeline LIBS paleo_domain paleo_qgis_layout paleo_qgis_map paleo_services_runtime paleo_store paleo_ui_data paleo_ui_shell paleo_workflow_mapping
  SOURCES tests/domain/tst_exportpipeline.cpp
  MODULE domain
)
add_paleo_test(tst_wellcomposite LIBS paleo_domain paleo_io paleo_io_parse paleo_qgis_map paleo_services_preview paleo_store paleo_ui_preview paleo_ui_theme paleo_ui_wellcomposite MODULE domain)
add_paleo_test(tst_curvescale LIBS paleo_ui_common
  SOURCES tests/ui/tst_curvescale.cpp
  MODULE ui_common
)           # PW-020/021：共享曲线刻度
add_paleo_test(tst_webviewpanel LIBS paleo_ui_common paleo_ui_shell paleo_ui_theme MODULE ui_common)   # offscreen: engine unavailable → fallback, host survives
# ---- wave3/ux-consistency ----
# (fonts qrc + theme singleton live in paleo_core below; UI-domain tests here)
add_paleo_test(tst_uxtheme LIBS paleo_ui_common paleo_ui_data paleo_ui_icons paleo_ui_preview paleo_ui_seismic paleo_ui_shell paleo_ui_theme paleo_ui_wellcomposite MODULE ui_common)
add_paleo_test(tst_paleo_dialog LIBS paleo_ui_kit paleo_ui_theme MODULE ui_common SOURCES tests/ui/tst_paleo_dialog.cpp)   # UI 优化 P0：PaleoDialog / PaleoPrompt 底座
add_paleo_test(tst_actionguard LIBS paleo_ui_kit MODULE ui_common)   # PR-2.3：ActionGuard / paleo::ui::PaleoNotify
if(PALEO_HAVE_ORT)
  add_paleo_test(tst_onnx LIBS paleo_ai MODULE ai)
  add_paleo_test(tst_onnxsessions LIBS paleo_ai paleo_onnx_fixture MODULE ai)
  add_paleo_test(tst_tileinference LIBS paleo_ai paleo_services paleo_onnx_fixture MODULE ai)
  add_paleo_test(tst_modelregistry LIBS paleo_ai_onnx paleo_onnx_fixture MODULE ai_onnx)
  add_paleo_test(tst_aiassistworkflow LIBS paleo_workflow paleo_onnx_fixture Qt6::Widgets
  SOURCES tests/workflow/tst_aiassistworkflow.cpp
  MODULE workflow
)
  add_paleo_test(tst_remotepredictrouter LIBS paleo_ai paleo_onnx_fixture MODULE ai)
  add_paleo_test(tst_aiassist_perf LIBS paleo_ai paleo_sbm paleo_onnx_fixture MODULE ai)
  add_paleo_test(tst_onnxworkflow LIBS paleo_workflow paleo_onnx_fixture Qt6::Widgets MODULE workflow)
  target_compile_definitions(tst_onnxworkflow PRIVATE
    PROJECT_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
  add_paleo_test(tst_predict_challenger_r2 LIBS paleo_ai paleo_services paleo_workflow paleo_onnx_fixture MODULE ai)
  # ORT 运行库目录必须出现在 LD_LIBRARY_PATH：用 ENVIRONMENT_MODIFICATION
  # 的 path_list_prepend 前置，而不是 APPEND 一条整体 LD_LIBRARY_PATH 赋值
  # ——后者仍会替换外部注入的值（deb 闭包路 paleo-dev 注入的 vendored
  # QGIS/Qt 目录会被吞掉，间接依赖落到系统 Qt 上产生版本冲突——本机
  # Arch Qt6.11 + vendored Qt6.10 即此症状）。
  set_tests_properties(tst_onnx tst_onnxworkflow tst_onnxsessions tst_tileinference tst_modelregistry
    tst_aiassistworkflow tst_remotepredictrouter tst_aiassist_perf tst_predict_challenger_r2 PROPERTIES ENVIRONMENT_MODIFICATION
    "LD_LIBRARY_PATH=path_list_prepend:${CMAKE_SOURCE_DIR}/vendor/onnxruntime/lib")
endif()

# ---- wave/mapping-pipeline (阶段C+E 编图链路) ----

# ---- wave2 async-ux (D1/D2 异步任务框架 + 任务页进度条) ----
# tst_taskservice 已并入上方 #980 第四十八批 runner。
# #980 第三十七批：4 个 services 任务/错误基础设施 QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 4 份
# paleo_services 静态闭包。合并资格：测试类名唯一；helper 均在类内、函数局部
# 或文件级宏内；无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖、
# compile definitions、perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_services_infra_batch
  MODULE services
  LIBS paleo_services
  TESTS
    tst_futuretask
    tst_synctaskexecutor
    tst_workerexceptionsink
    tst_errorhub
  SOURCES
    tests/services/tst_futuretask.cpp
    tests/services/tst_synctaskexecutor.cpp
    tests/services/tst_workerexceptionsink.cpp
    tests/services/tst_errorhub.cpp)
add_paleo_test(tst_threeway LIBS paleo_domain paleo_linkage paleo_qgis_map paleo_services_projectdata paleo_store paleo_ui_data paleo_ui_stratigraphy paleo_workflow_mapping MODULE domain)          # 伞式（全栈，兼容样本）
add_paleo_test(tst_chips LIBS paleo_domain paleo_linkage paleo_qgis_map paleo_store paleo_ui_seismic paleo_ui_wellsection
  SOURCES tests/domain/tst_chips.cpp
  MODULE domain
)

# ---- wave3/derived-publish (T26/D10/D15 + §40 速度模型与 CDP 映射) ----
add_paleo_test(tst_seismicmapping LIBS paleo_ui_seismic MODULE ui_seismic)
target_compile_definitions(tst_seismicmapping PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")

# ---- application ----
add_executable(paleo src/app/main.cpp)
if(WIN32)
  # Qt's entry-point target follows this property; double-clicking opens only UI.
  set_target_properties(paleo PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
target_link_libraries(paleo PRIVATE paleo_app)

# ---- goal/perf-systematize 簇1：启动分段仪表 + 比率门 ----
# 真实 paleo 二进制 offscreen 起停（首帧即退），PALEO_STARTUP_TRACE 落盘
# JSON → 段完整性 + 机器无关比率门（startup_ratios.json ×1.5）；另起一次
# 注入 1500ms 劣化断言门必红（判别力）。计时面挂串行，对齐 tst_perfbudget。
add_paleo_test(tst_startup_trace LIBS paleo_services MODULE services)
# #399：测试经 PALEO_APP_BINARY 启动真二进制——LIBS 闭包里没有 paleo，
# 单编 target 时二进制缺席必败；与其余 $<TARGET_FILE:…> 消费者同补依赖。
add_dependencies(tst_startup_trace paleo)
target_compile_definitions(tst_startup_trace PRIVATE
  PALEO_APP_BINARY="$<TARGET_FILE:paleo>"
  PALEO_SOURCE_DIR="${CMAKE_SOURCE_DIR}") # 审计 01 M5：基线不靠 CWD 相对路径
set_tests_properties(tst_startup_trace PROPERTIES RUN_SERIAL TRUE)

add_executable(paleo_seismic_demo tools/seismic_showcase.cpp)
target_link_libraries(paleo_seismic_demo PRIVATE
  paleo_domain paleo_io paleo_store paleo_services_runtime paleo_services_seismic
  paleo_ui_theme paleo_ui_seismic)
# #985：单因素生产管线独立运行器，随 -DPALEO_BUILD_TOOLS=ON 编入构建图以防 API 漂移。
if(PALEO_BUILD_TOOLS)
  add_executable(singlefactor_run tools/singlefactor_run.cpp)
  target_link_libraries(singlefactor_run PRIVATE paleo_workflow paleo_qgis paleo_algorithms)
endif()

# ---- wave3/model-hardening (数据模型与测试基建加固) ----
add_paleo_test(tst_metastore LIBS paleo_store MODULE store)      # sqlite user_version：新库采纳/遗留升级/未来拒开
add_paleo_test(tst_test_sandbox LIBS paleo_domain MODULE domain)  # 方向81：测试沙箱契约（XDG / Windows 私有注册表 hive）
# tst_layermanifest 已并入上方 #980 第四批 tst_metadata_store_batch（原 P1-11 / ARCH-04 线程亲和性与写队列门禁）。
add_paleo_test(tst_segy_fixture LIBS paleo_io MODULE io)   # 合成最小 SEG-Y 夹具：索引/单线/角点/范围门
target_compile_definitions(tst_segy_fixture PRIVATE
  TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")
# mkproject 夹具工厂消费测试（方向 78）：QProcess 驱动 paleo_mkproject
# --manifest mini 全链（生产导入路径），四断言面（导入/round-trip/配准残差/
# 复用性）。手动注册（非 add_paleo_test）：要带 fixtures/mkprojectfixture.cpp
# 第二源 + MKPROJECT_BIN 生成器表达式；RUN_SERIAL 对齐 tst_perfbudget 先例
#（QProcess 子进程 + QGIS init 的资源面，CI 并行负载下防抖）。LABEL services
#（core 段，不进 perf）。
add_executable(tst_mkprojectfixture tests/tst_mkprojectfixture.cpp
               tests/fixtures/mkprojectfixture.cpp)
target_link_libraries(tst_mkprojectfixture PRIVATE paleo_services paleo_qgis Qt6::Test)
target_compile_definitions(tst_mkprojectfixture PRIVATE
  MKPROJECT_BIN="$<TARGET_FILE:paleo_mkproject>"
  MKPROJECT_MINI_DIR="${CMAKE_SOURCE_DIR}/tools/reference/mkproject/mini")
add_test(NAME tst_mkprojectfixture COMMAND tst_mkprojectfixture
         -o "${PALEO_QTEST_FIRST_RUN_DIR}/tst_mkprojectfixture.txt,txt")
# #420：add_paleo_test 等价沙箱要两条腿——ENV 沙箱 + 注册表 hive 链接库
#（Windows NativeFormat 不走 XDG env，缺它 QSettings 会落真实注册表）。
paleo_test_link_sandbox(tst_mkprojectfixture)
paleo_test_sandbox(tst_mkprojectfixture)
set_tests_properties(tst_mkprojectfixture PROPERTIES LABELS services RUN_SERIAL TRUE)
add_dependencies(tst_mkprojectfixture paleo_mkproject)
# 墙钟预算门禁在 CI 并行负载下必抖（实测 525ms>500ms，预热救不了 CPU
# 争抢）——计时测试串行跑，对齐 tst_correlation_full 先例。
# 方向70：预算降档系数单测（tests/perfbudget_relax.h 契约——tst_correlation_full/
# tst_perfbudget 的墙钟预算经 relaxedBudgetMs 放宽）。默认二进制系数=1；下面
# 同源第二二进制强制 PALEO_SANITIZER_BUILD=1（系数=3）——on/off 两档预算差在
# 本机（含 MSVC，sanitizer 档仅 Linux）即可对拍验证。
add_paleo_test(tst_sanitizer_budget LIBS paleo_domain MODULE domain)
add_executable(tst_sanitizer_budget_on tests/tst_sanitizer_budget.cpp)
target_link_libraries(tst_sanitizer_budget_on PRIVATE paleo_domain Qt6::Test)
paleo_test_link_sandbox(tst_sanitizer_budget_on)
target_compile_definitions(tst_sanitizer_budget_on PRIVATE
  PALEO_SANITIZER_BUILD=1 FIXTURE_GPKG="${FIXTURE_GPKG}")
add_test(NAME tst_sanitizer_budget_on COMMAND tst_sanitizer_budget_on
         -o "${PALEO_QTEST_FIRST_RUN_DIR}/tst_sanitizer_budget_on.txt,txt")
paleo_test_sandbox(tst_sanitizer_budget_on)
set_tests_properties(tst_sanitizer_budget_on PROPERTIES LABELS domain)

# ---- data/role-registry (A 包：工程作用域角色词表) ----
# tst_roles 已并入上方 #980 第四批 tst_metadata_store_batch。

# ---- data/commit-coord（D 包：journal + 幂等有序提交） ----
# tst_commitcoord 已并入上方 #980 第四批 tst_metadata_store_batch（原 commitAll 记档/幂等/恢复/顺序门禁）。

# ---- data/entity-view (B 包：实体视图 + link ordinal + staleness-lite) ----
# tst_entityview 已并入上方 #980 第四批 tst_metadata_store_batch。

# ---- data/catalog-integrity（goal/core-deepening A-R1：装载/保存契约） ----
# tst_catalog_integrity 已并入 #980 第二批 tst_catalog_store_batch
#（cmake/extra-domain-data-preview.cmake），ctest 逻辑名不变。

# ---- wave4/runtime-resilience ----
# 崩溃本地转储（§38 留白按本地优先落地）+ 外链源重定位恢复路径。
# 新增源与测试集中在此块；并行包合并冲突时保留双方行。
# tst_crashreport 已并入 extra-domain-core.cmake 的 #980 第四十五批 runner。
# tst_errorhub 已并入上方 #980 第三十七批 tst_services_infra_batch，ctest 逻辑名不变。
# 方向76 合流：54 系呈现件（notificationmanager/notificationcard/
# errorhistorymodel/errorhistorydock）及其测试（tst_errorhub_d54 /
# tst_notification_card / tst_notification_m2_challenger /
# tst_error_history_dock / tst_errorhub_challenger_m4 /
# tst_errorhub_challenger_m5_harness）删除——hub 级语义归 tst_errorhub，
# 呈现级语义 tst_notifications（64 栈）覆盖；裁决与覆盖迁移记录见
# docs/ledger-archive/goal-loop-hub-merge.md。
add_paleo_test(tst_errorhub_storm LIBS paleo_services MODULE services) # 方向54/M5 起源，方向76 重定向至全局 hub：风暴压力（环形上限/多线程风暴）
set_tests_properties(tst_errorhub_storm PROPERTIES TIMEOUT 120 RUN_SERIAL TRUE)

# ---- goal/perf-systematize 簇2：UI 线程阻塞动态验证 ----
# F1 well_log 两段式 / F2 综合柱状图 XML 两段式 / F3 GeoJSON 流式统计：
# 页构建/受理耗时 < 0.5 × 同文件整份解析（比率门）+ 事件循环探活分片。
# 计时面挂串行（对齐 tst_perfbudget/tst_correlation_full 先例）。
add_paleo_test(tst_ui_blocking LIBS paleo_domain paleo_io paleo_io_parse paleo_qgis_map paleo_services_preview paleo_services_runtime paleo_store paleo_ui_data paleo_ui_preview paleo_ui_wellcomposite paleo_workflow_dataops MODULE domain)
set_tests_properties(tst_ui_blocking PROPERTIES RUN_SERIAL TRUE)

# ---- wave4/area-parametrization ----
# AreaRules：工程级参数 seam——层序界面名单 / 分类器目录规则 / SEG-Y 道号索引
# 约定 / ONNX 期望网格（TODOS「第二工区参数化接缝」）。默认 = 本工区内置值，
# 工程目录 project_area.json 可覆盖（docs/AREA_PARAMETERS.md）。

# ---- data/staleness (p5b：staleness 链路接线 + 发布门 advisory) ----
# 预览侧 sha 失配产标（markDownstreamStale）、发布门 stale 计数 advisory、
# 数据页「过时」徽标。catalog 内部语义在 tst_entityview；此处测两端接线。

# ---- wave/layer-platform (图层平台：三编图页共用底座) ----
# 图层树面板 + 属性对话框 + 页面档案服务（QgsMapThemeCollection 封装）+
# 档案工具条。QgsLayerTree/主题是唯一图层可见性状态源，Paleo 只做业务接线。
add_paleo_test(tst_projectboundarylayer LIBS paleo_qgis MODULE qgis) # 工区范围单实例/旧工程去重/注册重入
add_paleo_test(tst_layertreepanel LIBS paleo_qgis_map paleo_services_runtime paleo_store paleo_ui_icons paleo_ui_shell paleo_ui_theme MODULE qgis_map)    # 筛选/组级显隐/复制图层/objectName 兼容
add_paleo_test(tst_layertree_auxiliary LIBS paleo_linkage paleo_qgis_map paleo_services_runtime paleo_store paleo_ui_common paleo_ui_icons paleo_ui_mapping paleo_ui_shell paleo_ui_theme paleo_workflow_mapping MODULE qgis_map)    # 辅助图层控制/引入对话框/锁定磁吸徽标/源汇叠加/非破坏性展示
add_paleo_test(tst_layerproperties LIBS paleo_qgis_map paleo_store paleo_ui_shell MODULE qgis_map)   # 矢量/栅格/缺源三类 + 业务页字段
add_paleo_test(tst_r6_uiviews LIBS paleo_ui_common paleo_ui_seismic paleo_ui_stratigraphy paleo_ui_theme paleo_ui_wellcomposite MODULE ui_common)                # R6 ui-views：尺寸约束/滚轮缩放/预览曲线回归

# #980：7 个 paleo_ai 测试并入共享 runner——ctest 逻辑名/逐项进程/沙箱/label 不变，
# 不再重复链接 7 份静态闭包。资格已审计：类名唯一、无夹具路径依赖、
# 无额外 cmake 接线、main 均为标准 QTEST_* 形态。
# tst_ai_horizonsuggest 依赖 paleo_ai_onnx/PaleoOnnxService，单独按 ORT 门控注册。
add_paleo_test_batch(tst_ai_misc_batch
  MODULE ai
  LIBS paleo_ai paleo_onnx_fixture
  TESTS
    tst_aimarkdown
    tst_h2_sessionarchive
    tst_keychainslot
    tst_wellfacies_remote
    tst_wellfaciesconfig
    tst_wellfaciescontract
  SOURCES
    tests/ai/tst_aimarkdown.cpp
    tests/ai/tst_h2_sessionarchive.cpp
    tests/ai/tst_keychainslot.cpp
    tests/ai/tst_wellfacies_remote.cpp
    tests/ai/tst_wellfaciesconfig.cpp
    tests/ai/tst_wellfaciescontract.cpp)
if(PALEO_HAVE_ORT)
  add_paleo_test(tst_ai_horizonsuggest LIBS paleo_ai paleo_ai_onnx paleo_onnx_fixture MODULE ai
    SOURCES tests/ai/tst_ai_horizonsuggest.cpp)
endif()

# #980：6 个 paleo_ui_seismic 测试并入共享 runner——ctest 逻辑名/逐项进程/沙箱/label 不变，
# 不再重复链接 6 份静态闭包。资格已审计：类名唯一、无夹具路径依赖、
# 无额外 cmake 接线、main 均为标准 QTEST_* 形态。
add_paleo_test_batch(tst_seismic_ui_batch
  MODULE ui
  LIBS paleo_ui_seismic
  TESTS
    tst_inversion_panel
    tst_seismic_realarea
    tst_seismic_sectionui
    tst_seismic_welltie
    tst_seismicattrui
    tst_timedepthalignment
  SOURCES
    tests/ui/tst_inversion_panel.cpp
    tests/ui/tst_seismic_realarea.cpp
    tests/ui/tst_seismic_sectionui.cpp
    tests/ui/tst_seismic_welltie.cpp
    tests/ui/tst_seismicattrui.cpp
    tests/ui/tst_timedepthalignment.cpp)

# #980：4 个 paleo_services 测试并入共享 runner——ctest 逻辑名/逐项进程/沙箱/label 不变，
# 不再重复链接 4 份静态闭包。资格已审计：类名唯一、无夹具路径依赖、
# 无额外 cmake 接线、main 均为标准 QTEST_* 形态。
add_paleo_test_batch(tst_services_misc_batch
  MODULE services
  LIBS paleo_services
  TESTS
    tst_analysisunitcontext
    tst_scriptprotocol
    tst_seismic_reads
    tst_wellfaciesinputplan
  SOURCES
    tests/services/tst_analysisunitcontext.cpp
    tests/services/tst_scriptprotocol.cpp
    tests/services/tst_seismic_reads.cpp
    tests/services/tst_wellfaciesinputplan.cpp)

# #980：2 个 paleo_io 测试并入共享 runner——ctest 逻辑名/逐项进程/沙箱/label 不变，
# 不再重复链接 2 份静态闭包。资格已审计：类名唯一、无夹具路径依赖、
# 无额外 cmake 接线、main 均为标准 QTEST_* 形态。
add_paleo_test_batch(tst_io_misc_batch
  MODULE io
  LIBS paleo_io
  TESTS
    tst_areaimport_finalization
    tst_p2_seismic_cache
  SOURCES
    tests/io/tst_areaimport_finalization.cpp
    tests/io/tst_p2_seismic_cache.cpp)
# #980 七族批次：各族同链接集干净候选共享 runner，ctest 逻辑名/逐项进程/沙箱/label 不变。

add_paleo_test_batch(tst_workflowcore_grp_batch
  MODULE workflow
  LIBS paleo_workflow
  TESTS
    tst_deviation_realarea
    tst_evidencegraph
    tst_inversion_realarea
    tst_petrophysbatch
    tst_surfacegridding_thread
  SOURCES
    tests/workflow/tst_deviation_realarea.cpp
    tests/workflow/tst_evidencegraph.cpp
    tests/workflow/tst_inversion_realarea.cpp
    tests/workflow/tst_petrophysbatch.cpp
    tests/workflow/tst_surfacegridding_thread.cpp
)

add_paleo_test_batch(tst_workflowai_grp_batch
  MODULE workflow
  LIBS paleo_workflow paleo_ai
  TESTS
    tst_agent_tool_contracts
    tst_aichatcapability
    tst_g2_turncheckpoint
    tst_h4_operation_list_tool
    tst_h5_plan_preview
    tst_h7_resultwire
  SOURCES
    tests/workflow/tst_agent_tool_contracts.cpp
    tests/workflow/tst_aichatcapability.cpp
    tests/workflow/tst_g2_turncheckpoint.cpp
    tests/workflow/tst_h4_operation_list_tool.cpp
    tests/workflow/tst_h5_plan_preview.cpp
    tests/workflow/tst_h7_resultwire.cpp
)

add_paleo_test_batch(tst_vdbui_grp_batch
  MODULE ui
  LIBS paleo_ui_vdb paleo_workflow_vdb
  TESTS
    tst_vdbdownloadpage
    tst_vdbpanel
    tst_vdbpanelwiring
    tst_vdbuploadpage
    tst_vdbuploadwiring
  SOURCES
    tests/ui/tst_vdbdownloadpage.cpp
    tests/ui/tst_vdbpanel.cpp
    tests/ui/tst_vdbpanelwiring.cpp
    tests/ui/tst_vdbuploadpage.cpp
    tests/ui/tst_vdbuploadwiring.cpp
)

# #955：3 个 opt-in native 验收已归还 extra-domain-ai-agent.cmake 的 option(OFF) 守卫（恢复 baae46e2 前条件语义，不删测试不加 skip）。
add_paleo_test_batch(tst_agentproviders_grp_batch
  MODULE services
  LIBS paleo_app_agentproviders Qt6::Concurrent
  TESTS
    tst_pythonseismictracewiring
  SOURCES
    tests/services/tst_pythonseismictracewiring.cpp
)

add_paleo_test_batch(tst_workflowsvc_grp_batch
  MODULE workflow
  LIBS paleo_workflow paleo_ai paleo_services
  TESTS
    tst_i5_capabilityinspection
    tst_m3_tool_selection_planner
    tst_m5_seismic3d_contract
  SOURCES
    tests/workflow/tst_i5_capabilityinspection.cpp
    tests/workflow/tst_m3_tool_selection_planner.cpp
    tests/workflow/tst_m5_seismic3d_contract.cpp
)

add_paleo_test_batch(tst_qgis_grp_batch
  MODULE ui
  LIBS paleo_qgis
  TESTS
    tst_dragtop_render
    tst_qgisruntime
    tst_seismicclusterpatches
  SOURCES
    tests/qgis/tst_dragtop_render.cpp
    tests/qgis/tst_qgisruntime.cpp
    tests/qgis/tst_seismicclusterpatches.cpp
)

add_paleo_test_batch(tst_workflowstore_grp_batch
  MODULE workflow
  LIBS paleo_workflow paleo_ai paleo_store Qt6::Widgets
  TESTS
    tst_k2_well_display_contract
    tst_l2_seismic_display_contract
    tst_m2_wellsection_display_contract
  SOURCES
    tests/workflow/tst_k2_well_display_contract.cpp
    tests/workflow/tst_l2_seismic_display_contract.cpp
    tests/workflow/tst_m2_wellsection_display_contract.cpp
)

# 10 个 qgis 地图族测试并入共享 runner——ctest 逻辑名、逐项进程、沙箱不变，LIBS 取并集
# （静态链接未用符号不进产物；独立进程无互染），不再重复链接 10 份高度重叠的 qgis_map/ui 闭包。
# 合并资格已审计：类名唯一、无夹具路径依赖、无额外 cmake 接线；main 全为同一
# QgisRuntime::initialize→qExec→shutdown 形态（PALEO_QTEST_QGIS_MAIN 批次宏承载）。
add_paleo_test_batch(tst_qgis_mapfamily_batch
  MODULE ui
  LIBS paleo_qgis_map paleo_services_preview paleo_ui_common paleo_ui_theme paleo_linkage paleo_store paleo_ui_mapping paleo_ui_wellcomposite paleo_workflow_mapping paleo_domain paleo_io paleo_io_parse paleo_services_projectdata paleo_services_runtime paleo_services_well paleo_ui_preview paleo_qgis_layout paleo_ui_layout Qt6::Pdf paleo_workflow_ops paleo_services_core paleo_ui_data paleo_ui_shell paleo_workflow_project paleo_workflow_seismic
  TESTS
    tst_coordinateinputs
    tst_geologyux
    tst_import_preview
    tst_mapbook
    tst_mapbook_delivery
    tst_offlinebasemap
    tst_paleomaplibrary
    tst_project_paleomaps
    tst_projectsetup
    tst_wellsiting_panel
  SOURCES
    tests/qgis/tst_coordinateinputs.cpp
    tests/qgis/tst_geologyux.cpp
    tests/qgis/tst_import_preview.cpp
    tests/qgis/tst_mapbook.cpp
    tests/qgis/tst_mapbook_delivery.cpp
    tests/qgis/tst_offlinebasemap.cpp
    tests/qgis/tst_paleomaplibrary.cpp
    tests/qgis/tst_project_paleomaps.cpp
    tests/qgis/tst_projectsetup.cpp
    tests/qgis/tst_wellsiting_panel.cpp
)
# #980 小族批：io-services 并集/display 生命周期并集/六微型族共享 runner，ctest 逻辑名/逐项进程/沙箱/label 不变。

add_paleo_test_batch(tst_ioservices_grp_batch
  MODULE io
  LIBS paleo_io paleo_services paleo_workflow paleo_workflow_stratigraphy
  TESTS
    tst_areamodel
    tst_datagraph
    tst_horizonexchange
    tst_import_performance
    tst_import_ux
    tst_nativeimport
    tst_projectcoordinates
  SOURCES
    tests/io/tst_areamodel.cpp
    tests/io/tst_datagraph.cpp
    tests/io/tst_horizonexchange.cpp
    tests/io/tst_import_performance.cpp
    tests/io/tst_import_ux.cpp
    tests/io/tst_nativeimport.cpp
    tests/io/tst_projectcoordinates.cpp
)

add_paleo_test_batch(tst_displaylife_grp_batch
  MODULE ui
  LIBS paleo_workflow paleo_ai paleo_domain paleo_linkage paleo_store paleo_services_runtime paleo_services_seismic paleo_services_toolresults paleo_ui_common paleo_ui_seismic paleo_ui_wellsection paleo_workflow_capability paleo_workflow_results paleo_workflow_seismic
  TESTS
    tst_l2_seismic_display_native
    tst_m2_wellsection_display_lifecycle
    tst_m2_wellsection_display_native
  SOURCES
    tests/ui/tst_l2_seismic_display_native.cpp
    tests/ui/tst_m2_wellsection_display_lifecycle.cpp
    tests/ui/tst_m2_wellsection_display_native.cpp
)

add_paleo_test_batch(tst_pythonrt_pair_batch
  MODULE services
  LIBS paleo_services_pythonruntime
  TESTS
    tst_python_linux_unavailable
    tst_python_windows_unavailable
  SOURCES
    tests/services/tst_python_linux_unavailable.cpp
    tests/services/tst_python_windows_unavailable.cpp
)

add_paleo_test_batch(tst_vdbpair_batch
  MODULE services
  LIBS paleo_services_vdb
  TESTS
    tst_vdbengine
    tst_vdbsettings
  SOURCES
    tests/services/tst_vdbengine.cpp
    tests/services/tst_vdbsettings.cpp
)

add_paleo_test_batch(tst_storesql_pair_batch
  MODULE store
  LIBS paleo_store Qt6::Sql
  TESTS
    tst_area_source_delta
    tst_stratigraphy_web_store
  SOURCES
    tests/services/tst_area_source_delta.cpp
    tests/services/tst_stratigraphy_web_store.cpp
)

add_paleo_test_batch(tst_wfresults_pair_batch
  MODULE workflow
  LIBS paleo_workflow_results
  TESTS
    tst_chatresults
    tst_h7_resultbudget
  SOURCES
    tests/workflow/tst_chatresults.cpp
    tests/workflow/tst_h7_resultbudget.cpp
)

# tst_tile_agent 经 tileagentfixture 引用 PaleoOnnxService（ORT-only），单独门控。
add_paleo_test_batch(tst_qgismisc_grp_batch
  MODULE ui
  LIBS paleo_qgis paleo_app paleo_onnx_fixture
  TESTS
    tst_basemap_project
    tst_samplepoint_presentation
  SOURCES
    tests/qgis/tst_basemap_project.cpp
    tests/qgis/tst_samplepoint_presentation.cpp
)
if(PALEO_HAVE_ORT)
  add_paleo_test(tst_tile_agent LIBS paleo_qgis paleo_app paleo_ai_onnx paleo_onnx_fixture MODULE ui
    SOURCES tests/qgis/tst_tile_agent.cpp)
endif()

# tst_l2_seismic_display_lifecycle 保留独立 target：并入批次后 flaky 率升高（7 跑 2 红 vs 对照 5 跑 0 红），
# 无法证实预存——按批次纪律移出，保持原独立形态（#980）。
# #980 qgis /usr 前缀族：37 个手写 initialize("/usr") main 中 17 个干净件共享 runner
# （宏变体 PALEO_QTEST_QGISPREFIX_MAIN 承载），ctest 逻辑名/逐项进程/沙箱/label 不变。

add_paleo_test_batch(tst_qgispure_grp_batch
  MODULE ui
  LIBS paleo_qgis
  TESTS
    tst_previewmap_canvas
    tst_previewmap_identify
    tst_previewmap_tools
    tst_projectsvc
  SOURCES
    tests/qgis/tst_previewmap_canvas.cpp
    tests/qgis/tst_previewmap_identify.cpp
    tests/qgis/tst_previewmap_tools.cpp
    tests/qgis/tst_projectsvc.cpp
)

add_paleo_test_batch(tst_wc_grp_batch
  MODULE ui
  LIBS paleo_domain paleo_io paleo_io_parse paleo_qgis_map paleo_store paleo_ui_theme paleo_ui_wellcomposite
  TESTS
    tst_wellcomposite_a11y
    tst_wellcomposite_framework
    tst_welllog_defaultview
    tst_wellcomposite_depth
    tst_wellcomposite_multiwell
    tst_wellcomposite_editing
    tst_wellcomposite_shell
  SOURCES
    tests/ui/tst_wellcomposite_a11y.cpp
    tests/ui/tst_wellcomposite_framework.cpp
    tests/ui/tst_welllog_defaultview.cpp
    tests/ui/tst_wellcomposite_depth.cpp
    tests/ui/tst_wellcomposite_multiwell.cpp
    tests/ui/tst_wellcomposite_editing.cpp
    tests/ui/tst_wellcomposite_shell.cpp
)

add_paleo_test_batch(tst_mapmisc_grp_batch
  MODULE ui
  LIBS paleo_app paleo_io paleo_qgis_edit paleo_qgis_map paleo_services_runtime paleo_store paleo_ui_data paleo_ui_edittools paleo_ui_mapping paleo_ui_preview paleo_ui_theme paleo_workflow paleo_workflow_mapping
  TESTS
    tst_attrpanel
    tst_drawctl
    tst_previewmap_page
    tst_pyramid_consume
    tst_rehydrate
    tst_singlefactor_constraintcrs
  SOURCES
    tests/ui/tst_attrpanel.cpp
    tests/ui/tst_drawctl.cpp
    tests/ui/tst_previewmap_page.cpp
    tests/ui/tst_pyramid_consume.cpp
    tests/ui/tst_rehydrate.cpp
    tests/ui/tst_singlefactor_constraintcrs.cpp
)

# #980 qgis /usr 前缀族第二波：qputenv/offscreen 冗余件与 PROJECT_FIXTURE_DIR 共享定义件
# （PALEO_QTEST_QGISPREFIX_MAIN 承载），ctest 逻辑名/逐项进程/沙箱/label 不变；
# PROJECT_FIXTURE_DIR 在原独立 target 上即同值，批次级一次定义语义不变。
add_paleo_test_batch(tst_layout_grp_batch
  MODULE ui
  LIBS paleo_qgis_map paleo_ui_layout
  TESTS
    tst_layoutshell
    tst_layoutpalette
    tst_layoutitempanel
    tst_layoutundo
  SOURCES
    tests/ui/tst_layoutshell.cpp
    tests/ui/tst_layoutpalette.cpp
    tests/ui/tst_layoutitempanel.cpp
    tests/ui/tst_layoutundo.cpp
)

add_paleo_test_batch(tst_wfcore_grp_batch
  MODULE workflow
  LIBS paleo_workflow Qt6::Widgets Qt6::Svg
  TESTS
    tst_depthconversion
    tst_horizonbatchexport
    tst_layouttemplatelibrary
    tst_mapping
    tst_smoke_realdata
  SOURCES
    tests/workflow/tst_depthconversion.cpp
    tests/workflow/tst_horizonbatchexport.cpp
    tests/workflow/tst_layouttemplatelibrary.cpp
    tests/workflow/tst_mapping.cpp
    tests/workflow/tst_smoke_realdata.cpp
)
target_compile_definitions(tst_wfcore_grp_batch PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")

add_paleo_test_batch(tst_svcqgis_grp_batch
  MODULE services
  LIBS paleo_services paleo_qgis
  TESTS
    tst_a_async_previews
    tst_perfbudget
    tst_previewdoc
    tst_projectdata
    tst_ingestplan
    tst_standardelements
    tst_layoutpersistence
  SOURCES
    tests/services/tst_a_async_previews.cpp
    tests/services/tst_perfbudget.cpp
    tests/services/tst_previewdoc.cpp
    tests/services/tst_projectdata.cpp
    tests/qgis/tst_ingestplan.cpp
    tests/qgis/tst_standardelements.cpp
    tests/qgis/tst_layoutpersistence.cpp
)
target_compile_definitions(tst_svcqgis_grp_batch PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
# 墙钟预算门禁在 CI 并行负载下必抖——计时测试串行跑，对齐 tst_correlation_full 先例。
set_tests_properties(tst_perfbudget PROPERTIES RUN_SERIAL TRUE)     # 非 UI 性能预算：工程打开/folder 枚举/save 200 版本

add_paleo_test_batch(tst_pvpreview_grp_batch
  MODULE ui
  LIBS paleo_io paleo_qgis_map paleo_services_preview paleo_store paleo_ui_preview paleo_workflow_mapping
  TESTS
    tst_previewmap_perf
    tst_relocate
    tst_wellbasemap
    tst_staleness
  SOURCES
    tests/ui/tst_previewmap_perf.cpp
    tests/ui/tst_relocate.cpp
    tests/ui/tst_wellbasemap.cpp
    tests/ui/tst_staleness.cpp
)
target_compile_definitions(tst_pvpreview_grp_batch PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
# 墙钟预算断言（D6.7）——共享机负载下抖动关回串行基线（tst_correlation_full 先例）；
# 逻辑名经批次注册后属性照常落在逐项进程上。
set_tests_properties(tst_previewmap_perf PROPERTIES RUN_SERIAL TRUE)

# #980 qexec-bare 族第一波：20 个手写 QgsApplication main 干净件入 5 个 runner
# （新宏 PALEO_QTEST_QGSAPP_MAIN + 进程级共享壳 ensureQgsAppShell 承载——
# QCoreApplication 单例不可重建是该家族此前无法入批的根因）。ctest 逻辑名/
# 逐项进程/沙箱/label 不变。

add_paleo_test_batch(tst_wfqgsapp_grp_batch
  MODULE workflow
  LIBS paleo_workflow paleo_qgis_gui Qt6::Widgets
  TESTS
    tst_capability_round2
    tst_constraintstore
    tst_faciesclassify
    tst_faciessupervised
    tst_singlefactor_asynccontour
    tst_singlefactor_faults
    tst_wellsiting_workflow
    tst_workflows
  SOURCES
    tests/workflow/tst_capability_round2.cpp
    tests/workflow/tst_constraintstore.cpp
    tests/workflow/tst_faciesclassify.cpp
    tests/workflow/tst_faciessupervised.cpp
    tests/workflow/tst_singlefactor_asynccontour.cpp
    tests/workflow/tst_singlefactor_faults.cpp
    tests/workflow/tst_wellsiting_workflow.cpp
    tests/workflow/tst_workflows.cpp
)
target_sources(tst_wfqgsapp_grp_batch PRIVATE tests/support/paleo_qtest_qgsapp_shell.cpp)

add_paleo_test_batch(tst_algoharness_grp_batch
  MODULE algorithms
  LIBS paleo_algorithms paleo_algorithms_qgs paleo_qgis_core_deps Qt6::Widgets
  TESTS
    tst_algorithm_harness
    tst_algorithm_rasterout_crs
    tst_algorithms
  SOURCES
    tests/algorithms/tst_algorithm_harness.cpp
    tests/algorithms/tst_algorithm_rasterout_crs.cpp
    tests/algorithms/tst_algorithms.cpp
)
target_sources(tst_algoharness_grp_batch PRIVATE tests/support/paleo_qtest_qgsapp_shell.cpp)

add_paleo_test_batch(tst_qgiscore_grp_batch
  MODULE qgis
  LIBS paleo_qgis
  TESTS
    tst_draftautosave
    tst_labelzorder
    tst_services2
  SOURCES
    tests/qgis/tst_draftautosave.cpp
    tests/qgis/tst_labelzorder.cpp
    tests/qgis/tst_services2.cpp
)
target_sources(tst_qgiscore_grp_batch PRIVATE tests/support/paleo_qtest_qgsapp_shell.cpp)

add_paleo_test_batch(tst_geosym_grp_batch
  MODULE qgis
  LIBS paleo_qgis paleo_domain
  TESTS
    tst_geosymbols
    tst_semanticlegend
  SOURCES
    tests/qgis/tst_geosymbols.cpp
    tests/qgis/tst_semanticlegend.cpp
)
target_sources(tst_geosym_grp_batch PRIVATE tests/support/paleo_qtest_qgsapp_shell.cpp)

add_paleo_test_batch(tst_edtool_grp_batch
  MODULE ui
  LIBS paleo_qgis_edit paleo_qgis_editing paleo_qgis_attribute_table paleo_qgis_map paleo_store paleo_ui_common paleo_ui_edittools paleo_ui_theme
  TESTS
    tst_maptools
    tst_shapetools
    tst_decorations
    tst_edittools
  SOURCES
    tests/ui/tst_maptools.cpp
    tests/ui/tst_shapetools.cpp
    tests/ui/tst_decorations.cpp
    tests/ui/tst_edittools.cpp
)
target_sources(tst_edtool_grp_batch PRIVATE tests/support/paleo_qtest_qgsapp_shell.cpp)

# #980 标准 main 波：26 个 QTEST_MAIN/GUILESS/APPLESS 干净件入 7 个 runner
# （PALEO_QTEST_MAIN/GUILESS/APPLESS 批次宏承载），ctest 逻辑名/逐项进程/沙箱/label 不变。

add_paleo_test_batch(tst_wfmisc_grp_batch
  MODULE workflow
  LIBS paleo_workflow
  TESTS
    tst_boundaryeditrules
    tst_pythonenv
    tst_timedepthperf
  SOURCES
    tests/workflow/tst_boundaryeditrules.cpp
    tests/workflow/tst_pythonenv.cpp
    tests/workflow/tst_timedepthperf.cpp
)

add_paleo_test_batch(tst_svcperf_grp_batch
  MODULE services
  LIBS paleo_services
  TESTS
    tst_dataperf_index
    tst_horizontracksvc
    tst_pythonrepl
    tst_seismicattrperf
    tst_welltracksource
  SOURCES
    tests/services/tst_dataperf_index.cpp
    tests/services/tst_horizontracksvc.cpp
    tests/services/tst_pythonrepl.cpp
    tests/services/tst_seismicattrperf.cpp
    tests/services/tst_welltracksource.cpp
)

add_paleo_test_batch(tst_svcalgo_grp_batch
  MODULE services
  LIBS paleo_services paleo_algorithms
  TESTS
    tst_algorithm_spec
    tst_k1_trace_inversion_numeric
    tst_m1_cluster_model
  SOURCES
    tests/services/tst_algorithm_spec.cpp
    tests/services/tst_k1_trace_inversion_numeric.cpp
    tests/services/tst_m1_cluster_model.cpp
)

add_paleo_test_batch(tst_aicontract_grp_batch
  MODULE ai
  LIBS paleo_ai
  TESTS
    tst_j1_petrophys_contract
    tst_k1_trace_inversion_contract
    tst_m1_cluster_contract
  SOURCES
    tests/ai/tst_j1_petrophys_contract.cpp
    tests/ai/tst_k1_trace_inversion_contract.cpp
    tests/ai/tst_m1_cluster_contract.cpp
)

# tst_agent_readiness 无条件引用 PaleoOnnxService（ORT-only）；tst_agent_tool_readiness
# 在源内按 PALEO_HAVE_ORT 守卫，两种构建均可链（ORT 档经 paleo_workflow 传递 paleo_ai_onnx）。
add_paleo_test_batch(tst_agentready_grp_batch
  MODULE ai
  LIBS paleo_workflow paleo_onnx_fixture
  TESTS
    tst_agent_tool_readiness
  SOURCES
    tests/ai/tst_agent_tool_readiness.cpp
)
if(PALEO_HAVE_ORT)
  add_paleo_test(tst_agent_readiness LIBS paleo_workflow paleo_ai_onnx paleo_onnx_fixture MODULE ai
    SOURCES tests/ai/tst_agent_readiness.cpp)
endif()

add_paleo_test_batch(tst_algoperf_grp_batch
  MODULE algorithms
  LIBS paleo_algorithms paleo_io
  TESTS
    tst_geostat_perf
    tst_wellsiting_kernel_perf
    tst_geostat_realarea
    tst_gridding_realarea
    tst_lasperf
    tst_perf_catalog
  SOURCES
    tests/algorithms/tst_geostat_perf.cpp
    tests/algorithms/tst_wellsiting_kernel_perf.cpp
    tests/algorithms/tst_geostat_realarea.cpp
    tests/algorithms/tst_gridding_realarea.cpp
    tests/algorithms/tst_lasperf.cpp
    tests/algorithms/tst_perf_catalog.cpp
)

add_paleo_test_batch(tst_domobj_grp_batch
  MODULE domain
  LIBS paleo_domain
  TESTS
    tst_result
    tst_seismicsectionobject
  SOURCES
    tests/domain/tst_result.cpp
    tests/domain/tst_seismicsectionobject.cpp
)

# tst_versions 保留独立 target：publicationCrashAfterRename 用例经 applicationFilePath
# 自调二进制重入（崩溃恢复模拟），批次形态下重入参数面不兼容——按批次纪律移出（#980）。
add_paleo_test(tst_versions LIBS paleo_workflow Qt6::Widgets MODULE workflow)

# #980 qexec-bare 族第二波：17 个统一形态（含变量名/换行/静态调用格式变体）干净件
# 入 4 个 runner，PALEO_QTEST_QGSAPP_MAIN 承载。ctest 逻辑名/逐项进程/沙箱/label 不变。

add_paleo_test_batch(tst_wfqgsapp2_grp_batch
  MODULE workflow
  LIBS paleo_workflow Qt6::Widgets
  TESTS
    tst_singlefactor_fieldcontours
    tst_singlefactor_structural
    tst_workflow_registration
    tst_geostat_workflow
    tst_mapsnapshot_scale
    tst_nativeevidenceguard
    tst_snapshotquery
  SOURCES
    tests/workflow/tst_singlefactor_fieldcontours.cpp
    tests/workflow/tst_singlefactor_structural.cpp
    tests/workflow/tst_workflow_registration.cpp
    tests/workflow/tst_geostat_workflow.cpp
    tests/workflow/tst_mapsnapshot_scale.cpp
    tests/workflow/tst_nativeevidenceguard.cpp
    tests/workflow/tst_snapshotquery.cpp
)
target_sources(tst_wfqgsapp2_grp_batch PRIVATE tests/support/paleo_qtest_qgsapp_shell.cpp)

add_paleo_test_batch(tst_qgisapp2_grp_batch
  MODULE qgis
  LIBS paleo_qgis
  TESTS
    tst_layerorganizer
    tst_layerplatform
    tst_featureidentity
    tst_geostat_covariate_sampling
  SOURCES
    tests/qgis/tst_layerorganizer.cpp
    tests/qgis/tst_layerplatform.cpp
    tests/qgis/tst_featureidentity.cpp
    tests/qgis/tst_geostat_covariate_sampling.cpp
)
target_sources(tst_qgisapp2_grp_batch PRIVATE tests/support/paleo_qtest_qgsapp_shell.cpp)

add_paleo_test_batch(tst_planout_grp_batch
  MODULE workflow
  LIBS paleo_workflow paleo_services paleo_store paleo_algorithms Qt6::Widgets
  TESTS
    tst_capability_recovery_native
    tst_h3_plan_outputs
    tst_h3_plan_publication
  SOURCES
    tests/workflow/tst_capability_recovery_native.cpp
    tests/workflow/tst_h3_plan_outputs.cpp
    tests/workflow/tst_h3_plan_publication.cpp
)
target_sources(tst_planout_grp_batch PRIVATE tests/support/paleo_qtest_qgsapp_shell.cpp)

add_paleo_test_batch(tst_svcqgisapp_grp_batch
  MODULE services
  LIBS paleo_services paleo_qgis
  TESTS
    tst_canvas_tools
    tst_layerservice
  SOURCES
    tests/services/tst_canvas_tools.cpp
    tests/services/tst_layerservice.cpp
)
target_sources(tst_svcqgisapp_grp_batch PRIVATE tests/support/paleo_qtest_qgsapp_shell.cpp)

# #980 主题并集波：10 个 wired 干净件（RUN_SERIAL/timeout 属性随逻辑名存活，
# PROJECT_FIXTURE_DIR 批次级同值定义）入 4 个 runner。ctest 逻辑名/逐项进程/沙箱/label 不变。

add_paleo_test_batch(tst_invperf_grp_batch
  MODULE services
  LIBS paleo_workflow
  TESTS
    tst_inversion_perf
    tst_inversion_workflow
    tst_petrophysperf
  SOURCES
    tests/services/tst_inversion_perf.cpp
    tests/services/tst_inversion_workflow.cpp
    tests/services/tst_petrophysperf.cpp
)
target_compile_definitions(tst_invperf_grp_batch PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")

add_paleo_test_batch(tst_cplotperf_grp_batch
  MODULE services
  LIBS paleo_services
  TESTS
    tst_crossplot_perf
    tst_welllogset_perf
  SOURCES
    tests/services/tst_crossplot_perf.cpp
    tests/services/tst_welllogset_perf.cpp
)

add_paleo_test_batch(tst_qgisp3_grp_batch
  MODULE qgis
  LIBS paleo_domain paleo_workflow paleo_qgis paleo_ai paleo_io paleo_linkage paleo_qgis_map paleo_services_preview paleo_services_runtime paleo_store paleo_ui_ai paleo_ui_preview paleo_workflow_capability paleo_workflow_project paleo_ui_data
  TESTS
    tst_folderimport
    tst_i4_navigation_atoms
  SOURCES
    tests/qgis/tst_folderimport.cpp
    tests/qgis/tst_i4_navigation_atoms.cpp
)
target_compile_definitions(tst_qgisp3_grp_batch PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")

add_paleo_test_batch(tst_iox_grp_batch
  MODULE io
  LIBS paleo_io paleo_io_parse paleo_services_preview paleo_ui_data paleo_ui_theme paleo_ui_wellcomposite
  TESTS
    tst_dataquery_ui
    tst_horizonbinner
    tst_projectparsers
  SOURCES
    tests/io/tst_dataquery_ui.cpp
    tests/io/tst_horizonbinner.cpp
    tests/io/tst_projectparsers.cpp
)

# #980 batch36 对账守卫：恢复迁移前逐测试 LABELS/TIMEOUT/RUN_SERIAL（paleo-test-labels 随后仍按名 APPEND）。
set_tests_properties(tst_dataquery_ui PROPERTIES LABELS "io" TIMEOUT 300 RUN_SERIAL TRUE)
set_tests_properties(tst_horizonbinner PROPERTIES LABELS "io" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_projectparsers PROPERTIES LABELS "io" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_folderimport PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_i4_navigation_atoms PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_crossplot_perf PROPERTIES LABELS "services" TIMEOUT 300 RUN_SERIAL TRUE)
set_tests_properties(tst_inversion_perf PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL TRUE)
set_tests_properties(tst_inversion_workflow PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL TRUE)
set_tests_properties(tst_petrophysperf PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL TRUE)
set_tests_properties(tst_welllogset_perf PROPERTIES LABELS "services" TIMEOUT 300 RUN_SERIAL TRUE)

target_link_libraries(tst_iox_grp_batch PRIVATE ${CMAKE_DL_LIBS})
target_compile_definitions(tst_iox_grp_batch PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")

# #980：保留独立注册——其静态 vdb_exchange/paleo_data_service LIBS 若与含 paleo_runtime 的同质批并集混链，会向 exe 再链入一份静态 Data_service 计数器（与 DLL 内副本生成同名 paleo_data_1 连接互杀）。
add_paleo_test(tst_vdbtransferstore LIBS paleo_services_vdb paleo_store MODULE services_vdb SOURCES tests/tst_vdbtransferstore.cpp)

# #980 收口 S2：按被测模块合并同质独立 runner（共享链接闭包；逐项逻辑名独立进程运行）。
add_paleo_test_batch(tst_s980_mui_g1_batch
  MODULE ui
  LIBS Qt6::Widgets paleo_domain paleo_linkage paleo_services_host paleo_ui_ai paleo_ui_aiconfig paleo_ui_common paleo_ui_data paleo_ui_host paleo_ui_mapping paleo_ui_seismic paleo_ui_stratigraphy paleo_ui_wellsection
  TESTS
    tst_pythonenvironmentdialog
    tst_workspacecontextbar
    tst_multiview_isolation
    tst_compositeviewtab
    tst_propmodelpanel
    tst_dataquery
    tst_petrophyspanel
    tst_wellsection_imagetrack
    tst_viewregistry
    tst_activeviewtracker
  SOURCES
    tests/ui/tst_pythonenvironmentdialog.cpp
    tests/ui/tst_workspacecontextbar.cpp
    tests/ui/tst_multiview_isolation.cpp
    tests/ui/tst_compositeviewtab.cpp
    tests/ui/tst_propmodelpanel.cpp
    tests/ui/tst_dataquery.cpp
    tests/ui/tst_petrophyspanel.cpp
    tests/ui/tst_wellsection_imagetrack.cpp
    tests/ui/tst_viewregistry.cpp
    tests/ui/tst_activeviewtracker.cpp
)

add_paleo_test_batch(tst_s980_mworkflow_g2_batch
  MODULE workflow
  LIBS Qt6::Core Qt6::Network Qt6::Sql paleo_ai paleo_algorithms paleo_onnx_fixture paleo_services paleo_services_piagent paleo_services_pythonanalysis paleo_store paleo_workflow paleo_workflow_stratigraphy paleo_workflow_tile paleo_workflow_unitonnx
  TESTS
    tst_stratigraphy_model
    tst_tile_operation
    tst_wellbore_curve_window
    tst_unit_onnx_operation
    tst_m3_tool_selection_pi_protocol
    tst_m3_tool_selection_pi_e2e
    tst_stratigraphy_web_adapter
    tst_document_relation_reader
    tst_capability_plan
    tst_capability_seismic_input
  SOURCES
    tests/workflow/tst_stratigraphy_model.cpp
    tests/workflow/tst_tile_operation.cpp
    tests/workflow/tst_wellbore_curve_window.cpp
    tests/workflow/tst_unit_onnx_operation.cpp
    tests/workflow/tst_m3_tool_selection_pi_protocol.cpp
    tests/workflow/tst_m3_tool_selection_pi_e2e.cpp
    tests/workflow/tst_stratigraphy_web_adapter.cpp
    tests/workflow/tst_document_relation_reader.cpp
    tests/workflow/tst_capability_plan.cpp
    tests/workflow/tst_capability_seismic_input.cpp
)

add_paleo_test_batch(tst_s980_mservices_g3_batch
  MODULE services
  LIBS Qt6::Core Qt6::Widgets paleo_domain paleo_linkage paleo_services paleo_services_capability paleo_services_core paleo_services_host paleo_services_runtime paleo_services_well paleo_ui_host paleo_ui_theme paleo_ui_wellcomposite
  TESTS
    tst_areainventory
    tst_stratigraphic_intervals
    tst_crossplotpanel
    tst_host_contracts
  SOURCES
    tests/services/tst_areainventory.cpp
    tests/services/tst_stratigraphic_intervals.cpp
    tests/services/tst_crossplotpanel.cpp
    tests/services/tst_host_contracts.cpp
)

add_paleo_test_batch(tst_s980_mdomain_g4_batch
  MODULE domain
  LIBS Qt6::Core paleo_domain paleo_io paleo_qgis_map paleo_sbm paleo_services paleo_services_host paleo_services_runtime paleo_services_seismic paleo_services_well paleo_store paleo_ui_common paleo_ui_data paleo_ui_preview paleo_ui_seismic paleo_ui_wellsection paleo_workflow paleo_workflow_project
  TESTS
    tst_dataserviceimportwizard
    tst_horizonhierarchy
    tst_seismic_3dui
    tst_m5_seismic3d_native
    tst_sectionhorizons
    tst_dataitemref
  SOURCES
    tests/domain/tst_dataserviceimportwizard.cpp
    tests/domain/tst_horizonhierarchy.cpp
    tests/domain/tst_seismic_3dui.cpp
    tests/domain/tst_m5_seismic3d_native.cpp
    tests/domain/tst_sectionhorizons.cpp
    tests/domain/tst_dataitemref.cpp
)

add_paleo_test_batch(tst_s980_mworkflow_g5_batch
  MODULE workflow
  LIBS Qt6::Core paleo_ai paleo_domain paleo_linkage paleo_services_host paleo_services_runtime paleo_services_seismic paleo_store paleo_ui_common paleo_ui_seismic paleo_workflow paleo_workflow_llmdiagnostics paleo_workflow_mapping paleo_workflow_project paleo_workflow_seismic
  TESTS
    tst_h6_modeldiagnostics
    tst_workspacesession
    tst_mappingpredictionmetadata
    tst_faultinterp
    tst_seismicsectionobjectcontroller
    tst_l2_seismic_display_lifecycle
  SOURCES
    tests/workflow/tst_h6_modeldiagnostics.cpp
    tests/workflow/tst_workspacesession.cpp
    tests/workflow/tst_mappingpredictionmetadata.cpp
    tests/workflow/tst_faultinterp.cpp
    tests/workflow/tst_seismicsectionobjectcontroller.cpp
    tests/workflow/tst_l2_seismic_display_lifecycle.cpp
)

add_paleo_test_batch(tst_s980_mapp_g6_batch
  MODULE app
  LIBS paleo_app paleo_app_agentproviders paleo_workflow
  TESTS
    tst_tracking_input
    tst_pythonnumerictablewiring
    tst_capability_host
    tst_portableenvironment
  SOURCES
    tests/app/tst_tracking_input.cpp
    tests/app/tst_pythonnumerictablewiring.cpp
    tests/app/tst_capability_host.cpp
    tests/app/tst_portableenvironment.cpp
)

add_paleo_test_batch(tst_s980_mai_g7_batch
  MODULE ai
  LIBS Qt6::Network Qt6::Widgets paleo_ai paleo_services paleo_services_runtime paleo_store paleo_ui_ai paleo_ui_aiconfig paleo_ui_theme paleo_workflow paleo_workflow_aichat paleo_workflow_capability paleo_workflow_llmdiagnostics paleo_workflow_results
  TESTS
    tst_h6_llmconfiguration
    tst_m3_tool_selection_controller
  SOURCES
    tests/ai/tst_h6_llmconfiguration.cpp
    tests/ai/tst_m3_tool_selection_controller.cpp
)

# tst_pinned_inference/tst_modelcontractquery 依赖 paleo_ai_onnx/PaleoOnnxService（ORT-only）；
# tst_m4_curveexpression_* 两种构建均注册。
add_paleo_test_batch(tst_s980_mai_g8_batch
  MODULE ai
  LIBS Qt6::Sql paleo_ai paleo_algorithms paleo_onnx_fixture paleo_services
  TESTS
    tst_m4_curveexpression_contract
    tst_m4_curveexpression_compiler
  SOURCES
    tests/ai/tst_m4_curveexpression_contract.cpp
    tests/ai/tst_m4_curveexpression_compiler.cpp
)
if(PALEO_HAVE_ORT)
  add_paleo_test(tst_pinned_inference LIBS Qt6::Sql paleo_ai paleo_ai_onnx paleo_algorithms paleo_onnx_fixture paleo_services MODULE ai
    SOURCES tests/ai/tst_pinned_inference.cpp)
  add_paleo_test(tst_modelcontractquery LIBS Qt6::Sql paleo_ai paleo_ai_onnx paleo_algorithms paleo_onnx_fixture paleo_services MODULE ai
    SOURCES tests/ai/tst_modelcontractquery.cpp)
endif()

# #980 S2：批合并后保持迁移前逐测试 LABELS/TIMEOUT/RUN_SERIAL 零漂移（paleo-test-labels 随后仍按名 APPEND）。
set_tests_properties(tst_areainventory PROPERTIES LABELS "services" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_capability_host PROPERTIES LABELS "app" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_capability_plan PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_capability_seismic_input PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_compositeviewtab PROPERTIES LABELS "ui" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_crossplotpanel PROPERTIES LABELS "services_core" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_dataitemref PROPERTIES LABELS "domain" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_dataquery PROPERTIES LABELS "ui_data" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_dataserviceimportwizard PROPERTIES LABELS "domain" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_document_relation_reader PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_faultinterp PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_h6_llmconfiguration PROPERTIES LABELS "ai" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_h6_modeldiagnostics PROPERTIES LABELS "workflow_llmdiagnostics" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_horizonhierarchy PROPERTIES LABELS "domain" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_host_contracts PROPERTIES LABELS "services" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_l2_seismic_display_lifecycle PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_m3_tool_selection_controller PROPERTIES LABELS "ai" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_m3_tool_selection_pi_e2e PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_m3_tool_selection_pi_protocol PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_m4_curveexpression_compiler PROPERTIES LABELS "ai" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_m4_curveexpression_contract PROPERTIES LABELS "ai" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_m5_seismic3d_native PROPERTIES LABELS "domain" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_mappingpredictionmetadata PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL FALSE)
if(TEST tst_modelcontractquery)
  set_tests_properties(tst_modelcontractquery PROPERTIES LABELS "ai_onnx" TIMEOUT 300 RUN_SERIAL FALSE)
endif()
set_tests_properties(tst_multiview_isolation PROPERTIES LABELS "ui" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_petrophyspanel PROPERTIES LABELS "ui_stratigraphy" TIMEOUT 300 RUN_SERIAL FALSE)
if(TEST tst_pinned_inference)
  set_tests_properties(tst_pinned_inference PROPERTIES LABELS "ai_onnx" TIMEOUT 300 RUN_SERIAL FALSE)
endif()
set_tests_properties(tst_portableenvironment PROPERTIES LABELS "app" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_propmodelpanel PROPERTIES LABELS "ui_mapping" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_pythonenvironmentdialog PROPERTIES LABELS "ui_ai" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_pythonnumerictablewiring PROPERTIES LABELS "app_agentproviders" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_sectionhorizons PROPERTIES LABELS "domain" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_seismic_3dui PROPERTIES LABELS "domain" TIMEOUT 300 RUN_SERIAL TRUE)
set_tests_properties(tst_seismicsectionobjectcontroller PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_stratigraphic_intervals PROPERTIES LABELS "services" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_stratigraphy_model PROPERTIES LABELS "workflow_stratigraphy" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_stratigraphy_web_adapter PROPERTIES LABELS "workflow_stratigraphy" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_tile_operation PROPERTIES LABELS "workflow_tile" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_tracking_input PROPERTIES LABELS "app_agentproviders" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_unit_onnx_operation PROPERTIES LABELS "workflow_unitonnx" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_vdbtransferstore PROPERTIES LABELS "services_vdb" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_viewregistry PROPERTIES LABELS "ui" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_activeviewtracker PROPERTIES LABELS "ui" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_wellbore_curve_window PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_wellsection_imagetrack PROPERTIES LABELS "ui_wellsection" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_workspacecontextbar PROPERTIES LABELS "ui" TIMEOUT 300 RUN_SERIAL FALSE)
set_tests_properties(tst_workspacesession PROPERTIES LABELS "workflow" TIMEOUT 300 RUN_SERIAL FALSE)

# PR-2.4：ExportJobPipeline 单元测试
add_paleo_test(tst_exportjobpipeline LIBS paleo_services_core MODULE services)

# PR-1：项目数据列表统一右键菜单与叠加到已打开视图
add_paleo_test(tst_datalist_contextmenu LIBS paleo_ui_data paleo_ui_common paleo_ui_host paleo_ui_preview paleo_ui_theme paleo_services_core paleo_services_preview paleo_workflow_ops paleo_io paleo_store paleo_domain Qt6::Widgets MODULE ui SOURCES tests/ui/tst_datalist_contextmenu.cpp)

# PR-2：地震剖面叠加层面板、地层色带与默认偏好记忆
add_paleo_test(tst_seismicsection_overlays LIBS paleo_ui_seismic paleo_workflow_seismic paleo_ui_theme paleo_linkage paleo_domain Qt6::Widgets MODULE ui SOURCES tests/ui/tst_seismicsection_overlays.cpp)

# PR-3：全视图双向联动节流、主平面图适配器与剖面双向事件
add_paleo_test(tst_viewlinkage_bidirectional LIBS paleo_ui_seismic paleo_ui_common paleo_ui_stratigraphy paleo_ui_wellcomposite paleo_ui_wellsection paleo_ui_data paleo_ui_chrome paleo_workflow_seismic paleo_ui_theme paleo_linkage paleo_domain Qt6::Widgets MODULE linkage SOURCES tests/linkage/tst_viewlinkage_bidirectional.cpp)

# PR-4：时深桥接器单元测试
add_paleo_test(tst_timedepthbridge LIBS paleo_linkage paleo_domain Qt6::Core MODULE linkage SOURCES tests/linkage/tst_timedepthbridge.cpp)
