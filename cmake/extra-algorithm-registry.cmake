# issue-986 — Processing 算法契约单一元数据源。
# 源文件集中在此；根模块源列表不改（见 CMakeLists.txt「并行开发挂点」段）。
target_sources(paleo_algorithms PRIVATE
  src/algorithms/processingspecs.cpp      # Processing spec/provider/工厂单一绑定表
  src/algorithms/specdrivenalgorithm.cpp) # AlgorithmSpec → initAlgorithm 投影
