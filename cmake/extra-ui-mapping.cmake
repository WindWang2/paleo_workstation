# P2j：paleo_ui_mapping —— 编图/约束/预测/验证 UI 生产 STATIC 切分。
# 含 realizationpanel（constraint 同层依赖）；不引入新 RESCAN。

add_library(paleo_ui_mapping STATIC)

target_sources(paleo_ui_mapping PRIVATE
  src/ui/constraintdrawcontroller.cpp
  src/ui/faciesmapping/faciesmappingpanel.cpp
  src/ui/pages/composepage.cpp
  src/ui/pages/constraintpage.cpp
  src/ui/pages/constraintpage_constraints.cpp
  src/ui/pages/constraintpage_defaults.cpp
  src/ui/pages/constraintpage_generate.cpp
  src/ui/pages/constraintpage_interpolation.cpp
  src/ui/pages/constraintpage_sections.cpp
  src/ui/pages/constraintpage_wellfactors.cpp
  src/ui/pages/mappingbasemapselector.cpp
  src/ui/pages/mappingeditbasis.cpp
  src/ui/pages/mappingreferencepanel.cpp
  src/ui/pages/mappingreferencepanel_layout.cpp
  src/ui/pages/mappingtaskguide.cpp
  src/ui/pages/mappingtaskguide_drafts.cpp
  src/ui/pages/mappingworkbenchpage.cpp
  src/ui/pages/mappingworkbenchpage_cluster.cpp
  src/ui/pages/mappingworkbenchpage_evidence.cpp
  src/ui/pages/mappingworkbenchpage_evidence_detail.cpp
  src/ui/pages/mappingworkbenchpage_flow.cpp
  src/ui/pages/mappingworkbenchpage_references.cpp
  src/ui/pages/mappingworkbenchpage_schema.cpp
  src/ui/pages/mappingworkbenchpage_spatialhistory.cpp
  src/ui/pages/predictpage.cpp
  src/ui/pages/predictpage_seismic.cpp
  src/ui/pages/validatepage.cpp
  src/ui/realization/realizationpanel.cpp
  src/ui/typedconstraintdrawcontroller.cpp
)

target_sources(paleo_ui_mapping PRIVATE
  src/ui/constraintdrawcontroller.h
  src/ui/faciesmapping/faciesmappingpanel.h
  src/ui/pages/composepage.h
  src/ui/pages/constraintpage.h
  src/ui/pages/constraintpage_internal.h
  src/ui/pages/mappingbasemapselector.h
  src/ui/pages/mappingeditbasis.h
  src/ui/pages/mappingreferencepanel.h
  src/ui/pages/mappingtaskguide.h
  src/ui/pages/mappingworkbenchpage.h
  src/ui/pages/predictpage.h
  src/ui/pages/validatepage.h
  src/ui/pages/wellpredictionpanel.h
  src/ui/realization/realizationpanel.h
  src/ui/typedconstraintdrawcontroller.h
)


target_sources(paleo_ui_mapping PRIVATE
  src/ui/faciesdisplaycontrol.cpp
  src/ui/faciespinmenu.cpp
  src/ui/faciespinnedlevellist.cpp
  src/ui/pages/wellpredictionpanel.cpp
  src/ui/workbench/clusterpatchinspector.cpp
  src/ui/workbench/impactoutcome.cpp
  src/ui/workbench/mappingreferencecontroller.cpp
  src/ui/workbench/mappingreferencepanelregistry.cpp
  src/ui/workbench/mappingworkbenchcommandcontroller.cpp
  src/ui/workbench/workbenchactioncatalog.cpp
  src/ui/workbench/workbenchadmission.cpp
  src/ui/workbench/workspacecomparison.cpp
)

target_sources(paleo_ui_mapping PRIVATE
  src/ui/workbench/mappingreferencecontroller.h
  src/ui/workbench/mappingworkbenchcommandcontroller.h
  src/ui/workbench/workbenchcommandhandler.h
  src/ui/faciesdisplaycontrol.h
  src/ui/faciespinmenu.h
  src/ui/faciespinnedlevellist.h
  src/ui/workbench/clusterpatchinspector.h
  src/ui/workbench/impactoutcome.h
  src/ui/workbench/mappingreferencepanelregistry.h
  src/ui/workbench/workbenchactioncatalog.h
  src/ui/workbench/workbenchadmission.h
  src/ui/workbench/workspacecomparison.h
)

# P4c：巨库吸干
target_sources(paleo_ui_mapping PRIVATE
  src/ui/evolution/evolutionplayerpanel.cpp
  src/ui/pages/faciesconsistencydialog.cpp
  src/ui/pages/wellreadinesspanel.cpp
  src/ui/pages/wellsitingpanel.cpp
  src/ui/propertymodel/propertymodelpanel.cpp
)
target_sources(paleo_ui_mapping PRIVATE
  src/ui/evolution/evolutionplayerpanel.h
  src/ui/pages/faciesconsistencydialog.h
  src/ui/pages/wellreadinesspanel.h
  src/ui/pages/wellsitingpanel.h
  src/ui/propertymodel/propertymodelpanel.h
)
target_include_directories(paleo_ui_mapping PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_mapping
  PUBLIC
    paleo_ui_data
    paleo_ui_seismic
    paleo_ui_wellcomposite
    paleo_ui_edittools
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_qgis_edit
    paleo_qgis_layout
    paleo_workflow_mapping
    paleo_services_preview
    paleo_store
    paleo_domain
    Qt6::Widgets
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_mapping)

