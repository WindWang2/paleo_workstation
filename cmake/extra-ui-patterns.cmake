# E8-0b：paleo_ui_patterns —— 薄拆 WellComposite::PatternCatalog。
# 动机：#1189 wellsection 候选 wellsectionscene_columns 引用 PatternCatalog；
# 原挂在 extra-wellcomposite → paleo_ui。C3 wellsection 测例瘦链：trackpatterns.cpp
# 一并下沉本库（见下），paleo_ui 经 PUBLIC 传递消费本库（方向仍单向）。目录不挪；仅 CMake 挂源。
#
# 失败排查：
#   ninja -t explain paleo_ui_patterns
#   nm -C libpaleo_ui_patterns.a | rg 'WellComposite::PatternCatalog::'
#   python tools/check_module_sources.py --check

add_library(paleo_ui_patterns INTERFACE)
add_library(paleo_ui_patterns_obj OBJECT)

target_sources(paleo_ui_patterns_obj PRIVATE
  src/ui/wellcomposite/patterncatalog.cpp
  src/ui/wellcomposite/patterncatalog.h
  # C3 wellsection 测例瘦链：trackpatterns.cpp 定义 WellComposite::clearPatternBrushCache()，
  # patterncatalog.cpp 直接调用它。原先留在 paleo_ui，只链子库的测例
  # （tst_wellsection_imagetrack / tst_wellsection_ui）会 undefined reference。
  # 该 TU 无 paleo_ui 壳侧未定义符号（nm 核验），下沉后方向仍单向。
  src/ui/wellcomposite/trackpatterns.cpp
)

target_include_directories(paleo_ui_patterns_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

# 仅 Qt Widgets/Gui/Core/Svg（JSON/Painter/SVG）；不拉 QGIS，不回链 paleo_ui。
target_link_libraries(paleo_ui_patterns_obj
  PUBLIC
    Qt6::Widgets
    Qt6::Svg     # trackpatterns.cpp → <QSvgRenderer>（原在 paleo_ui 经 paleo_ui_deps 获得）
    paleo_domain  # trackpatterns.cpp → domain/faciescatalog.h（FaciesCatalog::appearance/fillPath）
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_patterns)
