# cmake/verify-compiler-launcher-selftest.cmake — 编译缓存 launcher 探测自检
#（cmake -P 脚本，零 Python 依赖，模式同 verify-extra-manifest-selftest.cmake）
#
# 被测对象：cmake/paleo-compiler-launcher.cmake（根 CMakeLists.txt 在 project()
# 之前 include）。它只在 PATH 上有 ccache/sccache 时才生效，而开发机未必装了
# 缓存工具——自检用空文件冒充 ccache/sccache，逐场景起子进程跑真实片段并断言，
# 不依赖 ccache、编译器或网络。
#
# 场景（期望写成 C/CXX 两项）：
#   G1 PATH 上有 ccache、外部未指定      → C/CXX launcher 都指向它。
#   G2 PATH 上没有缓存工具               → 两项都为空（静默回退），退出码 0。
#   G3 外部显式指定了 C 或 CXX launcher  → 一项都不抢（显式空值同样算指定）。
#   G4 PALEO_NO_CCACHE=1                 → PATH 上有 ccache 也不挂。
#   G5 PATH 上只有 sccache               → 同 G1（保留既有 sccache 支持）。
#   G6 缓存的 PALEO_CCACHE_EXE 已失效    → 不挂失效路径（PATH 上有则改用）。
#
# 用法：
#   cmake -DPALEO_LAUNCHER_SELFTEST_DIR=<scratch> \
#         -P cmake/verify-compiler-launcher-selftest.cmake

cmake_minimum_required(VERSION 3.28)
if(NOT DEFINED PALEO_LAUNCHER_SELFTEST_DIR)
  message(FATAL_ERROR "Set PALEO_LAUNCHER_SELFTEST_DIR to a scratch directory")
endif()
get_filename_component(_scratch "${PALEO_LAUNCHER_SELFTEST_DIR}" ABSOLUTE)
string(RANDOM LENGTH 12 ALPHABET abcdef0123456789 _suffix)
set(_fixture "${_scratch}/compiler-launcher-${_suffix}")
set(_snippet "${CMAKE_CURRENT_LIST_DIR}/paleo-compiler-launcher.cmake")
if(NOT EXISTS "${_snippet}")
  message(FATAL_ERROR "compiler launcher snippet missing: ${_snippet}")
endif()
if(WIN32)
  set(_exe ".exe")
else()
  set(_exe "")
endif()

file(MAKE_DIRECTORY "${_fixture}/ccache" "${_fixture}/sccache" "${_fixture}/none")
foreach(_tool ccache sccache)
  file(WRITE "${_fixture}/${_tool}/${_tool}${_exe}" "# selftest stand-in, never executed\n")
  if(NOT WIN32)
    # 非 Windows 的 find_program 要求可执行位。
    file(CHMOD "${_fixture}/${_tool}/${_tool}${_exe}"
      FILE_PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  endif()
endforeach()

set(_fail "")
set(_passed 0)
set(_scenarios 9)

# _expect(<场景> <PATH 上唯一的目录> <期望 C> <期望 CXX> [<附加 -D 变量>...])
# 子进程的 PATH 整体替换为夹具目录，宿主机装没装 ccache 都不影响断言。
# 失败原因与通过数都直接 PARENT_SCOPE 回到本文件作用域（再多包一层函数就
# 只会写进函数自己的局部变量，失败被吞掉），全部场景跑完再统一判红。
function(_expect name tool_dir want_c want_cxx)
  set(_runner "${_fixture}/run-${name}.cmake")
  file(WRITE "${_runner}"
    "cmake_minimum_required(VERSION 3.28)\n"
    "include(\"${_snippet}\")\n"
    "message(STATUS \"PALEO_LAUNCHER_RESULT=C:\${CMAKE_C_COMPILER_LAUNCHER}|CXX:\${CMAKE_CXX_COMPILER_LAUNCHER}\")\n")
  set(_defines)
  foreach(_definition IN LISTS ARGN)
    list(APPEND _defines "-D${_definition}")
  endforeach()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env "PATH=${_fixture}/${tool_dir}"
            "${CMAKE_COMMAND}" ${_defines} -P "${_runner}"
    RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
  if(NOT _rc EQUAL 0)
    set(_fail "${_fail}  ${name}: 子进程退出码 ${_rc}（应静默回退而不是报错）\n${_out}${_err}" PARENT_SCOPE)
    return()
  endif()
  if(NOT "${_out}" MATCHES "PALEO_LAUNCHER_RESULT=([^\r\n]*)")
    set(_fail "${_fail}  ${name}: 子进程未输出探测结果\n${_out}${_err}" PARENT_SCOPE)
    return()
  endif()
  set(_want "C:${want_c}|CXX:${want_cxx}")
  set(_got "${CMAKE_MATCH_1}")
  string(TOLOWER "${_want}" _want_lower)
  string(TOLOWER "${_got}" _got_lower)
  if(NOT _got_lower STREQUAL _want_lower)
    set(_fail "${_fail}  ${name}: 期望 [${_want}]，实际 [${_got}]\n" PARENT_SCOPE)
    return()
  endif()
  math(EXPR _passed "${_passed} + 1")
  set(_passed "${_passed}" PARENT_SCOPE)
  message(STATUS "compiler launcher selftest: ${name} passed")
endfunction()

set(_ccache "${_fixture}/ccache/ccache${_exe}")
set(_stale "PALEO_CCACHE_EXE=${_fixture}/gone/ccache${_exe}")
_expect(g1_found ccache "${_ccache}" "${_ccache}")
_expect(g2_absent none "" "")
_expect(g3_explicit_cxx ccache "" "outer-launcher" "CMAKE_CXX_COMPILER_LAUNCHER=outer-launcher")
_expect(g3_explicit_c ccache "outer-launcher" "" "CMAKE_C_COMPILER_LAUNCHER=outer-launcher")
_expect(g3_explicit_empty ccache "" "" "CMAKE_CXX_COMPILER_LAUNCHER=")
_expect(g4_disabled ccache "" "" "PALEO_NO_CCACHE=1")
_expect(g5_sccache sccache "${_fixture}/sccache/sccache${_exe}" "${_fixture}/sccache/sccache${_exe}")
_expect(g6_stale_cache ccache "${_ccache}" "${_ccache}" "${_stale}")
_expect(g6_stale_cache_alone none "" "" "${_stale}")

# 通过数也必须对得上：_expect 提前返回而没记失败时，不能静默变绿。
if(NOT _passed EQUAL _scenarios)
  string(APPEND _fail "  通过 ${_passed}/${_scenarios} 个场景\n")
endif()
if(_fail)
  message(FATAL_ERROR "verify-compiler-launcher-selftest 未通过（夹具保留在 ${_fixture}）：\n${_fail}")
endif()
message(STATUS "verify-compiler-launcher-selftest: ${_passed}/${_scenarios} 全绿")

# 只删本次新建、且位于显式指定 scratch 目录之下的夹具。
cmake_path(IS_PREFIX _scratch "${_fixture}" NORMALIZE _inside)
if(NOT _inside OR _fixture STREQUAL _scratch)
  message(FATAL_ERROR "Refusing to remove fixture outside scratch directory")
endif()
file(REMOVE_RECURSE "${_fixture}")
