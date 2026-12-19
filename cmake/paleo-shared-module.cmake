# Shared-core DLL & dynamically loaded feature-plugin CMake helpers (Phases 2-4).

set(CMAKE_POSITION_INDEPENDENT_CODE ON)

set(PALEO_RUNTIME_BIN_DIR "${CMAKE_BINARY_DIR}/bin")
set(PALEO_PLUGIN_OUTPUT_DIR "${CMAKE_BINARY_DIR}/plugins")
set(PALEO_TEST_PLUGIN_OUTPUT_DIR "${CMAKE_BINARY_DIR}/test-plugins")

if(NOT WIN32)
  list(APPEND CMAKE_BUILD_RPATH "${PALEO_RUNTIME_BIN_DIR}")
endif()

function(paleo_add_core_shared name)
  cmake_parse_arguments(PARSE_ARGV 1 pcs "" "EXPORT_DEFINE" "OBJECT_LIBS;LINK_PUBLIC;LINK_PRIVATE;SOURCES")
  set(_objs "")
  foreach(_obj IN LISTS pcs_OBJECT_LIBS)
    set_target_properties(${_obj} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_compile_definitions(${_obj} PRIVATE PALEO_CORE_SHARED_BUILD=1)
    if(pcs_EXPORT_DEFINE)
      target_compile_definitions(${_obj} PRIVATE ${pcs_EXPORT_DEFINE}=1)
    endif()
    list(APPEND _objs $<TARGET_OBJECTS:${_obj}>)
  endforeach()

  add_library(${name} SHARED ${_objs} ${pcs_SOURCES})
  target_include_directories(${name} PUBLIC ${CMAKE_SOURCE_DIR}/src)
  target_compile_definitions(${name} PUBLIC PALEO_CORE_SHARED_BUILD=1)
  if(pcs_EXPORT_DEFINE)
    target_compile_definitions(${name} PRIVATE ${pcs_EXPORT_DEFINE}=1)
  endif()
  if(pcs_LINK_PUBLIC)
    target_link_libraries(${name} PUBLIC ${pcs_LINK_PUBLIC})
  endif()
  if(pcs_LINK_PRIVATE)
    target_link_libraries(${name} PRIVATE ${pcs_LINK_PRIVATE})
  endif()

  set_target_properties(${name} PROPERTIES
    WINDOWS_EXPORT_ALL_SYMBOLS ON
    RUNTIME_OUTPUT_DIRECTORY "${PALEO_RUNTIME_BIN_DIR}"
    LIBRARY_OUTPUT_DIRECTORY "${PALEO_RUNTIME_BIN_DIR}"
    ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
  )
  if(NOT WIN32)
    set_target_properties(${name} PROPERTIES
      BUILD_RPATH "$ORIGIN"
      INSTALL_RPATH "$ORIGIN"
    )
  endif()
endfunction()

function(paleo_add_feature_plugin name)
  cmake_parse_arguments(PARSE_ARGV 1 pfp "" "OUTPUT_DIR" "OBJECT_LIBS;SOURCES;LINK_PUBLIC;LINK_PRIVATE")
  if(NOT pfp_OUTPUT_DIR)
    set(pfp_OUTPUT_DIR "${PALEO_PLUGIN_OUTPUT_DIR}")
  endif()

  set(_objs "")
  foreach(_obj IN LISTS pfp_OBJECT_LIBS)
    set_target_properties(${_obj} PROPERTIES POSITION_INDEPENDENT_CODE ON)
    target_compile_definitions(${_obj} PRIVATE PALEO_CORE_SHARED_BUILD=1)
    list(APPEND _objs $<TARGET_OBJECTS:${_obj}>)
  endforeach()

  add_library(${name} MODULE ${_objs} ${pfp_SOURCES})
  target_include_directories(${name} PRIVATE ${CMAKE_SOURCE_DIR}/src)
  if(pfp_LINK_PUBLIC)
    target_link_libraries(${name} PUBLIC ${pfp_LINK_PUBLIC})
  endif()
  if(pfp_LINK_PRIVATE)
    target_link_libraries(${name} PRIVATE ${pfp_LINK_PRIVATE})
  endif()

  set_target_properties(${name} PROPERTIES
    LIBRARY_OUTPUT_DIRECTORY "${pfp_OUTPUT_DIR}"
    RUNTIME_OUTPUT_DIRECTORY "${pfp_OUTPUT_DIR}"
    CXX_VISIBILITY_PRESET hidden
    VISIBILITY_INLINES_HIDDEN ON
    WINDOWS_EXPORT_ALL_SYMBOLS OFF
    POSITION_INDEPENDENT_CODE ON
  )
  if(WIN32)
    set_target_properties(${name} PROPERTIES PREFIX "")
  else()
    set_target_properties(${name} PROPERTIES
      BUILD_RPATH "$ORIGIN/../bin;$ORIGIN/../lib;${PALEO_RUNTIME_BIN_DIR}"
      INSTALL_RPATH "$ORIGIN/../lib"
    )
  endif()
endfunction()
