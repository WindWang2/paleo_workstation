# P8：paleo_ui_layout —— 布局设计师 / 地图册 UI（从 paleo_ui_shell 抽出）。
# 不链回 shell，避免新符号环；壳经 INTERFACE 伞消费本库。

add_library(paleo_ui_layout STATIC)

target_sources(paleo_ui_layout PRIVATE
  src/ui/layoutdesignershell.cpp
  src/ui/layout/layoutitempalette.cpp
  src/ui/layout/layoutitempanel.cpp
  src/ui/layout/layoutexportactions.cpp
  src/ui/layout/layouttemplates.cpp
  src/ui/layout/layoutundostack.cpp
  src/ui/layout/layoutitemtree.cpp
  src/ui/layout/mapbookcontroller.cpp
  src/ui/layout/mapbookpanel.cpp
)

target_sources(paleo_ui_layout PRIVATE
  src/ui/layoutdesignershell.h
  src/ui/layout/layoutitempalette.h
  src/ui/layout/layoutitempanel.h
  src/ui/layout/layoutexportactions.h
  src/ui/layout/layouttemplates.h
  src/ui/layout/layoutundostack.h
  src/ui/layout/layoutitemtree.h
  src/ui/layout/mapbookcontroller.h
  src/ui/layout/mapbookpanel.h
)

target_include_directories(paleo_ui_layout PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_layout
  PUBLIC
    paleo_ui_shortcuts
    paleo_ui_common
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_qgis_layout
    paleo_workflow_mapping
    paleo_services_runtime
    paleo_domain
    paleo_store
    paleo_io
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_layout)
