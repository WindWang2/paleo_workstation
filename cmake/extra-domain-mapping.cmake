# Consolidated modular domain manifest: extra-domain-mapping.cmake
# ==== merged from cmake/extra-ui-mapping.cmake ====
# P2j：paleo_ui_mapping —— 编图/约束/预测/验证 UI 生产 STATIC 切分。
# 含 realizationpanel（constraint 同层依赖）；不引入新 RESCAN。

add_library(paleo_ui_mapping INTERFACE)
add_library(paleo_ui_mapping_obj OBJECT)

target_sources(paleo_ui_mapping_obj PRIVATE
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
  src/ui/sourcesinkdrawcontroller.cpp
  src/ui/sourcesinkinspectorwidget.cpp
  src/ui/sourcesinkmarkerimportdialog.cpp
  src/ui/typedconstraintdrawcontroller.cpp
)

target_sources(paleo_ui_mapping_obj PRIVATE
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
  src/ui/sourcesinkdrawcontroller.h
  src/ui/sourcesinkinspectorwidget.h
  src/ui/sourcesinkmarkerimportdialog.h
  src/ui/typedconstraintdrawcontroller.h
)


target_sources(paleo_ui_mapping_obj PRIVATE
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

target_sources(paleo_ui_mapping_obj PRIVATE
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
target_sources(paleo_ui_mapping_obj PRIVATE
  src/ui/evolution/evolutionplayerpanel.cpp
  src/ui/pages/faciesconsistencydialog.cpp
  src/ui/pages/wellreadinesspanel.cpp
  src/ui/pages/wellsitingpanel.cpp
  src/ui/propertymodel/propertymodelpanel.cpp
)
target_sources(paleo_ui_mapping_obj PRIVATE
  src/ui/evolution/evolutionplayerpanel.h
  src/ui/pages/faciesconsistencydialog.h
  src/ui/pages/wellreadinesspanel.h
  src/ui/pages/wellsitingpanel.h
  src/ui/propertymodel/propertymodelpanel.h
)
target_include_directories(paleo_ui_mapping_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_mapping_obj PUBLIC
    paleo_ui_data_obj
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

# ==== merged from cmake/extra-workflow-mapping.cmake ====
# P3：paleo_workflow_mapping —— 相编图 / mapping workbench 生产 STATIC 切分。
# 只改 CMake 归属，不挪 src/workflow/mapping* 目录；不改产品行为。
# 语义对照：paleo_workflow_stratigraphy / paleo_ui_seismic。

add_library(paleo_workflow_mapping INTERFACE)
# PR-1.4：paleo_workflow_mapping_obj（70 TU）拆为 4 个聚焦工作流 OBJECT 子模块，
# 仍全部汇总进 paleo_domain_mapping_wf（cmake/paleo-domain-shared.cmake），ABI 不变。
# paleo_workflow_mapping_obj 保留为空 OBJECT 目标，仅承载原有 include/link usage
# requirements，供 paleo_workflow_capability_obj 等既有链接方沿用。
add_library(paleo_workflow_mapping_obj OBJECT)
add_library(paleo_wf_constraint_obj OBJECT)
add_library(paleo_wf_facies_obj OBJECT)
add_library(paleo_wf_sourcesink_obj OBJECT)
add_library(paleo_wf_propertymodel_obj OBJECT)

target_sources(paleo_wf_propertymodel_obj PRIVATE
  src/workflow/geologicalexport.cpp
)
target_sources(paleo_wf_sourcesink_obj PRIVATE
  src/workflow/sourcesinkworkflow.cpp
  src/workflow/sourcesinkworkflow_unit.cpp
  src/workflow/sourcesinkworkflow.h
)
target_sources(paleo_wf_facies_obj PRIVATE
  src/workflow/evidenceinteraction.cpp
  src/workflow/workflows.cpp
  # ---- 原 paleo-modules-ui.cmake（paleo_workflow 基座）----
  src/workflow/mappingeditcontext.cpp
  src/workflow/mappingevidenceindexsync.cpp
  src/workflow/mappingconstraintimportjob.cpp
  src/workflow/mappingimpactanalyzer.cpp
  src/workflow/mappingcomposeservice.cpp
  src/workflow/mappingeditingversionservice.cpp
  src/workflow/mappingreadcache.cpp
  src/workflow/mappingpolygonizeservice.cpp
  src/workflow/mappingexplanationservice.cpp
  src/workflow/mappingbasemaps.cpp
  src/workflow/mappingworkbench.cpp
  src/workflow/mappingworkbench_unit.cpp
  src/workflow/mappingworkbench_constraintimport.cpp
  src/workflow/mappingworkbench_impactadapter.cpp
  src/workflow/mappingworkbench_composeadapter.cpp
  src/workflow/mappingworkbench_polygonizeadapter.cpp
  src/workflow/mappingworkbench_clusterpatches.cpp
  src/workflow/mappingworkbench_readiness.cpp
  src/workflow/mappingworkbench_predict.cpp
  src/workflow/mappingworkbench_edit.cpp
  src/workflow/mappingworkbench_compose.cpp
  src/workflow/mappingworkbench_polygonize.cpp
  src/workflow/mappingworkbench_consistency.cpp
  src/workflow/mappingworkbench_impact.cpp
  src/workflow/mappingworkflow.cpp
  # ---- 原 extra-unit-analysis / facies-automapping / prediction-facies ----
  src/workflow/mappingworkbench_seismicunit.cpp
  src/workflow/mappingworkbench_clusterwells.cpp
  src/workflow/faciesmappingworkflow.cpp
  src/workflow/mappinghierarchy.cpp
  src/workflow/mappingevidencereview.cpp
  src/workflow/mappingeditsave.cpp
)

target_sources(paleo_wf_facies_obj PRIVATE
  src/workflow/mappingworkbench.h
  src/workflow/mappingworkflow.h
  src/workflow/faciesmappingworkflow.h
  src/workflow/mappingcomposeservice.h
  src/workflow/mappingimpactanalyzer.h
  src/workflow/mappingpolygonizeservice.h
  src/workflow/mappingeditingversionservice.h
  src/workflow/mappingreadcache.h
  src/workflow/mappingconstraintimportjob.h
  src/workflow/mappingexplanationservice.h
  src/workflow/mappingevidenceindexsync.h
)


# P3f：从 paleo_workflow 吸干的编图/约束/预测/验证编排
target_sources(paleo_wf_facies_obj PRIVATE
  src/workflow/boundaryeditrules.cpp
  src/workflow/compositionworkflow.cpp
  src/workflow/factorevidenceconfirmation.cpp
  src/workflow/mappingpredictionmetadata.cpp
  src/workflow/predictionpublication.cpp
  src/workflow/predictionworkflow.cpp
  src/workflow/validationworkflow.cpp
  src/workflow/wellpredictionreview.cpp
  src/workflow/wellpredictionservice.cpp
  src/workflow/mapediteventhistory.cpp
  src/workflow/workflowderivedcatalogbinding.cpp
)
target_sources(paleo_wf_constraint_obj PRIVATE
  src/workflow/constraintanalysisidentity.cpp
  src/workflow/constraintfactorjobs_contours.cpp
  src/workflow/constraintfactorjobs_factor.cpp
  src/workflow/constraintfactorjobs_geostat.cpp
  src/workflow/constraintfactorjobs_interpretive.cpp
  src/workflow/constraintfactorjobs_localdirection.cpp
  src/workflow/constraintimport.cpp
  src/workflow/constraintuseplan.cpp
  src/workflow/constraintwellfactors.cpp
  src/workflow/constraintworkflow.cpp
  src/workflow/constraintworkflow_batch.cpp
)
target_sources(paleo_wf_propertymodel_obj PRIVATE
  src/workflow/horizonbatchexport.cpp
  src/workflow/layouttemplatelibrary.cpp
  src/workflow/mapbook.cpp
  src/workflow/mapbookqueue.cpp
  src/workflow/mapexport.cpp
  src/workflow/mapversioncontroller.cpp
  src/workflow/mapversioncontroller_async.cpp
  src/workflow/surfacegridding.cpp
)

target_sources(paleo_wf_facies_obj PRIVATE
  src/workflow/boundaryeditrules.h
  src/workflow/factorevidenceconfirmation.h
  src/workflow/mapediteventhistory.h
  src/workflow/mappingpredictionmetadata.h
  src/workflow/predictionpublication.h
  src/workflow/wellpredictionservice.h
  src/workflow/boundarysemantics.h
  src/workflow/closureeditstack.h
  src/workflow/faciesmappinginputs.h
  src/workflow/mappingsamples.h
  src/workflow/mappingworkbench_types.h
  src/workflow/workflows_api.h
  src/workflow/workflows_internal.h
  src/workflow/workflows_types.h
)
target_sources(paleo_wf_constraint_obj PRIVATE
  src/workflow/constraintanalysisidentity.h
  src/workflow/constraintimport.h
  src/workflow/constraintuseplan.h
  src/workflow/constraintfactorjobs_internal.h
  src/workflow/constraintjobs.h
  src/workflow/constraintworkflow_internal.h
)
target_sources(paleo_wf_propertymodel_obj PRIVATE
  src/workflow/horizonbatchexport.h
  src/workflow/layouttemplatelibrary.h
  src/workflow/mapbook.h
  src/workflow/mapbookqueue.h
  src/workflow/mapexport.h
  src/workflow/mapversioncontroller.h
  src/workflow/surfacegridding.h
  src/workflow/mapversionvalidation_internal.h
)
target_include_directories(paleo_workflow_mapping_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_wf_constraint_obj PUBLIC paleo_workflow_mapping_obj)
target_link_libraries(paleo_wf_facies_obj PUBLIC paleo_workflow_mapping_obj)
target_link_libraries(paleo_wf_sourcesink_obj PUBLIC paleo_workflow_mapping_obj)
target_link_libraries(paleo_wf_propertymodel_obj PUBLIC paleo_workflow_mapping_obj)

target_link_libraries(paleo_workflow_mapping_obj PUBLIC
    paleo_workflow_project
    paleo_workflow_seismic
    paleo_workflow_ops
    paleo_services_projectdata
    paleo_services_preview
    paleo_services_capability
    paleo_algorithms
    paleo_qgis_map
    paleo_qgis_edit
    paleo_qgis_layout
    paleo_io
    paleo_store
    paleo_domain
    paleo_ai
    Qt6::Core
)

target_link_libraries(paleo_workflow INTERFACE paleo_workflow_mapping)


# ==== merged from cmake/extra-workflow-capability.cmake ====
# P3e：paleo_workflow_capability —— capability host / recovery / agent display 编排（workflow-ai）。

add_library(paleo_workflow_capability INTERFACE)
add_library(paleo_workflow_capability_obj OBJECT)

target_sources(paleo_workflow_capability_obj PRIVATE
  src/workflow/capabilityseismicjob.cpp
  src/workflow/capabilityfrozenidw.cpp
  src/workflow/wellfaciesreplay.cpp
  src/workflow/wellfaciesagentrun_results.cpp
  src/workflow/wellfaciesagentrun_predict.cpp
  src/workflow/wellfaciesagentrun.cpp
  src/workflow/wellclusteroperation.cpp
  src/workflow/unitonnxservice.cpp
  src/workflow/traceinversionoperation.cpp
  src/workflow/tileoperationservice_prepare.cpp
  src/workflow/tileoperationservice.cpp
  src/workflow/synthetictraceoperation.cpp
  src/workflow/petrophysatomoperation.cpp
  src/workflow/geostatatomoperation.cpp
  src/workflow/geostatatomcontract.cpp
  src/workflow/geostatatominputs.cpp
  src/workflow/depthconversionworkflow.cpp
  src/workflow/curveexpressionoperation.cpp
  src/workflow/agentcapabilityinspection.cpp
  src/workflow/agentmapdisplay.cpp
  src/workflow/agentmapobservation.cpp
  src/workflow/agentnavigation.cpp
  src/workflow/agentoperationdirectory.cpp
  src/workflow/agentwelldisplay.cpp
  src/workflow/agentwellsectiondisplay.cpp
  src/workflow/capabilitychatprotocol.cpp
  src/workflow/capabilitychatprotocol_native.cpp
  src/workflow/capabilitygateway.cpp
  src/workflow/capabilityhost.cpp
  src/workflow/capabilityhost_async.cpp
  src/workflow/capabilityhost_native.cpp
  src/workflow/capabilityhost_plan.cpp
  src/workflow/capabilityhost_plan_v2.cpp
  src/workflow/capabilitynativeoperation.cpp
  src/workflow/capabilitynativeplan.cpp
  src/workflow/capabilitynativeplan_v2.cpp
  src/workflow/capabilityoperationcontrol.cpp
  src/workflow/capabilityoperationeffects.cpp
  src/workflow/capabilityops.cpp
  src/workflow/capabilityplan.cpp
  src/workflow/capabilityplan_outputs.cpp
  src/workflow/capabilityplanexecution.cpp
  src/workflow/capabilitypublication.cpp
  src/workflow/capabilityrecovery.cpp
  src/workflow/capabilityrecovery_commit.cpp
  src/workflow/capabilityrecovery_discovery.cpp
  src/workflow/capabilityrecovery_external.cpp
  src/workflow/capabilityrecovery_query.cpp
  src/workflow/capabilityrecovery_read.cpp
  src/workflow/capabilityrecovery_worker.cpp
  src/workflow/capabilitysourcepublication.cpp
  src/workflow/capabilitytaskrunner.cpp
)

target_sources(paleo_workflow_capability_obj PRIVATE
  src/workflow/agentcapabilityinspection.h
  src/workflow/wellfaciesreplay.h
  src/workflow/wellfaciesagentrun.h
  src/workflow/wellclusteroperation.h
  src/workflow/unitonnxservice.h
  src/workflow/traceinversionoperation.h
  src/workflow/tileoperationservice.h
  src/workflow/synthetictraceoperation.h
  src/workflow/petrophysatomoperation.h
  src/workflow/geostatatomoperation.h
  src/workflow/geostatatomcontract.h
  src/workflow/geostatatominputs.h
  src/workflow/depthconversionworkflow.h
  src/workflow/curveexpressionoperation.h
  src/workflow/agentmapdisplay.h
  src/workflow/agentmapobservation.h
  src/workflow/agentnavigation.h
  src/workflow/agentoperationdirectory.h
  src/workflow/agentwelldisplay.h
  src/workflow/agentwellsectiondisplay.h
  src/workflow/capabilitygateway.h
  src/workflow/capabilityseismicjob.h
  src/workflow/capabilityhost.h
  src/workflow/capabilitynativeoperation.h
  src/workflow/capabilityplan.h
  src/workflow/capabilityplan_outputs.h
  src/workflow/capabilityplanexecution.h
  src/workflow/capabilityrecovery.h
  src/workflow/capabilitysourcepublication.h
  src/workflow/capabilitytaskrunner.h
  src/workflow/capabilityops_internal.h
  src/workflow/capabilitypublication_internal.h
  src/workflow/capabilityrecovery_internal.h
  src/workflow/nativecppadapter.h
  src/workflow/nativeinputs_facies.h
  src/workflow/nativeinputs_geostat.h
  src/workflow/nativeinputs_hztrack.h
  src/workflow/nativeinputs_inversion.h
  src/workflow/nativeinputs_wellsiting.h
  src/workflow/rastergeo_internal.h
)

target_include_directories(paleo_workflow_capability_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_workflow_capability_obj PUBLIC
    paleo_workflow_session
    paleo_workflow_tile
    paleo_workflow_project
    paleo_workflow_mapping_obj
    paleo_workflow_ops
    paleo_ai
    paleo_services_well
    paleo_services_seismic
    paleo_services_capability
    paleo_services_preview
    paleo_services_pythonruntime
    paleo_services_pythonanalysis
    paleo_qgis_map
    paleo_store
    paleo_domain
    paleo_io
    Qt6::Core
)

target_link_libraries(paleo_workflow INTERFACE paleo_workflow_capability)

# ==== merged from cmake/extra-qgis-edit.cmake ====
# P7：paleo_qgis_edit
# 只下行依赖 paleo_qgis_map；INTERFACE paleo_qgis 聚合。

add_library(paleo_qgis_edit INTERFACE)
add_library(paleo_qgis_edit_obj OBJECT)

target_sources(paleo_qgis_edit_obj PRIVATE
  src/qgis/qgiseditingservice.cpp
  src/qgis/qgistopologyguard.cpp
  src/qgis/qgisconstrainteditsession.cpp
  src/qgis/faciespartitioneditor.cpp
  src/qgis/faciesmapboundary.cpp
  src/qgis/topologygesture.cpp
)

target_sources(paleo_qgis_edit_obj PRIVATE
  src/qgis/qgiseditingservice.h
  src/qgis/qgistopologyguard.h
  src/qgis/qgisconstrainteditsession.h
  src/qgis/faciespartitioneditor.h
  src/qgis/faciesmapboundary.h
  # layereditrollback.h 属 paleo_qgis_map（P7 窄回滚接口），edit 经 PUBLIC 链入即可
  src/qgis/constraintcrs.h
  src/qgis/topologygesture.h
)

target_sources(paleo_qgis_gui_obj PRIVATE
  src/qgis/qgissnappingservice.cpp
  src/qgis/qgissnappingservice.h
  src/qgis/faciespartitiontool.cpp
  src/qgis/faciespartitiontool.h
  src/qgis/faciespartitiontoolfactory.h
)

target_include_directories(paleo_qgis_edit_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_qgis_edit_obj
  PUBLIC
    paleo_qgis_map_obj
    paleo_store
    paleo_domain
    Qt6::Core
)

target_link_libraries(paleo_qgis INTERFACE paleo_qgis_edit)

# ==== merged from cmake/extra-qgis-layout.cmake ====
# P7：paleo_qgis_layout
# 只下行依赖 paleo_qgis_map；INTERFACE paleo_qgis 聚合。

add_library(paleo_qgis_layout INTERFACE)
add_library(paleo_qgis_layout_obj OBJECT)

target_sources(paleo_qgis_layout_obj PRIVATE
  src/qgis/qgislayoutservice.cpp
  src/qgis/geologicalmaplayout.cpp
  src/qgis/layoutexport.cpp
  src/qgis/layoutexport_template.cpp
  src/qgis/horizonlayoutbatch.cpp
  src/qgis/standardelements.cpp
  src/qgis/mapbooklayout.cpp
)

target_sources(paleo_qgis_layout_obj PRIVATE
  src/qgis/qgislayoutservice.h
  src/qgis/geologicalmaplayout.h
  src/qgis/layoutexport.h
  src/qgis/horizonlayoutbatch.h
  src/qgis/standardelements.h
  src/qgis/mapbooklayout.h
  src/qgis/mapbookrender.h
)

target_include_directories(paleo_qgis_layout_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_qgis_layout_obj
  PUBLIC
    paleo_qgis_map_obj
    paleo_store
    paleo_io
    Qt6::Core
  PRIVATE
    Qt6::Widgets
    Qt6::PrintSupport
    Qt6::Svg
)

target_link_libraries(paleo_qgis INTERFACE paleo_qgis_layout)

# ==== merged from cmake/extra-ui-layout.cmake ====
# P8：paleo_ui_layout —— 布局设计师 / 地图册 UI（从 paleo_ui_shell 抽出）。
# 不链回 shell，避免新符号环；壳经 INTERFACE 伞消费本库。

add_library(paleo_ui_layout INTERFACE)
add_library(paleo_ui_layout_obj OBJECT)

target_sources(paleo_ui_layout_obj PRIVATE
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

target_sources(paleo_ui_layout_obj PRIVATE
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

target_include_directories(paleo_ui_layout_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_layout_obj PUBLIC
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

# ==== merged from cmake/extra-ui-edittools.cmake ====
# P8：paleo_ui_edittools —— 地图编辑工具条 / 顶点编辑（从 paleo_ui_shell 抽出）。
# undogrouprouter 已在 paleo_ui_common；本库不链回 shell。

add_library(paleo_ui_edittools INTERFACE)
add_library(paleo_ui_edittools_obj OBJECT)

target_sources(paleo_ui_edittools_obj PRIVATE
  src/ui/edittools/editingtoolbar.cpp
  src/ui/edittools/editingtoolbar_native.cpp
  src/ui/edittools/editingsnappingstrip.cpp
  src/ui/edittools/editingtoolbar_partition.cpp
  src/ui/edittools/editingtoolbar_shortcuts.cpp
  src/ui/edittools/editingtools.cpp
  src/ui/edittools/editingundostack.cpp
  src/ui/maptools/paleomaptools.cpp
  src/ui/maptools/paleoshapetools.cpp
)

target_sources(paleo_ui_edittools_obj PRIVATE
  src/ui/edittools/editingtoolbar.h
  src/ui/edittools/editingsnappingstrip.h
  src/ui/edittools/editingtools.h
  src/ui/edittools/editingundostack.h
  src/ui/maptools/paleomaptools.h
  src/ui/maptools/paleoshapetools.h
)

target_include_directories(paleo_ui_edittools_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_edittools_obj PUBLIC
    paleo_ui_shortcuts
    paleo_ui_common_obj
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_qgis_edit
    paleo_qgis_editing
    paleo_services_runtime
    paleo_domain
    paleo_store
    paleo_io
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_edittools)

# ==== merged from cmake/extra-algorithms-qgs.cmake ====
# P6：paleo_algorithms_qgs —— 依赖 Qgs 头的算法适配 TU。
# 纯数值核留 paleo_algorithms。QGIS 头经 paleo_deps→paleo_qgis_core_deps 提供，
# 不链 paleo_qgis STATIC，避免 paleo_algorithms_qgs ⇄ paleo_qgis ⇄ paleo_services 环。

add_library(paleo_algorithms_qgs INTERFACE)
add_library(paleo_algorithms_qgs_obj OBJECT)

target_sources(paleo_algorithms_qgs_obj PRIVATE
  src/algorithms/constraintbarriers.cpp
  src/algorithms/distancetransform.cpp
  src/algorithms/faciespolygonize.cpp
  src/algorithms/mincurvature.cpp
  src/algorithms/paleoalgorithms.cpp
  src/algorithms/processingspecs.cpp
  src/algorithms/singlefactor/constraintparse.cpp
  src/algorithms/singlefactor/localdirectionalgorithm.cpp
  src/algorithms/singlefactor/structuralalgorithm.cpp
  src/algorithms/specdrivenalgorithm.cpp
  src/algorithms/welldist.cpp
)

target_sources(paleo_algorithms_qgs_obj PRIVATE
  src/algorithms/constraintbarriers.h
  src/algorithms/paleoalgorithms.h
  src/algorithms/welldistance_internal.h
  src/algorithms/singlefactor/cartographicworkfile.h
  src/algorithms/singlefactor/singlefactor_internal.h
)

target_include_directories(paleo_algorithms_qgs_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_algorithms_qgs_obj
  PUBLIC
    paleo_algorithms
    paleo_domain
    paleo_deps
)

# 与 paleo_algorithms 并列进入 services 闭包（注册/Processing 适配）。
target_link_libraries(paleo_services INTERFACE paleo_algorithms_qgs)

# paleo-tests.cmake 在本 extra 之前 include，Processing/Qgs 适配测试当时只能登记
# 数值核库；目标创建后在这里补齐实际消费的 Qgs 适配库，不把依赖回灌进纯核。
foreach(_paleo_algorithms_qgs_test
    tst_algorithms
    tst_faciescoverage
    tst_algorithm_harness
    tst_algorithm_rasterout_crs
    tst_idw_hullclip_perf)
  if(TARGET ${_paleo_algorithms_qgs_test})
    target_link_libraries(${_paleo_algorithms_qgs_test} PRIVATE paleo_algorithms_qgs)
  endif()
endforeach()

# ==== merged from cmake/extra-crossplot-facies.cmake ====
# Crossplot / unsupervised facies. Existing module targets preserve layering.
# tst_cluster 已并入 #980 第十八批 tst_cluster_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algo_well_obj PRIVATE src/algorithms/cluster/cluster.cpp)
target_sources(paleo_services_core_obj PRIVATE src/services/crossplotsamples.cpp)
# tst_crossplot_samples 已并入 extra-services-runtime.cmake 的 #980 第四十五批 runner。
target_sources(paleo_qgis_gui_obj PRIVATE src/qgis/crossplotmaplink.cpp)
target_sources(paleo_app_obj PRIVATE src/app/crossplotcontroller.cpp)
set_tests_properties(tst_crossplot_perf PROPERTIES RUN_SERIAL TRUE)
add_paleo_test(tst_crossplot_controller LIBS paleo_app MODULE app)

# ==== merged from cmake/extra-evolution.cmake ====
# goal/sedimentary-evolution（方向35）— 沉积体系多期演化分析。
# 内核（algorithms/evolution 纯计算）+ 读取器（io）+ 编排（workflow）+
# 动览面板（ui）与测试集中在此；根 CMakeLists 模块表不改，清单只加本文件。
# evolution 是既有 algorithms 模块下的子目录（同 geostat 口径），不走
# scripts/new_module.sh。

# tst_evolution_kernel 已并入 #980 第二十批 tst_analysis_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algo_facies_obj PRIVATE
  src/algorithms/evolution/compare.cpp
)

target_sources(paleo_io_obj PRIVATE
  src/io/faciescoveragereader.cpp)
# P3h：ops 源已迁 paleo_workflow_ops
# P4c：源已迁出 paleo_ui
# extra-evolution.cmake 的 include 点在 add_paleo_test 定义之后（根
# CMakeLists 模块表区），测试可直接注册。
add_paleo_test(tst_evolution_workflow LIBS paleo_workflow paleo_io Qt6::Widgets MODULE workflow)
add_paleo_test(tst_evolutionplayer LIBS paleo_domain paleo_linkage paleo_qgis_map paleo_store paleo_ui_mapping paleo_ui_theme MODULE domain)

# ==== merged from cmake/extra-faultinterp.cmake ====
# goal/fault-interpretation — 断层解释数据框架与拾取工具
# 源文件/测试集中此处（根 CMakeLists 模块表并行方向期禁改；README 惯例）。

# 断层解释域模型（数据层）
# tst_faultset 已并入 #980 第十三批 tst_domain_batch，保留 ctest 逻辑名不变。
target_sources(paleo_domain_obj PRIVATE
  src/domain/faultset.cpp)

# FaultSet 工程持久化（metadata，project.sqlite fault_set 表）。
# 依赖补充：FaultSet 值类型在 paleo_domain（store→domain 无环：domain 是叶子）。
target_sources(paleo_store_obj PRIVATE
  src/metadata/faultsetstore.cpp)
target_link_libraries(paleo_store_obj PUBLIC paleo_domain)

# 断层解释编排（功能层）：undo 栈 + SelectionContext 联动 + 切割镜像层。
# 依赖补充：SelectionContext 在 paleo_linkage（DAG 无环：workflow→linkage→services）；
# QUndoStack 属 Qt6::Gui。
# P3d：seismic workflow 源已迁 paleo_workflow_seismic
target_link_libraries(paleo_workflow INTERFACE paleo_linkage Qt6::Gui)

# 断层管理面板 + 壳接线（视图层）
# P2f：seismic UI 残留已迁 paleo_ui_seismic
# ---- 测试 ----

# 模型：实体/棒/切割 CRUD、命名去重、JSON 往返、同断层多层位切割独立存取

# 存储：project.sqlite 往返、写队列注入、只读拒绝、坏 JSON 拒绝
# tst_faultsetstore 已并入 #980 第四批 tst_metadata_store_batch
#（cmake/paleo-tests.cmake），保留 ctest 逻辑名不变。

# 编排：原语逐拍 undo/redo、SelectionContext 载荷/回声、多层位切割独立
# 存取、写队列落盘重开、catalog fault 角色链接、切割镜像层

# 剖面 UI：IL 拾取落账+回显、时间切片拒拾、任意线身份稳定、联动高亮、
# 面板树/切割意图、保存重开全闭环还原（offscreen）
# paleo_ui_link_reason: 依赖 ui/faults/faultmanagerpanel（仍在裸 paleo_ui；剖面 dock 已在 seismic）
add_paleo_test(tst_faultsectionui LIBS paleo_linkage paleo_services_runtime paleo_services_seismic paleo_store paleo_ui_seismic paleo_workflow_seismic paleo_workflow
  SOURCES tests/linkage/tst_faultsectionui.cpp
  MODULE linkage
)

# ==== merged from cmake/extra-fault-surface.cmake ====
# goal/fault-surface — 断棒成面、断距与体域阻断。
# 源文件与测试集中在此。根 CMakeLists 的模块源列表不改；清单只加本文件。
# faultsurface 是既有 algorithms 模块下的子目录，不走 scripts/new_module.sh。

target_sources(paleo_algo_seismic_obj PRIVATE
  src/algorithms/faultsurface/faultsurface.cpp
  src/algorithms/faultsurface/worldsticksurface.cpp
)
# P3d：seismic workflow 源已迁 paleo_workflow_seismic
target_link_libraries(paleo_workflow INTERFACE paleo_algorithms)

# 成面几何、断距、剖面交线、体域阻断、100×200 墙钟。主体是功能断言，串行防抖动。
add_paleo_test(tst_faultsurface LIBS paleo_algorithms MODULE algorithms)
set_tests_properties(tst_faultsurface PROPERTIES RUN_SERIAL TRUE)


# C2a：faultsurfacerenderer → paleo_ui_seismic

# C3 第二撮：faultsurfacerenderer + 3D/剖面视口均在 paleo_ui_seismic
add_paleo_test(tst_faultsurfaceview LIBS paleo_ui_seismic MODULE ui_seismic)

# ==== merged from cmake/extra-geostat.cmake ====
# goal/geostat — 地质统计学方法包（变差函数 / 克里金 / SGS / 断层绕距）。
# 源文件与测试集中在此。根 CMakeLists 的模块源列表不改；清单只加本文件。
# geostat 是既有 algorithms 模块下的子目录（同 faultsurface 口径），
# 不走 scripts/new_module.sh。

target_sources(paleo_algo_geostat_obj PRIVATE
  src/algorithms/geostat/variogram.cpp
  src/algorithms/geostat/linsolve.cpp
  src/algorithms/geostat/kriging.cpp
  src/algorithms/geostat/sgs.cpp
  src/algorithms/geostat/sgs3.cpp
  src/algorithms/geostat/faultpath.cpp
  src/algorithms/geostat/crossvalidation.cpp # P4：LOO 自 workflow 抽出
)

# tst_geostat_variogram / tst_geostat_kriging / tst_geostat_sgs / tst_geostat_sgs3 /
# tst_geostat_faultpath 已并入 #980 第六批 tst_geostat_algorithms_batch
#（cmake/paleo-tests.cmake），ctest 逻辑名不变。sgs3 注记保留：三维点集入口
#（stratgrid IJK 格架消费）；2D 入口共享机件抽在 sgs_internal.h（detail），
# tst_geostat_sgs 同时守 2D 恒等面。
# 编排面：workflows.cpp 属根 CMakeLists 既有源（本方向只改内容不挂新源）；
# paleo_workflow→paleo_algorithms 链接由 extra-fault-surface.cmake 先例已建立。
# 性能：规模线性度比率门（TEST-02 禁绝对墙钟）；绝对门在 tst_geostat_realarea
#（PALEO_REAL_PROJECT_AREA env 门控真机口径）。

# ==== merged from cmake/extra-algorithm-registry.cmake ====
# issue-986 — Processing 算法契约单一元数据源。
# 源文件集中在此；根模块源列表不改（见 CMakeLists.txt「并行开发挂点」段）。

# ==== merged from cmake/extra-idw-hullclip.cmake ====
# perf/idw-hull — IDW 凸包裁剪 prepared GEOS 基准（paleo::algorithms::PreparedHull，实现在 paleoalgorithms.cpp）。
# 等价性功能断言在 tst_algorithms（preparedHullMatchesUnpreparedContains /
# constraintIdwHullClipPreparedIdentical）；这里只放墙钟对比，打 perf 标签
#（见 cmake/paleo-test-labels.cmake 的 _paleo_perf_tests）。
add_paleo_test(tst_idw_hullclip_perf LIBS paleo_algorithms paleo_algorithms_qgs paleo_qgis_core_deps Qt6::Widgets MODULE algorithms)

# ==== merged from cmake/extra-mapping.cmake ====
# cmake/extra-mapping.cmake — wave/mapping-editing 新增源文件/测试挂载点
#（CMakeLists.txt 模块表禁改，见 cmake/README.md）。

target_sources(paleo_qgis_map_obj PRIVATE
  src/qgis/topologicalindex.cpp
)
target_sources(paleo_qgis_gui_obj PRIVATE
  src/qgis/mapfeaturepicker.cpp
  src/qgis/mapfeatureselection.cpp
)

add_paleo_test(tst_mapping_async_explanation LIBS paleo_ai paleo_domain paleo_qgis_edit paleo_qgis_map paleo_services_runtime paleo_store paleo_ui_mapping paleo_workflow_aichat paleo_workflow_mapping paleo_workflow Qt6::Network MODULE ai)

# ==== merged from cmake/extra-p5-mapbook-delivery.cmake ====
# P5 mapbook-delivery（方向三：编图表达与成果交付）——井点数值表达与地图册
# 交付闭环。源文件与测试的唯一注册点（本任务独占，见
# .git/paleo-parallel-20261108/p5-mapbook-delivery-ownership.md）。
# P7：samplepointstyle 属 map（qgislayerservice 标注）；mapbookrender 属 layout。
target_sources(paleo_qgis_map_obj PRIVATE
  src/qgis/samplepointstyle.cpp   # P5-W1/W2：井点因子样点表达（井名+实际值双行标注）
)
target_sources(paleo_qgis_layout_obj PRIVATE
  src/qgis/mapbookrender.cpp      # P5-W6：地图册建版/渲染/销毁 facade（QGIS 实体不出封装层）
)


# ==== merged from cmake/extra-prediction-facies.cmake ====
# Prediction facies domain, bundled geological library and review panel.
target_sources(paleo_domain_obj PRIVATE src/domain/faciestaxonomy.cpp src/domain/faciescatalog.cpp src/domain/facieshierarchy.cpp src/domain/paleomapfacies.cpp src/domain/faciesconsistency.cpp src/domain/predictionevidence.cpp src/domain/interpretationevidence.cpp src/domain/receiptsemantics.cpp src/domain/evidenceconflict.cpp)  # paleomapfacies：现有古地理图微相补齐三级归属；faciesconsistency：facies-ux 4；receiptsemantics：G10b 跨算法统一回执；evidenceconflict：G06 多源冲突聚合
target_sources(paleo_qgis_map_obj PRIVATE
  src/qgis/faciesmaplegend.cpp
  src/qgis/facieshierarchyrenderer.cpp
  src/qgis/draftautosave.cpp
  src/qgis/mappingfeatureidentity.cpp
  src/qgis/composeattribution.cpp
)
target_sources(paleo_qgis_gui_obj PRIVATE
  src/qgis/mapcanvaslink.cpp
  src/qgis/evidencemapadapter.cpp
)
# P3h：ops 源已迁 paleo_workflow_ops
target_sources(paleo_store_obj PRIVATE src/metadata/mapsnapshot.cpp src/metadata/mapsnapshot.h)
target_sources(paleo_store_obj PRIVATE src/metadata/editsavejournal.cpp)
# P3f：mapping 编排已迁 paleo_workflow_mapping
target_link_libraries(paleo_qgis_map_obj PRIVATE paleo_domain)
# P3f：mapping 编排已迁 paleo_workflow_mapping
# 六个 facies/evidence 纯 domain 测试已并入 #980 第十批 tst_domain_batch，保留 ctest 逻辑名不变。


add_paleo_test(tst_composeattribution LIBS paleo_workflow Qt6::Widgets MODULE workflow)  # G03/G10a：图斑级冻结输入归因重放 + 融合/转面回执
add_paleo_test(tst_impactrecompute LIBS paleo_workflow Qt6::Widgets MODULE workflow)  # G05/G09：空间影响分析 + 受控重算闭环
add_paleo_test(tst_workbench_impactoutcome LIBS paleo_ui_mapping MODULE ui_mapping)  # #740：后台影响/对比终态文案
set_tests_properties(tst_workbench_impactoutcome PROPERTIES TIMEOUT 30)
# tst_evidenceindex（G08/G12 证据反向索引）已并入 extra-well-logset.cmake 的 #980 第四十四批 runner。
add_paleo_test(tst_mappingconstraintimportjob LIBS paleo_workflow Qt6::Widgets MODULE workflow)  # #978 批 2：约束导入作业组件窄依赖契约
# #980 第二十六批：5 个 MappingWorkbench 已抽离组件契约 QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 5 份
# paleo_workflow 静态闭包。合并资格已审计：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath
# 夹具依赖、perf/RUN_SERIAL 属性或自定义 main。`PALEO_SOURCE_DIR` 窄依赖源码闸
# 原样挂到 runner，保持四个消费测试的源码树判定不变。
# #978 收口：5 个工作台窄状态组件（各自拥有 generation 与状态容器）入既有 paleo_workflow_mapping_obj。
target_sources(paleo_wf_facies_obj PRIVATE
  src/workflow/mappingviewstate.h
  src/workflow/mappingviewstate.cpp
  src/workflow/mappinganalysisunitstate.h
  src/workflow/mappinganalysisunitstate.cpp
  src/workflow/mappingevidencestate.h
  src/workflow/mappingevidencestate.cpp
  src/workflow/mappingexplanationstate.h
  src/workflow/mappingexplanationstate.cpp
  src/workflow/mappingpredictionstate.h
  src/workflow/mappingpredictionstate.cpp
)

add_paleo_test_batch(tst_mapping_components_batch
  MODULE workflow
  LIBS paleo_workflow
  TESTS
    tst_mappingimpactanalyzer
    tst_mappingcomposeservice
    tst_mappingeditingversionservice
    tst_mappingpolygonizeservice
    tst_mappingevidenceindexsync
    tst_mappingreadcache
    tst_mappingviewstate
    tst_mappinganalysisunitstate
    tst_mappingevidencestate
    tst_mappingexplanationstate
    tst_mappingpredictionstate
  SOURCES
    tests/workflow/tst_mappingimpactanalyzer.cpp
    tests/workflow/tst_mappingcomposeservice.cpp
    tests/workflow/tst_mappingeditingversionservice.cpp
    tests/workflow/tst_mappingpolygonizeservice.cpp
    tests/workflow/tst_mappingevidenceindexsync.cpp
    tests/workflow/tst_mappingreadcache.cpp
    tests/workflow/tst_mappingviewstate.cpp
    tests/workflow/tst_mappinganalysisunitstate.cpp
    tests/workflow/tst_mappingevidencestate.cpp
    tests/workflow/tst_mappingexplanationstate.cpp
    tests/workflow/tst_mappingpredictionstate.cpp)
target_compile_definitions(tst_mapping_components_batch PRIVATE
  PALEO_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_paleo_test(tst_evidencee2e LIBS paleo_workflow Qt6::Widgets MODULE workflow)  # G14/G11：端到端场景 + 点击路径有界性与 BASELINE

add_paleo_test(tst_evidenceselection LIBS paleo_linkage paleo_qgis_map paleo_store paleo_ui_mapping paleo_ui_theme paleo_workflow_mapping
  SOURCES tests/linkage/tst_evidenceselection.cpp
  MODULE linkage
)
add_paleo_test(tst_evidencesourcevalidation LIBS paleo_workflow Qt6::Widgets
  SOURCES tests/workflow/tst_evidencesourcevalidation.cpp
  MODULE workflow
)

# ==== merged from cmake/extra-qgis-ui-deepening.cmake ====
# cmake/extra-qgis-ui-deepening.cmake — goal/qgis-ui-deepening-20261012 挂载点
#（CMakeLists.txt 模块表禁改，见 cmake/README.md）。
# B 任务（QGIS/UI 工作流深化）：层位状态一致性壳级回归
#（AppContext + PaleoMainWindow + attachWorkflows/attachMapping 真实壳）。

add_paleo_test(tst_shell_horizonstate LIBS paleo_app paleo_domain paleo_io paleo_linkage paleo_qgis_map paleo_store paleo_ui_data paleo_ui_edittools paleo_ui_shell MODULE app) # 伞式（app 面全栈，tst_shell_projectlifecycle 模式）

# ==== merged from cmake/extra-realization.cmake ====
# 方向 47：多 realization / 不确定性——集合契约（catalog）+ 逐像元统计核
#（algorithms）+ 编排（workflow）+ 面板/图签（ui）。源文件与测试集中在此，
# 根 CMakeLists 只登记本文件，不改模块源列表。

# tst_ensemblestats 已并入 #980 第二十批 tst_analysis_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_store_obj PRIVATE src/catalog/realizationset.cpp)
target_sources(paleo_algo_geostat_obj PRIVATE src/algorithms/ensemblestats.cpp)

# 契约：集合/成员寻址 round-trip + 缺号诚实面 + 缺键兼容（无 epoch bump）。
# tst_realizationset 已并入 #980 第四批 tst_metadata_store_batch
#（cmake/paleo-tests.cmake），保留 ctest 逻辑名不变。
# 统计核：合成成员场 → 均值/总体标准差/分位数逐像元收敛；带式与整幅 parity。

# P3h：ops 源已迁 paleo_workflow_ops
# P2j：mapping UI 源已迁 paleo_ui_mapping
# 编排：成员栅格→集合登记→统计派生→两集合差值 + provenance 断言。
# 面板：intent 信号参数/不重复发射、缺号/单成员诚实态、动画帧序。
add_paleo_test(tst_realizationpanel LIBS paleo_store paleo_ui_mapping MODULE store)

# #980 第三十四批：realization/raster workflow 两个 QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 2 份
# paleo_workflow 静态闭包。合并资格：测试类名唯一；helper 均在类内、函数局部
# 或 anonymous namespace；无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖、
# compile definitions、perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_realization_workflow_batch
  MODULE workflow
  LIBS paleo_workflow
  TESTS
    tst_realizationworkflow
    tst_rastergeo
  SOURCES
    tests/workflow/tst_realizationworkflow.cpp
    tests/workflow/tst_rastergeo.cpp)

# ==== merged from cmake/extra-p3-geostat-inputs.cmake ====
# P3/geostat-inputs — SGS 硬屏障真实消费与协克里金协变量跨 CRS 采样（2026-11-08）。
# 源与测试集中在此；公共清单只登记本文件。
#  - singlefactor/sgsbarrier：BarrierGrid → SgsBarrierInput 纯数据适配
#   （稳定重编号 + 引擎 consumedIds 透传），workflow 物化与算法测试共用。
#  - qgis/geostatcovariatesampler：协变量跨 CRS 局部采样（井位/格点同一实现）。
#  - 测试：隔断行为回归（tst_geostat_barrier_partition）、协变量采样跨 CRS
#   一致性（tst_geostat_covariate_sampling）。

target_sources(paleo_algo_singlefactor_obj PRIVATE
  src/algorithms/singlefactor/sgsbarrier.cpp
)

target_sources(paleo_qgis_map_obj PRIVATE
  src/qgis/geostatcovariatesampler.cpp)

# tst_geostat_barrier_partition 已并入 #980 第六批 tst_geostat_algorithms_batch
#（cmake/paleo-tests.cmake），ctest 逻辑名不变。

# ==== merged from cmake/extra-p3-factor-publication.cmake ====
# P3/factor-publication — 单因素与约束插值的单元身份和证据发布（2026-11-19）。
# 源与测试集中在此；公共清单只登记本文件。
#  - workflow/constraintanalysisidentity：引擎准备入口的稳定单元身份裁决
#   （DS 实体核验、成果键/约束界面键双语义、调用方父版本核验、Host constraint.idw
#   受信冻结上下文）。
#  - workflow/factorevidenceconfirmation：发布尾部「受管提交 vs 权威证据确认」
#   完成状态收口（复用幂等投影器；evidence_pending 持久化 + 定向重试）。
#  - 测试：tst_p3_factor_identity（单元身份/血缘矩阵）、tst_p3_factor_evidence
#   （证据确认/失败注入/幂等恢复）。
# P3f：mapping 编排已迁 paleo_workflow_mapping
add_paleo_test(tst_p3_factor_identity LIBS paleo_workflow paleo_qgis
  SOURCES tests/workflow/tst_p3_factor_identity.cpp
  MODULE workflow
)
add_paleo_test(tst_p3_factor_evidence LIBS paleo_workflow paleo_qgis
  SOURCES tests/workflow/tst_p3_factor_evidence.cpp
  MODULE workflow
)

# ==== merged from cmake/extra-surfaceops.cmake ====
# cmake/extra-surfaceops.cmake —— goal/gridding-surface-ops（网格化算法与面运算）
# 本方向新增源文件/测试的挂载点（见 CMakeLists.txt「并行开发挂点」段；
# 禁止直接改根 CMakeLists 的模块源列表）。

# gridsolver/rasteralgebra/surfacevolumes 已并入 #980 第十六批 tst_surface_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algo_geostat_obj PRIVATE
  src/algorithms/gridsolver.cpp       # 最小曲率/连续曲率张力样条网格化核 + 守卫 + CV
)
target_sources(paleo_algo_well_obj PRIVATE
  src/algorithms/rasteralgebra.cpp    # 栅格代数核（NaN 传播/零除→null 语义）
  src/algorithms/surfacevolumes.cpp   # 面间体积/基准面上方体积量算核
)

# P3f：mapping 编排已迁 paleo_workflow_mapping


target_sources(paleo_ui_shell_obj PRIVATE
  src/ui/dialogs/griddingdialog.cpp     # 网格化/面运算参数表 + 体积报告（视图件）
)


# ==== merged from cmake/extra-p5-edit-lifecycle.cmake ====
# P5 edit-lifecycle —— 约束编辑生命周期、复制身份与撤销一致性
#（docs/progress/p5-edit-lifecycle-20261119.md）。
# 新增测试的挂载点（见 CMakeLists.txt「并行开发挂点」段；不直接改根
# CMakeLists 的模块源列表）。生产代码改动全部落在既有文件，无新增源文件。

# P5 专属生命周期回归：单一撤销归属（#1009）、批量导入有界性（#1013）、
# 编辑器一次绑定（#1015）、失败分支一致性（#1017）、复制身份映射（#990）。
# 真实 GPKG + 生产 session starter + ClosureEditStack + 计数 oracle。
#（Paleo::paleo_data_service 同 tst_workflows：workflow 头面所需的链接集。）
add_paleo_test(tst_p5_edit_lifecycle LIBS paleo_workflow Qt6::Widgets MODULE workflow)
set_tests_properties(tst_p5_edit_lifecycle PROPERTIES TIMEOUT 600)

# ==== merged from cmake/extra-ui-cmdregistry.cmake ====
# UI 重设计 U0+U1（goal/ui-cmdregistry）——统一命令注册表 + 分派器 + 动作绑定。
# 设计：docs/designs/ui-command-registry.md。挂点约定见 cmake/README.md。
# P4b：commandspec → paleo_services_runtime

target_sources(paleo_workflow_capability_obj PRIVATE
  src/workflow/commanddispatcher.cpp      # 功能层：状态/触发/Compute→CapabilityGateway 桥
)

# tst_commandregistry（登记表自检）已并入 extra-services-runtime.cmake 的 #980 第四十五批 runner。
target_sources(paleo_qgis_map_obj PRIVATE
  src/qgis/commandlocatorfilter.cpp       # QGIS 封装：Ctrl+K 命令搜索过滤器（禁用带原因）
)
target_sources(paleo_ui_shell_obj PRIVATE
  src/ui/commandactionbinder.cpp          # 视图层：QAction ↔ 命令（route / mirror / native 三种绑定）
  src/ui/paleomainwindow_commands.cpp     # 视图层：主窗命令处理器（工程/视图）+ Ctrl+K 命令过滤器挂接
)
add_paleo_test(tst_commandshell LIBS paleo_app paleo_io paleo_qgis_map paleo_services_capability paleo_store paleo_ui_mapping paleo_ui_shell paleo_ui_shortcuts paleo_workflow_capability paleo_workflow_project MODULE app)                                                      # 真实主窗：入口全收编 + Ctrl+K + 源码闸
target_compile_definitions(tst_commandshell PRIVATE PALEO_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
if(TARGET paleo_lrelease)
  target_compile_definitions(tst_commandshell PRIVATE PALEO_TEST_HAS_TRANSLATIONS)
endif()

# ==== merged from cmake/extra-p6-map-save.cmake ====
# P6 地图版本保存保护与空间编辑增量历史。
# P3f：mapping 编排已迁 paleo_workflow_mapping
# P2j：mapping UI 源已迁 paleo_ui_mapping
add_paleo_test(tst_p6_mapsave LIBS paleo_workflow paleo_qgis_edit paleo_qgis_map paleo_services_runtime paleo_store paleo_ui_mapping paleo_workflow_mapping MODULE workflow)

# ==== merged from cmake/extra-c-workbench-commands.cmake ====
# C｜工作台命令资格、页面反馈与绑定生命周期（codex/paleo-c-workbench-commands-20261120）
# 新增源文件与专属测试挂点：单份动作目录、统一准入适配器与命令一致性回归。
# P4：mapping/workbench 源已迁 paleo_ui_mapping

add_paleo_test(tst_c_workbench_commands LIBS paleo_ai paleo_io paleo_linkage paleo_qgis_map paleo_services_preview paleo_store paleo_ui_common paleo_ui_data paleo_ui_mapping paleo_ui_shell paleo_workflow_capability paleo_workflow_dataops paleo_workflow_mapping paleo_workflow_ops MODULE ai)

