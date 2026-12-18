# P2：paleo_ui_preview —— 数据预览页签 UI 生产 STATIC 切分。
# 依赖 paleo_ui_wellcomposite（预览页内嵌综合柱状图面板）。

add_library(paleo_ui_preview STATIC)

target_sources(paleo_ui_preview PRIVATE
  # ---- 原 paleo-modules-ui.cmake ----
  src/ui/datapreview/projectstatisticspage.cpp
  src/ui/datapreview/datapreviewtabdocument.cpp
  src/ui/datapreview/officepreviewwidget.cpp
  src/ui/datapreview/datapreviewtabxml.cpp
  src/ui/datapreview/datapreviewtabs_content.cpp
  src/ui/datapreview/datapreviewtabs_survey.cpp
  src/ui/datapreview/datapreviewtabs_basemap.cpp
  src/ui/datapreview/previewbasemapcontrol.cpp
  src/ui/datapreview/datapreviewtabs_well.cpp
  src/ui/datapreview/datapreviewtabs_overlay.cpp
  src/ui/datapreview/datapreviewtabs.cpp
  src/ui/datapreview/datapreviewtabs_documents.cpp
  src/ui/datapreview/datapreviewtabseismic.cpp
  src/ui/datapreview/timeslicereadcontrols.cpp
  src/ui/datapreview/datapreviewtabhorizon.cpp
  src/ui/datapreview/datapreviewtabwelllog.cpp
  src/ui/datapreview/wellboresourcebutton.cpp
  src/ui/datapreview/datapreviewtabimage.cpp
  src/ui/datapreview/datapreviewtabgeojson.cpp
  src/ui/datapreview/datapreviewtabworkbook.cpp
  src/ui/datapreview/datapreviewtabmapproduct.cpp
  src/ui/datapreview/previewmappage.cpp
  src/ui/datapreview/previewmappage_cache.cpp
  src/ui/datapreview/previewtocpanel.cpp
  src/ui/datapreview/previewidentifypanel.cpp
  src/ui/datapreview/previewprofilepanel.cpp
  src/ui/datapreview/previewhistogramwidget.cpp
  src/ui/datapreview/previewmapstates.cpp
  # ---- 原 extra-i4 / extra-k2 / extra-coordinate-inputs ----
  src/ui/datapreview/datapreviewtabs_navigation.cpp
  src/ui/datapreview/datapreviewtabs_welldisplay.cpp
  src/ui/datapreview/previewmapcoordinates.cpp
)

target_sources(paleo_ui_preview PRIVATE
  src/ui/datapreview/officepreviewwidget.h
  src/ui/datapreview/datapreviewtabs.h
  src/ui/datapreview/previewidentifypanel.h
  src/ui/datapreview/previewbasemapcontrol.h
  src/ui/datapreview/previewhistogramwidget.h
  src/ui/datapreview/previewtocpanel.h
  src/ui/datapreview/previewprofilepanel.h
  src/ui/datapreview/projectstatisticspage.h
  src/ui/datapreview/previewmappage.h
)

target_include_directories(paleo_ui_preview PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_preview
  PUBLIC
    paleo_ui_seismic
    paleo_ui_wellcomposite
    paleo_ui_common
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_qgis_map
    paleo_workflow_session
    paleo_workflow_seismic
    paleo_services_preview
    paleo_services_seismic
    paleo_domain
    paleo_store
    paleo_io
    paleo_linkage
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_preview)

