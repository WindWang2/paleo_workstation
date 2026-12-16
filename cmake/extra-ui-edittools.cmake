# P8：paleo_ui_edittools —— 地图编辑工具条 / 顶点编辑（从 paleo_ui_shell 抽出）。
# undogrouprouter 已在 paleo_ui_common；本库不链回 shell。

add_library(paleo_ui_edittools STATIC)

target_sources(paleo_ui_edittools PRIVATE
  src/ui/edittools/editingtoolbar.cpp
  src/ui/edittools/editingtoolbar_partition.cpp
  src/ui/edittools/editingtoolbar_shortcuts.cpp
  src/ui/edittools/editingtools.cpp
  src/ui/edittools/editingundostack.cpp
  src/ui/edittools/vertexpartitionvalidation.cpp
  src/ui/edittools/vertexeditortools.cpp
  src/ui/vertexeditorshim.cpp
  src/ui/maptools/paleomaptools.cpp
  src/ui/maptools/paleoshapetools.cpp
)

target_sources(paleo_ui_edittools PRIVATE
  src/ui/edittools/editingtoolbar.h
  src/ui/edittools/editingtools.h
  src/ui/edittools/editingundostack.h
  src/ui/edittools/vertexeditortools.h
  src/ui/vertexeditorshim.h
  src/ui/maptools/paleomaptools.h
  src/ui/maptools/paleoshapetools.h
)

target_include_directories(paleo_ui_edittools PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_edittools
  PUBLIC
    paleo_ui_shortcuts
    paleo_ui_common
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_qgis
    paleo_services
    paleo_domain
    paleo_store
    paleo_workflow
    paleo_io
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_edittools)
