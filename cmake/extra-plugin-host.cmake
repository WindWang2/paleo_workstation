# Phase 1C: Host / Feature-Plugin interface seam (IPaleoAppContext, IPaleoShellHost, IPaleoFeaturePlugin).
# Contracts stay free of QGIS/concrete shell types so runtime plugins can link only core SDK layers.

add_library(paleo_services_host INTERFACE)
add_library(paleo_services_host_obj OBJECT
  src/services/host/ipaleoappcontext.h
  src/services/host/ipaleofeatureplugin.h
  src/services/host/pluginshelldeclaration.h
  src/services/host/ilocalonnxbackend.h
  src/services/host/paleohostregistry.h
  src/services/host/paleohostregistry.cpp
  src/services/host/paleopluginhost.h
  src/services/host/paleopluginhost.cpp
  src/services/workspace/viewdescriptor.h
  src/services/workspace/viewdescriptor.cpp
)
target_include_directories(paleo_services_host_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_services_host_obj PUBLIC paleo_domain paleo_services_runtime_obj Qt6::Core)
target_link_libraries(paleo_services INTERFACE paleo_services_host)

add_library(paleo_ui_host INTERFACE)
add_library(paleo_ui_host_obj OBJECT
  src/ui/host/activeviewtracker.h
  src/ui/host/activeviewtracker.cpp
  src/ui/host/idatapagehost.h
  src/ui/host/ipaleoshellhost.h
  src/ui/host/iprojectsaveparticipant.h
  src/ui/host/ipaleoview.h
  src/ui/host/shellhookregistry.h
  src/ui/host/shellhookregistry.cpp
  src/ui/host/viewregistry.h
  src/ui/host/viewregistry.cpp
)
target_include_directories(paleo_ui_host_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_host_obj PUBLIC paleo_services_host paleo_services_capability paleo_services_runtime paleo_domain Qt6::Widgets)
target_link_libraries(paleo_ui_shell_obj PUBLIC paleo_ui_host)
target_link_libraries(paleo_ui INTERFACE paleo_ui_host)

add_library(paleo_ui_shell_host INTERFACE)
add_library(paleo_ui_shell_host_obj OBJECT
  src/ui/host/paleoshellhostadapter.h
  src/ui/host/paleoshellhostadapter.cpp
)
target_include_directories(paleo_ui_shell_host_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_shell_host_obj PUBLIC paleo_ui_shell_obj paleo_ui_docking paleo_ui_host paleo_workflow_ops paleo_workflow_capability)
target_link_libraries(paleo_ui INTERFACE paleo_ui_shell_host)

target_sources(paleo_app_obj PRIVATE
  src/app/appcontexthostadapter.h
  src/app/appcontexthostadapter.cpp
)
target_link_libraries(paleo_app_obj PUBLIC paleo_ui_shell_host_obj paleo_services_host)




paleo_add_feature_plugin(tst_plugin_alpha
  OUTPUT_DIR "${PALEO_TEST_PLUGIN_OUTPUT_DIR}"
  SOURCES tests/plugins/tst_plugin_alpha.cpp
  LINK_PRIVATE paleo_services_host Qt6::Core
)

paleo_add_feature_plugin(tst_plugin_beta
  OUTPUT_DIR "${PALEO_TEST_PLUGIN_OUTPUT_DIR}"
  SOURCES tests/plugins/tst_plugin_beta.cpp
  LINK_PRIVATE paleo_services_host Qt6::Core
)

paleo_add_feature_plugin(tst_plugin_badabi
  OUTPUT_DIR "${PALEO_TEST_PLUGIN_OUTPUT_DIR}"
  SOURCES tests/plugins/tst_plugin_badabi.cpp
  LINK_PRIVATE paleo_services_host Qt6::Core
)

if(PALEO_HAVE_ORT)
  paleo_add_feature_plugin(paleo_plugin_onnx
    SOURCES
      src/ai/onnxplugin.h
      src/ai/onnxplugin.cpp
    LINK_PRIVATE
      paleo_ai_onnx
      paleo_services_host
      Qt6::Core
  )
  install(TARGETS paleo_plugin_onnx
    LIBRARY DESTINATION plugins
    RUNTIME DESTINATION plugins)
endif()

paleo_add_feature_plugin(paleo_plugin_data_preview
  OBJECT_LIBS
    paleo_ui_dashboard_obj
  SOURCES
    src/app/plugins/datapreviewfeatureplugin.h
    src/app/plugins/datapreviewfeatureplugin.cpp
  LINK_PRIVATE
    paleo_ui_data
    paleo_ui_preview
    paleo_services_preview
    paleo_services_well
    paleo_linkage
    paleo_ui_host
    paleo_services_host
    paleo_ui_kit
    paleo_runtime_host
    paleo_core_sdk
    Qt6::Widgets
)

paleo_add_feature_plugin(paleo_plugin_stratigraphy
  OBJECT_LIBS
    paleo_services_stratigraphy_edit_obj
    paleo_workflow_stratigraphy_obj
    paleo_ui_stratigraphy_obj
  SOURCES
    src/app/plugins/stratigraphyfeatureplugin.h
    src/app/plugins/stratigraphyfeatureplugin.cpp
  LINK_PRIVATE
    paleo_domain_ui_wells
    paleo_domain_workflow
    paleo_domain_services
    paleo_ui_host
    paleo_services_host
    paleo_ui_kit
    paleo_store
    paleo_io
    paleo_runtime_host
    paleo_core_sdk
    Paleo::paleo_data_service
    Paleo::paleo_stratigraphy_service
    Qt6::Core
    Qt6::Widgets
)

paleo_add_feature_plugin(paleo_plugin_seismic
  OBJECT_LIBS
    paleo_ui_seismic_sectionobj_obj
  SOURCES
    src/app/plugins/seismicfeatureplugin.h
    src/app/plugins/seismicfeatureplugin.cpp
    src/app/plugins/seismicfeatureplugin_wiring.h
    src/app/plugins/seismicfeatureplugin_wiring.cpp
    src/app/plugins/seismicfeatureplugin_datalist_draw.cpp
    src/app/plugins/seismicfeatureplugin_commands.cpp
  LINK_PRIVATE
    paleo_ui_data
    paleo_ui_seismic
    paleo_workflow_seismic
    paleo_qgis_map
    paleo_ui_icons
    paleo_ui_docking
    paleo_ui_host
    paleo_services_host
    paleo_data_gis
    paleo_data_gis_gui
    paleo_ui_kit
    paleo_store
    paleo_runtime_host
    paleo_core_sdk
    Qt6::Widgets
)

paleo_add_feature_plugin(paleo_plugin_ai_agent
  OBJECT_LIBS
    paleo_workflow_llmdiagnostics_obj
    paleo_ui_aiconfig_obj
    paleo_workflow_pythonconsole_obj
    paleo_ui_pythonconsole_obj
  SOURCES
    src/app/plugins/aiagentfeatureplugin.h
    src/app/plugins/aiagentfeatureplugin.cpp
  LINK_PRIVATE
    paleo_ui_ai
    paleo_workflow_aichat
    paleo_workflow_python
    paleo_ai
    paleo_services_pythonruntime
    paleo_ui_host
    paleo_services_host
    paleo_ui_kit
    paleo_runtime
    paleo_core_sdk
    Qt6::Network
    Qt6::Widgets
)

paleo_add_feature_plugin(paleo_plugin_wells
  OBJECT_LIBS
    paleo_ui_welltops_obj
  SOURCES
    src/app/plugins/wellsfeatureplugin.h
    src/app/plugins/wellsfeatureplugin.cpp
  LINK_PRIVATE
    paleo_workflow_ops
    paleo_ui_host
    paleo_services_host
    paleo_ui_kit
    paleo_runtime_host
    paleo_core_sdk
    Qt6::Widgets
)

# PR-4.1: Mapping plugin wiring object library (mirrors paleo_vdb_wiring_obj in extra-vdb.cmake;
# keeps cmake/extra-domain-mapping.cmake untouched while #1695 is open).
add_library(paleo_mapping_wiring INTERFACE)
add_library(paleo_mapping_wiring_obj OBJECT
  src/app/plugins/mappingfeatureplugin.h
  src/app/plugins/mappingfeatureplugin.cpp
)
set_target_properties(paleo_mapping_wiring_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(paleo_mapping_wiring_obj PRIVATE PALEO_CORE_SHARED_BUILD=1)
target_include_directories(paleo_mapping_wiring_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_mapping_wiring_obj PUBLIC
  paleo_ui_mapping
  paleo_ui_data
  paleo_workflow_mapping
  paleo_qgis_map
  paleo_ui_docking
  paleo_ui_host
  paleo_services_host
  paleo_ui_kit
  paleo_runtime_host
  paleo_core_sdk
  Qt6::Widgets
)
target_sources(paleo_mapping_wiring INTERFACE $<TARGET_OBJECTS:paleo_mapping_wiring_obj>)
target_link_libraries(paleo_mapping_wiring INTERFACE
  paleo_ui_mapping
  paleo_ui_data
  paleo_workflow_mapping
  paleo_qgis_map
  paleo_ui_docking
  paleo_ui_host
  paleo_services_host
  paleo_ui_kit
  paleo_runtime_host
  paleo_core_sdk
  Qt6::Widgets
)

paleo_add_feature_plugin(paleo_plugin_mapping
  OBJECT_LIBS
    paleo_mapping_wiring_obj
  LINK_PRIVATE
    paleo_ui_mapping
    paleo_ui_data
    paleo_workflow_mapping
    paleo_qgis_map
    paleo_ui_docking
    paleo_ui_host
    paleo_services_host
    paleo_ui_kit
    paleo_runtime_host
    paleo_core_sdk
    Qt6::Widgets
)

install(TARGETS
  paleo_plugin_data_preview
  paleo_plugin_stratigraphy
  paleo_plugin_seismic
  paleo_plugin_ai_agent
  paleo_plugin_mapping
  paleo_plugin_wells
  LIBRARY DESTINATION plugins
  RUNTIME DESTINATION plugins)

set(_paleo_runtime_plugins
  paleo_plugin_data_preview
  paleo_plugin_vdb
  paleo_plugin_stratigraphy
  paleo_plugin_seismic
  paleo_plugin_ai_agent
  paleo_plugin_mapping
  paleo_plugin_wells
)
if(PALEO_HAVE_ORT)
  list(APPEND _paleo_runtime_plugins paleo_plugin_onnx)
endif()

if(TARGET paleo)
  add_dependencies(paleo ${_paleo_runtime_plugins})
endif()
if(TARGET tst_commandshell)
  add_dependencies(tst_commandshell ${_paleo_runtime_plugins})
endif()

add_paleo_test(tst_plugin_abi
  MODULE services
  LIBS paleo_app paleo_services_host paleo_ui_host paleo_qgis_map paleo_workflow_ops Qt6::Widgets
  SOURCES tests/services/tst_plugin_abi.cpp
)
add_dependencies(tst_plugin_abi ${_paleo_runtime_plugins})
target_compile_definitions(tst_plugin_abi PRIVATE
  PALEO_PROD_PLUGIN_DIR="${PALEO_PLUGIN_OUTPUT_DIR}"
)
if(PALEO_HAVE_ORT)
  target_compile_definitions(tst_plugin_abi PRIVATE PALEO_HAVE_ORT=1)
else()
  target_compile_definitions(tst_plugin_abi PRIVATE PALEO_HAVE_ORT=0)
endif()

add_paleo_test(tst_plugin_loader
  LIBS paleo_services_host paleo_services_runtime Qt6::Core
  SOURCES tests/services/tst_plugin_loader.cpp
  MODULE services
)
add_dependencies(tst_plugin_loader tst_plugin_alpha tst_plugin_beta tst_plugin_badabi)
target_compile_definitions(tst_plugin_loader PRIVATE
  PALEO_TEST_PLUGIN_DIR="${PALEO_TEST_PLUGIN_OUTPUT_DIR}"
  PALEO_PROD_PLUGIN_DIR="${PALEO_PLUGIN_OUTPUT_DIR}"
)
if(PALEO_HAVE_ORT)
  add_dependencies(tst_plugin_loader paleo_plugin_onnx)
  target_compile_definitions(tst_plugin_loader PRIVATE PALEO_HAVE_ORT=1)
else()
  target_compile_definitions(tst_plugin_loader PRIVATE PALEO_HAVE_ORT=0)
endif()

paleo_add_feature_plugin(tst_singleton_probe_plugin
  OUTPUT_DIR "${PALEO_TEST_PLUGIN_OUTPUT_DIR}"
  SOURCES tests/plugins/tst_singleton_probe_plugin.cpp
  LINK_PRIVATE paleo_core_sdk paleo_runtime_host paleo_data_gis paleo_ui_kit
)

add_paleo_test(tst_core_dll_singletons
  MODULE services
  LIBS paleo_core_sdk paleo_runtime_host paleo_data_gis paleo_ui_kit
  SOURCES tests/services/tst_core_dll_singletons.cpp tests/support/qgsheadlesstestfixture.cpp
)
add_dependencies(tst_core_dll_singletons tst_singleton_probe_plugin)
target_compile_definitions(tst_core_dll_singletons PRIVATE
  PALEO_TEST_PLUGIN_DIR="${PALEO_TEST_PLUGIN_OUTPUT_DIR}"
)
