# wave/batch-jobqueue —— 批处理与作业队列编排（方向 33）。
# 挂载点纪律见 CMakeLists.txt「并行开发挂点」段：源文件与测试一律放本文件，
# 禁止直接改 CMakeLists.txt 的模块源列表（并行分支在此汇合零冲突）。
#
# #1011：BatchQueue/BatchJobPanel 目前没有生产 executor 装配，属于实验性
# 非生产组件。它们不编入 paleo_workflow/paleo_ui，也不进入应用目标；仅由
# 独立静态库承载，供契约测试链接。接入生产前必须补真实 executor、进度、
# 取消与恢复入口，并补端到端测试。
add_library(paleo_batchqueue STATIC
  src/workflow/batchjobqueue.cpp)
target_link_libraries(paleo_batchqueue PUBLIC paleo_services_runtime Qt6::Core)

add_library(paleo_batchjobpanel STATIC
  src/ui/batchjobpanel.cpp)
target_link_libraries(paleo_batchjobpanel PUBLIC paleo_ui_theme paleo_batchqueue)

add_paleo_test(tst_batchjobqueue LIBS paleo_batchqueue)  # 幂等/恢复/隔离/取消/熔断/报告
add_paleo_test(tst_batchjobpanel LIBS paleo_batchjobpanel paleo_ui)  # 面板只观察信号
