# P0 验证（WORKBENCH_SHELL_PLAN §6）：工作台外壳停靠库对比原型。
# 只经 -DPALEO_BUILD_UI_SHELL_SPIKE=ON（win-spike 预设）接入根构建；不参与
# 常规构建、测试与安装。第三方源码由 fetch.sh + deps.lock.json 钉版解包到
# vendor/cache/ui-shell/src/（gitignored），全部静态链接进单个可执行文件。

set(_uishell_dep_root "${CMAKE_SOURCE_DIR}/vendor/cache/ui-shell/src")

# 各第三方库的 add_subdirectory 包在函数里：option() 走 CMP0077 读作用域变量，
# 普通 set() 不穿越函数边界，库的编译期 flag 也不回漏到本目录。
function(uishell_add_dep name dir)
  if(NOT IS_DIRECTORY "${_uishell_dep_root}/${dir}")
    message(FATAL_ERROR
      "ui-shell spike: missing ${dir} — run `bash spikes/ui-shell/fetch.sh` first")
  endif()
  # 中文 cl 的 /showIncludes 输出是 GBK，MinGW 版 ccache 解析它时崩
  # （filesystem_error: Illegal byte sequence）。第三方目标摘掉 launcher；
  # 函数作用域保证不回漏，paleo_* 目标照常走 ccache。
  set(CMAKE_C_COMPILER_LAUNCHER "")
  set(CMAKE_CXX_COMPILER_LAUNCHER "")
  add_subdirectory("${_uishell_dep_root}/${dir}"
                   "${CMAKE_BINARY_DIR}/_uishell_deps/${name}"
                   EXCLUDE_FROM_ALL)
endfunction()

# 关掉第三方目标从根目录继承的 /W4（仅 MSVC 告警级，不是错误）。
function(uishell_silence dir)
  get_property(_subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
  foreach(_s IN LISTS _subdirs)
    uishell_silence("${_s}")
  endforeach()
  get_property(_targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
  foreach(_t IN LISTS _targets)
    get_target_property(_type "${_t}" TYPE)
    # 只给真正编源文件的目标压告警：INTERFACE/UTILITY 不可设编译选项。
    if(NOT _type STREQUAL "INTERFACE_LIBRARY" AND NOT _type STREQUAL "UTILITY")
      target_compile_options("${_t}" PRIVATE $<$<COMPILE_LANGUAGE:CXX>:/w>)
    endif()
  endforeach()
endfunction()

# --- QWindowKit（标题栏）：静态、只编 widgets 模块（主构建已引入时直接复用） ---
if(NOT TARGET QWindowKit::Widgets)
  set(QWINDOWKIT_BUILD_STATIC ON)
  set(QWINDOWKIT_BUILD_WIDGETS ON)
  set(QWINDOWKIT_BUILD_QUICK OFF)
  set(QWINDOWKIT_BUILD_EXAMPLES OFF)
  set(QWINDOWKIT_BUILD_TESTS OFF)
  set(QWINDOWKIT_BUILD_DOCUMENTATIONS OFF)
  set(QWINDOWKIT_INSTALL OFF)
  uishell_add_dep(qwindowkit "qwindowkit")
  uishell_silence("${CMAKE_BINARY_DIR}/_uishell_deps/qwindowkit")
endif()

# --- Qlementine（控件风格）：静态（主构建已引入时直接复用） ---
if(NOT TARGET qlementine)
  set(QLEMENTINE_SANDBOX OFF)
  set(QLEMENTINE_SHOWCASE OFF)
  uishell_add_dep(qlementine "qlementine")
  uishell_silence("${CMAKE_BINARY_DIR}/_uishell_deps/qlementine")
endif()

# --- qlementine-icons（外壳图标）：静态、qt_add_resources 内嵌 ---
if(NOT TARGET qlementine-icons)
  set(QLEMENTINE_ICONS_SANDBOX OFF)
  uishell_add_dep(qlementine-icons "qlementine-icons")
  uishell_silence("${CMAKE_BINARY_DIR}/_uishell_deps/qlementine-icons")
endif()

# --- Qt Advanced Docking System（停靠首选）：静态（主构建已引入时直接复用） ---
if(NOT TARGET ads::qtadvanceddocking)
  set(BUILD_STATIC ON)
  set(BUILD_EXAMPLES OFF)
  uishell_add_dep(qtadvanceddocking "qt-advanced-docking-system")
  uishell_silence("${CMAKE_BINARY_DIR}/_uishell_deps/qtadvanceddocking")
endif()

# --- KDDockWidgets（停靠备选）：静态、仅 qtwidgets 前端 ---
set(KDDockWidgets_STATIC ON)
set(KDDockWidgets_QT6 ON)
set(KDDockWidgets_TESTS OFF)
set(KDDockWidgets_EXAMPLES OFF)
set(KDDockWidgets_DOCS OFF)
set(KDDockWidgets_FRONTENDS "qtwidgets" CACHE STRING "spike pins the qtwidgets frontend" FORCE)
uishell_add_dep(kddockwidgets "kddockwidgets")
uishell_silence("${CMAKE_BINARY_DIR}/_uishell_deps/kddockwidgets")

add_executable(ui_shell_spike
  src/main.cpp
  src/shellwindow.h
  src/shellwindow.cpp
  src/theme.h
  src/theme.cpp
  src/views.h
  src/views.cpp
  src/engine_tabs.cpp
  src/engine_ads.cpp
  src/engine_kddw.cpp
  src/dockengine.h
  src/probe.h
  src/probe.cpp
  src/probe_screen.h
)

target_include_directories(ui_shell_spike PRIVATE
  "${CMAKE_CURRENT_SOURCE_DIR}/src"
  "${CMAKE_SOURCE_DIR}/src"
  "${CMAKE_SOURCE_DIR}/src/ui"
)

target_compile_definitions(ui_shell_spike PRIVATE
  PALEO_UISHELL_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
)

target_link_libraries(ui_shell_spike PRIVATE
  paleo_ui_kit
  paleo_domain_ui_wells
  paleo_domain_ui_seismic
  paleo_data_gis
  paleo_glm
  QWindowKit::Widgets
  qlementine
  qlementine-icons
  ads::qtadvanceddocking
  KDAB::kddockwidgets
  Qt6::WebEngineWidgets
  Qt6::Svg
  psapi
  user32
  gdi32
)

# 与 paleo_* 共享库同目录落盘，直接拿到全部依赖 DLL 的运行时邻位。
set_target_properties(ui_shell_spike PROPERTIES
  RUNTIME_OUTPUT_DIRECTORY "${PALEO_RUNTIME_BIN_DIR}")

# 运行时资源（GeoJSON、网页替身、LAS/SEGY 测试数据）按源码树绝对路径寻址，
# 不复制进构建树：探针要的就是真实文件。
