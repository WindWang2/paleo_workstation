# Generates a single MSVC module-definition (.def) file combining object files
# from OBJECT libraries and static archives linked with /WHOLEARCHIVE so that
# downstream DLLs and tests import every symbol from the single owning DLL.
#
# Required -D variables:
#   OUT_DEF  - output .def file path
#   OBJ_DIRS - semicolon-separated directories containing compiled .obj files

if(NOT OUT_DEF OR NOT OBJ_DIRS)
  message(FATAL_ERROR "generate-merged-exports-def.cmake requires OUT_DEF and OBJ_DIRS")
endif()

set(_all_objs "")
foreach(_dir IN LISTS OBJ_DIRS)
  if(IS_DIRECTORY "${_dir}")
    file(GLOB_RECURSE _found "${_dir}/*.obj")
    list(APPEND _all_objs ${_found})
  endif()
endforeach()
list(SORT _all_objs)
list(REMOVE_DUPLICATES _all_objs)

set(_obj_list_file "${OUT_DEF}.objs")
set(_obj_text "")
foreach(_obj IN LISTS _all_objs)
  string(APPEND _obj_text "${_obj}\n")
endforeach()
file(WRITE "${_obj_list_file}" "${_obj_text}")

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E __create_def "${OUT_DEF}" "${_obj_list_file}"
  RESULT_VARIABLE _rc
)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "cmake -E __create_def failed (exit ${_rc}) for ${OUT_DEF}")
endif()
