# cmake/paleo-compiler-launcher.cmake — 可选编译缓存 launcher（devex T6）
# 根 CMakeLists.txt 在 project() 之前 include()（include() 不开新作用域）。
# ccache/sccache 任一在 PATH 上即自动挂为 C/C++ 编译器启动器；都没装则静默
# 回退正常编译。外部已显式指定 C 或 CXX launcher
#（-DCMAKE_C_COMPILER_LAUNCHER=...，显式空值同样算指定）或 PALEO_NO_CCACHE=1
# 时不抢。
# 放在 project() 之前：启动器在编译器探测阶段就生效；win-dev 预设靠
# CMAKE_POLICY_DEFAULT_CMP0141=NEW + Embedded（/Z7）让 MSVC 编译结果可缓存
#——/Zi 把调试信息写进编译器外的 PDB，ccache 拿不到。
# 文件名刻意不用 extra- 前缀——extra-*.cmake 受 _paleo_extra_manifest 防漏对账。
# 自检：cmake/verify-compiler-launcher-selftest.cmake（ctest 项
# compiler_launcher_selftest）。

if(DEFINED CMAKE_C_COMPILER_LAUNCHER OR DEFINED CMAKE_CXX_COMPILER_LAUNCHER)
  return()
endif()
if(PALEO_NO_CCACHE)
  return()
endif()
if(PALEO_CCACHE_EXE AND NOT EXISTS "${PALEO_CCACHE_EXE}")
  # find_program 的缓存值不随工具卸载失效——缓存路径已不存在就重新探测。
  unset(PALEO_CCACHE_EXE CACHE)
endif()
find_program(PALEO_CCACHE_EXE NAMES ccache sccache)
if(PALEO_CCACHE_EXE AND EXISTS "${PALEO_CCACHE_EXE}")
  set(CMAKE_CXX_COMPILER_LAUNCHER "${PALEO_CCACHE_EXE}")
  set(CMAKE_C_COMPILER_LAUNCHER "${PALEO_CCACHE_EXE}")
  message(STATUS "compile cache launcher: ${PALEO_CCACHE_EXE}")
endif()
