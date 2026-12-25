# cmake/paleo-dependencies.cmake — 外部依赖探测：QGIS/Qt/GDAL/GEOS/QScintilla、4 层依赖伞、vendored 库（SARibbon/segyio/glm/sbm/ORT）
# 由根 CMakeLists.txt 按顺序 include()（纯结构拆分，语义与拆分前逐行一致）。
# 注意：include() 不开新作用域，CMAKE_SOURCE_DIR 仍是仓库根。
# 文件名刻意不用 extra- 前缀——extra-*.cmake 受 _paleo_extra_manifest 防漏对账。

if(NOT EXISTS "${CMAKE_SOURCE_DIR}/vendor/Data_service/cmake/PaleoDependencyPrefix.cmake")
  message(FATAL_ERROR "Pinned Data_service is missing. Run: git submodule update --init --recursive -- vendor/Data_service")
endif()
include("${CMAKE_SOURCE_DIR}/vendor/Data_service/cmake/PaleoDependencyPrefix.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/paleo-project-prefix.cmake")

# deb 闭包链接期 NEEDED 解析：Debian 库相互 NEEDED 依赖靠系统默认路径 +
# update-alternatives 顶层链接，解包式 vendored 前缀两者皆无——ld 传递依赖
# 只认 -rpath-link 目录（实测 -L/LIBRARY_PATH 均不参与 NEEDED 解析）。
# 把前缀下所有含 .so 的目录统一注入（含 blas/lapack/pulseaudio 这类
# alternatives 子目录），armadillo→blas、libpulse→pulsecommon 等链才接得上。
if(QGIS_PREFIX AND UNIX AND NOT APPLE AND EXISTS "${QGIS_PREFIX}/lib")
  file(GLOB_RECURSE _pal_sos "${QGIS_PREFIX}/lib/*.so*")
  set(_pal_linkdirs "")
  foreach(_so IN LISTS _pal_sos)
    get_filename_component(_d "${_so}" DIRECTORY)
    list(APPEND _pal_linkdirs "${_d}")
  endforeach()
  list(REMOVE_DUPLICATES _pal_linkdirs)
  foreach(_d IN LISTS _pal_linkdirs)
    add_link_options("-Wl,-rpath-link,${_d}")
  endforeach()
  list(LENGTH _pal_linkdirs _pal_n)
  message(STATUS "deb 闭包 rpath-link 目录数: ${_pal_n}")
  unset(_pal_sos)
  unset(_pal_linkdirs)
  unset(_pal_n)
endif()
set(_paleo_qt_modules Core Gui Widgets Test Sql Xml Concurrent Svg PrintSupport
    Network SerialPort Positioning UiTools OpenGLWidgets Pdf PdfWidgets Core5Compat WebEngineWidgets)
find_package(Qt6 REQUIRED CONFIG COMPONENTS ${_paleo_qt_modules} LinguistTools
  PATHS "${PALEO_DEPENDENCY_PREFIX}" "${PALEO_DEPENDENCY_PREFIX}/apps/qt6" NO_DEFAULT_PATH)
paleo_require_dependency_path("${Qt6_DIR}/Qt6Config.cmake" "Qt6 CMake configuration")
foreach(_paleo_qt_component IN ITEMS ${_paleo_qt_modules} moc rcc uic lrelease)
  paleo_require_dependency_import("Qt6::${_paleo_qt_component}")
endforeach()
unset(_paleo_qt_modules)
paleo_find_base_zlib()
paleo_find_base_zstd(PALEO_ZSTD_TARGET)

# QGIS packages do not provide a common CMake config across the supported layouts.
set(_paleo_lib_paths "${PALEO_DEPENDENCY_PREFIX}/lib"
  "${PALEO_DEPENDENCY_PREFIX}/lib/${CMAKE_LIBRARY_ARCHITECTURE}")
set(_paleo_inc "${PALEO_DEPENDENCY_PREFIX}/include")
find_path(QGIS_INCLUDE_DIR qgsapplication.h PATHS "${_paleo_inc}/qgis"
  "${PALEO_QGIS_RUNTIME_PREFIX}/include" NO_DEFAULT_PATH REQUIRED)
find_library(QGIS_CORE_LIB qgis_core PATHS ${_paleo_lib_paths}
  "${PALEO_QGIS_RUNTIME_PREFIX}/lib" NO_DEFAULT_PATH REQUIRED)
find_library(QGIS_GUI_LIB qgis_gui PATHS ${_paleo_lib_paths}
  "${PALEO_QGIS_RUNTIME_PREFIX}/lib" NO_DEFAULT_PATH REQUIRED)
find_library(QGIS_ANALYSIS_LIB qgis_analysis PATHS ${_paleo_lib_paths}
  "${PALEO_QGIS_RUNTIME_PREFIX}/lib" NO_DEFAULT_PATH REQUIRED)
find_path(GDAL_INCLUDE_DIR gdal.h PATHS "${_paleo_inc}" "${_paleo_inc}/gdal" NO_DEFAULT_PATH REQUIRED)
find_library(GDAL_LIB gdal PATHS ${_paleo_lib_paths} NO_DEFAULT_PATH REQUIRED)
find_path(GEOS_INCLUDE_DIR geos_c.h PATHS "${_paleo_inc}" NO_DEFAULT_PATH REQUIRED)
find_library(GEOS_C_LIB geos_c PATHS ${_paleo_lib_paths} NO_DEFAULT_PATH REQUIRED)
find_path(QSCINTILLA_INCLUDE_DIR Qsci/qsciapis.h PATHS "${_paleo_inc}"
  "${_paleo_inc}/${CMAKE_LIBRARY_ARCHITECTURE}/qt6" "${PALEO_DEPENDENCY_PREFIX}/apps/qt6/include"
  NO_DEFAULT_PATH REQUIRED)
foreach(dependency IN ITEMS QGIS_INCLUDE_DIR QGIS_CORE_LIB QGIS_GUI_LIB QGIS_ANALYSIS_LIB
                            GDAL_INCLUDE_DIR GDAL_LIB GEOS_INCLUDE_DIR GEOS_C_LIB QSCINTILLA_INCLUDE_DIR)
  paleo_require_dependency_path("${${dependency}}" "${dependency}")
endforeach()

# ============================================================================
# 4-Tier Dependency Architecture (ARCH-03 / P1-05)
# Tier 1: paleo_qt_core        (Headless Qt Core/Gui/Xml/Sql/Concurrent/Network)
# Tier 2: paleo_qgis_core_deps (Headless QGIS Core/Analysis + Tier 1)
# Tier 3: paleo_deps           (Data Umbrella: Tier 2 + GDAL + src include)
# Tier 4: paleo_ui_deps        (UI/Presentation: QGIS GUI + QtWidgets + UI tools)
# Compatibility: paleo_qgis_iface (Combines Tier 2 + Tier 4)
# ============================================================================

add_library(paleo_qt_core INTERFACE)
target_link_libraries(paleo_qt_core INTERFACE
  Qt6::Core Qt6::Gui Qt6::Xml Qt6::Sql Qt6::Concurrent Qt6::Network Qt6::SerialPort Qt6::Positioning)

add_library(paleo_qgis_core_deps INTERFACE)
target_include_directories(paleo_qgis_core_deps INTERFACE ${QGIS_INCLUDE_DIR})
# QScintilla 的头得跟着 QGIS 的头一起传播，见上面 find_path 处的说明。
if(QSCINTILLA_INCLUDE_DIR)
  target_include_directories(paleo_qgis_core_deps INTERFACE "${QSCINTILLA_INCLUDE_DIR}")
endif()
if(QGIS_PREFIX)
  # OSGeo4W installs SQLite, GDAL, GEOS and other public QGIS header
  # dependencies in the prefix's shared include directory.
  target_include_directories(paleo_qgis_core_deps INTERFACE "${QGIS_PREFIX}/include")
  # 非 OSGeo4W 布局（本机 vcpkg 依赖根与 QGIS prefix 分离）下这些头在
  # GDAL/GEOS 的 include 根里：qgsstyle.h 直接 #include <sqlite3.h>，任何
  # 只链 paleo_qgis_iface 的目标（paleo_selfcheck）
  # 都要跟着拿到，否则编译期报 C1083。
  if(GDAL_INCLUDE_DIR)
    target_include_directories(paleo_qgis_core_deps INTERFACE "${GDAL_INCLUDE_DIR}")
  endif()
  if(GEOS_INCLUDE_DIR)
    target_include_directories(paleo_qgis_core_deps INTERFACE "${GEOS_INCLUDE_DIR}")
  endif()
  # 默认运行时 prefix 随构建钉住：裸跑（无 QGIS_PREFIX_PATH env）时
  # provider/srs.db 仍解析到二进制实际链接的 vendor prefix，不静默回落
  # 系统栈（链接与运行资源栈分裂）。env/CLI 覆盖语义不变。
  target_compile_definitions(paleo_qgis_core_deps INTERFACE
    PALEO_QGIS_PREFIX_DEFAULT="${PALEO_QGIS_RUNTIME_PREFIX}")
endif()
# QGIS 公有头直接 include <sqlite3.h>（qgsstyle.h:19）与 GDAL/GEOS 头，但
# 「OSGeo4W 把它们放在 prefix include」这一假设在本机不成立——依赖闭包是
# vcpkg 装的，根在 paleo-qgis-deps/Library/include。只链 paleo_qgis_iface 的
# 目标（paleo_selfcheck）因此拿不到该头。
# 传播已找到的依赖根，与 paleo_deps 的口径对齐。
if(GDAL_INCLUDE_DIR)
  target_include_directories(paleo_qgis_core_deps INTERFACE "${GDAL_INCLUDE_DIR}")
endif()
if(GEOS_INCLUDE_DIR)
  target_include_directories(paleo_qgis_core_deps INTERFACE "${GEOS_INCLUDE_DIR}")
endif()
target_link_libraries(paleo_qgis_core_deps INTERFACE
  ${QGIS_CORE_LIB} ${QGIS_ANALYSIS_LIB} paleo_qt_core)

add_library(paleo_ui_deps INTERFACE)
target_link_libraries(paleo_ui_deps INTERFACE
  ${QGIS_GUI_LIB} Qt6::Widgets Qt6::OpenGLWidgets Qt6::Svg Qt6::PrintSupport Qt6::UiTools Qt6::Pdf Qt6::PdfWidgets)
if(TARGET Qt6::WebEngineWidgets)
  target_link_libraries(paleo_ui_deps INTERFACE Qt6::WebEngineWidgets)
  target_compile_definitions(paleo_ui_deps INTERFACE PALEO_HAVE_WEBENGINE=1)
  message(STATUS "Qt6 WebEngineWidgets found — embedded web shell enabled")
else()
  message(STATUS "Qt6 WebEngineWidgets NOT found — WebViewPanel degrades to the external browser")
endif()

add_library(paleo_qgis_iface INTERFACE)
target_link_libraries(paleo_qgis_iface INTERFACE paleo_qgis_core_deps paleo_ui_deps)

# GPKG fixture fallback
set(FIXTURE_GPKG ${CMAKE_SOURCE_DIR}/testdata/fixture.gpkg)

# ---- ui/ribbon：SARibbon v2.9.5（vendor/saribbon，MIT，amalgamated 单文件） ----
# Phase 4：独立 SHARED DLL（bin/paleo_saribbon.dll），供 paleo_ui_kit / paleo_shell /
# 插件与测试复用同一份 SARibbon Q_OBJECT staticMetaObject 与 SARibbonResource qrc。
add_library(paleo_saribbon SHARED vendor/saribbon/SARibbon.h vendor/saribbon/SARibbon.cpp)
target_include_directories(paleo_saribbon SYSTEM PUBLIC ${CMAKE_SOURCE_DIR}/vendor/saribbon)
target_compile_definitions(paleo_saribbon
  PUBLIC
    SA_RIBBON_BAR_SHARED_LIB
    SARIBBON_USE_3RDPARTY_FRAMELESSHELPER=0
  PRIVATE
    SA_RIBBON_BAR_MAKE_LIB
    SA_COLOR_WIDGETS_MAKE_LIB)
target_link_libraries(paleo_saribbon PUBLIC Qt6::Core Qt6::Gui Qt6::Widgets)
target_compile_options(paleo_saribbon PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>) # 第三方源不改，静音其告警
set_target_properties(paleo_saribbon PROPERTIES
  WINDOWS_EXPORT_ALL_SYMBOLS ON
  RUNTIME_OUTPUT_DIRECTORY "${PALEO_RUNTIME_BIN_DIR}"
  LIBRARY_OUTPUT_DIRECTORY "${PALEO_RUNTIME_BIN_DIR}"
  ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib"
)
if(NOT WIN32)
  set(_paleo_saribbon_install_rpath
    "$ORIGIN"
    "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
    "$ORIGIN/../lib")
  list(REMOVE_DUPLICATES _paleo_saribbon_install_rpath)
  set_target_properties(paleo_saribbon PROPERTIES
    BUILD_RPATH "$ORIGIN"
    INSTALL_RPATH "${_paleo_saribbon_install_rpath}"
    INSTALL_RPATH_USE_LINK_PATH FALSE
  )
endif()
install(TARGETS paleo_saribbon
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
  LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR}
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR})

# ---- vendor/segyio: segyio v2.0.0-alpha.1 C library（本地补丁见 vendor/segyio/PATCHES.md）----
add_library(paleo_segyio STATIC vendor/segyio/src/segy.c)
target_include_directories(paleo_segyio SYSTEM PUBLIC ${CMAKE_SOURCE_DIR}/vendor/segyio/include)
# 64 位 seek 宏按平台：MSVC 无 fseeko/ftello（LLP64 long=32bit 走
# _fseeki64/_ftelli64 分支），POSIX 走 fseeko/ftello。
if(MSVC)
  # 不定义 HAVE_FSTATI64 时，MSVC 的 fstat 是 _fstat64i32，st_size 仍为 32 位。
  # 超过 2GB 的 SEG-Y 会 EOVERFLOW；segy_traces 把这次失败报成 segyio error=3。
  target_compile_definitions(paleo_segyio PRIVATE HAVE_SYS_STAT_H HAVE_FSEEKI64 HAVE_FTELLI64 HAVE_FSTATI64)
else()
  target_compile_definitions(paleo_segyio PRIVATE
    HAVE_SYS_STAT_H HAVE_FSEEKO HAVE_FTELLO _FILE_OFFSET_BITS=64)
endif()
target_compile_options(paleo_segyio PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>)
set_target_properties(paleo_segyio PROPERTIES AUTOMOC OFF AUTORCC OFF AUTOUIC OFF)

# ---- vendor/glm: OpenGL Mathematics (header-only) ----
add_library(paleo_glm INTERFACE)
target_include_directories(paleo_glm SYSTEM INTERFACE ${CMAKE_SOURCE_DIR}/vendor/glm)

# ---- Qlementine / qlementine-icons（MIT，钉版见 vendor/manifest.json 与 spikes/ui-shell/deps.lock.json） ----
set(PALEO_UI_SHELL_DEPS_DIR "${CMAKE_SOURCE_DIR}/vendor/cache/ui-shell/src"
    CACHE PATH "Unpacked ui-shell dependencies root (qlementine, qlementine-icons, ...)")

function(_paleo_silence_thirdparty_dir dir)
  get_property(_subdirs DIRECTORY "${dir}" PROPERTY SUBDIRECTORIES)
  foreach(_s IN LISTS _subdirs)
    _paleo_silence_thirdparty_dir("${_s}")
  endforeach()
  get_property(_targets DIRECTORY "${dir}" PROPERTY BUILDSYSTEM_TARGETS)
  foreach(_t IN LISTS _targets)
    get_target_property(_type "${_t}" TYPE)
    if(NOT _type STREQUAL "INTERFACE_LIBRARY" AND NOT _type STREQUAL "UTILITY")
      set_target_properties("${_t}" PROPERTIES POSITION_INDEPENDENT_CODE ON)
      target_compile_options("${_t}" PRIVATE $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>)
    endif()
  endforeach()
endfunction()

function(_paleo_add_uishell_dep name dir)
  if(NOT IS_DIRECTORY "${PALEO_UI_SHELL_DEPS_DIR}/${dir}")
    message(FATAL_ERROR
      "Missing third-party dependency '${dir}' in ${PALEO_UI_SHELL_DEPS_DIR}. "
      "Run `bash spikes/ui-shell/fetch.sh` or set -DPALEO_UI_SHELL_DEPS_DIR=<path>.")
  endif()
  # 中文 cl 的 /showIncludes 为 GBK，MinGW ccache 解析会崩；函数作用域仅对第三方目标摘除。
  set(CMAKE_C_COMPILER_LAUNCHER "")
  set(CMAKE_CXX_COMPILER_LAUNCHER "")
  set(BUILD_SHARED_LIBS OFF)
  add_subdirectory("${PALEO_UI_SHELL_DEPS_DIR}/${dir}"
                   "${CMAKE_BINARY_DIR}/_paleo_thirdparty/${name}"
                   EXCLUDE_FROM_ALL)
  _paleo_silence_thirdparty_dir("${CMAKE_BINARY_DIR}/_paleo_thirdparty/${name}")
endfunction()

if(NOT TARGET qlementine)
  set(QLEMENTINE_SANDBOX OFF)
  set(QLEMENTINE_SHOWCASE OFF)
  _paleo_add_uishell_dep(qlementine "qlementine")
endif()

if(NOT TARGET qlementine-icons)
  set(QLEMENTINE_ICONS_SANDBOX OFF)
  _paleo_add_uishell_dep(qlementine-icons "qlementine-icons")
endif()

if(NOT TARGET ads::qtadvanceddocking)
  set(BUILD_STATIC ON)
  set(BUILD_EXAMPLES OFF)
  _paleo_add_uishell_dep(qtadvanceddocking "qt-advanced-docking-system")
endif()

if(WIN32 AND NOT TARGET QWindowKit::Widgets)
  set(QWINDOWKIT_BUILD_STATIC ON)
  set(QWINDOWKIT_BUILD_WIDGETS ON)
  set(QWINDOWKIT_BUILD_QUICK OFF)
  set(QWINDOWKIT_BUILD_EXAMPLES OFF)
  set(QWINDOWKIT_BUILD_TESTS OFF)
  set(QWINDOWKIT_BUILD_DOCUMENTATIONS OFF)
  set(QWINDOWKIT_INSTALL OFF)
  _paleo_add_uishell_dep(qwindowkit "qwindowkit")
endif()

# ---- vendor/sbm: Seismic-Body-Management engine（Data/Sgy + Engine + Render/ColorMap） ----
# 上游 SeismicF3Viewer 的 headless 地震引擎，溯源与本地补丁见 vendor/sbm/{README,PATCHES}.md。
# 顶层一律经 Engine/Sdk.h 的 sdk::Dataset facade 使用；UI 侧旧引用走 domain/seismic 转发头。
add_library(paleo_sbm STATIC
    vendor/sbm/src/Data/Sgy/SgyCoordinateMapper.cpp
    vendor/sbm/src/Data/Sgy/SgyDataCache.cpp
    vendor/sbm/src/Data/Sgy/SgyFileReader.cpp
    vendor/sbm/src/Data/Sgy/SgyIndex.cpp
    vendor/sbm/src/Data/Sgy/SgyIndexBuilder.cpp
    vendor/sbm/src/Data/Sgy/SgyIndexCache.cpp
    vendor/sbm/src/Data/Sgy/SgyIndexJob.cpp
    vendor/sbm/src/Data/Sgy/SgyIndexService.cpp
    vendor/sbm/src/Data/Sgy/SgyIo.cpp
    vendor/sbm/src/Data/Sgy/SgyReadSession.cpp
    vendor/sbm/src/Data/Sgy/SgyRuleLayout.cpp
    vendor/sbm/src/Data/Sgy/SgySectionBuilder.cpp
    vendor/sbm/src/Data/Sgy/SgySequentialScan.cpp
    vendor/sbm/src/Data/Sgy/SgyTaskQueue.cpp
    vendor/sbm/src/Data/Sgy/SgyVolume.cpp
    vendor/sbm/src/Data/Sgy/SgyVolumeLookup.cpp
    vendor/sbm/src/Data/Sgy/SgyWellLocator.cpp
    vendor/sbm/src/Engine/Cache.cpp
    vendor/sbm/src/Engine/LayoutV5.cpp
    vendor/sbm/src/Engine/LodBuilder.cpp
    vendor/sbm/src/Engine/PagedPipeline.cpp
    vendor/sbm/src/Engine/PagedWorkspace.cpp
    vendor/sbm/src/Engine/PlannedReader.cpp
    vendor/sbm/src/Engine/PlannedSection.cpp
    vendor/sbm/src/Engine/QuickOpen.cpp
    vendor/sbm/src/Engine/ReadPlan.cpp
    vendor/sbm/src/Engine/RoiWorkspaceBuilder.cpp
    vendor/sbm/src/Engine/Sdk.cpp
    vendor/sbm/src/Engine/SdkC.cpp
    vendor/sbm/src/Engine/SgyVolumeSource.cpp
    vendor/sbm/src/Engine/StorageProfile.cpp
    vendor/sbm/src/Engine/TranscodeJob.cpp
    vendor/sbm/src/Engine/WorkspaceFormat.cpp
    vendor/sbm/src/Engine/WorkspaceVolumeSource.cpp
    vendor/sbm/src/Render/ColorMap.cpp)
target_include_directories(paleo_sbm SYSTEM PUBLIC ${CMAKE_SOURCE_DIR}/vendor/sbm/src)
# 上游按 C++17 写 .u8string()；char8_t 会打碎 30 处调用。头文件零 char8_t 使用，flag 即可。
target_compile_options(paleo_sbm PRIVATE
  $<IF:$<CXX_COMPILER_ID:MSVC>,/Zc:char8_t-,-fno-char8_t>
  $<IF:$<CXX_COMPILER_ID:MSVC>,/w,-w>) # 第三方源不改其告警
target_link_libraries(paleo_sbm PUBLIC paleo_segyio paleo_glm PRIVATE Qt6::Core)
set_target_properties(paleo_sbm PROPERTIES AUTOMOC OFF AUTORCC OFF AUTOUIC OFF)
# zstd 块压缩（可选；SEISMIC_HAVE_ZSTD 控制上游开关）
if(PALEO_ZSTD_TARGET)
  target_compile_definitions(paleo_sbm PUBLIC SEISMIC_HAVE_ZSTD) # PUBLIC：消费方按此选 codec
  target_link_libraries(paleo_sbm PRIVATE ${PALEO_ZSTD_TARGET})
endif()

add_executable(paleo_selfcheck src/selfcheck/main.cpp)
target_link_libraries(paleo_selfcheck PRIVATE paleo_qgis_iface)
qt_add_resources(paleo_selfcheck selfcheck_data PREFIX "/selfcheck"
  BASE testdata FILES testdata/fixture.gpkg)
if(WIN32)
  target_sources(paleo_selfcheck PRIVATE src/app/portableenvironment.cpp)
  target_link_libraries(paleo_selfcheck PRIVATE ${GDAL_LIB})
endif()

# demo 工程无头构建工具（组装根）：xlsx 转规范井文本 + 生产导入路径 +
# georeference 落 project.paleo + 重开自校验。用法见 src/app/mkproject.cpp 头注。
# 方向 78：--manifest 清单外置（夹具工厂化）；无 manifest 时行为零变化。
add_executable(paleo_mkproject src/app/mkproject.cpp)
target_link_libraries(paleo_mkproject PRIVATE paleo_services paleo_qgis)

# ---- ONNX Runtime (vendored; spike ET4) — 先于模块库定义，paleo_ai 依赖它 ----
include("${CMAKE_CURRENT_LIST_DIR}/paleo-onnxruntime.cmake")
if(PALEO_LOCKED_ORT)
  set(PALEO_HAVE_ORT TRUE)
  add_library(ort_vendored SHARED IMPORTED)
  if(WIN32)
    set_target_properties(ort_vendored PROPERTIES IMPORTED_LOCATION ${ORT_DLL}
      IMPORTED_IMPLIB ${ORT_LIB} INTERFACE_INCLUDE_DIRECTORIES ${ORT_INCLUDE})
  else()
    set_target_properties(ort_vendored PROPERTIES IMPORTED_LOCATION ${ORT_LIB}
      INTERFACE_INCLUDE_DIRECTORIES ${ORT_INCLUDE})
  endif()
  add_library(paleo_ai_onnx STATIC src/ai/onnxpredictionservice.cpp
    src/ai/tileinference.cpp src/ai/tileprobability.cpp src/ai/horizonsuggest.cpp src/ai/modelregistry.cpp src/ai/onnxmodelbytes.cpp
    src/ai/modelcontractquery.cpp)
  target_link_libraries(paleo_ai_onnx PUBLIC Qt6::Core ort_vendored)
  set_target_properties(paleo_ai_onnx PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_include_directories(paleo_ai_onnx PUBLIC ${CMAKE_SOURCE_DIR}/src)
  target_compile_definitions(paleo_ai_onnx PUBLIC PALEO_HAVE_ORT=1)
  add_library(paleo_ai INTERFACE)
  # remotepredictrouter.cpp 由 extra-domain-ai-agent.cmake 无条件归入 paleo_ai_obj。
  add_library(paleo_ai_obj OBJECT src/ai/remotepredictionservice.cpp)
  set_target_properties(paleo_ai_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_compile_definitions(paleo_ai_obj PRIVATE PALEO_CORE_SHARED_BUILD=1 PALEO_DOMAIN_SERVICES_EXPORTS=1)
  # 方向 92 / #984：paleo_ai 属功能层，此处先声明对 paleo_store/paleo_ai_onnx 的依赖；
  # 对 paleo_services 的显式链接边在 paleo-modules-data.cmake 中 paleo_services 定义后补齐（无环：services 不含 ai）。
  target_link_libraries(paleo_ai_obj PUBLIC paleo_deps paleo_store paleo_ai_onnx)
  target_compile_definitions(paleo_ai_obj PUBLIC PALEO_HAVE_ORT=1)
  # 审计 01 M5：vendorRuntimeDir() 从可执行文件往上找 vendor/onnxruntime，构建目录在
  # 源码树外（-B ../b-asan）时找不到——编译期注入 ORT 根作为向上查找后的回落。
  get_filename_component(_paleo_ort_root "${ORT_INCLUDE}" DIRECTORY)
  target_compile_definitions(paleo_ai_onnx PRIVATE PALEO_ORT_ROOT="${_paleo_ort_root}")
  target_include_directories(paleo_ai_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
  # 刻意保持目录级变量（非逐 target BUILD_RPATH）：它对此后定义的全部 target 生效、
  # 对此前的 paleo_mkproject 等不生效——改成逐 target 会改变 RPATH 集合，非纯重构。
  set(CMAKE_BUILD_RPATH "${CMAKE_SOURCE_DIR}/vendor/onnxruntime/lib")
else()
  set(PALEO_HAVE_ORT FALSE)
  add_library(paleo_ai INTERFACE)
  add_library(paleo_ai_obj OBJECT src/ai/remotepredictionservice.cpp)
  set_target_properties(paleo_ai_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
  target_compile_definitions(paleo_ai_obj PRIVATE PALEO_CORE_SHARED_BUILD=1 PALEO_DOMAIN_SERVICES_EXPORTS=1)
  target_include_directories(paleo_ai_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
  target_link_libraries(paleo_ai_obj PUBLIC Qt6::Core paleo_store) # 无 ORT 时为空壳，仅保留 Core 与 store 依赖
  message(STATUS "onnxruntime not vendored — local ONNX inference disabled; remote services remain available (run ./paleo-dev bootstrap for ONNX)")
endif()
