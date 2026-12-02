# 并行方向挂点：codex/paleo-m1-agent-cluster-model-atoms-20261201（M1 受管多曲线原生聚类模型拟合与应用原子）
# well.cluster_model @ 1（工具 paleo.well_cluster）与只读工具 paleo.well_cluster_read。
# 把既有 cluster::kmeans / 对角 GMM / predict 数值核接入生产 Agent；专属实现与测试在此登记。
target_sources(paleo_services PRIVATE
  src/services/wellclustercapabilityspec.cpp
  src/services/wellclustercontract.cpp
  src/services/wellclusterplan.cpp
  src/services/wellclusterinputs.cpp
  src/services/wellclustermodel.cpp
  src/services/wellclusterresult.cpp)
target_sources(paleo_workflow PRIVATE
  src/workflow/wellclusteroperation.cpp
  src/workflow/aichattoolrunner_wellcluster.cpp)
target_sources(paleo_ai PRIVATE src/ai/chat/wellclustertools.cpp)
target_sources(paleo_app PRIVATE src/app/wellclusterwiring.cpp)

add_paleo_test(tst_m1_cluster_contract LIBS paleo_ai Paleo::paleo_data_service)
add_paleo_test(tst_m1_cluster_model LIBS paleo_services paleo_algorithms Paleo::paleo_data_service)
add_paleo_test(tst_m1_cluster_inputs LIBS paleo_app paleo_ai Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_m1_cluster_operations LIBS paleo_app paleo_ai Paleo::paleo_data_service Qt6::Sql)
add_paleo_test(tst_m1_cluster_pi LIBS paleo_app paleo_ai Paleo::paleo_data_service Qt6::Sql)
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_m1_cluster_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()
