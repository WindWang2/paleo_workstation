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
  LIBS paleo_services Paleo::paleo_data_service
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
add_paleo_test(tst_seismic_3dui LIBS paleo_ui)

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
