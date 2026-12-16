# wave/ux-polish — UX 方向新源文件/测试/翻译挂点（CMakeLists 模块表禁改，见
# CMakeLists.txt「并行开发挂点」注释）。
target_sources(paleo_ui PRIVATE
  src/ui/paleodockmanager.cpp
  src/ui/paleoemptystate.cpp # 共享空态卡片（T31 收敛，layertreepanel 迁移见 docs/progress/ux.md seam 表）
)

# ---- i18n（可选，缺组件不断构建）----
# lupdate 骨架：translations/paleo_zh_CN.ts；更新走 tools/update_translations.sh
# （脚本自带 lupdate 探测——PATH/Qt 专有路径都找）。这里只挂一个手动 target：
#   ninja paleo_translations
# 不进默认构建（ translations 是翻译者动作，不是编译依赖）。
find_program(PALEO_LUPDATE NAMES lupdate lupdate-qt6
             PATHS /usr/lib/qt6/bin /usr/lib/qt6/libexec)
add_custom_target(paleo_translations
  COMMAND ${CMAKE_COMMAND} -E env bash
          ${CMAKE_SOURCE_DIR}/tools/update_translations.sh
  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
  COMMENT "lupdate → translations/*.ts（骨架更新）"
  VERBATIM)
if(NOT PALEO_LUPDATE)
  message(STATUS "lupdate 不在常见路径——paleo_translations target 仍可用（脚本自行探测），构建不受影响")
endif()

# ---- i18n 编译与资源打包（lrelease + .qm + Qt resource）----
# 目标：编译 translations/paleo_zh_CN.ts -> paleo_zh_CN.qm 并打包进 :/i18n/paleo_zh_CN.qm
find_package(Qt6 QUIET COMPONENTS LinguistTools)
if(TARGET Qt6::lrelease)
  set(PALEO_LRELEASE_EXECUTABLE Qt6::lrelease)
else()
  find_program(PALEO_LRELEASE NAMES lrelease lrelease-qt6 lrelease6
               PATHS /usr/lib/qt6/bin /usr/lib/qt6/libexec /usr/bin)
  if(PALEO_LRELEASE)
    set(PALEO_LRELEASE_EXECUTABLE "${PALEO_LRELEASE}")
  endif()
endif()

if(PALEO_LRELEASE_EXECUTABLE)
  set(PALEO_ZH_CN_TS "${CMAKE_SOURCE_DIR}/translations/paleo_zh_CN.ts")
  set(PALEO_ZH_CN_QM "${CMAKE_CURRENT_BINARY_DIR}/translations/paleo_zh_CN.qm")

  add_custom_command(
    OUTPUT "${PALEO_ZH_CN_QM}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/translations"
    COMMAND ${PALEO_LRELEASE_EXECUTABLE} "${PALEO_ZH_CN_TS}" -qm "${PALEO_ZH_CN_QM}"
    DEPENDS "${PALEO_ZH_CN_TS}"
    COMMENT "Compiling translations/paleo_zh_CN.ts -> paleo_zh_CN.qm via lrelease"
    VERBATIM
  )

  # 英文目录 paleo_en.qm（UI 重设计 U1）：应用仍不全局安装英文目录（英文骨架大多 unfinished），
  # 只供 Ctrl+K 命令搜索按英文标题匹配（PaleoCommands 上下文，见 paleomainwindow_commands.cpp）。
  set(PALEO_EN_TS "${CMAKE_SOURCE_DIR}/translations/paleo_en.ts")
  set(PALEO_EN_QM "${CMAKE_CURRENT_BINARY_DIR}/translations/paleo_en.qm")
  add_custom_command(
    OUTPUT "${PALEO_EN_QM}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_CURRENT_BINARY_DIR}/translations"
    COMMAND ${PALEO_LRELEASE_EXECUTABLE} "${PALEO_EN_TS}" -qm "${PALEO_EN_QM}"
    DEPENDS "${PALEO_EN_TS}"
    COMMENT "Compiling translations/paleo_en.ts -> paleo_en.qm via lrelease"
    VERBATIM
  )

  # 显式构建目标：
  #   ninja paleo_lrelease   - 编译翻译 .qm
  #   ninja translations     - 标准别名（与 QGIS/Qt 生态习惯对齐）
  # 挂 ALL 保证 cmake --build build 默认构建时自动产出 .qm 无需手动步骤
  add_custom_target(paleo_lrelease ALL DEPENDS "${PALEO_ZH_CN_QM}" "${PALEO_EN_QM}")
  add_custom_target(translations DEPENDS paleo_lrelease)
  add_custom_target(paleo_qm DEPENDS paleo_lrelease)

  # 打包进 Qt resource 嵌入 paleo_ui（提供 :/i18n/paleo_zh_CN.qm）
  set_source_files_properties("${PALEO_ZH_CN_QM}" PROPERTIES
    GENERATED TRUE
    QT_RESOURCE_ALIAS "paleo_zh_CN.qm"
  )
  set_source_files_properties("${PALEO_EN_QM}" PROPERTIES
    GENERATED TRUE
    QT_RESOURCE_ALIAS "paleo_en.qm"
  )
  # FE-005：这里是 :/i18n/paleo_zh_CN.qm 的**唯一**嵌入点（main.cpp 的
  # Q_INIT_RESOURCE(translations) 初始化的正是本目标）——不要另建 qrc 双轨
  #（resources/translations.qrc 曾是引用不存在源树文件的死清单，已删除）。
  qt6_add_resources(paleo_ui "translations"
    PREFIX "/i18n"
    FILES "${PALEO_ZH_CN_QM}" "${PALEO_EN_QM}"
  )
else()
  message(WARNING "lrelease 未找到（请安装 qt6-tools-dev / qttools）——无法编译 translations/*.qm")
endif()

add_paleo_test(tst_dockmanager LIBS paleo_ui)
add_paleo_test(tst_workspacedocuments LIBS paleo_ui)
add_paleo_test(tst_shell_chrome)   # goal7/ui-shell：真实主窗 dock 策略在保存/恢复/重置布局后保持（伞式，同 tst_ui 模式）

# ---- l10n 门禁与变异自检（Milestone 5 / R5）----
if(NOT Python3_EXECUTABLE)
  if(PALEO_PYTHON3)
    set(Python3_EXECUTABLE "${PALEO_PYTHON3}")
  else()
    find_program(Python3_EXECUTABLE NAMES python3 python)
  endif()
endif()

if(Python3_EXECUTABLE)
  add_test(NAME l10n COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/check_l10n.py)
  add_test(NAME l10n_selftest COMMAND ${Python3_EXECUTABLE} ${CMAKE_SOURCE_DIR}/tools/check_l10n.py --selftest)
  set_tests_properties(l10n l10n_selftest
                       PROPERTIES LABELS "l10n"
                                  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                                  # #767：同 paleo-test-infra 的 Python 闸门口径——
                                  # 不在源码树留字节码（__pycache__）。
                                  ENVIRONMENT "PYTHONUTF8=1;PYTHONDONTWRITEBYTECODE=1")
  # #755：translations/*.ts 陈旧度棘轮接进 ctest（此前只有 lint 车道 Source gates
  # 跑它，linux/windows 必过车道看不见）。接线即红属预期——#780-#815 批次新增
  # tr() 未跑 lupdate，缺失数已超基线（lint 必红）。修复路径是一次集中 lupdate +
  # 翻译补齐后 `--update-baseline` 把基线降下来；**不许靠上调基线换绿**（棘轮只降
  # 不升，AGENTS.md 基线纪律）。当前红已在 docs/ci/known-reds.json 登记。
  add_test(NAME check_ts_stale COMMAND ${Python3_EXECUTABLE}
           ${CMAKE_SOURCE_DIR}/tools/check_ts_stale.py)
  add_test(NAME check_ts_stale_selftest COMMAND ${Python3_EXECUTABLE}
           ${CMAKE_SOURCE_DIR}/tools/check_ts_stale.py --selftest)
  set_tests_properties(check_ts_stale check_ts_stale_selftest
                       PROPERTIES LABELS "l10n"
                                  WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                                  ENVIRONMENT "PYTHONUTF8=1;PYTHONDONTWRITEBYTECODE=1")
endif()

