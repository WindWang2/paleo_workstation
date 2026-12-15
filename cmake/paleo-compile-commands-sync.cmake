# cmake/paleo-compile-commands-sync.cmake — compile_commands.json 同步到源码根
# 供 clangd 索引。构建树固定在源码树内的 .build/<preset>/，源码根再放一份
# <repo>/compile_commands.json（已 gitignore），编辑器不必逐个预设指路。
# 用文件拷贝而非软链接：Windows 建符号链接需要特权或开发者模式。
#
# Ninja 在 generate 阶段才写出 <build>/compile_commands.json，configure 期只能
# 拷到上一次生成的版本；全新构建树首次 configure 时文件还不存在。所以这里
# configure 期先拷一次，Ninja 下再加一个 build 期的轻量同步目标兜底（首次
# build 之后源码根一定有库）。拷不进去（源码树只读、文件被占用等）只告警，
# 不影响 configure 的结果，也不让构建变红。
#
# 两种用法（不用 extra- 前缀，见 cmake/README.md）：
#   include()   由根 CMakeLists.txt 末尾 include；
#   cmake -P    同步目标以脚本模式调用本文件（带 -DPALEO_CC_SCRIPT=ON）——
#               自定义目标的命令失败即构建失败，所以失败分支放在脚本里，
#               退出码保持为 0。

function(paleo_sync_compile_commands src dst)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${src}" "${dst}"
    RESULT_VARIABLE _rc OUTPUT_QUIET ERROR_QUIET)
  if(NOT _rc EQUAL 0)
    message(WARNING "compile_commands.json: 无法同步到源码根（${dst}），clangd 请直接用 ${src}")
  endif()
endfunction()

# 脚本模式。
if(PALEO_CC_SCRIPT)
  if(NOT PALEO_CC_DST)
    message(FATAL_ERROR "usage: cmake -DPALEO_CC_SCRIPT=ON -DPALEO_CC_SRC=<build>/compile_commands.json -DPALEO_CC_DST=<repo>/compile_commands.json -P ${CMAKE_CURRENT_LIST_FILE}")
  endif()
  if(EXISTS "${PALEO_CC_SRC}")
    paleo_sync_compile_commands("${PALEO_CC_SRC}" "${PALEO_CC_DST}")
  endif()
  return()
endif()

if(NOT CMAKE_EXPORT_COMPILE_COMMANDS OR CMAKE_BINARY_DIR STREQUAL CMAKE_SOURCE_DIR)
  return()
endif()

set(_paleo_cc_src "${CMAKE_BINARY_DIR}/compile_commands.json")
set(_paleo_cc_dst "${CMAKE_SOURCE_DIR}/compile_commands.json")

# configure 期：此刻只有上一次生成的版本。
if(EXISTS "${_paleo_cc_src}")
  paleo_sync_compile_commands("${_paleo_cc_src}" "${_paleo_cc_dst}")
endif()

# build 期兜底：generate 之后数据库已是最新。
if(CMAKE_GENERATOR MATCHES "Ninja")
  add_custom_target(sync_compile_commands ALL
    COMMAND "${CMAKE_COMMAND}" -DPALEO_CC_SCRIPT=ON
            "-DPALEO_CC_SRC=${_paleo_cc_src}" "-DPALEO_CC_DST=${_paleo_cc_dst}"
            -P "${CMAKE_CURRENT_LIST_FILE}"
    COMMENT "Syncing compile_commands.json to the source root for clangd"
    VERBATIM)
endif()
