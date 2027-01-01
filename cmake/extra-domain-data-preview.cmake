# Consolidated modular domain manifest: extra-domain-data-preview.cmake
# ==== merged from cmake/extra-ui-preview.cmake ====
# P2：paleo_ui_preview —— 数据预览页签 UI 生产 STATIC 切分。
# 依赖 paleo_ui_wellcomposite（预览页内嵌综合柱状图面板）。

add_library(paleo_ui_preview INTERFACE)
add_library(paleo_ui_preview_obj OBJECT)

target_sources(paleo_ui_preview_obj PRIVATE
  # ---- 原 paleo-modules-ui.cmake ----
  src/ui/datapreview/projectstatisticspage.cpp
  src/ui/datapreview/projectstatisticspage_sections.cpp
  src/ui/datapreview/workspacedashboardsnapshot.cpp
  src/ui/datapreview/workspacedashboardvisuals.cpp
  src/ui/datapreview/datapreviewtabdocument.cpp
  src/ui/datapreview/officepreviewwidget.cpp
  src/ui/datapreview/datapreviewtabxml.cpp
  src/ui/datapreview/datapreviewtabs_content.cpp
  src/ui/datapreview/datapreviewtabs_survey.cpp
  src/ui/datapreview/datapreviewtabs_basemap.cpp
  src/ui/datapreview/previewbasemapcontrol.cpp
  src/ui/datapreview/datapreviewtabs_well.cpp
  src/ui/datapreview/datapreviewtabs_vdb.cpp
  src/ui/datapreview/datapreviewtabs_overlay.cpp
  src/ui/datapreview/datapreviewtabs.cpp
  src/ui/datapreview/datapreviewtabs_documents.cpp
  src/ui/datapreview/datapreviewtabseismic.cpp
  src/ui/datapreview/timeslicereadcontrols.cpp
  src/ui/datapreview/datapreviewtabhorizon.cpp
  src/ui/datapreview/datapreviewtabwelllog.cpp
  src/ui/datapreview/wellboresourcebutton.cpp
  src/ui/datapreview/datapreviewtabimage.cpp
  src/ui/datapreview/datapreviewtabgeojson.cpp
  src/ui/datapreview/datapreviewtabworkbook.cpp
  src/ui/datapreview/datapreviewtabmapproduct.cpp
  src/ui/datapreview/previewmappage.cpp
  src/ui/datapreview/previewmappage_cache.cpp
  src/ui/datapreview/previewtocpanel.cpp
  src/ui/datapreview/previewidentifypanel.cpp
  src/ui/datapreview/previewprofilepanel.cpp
  src/ui/datapreview/previewhistogramwidget.cpp
  src/ui/datapreview/previewmapstates.cpp
  # ---- 原 extra-i4 / extra-k2 / extra-coordinate-inputs ----
  src/ui/datapreview/datapreviewtabs_navigation.cpp
  src/ui/datapreview/datapreviewtabs_welldisplay.cpp
  src/ui/datapreview/previewmapcoordinates.cpp
  src/ui/workspace/officedocumentview.cpp
  src/ui/workspace/documentpreviewfactory.cpp
  src/ui/workspace/workspaceviewloaders.cpp
)

target_sources(paleo_ui_preview_obj PRIVATE
  src/ui/datapreview/officepreviewwidget.h
  src/ui/datapreview/datapreviewtabs.h
  src/ui/datapreview/previewidentifypanel.h
  src/ui/datapreview/previewbasemapcontrol.h
  src/ui/datapreview/previewhistogramwidget.h
  src/ui/datapreview/previewtocpanel.h
  src/ui/datapreview/previewprofilepanel.h
  src/ui/datapreview/projectstatisticspage.h
  src/ui/datapreview/workspacedashboardsnapshot.h
  src/ui/datapreview/workspacedashboardvisuals.h
  src/ui/datapreview/previewmappage.h
  src/ui/workspace/officedocumentview.h
  src/ui/workspace/documentpreviewfactory.h
  src/ui/workspace/workspaceviewloaders.h
)

target_link_libraries(paleo_ui_preview_obj PRIVATE paleo_services_well paleo_workflow_project)

target_include_directories(paleo_ui_preview_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

# PR-4.2：工程总览 DashboardView 独立子库，运行时归 paleo_plugin_data_preview，单测经 INTERFACE 链接 OBJECT。
add_library(paleo_ui_dashboard INTERFACE)
add_library(paleo_ui_dashboard_obj OBJECT
  src/ui/datapreview/dashboardview.cpp
  src/ui/datapreview/dashboardview.h
)
set_target_properties(paleo_ui_dashboard_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(paleo_ui_dashboard_obj PRIVATE PALEO_CORE_SHARED_BUILD=1)
target_include_directories(paleo_ui_dashboard_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_dashboard_obj PUBLIC
  paleo_ui_host
  paleo_ui_theme
  paleo_ui_icons
  paleo_ui_deps
  paleo_services_preview
  paleo_services_well
  paleo_linkage
  paleo_store
  paleo_domain
  Qt6::Widgets
)
target_sources(paleo_ui_dashboard INTERFACE $<TARGET_OBJECTS:paleo_ui_dashboard_obj>)
target_link_libraries(paleo_ui_dashboard INTERFACE
  paleo_ui_host
  paleo_ui_theme
  paleo_ui_icons
  paleo_ui_deps
  paleo_services_preview
  paleo_services_well
  paleo_linkage
  paleo_store
  paleo_domain
  Qt6::Widgets
)

target_link_libraries(paleo_ui_preview_obj PUBLIC
    paleo_ui_seismic
    paleo_ui_wellcomposite
    paleo_ui_common
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_qgis_map
    paleo_workflow_session
    paleo_workflow_seismic
    paleo_services_preview
    paleo_services_seismic
    paleo_domain
    paleo_store
    paleo_io
    paleo_linkage
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_preview)

# ==== merged from cmake/extra-ui-data.cmake ====
# P2h：paleo_ui_data —— 数据页/列表/图谱 UI 生产 STATIC 切分。
# 叶子面板：不引入新 RESCAN。

add_library(paleo_ui_data INTERFACE)
add_library(paleo_ui_data_obj OBJECT)

target_sources(paleo_ui_data_obj PRIVATE
  src/ui/dialogs/depthanchordialog.cpp
  src/ui/pages/datagraphicons.cpp
  src/ui/pages/datagraphpage.cpp
  src/ui/pages/datagraphview.h
  src/ui/pages/datagraphview.cpp
  src/ui/pages/datagraphpanels.cpp
  src/ui/pages/datagraphsceneitems.cpp
  src/ui/pages/datalist.cpp
  src/ui/pages/datalist_association.cpp
  src/ui/pages/datalist_auxnav.cpp
  src/ui/pages/datalist_batch.cpp
  src/ui/pages/datalist_contextmenu.cpp
  src/ui/pages/datalist_dnd.cpp
  src/ui/pages/datalist_filter.cpp
  src/ui/pages/datalist_importbuttons.cpp
  src/ui/pages/datalist_indexops.cpp
  src/ui/pages/datalist_logsummary.cpp
  src/ui/pages/datalist_modelnav.cpp
  src/ui/pages/datalist_navorg.cpp
  src/ui/pages/datalist_paleomaps.cpp
  src/ui/pages/datalist_select.cpp
  src/ui/pages/datalist_table.cpp
  src/ui/pages/datalist_tree.cpp
  src/ui/pages/datalist_undo.cpp
  src/ui/pages/datalist_vdb.cpp
  src/ui/pages/datalistops.h
  src/ui/pages/datapage.cpp
  src/ui/pages/entitypanel.cpp
  src/ui/pages/entitypanel_crud.cpp
)

target_sources(paleo_ui_data_obj PRIVATE
  src/ui/pages/assetentitychoicemodel.h
  src/ui/pages/datagraphcanvas.h
  src/ui/pages/datagraphpage.h
  src/ui/pages/datagraphsceneitems.h
  src/ui/pages/datagraphstyle.h
  src/ui/pages/datalist.h
  src/ui/pages/datalist_navspec_internal.h
  src/ui/pages/datalistops.h
  src/ui/pages/datapage.h
  src/ui/pages/entitypanel.h
)


# P4b：巨库吸干
target_sources(paleo_ui_data_obj PRIVATE
  src/ui/dialogs/cataloghealthdialog.cpp
  src/ui/dialogs/dataexportdialog.cpp
  src/ui/dialogs/dataserviceimportwizard.cpp
  src/ui/dialogs/folderconfirm.cpp
  src/ui/dialogs/folderconfirm_preview.cpp
  src/ui/dialogs/folderconfirm_results.cpp
  src/ui/dialogs/importsourcedialog.cpp
  src/ui/dialogs/storagegovernancedialog.cpp
  src/ui/pages/dataops/dataopsquery.cpp
  src/ui/pages/derivationgraph.cpp
  src/ui/pages/wellattachmentpanel.cpp
  src/ui/attributetablepanel.cpp
)
target_sources(paleo_ui_data_obj PRIVATE
  src/ui/dialogs/cataloghealthdialog.h
  src/ui/dialogs/depthanchordialog.h
  src/ui/dialogs/dataexportdialog.h
  src/ui/dialogs/dataserviceimportwizard.h
  src/ui/dialogs/folderconfirm.h
  src/ui/dialogs/importsourcedialog.h
  src/ui/dialogs/storagegovernancedialog.h
  src/ui/pages/dataops/dataopsquery.h
  src/ui/pages/derivationgraph.h
  src/ui/pages/wellattachmentpanel.h
  src/ui/attributetablepanel.h
)
target_include_directories(paleo_ui_data_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_data_obj PUBLIC
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_deps
    paleo_ui_host
    paleo_qgis_attribute_table
    paleo_store
    paleo_workflow_dataops
    paleo_workflow_project
    paleo_services_preview
    paleo_services_core
    paleo_domain
    Qt6::Widgets
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_data)

# ==== merged from cmake/extra-p1-data-commands.cmake ====
# P1（data-commands 2026-11-08）：数据操作编排服务化与可信执行回执。
# 功能层命令服务 + 无 QtWidgets 的真实存储/故障注入测试。
#
# E7 第二刀（#1190 RFC §4.2 候选 B）：dataops 组迁入独立生产 STATIC paleo_workflow_dataops。
# 模式同 paleo_workflow_{results,tile,unitonnx} 与 #1193 paleo_workflow_stratigraphy：
# 子库只链下层 → 主库 paleo_workflow PUBLIC 链子库（经 paleo_ui → paleo_app 进入应用闭包）。
# 不挪 src/workflow 目录；不套用 paleo_batchqueue「故意不进 app」的旁路语义。
add_library(paleo_workflow_dataops INTERFACE)
add_library(paleo_workflow_dataops_obj OBJECT)
target_sources(paleo_workflow_dataops_obj PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}/../src/workflow/dataopscommandservice.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/workflow/dataopscommandservice_undo.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/workflow/dataopscommandservice_catalog.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/workflow/dataopscommandservice_sidecars.cpp
  ${CMAKE_CURRENT_LIST_DIR}/../src/workflow/dataopscommandservice_entities.cpp)
# 显式挂 Q_OBJECT 头（DataOpsSession / DataOpsUndoStack），避免 AUTOMOC 漏扫。
target_sources(paleo_workflow_dataops_obj PRIVATE
  ${CMAKE_CURRENT_LIST_DIR}/../src/workflow/dataopscommandservice.h)
target_include_directories(paleo_workflow_dataops_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
# 子库只链下层：catalog/* → paleo_store；services/dataopsstores.h（header-only）→ paleo_services。
# 禁止链回 paleo_workflow（防环；C2a PaleoTheme 教训）。
target_link_libraries(paleo_workflow_dataops_obj PUBLIC paleo_store paleo_services_core paleo_services_runtime Qt6::Core)
# 生产切分：主库 PUBLIC 链子库。
target_link_libraries(paleo_workflow INTERFACE paleo_workflow_dataops)

# 测例瘦链：两个测例只 include workflow/dataopscommandservice.h + catalog/services（header-only）。
# #980 第二十五批：2 个 dataops 命令/回执 workflow QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 2 份
# paleo_workflow_dataops/paleo_store 静态闭包。合并资格已审计：测试类名唯一；
# helper 均在 anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/
# applicationFilePath 夹具依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_dataops_workflow_batch
  MODULE workflow_dataops
  LIBS paleo_workflow_dataops paleo_store
  TESTS
    tst_dataops_commands
    tst_dataops_receipts
  SOURCES
    tests/workflow/tst_dataops_commands.cpp
    tests/workflow/tst_dataops_receipts.cpp)
# tst_dataops_ui_receipts（P1-W8 原生数据页交互级回执验证）已并入 paleo-tests.cmake 的 #980 第四十九批 runner。

# ==== merged from cmake/extra-services-preview.cmake ====
# P4：paleo_services_preview —— PreviewDoc 预览门面生产 STATIC 切分。

add_library(paleo_services_preview INTERFACE)
add_library(paleo_services_preview_obj OBJECT)

target_sources(paleo_services_preview_obj PRIVATE
  src/services/previewdoc.cpp
  src/services/previewdoc_area.cpp
  src/services/previewdoc_catalogquery.cpp
  src/services/previewdoc_survey.cpp
  src/services/previewdoc_xml.cpp
  src/services/officedocumentreader.cpp
  src/services/officedocumentreader.h
  src/services/previewwellbases.cpp
  src/services/previewwelltops.cpp
)

target_sources(paleo_services_preview_obj PRIVATE
  src/services/previewdoc.h
  src/services/previewdoc_api.h
  src/services/lasdoctypes.h
  src/services/previewdoc_types.h
)

target_include_directories(paleo_services_preview_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_services_preview_obj PUBLIC
    paleo_services_runtime
    paleo_services_well_obj
    paleo_services_projectdata_obj
    paleo_services_core
    paleo_services_seismic_obj
    paleo_io
    paleo_store
    paleo_domain
    Qt6::Core
)

target_link_libraries(paleo_services INTERFACE paleo_services_preview)

# ==== merged from cmake/extra-import-ux.cmake ====
target_sources(paleo_io_obj PRIVATE src/io/dataimport_log.cpp src/io/importrecovery.cpp
                               src/io/importclassification.cpp)
# UI helpers registered here to avoid editing the shared module source table.
if(EXISTS "${CMAKE_SOURCE_DIR}/src/ui/dialogs/folderconfirm_preview.cpp")
# P4b：源已迁出 paleo_ui
endif()

# Optional project setup, shared with ordinary imports.
target_sources(paleo_store_obj PRIVATE src/metadata/nativereference.cpp)
target_sources(paleo_qgis_map_obj PRIVATE src/qgis/projectnativegrid.cpp)
# #1027 批3：wellfactorfile 是显式交换 CSV 纯格式读取，编入 paleo_io_parse。
target_sources(paleo_io_parse_obj PRIVATE src/io/wellfactorfile.cpp)
target_sources(paleo_io_obj PRIVATE src/io/projectcoordinates.cpp src/io/dataimport_coordinates.cpp src/io/welltable.cpp src/io/welltable.h src/io/welltableimport.cpp src/io/welltableimport.h
  src/io/cuttingsimport.cpp src/io/welllayerdepthimport.cpp
  src/io/projectsetupscan.cpp src/io/projectboundary.cpp src/io/horizonnativegrid.cpp src/io/welltableprojection.cpp)
# #1027 批4：WellTable 纯记录类型与井表文本容器解析脱离编排门面，编入 paleo_io_parse。
# #1027 批5：WorkbookSheet/规范化文本 ↔ 井表记录转换核同归 parse；容器分派与坐标投影仍留 paleo_io。
target_sources(paleo_io_parse_obj PRIVATE src/io/welltabletypes.h src/io/welltabletext.h src/io/welltabletext.cpp
                                      src/io/welltableconvert.h src/io/welltableconvert.cpp)
# #1027 批6：SEG-Y 文本头 EBCDIC/Latin-1 codec 是纯 bytes↔text 转换，脱离坐标投影编排 TU。
target_sources(paleo_io_parse_obj PRIVATE src/io/segyformat.h src/io/segytextheader.h src/io/segytextheader.cpp)
# #1027 批8：规范化 .dat 层底界的文件级读取是 io 自写格式的逆操作（有界整读 + parse
# 转换核组合），补上 bytes 层 round-trip 缺位的 file 层 parse 半边；容器分派仍留 paleo_io。
target_sources(paleo_io_parse_obj PRIVATE src/io/welllayerintervals.h src/io/welllayerintervals.cpp)
# #1027 批11：SEG-Y 样点/IBM 浮点/道 ns 判据/EndText 标记纯字节 codec（脱离缓存索引与磁盘扫描门面）。
target_sources(paleo_io_parse_obj PRIVATE src/io/segydecode.h src/io/segydecode.cpp)
target_sources(paleo_io_obj PRIVATE src/io/projectsetupmaps.cpp)
target_sources(paleo_ui_shell_obj PRIVATE src/ui/paleomainwindow_projectsetup.cpp)
target_sources(paleo_qgis_map_obj PRIVATE src/qgis/offlinebasemapvalidation.cpp)
# P3h：ops 源已迁 paleo_workflow_ops
# PR-3.2: offlinebasemapdialog.cpp -> paleo_ui_shell_panels_obj
# P2j：mapping UI 源已迁 paleo_ui_mapping
# P2j：mapping UI 源已迁 paleo_ui_mapping
if(PALEO_PYTHON3)
  add_test(NAME geology_preparation COMMAND ${PALEO_PYTHON3}
    ${CMAKE_SOURCE_DIR}/tools/test_geology_preparation.py)
  # #767：同 paleo-test-infra 的 Python 闸门口径——不在源码树留字节码（__pycache__）。
  set_tests_properties(geology_preparation
                       PROPERTIES WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
                                  ENVIRONMENT "PYTHONUTF8=1;PYTHONDONTWRITEBYTECODE=1")
endif()

# ==== merged from cmake/extra-catalog-sqlite.cmake ====
# goal/catalog-sqlite — catalog 持久层换 SQLite（内存模型与查询 API 不变）。
# 方向 99 拆分：主 TU（open 编排/迁移/恢复）+ _schema（连接/DDL/事务）+
# _crud（upsert/delete/meta 写）+ _json（JSON 编解码/四表装载）；共享助手
# 在 catalogstore_internal.h（paleo::catalog_detail）。
target_sources(paleo_store_obj PRIVATE
  src/catalog/catalogstore.cpp
  src/catalog/catalogstore_schema.cpp
  src/catalog/catalogstore_crud.cpp
  src/catalog/catalogstore_json.cpp
  src/catalog/catalogstore_publications.cpp)

# #980 第二批：8 个 catalog/store QTest 共享一个 runner；ctest 名称、逐项进程、
# 输出文件、沙箱与 label 不变，只是不再重复链接 8 份 paleo_store 静态闭包。
# 合并资格已审计：测试类名唯一；同名 helper（如 uniqueConn）都在 anonymous
# namespace；无 QFINDTESTDATA/applicationFilePath/源码路径夹具依赖。catalog.sqlite
# 相关测试集中登记在此，零散旧注册（data-foundation/test-deepening 段）不再重复链接。
add_paleo_test_batch(tst_catalog_store_batch
  MODULE store
  LIBS paleo_store
  TESTS
    tst_catalog
    tst_catalog_catalogindex
    tst_catalog_integrity
    tst_catalogquery
    tst_catalogroles
    tst_catalogstore
    tst_datacatalog_sqlite
    tst_publication_receipt
  SOURCES
    tests/catalog/tst_catalog.cpp
    tests/catalog/tst_catalog_catalogindex.cpp
    tests/catalog/tst_catalog_integrity.cpp
    tests/catalog/tst_catalogquery.cpp
    tests/catalog/tst_catalogroles.cpp
    tests/catalog/tst_catalogstore.cpp
    tests/catalog/tst_datacatalog_sqlite.cpp
    tests/catalog/tst_publication_receipt.cpp)

# ==== merged from cmake/extra-coordinate-inputs.cmake ====
# QGIS 坐标输入、格式、转换与原生范围控件。
target_sources(paleo_qgis_map_obj PRIVATE
  src/qgis/coordinateformat.cpp
)
target_sources(paleo_qgis_gui_obj PRIVATE
  src/qgis/crsselector.cpp
  src/qgis/coordinateeditor.cpp
  src/qgis/coordinatetoolsdialog.cpp
  src/qgis/coordinatemaptool.cpp
  src/qgis/mapextentwidget.cpp
)
target_sources(paleo_ui_shell_obj PRIVATE
  src/ui/paleomainwindow_coordinates.cpp
)

# ==== merged from cmake/extra-data.cmake ====
# wave/data-foundation —— 本方向新增源文件/测试的挂载点（见 CMakeLists.txt
# 「并行开发挂点」段；禁止直接改根 CMakeLists 的模块源列表）。

# T10 ingestplan 幂等压力（重复执行/中断续跑/部分失败）+ 快照等价性

target_sources(paleo_io_obj PRIVATE src/io/originalpackage.cpp src/io/checkshotexchange.cpp)
# #1027 批3：层位格点交换 CSV 是纯格式字节读写（SHA 校验自包含），编入 paleo_io_parse。
target_sources(paleo_io_parse_obj PRIVATE src/io/horizongridexchange.cpp)
# #1027 批4：剖面分层交换 CSV 只依赖纯 WellTable 记录类型，编入 paleo_io_parse。
target_sources(paleo_io_parse_obj PRIVATE src/io/sectiontopscsv.h src/io/sectiontopscsv.cpp)
add_paleo_test(tst_originalpackage LIBS paleo_services paleo_io MODULE services)
target_compile_definitions(tst_originalpackage PRIVATE PALEO_ORIGINAL_FIXTURES="${CMAKE_SOURCE_DIR}")

# #980 第三十五批：5 个 Data_service-backed workflow QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 5 份
# paleo_workflow+Paleo::paleo_data_service 静态闭包。合并资格：测试类名唯一；
# helper 均在类内、函数局部或 anonymous namespace；无 QFINDTESTDATA/__FILE__/
# applicationFilePath 夹具依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_dataworkflow_batch
 MODULE workflow
 LIBS paleo_workflow
 TESTS
 tst_sectiontopsexchange
 tst_commanddispatcher
 tst_inversion_native
 tst_capability_gateway
 tst_analysisresultsync
 SOURCES
 tests/workflow/tst_sectiontopsexchange.cpp
 tests/workflow/tst_commanddispatcher.cpp
 tests/workflow/tst_inversion_native.cpp
 tests/workflow/tst_capability_gateway.cpp
 tests/workflow/tst_analysisresultsync.cpp)

# ==== merged from cmake/extra-data-asset-deepening.cmake ====
# 任务 A（数据/资产/图谱深化 2026-10-13）：资料图谱契约/性能回归
# （tst_datagraph：#424 交付的 datagraph 家族首个直接测试）。
add_paleo_test(tst_dataopssidecar LIBS paleo_store MODULE store)  # sidecar 原子写/损坏告警
add_paleo_test(tst_vdbprovenance LIBS paleo_store paleo_ui_data MODULE store)  # DataList×VDB provenance
# opt-01（2026-10-16）：资料图谱页返回栈页面级契约。
# tst_datagraphpage 已并入 paleo-tests.cmake 的 #980 第四十九批 runner。

# ==== merged from cmake/extra-deepen-a.cmake ====
# cmake/extra-deepen-a.cmake — wave/deepen-perf worker A（地震链路性能深化）
# 新增测试挂载点（CMakeLists.txt 模块表禁改惯例；根 CMakeLists GLOB 自动
# include 本文件）。交付：A1 SBM 引擎剩余入口消费接线（ReadVoxelWindow 体窗
# → 3D 堆叠层合并通道）、A2 三维拖动链路取数合并、A3 瓦片取代语义与空态、
# A4 966MiB 真工区只读复测。

# A4：真工区只读复测（未设 PALEO_SEISMIC_REAL_SGY / PALEO_REAL_PROJECT_AREA
# 时整套 QSKIP——CI 无本地数据不红）。GL 帧率段与 budgets 同款离屏守卫。

# goal/perf-systematize 簇5：真工区内存预算门（RSS 上限 + 开/放循环泄漏
# 嗅探；同款 env 门控未设即 QSKIP）。RSS 计量面挂串行（malloc_trim 采样
# 对并发堆扰动敏感）。
add_paleo_test(tst_mem_budget LIBS paleo_sbm MODULE sbm)
set_tests_properties(tst_mem_budget PROPERTIES RUN_SERIAL TRUE)

# ==== merged from cmake/extra-deepen-b.cmake ====
# cmake/extra-deepen-b.cmake — wave/deepen-perf Track B（IO/缓存/目录性能）
# 新增源文件/测试的挂载点（见 CMakeLists.txt「并行开发挂点」段；禁止直接改
# 根 CMakeLists 的模块源列表）。

# ---- B1：correlation 大 LAS 异步化（quiet 任务 + 世代号回填）----

# ---- B2：导入队列真进度条（整体进度/ETA/取消钩子 + 生产 runner 适配器）----
add_paleo_test(tst_importqueue_progress LIBS paleo_services_runtime paleo_ui_data paleo_services MODULE services_runtime)

# ---- B3：栅格金字塔消费侧（Lazy 批量接线 + GDAL .ovr + 大图读块对照）----

# ---- B4：catalog.sqlite 触发条件实测（PALEO_CATALOG_SCALE 按需；默认 SKIP）----
add_paleo_test(tst_catalog_scale LIBS paleo_io paleo_store
  SOURCES tests/io/tst_catalog_scale.cpp
  MODULE io
)

# ==== merged from cmake/extra-deepen-c.cmake ====
# cmake/extra-deepen-c.cmake — wave/deepen-perf Track C（编图域功能深化）
# 新增源文件/测试的挂载点（见 CMakeLists.txt「并行开发挂点」段；禁止直接改
# 根 CMakeLists 的模块源列表）。

# ==== merged from cmake/extra-deepen-d.cmake ====
# cmake/extra-deepen-d.cmake — wave/deepen-perf worker D（井综合/连井剖面）
# 新增源文件/测试挂载点（CMakeLists.txt 模块表禁改惯例；根 CMakeLists GLOB
# 自动 include 本文件）。交付：D1 派生登记 sink + 深度装配链；D2 剖面生命
# 周期回归；D3 打印对话框原生接线。

# 伞式（app 面全栈）：AppContext + PaleoMainWindow 真实壳驱动剖面生命周期
add_paleo_test(tst_sectionlifecycle LIBS paleo_app paleo_domain paleo_io paleo_linkage paleo_qgis_map paleo_services_projectdata paleo_services_runtime paleo_services_seismic paleo_store paleo_ui_notify paleo_ui_seismic paleo_ui_shell paleo_ui_wellcomposite paleo_ui_wellsection paleo_workflow_seismic MODULE app)

# ==== merged from cmake/extra-derivation-graph.cmake ====
# 方向 36：版本衍生血缘图，服务取数 / 视图纯绘制。
target_sources(paleo_services_core_obj PRIVATE src/services/derivationgraph.cpp)
add_paleo_test(tst_derivationgraph LIBS paleo_io paleo_qgis_map paleo_services_core paleo_services_preview paleo_store paleo_ui_data paleo_ui_preview paleo_ui_shell paleo_ui_theme paleo_workflow_ops MODULE io)

# ==== merged from cmake/extra-p2-data-query.cmake ====
# P2 data-query —— 统一筛选、列漏斗与批操作选区（docs/progress/p2-data-query-20261108.md）。
# 新增源文件/测试的挂载点（见 CMakeLists.txt「并行开发挂点」段；不直接改
# 根 CMakeLists 的模块源列表）。

# 不实例化 DataListPanel，直接锁 CompiledQuery/DataQuery 行为。

# 端到端：真实临时工程 + DataListPanel 五视图/分页/选区/漏斗提交面。
# RUN_SERIAL：含 300+ 资产刷新与 stat 走查断言（tst_assetpaging 同先例）。
set_tests_properties(tst_dataquery_ui PROPERTIES RUN_SERIAL TRUE)

# ==== merged from cmake/extra-p1-import-integrity.cmake ====
# P1（#1023/#1028/#1029）——宿主原始数据导入的归档完整性、XML 解析与真实
# 错误回执。根 CMakeLists 的模块源列表不动（并行开发纪律）：新源/测试挂这里。
#
# 布线：
#   paleo_io_parse + xmlstreamsafety（统一 DTD/前导 token/解析错误策略，P1-W3；
#     #1027 第二批归入纯解析子库）
#   tst_p1_import_integrity —— 跨层回归集中在独立目标（P1-W8）：ZIP64
#     sentinel 矩阵、空 deflate 真解码、DTD 策略、OOXML 部件失败可见、
#     预算/取消、坏容器经宿主导入入口的真实回执。既有
#     tst_io_ziparchive_unit / tst_io_workbook_edges / tst_import_preview
#     的行为由它们自己的目标继续覆盖（本任务只加不拆）。

target_sources(paleo_io_parse_obj PRIVATE
  src/io/xmlstreamsafety.h
  src/io/xmlstreamsafety.cpp
)

add_paleo_test(tst_p1_import_integrity LIBS paleo_workflow ZLIB::ZLIB MODULE workflow)

# ==== merged from cmake/extra-a-async-previews.cmake ====
# A｜异步预览与交会数据读取（#961/#974）：闭环测试（预算适配器随
# seismictaskservice.cpp 编进 paleo_services，无单独源文件）。

# #1027 批12 最终收口：segyreader 纯扫描/纯道读入 paleo_io_parse；磁盘索引缓存留 paleo_io（io 角色：持久化）。
target_sources(paleo_io_parse_obj PRIVATE
  src/io/segyreader.cpp
  src/io/segyreader_traces.cpp
  src/io/segyreader_internal.h
)
target_sources(paleo_io_obj PRIVATE
  src/io/segyreadercache.cpp
)

# PR-2.4：entitypanel.cpp 拆出的 refresh TU。
target_sources(paleo_ui_data_obj PRIVATE src/ui/pages/entitypanel_refresh.cpp)
