# Phase 4 Modular Domain SHARED DLL assembly (after extra-*.cmake register all *_obj sources).
# Partitions the remaining 39 domain object libraries into 7 acyclic shared DLLs:
#   paleo_domain_services -> paleo_domain_workflow -> paleo_domain_mapping_wf
#                         \-> paleo_domain_ui_wells -> paleo_domain_ui_seismic
#                         \-> paleo_domain_ui_workspace -> paleo_shell

# 1. Domain Services + Linkage + Remote/Chat AI
set(_paleo_domain_services_public
  paleo_core_sdk
  paleo_runtime
  paleo_data_gis
  paleo_deps
  paleo_seismic_sbm_facade
  Qt6::Core
  Qt6::Network
)
if(PALEO_HAVE_ORT)
  list(APPEND _paleo_domain_services_public paleo_ai_onnx)
endif()

set(_paleo_domain_services_private "")
if(TARGET Qt6Keychain::Qt6Keychain)
  list(APPEND _paleo_domain_services_private Qt6Keychain::Qt6Keychain)
endif()

paleo_add_core_shared(paleo_domain_services
  EXPORT_DEFINE PALEO_DOMAIN_SERVICES_EXPORTS
  OBJECT_LIBS
    paleo_services_stratigraphy_obj
    paleo_services_well_obj
    paleo_services_projectdata_obj
    paleo_services_seismic_obj
    paleo_services_preview_obj
    paleo_services_piagent_obj
    paleo_linkage_obj
    paleo_ai_obj
  LINK_PUBLIC ${_paleo_domain_services_public}
  LINK_PRIVATE ${_paleo_domain_services_private}
)
if(PALEO_HAVE_ORT)
  target_compile_definitions(paleo_domain_services PUBLIC PALEO_HAVE_ORT=1)
endif()
target_link_libraries(paleo_services_stratigraphy INTERFACE paleo_domain_services)
target_link_libraries(paleo_services_well INTERFACE paleo_domain_services)
target_link_libraries(paleo_services_projectdata INTERFACE paleo_domain_services)
target_link_libraries(paleo_services_seismic INTERFACE paleo_domain_services)
target_link_libraries(paleo_services_preview INTERFACE paleo_domain_services)
target_link_libraries(paleo_services_piagent INTERFACE paleo_domain_services)
target_link_libraries(paleo_linkage INTERFACE paleo_domain_services)
target_link_libraries(paleo_ai INTERFACE paleo_domain_services)

# 2. Core & Domain Workflow
set(_paleo_domain_workflow_public
  paleo_core_sdk
  paleo_runtime
  paleo_data_gis
  paleo_domain_services
  paleo_deps
  Qt6::Core
  Qt6::Gui
  Qt6::Network
)
if(PALEO_HAVE_ORT)
  list(APPEND _paleo_domain_workflow_public paleo_ai_onnx)
endif()

paleo_add_core_shared(paleo_domain_workflow
  EXPORT_DEFINE PALEO_DOMAIN_WORKFLOW_EXPORTS
  OBJECT_LIBS
    paleo_workflow_ops_obj
    paleo_workflow_project_obj
    paleo_workflow_session_obj
    paleo_workflow_dataops_obj
    paleo_workflow_results_obj
    paleo_workflow_python_obj
    paleo_workflow_llmdiagnostics_obj
    paleo_workflow_tile_obj
    paleo_workflow_unitonnx_obj
    paleo_workflow_stratigraphy_obj
    paleo_workflow_seismic_obj
  LINK_PUBLIC ${_paleo_domain_workflow_public}
)
target_link_libraries(paleo_workflow_ops INTERFACE paleo_domain_workflow)
target_link_libraries(paleo_workflow_project INTERFACE paleo_domain_workflow)
target_link_libraries(paleo_workflow_session INTERFACE paleo_domain_workflow)
target_link_libraries(paleo_workflow_dataops INTERFACE paleo_domain_workflow)
target_link_libraries(paleo_workflow_results INTERFACE paleo_domain_workflow)
target_link_libraries(paleo_workflow_python INTERFACE paleo_domain_workflow)
target_link_libraries(paleo_workflow_llmdiagnostics INTERFACE paleo_domain_workflow)
target_link_libraries(paleo_workflow_tile INTERFACE paleo_domain_workflow)
target_link_libraries(paleo_workflow_unitonnx INTERFACE paleo_domain_workflow)
target_link_libraries(paleo_workflow_stratigraphy INTERFACE paleo_domain_workflow)
target_link_libraries(paleo_workflow_seismic INTERFACE paleo_domain_workflow)

# 3. Mapping & AI Capability Workflow
paleo_add_core_shared(paleo_domain_mapping_wf
  EXPORT_DEFINE PALEO_DOMAIN_MAPPING_WF_EXPORTS
  OBJECT_LIBS
    paleo_workflow_mapping_obj
    paleo_wf_constraint_obj
    paleo_wf_facies_obj
    paleo_wf_sourcesink_obj
    paleo_wf_propertymodel_obj
    paleo_workflow_capability_obj
    paleo_workflow_aichat_obj
  LINK_PUBLIC
    paleo_core_sdk
    paleo_runtime
    paleo_data_gis
    paleo_domain_services
    paleo_domain_workflow
    paleo_deps
    Qt6::Core
)
target_link_libraries(paleo_workflow_mapping INTERFACE paleo_domain_mapping_wf)
target_link_libraries(paleo_workflow_capability INTERFACE paleo_domain_mapping_wf)
target_link_libraries(paleo_workflow_aichat INTERFACE paleo_domain_mapping_wf)

# 4. Wells / Stratigraphy / Common / EditTools UI
paleo_add_core_shared(paleo_domain_ui_wells
  EXPORT_DEFINE PALEO_DOMAIN_UI_WELLS_EXPORTS
  OBJECT_LIBS
    paleo_ui_common_obj
    paleo_ui_edittools_obj
    paleo_ui_wellcomposite_obj
    paleo_ui_wellsection_obj
    paleo_ui_stratigraphy_obj
  LINK_PUBLIC
    paleo_core_sdk
    paleo_runtime
    paleo_data_gis
    paleo_ui_kit
    paleo_domain_services
    paleo_domain_workflow
    paleo_ui_deps
    Qt6::Widgets
)
target_link_libraries(paleo_ui_common INTERFACE paleo_domain_ui_wells)
target_link_libraries(paleo_ui_edittools INTERFACE paleo_domain_ui_wells)
target_link_libraries(paleo_ui_wellcomposite INTERFACE paleo_domain_ui_wells)
target_link_libraries(paleo_ui_wellsection INTERFACE paleo_domain_ui_wells)
target_link_libraries(paleo_ui_stratigraphy INTERFACE paleo_domain_ui_wells)

# 5. Seismic Section & 3D UI
paleo_add_core_shared(paleo_domain_ui_seismic
  EXPORT_DEFINE PALEO_DOMAIN_UI_SEISMIC_EXPORTS
  OBJECT_LIBS
    paleo_ui_seismic_obj
  SOURCES
    resources/seismic_shaders.qrc
  LINK_PUBLIC
    paleo_core_sdk
    paleo_runtime
    paleo_data_gis
    paleo_ui_kit
    paleo_domain_services
    paleo_domain_workflow
    paleo_domain_mapping_wf
    paleo_domain_ui_wells
    paleo_seismic_sbm_facade
    paleo_ui_deps
    Qt6::Widgets
)
target_link_libraries(paleo_ui_seismic INTERFACE paleo_domain_ui_seismic)

# 6. Workspace Pages (Data, Preview, Layout, Mapping, AI)
paleo_add_core_shared(paleo_domain_ui_workspace
  EXPORT_DEFINE PALEO_DOMAIN_UI_WORKSPACE_EXPORTS
  OBJECT_LIBS
    paleo_ui_data_obj
    paleo_ui_preview_obj
    paleo_ui_layout_obj
    paleo_ui_mapping_obj
    paleo_ui_ai_obj
  LINK_PUBLIC
    paleo_core_sdk
    paleo_runtime
    paleo_data_gis
    paleo_ui_kit
    paleo_domain_services
    paleo_domain_workflow
    paleo_domain_mapping_wf
    paleo_domain_ui_wells
    paleo_domain_ui_seismic
    paleo_ui_deps
    Qt6::Widgets
    Qt6::Network
)
target_link_libraries(paleo_ui_data INTERFACE paleo_domain_ui_workspace)
target_link_libraries(paleo_ui_preview INTERFACE paleo_domain_ui_workspace)
target_link_libraries(paleo_ui_layout INTERFACE paleo_domain_ui_workspace)
target_link_libraries(paleo_ui_mapping INTERFACE paleo_domain_ui_workspace)
target_link_libraries(paleo_ui_ai INTERFACE paleo_domain_ui_workspace)

# 7. Application Shell + Composition Root
paleo_add_core_shared(paleo_shell
  EXPORT_DEFINE PALEO_SHELL_EXPORTS
  OBJECT_LIBS
    paleo_ui_shell_obj
    paleo_ui_shell_agent_obj
    paleo_ui_shell_seismic_obj
    paleo_ui_shell_wells_obj
    paleo_ui_shell_mapping_obj
    paleo_ui_shell_workflow_obj
    paleo_ui_shell_panels_obj
    paleo_ui_shell_host_obj
    paleo_app_agentproviders_obj
    paleo_app_obj
  LINK_PUBLIC
    paleo_core_sdk
    paleo_runtime
    paleo_data_gis
    paleo_ui_kit
    paleo_domain_services
    paleo_domain_workflow
    paleo_domain_mapping_wf
    paleo_domain_ui_wells
    paleo_domain_ui_seismic
    paleo_domain_ui_workspace
    paleo_sbm
    paleo_seismic_sbm_facade
    paleo_deps
    paleo_ui_deps
    Qt6::Widgets
)
if(PALEO_LRELEASE_EXECUTABLE)
  qt6_add_resources(paleo_shell "translations"
    PREFIX "/i18n"
    FILES "${PALEO_ZH_CN_QM}" "${PALEO_EN_QM}"
  )
endif()
target_link_libraries(paleo_ui_shell INTERFACE paleo_shell)
target_link_libraries(paleo_ui_shell_host INTERFACE paleo_shell)
target_link_libraries(paleo_app_agentproviders INTERFACE paleo_shell)
target_link_libraries(paleo_app INTERFACE paleo_shell)

if(NOT WIN32)
  set(_paleo_domain_install_rpath
    "$ORIGIN"
    "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
    "$ORIGIN/../lib")
  list(REMOVE_DUPLICATES _paleo_domain_install_rpath)
  set_target_properties(
    paleo_domain_services
    paleo_domain_workflow
    paleo_domain_mapping_wf
    paleo_domain_ui_wells
    paleo_domain_ui_seismic
    paleo_domain_ui_workspace
    paleo_shell
    PROPERTIES
      INSTALL_RPATH "${_paleo_domain_install_rpath}"
      INSTALL_RPATH_USE_LINK_PATH FALSE)
endif()
install(TARGETS
  paleo_domain_services
  paleo_domain_workflow
  paleo_domain_mapping_wf
  paleo_domain_ui_wells
  paleo_domain_ui_seismic
  paleo_domain_ui_workspace
  paleo_shell
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})

# PR-2.1：constraintworkflow.cpp 拆出的 constraintworkflow_edit.cpp 仍归 paleo_workflow_mapping_obj
#（同一 paleo_domain_mapping_wf，类导出宏不变）。#1695 仍 OPEN，按约定不改 cmake/extra-domain-mapping.cmake，
# 故在其之后加载的本文件追加登记。
target_sources(paleo_workflow_mapping_obj PRIVATE
  src/workflow/constraintworkflow_edit.cpp
)
