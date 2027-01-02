# Consolidated modular domain manifest: extra-domain-stratigraphy.cmake
# ==== merged from cmake/extra-ui-wellsection.cmake ====
# E8-1：paleo_ui_wellsection —— 连井剖面 + 地层对比中央视图（方案 B）生产 STATIC 切分。
# 只改 CMake 归属，不挪 src/ui/wellsection/** / pages/stratigraphysectionview* 目录。
# 语义对照：复制 paleo_ui_seismic / paleo_ui_theme 的「主库 PUBLIC 链子库」模式；
# **不要**套用 paleo_batchjobpanel「故意不进 app」的实验旁路。
# 依据：docs/planning/E8_PALEO_UI_WELLSECTION_RFC.md（#1189）；前置 E8-0b（#1192）。
#
# 失败排查（E10 精神）：若 configure/链接后 wellsection 符号缺失或增量仍整库重链 paleo_ui，
# 下一条命令（在构建目录）：
#   ninja -t explain paleo_ui_wellsection
#   ninja -t targets all | rg 'paleo_ui_(wellsection|theme|icons|notify|patterns|seismic)'
#   nm -C libpaleo_ui_icons.a | rg 'PaleoIcons::'
#   nm -C libpaleo_ui_notify.a | rg 'PaleoNotify::'
#   nm -C libpaleo_ui_patterns.a | rg 'PatternCatalog::'
#   python tools/check_module_sources.py --check
#   python tools/check_layering.py --link-audit
# 核对 W/E/M/D 挂点是否仍有 wellsection*|stratigraphysectionview* 漏挂在裸 paleo_ui；
# Icons/Notify/PatternCatalog 缺失则先查 E8-0b 公共小件是否进入链接闭包。

add_library(paleo_ui_wellsection INTERFACE)
add_library(paleo_ui_wellsection_obj OBJECT)

target_sources(paleo_ui_wellsection_obj PRIVATE
  # ---- W 原 extra-wellsection.cmake（paleomainwindow_wellsection 留 paleo_ui）----
  src/ui/wellsection/wellsectionstyle.cpp
  src/ui/wellsection/wellsectionscene.cpp
  src/ui/wellsection/wellsectionscene_columns.cpp
  src/ui/wellsection/wellsectionscene_images.cpp
  src/ui/wellsection/wellsectionscene_seismicgap.cpp
  src/ui/wellsection/wellsectionscene_faults.cpp
  src/ui/wellsection/wellsectionpanel.cpp
  src/ui/wellsection/wellsectionview.cpp
  src/ui/wellsection/wellsectionpanel_preferences.cpp
  src/ui/wellsection/wellsectiondialogs.cpp
  src/ui/wellsection/fencewidget.cpp
  src/ui/wellsection/fenceview.cpp
  # ---- E 原 extra-section-horizons.cmake（C2a 曾明确把本 TU 留 paleo_ui；E8-1 并入子库）----
  src/ui/wellsection/wellsection_horizons.cpp
  # ---- M 原 extra-m2-agent-wellsection-display-atoms.cmake（adapter/主窗粘合留 paleo_ui）----
  src/ui/wellsection/wellsection_agentdisplay.h
  src/ui/wellsection/wellsection_agentdisplay.cpp
  src/ui/wellsection/wellsection_agentdisplay_ops.cpp
  src/ui/wellsection/wellsection_agentdisplay_inspect.cpp
  # ---- D 原 extra-data-service.cmake（stratigraphypage* 页壳留 paleo_ui）----
  src/ui/pages/stratigraphysectionview.cpp
  src/ui/pages/stratigraphysectionview.h
  src/ui/pages/stratigraphysectionview_overlay.cpp
  src/ui/pages/stratigraphysectionview_links.cpp
)

# 显式挂常见 Q_OBJECT 头，避免 AUTOMOC 漏扫（与 C2a / agent 头挂法一致）。
target_sources(paleo_ui_wellsection_obj PRIVATE
  src/ui/wellsection/wellsectionscene.h
  src/ui/wellsection/wellsectionpanel.h
  src/ui/wellsection/wellsectionview.h
  src/ui/wellsection/fencewidget.h
  src/ui/wellsection/fenceview.h
  src/ui/wellsection/wellsectiondialogs.h
)


# P2g：从 paleo_ui 吸干的 wellsection agent adapter + 壳粘合
target_sources(paleo_ui_wellsection_obj PRIVATE
  src/ui/agentwellsectiondisplayadapter.cpp
  src/ui/agentwellsectiondisplayadapter.h
  src/ui/agentwellsectiondisplayadapter_ops.cpp
)
target_include_directories(paleo_ui_wellsection_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

# 链接：公共小件（E8-0b）+ 下层功能层。禁止链回 paleo_ui（防环）。
# 跨域地震头（colormap/horizons）均为 inline / 无 Q_OBJECT → 无需链 paleo_ui_seismic。
# paleo_linkage：fence/panel 引用 SelectionContext（非 inline）。
target_link_libraries(paleo_ui_wellsection_obj PUBLIC
    paleo_ui_common_obj
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_patterns
    paleo_ui_deps
    paleo_workflow_seismic
    paleo_services_well
    paleo_services_projectdata
    paleo_domain
    paleo_store
    paleo_linkage
)

# 生产切分：子库必须进入应用链接闭包（经 paleo_ui → paleo_app）。
target_link_libraries(paleo_ui INTERFACE paleo_ui_wellsection)

# Icons/Notify/PatternCatalog/Theme 已迁公共子库（E8-0b + C2a-theme）：C3/E8-2 只链
# 适配器/页壳 ⇄ wellsection 符号」的剩余静态环。不写
# target_link_libraries(paleo_ui_wellsection ... paleo_ui)，CMake 目标图无环。
# 只挂在 paleo_ui 上；挂到子库会触发「SOURCES 依赖自身」。

# ==== merged from cmake/extra-ui-wellcomposite.cmake ====
# P2：paleo_ui_wellcomposite —— 单井综合柱状图 UI 生产 STATIC 切分。
# 只改 CMake 归属，不挪 src/ui/wellcomposite/** 目录；壳侧主窗粘合仍留 paleo_ui。
# patterncatalog/trackpatterns 仍留 paleo_ui_patterns。

add_library(paleo_ui_wellcomposite INTERFACE)
add_library(paleo_ui_wellcomposite_obj OBJECT)

target_sources(paleo_ui_wellcomposite_obj PRIVATE
  # ---- 原 paleo-modules-ui.cmake ----
  src/ui/wellcomposite/wellcompositetrack.cpp
  src/ui/wellcomposite/trackcolumns.cpp
  src/ui/wellcomposite/trackcurves.cpp
  src/ui/wellcomposite/trackcurves_vista.cpp
  src/ui/wellcomposite/trackvista_interp.cpp
  src/ui/wellcomposite/trackvista_array.cpp
  src/ui/wellcomposite/trackcompound.cpp
  src/ui/wellcomposite/wellcompositecanvas.cpp
  src/ui/wellcomposite/compositeheader.cpp
  src/ui/wellcomposite/compositebody.cpp
  src/ui/wellcomposite/wellcompositepanel.cpp
  src/ui/wellcomposite/wellcompositeview.cpp
  src/ui/wellcomposite/wellheaderbanner.cpp
  src/ui/wellcomposite/wellcompositeinspectorwidget.cpp
  src/ui/wellcomposite/panelsetup.cpp
  src/ui/wellcomposite/paneldata.cpp
  src/ui/wellcomposite/paneltracks.cpp
  src/ui/wellcomposite/panelvista.cpp
  src/ui/wellcomposite/panelfacieschrome.cpp
  src/ui/wellcomposite/paneldepth.cpp
  src/ui/wellcomposite/paneledit.cpp
  src/ui/wellcomposite/curveconfigdialog.cpp
  src/ui/wellcomposite/wellpositionlegendwidget.cpp
  # ---- 原 extra-wellcomposite.cmake ----
  src/ui/wellcomposite/panelpreviewchrome.cpp
  src/ui/wellcomposite/trackregistry.cpp
  src/ui/wellcomposite/trackops.cpp
  src/ui/wellcomposite/standardcurvetracks.cpp
  src/ui/wellcomposite/defaultlayout.cpp
  src/ui/wellcomposite/vistatemplates.cpp
  src/ui/wellcomposite/wellcompositestore.cpp
  src/ui/wellcomposite/hiddentrackbar.cpp
  src/ui/wellcomposite/trackconfigdialog.cpp
  src/ui/wellcomposite/depthtools.cpp
  src/ui/wellcomposite/intervalstatistics.cpp
  src/ui/wellcomposite/editstack.cpp
  src/ui/wellcomposite/editsession.cpp
  src/ui/wellcomposite/topseditor.cpp
  src/ui/wellcomposite/intervaleditor.cpp
  src/ui/wellcomposite/stratassignment.cpp
  src/ui/wellcomposite/chronostratcolors.cpp
  src/ui/wellcomposite/exportengine.cpp
  src/ui/wellcomposite/depthtransform.cpp
  src/ui/wellcomposite/multiwellview.cpp
  # ---- 原 extra-deepen-d / extra-data-service / extra-k2 ----
  src/ui/wellcomposite/derivedsink.cpp
  src/ui/wellcomposite/multiwellview_range.cpp
  src/ui/wellcomposite/panelagentdisplay.cpp
  src/ui/wellcomposite/panelagentdisplay_persist.cpp
)

target_sources(paleo_ui_wellcomposite_obj PRIVATE
  src/ui/wellcomposite/editstack.h
  src/ui/wellcomposite/wellcompositepanel.h
  src/ui/wellcomposite/wellcompositeview.h
  src/ui/wellcomposite/wellheaderbanner.h
  src/ui/wellcomposite/wellcompositeinspectorwidget.h
  src/ui/wellcomposite/multiwellview.h
  src/ui/wellcomposite/stratassignment.h
  src/ui/wellcomposite/wellcompositecanvas.h
  src/ui/wellcomposite/derivedsink.h
  src/ui/wellcomposite/hiddentrackbar.h
  src/ui/wellcomposite/depthtools.h
  src/ui/wellcomposite/trackconfigdialog.h
  src/ui/wellcomposite/curveconfigdialog.h
  src/ui/wellcomposite/intervaleditor.h
  src/ui/wellcomposite/editsession.h
  src/ui/wellcomposite/wellpositionlegendwidget.h
)


# P4c：巨库吸干（welltops 对话框已独立至 paleo_ui_welltops_obj 并迁入 paleo_plugin_wells）
target_sources(paleo_ui_wellcomposite_obj PRIVATE
  src/ui/crossplot/crossplotpanel.cpp
  src/ui/crossplot/crossplotview.cpp
)
target_sources(paleo_ui_wellcomposite_obj PRIVATE
  src/ui/crossplot/crossplotpanel.h
  src/ui/crossplot/crossplotview.h
)

# PR-4.2：井分层编辑器 UI 独立子库，运行时归 paleo_plugin_wells，单测经 INTERFACE 链接 OBJECT。
add_library(paleo_ui_welltops INTERFACE)
add_library(paleo_ui_welltops_obj OBJECT
  src/ui/welltops/welltopseditordialog.cpp
  src/ui/welltops/welltopsmergedialog.cpp
  src/ui/welltops/welltopseditordialog.h
  src/ui/welltops/welltopsmergedialog.h
)
set_target_properties(paleo_ui_welltops_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(paleo_ui_welltops_obj PRIVATE PALEO_CORE_SHARED_BUILD=1)
target_include_directories(paleo_ui_welltops_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_welltops_obj PUBLIC
  paleo_ui_theme
  paleo_ui_icons
  paleo_ui_notify
  paleo_ui_deps
  paleo_workflow_ops
  paleo_domain
  paleo_store
  Qt6::Widgets
)
target_sources(paleo_ui_welltops INTERFACE $<TARGET_OBJECTS:paleo_ui_welltops_obj>)
target_link_libraries(paleo_ui_welltops INTERFACE
  paleo_ui_theme
  paleo_ui_icons
  paleo_ui_notify
  paleo_ui_deps
  paleo_workflow_ops
  paleo_domain
  paleo_store
  Qt6::Widgets
)
target_include_directories(paleo_ui_wellcomposite_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_wellcomposite_obj PUBLIC
    paleo_ui_common_obj
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_patterns
    paleo_ui_deps
    paleo_workflow_ops
    paleo_services_well
    paleo_services_preview
    paleo_domain
    paleo_store
    paleo_linkage
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_wellcomposite)

# ==== merged from cmake/extra-ui-stratigraphy.cmake ====
# P2i：paleo_ui_stratigraphy —— 地层对比/correlation UI 生产 STATIC 切分。
# 叶子面板：不引入新 RESCAN。

# Shell-shared stratigraphy widgets (remain in paleo_domain_ui_wells for PaleoMainWindow map toolbar & bottom tabs).
add_library(paleo_ui_stratigraphy_shared INTERFACE)
add_library(paleo_ui_stratigraphy_shared_obj OBJECT
  src/ui/correlation/petrophyspanel.cpp
  src/ui/correlation/petrophyspanel.h
  src/ui/subintervalselectorbar.cpp
  src/ui/subintervalselectorbar_wrap.cpp
  src/ui/subintervalselectorbar.h
)
target_include_directories(paleo_ui_stratigraphy_shared_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_stratigraphy_shared_obj PUBLIC
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_services_stratigraphy
    paleo_linkage
    paleo_store
    paleo_domain
    Qt6::Widgets
)
target_link_libraries(paleo_ui INTERFACE paleo_ui_stratigraphy_shared)

# PR-4.1: Stratigraphy correlation page & views owned by paleo_plugin_stratigraphy;
# tests link paleo_ui_stratigraphy INTERFACE ($<TARGET_OBJECTS:...>) directly (extra-vdb.cmake pattern).
add_library(paleo_ui_stratigraphy INTERFACE)
add_library(paleo_ui_stratigraphy_obj OBJECT)
set_target_properties(paleo_ui_stratigraphy_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(paleo_ui_stratigraphy_obj PRIVATE PALEO_CORE_SHARED_BUILD=1)

target_sources(paleo_ui_stratigraphy_obj PRIVATE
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
  src/ui/pages/stratigraphyresultplot.h
  src/ui/sequenceframeworkcolumn.cpp
  src/ui/sequenceframeworkcolumn.h
  src/ui/sequenceframeworkpanel.cpp
  src/ui/sequenceframeworkpanel.h
  src/ui/workspace/stratigraphycorrview.cpp
  src/ui/workspace/stratigraphycorrview.h
)
target_include_directories(paleo_ui_stratigraphy_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_stratigraphy_obj PUBLIC
    paleo_ui_wellsection_obj
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_workflow_stratigraphy_obj
    paleo_linkage
    paleo_services_preview
    paleo_store
    paleo_domain
    Qt6::Widgets
)
target_sources(paleo_ui_stratigraphy INTERFACE $<TARGET_OBJECTS:paleo_ui_stratigraphy_obj>)
target_link_libraries(paleo_ui_stratigraphy INTERFACE
    paleo_ui_wellsection
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_workflow_stratigraphy
    paleo_linkage
    paleo_services_preview
    paleo_store
    paleo_domain
    Qt6::Widgets
)

# ==== merged from cmake/extra-workflow-stratigraphy.cmake ====
# E7 第一刀：paleo_workflow_stratigraphy —— 对比组（stratigraphy*）生产 STATIC 切分。
# 只改 CMake 归属，不挪 src/workflow/stratigraphy* 目录；不改产品行为。
# 语义对照：复制 paleo_workflow_{results,tile,unitonnx} 的「子库只链下层 → 主库
# PUBLIC 链子库」模式；**不要**套用 paleo_batchqueue「故意不进 app」的实验旁路。
# 依据：docs/planning/E7_WORKFLOW_SPLIT_RFC.md（#1190）。
#
# 失败排查（E10 精神）：若 configure/链接后对比组符号缺失或增量仍整库重链 paleo_workflow，
# 下一条命令（在构建目录）：
#   ninja -t explain paleo_workflow_stratigraphy
#   ninja -t targets all | rg 'paleo_workflow_stratigraphy'
#   python tools/check_module_sources.py --check
#   python tools/check_layering.py --link-audit
# 核对挂点是否仍有 stratigraphy*workflow|webadapter|sectionlinks|geometry 漏挂在裸 paleo_workflow。

add_library(paleo_workflow_stratigraphy INTERFACE)
add_library(paleo_workflow_stratigraphy_obj OBJECT)

target_sources(paleo_workflow_stratigraphy_obj PRIVATE
  # ---- A 原 extra-data-service.cmake ----
  src/workflow/stratigraphyworkflow.cpp
  src/workflow/stratigraphyworkflow_edit.cpp
  src/workflow/stratigraphyworkflow_versions.cpp
  src/workflow/stratigraphygeometry.cpp
  src/workflow/stratigraphyworkflow_settings.cpp
  src/workflow/stratigraphyworkflow_templates.cpp
  src/workflow/stratigraphyworkflow_preview.cpp
  # ---- B 原 extra-stratigraphy-web.cmake ----
  src/workflow/stratigraphywebadapter.cpp
  src/workflow/stratigraphywebadapter_anchor.cpp
  src/workflow/stratigraphysectionlinks.cpp
  src/workflow/stratigraphywebworkflow.cpp
  src/workflow/stratigraphyworkflow_web.cpp
  src/workflow/stratigraphyworkflow_seqref.cpp
  src/workflow/stratigraphyworkflow_sequence.cpp
  src/workflow/stratigraphyworkflow_crosswell.cpp
)

# 显式挂 Q_OBJECT 头，避免 AUTOMOC 漏扫（与 C2a / 既有 agent 头挂法一致）。
target_sources(paleo_workflow_stratigraphy_obj PRIVATE
  src/workflow/stratigraphyworkflow.h
  src/workflow/stratigraphywebworkflow.h
)

target_sources(paleo_workflow_stratigraphy_obj PRIVATE
  src/workflow/stratigraphywebadapter_internal.h
  src/workflow/stratigraphywebanchor.h
  src/workflow/stratigraphyworkflow_state.h
)
target_include_directories(paleo_workflow_stratigraphy_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

# 子库只链下层：services / algorithms / io / store / domain / vendor。
# 禁止链回 paleo_workflow（防环；C2a PaleoTheme 教训）。
# paleo_domain：头/源 include domain/*；paleo_store：catalog/*；paleo_io：areamodel。
set_target_properties(paleo_workflow_stratigraphy_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(paleo_workflow_stratigraphy_obj PRIVATE PALEO_CORE_SHARED_BUILD=1)
target_link_libraries(paleo_workflow_stratigraphy_obj PUBLIC
    paleo_services_preview
    paleo_services_stratigraphy
    paleo_services_stratigraphy_edit_obj
    paleo_services_well
    paleo_algorithms
    paleo_io
    paleo_store
    paleo_domain
    Paleo::paleo_data_service
    Paleo::paleo_stratigraphy_service
    Qt6::Core
)
target_sources(paleo_workflow_stratigraphy INTERFACE $<TARGET_OBJECTS:paleo_workflow_stratigraphy_obj>)
target_link_libraries(paleo_workflow_stratigraphy INTERFACE
    paleo_services_preview
    paleo_services_stratigraphy
    paleo_services_stratigraphy_edit
    paleo_services_well
    paleo_algorithms
    paleo_io
    paleo_store
    paleo_domain
    Paleo::paleo_data_service
    Paleo::paleo_stratigraphy_service
    Qt6::Core
)

# ==== merged from cmake/extra-services-well.cmake ====
# P4c：paleo_services_well —— 测井/曲线/岩相/井簇服务生产 STATIC 切分。

add_library(paleo_services_well INTERFACE)
add_library(paleo_services_well_obj OBJECT)

target_sources(paleo_services_well_obj PRIVATE
  src/services/areawellchart.cpp
  src/services/areawellmetadata.cpp
  src/services/curveexpressioncompiler.cpp
  src/services/curveexpressioncontract.cpp
  src/services/curveexpressioninputs.cpp
  src/services/curveexpressionplan.cpp
  src/services/curveexpressionread.cpp
  src/services/curveexpressionresult.cpp
  src/services/curveexpressionsnapshot.cpp
  src/services/petrophysatomcontract.cpp
  src/services/petrophysatominputs.cpp
  src/services/petrophysatomplan.cpp
  src/services/petrophysatomresult.cpp
  src/services/petrophyscomputeservice.cpp
  src/services/petrophyscomputeservice_registration.cpp
  src/services/sectionwellgeometry.cpp
  src/services/wellclustercontract.cpp
  src/services/wellclusterinputs.cpp
  src/services/wellclustermodel.cpp
  src/services/wellclusterplan.cpp
  src/services/wellclusterresult.cpp
  src/services/wellfaciesinputinspection.cpp
  src/services/wellfaciesinputplan.cpp
  src/services/wellfaciesinputplan_refs.cpp
  src/services/wellfaciesinputstore.cpp
  src/services/welllogset.cpp
  src/services/wellpathpositions.cpp
  src/services/wellpredictioninput.cpp
  src/services/wellreadiness.cpp
  src/services/wellsectioncorrelation.cpp
  src/services/welltracksource.cpp
)

target_sources(paleo_services_well_obj PRIVATE
  src/services/areawellchart.h
  src/services/areawellmetadata.h
  src/services/curveexpressioncompiler.h
  src/services/curveexpressioncontract.h
  src/services/curveexpressioninputs.h
  src/services/curveexpressionresult.h
  src/services/curveexpressionsnapshot.h
  src/services/petrophysatomcontract.h
  src/services/petrophysatominputs.h
  src/services/petrophysatomresult.h
  src/services/petrophyscomputeservice.h
  src/services/sectionwellgeometry.h
  src/services/wellclustercontract.h
  src/services/wellclusterinputs.h
  src/services/wellclustermodel.h
  src/services/wellclusterresult.h
  src/services/wellfaciesinputplan.h
  src/services/wellfaciesinputstore.h
  src/services/welllogset.h
  src/services/wellpathpositions.h
  src/services/wellpredictioninput.h
  src/services/wellreadiness.h
  src/services/wellsectioncorrelation.h
  src/services/welltracksource.h
)


# P4b：巨库吸干
target_sources(paleo_services_well_obj PRIVATE
  src/services/faciesclassificationservice.cpp
  src/services/faciestraining.cpp
  src/services/sandratiofromlogs.cpp
)
target_sources(paleo_services_well_obj PRIVATE
  src/services/faciesclassificationservice.h
  src/services/faciestraining.h
  src/services/sandratiofromlogs.h
  src/services/agentwelldisplayaccess.h
  src/services/agentwellsectiondisplayaccess.h
  src/services/petrophysatom_internal.h
  src/services/wellcluster_internal.h
)
target_include_directories(paleo_services_well_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_well_obj PUBLIC
    paleo_services_artifactreader
    paleo_services_capability
    paleo_services_toolresults
    paleo_services_core
    paleo_services_runtime
    paleo_io
    paleo_store
    paleo_domain
    paleo_algorithms
    Qt6::Core
)

target_link_libraries(paleo_services INTERFACE paleo_services_well)

# ==== merged from cmake/extra-services-stratigraphy.cmake ====
# P4d：paleo_services_stratigraphy —— 地层服务生产 STATIC 切分。

add_library(paleo_services_stratigraphy INTERFACE)
add_library(paleo_services_stratigraphy_obj OBJECT)

target_sources(paleo_services_stratigraphy_obj PRIVATE
  src/services/analysisunitcontext.cpp
  src/services/stratigraphicsubintervals.cpp
  src/services/stratigraphymodel.cpp
  src/services/subintervalfactors.cpp
)

target_sources(paleo_services_stratigraphy_obj PRIVATE
  src/services/analysisunitcontext.h
  src/services/stratigraphicsubintervals.h
  src/services/stratigraphymodel.h
  src/services/subintervalfactors.h
)

# PR-4.1: Stratigraphy edit/export services owned by paleo_plugin_stratigraphy;
# tests link via paleo_services_stratigraphy_edit INTERFACE ($<TARGET_OBJECTS:...>).
add_library(paleo_services_stratigraphy_edit INTERFACE)
add_library(paleo_services_stratigraphy_edit_obj OBJECT
  src/services/stratigraphyediting.cpp
  src/services/stratigraphyediting.h
  src/services/stratigraphyexport.cpp
  src/services/stratigraphyexport.h
)
set_target_properties(paleo_services_stratigraphy_edit_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(paleo_services_stratigraphy_edit_obj PRIVATE PALEO_CORE_SHARED_BUILD=1)
target_include_directories(paleo_services_stratigraphy_edit_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_services_stratigraphy_edit_obj PUBLIC
    paleo_domain
    paleo_store
    paleo_io
    paleo_algorithms
    Qt6::Core
)
target_sources(paleo_services_stratigraphy_edit INTERFACE $<TARGET_OBJECTS:paleo_services_stratigraphy_edit_obj>)
target_link_libraries(paleo_services_stratigraphy_edit INTERFACE
    paleo_domain
    paleo_store
    paleo_io
    paleo_algorithms
    Qt6::Core
)

target_include_directories(paleo_services_stratigraphy_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_stratigraphy_obj PUBLIC
    paleo_domain
    paleo_store
    paleo_io
    paleo_algorithms
    Qt6::Core
)

target_link_libraries(paleo_services INTERFACE paleo_services_stratigraphy)

# ==== merged from cmake/extra-well-logtext.cmake ====
# Strict text and comprehensive SpreadsheetML adapters into WellLogRead.
# #1027：这些是纯格式适配器，编入可独立链接的 paleo_io_parse。
target_sources(paleo_io_parse_obj PRIVATE
  src/io/welllogtext.h
  src/io/welllogtext_internal.h
  src/io/welllogtext.cpp
  src/io/welllogtext_convert.cpp
  src/io/welllogtext_xml.cpp)
add_paleo_test(tst_welllogtext LIBS paleo_io_parse MODULE io_parse)

# ==== merged from cmake/extra-well-facies.cmake ====
# tst_wellref 已并入 #980 第十二批 tst_domain_batch，保留 ctest 逻辑名不变。
target_sources(paleo_domain_obj PRIVATE src/domain/welllogfacies.cpp src/domain/wellfaciescontract.cpp src/domain/wellref.cpp
  src/domain/wellfaciesrequest.cpp src/domain/wellfaciesrequest_schema.cpp)
add_paleo_test(tst_wellfaciesagent LIBS paleo_app MODULE app)
target_sources(paleo_ai_obj PRIVATE src/ai/wellfaciesservice.cpp src/ai/wellfaciesservice_frozen.cpp src/ai/wellfacieskeystore.cpp)
target_include_directories(paleo_ai_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
# P4c：well 源已迁 paleo_services_well
target_link_libraries(paleo_ai_obj PUBLIC paleo_domain Qt6::Network)
# The optional keychain support uses the application dependency prefix.
find_package(Qt6Keychain CONFIG QUIET NO_DEFAULT_PATH
  PATHS "${PALEO_DEPENDENCY_PREFIX}" "${PALEO_DEPENDENCY_PREFIX}/apps/qt6")
if(TARGET Qt6Keychain::Qt6Keychain)
  paleo_require_dependency_import(Qt6Keychain::Qt6Keychain)
  target_link_libraries(paleo_ai_obj PRIVATE Qt6Keychain::Qt6Keychain)
  target_compile_definitions(paleo_ai_obj PRIVATE PALEO_HAVE_QTKEYCHAIN)
elseif(PALEO_DEB_PREFIX)
  message(FATAL_ERROR "The locked deb closure is missing Qt6Keychain development metadata")
else()
  message(STATUS "Well facies API key storage uses the private configuration file")
endif()
# P3h：ops 源已迁 paleo_workflow_ops
add_paleo_test(tst_wellfacies LIBS paleo_ai paleo_domain paleo_io_parse paleo_linkage paleo_services_runtime paleo_services_stratigraphy paleo_store paleo_ui_theme paleo_ui_wellcomposite paleo_workflow_ops paleo_io MODULE ai)
# 预测专项（安全）：测井相服务缺省地址只允许构建期注入（打包机本地
# -DPALEO_WELL_FACIES_DEFAULT_URL=...），不入库；API 密钥从不内置。
set(PALEO_WELL_FACIES_DEFAULT_URL "" CACHE STRING "Optional build-time default well-facies service URL (no credentials)")
option(PALEO_WELL_FACIES_DEFAULT_ALLOW_HTTP "Allow cleartext http for the build-time default well-facies URL" OFF)
if(PALEO_WELL_FACIES_DEFAULT_URL)
  target_compile_definitions(paleo_ai_obj PRIVATE PALEO_WELL_FACIES_DEFAULT_URL="${PALEO_WELL_FACIES_DEFAULT_URL}")
  if(PALEO_WELL_FACIES_DEFAULT_ALLOW_HTTP)
    target_compile_definitions(paleo_ai_obj PRIVATE PALEO_WELL_FACIES_DEFAULT_ALLOW_HTTP)
  endif()
endif()

# ==== merged from cmake/extra-stratigraphy-web.cmake ====
# Stratigraphy Web-compatible numeric kernel and golden tests.
target_sources(paleo_store_obj PRIVATE src/metadata/stratigraphywebstore.cpp)
# stratigraphy web/adapter/crosswell workflow 源已迁 paleo_workflow_stratigraphy
# （见 cmake/extra-workflow-stratigraphy.cmake / E7）。
# P2i：stratigraphy UI 源已迁 paleo_ui_stratigraphy
target_sources(paleo_algo_well_obj PRIVATE
  src/algorithms/stratigraphy/resample.cpp
  src/algorithms/stratigraphy/filters.cpp
  src/algorithms/stratigraphy/interpolation.cpp
  src/algorithms/stratigraphy/normalize.cpp
  src/algorithms/stratigraphy/dtw.cpp
  src/algorithms/stratigraphy/pace_direction.cpp
  src/algorithms/stratigraphy/clustering.cpp
  src/algorithms/stratigraphy/spatial_partition.cpp
  src/algorithms/stratigraphy/sequence_features.cpp
  src/algorithms/stratigraphy/sequence_engine.cpp
  src/algorithms/stratigraphy/sequence_refinement.cpp
  src/algorithms/stratigraphy/sequence_orchestration.cpp
  src/algorithms/stratigraphy/wavelet.cpp
  src/algorithms/stratigraphy/crosswell.cpp
  src/algorithms/stratigraphy/routing.cpp
)

target_link_libraries(paleo_algorithms_obj PUBLIC Paleo::paleo_stratigraphy_core)
# PR-1.4：5 个算法子模块经 paleo_algorithms_obj 继承上述 usage requirements（见 paleo-modules-data.cmake）。

# #980 第七批：numeric/cluster/spatial/sequence/crosswell/real 六个算法核测试
# 集中登记在 cmake/paleo-tests.cmake 的 tst_stratigraphy_web_algorithms_batch；
# 此处不再重复链接六份相同闭包。



add_paleo_test(tst_stratigraphy_web_workflow
 LIBS paleo_workflow_stratigraphy paleo_algorithms paleo_services Qt6::Sql Qt6::Widgets
  MODULE workflow_stratigraphy
)

# ==== merged from cmake/extra-section-horizons.cmake ====
target_sources(paleo_domain_obj PRIVATE src/domain/wellsection_horizons.cpp)
# P4c：well 源已迁 paleo_services_well
# C2a：seismicsection_horizons/welltracks → paleo_ui_seismic
# E8-1：wellsection_horizons → paleo_ui_wellsection（cmake/extra-ui-wellsection.cmake）
add_paleo_test(tst_dataservice_sectionhorizons LIBS Paleo::paleo_data_service Qt6::Core MODULE data_service)
# paleo_ui_link_reason: 依赖 datapreview/previewsectionpanel 与 wellsectionpanel（仍在裸 paleo_ui）

# ==== merged from cmake/extra-facies-automapping.cmake ====
# cmake/extra-facies-automapping.cmake — goal/facies-automapping 挂载点
#（CMakeLists.txt 模块表禁改，见 cmake/README.md）。
# 沉积相自动编图辅助链：优势相/相界提取/证据合成/QA 检测器（algorithms）
# + FaciesMappingWorkflow 编排（workflow）+ 合成/QA 面板（ui）。

target_sources(paleo_algo_facies_obj PRIVATE
  src/algorithms/faciesmapping/dominantfacies.cpp
  src/algorithms/faciesmapping/formationdominance.cpp
  src/algorithms/faciesmapping/candidateboundaries.cpp
  src/algorithms/faciesmapping/evidencesynthesis.cpp
  src/algorithms/faciesmapping/faciesqa.cpp
)

# P2j：mapping UI 源已迁 paleo_ui_mapping

# tst_faciesmapping_algorithms 已并入 paleo-tests.cmake 的 #980 第四十六批 runner。
add_paleo_test(tst_faciesmapping_workflow LIBS paleo_workflow Qt6::Widgets MODULE workflow)  # 真实栈（tst_factorworkflow 模式）：草稿相图 catalog 版本/SHA/organizer
add_paleo_test(tst_faciesmapping_attach LIBS paleo_app paleo_io paleo_linkage paleo_qgis_map paleo_services_runtime paleo_store paleo_ui_mapping paleo_ui_shell paleo_workflow_mapping MODULE app)  # 伞式（app 面全栈）：#1084 井相柱装配 + #1085 同步/startJob/jobCompleted

# ==== merged from cmake/extra-petrophys.cmake ====
# wave/petrophysics-logs —— 测井岩石物理计算面（公式核/计算器/LAS 写出/
# 批处理/QC/UI 面板）。挂载点纪律见 CMakeLists.txt「并行开发挂点」段。
target_sources(paleo_algo_well_obj PRIVATE
  src/algorithms/petrophys.cpp
  src/algorithms/curveexpr.cpp
)
# #1027 批3：LAS 写出是纯格式字节写出，编入可独立链接的 paleo_io_parse。
target_sources(paleo_io_parse_obj PRIVATE src/io/laswriter.cpp)
# P4c：well 源已迁 paleo_services_well
# P3h：ops 源已迁 paleo_workflow_ops
# P2i：stratigraphy UI 源已迁 paleo_ui_stratigraphy

# tst_petrophys（公式/对齐/QC 核）与 tst_curveexpr（表达式引擎）已并入 paleo-tests.cmake 的 #980 第四十六批 runner。
# tst_petrophysregistration 已并入 extra-well-logset.cmake 的 #980 第四十四批 runner。
# #276：测井计算装配缝回归（真实 PaleoMainWindow + attachWorkflows +
# PaleoTaskService——连井面板资产 id ast-N → 井实体 id well-N 映射回填）。
add_paleo_test(tst_petrophys_assembly LIBS paleo_io paleo_linkage paleo_services_preview paleo_services_runtime paleo_services_well paleo_store paleo_ui_shell paleo_ui_stratigraphy MODULE io)
# #277：预测运行装配缝回归（真实 PaleoMainWindow + attachWorkflows +
# PaleoTaskService——prepare/compute/publish 三段式线程纪律）。
add_paleo_test(tst_predict_assembly LIBS paleo_io paleo_linkage paleo_qgis_map paleo_services_runtime paleo_services_stratigraphy paleo_store paleo_ui_data paleo_ui_shell paleo_workflow_mapping MODULE io)

# ==== merged from cmake/extra-section-split.cmake ====
# 方向 65（seismicsection 家族拆分）——新 TU 挂载点
# 根 CMakeLists 的模块表只读（seismicsectiondockwidget.cpp / seismicsectioncanvas.cpp
# 仍挂在那里）；拆分出的 13 个新 TU 经此处追加，与并行方向零冲突（同
# extra-seismic.cmake 的「源挂根表、新文件走 extra」先例）。
#
# 拆分不改任何类定义（两头文件公共区 diff 零变更），只是把成员函数的定义
# 按控制器族重新分布到多个翻译单元；链接面符号集完全等价。
# C2a：上列 12 个拆分 TU 已迁入 paleo_ui_seismic（cmake/extra-ui-seismic.cmake）。

# ==== merged from cmake/extra-sections-alignment.cmake ====
# Well sections reuse the engine and keep model / workflow / view dependencies separate.
target_sources(paleo_domain_obj PRIVATE src/domain/seismic/sectiongeometry.cpp)
# P3d：seismic workflow 源已迁 paleo_workflow_seismic
target_sources(paleo_services_core_obj PRIVATE src/services/timedepthalignment.cpp)
# P4c：well 源已迁 paleo_services_well
# P4c：well 源已迁 paleo_services_well
# P3h：ops 源已迁 paleo_workflow_ops
target_sources(paleo_algo_seismic_obj PRIVATE src/algorithms/inversion/volumestream.cpp)
# C2a：timedepthalignmentdialog / sectionsetupdialog* → paleo_ui_seismic；壳侧粘合留 paleo_ui
# PR-3.2: paleomainwindow_timedepth.cpp -> paleo_ui_shell_seismic_obj
# PR-3.2: paleomainwindow_sections.cpp -> paleo_ui_shell_seismic_obj
add_paleo_test(tst_sections_alignment LIBS paleo_ui_seismic MODULE ui_seismic)
# C3 第二撮：Theme 经 seismic PUBLIC；canvas 在 paleo_ui_seismic
add_paleo_test(tst_deviatedseismic LIBS paleo_ui_seismic paleo_workflow
  SOURCES tests/ui/tst_deviatedseismic.cpp
  MODULE ui_seismic
)

# ==== merged from cmake/extra-time-depth.cmake ====
# goal/time-depth-velocity：时深转换与速度建模（algorithms 核 / workflow 执行器 / 测试）
# tst_timedepthmodel 已并入 #980 第十二批 tst_domain_batch，保留 ctest 逻辑名不变。
# tst_velocitymodel 已并入 #980 第二十批 tst_analysis_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algo_seismic_obj PRIVATE src/algorithms/velocitymodel.cpp)
# P3h：ops 源已迁 paleo_workflow_ops


# ==== merged from cmake/extra-well-logset.cmake ====
# goal/well-logset — 多文件井曲线并集读面。
# P4c：well 源已迁 paleo_services_well

# #980 第四十四批：6 个 cache/evidence/image/petrophys/welllog services QTest
# 共享一个 runner；ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再
# 重复链接 6 份 paleo_services 静态闭包。合并资格：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath
# 夹具依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。迁移后仅修正
# ../src 与 perfbudget_relax 两类相对包含层级。
add_paleo_test_batch(tst_datawell_services_batch
  MODULE services
  LIBS paleo_services
  TESTS
    tst_cache_async
    tst_evidenceindex
    tst_imagelod
    tst_petrophysregistration
    tst_welllogset
    tst_welllogset_tvd
  SOURCES
    tests/services/tst_cache_async.cpp
    tests/services/tst_evidenceindex.cpp
    tests/services/tst_imagelod.cpp
    tests/services/tst_petrophysregistration.cpp
    tests/services/tst_welllogset.cpp
    tests/services/tst_welllogset_tvd.cpp)
set_tests_properties(tst_welllogset_perf PROPERTIES RUN_SERIAL TRUE)
# #980 第二十八批：4 个井轨迹/井曲线/断层面 workflow QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 4 份
# paleo_workflow 静态闭包。合并资格已审计：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath
# 夹具依赖（3 个测试的根目录 helper 头已随迁移改为 ../ 引用）、compile definitions、
# perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_geometry_workflow_batch
  MODULE workflow
  LIBS paleo_workflow
  TESTS
    tst_welllog_consumers
    tst_welllog_multiformat
    tst_sectiontrajectory
    tst_faultsurfaceworkflow
  SOURCES
    tests/workflow/tst_welllog_consumers.cpp
    tests/workflow/tst_welllog_multiformat.cpp
    tests/workflow/tst_sectiontrajectory.cpp
    tests/workflow/tst_faultsurfaceworkflow.cpp)
add_paleo_test(tst_welllog_ui LIBS paleo_io paleo_services_preview paleo_services_projectdata paleo_store paleo_ui_data paleo_workflow_ops MODULE io)
# 方向44：混格式并集 + 深度基准对齐（Oracle 2/5）

# ==== merged from cmake/extra-well-trajectory.cmake ====
# goal/well-trajectory — 井轨迹空间化：测斜域模型、最小曲率 MD↔TVD、
# 定向井贯穿消费面（剖面/平面/属性建模）。
# tst_deviation 已并入 #980 第十二批 tst_domain_batch，保留 ctest 逻辑名不变。
# tst_deviation_import 已并入 #980 第二十四批 tst_io_core_batch，保留 ctest 逻辑名不变。
target_sources(paleo_domain_obj PRIVATE src/domain/deviationsurvey.cpp)
# P3h：ops 源已迁 paleo_workflow_ops

# tst_welllogset_tvd 已并入 extra-well-logset.cmake 的 #980 第四十四批 runner。

# ==== merged from cmake/extra-wellcomposite.cmake ====
# P2：wellcomposite UI 源已迁 cmake/extra-ui-wellcomposite.cmake；本文件仅保留测试挂载。
# cmake/extra-wellcomposite.cmake — wave/wellcomposite-deep 新增源文件/测试挂载点
#（CMakeLists.txt 模块表禁改惯例；本文件由根 CMakeLists GLOB 自动 include）。
#
# 深度升级交付：D1 道系统框架 / D2 深度交互 / D3 编辑套件 / D4 视觉输出 /
# D5 多井对比 / D6 深度变换 / D7 打磨可达性 / D8 测试与文档。

# ---- D8.x 测试注册 ----
add_paleo_test(tst_wellcomposite_visual LIBS paleo_domain paleo_qgis_map paleo_ui_patterns paleo_ui_theme paleo_ui_wellcomposite MODULE domain)
target_compile_definitions(tst_wellcomposite_visual PRIVATE
  PATTERNS_JSON_PATH="${CMAKE_SOURCE_DIR}/src/ui/wellcomposite/resources/faciespatterns.json"
  WELLGOLDEN_DIR="${CMAKE_SOURCE_DIR}/tests/golden/wellcomposite")
add_paleo_test(tst_wellcomposite_perf LIBS paleo_domain paleo_qgis_map paleo_ui_wellcomposite MODULE domain)

# ==== merged from cmake/extra-welltops.cmake ====
# 方向 32：井分层编辑与质量管理（well-tops-editor）
add_paleo_test(tst_welltopsedit LIBS paleo_workflow MODULE workflow)
add_paleo_test(tst_welltopseditor_ui LIBS paleo_domain paleo_io_parse paleo_store paleo_ui_welltops MODULE domain)

# ==== merged from cmake/extra-wellsection.cmake ====
# goal/wellsection — 连井剖面（well correlation）：domain 数据核 + workflow
# 取数编排 + ui 图件面板/壳层装配。
# tst_wellsection 已并入 #980 第十二批 tst_domain_batch，保留 ctest 逻辑名不变。
target_sources(paleo_domain_obj PRIVATE src/domain/wellsection.cpp)
# P3d：seismic workflow 源已迁 paleo_workflow_seismic
# #977：PreviewDocService 注入构造（视图不持可写 catalog；file-budget 小 TU）。
# P3d：seismic workflow 源已迁 paleo_workflow_seismic
# #729：剖面 CSV 原子落位收口（ui 层 io/* 白名单仅 lasdoc.h，写点经功能层）。
# P3d：seismic workflow 源已迁 paleo_workflow_seismic
# 方向 69 第二解释源：岩屑录井（cuttings）表读取面（先例 extra-sf-kriging.cmake）。
# #1027：纯表格式解析，编入可独立链接的 paleo_io_parse。
target_sources(paleo_io_parse_obj PRIVATE src/io/cuttingsdoc.h src/io/cuttingsdoc.cpp)
target_sources(paleo_store_obj PRIVATE src/metadata/wellsectionstore.cpp)
target_sources(paleo_qgis_gui_obj PRIVATE src/qgis/wellsectionmapband.cpp)
target_link_libraries(paleo_store_obj PUBLIC paleo_domain)
# 方向 98 ⑤：wellsectionscene 按域分 TU（columns/images/seismicgap/faults，
# 共享 internal.h——零改动拆分）。
# E8-1：wellsectionstyle/scene*/panel*/dialogs/fencewidget → paleo_ui_wellsection
# （cmake/extra-ui-wellsection.cmake）；壳侧主窗粘合仍留 paleo_ui。
# P2g：wellsection UI 残留已迁 paleo_ui_wellsection
# E8-2 先行：纯渲染核测例瘦链到子库（经 PUBLIC 可解析 Theme/Icons/Notify/Patterns）。
# C3 wellsection 测例瘦链：tst_wellsection_ui 直接 include 的 ui 头仅 wellsection 子库
# （fence/dialogs/panel/scene/style）+ paleotheme（paleo_ui_theme）；qgis/wellsectionmapband
# 在 paleo_qgis，经 paleo_linkage/paleo_workflow PUBLIC 传递进入链接闭包。故改链子库。

add_paleo_test(tst_wellsection_workflow LIBS paleo_workflow paleo_store MODULE workflow)
add_paleo_test(tst_wellsection_ui LIBS paleo_ui_wellsection MODULE ui_wellsection)

# 方向 79：图片道深化——LOD 装载/缓存键代际失效/放大全载/锚双击 + 面板 CRUD。

# ==== merged from cmake/extra-j1-agent-petrophysics-atoms.cmake ====
# 并行方向挂点：codex/paleo-j1-agent-petrophysics-atoms-20261128（J1 原生测井岩石物理计算与成果原子）
# well.petrophysics_curve @ 1（工具 paleo.petrophysics_curve）与只读 typed 读取
# paleo.petrophysics_curve_read。专属实现文件与测试都在本文件登记；共享注册缝只有
# 根 manifest 一行与本文件内的 target_sources 追加（约定见 CMakeLists.txt「并行开发挂点」）。
#
# 目标归属：
#   · services/petrophyscapabilityspec — 身份/公式合同单一来源 + Capability/Algorithm
#     Spec 工厂（capabilityspec.cpp / algorithmspec.cpp 各追加一行工厂调用）；
#   · services/petrophysatom{contract,plan} — 严格解码、单位词表、冻结计划 JSON/校验/估算；
#   · services/petrophysatominputs — SDK 有界读窗（DataService::readCurveWindow，maxLegacyBytes=0）、
#     MD 轴对齐归一化、内容寻址冻结快照；
#   · services/petrophysatomresult — 八个既有核的调用、QC JSON、LasWriter 写出 +
#     LasParser 反读、typed 行页；
#   · workflow/petrophysatomoperation — CapabilityExecutionAdapter（capture/prepare 物化/
#     compute/恢复/validateFrozen）；
#   · workflow/aichattoolrunner_petrophys — runner 精确名分支（compute + typed read）；
#   · ai/chat/petrophystools — 两个工具的描述、嵌套 schema、严格校验、就绪委托；
#   · app/petrophysatomwiring — 产品装配（aiwiring::bindChatToolRunner 单点调用）。
# P4c：well 源已迁 paleo_services_well
# P3h：ops 源已迁 paleo_workflow_ops
target_sources(paleo_ai_obj PRIVATE src/ai/chat/petrophystools.cpp)
target_sources(paleo_app_obj PRIVATE src/app/petrophysatomwiring.cpp)

# 合同/解码/单位/冻结计划往返/工具 schema 投影一致性（纯值，无模型 I/O、无 QGIS 运行时）。
# SDK 有界读窗 + 轴对齐 + 冻结快照 + LAS/QC 写出反读：真实 DataService 模型目录
#（documentsourcefixture 的会话/目录夹具需 workflow/store 面，同 tst_wellbore_curve_window）。
add_paleo_test(tst_j1_petrophys_inputs LIBS paleo_workflow paleo_services paleo_store paleo_algorithms
 Qt6::Sql
  MODULE workflow
)
# 生产链端到端：真实工具解码 → 宿主适配器 → 持久 prepare/compute/publish/重放/恢复
#（走生产 bindChatToolRunner 装配，与产品同源）。
add_paleo_test(tst_j1_petrophys_operations LIBS paleo_app paleo_ai MODULE app)
# 成果 typed 读取：认证分页 + 有界行页 + 错误端口/伪路径/损坏成果的拒绝。
add_paleo_test(tst_j1_petrophys_result_read LIBS paleo_app paleo_ai MODULE app)
# 真实 Pi 进程完整回合：受控模型端点 → 生产工具列表/Controller/Runner/Host → 实际服务。
add_paleo_test(tst_j1_petrophys_pi LIBS paleo_app paleo_ai MODULE app)
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  # 与 tst_piprocess_native 同一显式验收运行时（否则用随构建交付的 bundledRuntime）。
  set_property(TEST tst_j1_petrophys_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()

# ==== merged from cmake/extra-k2-agent-well-display-atoms.cmake ====
# 并行方向挂点：codex/paleo-k2-agent-well-display-atoms-20261129（K2 原生单井曲线视图与显示原子）
# 七个工具：paleo.well_view_list / paleo.well_view_get / paleo.open_curve_view（恒 Read）与
# paleo.well_view_set_tracks / paleo.well_view_set_curve_display / paleo.well_view_set_depth_view /
# paleo.well_view_clear_overrides（Read|Presentation，contract paleo.well-display.v1）。
# 专属实现文件与测试都在本文件登记；共享注册缝只有根 manifest 一行与本文件内的
# target_sources 追加（约定见 CMakeLists.txt「并行开发挂点」）。
#
# 目标归属：
#   · ai/chat/welldisplaytools — 七工具描述、嵌套 schema、严格参数校验、精确名称集合；
#   · workflow/agentwelldisplay — 受信 catalog 目标解析、单在途 open + 有限截止的编排；
#   · workflow/aichattoolrunner_welldisplay — runner 精确名分支（效果门复核 + 委托）；
#   · ui/wellcomposite/panelagentdisplay{,_persist} — WellCompositePanel 的临时覆盖层
#     （应用/按值对账移交 | 持久基底投影/道配置对话框接管），typed 值合同在同目录
#     wellcompositeagentdisplay.h；
#   · ui/datapreview/datapreviewtabs_welldisplay — 视图登记/代次/失效与窄打开接缝；
#   · ui/agentwelldisplayadapter — Access 实现（视图表、临时句柄、state_token、JSON 边界）；
#   · ui/paleomainwindow_agent_welldisplay — 主窗侧适配器工厂；
#   · app/agentwelldisplaywiring — 产品装配。
target_sources(paleo_ai_obj PRIVATE
  src/ai/chat/welldisplaytools.cpp)
# P3e：capability 源已迁 paleo_workflow_capability
# PR-3.2: paleomainwindow_agent_welldisplay.cpp -> paleo_ui_shell_agent_obj
target_sources(paleo_app_obj PRIVATE
  src/app/agentwelldisplaywiring.cpp)

# 合同层（纯值 + Fake Access + 真实目录：工具表/schema/严格校验/精确分派/受信目标
# 解析/打开的截止与回调代次；不碰任何 QWidget）。
# 面板临时覆盖层：真实 WellCompositePanel/Canvas（offscreen）——应用/回读、持久
# 基底投影（会话道配置/道宽集/sidecar/析构保存）、用户按值接管、清除、只读 sidecar。
# 受管 LAS 文件预览路径端到端：真实 DataPreviewTabs + 主干导入的 A1.Las + 生产适配器
# 与编排器（open/get/轨道/曲线/测深/stale token/用户接管/清除/关闭重开/只读 SHA/
# 未保存编辑/非 MD/截断/兄弟来源/异步截止与关闭收口）。
set_property(SOURCE tests/ai/tst_k2_well_display_views.cpp APPEND PROPERTY COMPILE_DEFINITIONS
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
# current RAW 的 Data_service 模型预览支路 + 生产 runner/Host 装配：LAS → Data_service →
# registerAreaWells/Sources，经 installAgentWellDisplayAccess/bindChatToolRunner/
# CapabilityHost 走 startNext 全链（readiness、只读工程的 Presentation 门、坏 sidecar
# 只读策略、持久基底）。
# 真实 Pi 进程完整回合：随构建交付的锁定 Pi/Node 运行时 + 回环受控模型端点 →
# 生产工具列表/Controller/Runner/Host → 真实原生井曲线视图。
set_property(SOURCE tests/ai/tst_k2_well_display_model.cpp APPEND PROPERTY COMPILE_DEFINITIONS
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
set_property(SOURCE tests/ai/tst_k2_well_display_pi.cpp APPEND PROPERTY COMPILE_DEFINITIONS
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_k2_well_display_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()

# ==== merged from cmake/extra-m2-agent-wellsection-display-atoms.cmake ====
# 并行方向挂点：codex/paleo-m2-agent-wellsection-display-atoms-20261201（M2 已加载连井图件显示与结构化检查原子）
# 八个工具：paleo.section_view_list / paleo.section_view_get / paleo.section_view_inspect（恒 Read）与
# paleo.section_view_set_layout / paleo.section_view_set_tracks / paleo.section_view_set_datum /
# paleo.section_view_set_window / paleo.section_view_clear_overrides（Read|Presentation，
# contract paleo.wellsection-display.v1）。
target_sources(paleo_ai_obj PRIVATE
  src/ai/chat/wellsectiondisplaytools.cpp)
# P3e：capability 源已迁 paleo_workflow_capability
# E8-1：wellsection_agentdisplay* → paleo_ui_wellsection（cmake/extra-ui-wellsection.cmake）；
# adapter / 主窗粘合仍留 paleo_ui（与 C2a seismic Agent 适配器留壳同理）。
# P2g：wellsection UI 残留已迁 paleo_ui_wellsection
target_sources(paleo_app_obj PRIVATE
  src/app/agentwellsectiondisplaywiring.cpp)

set_property(SOURCE tests/ai/tst_m2_wellsection_display_pi.cpp APPEND PROPERTY COMPILE_DEFINITIONS
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_m2_wellsection_display_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()

# PR-2.4：wellsectionpanel.cpp 拆出的构造 / 工具栏同步 TU。
target_sources(paleo_ui_wellsection_obj PRIVATE src/ui/wellsection/wellsectionpanel_build.cpp)
