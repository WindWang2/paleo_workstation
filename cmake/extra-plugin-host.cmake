# Phase 1C: Host / Feature-Plugin interface seam (IPaleoAppContext, IPaleoShellHost, IPaleoFeaturePlugin).
# Contracts stay free of QGIS/concrete shell types so runtime plugins can link only core SDK layers.

add_library(paleo_services_host INTERFACE)
add_library(paleo_services_host_obj OBJECT
  src/services/host/ipaleoappcontext.h
  src/services/host/ipaleofeatureplugin.h
  src/services/host/ilocalonnxbackend.h
  src/services/host/paleohostregistry.h
  src/services/host/paleohostregistry.cpp
  src/services/host/paleopluginhost.h
  src/services/host/paleopluginhost.cpp
)
target_include_directories(paleo_services_host_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_services_host_obj PUBLIC paleo_domain paleo_services_runtime_obj Qt6::Core)
target_link_libraries(paleo_services INTERFACE paleo_services_host)

add_library(paleo_ui_host INTERFACE)
add_library(paleo_ui_host_obj OBJECT
  src/ui/host/ipaleoshellhost.h
  src/ui/host/shellhookregistry.h
  src/ui/host/shellhookregistry.cpp
)
target_include_directories(paleo_ui_host_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_host_obj PUBLIC paleo_services_host paleo_services_capability paleo_services_runtime paleo_domain Qt6::Widgets)
target_link_libraries(paleo_ui_shell PUBLIC paleo_ui_host)
target_link_libraries(paleo_ui INTERFACE paleo_ui_host)

add_library(paleo_ui_shell_host STATIC
  src/ui/host/paleoshellhostadapter.h
  src/ui/host/paleoshellhostadapter.cpp
)
target_include_directories(paleo_ui_shell_host PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_shell_host PUBLIC paleo_ui_shell paleo_ui_host paleo_workflow_ops paleo_saribbon)
target_link_libraries(paleo_ui INTERFACE paleo_ui_shell_host)

target_sources(paleo_app PRIVATE
  src/app/appcontexthostadapter.h
  src/app/appcontexthostadapter.cpp
)
target_link_libraries(paleo_app PUBLIC paleo_ui_shell_host paleo_services_host)

add_paleo_test(tst_host_contracts
  LIBS paleo_ui_host paleo_services_host paleo_services_capability paleo_services_runtime Qt6::Widgets
  SOURCES tests/services/tst_host_contracts.cpp
  MODULE services
)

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

if(PALEO_LOCKED_ORT)
  paleo_add_feature_plugin(paleo_plugin_onnx
    SOURCES
      src/ai/onnxplugin.h
      src/ai/onnxplugin.cpp
    LINK_PRIVATE
      paleo_ai_onnx
      paleo_services_host
      Qt6::Core
  )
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
if(PALEO_LOCKED_ORT)
  add_dependencies(tst_plugin_loader paleo_plugin_onnx)
  target_compile_definitions(tst_plugin_loader PRIVATE PALEO_HAVE_ORT=1)
else()
  target_compile_definitions(tst_plugin_loader PRIVATE PALEO_HAVE_ORT=0)
endif()

paleo_add_feature_plugin(tst_singleton_probe_plugin
  OUTPUT_DIR "${PALEO_TEST_PLUGIN_OUTPUT_DIR}"
  SOURCES tests/plugins/tst_singleton_probe_plugin.cpp
  LINK_PRIVATE paleo_core_sdk paleo_runtime paleo_data_gis paleo_ui_kit
)

add_paleo_test(tst_core_dll_singletons
  MODULE services
  LIBS paleo_core_sdk paleo_runtime paleo_data_gis paleo_ui_kit
  SOURCES tests/services/tst_core_dll_singletons.cpp
)
add_dependencies(tst_core_dll_singletons tst_singleton_probe_plugin)
target_compile_definitions(tst_core_dll_singletons PRIVATE
  PALEO_TEST_PLUGIN_DIR="${PALEO_TEST_PLUGIN_OUTPUT_DIR}"
)
