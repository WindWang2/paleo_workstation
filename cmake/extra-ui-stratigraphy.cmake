# P2i：paleo_ui_stratigraphy —— 地层对比/correlation UI 生产 STATIC 切分。
# 叶子面板：不引入新 RESCAN。

add_library(paleo_ui_stratigraphy STATIC)

target_sources(paleo_ui_stratigraphy PRIVATE
  src/ui/correlation/correlationtrack.cpp
  src/ui/correlation/correlationwellcolumn.cpp
  src/ui/correlation/curvebrowser.cpp
  src/ui/correlation/depthruler.cpp
  src/ui/correlation/horizonmarkers.cpp
  src/ui/correlation/petrophyspanel.cpp
  src/ui/correlationpanel.cpp
  src/ui/pages/stratigraphypage.cpp
  src/ui/pages/stratigraphypage.h
  src/ui/pages/stratigraphypage_controls.cpp
  src/ui/pages/stratigraphypage_editors.cpp
  src/ui/pages/stratigraphypage_options.cpp
  src/ui/pages/stratigraphypage_preview.cpp
  src/ui/pages/stratigraphypage_results.cpp
  src/ui/pages/stratigraphypage_settings.cpp
  src/ui/pages/stratigraphypage_templates.cpp
  src/ui/pages/stratigraphypage_view.cpp
  src/ui/pages/stratigraphypage_web.cpp
  src/ui/pages/stratigraphyresultplot.cpp
)

target_sources(paleo_ui_stratigraphy PRIVATE
  src/ui/correlation/correlation_internal.h
  src/ui/correlation/correlationpanel_scene_internal.h
  src/ui/correlation/correlationtrack.h
  src/ui/correlation/correlationwellcolumn.h
  src/ui/correlation/curvebrowser.h
  src/ui/correlation/depthruler.h
  src/ui/correlation/horizonmarkers.h
  src/ui/correlation/petrophyspanel.h
  src/ui/correlationpanel.h
  src/ui/pages/stratigraphypage.h
  src/ui/pages/stratigraphyresultplot.h
)


# P4b：巨库吸干
target_sources(paleo_ui_stratigraphy PRIVATE
  src/ui/sequenceframeworkcolumn.cpp
  src/ui/sequenceframeworkpanel.cpp
  src/ui/subintervalselectorbar.cpp
  src/ui/subintervalselectorbar_wrap.cpp
)
target_sources(paleo_ui_stratigraphy PRIVATE
  src/ui/sequenceframeworkcolumn.h
  src/ui/sequenceframeworkpanel.h
  src/ui/subintervalselectorbar.h
)
target_include_directories(paleo_ui_stratigraphy PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_stratigraphy
  PUBLIC
    paleo_ui_wellsection
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_workflow_stratigraphy
    paleo_services_preview
    paleo_store
    paleo_domain
    Qt6::Widgets
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_stratigraphy)

