# E8-0b：paleo_ui_icons —— 薄拆 PaleoIcons（ribbon/命令图标出口）。
# 动机：#1189 E8 wellsection 候选与壳侧均引用 PaleoIcons；若 Icons 仍在裸
# paleo_ui，只链子库的测例会 undefined reference。提到公共 STATIC，供
# paleo_ui / 未来 paleo_ui_wellsection 共用。目录不挪；仅 CMake 挂源。
#
# 失败排查：
#   ninja -t explain paleo_ui_icons
#   nm -C libpaleo_ui_icons.a | rg 'PaleoIcons::'
#   python tools/check_module_sources.py --check

add_library(paleo_ui_icons INTERFACE)
add_library(paleo_ui_icons_obj OBJECT)

target_sources(paleo_ui_icons_obj PRIVATE
  src/ui/paleoicons.cpp
  src/ui/paleoicons.h
)

target_include_directories(paleo_ui_icons_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

# Theme token + QGIS GUI（QgsApplication::getThemeIcon）；不回链 paleo_ui。
# paleo_ui_deps 只挂 qgis_gui 库路径，不含头文件；头在 paleo_qgis_core_deps。
# paleo_qgis_iface = core_deps + ui_deps，一次拿齐 include + GUI/Qt。
target_link_libraries(paleo_ui_icons_obj
  PUBLIC
    paleo_ui_theme_obj
    paleo_qgis_iface
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_icons)
