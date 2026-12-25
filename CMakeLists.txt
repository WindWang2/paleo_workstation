cmake_minimum_required(VERSION 3.28)
# 可选编译缓存 launcher（ccache/sccache）必须在 project() 之前生效。
include("${CMAKE_SOURCE_DIR}/cmake/paleo-compiler-launcher.cmake")
project(paleo_workbench C CXX)

option(PALEO_BUILD_UI_SHELL_SPIKE "Build the P0 ui-shell docking comparison spike (spikes/ui-shell)" OFF)

set(CMAKE_CXX_STANDARD 20) # QGIS 4.2 headers require C++20 (defaulted operator==)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# 本仓无 C++20 named modules；CMake≥3.28+Ninja 的默认扫描会往每条编译命令
# 塞 -fdeps-format/-fmodule-mapper（GCC 专属 flag，clang-tidy 不认，见
# tools/check_tidy.py）还拖慢编译——显式关掉。
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON) # wave3/ux-consistency: vendored fonts qrc
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# windows.h defines max as a function-like macro; it rewrites std::max inside
# QGIS headers (C2589 on MSVC) whenever a Windows header reaches a TU first.
if(MSVC)
  add_compile_definitions(NOMINMAX)
  add_compile_options(/utf-8 /W4)
else()
  # #134：MSVC 把花括号窄化（int→double 等）当硬错误 C2397，GCC/Clang 默认
  # 只告警——Linux 绿、Windows 红。这里升为错误，让 Linux CI 提前暴露。
  add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Werror=narrowing>)
  # PW-025：与 MSVC /W4 对齐，GCC/Clang 也打开常规告警，让 Linux 开发者看到
  # Windows 侧会报的问题。只告警、不 -Werror（存量告警先攒基线再按需收紧）；
  # 可用 -DPALEO_EXTRA_WARNINGS=OFF 关闭（例如第三方头噪声过大时）。
  option(PALEO_EXTRA_WARNINGS "Enable -Wall -Wextra on GCC/Clang" ON)
  if(PALEO_EXTRA_WARNINGS)
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-Wall> $<$<COMPILE_LANGUAGE:CXX>:-Wextra>)
  endif()
endif()

include("${CMAKE_SOURCE_DIR}/cmake/paleo-build-options.cmake")
include("${CMAKE_SOURCE_DIR}/cmake/paleo-shared-module.cmake")

include("${CMAKE_SOURCE_DIR}/cmake/paleo-dependencies.cmake")

include("${CMAKE_SOURCE_DIR}/cmake/paleo-modules-data.cmake")
include("${CMAKE_SOURCE_DIR}/cmake/paleo-modules-ui.cmake")

enable_testing()

include("${CMAKE_SOURCE_DIR}/cmake/paleo-test-infra.cmake")
include("${CMAKE_SOURCE_DIR}/cmake/paleo-tests.cmake")

# ---- 并行开发挂点 ----
# 各并行方向的新增源文件/测试一律放 cmake/extra-<方向>.cmake，内容为：
#   target_sources(paleo_<模块> PRIVATE src/.../foo.cpp)
#   add_paleo_test(tst_foo)
# 禁止直接改本文件的模块源列表——并行分支在此汇合零冲突。
# 归属口径（#979）：owner = 直接编译源文件的 first-party target；具名域子库
#（paleo_ui_seismic / paleo_workflow_dataops 等）是独立 owner，入口/工具可执行
# 文件不是模块。cmake/module-sources.json 是由 tools/check_module_sources.py
# 生成并校验的唯一枚举入口；新增/移动源码后必须刷新，禁止手工维护失真副本。
# 显式清单登记替代隐式 GLOB，根治构建目录漂移与测试漏注（P1-14 / TEST-01）
set(_paleo_extra_manifest
  "${CMAKE_SOURCE_DIR}/cmake/extra-data-service.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-agent-python.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-pi-agent.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-mamcl.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-domain-core.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-domain-data-preview.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-domain-stratigraphy.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-domain-seismic.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-domain-mapping.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-domain-ai-agent.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-vdb.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-plugin-host.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-install.cmake"
)
# 双向核对：新增文件必须登记，已登记文件不得缺失，重复登记也立即失败。
# 先验证再 include，避免缺失功能被 EXISTS 静默跳过或半份清单已执行。
include("${CMAKE_SOURCE_DIR}/cmake/paleo-extra-manifest.cmake")
paleo_validate_extra_manifest("${CMAKE_SOURCE_DIR}" ${_paleo_extra_manifest})
foreach(_f IN LISTS _paleo_extra_manifest)
  include("${_f}")
endforeach()

include("${CMAKE_SOURCE_DIR}/cmake/paleo-core-shared.cmake")
include("${CMAKE_SOURCE_DIR}/cmake/paleo-domain-shared.cmake")
include("${CMAKE_SOURCE_DIR}/cmake/paleo-test-labels.cmake")

# 实验性 unity build（devex T6）：在全部 paleo_*_obj 创建之后启用，避免跳过 INTERFACE 伞。
if(PALEO_UNITY_BUILD)
  get_property(_paleo_dir_targets DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" PROPERTY BUILDSYSTEM_TARGETS)
  foreach(_t IN LISTS _paleo_dir_targets)
    if(_t MATCHES "^paleo_.*_obj$")
      set_target_properties(${_t} PROPERTIES UNITY_BUILD TRUE UNITY_BUILD_BATCH_SIZE 8)
    endif()
  endforeach()
endif()

if(PALEO_BUILD_UI_SHELL_SPIKE)
  add_subdirectory(spikes/ui-shell)
endif()

# compile_commands.json 同步到源码根供 clangd 索引（须在全部目标定义之后）。
include("${CMAKE_SOURCE_DIR}/cmake/paleo-compile-commands-sync.cmake")
