cmake_minimum_required(VERSION 3.28)
# 可选编译缓存 launcher（ccache/sccache）必须在 project() 之前生效。
include("${CMAKE_SOURCE_DIR}/cmake/paleo-compiler-launcher.cmake")
project(paleo_workbench C CXX)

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
  "${CMAKE_SOURCE_DIR}/cmake/extra-well-logtext.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-import-ux.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ai-chat.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-batch.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-theme.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-common.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-icons.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-notify.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-patterns.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-seismic.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-wellsection.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-wellcomposite.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-preview.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-ai.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-data.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-stratigraphy.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-mapping.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-capability-host.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-well-facies.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-catalog-sqlite.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-coordinate-inputs.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-crossplot-facies.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-data.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-data-service.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-workflow-stratigraphy.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-workflow-mapping.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-workflow-aichat.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-workflow-project.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-workflow-seismic.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-workflow-capability.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-workflow-python.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-workflow-ops.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-stratigraphy-web.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-section-horizons.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-unit-analysis.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-data-asset-deepening.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-deepen-a.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-deepen-b.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-deepen-c.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-deepen-d.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-derivation-graph.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-evolution.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-facies-automapping.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-faultinterp.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-fault-surface.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-geostat.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-algorithm-registry.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-i1-agent-geostat-atoms.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-idw-hullclip.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-install.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-io-perf.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-io-boundary.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-mamcl.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-mapping.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-qgis-edit.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-qgis-layout.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-p5-mapbook-delivery.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-p2-seismic-cache.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-petrophys.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-property-modeling.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-prediction-facies.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-python-scripting.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-agent-python.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-agent-python-analysis.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-agent-python-generated.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-agent-python-numeric-table.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-agent-python-seismic-trace.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-agent-python-outputs.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-g1-agent-model-transport.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-h6-agent-model-diagnostics.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-pi-agent.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-g2-agent-turn-execution.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-h7-agent-result-retrieval.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-qgis-ui-deepening.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-realization.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-section-split.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-sections-alignment.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-seismic.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-seismic-fusion.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-seismic-inversion.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-p3-geostat-inputs.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-p3-factor-publication.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-shell-lifecycle.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-sf-kriging.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-sf-completion.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-sf-deep.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-shortcuts-help.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-layout.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-edittools.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-surfaceops.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-time-depth.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ux.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-well-logset.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-well-trajectory.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-wellcomposite.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-welltops.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-wellsection.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-test-deepening.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-xplot-sup-supervised.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-xplot-sup-em.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-xplot-sup-som.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-xplot-sup-service.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-xplot-sup-ui.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-p1-data-commands.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-p2-data-query.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-p5-edit-lifecycle.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-ui-cmdregistry.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-p1-import-integrity.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-p4-onnx-prediction.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-p6-map-save.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-c-workbench-commands.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-a-async-previews.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-b-runtime-lifecycle.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-g3-agent-tool-contracts.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-g4-agent-operation-recovery.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-g5-agent-conversation-workbench.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-h1-agent-context-budget.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-h3-agent-plan-outputs.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-h5-agent-plan-workbench.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-h2-agent-session-archive.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-h4-agent-operation-discovery.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-i3-agent-map-display-atoms.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-j2-agent-map-observation-atoms.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-i5-agent-capability-discovery.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-i4-agent-semantic-navigation-atoms.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-i2-agent-unit-onnx-atoms.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-j1-agent-petrophysics-atoms.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-k2-agent-well-display-atoms.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-l2-agent-seismic-display-atoms.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-m5-agent-seismic3d-display-atoms.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-k1-agent-trace-inversion-atoms.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-l1-agent-synthetic-trace-atoms.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-m3-agent-tool-catalog-selection.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-m4-agent-curve-expression-atoms.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-m2-agent-wellsection-display-atoms.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-m1-agent-cluster-model-atoms.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-vdb.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-services-seismic.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-services-preview.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-services-runtime.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-services-well.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-services-stratigraphy.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-services-capability.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-algorithms-qgs.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-seismic-section-objects.cmake"
  "${CMAKE_SOURCE_DIR}/cmake/extra-plugin-host.cmake"
)
# 双向核对：新增文件必须登记，已登记文件不得缺失，重复登记也立即失败。
# 先验证再 include，避免缺失功能被 EXISTS 静默跳过或半份清单已执行。
include("${CMAKE_SOURCE_DIR}/cmake/paleo-extra-manifest.cmake")
paleo_validate_extra_manifest("${CMAKE_SOURCE_DIR}" ${_paleo_extra_manifest})
foreach(_f IN LISTS _paleo_extra_manifest)
  include("${_f}")
endforeach()

include("${CMAKE_SOURCE_DIR}/cmake/paleo-core-shared.cmake")
include("${CMAKE_SOURCE_DIR}/cmake/paleo-test-labels.cmake")

# compile_commands.json 同步到源码根供 clangd 索引（须在全部目标定义之后）。
include("${CMAKE_SOURCE_DIR}/cmake/paleo-compile-commands-sync.cmake")
