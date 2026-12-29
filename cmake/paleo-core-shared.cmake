# Phase 3/4 Core Runtime SHARED DLL assembly (after extra-*.cmake register all *_obj sources).
# Partitions the 27 core object libraries into 7 acyclic shared runtime DLLs (PR-4.3):
#   bin/paleo_core_sdk
#     -> bin/paleo_store (58 TU)
#          -> bin/paleo_io (61 TU)
#          -> bin/paleo_python_runtime (60 TU)
#          -> bin/paleo_runtime_host (82 TU) [links paleo_store, paleo_io, paleo_python_runtime]
#               -> bin/paleo_data_gis
#               -> bin/paleo_ui_kit
# paleo_runtime (and Paleo::paleo_runtime) is preserved as an INTERFACE compatibility umbrella.

function(_paleo_export_with_whole_archive target)
  cmake_parse_arguments(PARSE_ARGV 1 pwa "" "" "OBJECT_LIBS;STATIC_LIBS")
  if(NOT pwa_STATIC_LIBS)
    return()
  endif()
  if(MSVC)
    set(_obj_dirs "${CMAKE_BINARY_DIR}/CMakeFiles/${target}.dir")
    foreach(_obj IN LISTS pwa_OBJECT_LIBS)
      list(APPEND _obj_dirs "${CMAKE_BINARY_DIR}/CMakeFiles/${_obj}.dir")
    endforeach()
    set(_archive_flags "")
    foreach(_slib IN LISTS pwa_STATIC_LIBS)
      list(APPEND _obj_dirs "${CMAKE_BINARY_DIR}/vendor/Data_service/CMakeFiles/${_slib}.dir")
      list(APPEND _archive_flags "/WHOLEARCHIVE:$<TARGET_FILE:${_slib}>")
    endforeach()
    set(_def_file "${CMAKE_BINARY_DIR}/${target}_merged_exports.def")
    string(REPLACE ";" "$<SEMICOLON>" _obj_dirs_arg "${_obj_dirs}")
    set_target_properties(${target} PROPERTIES WINDOWS_EXPORT_ALL_SYMBOLS OFF)
    target_link_options(${target} PRIVATE ${_archive_flags} "/DEF:${_def_file}")
    add_custom_command(TARGET ${target} PRE_LINK
      COMMAND "${CMAKE_COMMAND}"
        "-DOUT_DEF=${_def_file}"
        "-DOBJ_DIRS=${_obj_dirs_arg}"
        -P "${CMAKE_SOURCE_DIR}/cmake/generate-merged-exports-def.cmake"
      VERBATIM)
  else()
    set(_archive_files "")
    foreach(_slib IN LISTS pwa_STATIC_LIBS)
      list(APPEND _archive_files "$<TARGET_FILE:${_slib}>")
    endforeach()
    target_link_options(${target} PRIVATE
      "LINKER:--whole-archive" ${_archive_files} "LINKER:--no-whole-archive")
  endif()
endfunction()

paleo_add_core_shared(paleo_core_sdk
  EXPORT_DEFINE PALEO_CORE_SDK_EXPORTS
  OBJECT_LIBS
    paleo_domain_obj
    paleo_algorithms_obj
    paleo_algo_singlefactor_obj
    paleo_algo_geostat_obj
    paleo_algo_facies_obj
    paleo_algo_seismic_obj
    paleo_algo_well_obj
    paleo_io_parse_obj
  SOURCES
    resources/geology.qrc
  LINK_PUBLIC
    paleo_deps
    paleo_qt_core
    paleo_glm
  LINK_PRIVATE
    paleo_stratigraphy_core
    ZLIB::ZLIB
)
_paleo_export_with_whole_archive(paleo_core_sdk
  OBJECT_LIBS paleo_domain_obj paleo_algorithms_obj paleo_algo_singlefactor_obj paleo_algo_geostat_obj paleo_algo_facies_obj paleo_algo_seismic_obj paleo_algo_well_obj paleo_io_parse_obj
  STATIC_LIBS paleo_stratigraphy_core)
target_include_directories(paleo_core_sdk PUBLIC "${CMAKE_SOURCE_DIR}/vendor/Data_service/include")
target_link_libraries(paleo_domain INTERFACE paleo_core_sdk)
target_link_libraries(paleo_algorithms INTERFACE paleo_core_sdk)
target_link_libraries(paleo_io_parse INTERFACE paleo_core_sdk)

# ---- PR-4.3: Split paleo_runtime (261 TU) into 4 focused acyclic SHARED sub-libraries ----

# 1. paleo_store (58 TU): project metadata + catalog + single Data_service / stratigraphy_service owner
paleo_add_core_shared(paleo_store
  EXPORT_DEFINE PALEO_STORE_EXPORTS
  OBJECT_LIBS
    paleo_store_obj
  LINK_PUBLIC
    paleo_core_sdk
    paleo_deps
    Qt6::Core
    Qt6::Gui
    Qt6::Sql
  LINK_PRIVATE
    paleo_data_service
    paleo_stratigraphy_service
)
_paleo_export_with_whole_archive(paleo_store
  OBJECT_LIBS
    paleo_store_obj
  STATIC_LIBS
    paleo_data_service
    paleo_stratigraphy_service)
add_dependencies(paleo_store paleo_data_snapshot_worker)
target_include_directories(paleo_store PUBLIC "${CMAKE_SOURCE_DIR}/vendor/Data_service/include")

# 2. paleo_io (61 TU): file format readers/writers & import services
set(_paleo_io_private_libs "")
if(PALEO_ZSTD_TARGET)
  list(APPEND _paleo_io_private_libs ${PALEO_ZSTD_TARGET})
endif()

paleo_add_core_shared(paleo_io
  EXPORT_DEFINE PALEO_IO_EXPORTS
  OBJECT_LIBS
    paleo_io_obj
  LINK_PUBLIC
    paleo_core_sdk
    paleo_store
    paleo_deps
    paleo_seismic_sbm_facade
    Qt6::Core
    Qt6::Gui
    Qt6::Sql
  LINK_PRIVATE
    ${_paleo_io_private_libs}
)
if(PALEO_ZSTD_TARGET)
  target_compile_definitions(paleo_io PUBLIC PALEO_HAVE_ZSTD)
endif()

# 3. paleo_python_runtime (60 TU): isolated Python runtime, sandbox, REPL, and analysis services
set(_paleo_python_runtime_private_libs "")
if(WIN32)
  list(APPEND _paleo_python_runtime_private_libs advapi32 ole32)
endif()

paleo_add_core_shared(paleo_python_runtime
  EXPORT_DEFINE PALEO_PYTHON_RUNTIME_EXPORTS
  OBJECT_LIBS
    paleo_services_artifactreader_obj
    paleo_services_toolresults_obj
    paleo_services_pythonruntime_obj
    paleo_services_pythonanalysis_obj
  LINK_PUBLIC
    paleo_core_sdk
    paleo_store
    paleo_deps
    Qt6::Core
    Qt6::Gui
  LINK_PRIVATE
    ${_paleo_python_runtime_private_libs}
)
target_link_libraries(paleo_services_artifactreader INTERFACE paleo_python_runtime)
target_link_libraries(paleo_services_toolresults INTERFACE paleo_python_runtime)
target_link_libraries(paleo_services_pythonruntime INTERFACE paleo_python_runtime)
target_link_libraries(paleo_services_pythonanalysis INTERFACE paleo_python_runtime)

# 4. paleo_runtime_host (82 TU): plugin host, task/error/runtime services, capabilities, core & query services
paleo_add_core_shared(paleo_runtime_host
  EXPORT_DEFINE PALEO_RUNTIME_HOST_EXPORTS
  OBJECT_LIBS
    paleo_algorithms_qgs_obj
    paleo_services_hostcontext_obj
    paleo_services_fusion_obj
    paleo_services_capability_obj
    paleo_services_runtime_obj
    paleo_services_host_obj
    paleo_services_core_obj
    paleo_services_query_obj
  LINK_PUBLIC
    paleo_core_sdk
    paleo_store
    paleo_io
    paleo_python_runtime
    paleo_deps
    paleo_seismic_sbm_facade
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    Qt6::Sql
)
if(DEFINED _paleo_fusion_include_root)
  target_include_directories(paleo_runtime_host PUBLIC "${_paleo_fusion_include_root}")
endif()
target_link_libraries(paleo_algorithms_qgs INTERFACE paleo_runtime_host)
target_link_libraries(paleo_services_hostcontext INTERFACE paleo_runtime_host)
target_link_libraries(paleo_services_fusion INTERFACE paleo_runtime_host)
target_link_libraries(paleo_services_capability INTERFACE paleo_runtime_host)
target_link_libraries(paleo_services_runtime INTERFACE paleo_runtime_host)
target_link_libraries(paleo_services_host INTERFACE paleo_runtime_host)
target_link_libraries(paleo_services_core INTERFACE paleo_runtime_host)
target_link_libraries(paleo_services_query INTERFACE paleo_runtime_host)

# Compatibility INTERFACE umbrella for external/test targets referencing paleo_runtime
add_library(paleo_runtime INTERFACE)
add_library(Paleo::paleo_runtime ALIAS paleo_runtime)
target_link_libraries(paleo_runtime INTERFACE
  paleo_store
  paleo_io
  paleo_python_runtime
  paleo_runtime_host
)

set(_paleo_data_gis_private_libs Qt6::Widgets Qt6::PrintSupport Qt6::Svg)
if(WIN32)
  list(APPEND _paleo_data_gis_private_libs psapi)
endif()

# PR-1.3: paleo_data_gis is headless GIS core (no paleo_ui_deps / qgis_gui / Qt6::Core5Compat).
# Qt6::Widgets stays LINK_PRIVATE because upstream qgis_core itself derives QgsApplication
# from QApplication and QgsLayout from QGraphicsScene (qgis_core.dll imports Qt6Widgets.dll).
# Canvas, map tools, processing dialogs, live styling, edit, layout, attribute table live in paleo_data_gis_gui.
paleo_add_core_shared(paleo_data_gis
  EXPORT_DEFINE PALEO_DATA_GIS_EXPORTS
  OBJECT_LIBS
    paleo_qgis_map_obj
    paleo_qgis_edit_obj
    paleo_qgis_layout_obj
  LINK_PUBLIC
    paleo_core_sdk
    paleo_store
    paleo_io
    paleo_runtime_host
    paleo_deps
    Qt6::Core
  LINK_PRIVATE
    ${_paleo_data_gis_private_libs}
)
target_include_directories(paleo_data_gis PUBLIC
  ${CMAKE_SOURCE_DIR}/src/qgis)

paleo_add_core_shared(paleo_data_gis_gui
  EXPORT_DEFINE PALEO_DATA_GIS_GUI_EXPORTS
  OBJECT_LIBS
    paleo_qgis_gui_obj
    paleo_qgis_attribute_table_obj
    paleo_qgis_editing_obj
  LINK_PUBLIC
    paleo_data_gis
    paleo_ui_deps
    Qt6::Core
    Qt6::Core5Compat
)
target_include_directories(paleo_data_gis_gui PUBLIC
  ${CMAKE_SOURCE_DIR}/vendor/qgis_attribute_table
  ${CMAKE_SOURCE_DIR}/vendor/qgis_editing
  ${CMAKE_SOURCE_DIR}/src/qgis)

target_link_libraries(paleo_qgis_map INTERFACE paleo_data_gis)
target_link_libraries(paleo_qgis_gui INTERFACE paleo_data_gis_gui)
target_link_libraries(paleo_qgis_edit INTERFACE paleo_data_gis)
target_link_libraries(paleo_qgis_layout INTERFACE paleo_data_gis)
target_link_libraries(paleo_qgis_attribute_table INTERFACE paleo_data_gis_gui)
target_link_libraries(paleo_qgis_editing INTERFACE paleo_data_gis_gui)

paleo_add_core_shared(paleo_ui_kit
  EXPORT_DEFINE PALEO_UI_KIT_EXPORTS
  OBJECT_LIBS
    paleo_ui_theme_obj
    paleo_ui_docking_obj
    paleo_ui_chrome_obj
    paleo_ui_icons_obj
    paleo_ui_notify_obj
    paleo_ui_patterns_obj
    paleo_ui_shortcuts_obj
    paleo_ui_host_obj
  SOURCES
    resources/paleo_fonts.qrc
  LINK_PUBLIC
    paleo_core_sdk
    paleo_runtime_host
    paleo_qgis_iface
    Qt6::Widgets
    Qt6::Svg
  LINK_PRIVATE
    qlementine
    qlementine-icons
    ads::qtadvanceddocking
    $<$<PLATFORM_ID:Windows>:QWindowKit::Widgets>
)
target_link_libraries(paleo_ui_theme INTERFACE paleo_ui_kit)
target_link_libraries(paleo_ui_docking INTERFACE paleo_ui_kit)
target_link_libraries(paleo_ui_chrome INTERFACE paleo_ui_kit)
target_link_libraries(paleo_ui_icons INTERFACE paleo_ui_kit)
target_link_libraries(paleo_ui_notify INTERFACE paleo_ui_kit)
target_link_libraries(paleo_ui_patterns INTERFACE paleo_ui_kit)
target_link_libraries(paleo_ui_shortcuts INTERFACE paleo_ui_kit)
target_link_libraries(paleo_ui_host INTERFACE paleo_ui_kit)

set_target_properties(paleo PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${PALEO_RUNTIME_BIN_DIR}")
set(_paleo_core_shared_targets
  paleo_core_sdk
  paleo_store
  paleo_io
  paleo_python_runtime
  paleo_runtime_host
  paleo_data_gis
  paleo_data_gis_gui
  paleo_ui_kit
)
if(NOT WIN32)
  set(_paleo_core_install_rpath
    "$ORIGIN"
    "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
    "$ORIGIN/../lib")
  list(REMOVE_DUPLICATES _paleo_core_install_rpath)
  set_target_properties(${_paleo_core_shared_targets} PROPERTIES
    INSTALL_RPATH "${_paleo_core_install_rpath}"
    INSTALL_RPATH_USE_LINK_PATH FALSE)
endif()
install(TARGETS ${_paleo_core_shared_targets}
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})
