# cmake/paleo-test-infra.cmake — 测试基础设施：沙箱、add_paleo_test、层边界护栏/自检测试
# 由根 CMakeLists.txt 按顺序 include()（纯结构拆分，语义与拆分前逐行一致）。
# 注意：include() 不开新作用域，CMAKE_SOURCE_DIR 仍是仓库根。
# 文件名刻意不用 extra- 前缀——extra-*.cmake 受 _paleo_extra_manifest 防漏对账。


# ---- 测试环境沙箱（devex T2 竞态根治，单点定义）----
# 每测试独立 XDG/HOME 目录：QSettings NativeFormat 在 Linux 走 XDG_CONFIG_HOME，
# tst_panels/tst_webviewpanel 等不再互踩真实 ~/.config/paleo（tst_ui/tst_procdialog
# 曾靠 .cpp 里 setPath 自救，现收归测试布线，零 .cpp 改动）。
# Windows（方向 81）：NativeFormat 走注册表不受 env 控制——每个测试可执行文件
# 链入 tests/support/paleo_test_registry_sandbox.cpp（OBJECT 库，静态初始化期
# 把本进程 HKCU 重映射到 ctest-home/<test>/registry.hiv 私有 hive），由
# PALEO_TEST_REGISTRY_HIVE 指路；tst_test_sandbox 钉契约。决策记录见
# docs/ledger-archive/goal-loop-env-debt2.md「QSettings 三选一」。CI windows leg 的
# 串行 ctest 本方向不改。
if(WIN32)
  add_library(paleo_test_registry_sandbox OBJECT tests/support/paleo_test_registry_sandbox.cpp)
endif()
# 测试专用微型 .onnx protobuf 夹具生成器（纯 Qt6::Core，不进生产 paleo_ai_onnx）。
add_library(paleo_onnx_fixture STATIC tests/support/onnxfixture.cpp)
target_link_libraries(paleo_onnx_fixture PUBLIC Qt6::Core)
target_include_directories(paleo_onnx_fixture PUBLIC ${CMAKE_SOURCE_DIR}/tests)
# 测试可执行文件链入 Windows 注册表沙箱 hook（非 Windows 为空操作）。OBJECT
# 直链进 exe（不是静态库）——静态初始化对象必定被链接、先于 main 运行。
function(paleo_test_link_sandbox target)
  if(WIN32)
    target_sources(${target} PRIVATE $<TARGET_OBJECTS:paleo_test_registry_sandbox>)
  endif()
endfunction()
# 注意 set_tests_properties 的 ENVIRONMENT 是整体覆盖非追加：外部对本函数
# 注入环境做扩展，非路径变量用 set_property(TEST ... APPEND PROPERTY ...)；
# LD_LIBRARY_PATH 等路径变量必须走 ENVIRONMENT_MODIFICATION 的
# path_list_prepend（APPEND 一条整体赋值仍会替换外部注入值，见下方
# tst_onnx 的修复注记）。
# 方向81：PALEO_PYTHON 在 ctest 下可达。configure 时 env PALEO_PYTHON（paleo-dev.ps1
# localdeps 路线指向 deps 根 python.exe）作缺省进 cache；非空即注入每个测试的
# ENVIRONMENT，并把期望路径编进 tst_pythonrepl/tst_scriptrunner 断言——
# 裸 ctest / IDE 跑测试不再依赖调用者 shell 的 PATH（Windows 上 PATH 首个
# python 常是 WindowsApps 商店桩）。留空 = 保持 PATH 发现（Linux/CI 缺省）。
# #398：env→cache 播种要 FORCE——裸 CACHE set 在条目已存在（含 -D 建的
# UNINITIALIZED 档）后静默失效，PALEO_PYTHON 再也进不了测试环境。与
# QGIS_PREFIX/QSCINTILLA_PREFIX 的播种模式同构。
if(NOT PALEO_TEST_PYTHON AND DEFINED ENV{PALEO_PYTHON})
  set(PALEO_TEST_PYTHON "$ENV{PALEO_PYTHON}" CACHE FILEPATH
    "Python interpreter injected as PALEO_PYTHON into every ctest (empty = PATH discovery)" FORCE)
else()
  set(PALEO_TEST_PYTHON "${PALEO_TEST_PYTHON}" CACHE FILEPATH
    "Python interpreter injected as PALEO_PYTHON into every ctest (empty = PATH discovery)")
endif()
set(PALEO_TEST_PYTHON_NORM "")
if(PALEO_TEST_PYTHON)
  file(TO_CMAKE_PATH "${PALEO_TEST_PYTHON}" PALEO_TEST_PYTHON_NORM)
endif()

function(paleo_test_sandbox name)
  set(_home ${CMAKE_BINARY_DIR}/ctest-home/${name})
  file(MAKE_DIRECTORY "${_home}/config" "${_home}/data" "${_home}/cache" "${_home}/tmp")
  set(_env "QT_QPA_PLATFORM=offscreen;PALEO_WELL_FACIES_NO_KEYCHAIN=1;XDG_CONFIG_HOME=${_home}/config;XDG_DATA_HOME=${_home}/data;XDG_CACHE_HOME=${_home}/cache;HOME=${_home};TMPDIR=${_home}/tmp")
  if(NOT WIN32)
    # Windows 不把 TEMP/TMP 改到构建目录：<build>/ctest-home/<test>/tmp 比系统
    # Temp 深 ~40 字符，导入类测试的托管路径（raw/<uuid>/<uuid>/文件）逼近
    # MAX_PATH=260（tst_import 只在 ctest 下红、直跑绿）；QTemporaryDir 本身
    # 已按用例隔离，Windows 上 XDG 沙箱也不生效（QSettings 走注册表）。
    string(APPEND _env ";TEMP=${_home}/tmp;TMP=${_home}/tmp")
  else()
    # SBM on Windows defaults to LOCALAPPDATA and ignores XDG_CACHE_HOME.
    string(APPEND _env ";SEISMIC_INDEX_CACHE_DIR=${_home}/cache/segy-index")
    # 私有注册表 hive（见上方 paleo_test_link_sandbox）：每次运行先删再挂载。
    string(APPEND _env ";PALEO_TEST_REGISTRY_HIVE=${_home}/registry.hiv")
    # #872：QgsApplication::init() 在 Windows 上经 Known Folders 解析用户
    # 配置（读 HKCU，而 HKCU 已被注册表沙箱重映射）。显式配置目录让 init
    # 不再走 Known Folders。#930 后的分步痕迹（run 43207555877）显示
    # init()/createDatabase() 均已完成，「Probe first C++ test」的挂点在
    # initQgis() 内部，仍在定位。Linux 仍用上方 XDG/HOME，不改路径以免
    # 扰动已绿车道。
    file(MAKE_DIRECTORY "${_home}/qgis-config")
    string(APPEND _env ";QGIS_CUSTOM_CONFIG_PATH=${_home}/qgis-config")
  endif()
  set_tests_properties(${name} PROPERTIES ENVIRONMENT "${_env}")
  if(QGIS_PREFIX)
    # vendor 构建下测试资源/provider 也走构建所链的 prefix（与二进制
    # RUNPATH 一致），不借系统 /usr 栈——裸 ctest 即全 vendored。
    set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT
      "QGIS_PREFIX_PATH=${PALEO_QGIS_RUNTIME_PREFIX}")
  endif()
  if(PALEO_TEST_PYTHON_NORM)
    set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT
      "PALEO_PYTHON=${PALEO_TEST_PYTHON_NORM}")
  endif()
  # review-fix-ci：sanitizer 选项只给「缺省值」，用 ENVIRONMENT_MODIFICATION
  # string_prepend 拼在继承值之前——sanitizer 选项串后出现者胜，CI 工作流级
  # ASAN_OPTIONS=detect_leaks=1 / LSAN_OPTIONS=suppressions=… 不再被逐测试
  # ENVIRONMENT 整串覆盖（旧写法让 PW-030 的 LSAN 实际全程关闭）。本机未导出
  # 时缺省仍 detect_leaks=0（与旧行为一致）。不再写 LSAN_OPTIONS。
  if(PALEO_ENABLE_ASAN)
    set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT_MODIFICATION
      "ASAN_OPTIONS=string_prepend:detect_leaks=0:abort_on_error=1:print_summary=1:")
  endif()
  if(PALEO_ENABLE_UBSAN)
    set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT_MODIFICATION
      "UBSAN_OPTIONS=string_prepend:print_stacktrace=1:halt_on_error=1:")
  endif()
  set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT
    "QTEST_FUNCTION_TIMEOUT=900000")
  if(DEFINED PALEO_RUNTIME_BIN_DIR)
    if(WIN32)
      set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT_MODIFICATION
        "PATH=path_list_prepend:${PALEO_RUNTIME_BIN_DIR}")
    else()
      set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT_MODIFICATION
        "LD_LIBRARY_PATH=path_list_prepend:${PALEO_RUNTIME_BIN_DIR}")
    endif()
  endif()
  if(DEFINED PALEO_PLUGIN_OUTPUT_DIR)
    set_property(TEST ${name} APPEND PROPERTY ENVIRONMENT
      "PALEO_PLUGIN_DIR=${PALEO_PLUGIN_OUTPUT_DIR}")
  endif()
  # #840：QTEST_FUNCTION_TIMEOUT 只在进程已进入 QtTest 后生效；进程卡在启动前
  # （如 Windows 加载器弹框）时整片吊满 6h job 超时且不点名。给每个测试兜底
  # 进程级 ctest TIMEOUT（默认 300s，R6 用户「一定要控制测试」），超时即 ***Timeout 判红并点名。个别测试的
  # 显式 TIMEOUT（paleo-test-labels.cmake 等，后设）照常覆盖此默认值。
  get_test_property(${name} TIMEOUT _paleo_t)
  if(NOT _paleo_t)
    set_tests_properties(${name} PROPERTIES TIMEOUT ${PALEO_TEST_TIMEOUT})
  endif()
endfunction()

# #840：每测试默认超时（秒），可 -DPALEO_TEST_TIMEOUT=… 覆盖。
# R6（用户 2026-10-31「一定要控制测试」）：1800 → 300；真正慢的测试在
# paleo-test-labels.cmake 里按本机实测单独放宽并写明理由。
set(PALEO_TEST_TIMEOUT 300 CACHE STRING "Default per-test ctest TIMEOUT in seconds (#840, R6)")

set(PALEO_QTEST_FIRST_RUN_DIR "${CMAKE_BINARY_DIR}/Testing/qtest-first-run")
file(MAKE_DIRECTORY "${PALEO_QTEST_FIRST_RUN_DIR}")

# ---- 跨方向契约：add_paleo_test(name LIBS ... [SOURCES ...] [MODULE m]) ----
# 全部调用方均已迁移到显式最小 LIBS（paleo_core 伞回退已退役）；缺 LIBS 立即报错，
# 避免新测试无声回链巨伞。显式 MODULE 决定 ctest LABEL/测试模块 owner；未给
# LABEL 取自被测模块 MODULE（CI -L 分步用，不拆 job；仓库调用均已显式 MODULE）。
# 注册行保持单行；并行合并冲突时保留双方行。
function(add_paleo_test name)
  cmake_parse_arguments(PARSE_ARGV 1 apt "" "MODULE" "LIBS;SOURCES")
  set(_libs ${apt_LIBS})
  if(NOT _libs)
    message(FATAL_ERROR "add_paleo_test(${name}): explicit LIBS required (paleo_core umbrella fallback retired)")
  endif()
  if(NOT apt_SOURCES)
    set(apt_SOURCES tests/${name}.cpp)
  endif()
  add_executable(${name} ${apt_SOURCES})
  paleo_test_link_sandbox(${name})
  target_link_libraries(${name} PRIVATE ${_libs} Qt6::Test)
  target_compile_definitions(${name} PRIVATE FIXTURE_GPKG="${FIXTURE_GPKG}")
  add_test(NAME ${name} COMMAND ${name}
           -o "${PALEO_QTEST_FIRST_RUN_DIR}/${name}.txt,txt")
  paleo_test_sandbox(${name})
  # #980 收口：LABELS 来自被测模块 MODULE（不再依赖 LIBS 顺序/首项推导）。
  set(_label core)
  if(apt_MODULE)
    set(_label "${apt_MODULE}")
  endif()
  set_tests_properties(${name} PROPERTIES LABELS "${_label}")
endfunction()

# ---- 合并 QTest runner（#980）----
# 目的：同一模块内一组小而同质的 QTest 只链接一次生产库闭包；ctest 仍逐项
# 注册，且一个进程一次只执行一个逻辑测试类（不为了省进程在进程内串跑）。
# 适合无跨编译单元符号冲突、无文件作用域状态夹具的测试；加入前必须审计。
function(add_paleo_test_batch batch_name)
  cmake_parse_arguments(PARSE_ARGV 1 batch "" "MODULE" "TESTS;SOURCES;LIBS")
  if(NOT batch_TESTS)
    message(FATAL_ERROR "add_paleo_test_batch(${batch_name}) 缺少 TESTS")
  endif()
  if(NOT batch_MODULE)
    message(FATAL_ERROR "add_paleo_test_batch(${batch_name}) 缺少显式 MODULE")
  endif()
  if(NOT batch_LIBS)
    message(FATAL_ERROR "add_paleo_test_batch(${batch_name}) 缺少 LIBS")
  endif()
  if(NOT batch_SOURCES)
    foreach(_test_name IN LISTS batch_TESTS)
      list(APPEND batch_SOURCES "tests/${_test_name}.cpp")
    endforeach()
  endif()
  list(LENGTH batch_TESTS _test_count)
  list(LENGTH batch_SOURCES _source_count)
  if(NOT _test_count EQUAL _source_count)
    message(FATAL_ERROR "add_paleo_test_batch(${batch_name}) TESTS/SOURCES 数量不一致")
  endif()
  set(_unique_tests ${batch_TESTS})
  list(REMOVE_DUPLICATES _unique_tests)
  list(LENGTH _unique_tests _unique_test_count)
  if(NOT _unique_test_count EQUAL _test_count)
    message(FATAL_ERROR "add_paleo_test_batch(${batch_name}) TESTS 含重复项")
  endif()
  # BATCHED_TEST_NAME 是目录级 SOURCE 属性：同一源若进两个 runner，后写会污染
  # 先写；同一逻辑测试名跨 runner 也会让「第一个参数选测试」失去唯一含义。
  # 在 configure 期全局拒绝，而不是等链接器/ctest 报间接错误。
  get_property(_seen_batch_tests GLOBAL PROPERTY PALEO_QTEST_BATCH_TESTS)
  foreach(_test_name IN LISTS batch_TESTS)
    # 名字会进入 C 字符串编译定义；限制在既有 tst_* 安全字符集，拒绝引号、
    # 空白或反斜杠造成编译参数转义歧义。
    if(NOT _test_name MATCHES "^[A-Za-z0-9_.+-]+$")
      message(FATAL_ERROR "add_paleo_test_batch(${batch_name}) 非法测试名 ${_test_name}")
    endif()
    if(_test_name IN_LIST _seen_batch_tests)
      message(FATAL_ERROR "add_paleo_test_batch(${batch_name}) 测试 ${_test_name} 已在其他 batch 登记")
    endif()
  endforeach()
  set_property(GLOBAL APPEND PROPERTY PALEO_QTEST_BATCH_TESTS ${batch_TESTS})
  get_property(_seen_batch_sources GLOBAL PROPERTY PALEO_QTEST_BATCH_SOURCES)

  set(_batch_sources)
  foreach(_src IN LISTS batch_SOURCES)
    if(IS_ABSOLUTE "${_src}")
      set(_src_abs "${_src}")
    else()
      set(_src_abs "${CMAKE_CURRENT_SOURCE_DIR}/${_src}")
    endif()
    if(NOT EXISTS "${_src_abs}")
      message(FATAL_ERROR "add_paleo_test_batch(${batch_name}) 缺少源文件 ${_src}")
    endif()
    if(_src_abs IN_LIST _seen_batch_sources)
      message(FATAL_ERROR "add_paleo_test_batch(${batch_name}) 源 ${_src} 已在其他 batch 登记")
    endif()
    set_property(GLOBAL APPEND PROPERTY PALEO_QTEST_BATCH_SOURCES "${_src_abs}")
    list(APPEND _seen_batch_sources "${_src_abs}")
    get_filename_component(_test_name "${_src}" NAME_WE)
    list(FIND batch_TESTS "${_test_name}" _test_index)
    if(_test_index EQUAL -1)
      message(FATAL_ERROR "add_paleo_test_batch(${batch_name}) 源 ${_src} 没有对应 TESTS 项 ${_test_name}")
    endif()
    file(READ "${_src_abs}" _src_text)
    if(NOT _src_text MATCHES "PALEO_QTEST_(MAIN|GUILESS_MAIN|APPLESS_MAIN|QGIS_MAIN|QGISPREFIX_MAIN|QGSAPP_MAIN)")
      message(FATAL_ERROR "add_paleo_test_batch(${batch_name}) ${_src} 未使用 PALEO_QTEST_* 宏")
    endif()
    # 同一源在 runner 里只编译一次；按源文件属性注入它代表的 ctest 名称。
    set_property(SOURCE "${_src}" APPEND PROPERTY COMPILE_DEFINITIONS
      "BATCHED_TEST_NAME=\"${_test_name}\"")
    list(APPEND _batch_sources "${_src}")
  endforeach()

  add_executable(${batch_name}
    tests/support/paleo_qtest_batch_runner.cpp
    tests/support/paleo_qtest_batch.cpp
    ${_batch_sources})
  paleo_test_link_sandbox(${batch_name})
  target_compile_definitions(${batch_name} PRIVATE
    PALEO_QTEST_BATCHED=1
    FIXTURE_GPKG="${FIXTURE_GPKG}")
  target_link_libraries(${batch_name} PRIVATE ${batch_LIBS} Qt6::Test)

  foreach(_test_name IN LISTS batch_TESTS)
    add_test(NAME ${_test_name}
             COMMAND ${batch_name} ${_test_name}
             -o "${PALEO_QTEST_FIRST_RUN_DIR}/${_test_name}.txt,txt")
    paleo_test_sandbox(${_test_name})
    set_tests_properties(${_test_name} PROPERTIES LABELS "${batch_MODULE}")
  endforeach()
endfunction()

# ---- W6 层边界护栏（docs/UI_LAYER_PLAN.md）：include 归一化正向/反向扫描 +
# QtWidgets 词表禁令 + 层标记硬检查；词表外置 tools/layering_vocab.json
# （scripts/new_module.sh 同步维护）。baseline 已归零，--strict 是防回升闸门
# （非空即红）；selftest 单独成项——扫描器自身坏掉不能静默变绿。 ----
# E-13（full-audit-20261020）：python3 缺失时 ~36 个源码闸门 ctest 项会静默
# 不注册（ctest 全绿假象）——配置错不能静默变绿，显式 FATAL_ERROR 早失败。
find_program(PALEO_PYTHON3 NAMES python3 python)
if(NOT PALEO_PYTHON3)
  message(FATAL_ERROR "未找到 python3——源码闸门（layering/ui/i18n/file_budget 等）"
          "无法注册；安装 python3 后重新 configure（政策见 BUILDING.md）")
endif()
if(PALEO_PYTHON3)
  add_test(NAME well_facies_input_audit COMMAND ${PALEO_PYTHON3}
           -m unittest discover -s ${CMAKE_SOURCE_DIR}/tests -p test_audit_well_facies_inputs.py)
  add_test(NAME prepare_comp_data COMMAND ${PALEO_PYTHON3}
           -m unittest discover -s ${CMAKE_SOURCE_DIR}/tests -p test_prepare_comp_data.py)
  add_test(NAME atomic_kernel_boundary COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_atomic_kernels.py)
  add_test(NAME layering COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_layering.py)
  add_test(NAME layering_strict COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_layering.py --strict)
  add_test(NAME layering_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_layering.py --selftest)
  # #474：两个 opt-in 闸门档接入 ctest（此前 --symbol-audit 只有 CI lint 跑、
  # --transitive 完全无闸——「有工具未接线」）：
  #   layering_symbol_audit：零基线（任何非视图层 ui 类构造即红）；
  #   layering_transitive：四指标对 tools/transitive-baseline.txt 只缩不涨。
  # heavy_* 两指标仅依赖 repo include 边恒可闸；func/ui 两指标需 QGIS 头目录
  #（探测序 --qgis-include > $QGIS_PREFIX/include/qgis > vendor/superbuild 默认）
  # ——本测试不显式传参：superbuild 本地全闸，CI deb 闭包构建自动降为只闸
  # heavy_*（CI lint 车道显式给 QGIS_PREFIX 全闸，见 .github/workflows/ci.yml）。
  # #533 口径裁决（2026-10-18）：func/ui 两指标的权威闸口在 CI lint 车道
  #（Source gates 步显式给 QGIS_PREFIX）；本 ctest 项**不注入** QGIS_PREFIX，
  # 否则 deb 闭包/OSGeo4W 构建下该指标的红会复制进 linux/windows 两个必过
  # 车道（同一信号 lint 已有，重复红只稀释门禁语义——#497 的教训）。本地
  # 要与 CI 同口径全闸，显式跑：
  #   QGIS_PREFIX=<vendor/superbuild/prefix 或 deb 闭包前缀> \
  #     python tools/check_layering.py --transitive
  # 当前基线口径（tools/transitive-baseline.txt）：func 0 / ui 4 / heavy_edges 45 / heavy_tus 36。
  # 本地复跑无 QGIS 前缀时仅闸 heavy_*；显式传 QGIS_PREFIX 时同口径校验 func/ui。
  # **后续动作**：把本测试改为注入 QGIS_PREFIX 的真同口径（本地/CI 全闸同一指标）。
  add_test(NAME layering_symbol_audit COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_layering.py --symbol-audit)
  add_test(NAME layering_transitive COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_layering.py --transitive)
  # #532：--qgs-audit（PALEO_QGIS_PLAN §2「QGIS 迁移成本只许落在 src/qgis」
  # 在 include 级的唯一机械执行者）接入 ctest——此前全仓零接线，include 级
  # 直连可以无声增长。接线时 116 个直连文件全部在册（#523 导出链封装
  # 收敛后新增 0、可收缩 0）；full-audit-20261021 E-2 扫描面扩到全部
  # 非视图模块后冻结为 137（见基线头注），--strict 口径与
  # qgis_spread_strict 一致（可收缩即红，收敛一个删一行）。
  add_test(NAME layering_qgs_audit COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_layering.py --qgs-audit --strict)
  # #984：include 边与 CMake target_link_libraries 边一致性零基线闸。
  add_test(NAME layering_link_audit COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_layering.py --link-audit)
  # #965：配置期注册测试清单对账闸（只缩必红 + perf 标签隔离 + ORT 条件注册校验）。
  add_test(NAME test_manifest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_test_manifest.py --build ${CMAKE_BINARY_DIR})
  add_test(NAME test_manifest_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_test_manifest.py --selftest)
  # #497：CI 红项分诊名单（docs/ci/known-reds.json）结构校验 + 分诊器夹具
  add_test(NAME qgis_spread COMMAND ${PALEO_PYTHON3}
         ${CMAKE_SOURCE_DIR}/tools/check_qgis_spread.py)
  add_test(NAME qgis_spread_strict COMMAND ${PALEO_PYTHON3}
         ${CMAKE_SOURCE_DIR}/tools/check_qgis_spread.py --strict)
  add_test(NAME qgis_spread_selftest COMMAND ${PALEO_PYTHON3}
         ${CMAKE_SOURCE_DIR}/tools/check_qgis_spread.py --selftest)
  # #982 批7：legacy `QString *error` 错误文案出参 API 初冻闸。
  # 头文件计数基线只缩不涨：新增文件/点位即红；存量收敛后 --strict 强制
  # 下调计数或删行。selftest 单独成项——扫描器自身坏掉不能静默变绿。
  add_test(NAME error_api COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_error_api.py)
  add_test(NAME error_api_strict COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_error_api.py --strict)
  add_test(NAME error_api_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_error_api.py --selftest)
  set_tests_properties(error_api error_api_strict error_api_selftest
                     PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # E-12（full-audit-20261020）：与其余源码闸门同口径——无标签 ctest 项 +
  # WORKING_DIRECTORY 双保险（AGENTS.md「构建与测试布线」节声明）。
  set_tests_properties(qgis_spread qgis_spread_strict qgis_spread_selftest
                     PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  #（triage job 消费前，本地/ctest 先过一遍名单合法性与解析器回归）。
  add_test(NAME ci_known_reds COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/ci_triage_reds.py --validate)
  add_test(NAME ci_triage_reds_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/ci_triage_reds.py --selftest)
  # E-11（full-audit-20261020）部分收口：flaky 台账检查器 selftest 接闸——
  # 此前零注册（检查器自身坏掉不能静默变绿；跨 run 聚合接线见 #501 后续）。
  add_test(NAME flaky_ledger_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_flaky_ledger.py --selftest)
  # #760：Windows/Linux 测试门禁共享规则（tools/ci-gate-rules.json 单一真源）——
  # consistency 逐轮核对两端脚本的内联回落副本与 JSON 一致、且都从共享规则取
  # 结果行口径，防两端门禁语义悄悄漂移；selftest 验证渲染/转义/Timeout 入库。
  add_test(NAME ci_gate_rules COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/ci_gate_rules.py --check-consistency)
  add_test(NAME ci_gate_rules_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/ci_gate_rules.py --selftest)
  # goal/ui-experience-polish：UI 不变量闸门——DESIGN.md Motion 禁编排动画
  #（src/ui 零 QPropertyAnimation/QEasingCurve/setAnimated(true)）+ QSS 裸
  # hex 零容忍（token 单一真源 = paleotheme；baseline 只缩不涨，strict 防回升）。
  add_test(NAME ui_invariants COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_ui_invariants.py)
  add_test(NAME ui_invariants_strict COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_ui_invariants.py --strict)
  add_test(NAME ui_invariants_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_ui_invariants.py --selftest)
  # P2 风格迁移：src/ui QSS 预算（只减不增）+ 禁全局 qApp QSS + Qlementine 封装边界。
  add_test(NAME qss_budget COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_qss_budget.py)
  add_test(NAME qss_budget_strict COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_qss_budget.py --strict)
  add_test(NAME qss_budget_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_qss_budget.py --selftest)
  # UI 优化 P0：原生 QInputDialog 调用点预算（基线 45，只减不增）；新弹窗用 PaleoPrompt。
  add_test(NAME ui_dialogs COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_ui_dialogs.py)
  add_test(NAME ui_dialogs_strict COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_ui_dialogs.py --strict)
  add_test(NAME ui_dialogs_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_ui_dialogs.py --selftest)
  # P3 停靠：ADS 封装在 src/ui/docking/*.cpp，QWindowKit 封装在 src/ui/chrome/。
  add_test(NAME docking_boundary COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_docking_boundary.py)
  add_test(NAME docking_boundary_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_docking_boundary.py --selftest)
  # #538/#1122/#981：src 各顶层单文件 ≤1000 行、单函数 ≤200 行、物理行
  # ≤180 字符。src/ui 阈值不放宽。baseline 只缩不涨；--strict 绿门，不靠
  # 上调已有 ui 冻结值换绿。known-reds.json 不再登记 file_budget。
  add_test(NAME file_budget COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_file_budget.py)
  add_test(NAME file_budget_strict COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_file_budget.py --strict)
  add_test(NAME file_budget_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_file_budget.py --selftest)
  # #1128：永久 QSKIP/QEXPECT_FAIL 须带原因类别。存量未分类冻结，不把跳过记成通过。
  add_test(NAME qskip_reasons COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_qskip_reasons.py)
  add_test(NAME qskip_reasons_strict COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_qskip_reasons.py --strict)
  add_test(NAME qskip_reasons_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_qskip_reasons.py --selftest)
  # #989：信号所有权闸——除 self/guard 自续体与 m_project 框架驱动两类
  # 书面裁决外，src 里禁止 emit <obj>-> 替别的对象伪发信号（正确做法 =
  # 所有者提供 notify*/report* 方法，外部直调）。无 baseline 纯政策闸。
  add_test(NAME signal_ownership COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_signal_ownership.py)
  add_test(NAME signal_ownership_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_signal_ownership.py --selftest)
  # #967：根 LICENSE/NOTICE 声明 AGPL-3.0-only；随包组件必须在 NOTICE.md 有条目。
  add_test(NAME notice_coverage COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_notice_coverage.py)
  add_test(NAME notice_coverage_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_notice_coverage.py --selftest)
  # #77：i18n 裸字面量门禁（#44「无 CI 门禁」收口）。脚本按自身位置定位
  # src/，WORKING_DIRECTORY 显式钉源码根作双保险。
  add_test(NAME i18n COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_i18n.py)
  add_test(NAME i18n_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_i18n.py --selftest)
  # F9-6：clang-tidy 增量门禁的同名头路径解析自检（纯 Python，无需 clang-tidy）。
  add_test(NAME check_tidy_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_tidy.py --selftest)
  add_test(NAME ui_tokens COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_ui_tokens.py)
  add_test(NAME ui_tokens_strict COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_ui_tokens.py --strict)
  add_test(NAME ui_tokens_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_ui_tokens.py --selftest)
  # 方向 71（#76 依赖口径统一）：三路 QGIS 版本口径一致性——superbuild 精确
  # == deb 闭包上游 == manifest qgis_family 家族，补丁名随 superbuild 版本。
  # 防 4.2.2/4.2.3/4.2.x 三口径再分裂；selftest 合成树验证各分裂形态能打红。
  add_test(NAME qgis_versions COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_qgis_versions.py)
  add_test(NAME qgis_versions_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_qgis_versions.py --selftest)
  # 方向 81 环境债二期：QGIS 资源补齐工具（deb-closure.lock 同源取 srs.db）、
  # 环境债红名单检查器、OSGeo4W pin 生成器（#297 回归：[prev] 段覆盖当前版本）
  # 的合成夹具自检；env_redset_validate 钉名单结构 + 测试名已注册。
  add_test(NAME qgis_resources_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/ensure_qgis_resources.py --selftest)
  add_test(NAME env_redset_validate COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_env_redset.py --validate)
  add_test(NAME env_redset_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_env_redset.py --selftest)
  add_test(NAME pin_osgeo4w_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/pin_osgeo4w.py --selftest)
  add_test(NAME dependency_origins_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/test_audit_dependency_origins.py)
  add_test(NAME osgeo4w_offline_selftest COMMAND ${PALEO_PYTHON3} -B
           ${CMAKE_SOURCE_DIR}/tools/test_osgeo4w_offline.py)
  if(WIN32)
    add_test(NAME windows_pdal_arrow_parquet COMMAND ${PALEO_PYTHON3} -B
             ${CMAKE_SOURCE_DIR}/tools/check_pdal_arrow.py "${PALEO_DEPENDENCY_PREFIX}")
  endif()
  # 方向 100：文档漂移护栏——任务书份数（期望值只读 goal-loop-prompts/
  # README 的「编号任务书份数：」行，不写死）/ UI_LAYER_PLAN 主窗行数落点
  # （日期戳现状行 ±20% 容差 + 家族 TU 精确数）/ AUDIT_ISSUES 头部计数句
  # 必带日期戳。selftest 合成夹具含「README=100 且实数=100 应绿」反写死项。
  add_test(NAME docs_drift COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_docs_drift.py)
  add_test(NAME docs_drift_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_docs_drift.py --selftest)
  # UI-IA U3：命令 → 中央「面 / 文档」路由登记对账——CommandSpec 每个命令 id 在
  # docs/progress/ui-ia-u3-cmd-routing-20261208.md 登记表恰好一行；落点 / 路由只取词表；
  # 证据 `路径::片段` 仍存在。新增命令必须补登记。
  add_test(NAME command_view_routing COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_command_view_routing.py)
  add_test(NAME command_view_routing_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_command_view_routing.py --selftest)
  # #642：角色双表一致性——catalogroles（UI 树面）与 roleregistry（链接
  # 词表）的 key 集合必须相等；selftest 合成夹具验证漏登形态能打红。
  add_test(NAME role_tables COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_role_tables.py)
  add_test(NAME role_tables_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_role_tables.py --selftest)
  # #977：视图层只读 catalog；写操作必须经 workflow/服务命令。
  add_test(NAME catalog_writes COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_catalog_writes.py)
  add_test(NAME catalog_writes_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_catalog_writes.py --selftest)
  # #979：模块源码归属可从 cmake/module-sources.json 单入口枚举。
  add_test(NAME module_sources COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_module_sources.py --check)
  add_test(NAME module_sources_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_module_sources.py --selftest)
  # #973：UI 内业务对象构造只减不增；新增应移到 src/app 组装根。
  add_test(NAME composition_root COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_composition_root.py)
  add_test(NAME composition_root_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_composition_root.py --selftest)
  # #980：测试模块归属清单与 add_paleo_test 注册一致。
  add_test(NAME test_modules COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_test_modules.py --check)
  add_test(NAME test_modules_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_test_modules.py --selftest)
  # Gate（编译门禁，PR-4.4 起阻断档）G1/G2：相对 merge-base(origin/master) 的「新增」
  # src/ui/** 源归属与新增 add_paleo_test 重链（裸 paleo_ui / paleo_core）。
  # 两脚本默认 --level error：未豁免违规 exit 1，阻断 ctest；见 docs/build-gate.md。
  # E2 S2: C2a on master; enable --seismic-enforce (see docs/planning/BUILD_GATE_E2_CALENDAR.md).
  add_test(NAME ui_target_sources COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_ui_target_sources.py --seismic-enforce --level error)
  add_test(NAME ui_target_sources_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_ui_target_sources.py --selftest)
  add_test(NAME test_link_policy COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_test_link_policy.py --level error)
  add_test(NAME test_link_policy_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_test_link_policy.py --selftest)
  # PR-4.4：插件自包含 / paleo_shell 隔离 / paleo_runtime 四分拆防回流（阻断档）。
  add_test(NAME plugin_self_containment COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_plugin_self_containment.py --strict)
  add_test(NAME plugin_self_containment_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_plugin_self_containment.py --selftest)
  # 模块化 P0：巨库源冻结——禁止新源挂进裸 paleo_ui / paleo_workflow /
  # paleo_services（初冻基线只缩不涨；见 docs/build-gate.md）。
  add_test(NAME giant_lib_sources COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_giant_lib_sources.py)
  add_test(NAME giant_lib_sources_strict COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_giant_lib_sources.py --strict)
  add_test(NAME giant_lib_sources_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_giant_lib_sources.py --selftest)
  # #955：manifest / 离线索引 / 离线锁三者一致。
  add_test(NAME osgeo4w_lock COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_osgeo4w_lock.py)
  # X-BLD-01-F09：CI 壳脚本守卫与英文 .ts 骨架同步接入本地 ctest。
  add_test(NAME ci_scripts COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_ci_scripts.py)
  add_test(NAME ci_scripts_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/check_ci_scripts.py --selftest)
  add_test(NAME en_ts_skeleton COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/sync_en_ts_skeleton.py --check)
  add_test(NAME en_ts_skeleton_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/sync_en_ts_skeleton.py --selftest)
  set_tests_properties(layering layering_strict layering_selftest
                       layering_symbol_audit layering_transitive
                       layering_qgs_audit layering_link_audit
                       test_manifest test_manifest_selftest
                       ci_known_reds ci_triage_reds_selftest flaky_ledger_selftest
                       ci_gate_rules ci_gate_rules_selftest
                       ui_invariants ui_invariants_strict ui_invariants_selftest
                       qss_budget qss_budget_strict qss_budget_selftest
                       docking_boundary docking_boundary_selftest
                       i18n i18n_selftest ui_tokens ui_tokens_strict ui_tokens_selftest
                       check_tidy_selftest
                       file_budget file_budget_strict file_budget_selftest
                       qgis_versions qgis_versions_selftest
                       qgis_resources_selftest env_redset_validate env_redset_selftest
                       pin_osgeo4w_selftest dependency_origins_selftest docs_drift docs_drift_selftest command_view_routing command_view_routing_selftest
                       role_tables role_tables_selftest catalog_writes catalog_writes_selftest module_sources module_sources_selftest composition_root composition_root_selftest test_modules test_modules_selftest osgeo4w_lock ci_scripts ci_scripts_selftest en_ts_skeleton en_ts_skeleton_selftest ui_target_sources ui_target_sources_selftest test_link_policy test_link_policy_selftest giant_lib_sources giant_lib_sources_strict giant_lib_sources_selftest
                       PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
  # #767：Python 闸门项此前会在源码树留下字节码（tools/__pycache__/…、
  # tests/__pycache__/…）——ctest 跑完工作树即脏（git status 噪音），且跨平台
  # 大小写敏感文件系统上陈旧 .pyc 有隐性风险。全部 Python 闸门项统一注入
  # PYTHONDONTWRITEBYTECODE=1；与 PYTHONUTF8 合并设置——ENVIRONMENT 是整体
  # 覆盖非追加，两个值必须在同一串里，否则后一次 set_tests_properties 会把
  # 前一次注入的 PYTHONUTF8 顶掉（Windows cp1252 控制台下中文报告行即假红）。
  set(_paleo_py_gates
      well_facies_input_audit
      prepare_comp_data
      layering layering_strict layering_selftest
      layering_symbol_audit layering_transitive layering_qgs_audit layering_link_audit
      test_manifest test_manifest_selftest
      qgis_spread qgis_spread_strict qgis_spread_selftest
      error_api error_api_strict error_api_selftest
      ci_known_reds ci_triage_reds_selftest flaky_ledger_selftest
      ci_gate_rules ci_gate_rules_selftest
      ui_invariants ui_invariants_strict ui_invariants_selftest
      qss_budget qss_budget_strict qss_budget_selftest
      docking_boundary docking_boundary_selftest
      i18n i18n_selftest
      check_tidy_selftest
      ui_tokens ui_tokens_strict ui_tokens_selftest
      file_budget file_budget_strict file_budget_selftest
      signal_ownership signal_ownership_selftest
      qgis_versions qgis_versions_selftest
      qgis_resources_selftest env_redset_validate env_redset_selftest
      pin_osgeo4w_selftest dependency_origins_selftest docs_drift docs_drift_selftest command_view_routing command_view_routing_selftest
      role_tables role_tables_selftest catalog_writes catalog_writes_selftest module_sources module_sources_selftest composition_root composition_root_selftest test_modules test_modules_selftest osgeo4w_lock ci_scripts ci_scripts_selftest en_ts_skeleton en_ts_skeleton_selftest ui_target_sources ui_target_sources_selftest test_link_policy test_link_policy_selftest giant_lib_sources giant_lib_sources_strict giant_lib_sources_selftest)
  set_tests_properties(${_paleo_py_gates}
                       PROPERTIES ENVIRONMENT "PYTHONUTF8=1;PYTHONDONTWRITEBYTECODE=1")
endif()
# ---- C++ 主线边界护栏（goal/cpp-primary-boundary-20261025）----
# cmake/verify-cpp-mainline.cmake（cmake -P，零 Python 依赖）：src/ 零 Python
# 应用源码、构建/安装面不引用历史 Python 归档目录、必备 C++ 模块与合法
# Python 扩展（pythonenv/scriptrunner/pythonrepl/控制台）注册不失踪、
# superbuild 保持 WITH_BINDINGS=OFF。selftest 在合成夹具上正反向验证——
# 检查器自身坏掉不能静默变绿。规则全文与动机见
# docs/CPP_PRIMARY_BOUNDARY.md；与上方 Python 闸门同口径：无标签 ctest 项
# + WORKING_DIRECTORY 双保险（AGENTS.md「构建与测试布线」）。
add_test(NAME extra_manifest_selftest COMMAND ${CMAKE_COMMAND}
  -DPALEO_EXTRA_MANIFEST_SELFTEST_DIR=${CMAKE_BINARY_DIR}/extra-manifest-selftest
  -P ${CMAKE_SOURCE_DIR}/cmake/verify-extra-manifest-selftest.cmake)
add_test(NAME cpp_mainline COMMAND ${CMAKE_COMMAND}
         -DCPP_MAINLINE_SOURCE_DIR=${CMAKE_SOURCE_DIR}
         -P ${CMAKE_SOURCE_DIR}/cmake/verify-cpp-mainline.cmake)
add_test(NAME cpp_mainline_selftest COMMAND ${CMAKE_COMMAND}
         -DCPP_MAINLINE_SOURCE_DIR=${CMAKE_SOURCE_DIR}
         -DCPP_MAINLINE_SELFTEST=ON
         -DCPP_MAINLINE_SELFTEST_DIR=${CMAKE_BINARY_DIR}/cpp-mainline-selftest
         -P ${CMAKE_SOURCE_DIR}/cmake/verify-cpp-mainline.cmake)
set_tests_properties(extra_manifest_selftest cpp_mainline cpp_mainline_selftest
                     PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
# 编译缓存 launcher 探测自检（cmake/paleo-compiler-launcher.cmake，根
# CMakeLists.txt 在 project() 之前 include）：用空文件冒充 ccache/sccache 逐场景
# 跑真实片段，开发机不装 ccache 也能验证「找到即挂 / 没装静默回退 / 外部指定
# 不抢」。与上方 cmake -P 自检同口径：无标签 ctest 项 + WORKING_DIRECTORY 双保险。
add_test(NAME compiler_launcher_selftest COMMAND ${CMAKE_COMMAND}
  -DPALEO_LAUNCHER_SELFTEST_DIR=${CMAKE_BINARY_DIR}/compiler-launcher-selftest
  -P ${CMAKE_SOURCE_DIR}/cmake/verify-compiler-launcher-selftest.cmake)
set_tests_properties(compiler_launcher_selftest
                     PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
add_test(NAME portable_package_selftest COMMAND ${PALEO_PYTHON3}
         ${CMAKE_SOURCE_DIR}/tools/test_package_portable.py)
set_tests_properties(portable_package_selftest PROPERTIES ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
# #967：正式打包许可闸门自测（未授权组件默认阻断，内部豁免显式）。
add_test(NAME release_licenses_selftest COMMAND ${PALEO_PYTHON3}
         ${CMAKE_SOURCE_DIR}/tools/check_release_licenses.py --selftest)
set_tests_properties(release_licenses_selftest PROPERTIES
  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  ENVIRONMENT "PYTHONUTF8=1;PYTHONDONTWRITEBYTECODE=1")
if(UNIX)
  add_test(NAME ci_ctest_gate_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/test_ci_ctest_gate.py)
  set_tests_properties(ci_ctest_gate_selftest PROPERTIES
    TIMEOUT 150 ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
  # #956：AppImage 打包脚本自测（未解析 ELF 阻断 + 关键资产探针 + vendored 前缀冒烟）。
  add_test(NAME make_appimage_selftest COMMAND ${PALEO_PYTHON3}
           ${CMAKE_SOURCE_DIR}/tools/test_make_appimage.py)
  set_tests_properties(make_appimage_selftest PROPERTIES
    TIMEOUT 120 ENVIRONMENT "PYTHONDONTWRITEBYTECODE=1")
endif()

# ---- 新 worktree 首次 configure 早失败护栏（goal/perf-maintenance-20261027）----
# UNIX 使用主构建的受控前缀检查首配和四条 vendor include，
# 同时覆盖悬空路径、缺收据的前缀和失败后的幂等重试。
if(UNIX)
  add_test(NAME first_configure COMMAND ${CMAKE_COMMAND}
           -DFIRSTCFG_SOURCE_DIR=${CMAKE_SOURCE_DIR}
           -DFIRSTCFG_BINARY_DIR=${CMAKE_BINARY_DIR}/first-configure-check
           "-DFIRSTCFG_QGIS_PREFIX=${PALEO_DEPENDENCY_PREFIX}"
           -P ${CMAKE_SOURCE_DIR}/cmake/verify-first-configure.cmake)
  set_tests_properties(first_configure PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
endif()
# 方向 81：paleo-dev.ps1 单元自检（AST 抽函数 + 合成夹具；-Mutate 换回 #297
# 旧 Read-InstalledDbMap 必须被抓到）。找到 pwsh/powershell 才注册——Windows
# CI 必跑，Linux 装了 pwsh 也跑。
find_program(PALEO_PWSH NAMES pwsh powershell)
if(PALEO_PWSH)
  add_test(NAME paleo_dev_ps1_selftest COMMAND ${PALEO_PWSH} -NoProfile -ExecutionPolicy Bypass
           -File ${CMAKE_SOURCE_DIR}/tools/paleo_dev_ps1_selftest.ps1)
  add_test(NAME paleo_dev_ps1_selftest_mutation COMMAND ${PALEO_PWSH} -NoProfile -ExecutionPolicy Bypass
           -File ${CMAKE_SOURCE_DIR}/tools/paleo_dev_ps1_selftest.ps1 -Mutate)
  # scripts/build.ps1（统一构建入口）的 -Clean 路径自检：联接只拆不穿透、
  # 非构建树拒删。同样是 AST 抽函数 + 合成夹具，不进 VS/vendor 流程。
  add_test(NAME build_ps1_selftest COMMAND ${PALEO_PWSH} -NoProfile -ExecutionPolicy Bypass
           -File ${CMAKE_SOURCE_DIR}/tools/build_ps1_selftest.ps1)
endif()
if(WIN32)
  find_program(PALEO_WINDOWS_POWERSHELL NAMES powershell.exe)
  if(PALEO_WINDOWS_POWERSHELL AND NOT PALEO_WINDOWS_POWERSHELL STREQUAL PALEO_PWSH)
    add_test(NAME paleo_dev_ps1_windows_compat COMMAND ${CMAKE_COMMAND} -E env
      --unset=PSModulePath ${PALEO_WINDOWS_POWERSHELL}
      -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/tools/paleo_dev_ps1_selftest.ps1)
    add_test(NAME build_ps1_windows_compat COMMAND ${CMAKE_COMMAND} -E env
      --unset=PSModulePath ${PALEO_WINDOWS_POWERSHELL}
      -NoProfile -ExecutionPolicy Bypass -File ${CMAKE_SOURCE_DIR}/tools/build_ps1_selftest.ps1)
  endif()
endif()
