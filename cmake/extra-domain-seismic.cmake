# Consolidated modular domain manifest: extra-domain-seismic.cmake
# ==== merged from cmake/extra-ui-seismic.cmake ====
# C2a：paleo_ui_seismic —— 地震域 UI（seismic3d + seismicsection）生产 STATIC 切分。
# 只改 CMake 归属，不挪 src/ui/seismic* 目录；壳侧 Agent/主窗粘合仍留 paleo_ui。
# 语义对照：复制 paleo_workflow_{results,tile,unitonnx} 的「主库 PUBLIC 链子库」模式；
# **不要**套用 paleo_batchjobpanel「故意不进 app」的实验旁路。
#
# 失败排查（E10 精神）：若 configure/链接后地震符号缺失或增量仍整库重链 paleo_ui，
# 下一条命令（在构建目录）：
#   ninja -t explain paleo_ui_seismic
#   ninja -t targets all | rg 'paleo_ui_(seismic|theme|notify|icons|patterns)'
#   nm -C libpaleo_ui_theme.a | rg 'PaleoTheme::'
#   nm -C libpaleo_ui_notify.a | rg 'PaleoNotify::'
#   python tools/check_module_sources.py --check
#   python tools/check_layering.py --link-audit
# 核对 A–I 挂点是否仍有 seismic3d|seismicsection 漏挂在裸 paleo_ui；
# Theme/Notify 缺失则先查 paleo_ui_theme / paleo_ui_notify 是否进入链接闭包。

add_library(paleo_ui_seismic INTERFACE)
add_library(paleo_ui_seismic_obj OBJECT)

target_sources(paleo_ui_seismic_obj PRIVATE
  # ---- A 原基座 paleo-modules-ui.cmake ----
  src/ui/seismic3d/seismiccameracontroller.cpp
  src/ui/seismic3d/seismicslicerenderer.cpp
  src/ui/seismic3d/volumeframerenderer.cpp
  src/ui/seismic3d/seismic3dviewportwidget.cpp
  src/ui/seismic3d/seismic3dviewportwidget_scene.cpp
  src/ui/seismic3d/seismic3dviewpanel.cpp
  src/ui/seismic3d/seismic3dviewpanel_volume.cpp
  src/ui/seismic3d/seismic3dviewpanel_sweep.cpp
  src/ui/seismicsection/seismicsectioncanvas.cpp
  src/ui/seismicsection/seismicsectiondockwidget.cpp
  # ---- B extra-seismic.cmake ----
  src/ui/seismic3d/seismic3dcolormap.cpp
  src/ui/seismic3d/seismic3dfallback.cpp
  src/ui/seismic3d/seismic3dtf.cpp
  src/ui/seismic3d/seismic3dtfeditor.cpp
  src/ui/seismic3d/horizonsurfacerenderer.cpp
  src/ui/seismicsection/seismicpickpanel.cpp
  src/ui/seismicsection/seismicattrpanel.cpp
  # ---- C extra-section-split.cmake ----
  src/ui/seismicsection/seismicsectiondock_setup.cpp
  src/ui/seismicsection/seismicsectiondock_bookmark.cpp
  src/ui/seismicsection/seismicsectiondock_attr.cpp
  src/ui/seismicsection/seismicsectiondock_interpret.cpp
  src/ui/seismicsection/seismicsectiondock_track.cpp
  src/ui/seismicsection/seismicsectiondock_wells.cpp
  src/ui/seismicsection/seismicsectiondock_inversion.cpp
  src/ui/seismicsection/seismicsectioncanvas_params.cpp
  src/ui/seismicsection/seismicsectioncanvas_nav.cpp
  src/ui/seismicsection/seismicsectioncanvas_render.cpp
  src/ui/seismicsection/seismicsectioncanvas_paint.cpp
  src/ui/seismicsection/seismicsectioncanvas_interact.cpp
  # ---- D extra-sections-alignment.cmake（壳侧 paleomainwindow_* 仍留 paleo_ui）----
  src/ui/seismicsection/timedepthalignmentdialog.cpp
  src/ui/seismicsection/sectionsetupdialog.cpp
  src/ui/seismicsection/sectionsetupdialog_order.cpp
  # ---- E extra-section-horizons.cmake（wellsection_horizons 仍留 paleo_ui）----
  src/ui/seismicsection/seismicsection_horizons.cpp
  src/ui/seismicsection/seismicsection_welltracks.cpp
  # ---- F extra-fault-surface.cmake ----
  src/ui/seismic3d/faultsurfacerenderer.cpp
  # ---- G extra-seismic-inversion.cmake ----
  src/ui/seismicsection/inversionpanel.cpp
  # ---- H extra-l2-agent-seismic-display-atoms.cmake（adapter/主窗粘合留 paleo_ui）----
  src/ui/seismicsection/seismicsectioncanvas_agent.cpp
  src/ui/seismicsection/seismicsection_agentdisplay.h
  src/ui/seismicsection/seismicsectiondock_agentdisplay.cpp
  # ---- I extra-m5-agent-seismic3d-display-atoms.cmake（adapter/主窗粘合留 paleo_ui）----
  src/ui/seismic3d/seismic3dviewpanel_agent.h
  src/ui/seismic3d/seismic3dviewpanel_agent.cpp
  src/ui/seismic3d/seismic3dviewpanel_agent_apply.cpp
  src/ui/seismic3d/seismic3dviewportwidget_agent.h
  src/ui/seismic3d/seismic3dviewportwidget_agent.cpp
)

# 显式挂常见 Q_OBJECT 头，避免 AUTOMOC 漏扫（与既有 agent 头挂法一致）。
target_sources(paleo_ui_seismic_obj PRIVATE
  src/ui/seismic3d/seismic3dfallback.h
  src/ui/seismic3d/seismic3dtfeditor.h
  src/ui/seismic3d/seismic3dviewpanel.h
  src/ui/seismic3d/seismic3dviewportwidget.h
  src/ui/seismicsection/inversionpanel.h
  src/ui/seismicsection/sectionsetupdialog.h
  src/ui/seismicsection/seismicattrpanel.h
  src/ui/seismicsection/seismicpickpanel.h
  src/ui/seismicsection/seismicsectioncanvas.h
  src/ui/seismicsection/seismicsectiondockwidget.h
  src/ui/seismicsection/timedepthalignmentdialog.h
)


# P2f：从 paleo_ui 吸干的 seismic/fault/agent adapter + 壳粘合
target_sources(paleo_ui_seismic_obj PRIVATE
  src/ui/agentseismic3ddisplayadapter.cpp
  src/ui/agentseismic3ddisplayadapter.h
  src/ui/agentseismic3ddisplayadapter_apply.cpp
  src/ui/agentseismicdisplayadapter.cpp
  src/ui/dialogs/seismicclusterinterpretation.cpp
  src/ui/faults/faultmanagerpanel.cpp
  src/ui/agentseismicdisplayadapter.h
  src/ui/dialogs/seismicclusterinterpretation.h
  src/ui/faults/faultmanagerpanel.h
)

# P4c：巨库吸干
target_sources(paleo_ui_seismic_obj PRIVATE
  src/ui/horizonchipbar.cpp
)
target_sources(paleo_ui_seismic_obj PRIVATE
  src/ui/horizonchipbar.h
)
target_include_directories(paleo_ui_seismic_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

# 链接：对上游客体能 PRIVATE 尽量 PRIVATE；公共头若泄漏类型则 PUBLIC。
# 禁止链回 paleo_ui（防环）。paleo_services 已 PUBLIC 传递 domain/store/algorithms。
target_link_libraries(paleo_ui_seismic_obj PUBLIC
    paleo_ui_common
    paleo_ui_edittools
    paleo_ui_theme
    paleo_ui_notify
    paleo_ui_shortcuts
    paleo_ui_deps
    paleo_qgis_map
    paleo_workflow_mapping
    paleo_workflow_seismic
    paleo_services_seismic
    paleo_services_projectdata
    paleo_domain
    paleo_seismic_sbm_facade
    paleo_store
)

# 生产切分：子库必须进入应用链接闭包（经 paleo_ui → paleo_app）。
target_link_libraries(paleo_ui INTERFACE paleo_ui_seismic)

# Theme/Notify 已迁 paleo_ui_theme / paleo_ui_notify（C2a-theme + E8-0b）：C3 只链
# 仍保留，覆盖「paleo_ui 主窗/agent 适配器 ⇄ seismic 符号」的剩余静态环。不写
# target_link_libraries(paleo_ui_seismic ... paleo_ui)，CMake 目标图无环。
# 只挂在 paleo_ui 上；挂到 paleo_ui_seismic 会触发「SOURCES 依赖自身」。

# ==== merged from cmake/extra-workflow-seismic.cmake ====
# P3d：paleo_workflow_seismic —— 地震/断层/剖面/连井剖面编排生产 STATIC 切分。
# 只改 CMake 归属；UI adapter / 主窗粘合仍留 paleo_ui。

add_library(paleo_workflow_seismic INTERFACE)
add_library(paleo_workflow_seismic_obj OBJECT)

target_sources(paleo_workflow_seismic_obj PRIVATE
  src/workflow/agentseismic3ddisplay.cpp
  src/workflow/agentseismicdisplay.cpp
  src/workflow/faultinterpretationcontroller.cpp
  src/workflow/faultsurfaceworkflow.cpp
  src/workflow/mockseismicinputs.cpp
  src/workflow/sectionworkbench.cpp
  src/workflow/seismicresultpublisher.cpp
  src/workflow/seismicwellintervals.cpp
  src/workflow/wellsectionexport.cpp
  src/workflow/wellsectionworkflow.cpp
  src/workflow/wellsectionworkflow_previewdoc.cpp
)

target_sources(paleo_workflow_seismic_obj PRIVATE
  src/workflow/agentseismic3ddisplay.h
  src/workflow/agentseismicdisplay.h
  src/workflow/faultinterpretationcontroller.h
  src/workflow/faultsurfaceworkflow.h
  src/workflow/mockseismicinputs.h
  src/workflow/sectionworkbench.h
  src/workflow/seismicresultpublisher.h
  src/workflow/seismicwellintervals.h
  src/workflow/wellimpedancetwt.h
  src/workflow/wellsectionexport.h
  src/workflow/wellsectionworkflow.h
)

target_include_directories(paleo_workflow_seismic_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_workflow_seismic_obj PUBLIC
    paleo_workflow_ops_obj
    paleo_workflow_project_obj
    paleo_services_seismic
    paleo_services_preview
    paleo_qgis_map
    paleo_store
    paleo_io
    paleo_domain
    paleo_linkage
    paleo_algorithms
    paleo_ai
    Qt6::Core
    Qt6::Gui
)

target_link_libraries(paleo_workflow INTERFACE paleo_workflow_seismic)

# ==== merged from cmake/extra-seismic-fusion.cmake ====
# Optional local service client; no Python or inference runtime enters the application closure.
add_library(paleo_services_fusion INTERFACE)
add_library(paleo_services_fusion_obj OBJECT
  ${CMAKE_CURRENT_LIST_DIR}/../src/services/seismicattributefusionclient.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/services/seismicattributefusionclient_http.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/services/seismicattributefusionclient_cli.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/services/seismicattributefusionclient_result.cpp)
target_link_libraries(paleo_services_fusion_obj PUBLIC Qt6::Core Qt6::Network)
get_filename_component(_paleo_fusion_include_root "${CMAKE_CURRENT_LIST_DIR}/../src" ABSOLUTE)
target_include_directories(paleo_services_fusion_obj PUBLIC "${_paleo_fusion_include_root}")
if(TARGET paleo_services)
  target_link_libraries(paleo_services INTERFACE paleo_services_fusion)
endif()
add_paleo_test(tst_seismicattributefusion LIBS paleo_services_fusion)
target_compile_definitions(tst_seismicattributefusion PRIVATE
  PALEO_FUSION_TEST_PYTHON="${PALEO_PYTHON3}")

# ==== merged from cmake/extra-services-seismic.cmake ====
# P4：paleo_services_seismic —— 地震任务/数据访问生产 STATIC 切分。

add_library(paleo_services_seismic INTERFACE)
add_library(paleo_services_seismic_obj OBJECT)

target_sources(paleo_services_seismic_obj PRIVATE
  src/services/agentseismic3ddisplayaccess.h
  src/services/agentseismic3ddisplaycontract.cpp
  src/services/agentseismic3ddisplaycontract.h
  src/services/capabilityseismicinput.cpp
  src/services/seismicclusterlabels.cpp
  src/services/seismicdataaccess.cpp
  src/services/seismicdataprojection.cpp
  src/services/seismichorizoncluster.cpp
  src/services/seismichorizonscatter.cpp
  src/services/seismiclinecache.cpp
  src/services/seismicmapping.cpp
  src/services/seismicsectionhorizons.cpp
  src/services/seismictaskservice.cpp
  src/services/seismictaskservice_attr.cpp
  src/services/seismictaskservice_data.cpp
  src/services/seismictaskservice_interp.cpp
  src/services/seismictaskservice_slice.cpp
  src/services/seismictaskservice_transcode.cpp
  src/services/seismictaskservice_viz.cpp
  src/services/seismicunitinput.cpp
  src/services/seismicwelltrace.cpp
  src/services/seismicworkspacepaths.cpp
)

target_sources(paleo_services_seismic_obj PRIVATE
  src/services/seismictaskservice.h
  src/services/sectiondoc.h
  src/services/agentseismicdisplayaccess.h
  src/services/seismicsectiondata.h
  src/services/seismicsource.h
)


# P4c：巨库吸干
target_sources(paleo_services_seismic_obj PRIVATE
  src/services/synthetictracecontract.cpp
  src/services/synthetictraceinputs.cpp
  src/services/synthetictraceplan.cpp
  src/services/synthetictraceresult.cpp
  src/services/traceinversioncontract.cpp
  src/services/traceinversioninputs.cpp
  src/services/traceinversionplan.cpp
  src/services/traceinversionresult.cpp
)
target_sources(paleo_services_seismic_obj PRIVATE
  src/services/synthetictracecontract.h
  src/services/synthetictraceinputs.h
  src/services/synthetictraceresult.h
  src/services/traceinversioncontract.h
  src/services/traceinversioninputs.h
  src/services/traceinversionresult.h
)
target_include_directories(paleo_services_seismic_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_seismic_obj PUBLIC
    paleo_services_toolresults
    paleo_services_capability
    paleo_services_stratigraphy_obj
    paleo_services_core
    paleo_io
    paleo_store
    paleo_domain
    paleo_seismic_sbm_facade
    paleo_algorithms
    Qt6::Core
)

target_link_libraries(paleo_services INTERFACE paleo_services_seismic)

# ==== merged from cmake/extra-p2-seismic-cache.cmake ====
# P2（2026-11-19）— SEG-Y 索引可信恢复与时间切片缓存一致性。
# 索引侧（SegyIndexAudit/验证器）随 extra-io-perf 的 segyindexstore 同库
# 登记于 extra-io-perf.cmake；本 fragment 只挂时间切片 writer/摘要的
# io 层回归（真实 GDAL，无mock）。服务层缓存对协议回归在既有的
# tst_seismicattrscan（paleo-tests.cmake）内扩展。

add_paleo_test(tst_p2_seismic_cache LIBS paleo_io)

# ==== merged from cmake/extra-seismic.cmake ====
# wave/seismic-engine-deep — 地震引擎深化的新测试挂载点
# （源文件仍挂根 CMakeLists 模块表；新 vendor 源/测试集中此处，并行分支零冲突）

# goal/perf-maintenance-20261027 链接收窄：engine/transcode 直接 include 面为
# sbm+domain/seismic+services，perf 仅 sbm——伞式 paleo_core 会把 ui/workflow/
# linkage/qgis/app/saribbon 全拖进 relink 闭包，按真实依赖改最小集（同 devex T1 口径）。
# tst_sectionaxis 已并入 #980 第十六批 tst_surface_algorithms_batch，保留 ctest 逻辑名不变。
# #980 第四十三批：6 个 seismic engine/index/transcode/attribute/cluster
# services QTest 共享一个 runner；ctest 名称、逐项进程、输出文件、沙箱与 label
# 不变，只是不再重复链接 6 份 paleo_services 静态闭包。合并资格：测试类名唯一；
# helper 均在 anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/
# applicationFilePath 夹具依赖、perf/RUN_SERIAL 属性或自定义 main。
# tst_horizontracksvc 因同一源另编 perf lane 保持独立，不纳入本批。
add_paleo_test_batch(tst_seismic_services_batch
 MODULE services
 LIBS paleo_services
 TESTS
 tst_seismic_engine
 tst_seismic_index
 tst_seismic_transcode
 tst_seismicattrscan
 tst_seismicattrsvc
 tst_seismichorizoncluster
 SOURCES
 tests/services/tst_seismic_engine.cpp
 tests/services/tst_seismic_index.cpp
 tests/services/tst_seismic_transcode.cpp
 tests/services/tst_seismicattrscan.cpp
 tests/services/tst_seismicattrsvc.cpp
 tests/services/tst_seismichorizoncluster.cpp)
target_compile_definitions(tst_seismic_services_batch PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area"
  SEGY_TESTDATA_DIR="${CMAKE_SOURCE_DIR}/testdata")

# 主线7 性能闸门：make_segy_fixture.py --mb 合成 ≥200MB 生产形状体（一次性
# 生成缓存在构建目录，不入库）；QuickOpen/首剖面/时间片/任意剖面延迟预算。
add_paleo_test(tst_seismic_perf LIBS paleo_sbm)
# RUN_SERIAL：切片/索引墙钟基线在并行负载下偶发超限（tst_perf 先例）。
set_tests_properties(tst_seismic_perf PROPERTIES RUN_SERIAL TRUE)
# 沿用源码闸门的解释器。Windows 的 OSGeo4W bin/python3.exe 单独启动找不到标准库。
target_compile_definitions(tst_seismic_perf PRIVATE
  PALEO_SEGY_FIXTURE_TOOL="${CMAKE_SOURCE_DIR}/tools/make_segy_fixture.py"
  PALEO_SEISMIC_PERF_DIR="${CMAKE_CURRENT_BINARY_DIR}/seismic_perf"
  PALEO_PYTHON3="${PALEO_PYTHON3}")

# P5 Phase 0 基线实测：索引冷/热、切片冷/热、双通道转码、体素、离屏 3D
# 帧率、峰值 RSS（输出 = docs/seismic/BASELINE.md 数据源；共享夹具目录）。
# C3 第一撮：下列纯地震 UI 测例改链 paleo_ui_seismic（勿回退伞式 paleo_ui）。
add_paleo_test(tst_seismic_baseline LIBS paleo_ui_seismic)
# RUN_SERIAL：BASELINE 墙钟量测在并行负载下失真（tst_perf 先例）。
set_tests_properties(tst_seismic_baseline PROPERTIES RUN_SERIAL TRUE)
target_compile_definitions(tst_seismic_baseline PRIVATE
  PALEO_SEGY_FIXTURE_TOOL="${CMAKE_SOURCE_DIR}/tools/make_segy_fixture.py"
  PALEO_SEISMIC_PERF_DIR="${CMAKE_CURRENT_BINARY_DIR}/seismic_perf"
  PALEO_PYTHON3="${PALEO_PYTHON3}")

# P5 Phase 1 转码链路 tst_seismic_transcode 已并入本文件 #980 第四十三批 runner。

# P5 Phase 2 剖面 2D：三模/阈值极性/AGC/曲线/双刻度/纹理缓存/LOD 预算/
# 8 档色标/导出/卷帘/道头卡/书签/复制/原因态
# C3 第二撮：Theme 经 paleo_ui_seismic → paleo_ui_theme PUBLIC；剖面 UI 均在子库
add_paleo_test(tst_seismic_sectionui LIBS paleo_ui_seismic)

# C2a：上列 seismic3d 源已迁入 paleo_ui_seismic（cmake/extra-ui-seismic.cmake）。

# P5 Phase 3 三维：colormap/堆叠体渲染/拖面联动/井位/多体/相机书签/回退/fps
# paleo_ui_link_reason: 依赖 ui/datapreview/timeslicereadcontrols（仍在裸 paleo_ui）
add_paleo_test(tst_seismic_3dui LIBS paleo_domain paleo_sbm paleo_services_runtime paleo_services_seismic paleo_ui_preview paleo_ui_seismic)

# wave/seismic-3d-viz：传递函数实时性/任意斜剖面栅栏/层位面井轨迹/动画扫掠
add_paleo_test(tst_seismic_3dviz LIBS paleo_ui_seismic)
target_compile_definitions(tst_seismic_3dviz PRIVATE
  SEGY_FIXTURE_PATH="${CMAKE_SOURCE_DIR}/testdata/project_area/mini_seismic.sgy"
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")

# goal/highdpi-20261007：高 DPI 验收（QT_SCALE_FACTOR=2 子进程重入 + FBO 直渲
# + 拾取 dpr 无关对拍；DESIGN.md「High DPI」）
add_paleo_test(tst_seismic_highdpi LIBS paleo_ui_seismic)
target_compile_definitions(tst_seismic_highdpi PRIVATE
  SEGY_FIXTURE_PATH="${CMAKE_SOURCE_DIR}/testdata/project_area/mini_seismic.sgy")

# C2a：seismicpickpanel → paleo_ui_seismic

# P5 Phase 4 解释：追踪/网格化/会话/资产登记全链路/undo/CSV
add_paleo_test(tst_seismic_interpret LIBS paleo_ui_seismic)

# P5 Phase 5 井震：合成记录/任意线缓存/井轨迹/多井开关/任意线提取
add_paleo_test(tst_seismic_welltie LIBS paleo_ui_seismic)

# P5 Phase 6 性能与可靠性：时延/帧率预算入基线、错误分类、内存评估、
# 并发闸 ≤4、取消无悬挂、自动保存点
add_paleo_test(tst_seismic_budgets LIBS paleo_ui_seismic)
# RUN_SERIAL：时延/帧率墙钟预算在 -j8 并行负载下偶发超限（tst_perf 先例：
# 计时抖动关回串行基线）。
set_tests_properties(tst_seismic_budgets PROPERTIES RUN_SERIAL TRUE)
target_compile_definitions(tst_seismic_budgets PRIVATE
  PALEO_SEGY_FIXTURE_TOOL="${CMAKE_SOURCE_DIR}/tools/make_segy_fixture.py"
  PALEO_SEISMIC_PERF_DIR="${CMAKE_CURRENT_BINARY_DIR}/seismic_perf"
  PALEO_PYTHON3="${PALEO_PYTHON3}")

# goal/seismic-attributes — 属性任务编排 tst_seismicattrsvc 已并入本文件
# #980 第四十三批 runner；核函数数值面在 tst_seismicattr。

# goal/seismic-attributes — 属性面板 UI 面（C3：直接链 paleo_ui_seismic）
add_paleo_test(tst_seismicattrui LIBS paleo_ui_seismic)

# goal/seismic-attributes — 性能面：合成体比率门（属性 ≤6× 切片提取基线，
# 机器无关）+ PALEO_REAL_PROJECT_AREA 门控真机实测（BASELINE 行誊档案）
add_paleo_test(tst_seismicattrperf LIBS paleo_services)

# goal/horizon-autotrack — 层位自动追踪核（纯数值：互相关主干+相干门+
# 多种子合并+3D 前沿扫掠+协作取消）；数值面测试在 tst_horizontrack
target_sources(paleo_algorithms_obj PRIVATE src/algorithms/horizontrack.cpp)
# tst_horizontrack 已并入 paleo-tests.cmake 的 #980 第四十六批 runner。
# #146/#147：剖面列↔线号、样点↔TWT 唯一换算（header-only domain/seismic/sectionaxis.h）

# goal/horizon-autotrack — 追踪性能面：比率门（≤8× 切片提取基线）+
# 966MB 生产形状（411×641×901@2ms）逐道追踪速率实测（BASELINE 行誊
# docs/progress/horizon-autotrack.md；夹具一次性生成缓存在构建目录）
add_paleo_test(tst_horizontrackperf LIBS paleo_services)
target_compile_definitions(tst_horizontrackperf PRIVATE
  PALEO_SEGY_FIXTURE_TOOL="${CMAKE_SOURCE_DIR}/tools/make_segy_fixture.py"
  PALEO_SEISMIC_PERF_DIR="${CMAKE_CURRENT_BINARY_DIR}/seismic_perf"
  PALEO_PYTHON3="${PALEO_PYTHON3}")

# goal/horizon-3d — 体传播服务面：单种子全覆盖/取消无半成品/顶替静默/
# 空态报因/DERIVED 锚源登记/直接成格留洞/RSS 比率门/传播比率门
# （数值核滑窗/倾角引导面在 tst_horizontrack）
add_paleo_test(tst_horizontracksvc LIBS paleo_services)
# #136：传播墙钟比率门（propagationCostRatioGate）拆到 perf 车道——同一源文件
# 以 PALEO_HZ3D_PERF_LANE 另编一份、仅跑该用例；功能断言（含 RSS 比率门）
# 留在上面的功能门项里。perf 标签 + RUN_SERIAL 由顶层 _paleo_perf_tests 统一挂。
add_executable(tst_horizontracksvc_perf tests/tst_horizontracksvc.cpp)
paleo_test_link_sandbox(tst_horizontracksvc_perf)
target_link_libraries(tst_horizontracksvc_perf PRIVATE paleo_services Qt6::Test)
target_compile_definitions(tst_horizontracksvc_perf PRIVATE
  FIXTURE_GPKG="${FIXTURE_GPKG}" PALEO_HZ3D_PERF_LANE=1)
add_test(NAME tst_horizontracksvc_perf COMMAND tst_horizontracksvc_perf
         propagationCostRatioGate
         -o "${PALEO_QTEST_FIRST_RUN_DIR}/tst_horizontracksvc_perf.txt,txt")
paleo_test_sandbox(tst_horizontracksvc_perf)
set_tests_properties(tst_horizontracksvc_perf PROPERTIES LABELS services)

# ==== merged from cmake/extra-seismic-inversion.cmake ====
# goal/seismic-inversion — 确定性叠后反演：子波库/低频模型/带限/稀疏脉冲/编排。
# 源文件与测试集中在此。根 CMakeLists 的模块源列表不改；清单只加本文件。
# inversion 与 dsp 是既有 algorithms 模块下的子目录，不走 scripts/new_module.sh。

# 六个 inversion 数值核测试已并入 #980 第十四批 tst_inversion_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algorithms_obj PRIVATE
  src/algorithms/dsp/fft.cpp
  src/algorithms/inversion/wavelet.cpp
  src/algorithms/inversion/lowfreq.cpp
  src/algorithms/inversion/bandlimit.cpp
  src/algorithms/inversion/sparse.cpp
  src/algorithms/inversion/volume.cpp)





# #125：反演/子波井输入的逐井时深口径（header-only 助手 workflow/wellimpedancetwt.h）。
# P3h：ops 源已迁 paleo_workflow_ops
# 三段式编排 + DERIVED 登记 + 并行确定性。串行防抖动（perf 类同款口径）。
add_paleo_test(tst_inversion_workflow LIBS paleo_workflow)
set_tests_properties(tst_inversion_workflow PROPERTIES RUN_SERIAL TRUE)

# C2a：inversionpanel → paleo_ui_seismic

# 面板是薄表单（信号/回填/诚实文案），offscreen 可测。
add_paleo_test(tst_inversion_panel LIBS paleo_ui_seismic)

# 性能门：263k 级合成体全量反演墙钟 + 道并行加速比（RUN_SERIAL 防抖动）。
add_paleo_test(tst_inversion_perf LIBS paleo_workflow)
set_tests_properties(tst_inversion_perf PROPERTIES RUN_SERIAL TRUE)

# 真工区实测：env 门控（PALEO_REAL_PROJECT_AREA / PALEO_SEISMIC_REAL_SGY），
# 只读契约，墙钟记账不设硬门。
add_paleo_test(tst_inversion_realarea LIBS paleo_workflow)

# ==== merged from cmake/extra-sf-kriging.cmake ====
# goal/sf-kriging — 方向41：克里金接入 singlefactor 本地方向插值面
# + 外委格式（SFPKG / XML / XLSX）批量读取 + 制图策略参数包词表。
# 源文件与测试集中在此（根 CMakeLists 的模块源列表不改，并行分支零冲突）。
# 数值核复用 algorithms/geostat（方向18 的变差函数与加边 LU 克里金求解器）；
# 这里只加「同一插值面出真克里金」的接入层、io 读取面与 domain 词表。

# tst_singlefactor_strategy 已并入 #980 第十三批 tst_domain_batch，保留 ctest 逻辑名不变。
# tst_singlefactor_kriging 已并入 #980 第十九批 tst_wellsiting_algorithms_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algorithms_obj PRIVATE
  src/algorithms/singlefactor/krigingsurface.cpp)

# #1027：ZIP/SFPKG/外委工作簿都是纯格式字节读写，编入可独立链接的
# paleo_io_parse；zlib 链接与 PALEO_HAVE_ZLIB 编译定义随 ziparchive 收进该子库
# （cmake/paleo-modules-data.cmake）。
target_sources(paleo_io_parse_obj PRIVATE
  src/io/ziparchive.h
  src/io/ziparchive.cpp
  src/io/sfpkg_internal.h
  src/io/sfpkgreader.h
  src/io/sfpkgreader.cpp
  src/io/outsourceworkbook.h
  src/io/outsourceworkbook.cpp)

# tst_singlefactor_variogram_barrier 已并入 #980 第三批 tst_wellsiting_algorithms_batch（cmake/paleo-tests.cmake），ctest 逻辑名不变。
add_paleo_test(tst_io_sfpkg LIBS paleo_io_parse)
add_paleo_test(tst_io_outsource LIBS paleo_io_parse)

target_sources(paleo_domain_obj PRIVATE
  src/domain/singlefactorstrategy.cpp)

# ==== merged from cmake/extra-sf-completion.cmake ====
# goal/sf-completion — 方向67：单因素域补完（协克里金 / 隔断感知变差函数 /
# SFPKG 写出 / 外委统计与因素候选 / 策略包 UI 接线）。
# 源文件与测试集中在此（根 CMakeLists 的模块源列表不改，并行分支零冲突）。

# tst_io_sfpkg_write 已并入 #980 第二十一批 tst_io_parse_format_batch，保留 ctest 逻辑名不变。
target_sources(paleo_algorithms_obj PRIVATE
  src/algorithms/geostat/cokriging.cpp)

# tst_geostat_cokriging / tst_geostat_variogram_barrier 已并入 #980 第六批
# tst_geostat_algorithms_batch（cmake/paleo-tests.cmake），ctest 逻辑名不变。

# #1027：SFPKG 写出与外委统计读取同为纯格式字节读写，归入 paleo_io_parse。
target_sources(paleo_io_parse_obj PRIVATE
  src/io/sfpkgwriter.h
  src/io/sfpkgwriter.cpp)
add_paleo_test(tst_io_outsource_stats LIBS paleo_io_parse)

# ==== merged from cmake/extra-sf-deep.cmake ====
# goal/singlefactor-deep — 单因素纵深（P1：约束语义统一 + QGIS 绘编一致 + CRS 契约）。
# 源文件与测试集中在此（根 CMakeLists 的模块源列表不改，并行分支零冲突）。
#
# P1-A：domain/constraintsemantics —— 约束语义解析 + 方法能力判定的唯一事实源。
#   算法侧 constraintparse.cpp、工作流约束使用计划、UI 计数同调此处；
#   引擎回执（QC constraint_receipts）独立产出，测试断言计划 == 回执。

# tst_singlefactor_constraintuse 已并入 #980 第十三批 tst_domain_batch，保留 ctest 逻辑名不变。
target_sources(paleo_domain_obj PRIVATE
  src/domain/constraintsemantics.cpp)

# H1：语义/能力判定用例（纯 domain，无 QGIS）。

# 约束使用计划（UI/工作流口径；QgsGeometry 拆部件后调 domain 判定）。
# P3f：mapping 编排已迁 paleo_workflow_mapping
# H1（引擎侧）：真实 Processing 引擎回执 == 统一计划。
add_paleo_test(tst_singlefactor_constraintreceipts LIBS paleo_workflow paleo_algorithms paleo_ui_deps)

# P1-C：约束库 CRS 契约（画布 → 本地工程网格显式变换；无 SRS 库层补 CRS）。
target_sources(paleo_qgis_map_obj PRIVATE
  src/qgis/constraintcrs.cpp)
add_paleo_test(tst_singlefactor_constraintcrs LIBS paleo_qgis_edit paleo_qgis_map paleo_store paleo_ui_mapping paleo_workflow_mapping)

# P2：网格化引擎（距离变换 / 最小曲率）按统一语义读完全阻断打断线并出回执。
target_sources(paleo_algorithms_obj PRIVATE
  )

# ==== merged from cmake/extra-l2-agent-seismic-display-atoms.cmake ====
# 并行方向挂点：codex/paleo-l2-agent-seismic-display-atoms-20261130（L2 原生地震剖面导航与显示原子）
# 七个工具：paleo.seismic_view_list / paleo.seismic_view_get（恒 Read）与
# paleo.seismic_view_select_slice / paleo.seismic_view_set_render / paleo.seismic_view_set_gain /
# paleo.seismic_view_set_viewport / paleo.seismic_view_clear_overrides（Read|Presentation，
# contract paleo.seismic-display.v1）。
# 专属实现文件与测试都在本文件登记；共享注册缝只有根 manifest 一行与本文件内的
# target_sources 追加（约定见 CMakeLists.txt「并行开发挂点」）。
#
# 目标归属：
#   · ai/chat/seismicdisplaytools — 七工具描述、嵌套 schema、严格参数校验、精确名称集合；
#   · workflow/agentseismicdisplay — 单在途 select + 迟到回执按代次丢弃的编排；
#   · workflow/aichattoolrunner_seismicdisplay — runner 精确名分支（效果门复核 + 委托）；
#   · ui/seismicsection/seismicsectioncanvas_agent — 画布 typed 批量应用（一次 patch 恰一次重建）；
#   · ui/seismicsection/seismicsectiondock_agentdisplay — 主剖面 Agent 显示层（字段归属/
#     基线、控件同步、typed 取片导航；与 dock 主体 TU 的耦合只有头里声明的八个一行钩子）；
#   · ui/agentseismicdisplayadapter — Access 实现（视图表、临时句柄、state_token、JSON 边界）；
#   · ui/paleomainwindow_agent_seismicdisplay — 主窗侧适配器工厂；
#   · app/agentseismicdisplaywiring — 产品装配。
target_sources(paleo_ai_obj PRIVATE
  src/ai/chat/seismicdisplaytools.cpp)
# P3d：seismic workflow 源已迁 paleo_workflow_seismic
# C2a：seismicsection*agent* → paleo_ui_seismic；adapter/主窗粘合留 paleo_ui
# P2f：seismic UI 残留已迁 paleo_ui_seismic
target_sources(paleo_app_obj PRIVATE
  src/app/agentseismicdisplaywiring.cpp)

# 合同层（纯值 + Fake Access + 真实 runner 分派：工具表/schema/严格校验/精确分派/
# 单在途 select 与回调代次；不碰任何 QWidget）。
add_paleo_test(tst_l2_seismic_display_contract LIBS paleo_workflow paleo_ai paleo_store)
# 真实主剖面：真实 SEG-Y（非连续 IL/XL、非零首样、零道、NaN）+ 真实 SeismicTaskService +
# SeismicSectionDockWidget + 生产适配器与编排（apply/回读、一次 patch 一次重建、
# state_stale、用户接管、清除、视窗换算、线号取片、预算限额）。
# paleo_ui_link_reason: 依赖 ui/agentseismicdisplayadapter（adapter/主窗粘合仍在裸 paleo_ui）
add_paleo_test(tst_l2_seismic_display_native LIBS paleo_workflow paleo_ai paleo_domain paleo_services_runtime paleo_services_seismic paleo_ui_seismic paleo_workflow_seismic)
# 生命周期：关闭重开/换体/适配器销毁/阻塞原因与取消收口。
# paleo_ui_link_reason: 依赖 agentseismicdisplayadapter + workspacedockdocuments（裸 paleo_ui）
add_paleo_test(tst_l2_seismic_display_lifecycle LIBS paleo_workflow paleo_ai paleo_domain paleo_services_runtime paleo_services_seismic paleo_ui_common paleo_ui_seismic paleo_workflow_seismic)
# 真实 Pi 进程完整回合：随构建交付的锁定 Pi/Node 运行时 + 回环受控模型端点 →
# 生产工具列表/Controller/Runner/Host → 真实地震主剖面。
# paleo_ui_link_reason: Pi 回合依赖 paleo_app/qgis + agentseismicdisplayadapter（裸 paleo_ui）
add_paleo_test(tst_l2_seismic_display_pi LIBS paleo_app paleo_workflow paleo_qgis paleo_ai paleo_domain paleo_io paleo_linkage paleo_qgis_map paleo_services_piagent paleo_services_preview paleo_services_runtime paleo_services_seismic paleo_store paleo_ui_ai paleo_ui_preview paleo_ui_seismic paleo_ui_wellcomposite paleo_workflow_aichat paleo_workflow_capability paleo_workflow_project paleo_workflow_seismic)
target_compile_definitions(tst_l2_seismic_display_pi PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_l2_seismic_display_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()

# ==== merged from cmake/extra-m5-agent-seismic3d-display-atoms.cmake ====
# M5：已加载三维地震场景显示与缓存平面检查原子
# 八个精确工具：paleo.seismic3d_view_list / view_get / view_inspect（Read）与
# view_set_camera / view_set_render / view_set_transfer / view_set_overlays /
# view_clear_overrides（Read|Presentation），contract paleo.seismic3d-display.v1。
# 专属源文件与测试在此登记；共享接缝仅根 manifest 一行及既有 Runner/主窗装配。
# P4b：runtime 源已迁 paleo_services_runtime
target_sources(paleo_ai_obj PRIVATE
  src/ai/chat/seismic3ddisplaytools.cpp)
# P3d：seismic workflow 源已迁 paleo_workflow_seismic
# C2a：seismic3d*agent* → paleo_ui_seismic；adapter/主窗粘合留 paleo_ui
# P2f：seismic UI 残留已迁 paleo_ui_seismic
target_sources(paleo_app_obj PRIVATE
  src/app/agentseismic3ddisplaywiring.cpp)

add_paleo_test(tst_m5_seismic3d_contract LIBS paleo_workflow paleo_ai paleo_services)
# paleo_ui_link_reason: 依赖 ui/agentseismic3ddisplayadapter（adapter 仍在裸 paleo_ui）
add_paleo_test(tst_m5_seismic3d_native LIBS paleo_domain paleo_services_runtime paleo_services_seismic paleo_ui_common paleo_ui_seismic paleo_workflow paleo_services)
# paleo_ui_link_reason: 依赖 ui/agentseismic3ddisplayadapter（adapter 仍在裸 paleo_ui）
add_paleo_test(tst_m5_seismic3d_render LIBS paleo_domain paleo_services_runtime paleo_services_seismic paleo_ui_seismic paleo_workflow paleo_services)
target_compile_definitions(tst_m5_seismic3d_render PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
# paleo_ui_link_reason: Pi 回合依赖 paleo_app/qgis + agentseismic3ddisplayadapter（裸 paleo_ui）
add_paleo_test(tst_m5_seismic3d_pi LIBS paleo_app paleo_workflow paleo_qgis paleo_ai paleo_domain paleo_io paleo_linkage paleo_qgis_map paleo_services_piagent paleo_services_preview paleo_services_runtime paleo_services_seismic paleo_store paleo_ui_ai paleo_ui_preview paleo_ui_seismic paleo_ui_wellcomposite paleo_workflow_aichat paleo_workflow_capability paleo_workflow_project)
target_compile_definitions(tst_m5_seismic3d_pi PRIVATE
  PROJECT_FIXTURE_DIR="${CMAKE_SOURCE_DIR}/testdata/project_area")
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  set_property(TEST tst_m5_seismic3d_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()

# ==== merged from cmake/extra-seismic-section-objects.cmake ====
# 地震剖面数据对象（domain/metadata/workflow/qgis/ui_seismic/ui/app + 4 tests）
target_sources(paleo_domain_obj PRIVATE
  src/domain/seismic/seismicsectionexport.h
  src/domain/seismic/seismicsectionexport.cpp
  src/domain/seismic/seismicsectionintersection.cpp
  src/domain/seismic/seismicsectionobject.cpp
)

target_sources(paleo_store_obj PRIVATE
  src/metadata/seismicsectionobjectstore.cpp
)

target_sources(paleo_workflow_seismic_obj PRIVATE
  src/workflow/seismicsectionobjectcontroller.h
  src/workflow/seismicsectionobjectcontroller.cpp
)

target_sources(paleo_qgis_map_obj PRIVATE
  src/qgis/seismicsectiongispublisher.h
  src/qgis/seismicsectiongispublisher.cpp
  src/qgis/seismicsectionmapoverlay.h
  src/qgis/seismicsectionmapoverlay.cpp
)

target_sources(paleo_ui_seismic_obj PRIVATE
  src/ui/seismicsection/seismicsectionobjectdialogs.h
  src/ui/seismicsection/seismicsectionobjectdialogs.cpp
  src/ui/seismicsection/seismicsectionobjectdockwiring.h
  src/ui/seismicsection/seismicsectionobjectdockwiring.cpp
  src/ui/seismicsection/seismicsectioninspectorwidget.h
  src/ui/seismicsection/seismicsectioninspectorwidget.cpp
  src/ui/seismicsection/seismicsectionobjectpanel.h
  src/ui/seismicsection/seismicsectionobjectpanel.cpp
  src/ui/seismicsection/seismicsectionoutlinecontroller.h
  src/ui/seismicsection/seismicsectionoutlinecontroller.cpp
  src/ui/seismicsection/seismicsectionpresentationexport.h
  src/ui/seismicsection/seismicsectionpresentationexport.cpp
  src/ui/seismicsection/seismicsectionview.h
  src/ui/seismicsection/seismicsectionview.cpp
)

add_paleo_test(tst_seismicsectionobject
  LIBS paleo_domain
  MODULE domain
)

add_paleo_test(tst_seismicsectionobjectstore
  LIBS paleo_store paleo_domain
  MODULE metadata
)

add_paleo_test(tst_seismicsectionobjectcontroller
  LIBS paleo_workflow_seismic paleo_store paleo_domain
  MODULE workflow
)

add_paleo_test(tst_seismicsectionobjectui
  LIBS paleo_ui_seismic paleo_qgis_map paleo_workflow_seismic paleo_store paleo_domain
  MODULE ui_seismic
)

