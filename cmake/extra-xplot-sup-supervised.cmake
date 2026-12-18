# 方向46 交会有监督分类：监督分类核（LDA/QDA/kNN + 交叉验证）。
# 归口 agent-A；并行方向惯例——只在本文件追加 target_sources/add_paleo_test。
# tst_supervised 已并入 #980 第十八批 tst_cluster_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algorithms_obj PRIVATE src/algorithms/cluster/supervised.cpp)
