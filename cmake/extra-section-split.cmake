# 方向 65（seismicsection 家族拆分）——新 TU 挂载点
# 根 CMakeLists 的模块表只读（seismicsectiondockwidget.cpp / seismicsectioncanvas.cpp
# 仍挂在那里）；拆分出的 13 个新 TU 经此处追加，与并行方向零冲突（同
# extra-seismic.cmake 的「源挂根表、新文件走 extra」先例）。
#
# 拆分不改任何类定义（两头文件公共区 diff 零变更），只是把成员函数的定义
# 按控制器族重新分布到多个翻译单元；链接面符号集完全等价。
# C2a：上列 12 个拆分 TU 已迁入 paleo_ui_seismic（cmake/extra-ui-seismic.cmake）。
