# P5：paleo_ui_common —— 子库共享观感/壳辅助，切断 ui⇄子库符号环。
# 子库应链本库而非回链 paleo_ui；壳粘合（paleomainwindow_*）留在 paleo_ui。

add_library(paleo_ui_common STATIC)

target_sources(paleo_ui_common PRIVATE
  src/ui/uipanelfactory.cpp
  src/ui/decorations/paleodecorations.cpp
  src/ui/edittools/undogrouprouter.cpp
  src/ui/help/whatsthiscatalog.cpp
  src/ui/paleoemptystate.cpp
  src/ui/workspacedockdocuments.cpp
  src/ui/workspacedockdocuments_session.cpp
  src/ui/webviewpanel.cpp
  src/ui/paleodockmanager.cpp
  src/ui/dialogs/coreimageviewer.cpp
  src/ui/dialogs/provisionalregistrationdialog.cpp
)

target_sources(paleo_ui_common PRIVATE
  src/ui/uipanelfactory.h
  src/ui/decorations/paleodecorations.h
  src/ui/dialogs/coreimageviewer.h
  src/ui/dialogs/provisionalregistrationdialog.h
  src/ui/edittools/undogrouprouter.h
  src/ui/help/whatsthiscatalog.h
  src/ui/paleodockmanager.h
  src/ui/paleodockwidget.h
  src/ui/paleoemptystate.h
  src/ui/webviewpanel.h
  src/ui/workspacedockdocuments.h
  src/ui/workspacedocumentcaptions.h
  src/ui/workspacelayoutscope.cpp
  src/ui/workspacelayoutscope.h
  src/ui/workspacedockdocuments_session.h
)

target_include_directories(paleo_ui_common PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_common
  PUBLIC
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_qgis_map
    paleo_services_preview
    paleo_services_runtime
    paleo_store
    paleo_domain
    Qt6::Widgets
)

# 壳仍 PUBLIC 可见 common（兼容既有 include）
target_link_libraries(paleo_ui INTERFACE paleo_ui_common)

