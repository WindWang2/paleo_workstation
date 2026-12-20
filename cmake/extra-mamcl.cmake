# MAMCL「地震多属性智能分析」外部 Python 工具：内嵌 venv 环境管理 + 启动编排。
# vendor/mamcl/*.zip 为内置程序包，运行时解包到 AppDataLocation/external/mamcl。
# #142：程序包 SHA-256 编译进二进制（解包前核对）；同名 .requirements.lock 为
# uv pip compile --universal --generate-hashes 产物，pip 走 --require-hashes。
target_sources(paleo_services_core_obj PRIVATE )
# P3h：ops 源已迁 paleo_workflow_ops
set(PALEO_MAMCL_ZIP_NAME "MAMCL_software_W04_v0.2.1_20260924")
set(PALEO_MAMCL_ZIP_SHA256 "5650a172ce3054da17e9703c38822d85625843c9db4ce6d56b292017dfb8ce5a")
set_property(SOURCE "${CMAKE_SOURCE_DIR}/src/workflow/mamcltool.cpp" APPEND PROPERTY COMPILE_DEFINITIONS
  PALEO_MAMCL_PACKAGE="${CMAKE_SOURCE_DIR}/vendor/mamcl/${PALEO_MAMCL_ZIP_NAME}.zip"
  PALEO_MAMCL_SHA256="${PALEO_MAMCL_ZIP_SHA256}")
include(GNUInstallDirs)
install(FILES
  "${CMAKE_SOURCE_DIR}/vendor/mamcl/${PALEO_MAMCL_ZIP_NAME}.zip"
  "${CMAKE_SOURCE_DIR}/vendor/mamcl/${PALEO_MAMCL_ZIP_NAME}.requirements.lock"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/paleo/mamcl")
install(FILES "${CMAKE_SOURCE_DIR}/vendor/mamcl/NOTICE.md"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/paleo/licenses/mamcl")
add_paleo_test(tst_pythonenv LIBS paleo_workflow)
if(PALEO_PYTHON3)
  add_test(NAME mamcl_lock COMMAND ${PALEO_PYTHON3} ${CMAKE_SOURCE_DIR}/tools/check_mamcl_lock.py)
  add_test(NAME mamcl_lock_selftest COMMAND ${PALEO_PYTHON3} ${CMAKE_SOURCE_DIR}/tools/check_mamcl_lock.py --selftest)
  # #420：对齐其它 python gate——钉源码根工作目录 + UTF-8 输出
  #（Windows cp1252 控制台下中文报告行不致 UnicodeEncodeError 假 traceback）。
  set_tests_properties(mamcl_lock mamcl_lock_selftest
                       PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                                  # #767：同 paleo-test-infra 的 Python 闸门口径——
                                  # 不在源码树留字节码（__pycache__）。
                                  ENVIRONMENT "PYTHONUTF8=1;PYTHONDONTWRITEBYTECODE=1")
endif()
