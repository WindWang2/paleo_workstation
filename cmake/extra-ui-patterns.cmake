# E8-0b：paleo_ui_patterns —— 薄拆 WellComposite::PatternCatalog。
# 动机：#1189 wellsection 候选 wellsectionscene_columns 引用 PatternCatalog；
# 原挂在 extra-wellcomposite → paleo_ui。下沉后 trackpatterns.cpp 仍留
# paleo_ui，经 PUBLIC 传递消费本库（方向仍单向）。目录不挪；仅 CMake 挂源。
# patterncatalog.cpp 对 wellcompositetrack.h 的 include 为编译期可见，无符号链接需求。
#
# 失败排查：
#   ninja -t explain paleo_ui_patterns
#   nm -C libpaleo_ui_patterns.a | rg 'WellComposite::PatternCatalog::'
#   python tools/check_module_sources.py --check

add_library(paleo_ui_patterns STATIC)

target_sources(paleo_ui_patterns PRIVATE
  src/ui/wellcomposite/patterncatalog.cpp
  src/ui/wellcomposite/patterncatalog.h
)

target_include_directories(paleo_ui_patterns PUBLIC ${CMAKE_SOURCE_DIR}/src)

# 仅 Qt Widgets/Gui/Core（JSON/Painter）；不拉 QGIS，不回链 paleo_ui。
target_link_libraries(paleo_ui_patterns
  PUBLIC
    Qt6::Widgets
)

target_link_libraries(paleo_ui PUBLIC paleo_ui_patterns)
