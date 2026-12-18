# Phase 1C: Host / Feature-Plugin interface seam (IPaleoAppContext, IPaleoShellHost, IPaleoFeaturePlugin).
# Contracts stay free of QGIS/concrete shell types so runtime plugins can link only core SDK layers.

add_library(paleo_services_host STATIC
  src/services/host/ipaleoappcontext.h
  src/services/host/ipaleofeatureplugin.h
  src/services/host/paleohostregistry.h
  src/services/host/paleohostregistry.cpp
)
target_include_directories(paleo_services_host PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_services_host PUBLIC paleo_domain paleo_services_runtime Qt6::Core)
target_link_libraries(paleo_services INTERFACE paleo_services_host)

add_library(paleo_ui_host STATIC
  src/ui/host/ipaleoshellhost.h
  src/ui/host/shellhookregistry.h
  src/ui/host/shellhookregistry.cpp
)
target_include_directories(paleo_ui_host PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_host PUBLIC paleo_services_host paleo_services_capability paleo_services_runtime paleo_domain Qt6::Widgets)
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
