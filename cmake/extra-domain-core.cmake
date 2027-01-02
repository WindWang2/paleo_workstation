# Consolidated modular domain manifest: extra-domain-core.cmake
# ==== merged from cmake/extra-ui-theme.cmake ====
# C2a-theme：paleo_ui_theme —— 薄拆 DESIGN token 真源（paleotheme + fonts.qrc）。
# 动机：paleo_ui_seismic 引用 PaleoTheme，但 Theme 原在 paleo_ui；C3 测例只链
# paleo_ui_seismic 时 GNU ld 单遍扫不到 paleo_ui.a 里的 paleotheme.o →
# undefined reference to PaleoTheme::*. 把 Theme 提到两侧公共依赖，避免
# （1）测例伞式回链整库 paleo_ui；（2）paleo_ui_seismic → paleo_ui 的 CMake 环。
# 目录不挪；仅 CMake 挂源。装饰件色值经 PaleoDecorationTheme 读 currentTheme()，
# 不再让 paleotheme 反向依赖 decorations。
#
# 失败排查：
#   ninja -t explain paleo_ui_theme
#   nm -C libpaleo_ui_theme.a | rg 'PaleoTheme::(tokens|currentTheme)'
#   python tools/check_module_sources.py --check

add_library(paleo_ui_theme INTERFACE)
add_library(paleo_ui_theme_obj OBJECT)

target_sources(paleo_ui_theme_obj PRIVATE
  src/ui/paleotheme.cpp
  src/ui/paleotheme.h
  src/ui/paleotheme_tokens.h
  src/ui/paleoqlementine.cpp
  src/ui/paleoqlementine.h
)

target_include_directories(paleo_ui_theme_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

# 只吃 Qt Widgets 面；不拉 QGIS_GUI，保持薄。AUTORCC/AUTOMOC 走目录全局开关。
target_link_libraries(paleo_ui_theme_obj
  PUBLIC
    paleo_domain
    Qt6::Widgets
  PRIVATE
    qlementine
)

# 生产闭包：壳侧 paleo_ui 与地震子库都 PUBLIC 链 Theme。
target_link_libraries(paleo_ui INTERFACE paleo_ui_theme)

# P3 停靠：ADS v5.1.1 封装与 ID 注册表（只允许 src/ui/docking/*.cpp 引 ADS 头）。
add_library(paleo_ui_docking INTERFACE)
add_library(paleo_ui_docking_obj OBJECT)

target_sources(paleo_ui_docking_obj PRIVATE
  src/ui/docking/shellwidgetregistry.h
  src/ui/docking/shellwidgetregistry.cpp
  src/ui/docking/dockhost.h
  src/ui/docking/dockhost.cpp
  src/ui/docking/ads_layout_sanitize.cpp
)

target_include_directories(paleo_ui_docking_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_docking_obj
  PUBLIC
    paleo_ui_theme_obj
    paleo_ui_icons_obj
    paleo_domain
    Qt6::Widgets
  PRIVATE
    ads::qtadvanceddocking
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_docking)

add_paleo_test(tst_docking LIBS paleo_ui_docking paleo_ui_common paleo_ui_theme paleo_ui_edittools SOURCES tests/ui/tst_docking.cpp MODULE ui)

# P4 外壳：工作台外壳镀铬与 QWindowKit 封装（仅 Windows 启用 QWK；所有 QWK 符号留在 windowframebridge.cpp）。
add_library(paleo_ui_chrome INTERFACE)
add_library(paleo_ui_chrome_obj OBJECT)

target_sources(paleo_ui_chrome_obj PRIVATE
  src/ui/chrome/chromeprimitives.h
  src/ui/chrome/chromeprimitives.cpp
  src/ui/chrome/windowframebridge.h
  src/ui/chrome/windowframebridge.cpp
  src/ui/chrome/workbenchtitlebar.h
  src/ui/chrome/workbenchtitlebar.cpp
  src/ui/chrome/workbenchactivitybar.h
  src/ui/chrome/workbenchactivitybar.cpp
  src/ui/chrome/workbenchcontexttoolbar.h
  src/ui/chrome/workbenchcontexttoolbar.cpp
  src/ui/chrome/workbenchcontexttoolbar_aux.cpp
  src/ui/chrome/workbenchcontexttoolbar_plugins.cpp
  src/ui/chrome/workbenchsidebar.h
  src/ui/chrome/workbenchsidebar.cpp
  src/ui/chrome/workbenchinspector.h
  src/ui/chrome/workbenchinspector.cpp
  src/ui/chrome/workbenchshell.h
  src/ui/chrome/workbenchshell.cpp
)

target_include_directories(paleo_ui_chrome_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_chrome_obj
  PUBLIC
    paleo_ui_host_obj
    paleo_ui_theme_obj
    paleo_ui_docking_obj
    paleo_ui_icons_obj
    paleo_services_runtime
    paleo_domain
    Qt6::Widgets
)

if(WIN32)
  target_compile_definitions(paleo_ui_chrome_obj PRIVATE PALEO_ENABLE_QWINDOWKIT=1)
  target_link_libraries(paleo_ui_chrome_obj PRIVATE QWindowKit::Widgets)
endif()

target_link_libraries(paleo_ui INTERFACE paleo_ui_chrome)

# ==== merged from cmake/extra-ui-common.cmake ====
# P5：paleo_ui_common —— 子库共享观感/壳辅助，切断 ui⇄子库符号环。
# 子库应链本库而非回链 paleo_ui；壳粘合（paleomainwindow_*）留在 paleo_ui。

add_library(paleo_ui_common INTERFACE)
add_library(paleo_ui_common_obj OBJECT)

target_sources(paleo_ui_common_obj PRIVATE
  src/ui/actionmirror.cpp
  src/ui/decorations/paleodecorations.cpp
  src/ui/edittools/undogrouprouter.cpp
  src/ui/help/whatsthiscatalog.cpp
  src/ui/layers/layertreeadddialog.cpp
  src/ui/layers/layertreeitembar.cpp
  src/ui/paleoemptystate.cpp
  src/ui/workspacedockdocuments.cpp
  src/ui/workspacedockdocuments_dockhost.cpp
  src/ui/workspacedockdocuments_native.cpp
  src/ui/workspacedockdocuments_session.cpp
  src/ui/webviewpanel.cpp
  src/ui/paleodockmanager.cpp
  src/ui/dialogs/coreimageviewer.cpp
  src/ui/dialogs/provisionalregistrationdialog.cpp
  src/ui/workspace/viewinteractionbanner.cpp
  src/ui/workspace/openviewspanel.cpp
  src/ui/workspace/viewinstancebudget.cpp
  src/ui/workspace/viewoutlinehost.cpp
  src/ui/workspace/workspaceinspectorpanel.cpp
  src/ui/workspace/workspacelayoutpresets.cpp
  src/ui/workspace/workspacestatusbar.cpp
  src/ui/workspace/dragsplitoverlay.cpp
  src/ui/workspace/compositeviewtab.cpp
  src/ui/workspace/workspacefloatingwindow.cpp
  src/ui/workspace/builtinviewfactories.cpp
  src/ui/workspace/datatableview.cpp
  src/ui/workspace/imagerefview.cpp
  src/ui/workspace/map2dview.cpp
  src/ui/workspace/mapcanvaslinkageadapter.cpp
)

target_sources(paleo_ui_common_obj PRIVATE
  src/ui/actionmirror.h
  src/ui/decorations/paleodecorations.h
  src/ui/dialogs/coreimageviewer.h
  src/ui/dialogs/provisionalregistrationdialog.h
  src/ui/edittools/undogrouprouter.h
  src/ui/help/whatsthiscatalog.h
  src/ui/layers/layertreeadddialog.h
  src/ui/layers/layertreeitembar.h
  src/ui/paleodockmanager.h
  src/ui/paleodockwidget.h
  src/ui/common/screenfit.h
  src/ui/paleoemptystate.h
  src/ui/webviewpanel.h
  src/ui/workspacedockdocuments.h
  src/ui/workspacedocumentcaptions.h
  src/ui/workspacelayoutscope.cpp
  src/ui/workspacelayoutscope.h
  src/ui/workspacedockdocuments_session.h
  src/ui/workspace/viewinteractionbanner.h
  src/ui/workspace/viewinstancebudget.h
  src/ui/workspace/viewoutlinehost.h
  src/ui/workspace/workspaceinspectorpanel.h
  src/ui/workspace/workspacelayoutpresets.h
  src/ui/workspace/workspacestatusbar.h
  src/ui/workspace/dragsplitoverlay.h
  src/ui/workspace/compositeviewtab.h
  src/ui/workspace/workspacefloatingwindow.h
  src/ui/workspace/builtinviewfactories.h
  src/ui/workspace/datatableview.h
  src/ui/workspace/imagerefview.h
  src/ui/workspace/map2dview.h
  src/ui/workspace/mapcanvaslinkageadapter.h
)

target_include_directories(paleo_ui_common_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_common_obj PUBLIC
    paleo_ui_theme
    paleo_ui_docking
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_ui_host
    paleo_linkage
    paleo_qgis_map
    paleo_services_preview
    paleo_services_runtime
    paleo_store
    paleo_domain
    Qt6::Widgets
)

# 壳仍 PUBLIC 可见 common（兼容既有 include）
target_link_libraries(paleo_ui INTERFACE paleo_ui_common)


add_paleo_test(tst_viewlinkagehub
  LIBS paleo_linkage paleo_services_host paleo_domain Qt6::Core
  SOURCES tests/linkage/tst_viewlinkagehub.cpp
  MODULE linkage
)




# ==== merged from cmake/extra-ui-icons.cmake ====
# E8-0b：paleo_ui_icons —— 薄拆 PaleoIcons（ribbon/命令图标出口）。
# 动机：#1189 E8 wellsection 候选与壳侧均引用 PaleoIcons；若 Icons 仍在裸
# paleo_ui，只链子库的测例会 undefined reference。提到公共 STATIC，供
# paleo_ui / 未来 paleo_ui_wellsection 共用。目录不挪；仅 CMake 挂源。
#
# 失败排查：
#   ninja -t explain paleo_ui_icons
#   nm -C libpaleo_ui_icons.a | rg 'PaleoIcons::'
#   python tools/check_module_sources.py --check

add_library(paleo_ui_icons INTERFACE)
add_library(paleo_ui_icons_obj OBJECT)

target_sources(paleo_ui_icons_obj PRIVATE
  src/ui/paleoicons.cpp
  src/ui/paleoicons.h
)

target_include_directories(paleo_ui_icons_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

# Theme token + QGIS GUI（QgsApplication::getThemeIcon）；不回链 paleo_ui。
# paleo_ui_deps 只挂 qgis_gui 库路径，不含头文件；头在 paleo_qgis_core_deps。
# paleo_qgis_iface = core_deps + ui_deps，一次拿齐 include + GUI/Qt。
target_link_libraries(paleo_ui_icons_obj
  PUBLIC
    paleo_ui_theme_obj
    paleo_qgis_iface
  PRIVATE
    qlementine-icons
    Qt6::Svg
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_icons)

# ==== merged from cmake/extra-ui-notify.cmake ====
# E8-0b：paleo_ui_notify —— 薄拆 PaleoNotify 族（统一错误/确认出口）。
# 含 paleonotify + NotificationCenter + ToastCard 三 TU（一组迁）。
# 动机：paleo_ui_seismic 与未来 wellsection 均引用 PaleoNotify；C3 只链
# seismic 时若 Notify 仍在 paleo_ui.a，GNU ld 单遍可能缺符号。提到公共
# STATIC，seismic PUBLIC 链之。errorhistorypanel 仍留 paleo_ui（壳侧面板）。
# 目录不挪；仅 CMake 挂源。
#
# 失败排查：
#   ninja -t explain paleo_ui_notify
#   nm -C libpaleo_ui_notify.a | rg 'PaleoNotify::|NotificationCenter::|ToastCard::'
#   python tools/check_module_sources.py --check

add_library(paleo_ui_notify INTERFACE)
add_library(paleo_ui_notify_obj OBJECT)

target_sources(paleo_ui_notify_obj PRIVATE
  src/ui/notifications/paleonotify.cpp
  src/ui/notifications/paleonotify.h
  src/ui/actionguard.cpp
  src/ui/actionguard.h
  src/ui/paleoconfirm.cpp
  src/ui/paleoconfirm.h
  src/ui/paleonotify.cpp
  src/ui/paleonotify.h
  src/ui/paleodialog.cpp
  src/ui/paleodialog.h
  src/ui/paleofiledialog.cpp
  src/ui/paleofiledialog.h
  src/ui/paleoprompt.cpp
  src/ui/paleoprompt.h
  src/ui/notifications/notificationcenter.cpp
  src/ui/notifications/notificationcenter.h
  src/ui/notifications/toastcard.cpp
  src/ui/notifications/toastcard.h
)


# P4b：巨库吸干
target_sources(paleo_ui_notify_obj PRIVATE
  src/ui/notifications/errorhistorypanel.cpp
)
target_sources(paleo_ui_notify_obj PRIVATE
  src/ui/notifications/errorhistorypanel.h
)
target_include_directories(paleo_ui_notify_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

# Theme（ToastCard 样式）+ services（ErrorHub）；头文件 windowsizing_internal /
# uienv_internal 为 inline，无需再挂源。禁止回链 paleo_ui。
target_link_libraries(paleo_ui_notify_obj
  PUBLIC
    paleo_ui_theme_obj
    paleo_services_runtime
    Qt6::Widgets
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_notify)

# ==== merged from cmake/extra-ui-patterns.cmake ====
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

# ==== merged from cmake/extra-workflow-project.cmake ====
# P3c：paleo_workflow_project —— 工程打开/会话/导入编排
add_library(paleo_workflow_project INTERFACE)
add_library(paleo_workflow_project_obj OBJECT)

target_sources(paleo_workflow_project_obj PRIVATE
  src/workflow/documentsession.cpp
  src/workflow/documentsession_bindings.cpp
  src/workflow/documentsession_jobs.cpp
  src/workflow/documentsession_relations.cpp
  src/workflow/documentsession_relocation.cpp
  src/workflow/documentsession_timedepth.cpp
  src/workflow/documentsession_wellbores.cpp
  src/workflow/folderimport.cpp
  src/workflow/folderimport_agent.cpp
  src/workflow/folderimport_originals.cpp
  src/workflow/projectareasummary.cpp
  src/workflow/projectlayerrefresh.cpp
  src/workflow/projectopen.cpp
  src/workflow/workspace/workspacesessionservice.h
  src/workflow/workspace/workspacesessionservice.cpp
  src/workflow/projectsetup.cpp
  src/workflow/projectsetup_area.cpp
  src/workflow/projectsetupmaps.cpp
  src/workflow/registration.cpp
)

target_sources(paleo_workflow_project_obj PRIVATE
  src/workflow/documentsession.h
  src/workflow/documentsession_internal.h
  src/workflow/folderimport.h
  src/workflow/projectlayerrefresh.h
  src/workflow/projectopen.h
  src/workflow/projectsetup.h
  src/workflow/registration.h
  src/workflow/wellboresourceconfirmation.h
)

target_include_directories(paleo_workflow_project_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_workflow_project_obj PUBLIC paleo_workflow_ops_obj paleo_services_projectdata paleo_services_preview paleo_services_host paleo_store paleo_io paleo_domain paleo_qgis_map Qt6::Core)

target_link_libraries(paleo_workflow INTERFACE paleo_workflow_project)

# ==== merged from cmake/extra-workflow-python.cmake ====
# P3g：paleo_workflow_python —— Python 分析/脚本/环境编排生产 STATIC 切分。

add_library(paleo_workflow_python INTERFACE)
add_library(paleo_workflow_python_obj OBJECT)

target_sources(paleo_workflow_python_obj PRIVATE
  src/workflow/pythonseismictraceoperation.cpp
  src/workflow/pythonseismictraceenvironment.cpp
  src/workflow/pythonanalysisoperation.cpp
  src/workflow/pythonanalysisworker.cpp
  src/workflow/pythonenvironmentcontroller.cpp
  src/workflow/pythonenvironmentdiagnostics.cpp
  src/workflow/pythonenvironmentoperation.cpp
  src/workflow/pythongeneratedoperation.cpp
  src/workflow/pythongeneratedoutputoperation.cpp
  src/workflow/pythongeneratedoutputworker.cpp
  src/workflow/pythongeneratedworker.cpp
  src/workflow/pythonnumerictableenvironment.cpp
  src/workflow/pythonnumerictableoperation.cpp
  src/workflow/pythonoperationdiagnostics.cpp
  src/workflow/pythonscriptoperation.cpp
  src/workflow/pythonscriptworker.cpp
  src/workflow/pythontableoutputoperation.cpp
)

target_sources(paleo_workflow_python_obj PRIVATE
  src/workflow/pythonanalysisoperation.h
  src/workflow/pythonenvironmentcontroller.h
  src/workflow/pythonenvironmentoperation.h
  src/workflow/pythongeneratedoperation.h
  src/workflow/pythongeneratedoutputoperation.h
  src/workflow/pythongeneratedworker.h
  src/workflow/pythonnumerictableoperation.h
  src/workflow/pythonoperationdiagnostics.h
  src/workflow/pythonscriptoperation.h
  src/workflow/pythontableoutputoperation.h
)

target_sources(paleo_workflow_python_obj PRIVATE
  src/workflow/pythonseismictraceoperation.h
  src/workflow/pythonseismictraceoperation_internal.h
  src/workflow/pythonanalysisoperation_internal.h
  src/workflow/pythonenvironmentoperation_internal.h
  src/workflow/pythongeneratedoperation_internal.h
  src/workflow/pythongeneratedoutputoperation_internal.h
  src/workflow/pythonnumerictableoperation_internal.h
)

target_include_directories(paleo_workflow_python_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

# PR-4.2：Python 控制台编排器独立子库，运行时归 paleo_plugin_ai_agent，单测经 INTERFACE 链接 OBJECT。
add_library(paleo_workflow_pythonconsole INTERFACE)
add_library(paleo_workflow_pythonconsole_obj OBJECT
  src/workflow/pythonconsolecontroller.cpp
  src/workflow/pythonconsolecontroller.h
)
set_target_properties(paleo_workflow_pythonconsole_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(paleo_workflow_pythonconsole_obj PRIVATE PALEO_CORE_SHARED_BUILD=1)
target_include_directories(paleo_workflow_pythonconsole_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_workflow_pythonconsole_obj PUBLIC
  paleo_services_pythonruntime
  paleo_domain
  Qt6::Core
)
target_sources(paleo_workflow_pythonconsole INTERFACE $<TARGET_OBJECTS:paleo_workflow_pythonconsole_obj>)
target_link_libraries(paleo_workflow_pythonconsole INTERFACE
  paleo_services_pythonruntime
  paleo_domain
  Qt6::Core
)

target_link_libraries(paleo_workflow_python_obj PUBLIC
    paleo_services_pythonruntime
    paleo_services_pythonanalysis
    paleo_services_capability
    paleo_services_core
    paleo_services_runtime
    paleo_qgis_map
    paleo_store
    paleo_io
    paleo_domain
    paleo_ai
    Qt6::Core
)

target_link_libraries(paleo_workflow INTERFACE paleo_workflow_python)

# ==== merged from cmake/extra-workflow-ops.cmake ====
# P3h：paleo_workflow_ops —— 原子操作/井/相/导出/资产编排生产 STATIC 切分。

add_library(paleo_workflow_ops INTERFACE)
add_library(paleo_workflow_ops_obj OBJECT)

target_sources(paleo_workflow_ops_obj PRIVATE
  src/workflow/capabilityparams.cpp
  src/workflow/constraintversionref.cpp
  src/workflow/workflowlayerassetlink.cpp
  src/workflow/algorithmadapters.cpp
  src/workflow/algorithmpublish.cpp
  src/workflow/algorithmpublish_prepare.cpp
  src/workflow/analysisframework.cpp
  src/workflow/analysisresultsync.cpp
  src/workflow/assetassociation.cpp
  src/workflow/assetops.cpp
  src/workflow/atomicjob.cpp
  src/workflow/dataexportworkflow.cpp
  src/workflow/datagraphworkflow.cpp
  src/workflow/derivationworkflow.cpp
  src/workflow/derivedassets.cpp
  src/workflow/derivedassets_set.cpp
  src/workflow/versionedassetsession.cpp
  src/workflow/evidencerecord.cpp
  src/workflow/evolutionworkflow.cpp
  src/workflow/faciesclassify.cpp
  src/workflow/inversionnative.cpp
  src/workflow/inversionnativestream.cpp
  src/workflow/inversionwaveletpath.cpp
  src/workflow/inversionworkflow.cpp
  src/workflow/mamcltool.cpp
  src/workflow/offlinebasemapimport.cpp
  src/workflow/paleomapimport.cpp
  src/workflow/paleomaplibrary.cpp
  src/workflow/petrophysbatch.cpp
  src/workflow/propertymodelworkflow.cpp
  src/workflow/propertymodelworkflow_commit.cpp
  src/workflow/realizationworkflow.cpp
  src/workflow/storagegovernancecontroller.cpp
  src/workflow/wellattachmentops.cpp
  src/workflow/wellfaciesworkflow.cpp
  src/workflow/wellfaciesworkflow_unit.cpp
  src/workflow/wellsitingworkflow.cpp
  src/workflow/welltopseditorworkflow.cpp
  src/workflow/welltrajectorylayer.cpp
)

target_sources(paleo_workflow_ops_obj PRIVATE
  src/workflow/algorithmadapters.h
  src/workflow/algorithmpublish.h
  src/workflow/analysisresultsync.h
  src/workflow/assetassociation.h
  src/workflow/assetops.h
  src/workflow/atomicjob.h
  src/workflow/dataexportworkflow.h
  src/workflow/datagraphworkflow.h
  src/workflow/derivationworkflow.h
  src/workflow/derivedassets.h
  src/workflow/versionedassetsession.h
  src/workflow/evidencerecord.h
  src/workflow/evolutionworkflow.h
  src/workflow/faciesclassify.h
  src/workflow/inversionnative.h
  src/workflow/inversionworkflow.h
  src/workflow/mamcltool.h
  src/workflow/offlinebasemapimport.h
  src/workflow/paleomaplibrary.h
  src/workflow/propertymodelworkflow.h
  src/workflow/propertymodelworkflow_internal.h
  src/workflow/realizationworkflow.h
  src/workflow/storagegovernancecontroller.h
  src/workflow/wellattachmentops.h
  src/workflow/wellfaciesworkflow.h
  src/workflow/wellsitingworkflow.h
  src/workflow/welltopseditorworkflow.h
  src/workflow/welltrajectorylayer.h
  src/workflow/paleomapimport_internal.h
  src/workflow/workflowerrors_internal.h
)

target_include_directories(paleo_workflow_ops_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_workflow_ops_obj PUBLIC
    paleo_services_projectdata
    paleo_services_seismic
    paleo_services_well
    paleo_services_preview
    paleo_services_capability
    paleo_services_pythonruntime
    paleo_services_core
    paleo_services_runtime
    paleo_algorithms
    paleo_qgis_map
    paleo_qgis_edit
    paleo_store
    paleo_io
    paleo_domain
    paleo_ai
    paleo_linkage
    Qt6::Core
)

target_link_libraries(paleo_workflow INTERFACE paleo_workflow_ops)

# ==== merged from cmake/extra-shortcuts-help.cmake ====
# 方向63（goal/shortcuts-help）——快捷键中央注册表 + 快捷键总表 + 帮助面。
# 挂点约定见 cmake/README.md：本方向不改 CMakeLists.txt 模块源列表。
# P4b：shortcutregistry → paleo_services_runtime

# bindShortcut 被 paleo_ui_seismic 的 seismicsectiondock_setup.cpp 引用。
# 目录仍挂 paleo_ui 时，只链子库的 tst_seismic_3d 在 MSVC 上 LNK2019。
# 提到公共 STATIC，供 paleo_ui / paleo_ui_seismic 共用；目录不挪。
add_library(paleo_ui_shortcuts INTERFACE)
add_library(paleo_ui_shortcuts_obj OBJECT)
target_sources(paleo_ui_shortcuts_obj PRIVATE
  src/ui/shortcuts/shortcutcatalog.cpp    # 全仓键位唯一真源 + QShortcut/QAction 绑定入口
  src/ui/shortcuts/shortcutcatalog.h
)
target_include_directories(paleo_ui_shortcuts_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_shortcuts_obj
  PUBLIC
    paleo_ui_theme_obj
    paleo_services_runtime
    Qt6::Widgets
)
target_link_libraries(paleo_ui INTERFACE paleo_ui_shortcuts)
target_sources(paleo_ui_shortcuts_obj PRIVATE
  src/ui/shortcuts/shortcutsheetdialog.cpp # F1 快捷键总表（分组/搜索/复制单条）
  src/ui/help/helpsurface.cpp             # 帮助菜单：总表 / 这是什么？ / 关于
)
# P4b：whatsThis 清单仍可后续迁入；快捷键总表/帮助面已入 shortcuts 子库

# tst_shortcutregistry（注册/查重/上下文优先级）已并入 extra-services-runtime.cmake 的 #980 第四十五批 runner。
add_paleo_test(tst_shortcuthelp LIBS paleo_ui_common paleo_ui_data paleo_ui_shortcuts MODULE ui_common)           # 目录零冲突+变异/R0 收编/总表/帮助面（offscreen）
target_compile_definitions(tst_shortcuthelp PRIVATE PALEO_SOURCE_DIR="${CMAKE_SOURCE_DIR}") # 源码闸
add_paleo_test(tst_shortcuts_shell LIBS paleo_app paleo_qgis_map paleo_ui_common paleo_ui_dashboard paleo_ui_preview paleo_ui_seismic paleo_ui_shell paleo_ui_shortcuts paleo_ui_wellcomposite MODULE app)                      # 真实主窗：键位行为回归 + F1/Shift+F1 + whatsThis 落点

# ==== merged from cmake/extra-services-runtime.cmake ====
# P4b：paleo_services_runtime —— 任务/错误/命令与快捷键治理生产 STATIC 切分。

add_library(paleo_services_runtime INTERFACE)
add_library(paleo_services_runtime_obj OBJECT)

target_sources(paleo_services_runtime_obj PRIVATE
  src/services/jobrunner.cpp
  src/services/paleotaskservice.cpp
  src/services/errorhub.cpp
  src/services/shortcutregistry.cpp
)

target_sources(paleo_services_runtime_obj PRIVATE
  src/services/jobrunner.h
  src/services/jobrunner_types.h
  src/services/paleotaskservice.h
  src/services/paleotask.h
  src/services/itaskdispatcher.h
  src/services/errorhub.h
  src/services/shortcutregistry.h
)


# P4b：巨库吸干
target_sources(paleo_services_runtime_obj PRIVATE
  src/services/crashreport.cpp
  src/services/toolavailability.cpp
  src/services/startuptrace.cpp
  src/services/synctaskexecutor.cpp
)
set(_paleo_qgis_ver "unknown")
if(EXISTS "${QGIS_INCLUDE_DIR}/qgsconfig.h")
  file(READ "${QGIS_INCLUDE_DIR}/qgsconfig.h" _paleo_qgis_cfg)
  if(_paleo_qgis_cfg MATCHES "#define[ \t]+_QGIS_VERSION[ \t]+\"([^\"]+)\"")
    set(_paleo_qgis_ver "${CMAKE_MATCH_1}")
  endif()
endif()
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/generated")
file(WRITE "${CMAKE_BINARY_DIR}/generated/paleo_runtime_qgis_ver.h"
  "#pragma once\n#define PALEO_QGIS_VERSION_STR \"${_paleo_qgis_ver}\"\n")
target_include_directories(paleo_services_runtime_obj PRIVATE "${CMAKE_BINARY_DIR}/generated")
target_sources(paleo_services_runtime_obj PRIVATE
  src/services/crashreport.h
  src/services/toolavailability.h
  src/services/startuptrace.h
  src/services/synctaskexecutor.h
)

# P4c：巨库吸干
target_sources(paleo_services_runtime_obj PRIVATE
  src/services/commandplacement.cpp
  src/services/faciesdisplaysettings.cpp
)
target_sources(paleo_services_runtime_obj PRIVATE
  src/services/commandplacement.h
  src/services/faciesdisplaysettings.h
  src/services/futuretask.h
  src/services/dataopsstores.h
  src/services/jsonsidecar.h
  src/services/parallelfor.h
  src/services/workerexceptionsink.h
)
target_include_directories(paleo_services_runtime_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_runtime_obj
  PUBLIC
    paleo_domain
    paleo_store_obj
    paleo_io_obj
    Qt6::Core
)

# services_core 的影像 LOD 等低层共享实现使用任务服务；runtime 不再反向依赖 core。
target_link_libraries(paleo_services_core_obj PUBLIC paleo_services_runtime_obj)

target_link_libraries(paleo_services INTERFACE paleo_services_runtime)

# #980 第四十五批：8 个算法/catalog/命令/崩溃/采样/能力/脚本作用域/快捷键
# services QTest 共享一个 runner；ctest 名称、逐项进程、输出文件、沙箱与 label
# 不变，只是不再重复链接 8 份 paleo_services 静态闭包。合并资格：测试类名唯一；
# helper 均在 anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/
# applicationFilePath 夹具依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。
# tst_errorhub_storm 因 RUN_SERIAL 压力属性保持独立；tst_horizontracksvc 因同一源
# 另编 perf lane 保持独立。
add_paleo_test_batch(tst_services_infra_contract_batch
  MODULE services
  LIBS paleo_services
  TESTS
    tst_algorithm_contract
    tst_cataloghealth
    tst_commandregistry
    tst_crashreport
    tst_crossplot_samples
    tst_i5_capabilitydescription
    tst_scriptprocessscope
    tst_shortcutregistry
  SOURCES
    tests/services/tst_algorithm_contract.cpp
    tests/services/tst_cataloghealth.cpp
    tests/services/tst_commandregistry.cpp
    tests/services/tst_crashreport.cpp
    tests/services/tst_crossplot_samples.cpp
    tests/services/tst_i5_capabilitydescription.cpp
    tests/services/tst_scriptprocessscope.cpp
    tests/services/tst_shortcutregistry.cpp)

# ==== merged from cmake/extra-services-capability.cmake ====
# services capability 注册表是高层投影：它汇总各特征库的 algorithm/capability
# 契约，因此必须位于 runtime/well/seismic/python 特征库之上，不能让低层 runtime
# 反向依赖这些库。

add_library(paleo_services_projectdata INTERFACE)
add_library(paleo_services_projectdata_obj OBJECT)

target_sources(paleo_services_projectdata_obj PRIVATE
  src/services/crossplotsources.cpp
  src/services/projectdata.cpp
  src/services/projectdata_relation.cpp
  src/services/projectdata_timedepth.cpp
  src/services/projectdatafactors.cpp
  src/services/projectdeviationsurvey.cpp
)

target_include_directories(paleo_services_projectdata_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_projectdata_obj PUBLIC
    paleo_services_core
    paleo_services_well_obj
    paleo_services_stratigraphy_obj
    paleo_domain
    paleo_seismic_sbm_facade
    paleo_store
    paleo_io
    Qt6::Core
)

target_link_libraries(paleo_services INTERFACE paleo_services_projectdata)

add_library(paleo_services_capability INTERFACE)
add_library(paleo_services_capability_obj OBJECT)

target_sources(paleo_services_capability_obj PRIVATE
  src/services/wellclustercapabilityspec.cpp
  src/services/petrophyscapabilityspec.cpp
  src/services/curveexpressioncapabilityspec.cpp
  src/services/traceinversioncapabilityspec.cpp
  src/services/synthetictracecapabilityspec.cpp
  src/services/pythonseismictracespec.cpp
  src/services/pythontableoutputspec.cpp
  src/services/pythonnumerictablespec.cpp
  src/services/pythongeneratedspec.cpp
  src/services/pythongeneratedoutputspec.cpp
  src/services/pythonanalysiscapabilityspec.cpp
  src/services/commandspec.cpp
  src/services/algorithmcontract.cpp
  src/services/algoparamschema.cpp
  src/services/algorithmspec.cpp
  src/services/algorithmspec_pilots.cpp
  src/services/algorithmspec_tile.cpp
  src/services/algorithmspec_unitonnx.cpp
  src/services/capabilitydescription.cpp
  src/services/capabilityspec.cpp
  src/services/geostaticapabilityspec.cpp
  src/services/pythoncapabilityspec.cpp
  src/services/unitonnxcapabilityspec.cpp
)

target_sources(paleo_services_capability_obj PRIVATE
  src/services/capabilitydescription.h
  src/services/wellclustercapabilityspec.h
  src/services/petrophyscapabilityspec.h
  src/services/curveexpressioncapabilityspec.h
  src/services/traceinversioncapabilityspec.h
  src/services/synthetictracecapabilityspec.h
  src/services/pythonseismictracespec.h
  src/services/pythontableoutputspec.h
  src/services/pythonnumerictablespec.h
  src/services/pythongeneratedspec.h
  src/services/pythongeneratedoutputspec.h
  src/services/pythonanalysiscapabilityspec.h
  src/services/commandspec.h
  src/services/capabilityspec.h
  src/services/geostaticapabilityspec.h
  src/services/pythoncapabilityspec.h
  src/services/unitonnxcapabilityspec.h
)

target_include_directories(paleo_services_capability_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_capability_obj
  PUBLIC
    paleo_services_core_obj
    paleo_algorithms_qgs_obj
    paleo_services_pythonanalysis_obj
    paleo_services_pythonruntime_obj
    paleo_domain
    paleo_store_obj
    paleo_io_obj
    Qt6::Core
)

target_link_libraries(paleo_services INTERFACE paleo_services_capability)

# ==== merged from cmake/extra-capability-host.cmake ====
# Native Host, publication and chat adapters belong to the shared capability path.
# P3e：capability 源已迁 paleo_workflow_capability
# tst_evidenceruntime 已由 extra-pi-agent.cmake 的 batch runner 注册（#1340），此处不再重复。

# ==== merged from cmake/extra-unit-analysis.cmake ====
target_sources(paleo_qgis_map_obj PRIVATE src/qgis/unitraster.cpp)
# P3d：seismic workflow 源已迁 paleo_workflow_seismic
# paleo_ui_link_reason: 依赖 PaleoMainWindow / mappingworkbench / layertreepanel 壳侧粘合
add_paleo_test(tst_mockseismicunit LIBS paleo_domain paleo_io paleo_linkage paleo_qgis_map paleo_services_runtime paleo_services_seismic paleo_services_stratigraphy paleo_store paleo_ui_mapping paleo_ui_seismic paleo_ui_shell paleo_workflow_mapping paleo_workflow_ops paleo_workflow_project paleo_workflow_seismic paleo_workflow MODULE domain)

target_sources(paleo_qgis_map_obj PRIVATE src/qgis/clusterassignmentgrid.cpp)
# P3d：seismic workflow 源已迁 paleo_workflow_seismic

# ==== merged from cmake/extra-io-perf.cmake ====
# wave/io-perf-cache (P4) — IO/服务层性能与缓存体系。
# 根 CMakeLists 的模块源列表不动（并行开发纪律）：新源/测试全部挂这里。
#
# 布线：
#   paleo_io        + cachecore/cachebudget/lrucache/lascache/lasalias/
#                    inflight/partialread/pathcanon/
#                    shacache/perffixtures/benchreport/segyindexstore/rasterpyramid
#   paleo_io_parse  + encodingdetect（纯字节解码；#1027 解析子库）
#                    + streaming（批3：流式行扫描字节基础设施）
#   paleo_store     + catalog/catalogindex
#   paleo_selfcheck + perfgroup（perf 组，QCoreApplication 即可）
#   zstd 可用则 paleo_io 链 zstd（D2.4/D1 压缩；缺失降级未压缩路径）

if(PALEO_ZSTD_TARGET)
  message(STATUS "io-perf: zstd cache compression (${PALEO_ZSTD_TARGET})")
  target_compile_definitions(paleo_io_obj PUBLIC PALEO_HAVE_ZSTD)
  target_link_libraries(paleo_io_obj PRIVATE ${PALEO_ZSTD_TARGET})
else()
  message(STATUS "io-perf: zstd not found — caches fall back to uncompressed payload")
endif()

target_sources(paleo_io_obj PRIVATE
  src/io/cachecore.h
  src/io/cachecore.cpp
  src/io/cachebudget.h
  src/io/cachebudget.cpp
  src/io/lrucache.h
  src/io/inflight.h
  src/io/lascache.h
  src/io/lascache.cpp
  src/io/lasalias.h
  src/io/lasalias.cpp
  src/io/pathcanon.h
  src/io/partialread.h
  src/io/partialread.cpp
  src/io/shacache.h
  src/io/shacache.cpp
  src/io/segyindexstore.h
  src/io/segyindexstore.cpp
  src/io/segyindexvalidate.h
  src/io/segyindexvalidate.cpp
  src/io/rasterpyramid.h
  src/io/rasterpyramid.cpp
  src/io/perffixtures.h
  src/io/perffixtures.cpp
  src/io/benchreport.h
  src/io/benchreport.cpp
)

target_sources(paleo_io_parse_obj PRIVATE
  src/io/encodingdetect.h
  src/io/encodingdetect.cpp
  src/io/streaming.h      # #1027 批3：流式行/GeoJSON 增量扫描（字节读基础设施）
  src/io/streaming.cpp
)

target_sources(paleo_store_obj PRIVATE
  src/catalog/catalogindex.h
  src/catalog/catalogindex.cpp
)

target_sources(paleo_selfcheck PRIVATE
  src/selfcheck/perfgroup.h
  src/selfcheck/perfgroup.cpp
)
target_link_libraries(paleo_selfcheck PRIVATE paleo_io paleo_store)

# ---- 测试（命名匹配 ctest -R 'perf|cache|catalog|import|index|layering'）----
# #980 第一批：8 个 cache/io QTest 共享一个 runner；ctest 名称、逐项进程、
# 输出文件、沙箱、label 与 RUN_SERIAL/perf 属性不变，只是不再重复链接 8 份
# paleo_io 静态闭包。合并资格已审计：无跨 TU 非静态符号冲突、无文件作用域
# 状态夹具；后续批次加入前也必须做同样审计。
add_paleo_test_batch(tst_cache_io_batch
  MODULE io
  LIBS paleo_io
  TESTS
    tst_cache_core
    tst_cache_las
    tst_perf_las
    tst_cache_segyindex
    tst_perf_segyindex
    tst_cache_pyramid
    tst_cache_pyramid_perf
    tst_cache_io
  SOURCES
    tests/io/tst_cache_core.cpp
    tests/io/tst_cache_las.cpp
    tests/io/tst_perf_las.cpp
    tests/io/tst_cache_segyindex.cpp
    tests/io/tst_perf_segyindex.cpp
    tests/io/tst_cache_pyramid.cpp
    tests/io/tst_cache_pyramid_perf.cpp
    tests/io/tst_cache_io.cpp)
# #980 第二十一批：5 个 io_parse 纯格式/字节边界 QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 5 份
# paleo_io_parse 静态闭包。合并资格已审计：测试类名唯一；helper 均在
# anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath
# 夹具依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。
# SFPKG/外委读取、workbook edges、welllogtext 与 projectparsers 依赖源树相对
# 夹具或 compile definitions，不进本批。
add_paleo_test_batch(tst_io_parse_format_batch
  MODULE io_parse
  LIBS paleo_io_parse Qt6::Core ZLIB::ZLIB
  TESTS
    tst_import_geoaffine
    tst_io_parse_coverage
    tst_io_sfpkg_write
    tst_io_ziparchive_unit
    tst_boundedread
    tst_timedeptool
    tst_segydecode
  SOURCES
    tests/io/tst_import_geoaffine.cpp
    tests/io/tst_io_parse_coverage.cpp
    tests/io/tst_io_sfpkg_write.cpp
    tests/io/tst_io_ziparchive_unit.cpp
    tests/io/tst_boundedread.cpp
    tests/io/tst_timedeptool.cpp
    tests/io/tst_segydecode.cpp)
# #980 第二十二/二十四批：14 个 io 核心格式/容器/并发边界 QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 10 份
# paleo_io 静态闭包。合并资格已审计：测试类名唯一；helper 均在 anonymous
# namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/applicationFilePath 夹具依赖、
# compile definitions、perf/RUN_SERIAL 属性或自定义 main。fixture/perf/UI/编排项不进本批。
add_paleo_test_batch(tst_io_core_batch
  MODULE io
  LIBS paleo_io Qt6::Core
  TESTS
    tst_io_atomicwrite
    tst_io_pathsegment
    tst_io_inflight
    tst_sattrio
    tst_projectfile_safety
    tst_segy_endian
    tst_io_importrows_derivation
    tst_snapshot_dedup
    tst_shacache
    tst_arearules
    tst_deviation_import
    tst_coldstart
    tst_constraintevidence
    tst_singlefactor_store
  SOURCES
    tests/io/tst_io_atomicwrite.cpp
    tests/io/tst_io_pathsegment.cpp
    tests/io/tst_io_inflight.cpp
    tests/io/tst_sattrio.cpp
    tests/io/tst_projectfile_safety.cpp
    tests/io/tst_segy_endian.cpp
    tests/io/tst_io_importrows_derivation.cpp
    tests/io/tst_snapshot_dedup.cpp
    tests/io/tst_shacache.cpp
    tests/io/tst_arearules.cpp
    tests/io/tst_deviation_import.cpp
    tests/io/tst_coldstart.cpp
    tests/io/tst_constraintevidence.cpp
    tests/io/tst_singlefactor_store.cpp)
# tst_import_geoaffine 已并入下方 #980 第二十一批 tst_io_parse_format_batch，保留 ctest 逻辑名不变。
# RUN_SERIAL：cold<50ms/warm<5ms 墙钟预算在并行 IO 负载下偶发超限——
# 计时抖动关回串行基线（同 CMakeLists tst_perf 先例）。
set_tests_properties(tst_cache_las PROPERTIES RUN_SERIAL TRUE)
# #758：LRU 命中墙钟比率门（warmMs < coldMs/2.0，零余量）从
# tst_cache_pyramid::tileLruHitFast 拆出独立成 perf 标签测试（perf + RUN_SERIAL
# 由 cmake/paleo-test-labels.cmake 统一登记）——功能测试只留字节一致性与命中计数
# 等语义断言，-LE perf 不再丢瓦片金字塔的功能覆盖。
# tst_cache_async 已并入 extra-well-logset.cmake 的 #980 第四十四批 runner。
add_paleo_test(tst_perf_regress LIBS paleo_io paleo_store MODULE io)
# 审计 01 M5：基线按源码树绝对路径找（构建目录在源码树外也能命中）。
target_compile_definitions(tst_perf_regress PRIVATE PALEO_SOURCE_DIR="${CMAKE_SOURCE_DIR}")

# ==== merged from cmake/extra-io-boundary.cmake ====
# issue-1027 io 边界第一批：解析支撑与持久化感知读面。
# 根 CMakeLists 的模块源列表不动（并行开发纪律）：新源全部挂这里。
#
# 布线语义：
#   largeallocationaudit —— 解析器自报大对象分配的独立审计存储；
#                           CacheBudgetManager 只做兼容转发，解析器不再反向依赖缓存。
#                           第二批编入 paleo_io_parse，使该子库可独立链接。
#   projectwelllogread   —— 工程内 native-model 绑定优先的井曲线读门面；
#                           welllogread 保持纯格式分派。
#   wellfileread.h       —— 工程内井表读门面对外头（实现原已登记在
#                           extra-data-service.cmake）。

target_sources(paleo_io_parse_obj PRIVATE
  src/io/largeallocationaudit.h
  src/io/largeallocationaudit.cpp
)

target_sources(paleo_io_obj PRIVATE
  src/io/projectwelllogread.h
  src/io/projectwelllogread.cpp
  src/io/wellfileread.h
)

# ==== merged from cmake/extra-property-modeling.cmake ====
# goal/property-modeling：地层格架、井曲线粗化、IDW 充填、属性体工作流
# goal/prop-model-v2 增量：断块错位（faultoffset）+ 序贯高斯充填（sgsfill，
# 消费 geostat::sgs3——paleo_algorithms 内部跨子目录链接）。
# 五个无夹具 stratgrid 纯数值核测试已并入 #980 第十七批 tst_property_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algo_well_obj PRIVATE
  src/algorithms/stratgrid/stratgrid.cpp
  src/algorithms/stratgrid/upscale.cpp
  src/algorithms/stratgrid/propfill.cpp
  src/algorithms/stratgrid/faultoffset.cpp
  src/algorithms/stratgrid/sgsfill.cpp
  src/algorithms/stratgrid/objectmodel.cpp
)
# P3h：ops 源已迁 paleo_workflow_ops
# P4c：源已迁出 paleo_ui
add_paleo_test(tst_upscale LIBS paleo_algorithms paleo_io
  SOURCES tests/algorithms/tst_upscale.cpp
  MODULE algorithms
)
target_compile_definitions(tst_upscale PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
add_paleo_test(tst_propworkflow LIBS paleo_workflow Qt6::Widgets MODULE workflow)
# PR-2.1：VersionedAssetSession / GpkgWorkingCopyStore 生命周期与旧工程兼容。
add_paleo_test(tst_versionedassetsession LIBS paleo_workflow MODULE workflow)
# paleo_ui_link_reason: 主测 propertymodelpanel；虽用 seismic3d 视口，面板仍在裸 paleo_ui
add_paleo_test(tst_propmodelperf LIBS paleo_workflow Qt6::Widgets MODULE workflow)
target_compile_definitions(tst_propmodelperf PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")

# ==== merged from cmake/extra-shell-lifecycle.cmake ====
# cmake/extra-shell-lifecycle.cmake — issue 批次：工程生命周期 × 组装根接线
# （#275 UIS-07 / #282 UIS-09 / #236 工程切换残留批）壳级回归。
# 伞式（app 面全栈）：AppContext + PaleoMainWindow + attachWorkflows 真实壳驱动。
add_paleo_test(tst_shell_projectlifecycle LIBS paleo_app paleo_domain paleo_io paleo_qgis_map paleo_services_preview paleo_services_runtime paleo_store paleo_ui_common paleo_ui_data paleo_ui_mapping paleo_ui_notify paleo_ui_preview paleo_ui_seismic paleo_ui_shell paleo_workflow_aichat paleo_workflow_capability paleo_workflow_mapping paleo_workflow_ops paleo_workflow_project paleo_workflow_seismic MODULE app)
# review M1：drainTasks 超时后 ~AppContext 不得在仍运行的 worker 脚下析构服务。
add_paleo_test(tst_appcontext_drain LIBS paleo_app paleo_services_runtime paleo_workflow_ops MODULE app)

# ==== merged from cmake/extra-ux.cmake ====
# wave/ux-polish — UX 方向新源文件/测试/翻译挂点（CMakeLists 模块表禁改，见
# CMakeLists.txt「并行开发挂点」注释）。
# ---- i18n（可选，缺组件不断构建）----
# lupdate 骨架：translations/paleo_zh_CN.ts；更新走 tools/update_translations.sh
# （脚本自带 lupdate 探测——PATH/Qt 专有路径都找）。这里只挂一个手动 target：
#   ninja paleo_translations
# 不进默认构建（ translations 是翻译者动作，不是编译依赖）。
find_program(PALEO_LUPDATE NAMES lupdate lupdate-qt6
             PATHS /usr/lib/qt6/bin /usr/lib/qt6/libexec)
add_custom_target(paleo_translations
  COMMAND ${CMAKE_COMMAND} -E env bash
          ${CMAKE_SOURCE_DIR}/tools/update_translations.sh
  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  COMMENT "lupdate → translations/*.ts（骨架更新）"
  VERBATIM)
if(NOT PALEO_LUPDATE)
  message(STATUS "lupdate 不在常见路径——paleo_translations target 仍可用（脚本自行探测），构建不受影响")
endif()

# ---- i18n 编译与资源打包（lrelease + .qm + Qt resource）----
# 目标：编译 translations/paleo_zh_CN.ts -> paleo_zh_CN.qm 并打包进 :/i18n/paleo_zh_CN.qm
find_package(Qt6 QUIET COMPONENTS LinguistTools)
if(TARGET Qt6::lrelease)
  set(PALEO_LRELEASE_EXECUTABLE Qt6::lrelease)
else()
  find_program(PALEO_LRELEASE NAMES lrelease lrelease-qt6 lrelease6
               PATHS /usr/lib/qt6/bin /usr/lib/qt6/libexec /usr/bin)
  if(PALEO_LRELEASE)
    set(PALEO_LRELEASE_EXECUTABLE "${PALEO_LRELEASE}")
  endif()
endif()

if(PALEO_LRELEASE_EXECUTABLE)
  set(PALEO_ZH_CN_TS "${CMAKE_SOURCE_DIR}/translations/paleo_zh_CN.ts")
  set(PALEO_ZH_CN_QM "${CMAKE_CURRENT_BINARY_DIR}/translations/paleo_zh_CN.qm")

  add_custom_command(
    OUTPUT "${PALEO_ZH_CN_QM}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/translations"
    COMMAND ${PALEO_LRELEASE_EXECUTABLE} "${PALEO_ZH_CN_TS}" -qm "${PALEO_ZH_CN_QM}"
    DEPENDS "${PALEO_ZH_CN_TS}"
    COMMENT "Compiling translations/paleo_zh_CN.ts -> paleo_zh_CN.qm via lrelease"
    VERBATIM
  )

  # 英文目录 paleo_en.qm（UI 重设计 U1）：应用仍不全局安装英文目录（英文骨架大多 unfinished），
  # 只供 Ctrl+K 命令搜索按英文标题匹配（PaleoCommands 上下文，见 paleomainwindow_commands.cpp）。
  set(PALEO_EN_TS "${CMAKE_SOURCE_DIR}/translations/paleo_en.ts")
  set(PALEO_EN_QM "${CMAKE_CURRENT_BINARY_DIR}/translations/paleo_en.qm")
  add_custom_command(
    OUTPUT "${PALEO_EN_QM}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/translations"
    COMMAND ${PALEO_LRELEASE_EXECUTABLE} "${PALEO_EN_TS}" -qm "${PALEO_EN_QM}"
    DEPENDS "${PALEO_EN_TS}"
    COMMENT "Compiling translations/paleo_en.ts -> paleo_en.qm via lrelease"
    VERBATIM
  )

  # 显式构建目标：
  #   ninja paleo_lrelease   - 编译翻译 .qm
  #   ninja translations     - 标准别名（与 QGIS/Qt 生态习惯对齐）
  # 挂 ALL 保证 cmake --build build 默认构建时自动产出 .qm 无需手动步骤
  add_custom_target(paleo_lrelease ALL DEPENDS "${PALEO_ZH_CN_QM}" "${PALEO_EN_QM}")
  add_custom_target(translations DEPENDS paleo_lrelease)
  add_custom_target(paleo_qm DEPENDS paleo_lrelease)

  # 打包进 Qt resource 嵌入 paleo_ui（提供 :/i18n/paleo_zh_CN.qm）
  set_source_files_properties("${PALEO_ZH_CN_QM}" PROPERTIES
    GENERATED TRUE
    QT_RESOURCE_ALIAS "paleo_zh_CN.qm"
  )
  set_source_files_properties("${PALEO_EN_QM}" PROPERTIES
    GENERATED TRUE
    QT_RESOURCE_ALIAS "paleo_en.qm"
  )
  # translations qrc is embedded onto paleo_shell in cmake/paleo-domain-shared.cmake.
else()
  message(WARNING "lrelease 未找到（请安装 qt6-tools-dev / qttools）——无法编译 translations/*.qm")
endif()

# tst_dockmanager 已并入 paleo-tests.cmake 的 #980 第四十八批 runner。
# tst_workspacedocuments 已并入 paleo-tests.cmake 的 #980 第四十九批 runner。
add_paleo_test(tst_shell_chrome LIBS paleo_app paleo_io paleo_qgis_map paleo_services_runtime paleo_ui_common paleo_ui_data paleo_ui_edittools paleo_ui_preview paleo_ui_shell MODULE app)   # goal7/ui-shell：真实主窗 dock 策略在保存/恢复/重置布局后保持（伞式，同 tst_ui 模式）
add_paleo_test(tst_shell_redesign_budget
  LIBS paleo_app paleo_io paleo_qgis_map paleo_services_runtime paleo_ui_common paleo_ui_data paleo_ui_edittools paleo_ui_preview paleo_ui_shell paleo_ui_stratigraphy paleo_linkage paleo_ui_host paleo_services_host paleo_domain
  SOURCES tests/ui/tst_shell_redesign_budget.cpp
  MODULE ui
)
add_paleo_test(tst_workbench_chrome
  LIBS paleo_app paleo_io paleo_qgis_map paleo_services_runtime paleo_ui_chrome paleo_ui_common paleo_ui_data paleo_ui_docking paleo_ui_edittools paleo_ui_preview paleo_ui_shell paleo_ui_theme paleo_linkage paleo_ui_host paleo_services_host paleo_domain
  SOURCES tests/ui/tst_workbench_chrome.cpp
  MODULE ui
)
add_paleo_test(tst_workbench_p5_views
  LIBS paleo_app paleo_io paleo_qgis_map paleo_services_runtime paleo_ui_chrome paleo_ui_common paleo_ui_data paleo_ui_docking paleo_ui_edittools paleo_ui_dashboard paleo_ui_preview paleo_ui_seismic paleo_ui_shell paleo_ui_theme paleo_ui_wellcomposite paleo_ui_wellsection paleo_workflow_seismic paleo_linkage paleo_ui_host paleo_services_host paleo_domain
  SOURCES tests/ui/tst_workbench_p5_views.cpp
  MODULE ui
)

# ---- l10n 门禁与变异自检（Milestone 5 / R5）----
if(NOT Python3_EXECUTABLE)
  if(PALEO_PYTHON3)
    set(Python3_EXECUTABLE "${PALEO_PYTHON3}")
  else()
    find_program(Python3_EXECUTABLE NAMES python3 python)
  endif()
endif()

if(Python3_EXECUTABLE)
  add_test(NAME l10n COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/check_l10n.py)
  add_test(NAME l10n_selftest COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/check_l10n.py --selftest)
  set_tests_properties(l10n l10n_selftest
                       PROPERTIES LABELS "l10n"
                                  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                                  # #767：同 paleo-test-infra 的 Python 闸门口径——
                                  # 不在源码树留字节码（__pycache__）。
                                  ENVIRONMENT "PYTHONUTF8=1;PYTHONDONTWRITEBYTECODE=1")
  # #755：translations/*.ts 陈旧度棘轮接进 ctest（此前只有 lint 车道 Source gates
  # 跑它，linux/windows 必过车道看不见）。接线即红属预期——#780-#815 批次新增
  # tr() 未跑 lupdate，缺失数已超基线（lint 必红）。修复路径是一次集中 lupdate +
  # 翻译补齐后 `--update-baseline` 把基线降下来；**不许靠上调基线换绿**（棘轮只降
  # 不升，AGENTS.md 基线纪律）。当前红已在 docs/ci/known-reds.json 登记。
  add_test(NAME check_ts_stale COMMAND ${Python3_EXECUTABLE}
           ${CMAKE_SOURCE_DIR}/tools/check_ts_stale.py)
  add_test(NAME check_ts_stale_selftest COMMAND ${Python3_EXECUTABLE}
           ${CMAKE_SOURCE_DIR}/tools/check_ts_stale.py --selftest)
  set_tests_properties(check_ts_stale check_ts_stale_selftest
                       PROPERTIES LABELS "l10n"
                                  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                                  ENVIRONMENT "PYTHONUTF8=1;PYTHONDONTWRITEBYTECODE=1")
endif()

# ==== merged from cmake/extra-test-deepening.cmake ====
# goal/test-deepening — 方向52：测试深化——零测试头清零 + dataChanged 增量通道
# 新增测试集中在此，根 CMakeLists.txt 保持最小挂点，并行分支零冲突。

# A 线：原子写与防损坏测试套件 + 零测试头清零套件
# tst_metadata_atomicfile 已并入 #980 第四批 tst_metadata_store_batch
#（cmake/paleo-tests.cmake），保留 ctest 逻辑名不变。
# tst_inversion_volume 已并入 #980 第十四批 tst_inversion_algorithms_batch，保留 ctest 逻辑名不变。
# tst_io_ziparchive_unit 已并入 #980 第二十一批 tst_io_parse_format_batch，保留 ctest 逻辑名不变。
# tst_io_atomicwrite / tst_io_pathsegment / tst_io_inflight 已并入 #980 第二十二批 tst_io_core_batch，保留 ctest 逻辑名不变。
# tst_catalog_catalogindex 已并入 #980 第二批 tst_catalog_store_batch
#（cmake/extra-catalog-sqlite.cmake），保留 ctest 逻辑名不变。
# 四个 domain 记录/数值测试已并入 #980 第九批 tst_domain_batch（cmake/paleo-tests.cmake），保留 ctest 逻辑名不变。
# tst_io_laswriter 已并入 #980 第十一批 tst_welllog_format_batch，保留 ctest 逻辑名不变。
# tst_geostat_linsolve / tst_geostat_neighborhood 已并入 #980 第六批
# tst_geostat_algorithms_batch（cmake/paleo-tests.cmake），ctest 逻辑名不变。
# tst_singlefactor_cartographicsmooth / tst_singlefactor_structural_unit 已并入 #980 第三批
# tst_singlefactor_algorithms_batch（cmake/paleo-tests.cmake），保留 ctest 逻辑名不变。

# B 线：增量更新通道与状态保留测试套件
# tst_dataops_incremental 已并入 paleo-tests.cmake 的 #980 第四十九批 runner。

# ==== merged from cmake/extra-b-runtime-lifecycle.cmake ====
# goal/b-runtime-lifecycle — 任务 B（#959/#960）：用户脚本/REPL 的 Windows
# 创建时进程树所有权（scriptprocessscope，Unix 为无操作保形层）与受控
# Python 的认证私有执行视图/租约/恢复（pythonsandbox_windows_view）。
# 单元，非 Windows 平台仅保住挂点、不产符号。
target_sources(paleo_services_pythonruntime_obj PRIVATE
  src/services/pythonsandbox_windows_view.cpp
  src/services/pythonsandbox_windows_view_logic.cpp)
# tst_scriptprocessscope 已并入 extra-services-runtime.cmake 的 #980 第四十五批 runner。
# tst_pythonsandbox_view_journal 已并入 extra-agent-python.cmake 的 #980 第三十九批 runner。


# PR-2.4：ExportJobPipeline 与 io 超大文件拆出的兄弟 TU。
# ExportJobPipeline 落 paleo_services_runtime_obj（与 paleo_services_core_obj 同在
# paleo_runtime 共享库）：巨库源冻结闸禁止向 paleo_services_core 追加新源。
# dlisparser / outsourceworkbook 原登记在 cmake/paleo-modules-data.cmake（#1695 亦修改该文件），此处不改它。
target_sources(paleo_services_runtime_obj PRIVATE src/services/exportjobpipeline.cpp src/services/exportjobpipeline.h)
target_sources(paleo_io_parse_obj PRIVATE
  src/io/outsourceworkbook_read.cpp
  src/io/outsourceworkbook_internal.h
  src/io/dlisparser_eflr.cpp
  src/io/dlisparser_walk.cpp
  src/io/dlisparser_internal.h)
target_sources(paleo_workflow_ops_obj PRIVATE src/workflow/wellsitingworkflow_scenario.cpp src/workflow/wellsitingworkflow_internal.h)
