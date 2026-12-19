# P2h：paleo_ui_data —— 数据页/列表/图谱 UI 生产 STATIC 切分。
# 叶子面板：不引入新 RESCAN。

add_library(paleo_ui_data STATIC)

target_sources(paleo_ui_data PRIVATE
  src/ui/dialogs/depthanchordialog.cpp
  src/ui/pages/datagraphicons.cpp
  src/ui/pages/datagraphpage.cpp
  src/ui/pages/datagraphpanels.cpp
  src/ui/pages/datagraphsceneitems.cpp
  src/ui/pages/datalist.cpp
  src/ui/pages/datalist_association.cpp
  src/ui/pages/datalist_auxnav.cpp
  src/ui/pages/datalist_batch.cpp
  src/ui/pages/datalist_dnd.cpp
  src/ui/pages/datalist_filter.cpp
  src/ui/pages/datalist_importbuttons.cpp
  src/ui/pages/datalist_indexops.cpp
  src/ui/pages/datalist_logsummary.cpp
  src/ui/pages/datalist_modelnav.cpp
  src/ui/pages/datalist_paleomaps.cpp
  src/ui/pages/datalist_select.cpp
  src/ui/pages/datalist_table.cpp
  src/ui/pages/datalist_tree.cpp
  src/ui/pages/datalist_undo.cpp
  src/ui/pages/datalistops.h
  src/ui/pages/datapage.cpp
  src/ui/pages/entitypanel.cpp
  src/ui/pages/entitypanel_crud.cpp
)

target_sources(paleo_ui_data PRIVATE
  src/ui/pages/assetentitychoicemodel.h
  src/ui/pages/datagraphcanvas.h
  src/ui/pages/datagraphpage.h
  src/ui/pages/datagraphsceneitems.h
  src/ui/pages/datagraphstyle.h
  src/ui/pages/datalist.h
  src/ui/pages/datalist_navspec_internal.h
  src/ui/pages/datalistops.h
  src/ui/pages/datapage.h
  src/ui/pages/entitypanel.h
)


# P4b：巨库吸干
target_sources(paleo_ui_data PRIVATE
  src/ui/dialogs/cataloghealthdialog.cpp
  src/ui/dialogs/dataexportdialog.cpp
  src/ui/dialogs/dataserviceimportwizard.cpp
  src/ui/dialogs/folderconfirm.cpp
  src/ui/dialogs/folderconfirm_preview.cpp
  src/ui/dialogs/folderconfirm_results.cpp
  src/ui/dialogs/importsourcedialog.cpp
  src/ui/dialogs/storagegovernancedialog.cpp
  src/ui/pages/dataops/dataopsquery.cpp
  src/ui/pages/derivationgraph.cpp
  src/ui/pages/wellattachmentpanel.cpp
  src/ui/attributetablepanel.cpp
)
target_sources(paleo_ui_data PRIVATE
  src/ui/dialogs/cataloghealthdialog.h
  src/ui/dialogs/depthanchordialog.h
  src/ui/dialogs/dataexportdialog.h
  src/ui/dialogs/dataserviceimportwizard.h
  src/ui/dialogs/folderconfirm.h
  src/ui/dialogs/importsourcedialog.h
  src/ui/dialogs/storagegovernancedialog.h
  src/ui/pages/dataops/dataopsquery.h
  src/ui/pages/derivationgraph.h
  src/ui/pages/wellattachmentpanel.h
  src/ui/attributetablepanel.h
)
target_include_directories(paleo_ui_data PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_data
  PUBLIC
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_qgis_attribute_table
    paleo_store
    paleo_workflow_dataops
    paleo_workflow_project
    paleo_services_preview
    paleo_services_core
    paleo_domain
    Qt6::Widgets
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_data)

