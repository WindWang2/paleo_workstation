target_sources(paleo_io PRIVATE src/io/dataimport_log.cpp src/io/importrecovery.cpp
                               src/io/importclassification.cpp)
add_paleo_test(tst_import_ux LIBS paleo_services paleo_io)
add_paleo_test(tst_import_preview LIBS paleo_ui)
target_sources(paleo_services PRIVATE src/services/projectdatafactors.cpp src/services/previewwelltops.cpp src/services/previewwellbases.cpp)
add_paleo_test(tst_import_performance LIBS paleo_workflow paleo_services paleo_io)
# UI helpers registered here to avoid editing the shared module source table.
if(EXISTS "${CMAKE_SOURCE_DIR}/src/ui/dialogs/folderconfirm_preview.cpp")
  target_sources(paleo_ui PRIVATE src/ui/dialogs/folderconfirm_preview.cpp
                                  src/ui/dialogs/folderconfirm_results.cpp
                                  src/ui/pages/datalist_logsummary.cpp)
endif()

# Optional project setup, shared with ordinary imports.
target_sources(paleo_store PRIVATE src/metadata/nativereference.cpp)
target_sources(paleo_qgis PRIVATE src/qgis/projectnativegrid.cpp)
# #1027 批3：wellfactorfile 是显式交换 CSV 纯格式读取，编入 paleo_io_parse。
target_sources(paleo_io_parse PRIVATE src/io/wellfactorfile.cpp)
target_sources(paleo_io PRIVATE src/io/projectcoordinates.cpp src/io/dataimport_coordinates.cpp src/io/welltable.cpp src/io/welltable.h src/io/welltableimport.cpp src/io/welltableimport.h
  src/io/cuttingsimport.cpp src/io/welllayerdepthimport.cpp
  src/io/projectsetupscan.cpp src/io/projectboundary.cpp src/io/horizonnativegrid.cpp src/io/welltableprojection.cpp)
# #1027 批4：WellTable 纯记录类型与井表文本容器解析脱离编排门面，编入 paleo_io_parse。
# #1027 批5：WorkbookSheet/规范化文本 ↔ 井表记录转换核同归 parse；容器分派与坐标投影仍留 paleo_io。
target_sources(paleo_io_parse PRIVATE src/io/welltabletypes.h src/io/welltabletext.h src/io/welltabletext.cpp
                                      src/io/welltableconvert.h src/io/welltableconvert.cpp)
# #1027 批6：SEG-Y 文本头 EBCDIC/Latin-1 codec 是纯 bytes↔text 转换，脱离坐标投影编排 TU。
target_sources(paleo_io_parse PRIVATE src/io/segyformat.h src/io/segytextheader.h src/io/segytextheader.cpp)
# #1027 批8：规范化 .dat 层底界的文件级读取是 io 自写格式的逆操作（有界整读 + parse
# 转换核组合），补上 bytes 层 round-trip 缺位的 file 层 parse 半边；容器分派仍留 paleo_io。
target_sources(paleo_io_parse PRIVATE src/io/welllayerintervals.h src/io/welllayerintervals.cpp)
target_sources(paleo_io PRIVATE src/io/projectsetupmaps.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/projectsetup.cpp src/workflow/projectsetupmaps.cpp)
target_sources(paleo_ui PRIVATE src/ui/dialogs/projectsetupdialog.cpp src/ui/paleomainwindow_projectsetup.cpp)
target_sources(paleo_ui PRIVATE src/ui/dialogs/importsourcedialog.cpp)
target_sources(paleo_qgis PRIVATE src/qgis/offlinebasemapvalidation.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/offlinebasemapimport.cpp)
target_sources(paleo_ui PRIVATE src/ui/dialogs/offlinebasemapdialog.cpp)
add_paleo_test(tst_offlinebasemap LIBS paleo_ui)
add_paleo_test(tst_projectsetup LIBS paleo_ui paleo_io Paleo::paleo_data_service)
add_paleo_test(tst_projectcoordinates LIBS paleo_io paleo_services)
add_paleo_test(tst_geologyux LIBS paleo_ui)
target_sources(paleo_ui PRIVATE src/ui/pages/constraintpage_defaults.cpp)

target_sources(paleo_ui PRIVATE src/ui/pages/mappingworkbenchpage_evidence.cpp
  src/ui/pages/mappingworkbenchpage_evidence_detail.cpp)

if(PALEO_PYTHON3)
  add_test(NAME geology_preparation COMMAND ${PALEO_PYTHON3}
    ${CMAKE_SOURCE_DIR}/tools/test_geology_preparation.py)
  # #767：同 paleo-test-infra 的 Python 闸门口径——不在源码树留字节码（__pycache__）。
  set_tests_properties(geology_preparation
                       PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                                  ENVIRONMENT "PYTHONUTF8=1;PYTHONDONTWRITEBYTECODE=1")
endif()
