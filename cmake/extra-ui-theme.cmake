# C2a-theme：paleo_ui_theme —— 薄拆 DESIGN token 真源（paleotheme + fonts.qrc）。
# 动机：paleo_ui_seismic 引用 PaleoTheme，但 Theme 原在 paleo_ui；C3 测例只链
# paleo_ui_seismic 时 GNU ld 单遍扫不到 paleo_ui.a 里的 paleotheme.o →
# undefined reference to PaleoTheme::*. 把 Theme 提到两侧公共依赖，避免
# （1）测例伞式回链整库 paleo_ui；（2）paleo_ui_seismic → paleo_ui 的 CMake 环。
# 目录不挪；仅 CMake 挂源。装饰件色值经 PaleoDecorationTheme 读 currentTheme()，
# 不再让 paleotheme 反向依赖 decorations。
#
# 失败排查：
#   ninja -t explain paleo_ui_theme
#   nm -C libpaleo_ui_theme.a | rg 'PaleoTheme::(tokens|currentTheme)'
#   python tools/check_module_sources.py --check

add_library(paleo_ui_theme INTERFACE)
add_library(paleo_ui_theme_obj OBJECT)

target_sources(paleo_ui_theme_obj PRIVATE
  src/ui/paleotheme.cpp
  src/ui/paleotheme.h
)

target_include_directories(paleo_ui_theme_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

# 只吃 Qt Widgets 面；不拉 QGIS_GUI，保持薄。AUTORCC/AUTOMOC 走目录全局开关。
target_link_libraries(paleo_ui_theme_obj
  PUBLIC
    paleo_domain
    Qt6::Widgets
)

# 生产闭包：壳侧 paleo_ui 与地震子库都 PUBLIC 链 Theme。
target_link_libraries(paleo_ui INTERFACE paleo_ui_theme)
