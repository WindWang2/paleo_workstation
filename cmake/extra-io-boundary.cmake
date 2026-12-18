# issue-1027 io 边界第一批：解析支撑与持久化感知读面。
# 根 CMakeLists 的模块源列表不动（并行开发纪律）：新源全部挂这里。
#
# 布线语义：
#   largeallocationaudit —— 解析器自报大对象分配的独立审计存储；
#                           CacheBudgetManager 只做兼容转发，解析器不再反向依赖缓存。
#                           第二批编入 paleo_io_parse，使该子库可独立链接。
#   projectwelllogread   —— 工程内 native-model 绑定优先的井曲线读门面；
#                           welllogread 保持纯格式分派。
#   wellfileread.h       —— 工程内井表读门面对外头（实现原已登记在
#                           extra-data-service.cmake）。

target_sources(paleo_io_parse_obj PRIVATE
  src/io/largeallocationaudit.h
  src/io/largeallocationaudit.cpp
)

target_sources(paleo_io_obj PRIVATE
  src/io/projectwelllogread.h
  src/io/projectwelllogread.cpp
  src/io/wellfileread.h
)
