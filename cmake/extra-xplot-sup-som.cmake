# 方向46 交会有监督分类：SOM 自组织图（第二无监督族）。
# 归口 agent-C；并行方向惯例——只在本文件追加 target_sources/add_paleo_test。
# tst_som 已并入 #980 第十八批 tst_cluster_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algorithms_obj PRIVATE src/algorithms/cluster/som.cpp)
