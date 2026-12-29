# VDB 数据交换（docs/superpowers/specs/2026-12-10-vdb-exchange-panel-design.md）。
# 引擎是 Data_service 的 Paleo::vdb_exchange；Paleo 侧只有 services/vdbgateway.cpp
# 直接 include paleo_data/*（tools/layering_vocab.json 的 paleo_data_include_whitelist）。
if(NOT TARGET Paleo::vdb_exchange)
  message(FATAL_ERROR "vendor/Data_service 不含 Paleo::vdb_exchange：先把子模块升到含 VDB 引擎的提交")
endif()

# 线格式记录的非内联成员（domain/vdbtypes.cpp）：值的 JSON 往返归数据层，不经过网关。
target_sources(paleo_domain_obj PRIVATE src/domain/vdbtypes.cpp)

add_library(paleo_services_vdb INTERFACE)
add_library(paleo_services_vdb_obj OBJECT
  src/services/vdbengine.cpp
  src/services/vdbengine.h
  src/services/vdbgateway.cpp
  src/services/vdbsettings.cpp
  src/services/vdbwirequery.h
  src/services/vdbwirequery.cpp
  src/services/vdbwirequery_v28.cpp
  src/services/vdbtransferstore.cpp
  src/services/vdbtransferstore_json.cpp
  src/services/vdbtransferstore.h)
set_target_properties(paleo_services_vdb_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(paleo_services_vdb_obj PRIVATE PALEO_CORE_SHARED_BUILD=1)
target_include_directories(paleo_services_vdb_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
# 子库只链下层。引擎类型不出 vdbgateway.cpp，所以 Paleo::vdb_exchange 是 PRIVATE：
# 它带进来的 vendor/Data_service/include 不会传给 Paleo 其余代码（#970 的另一半）。
target_link_libraries(paleo_services_vdb_obj
  PUBLIC
    paleo_domain
    paleo_store
    Qt6::Core
  PRIVATE
    Paleo::vdb_exchange
    Qt6::Network)
if(WIN32)
  target_link_libraries(paleo_services_vdb_obj PRIVATE crypt32)
endif()
target_sources(paleo_services_vdb INTERFACE $<TARGET_OBJECTS:paleo_services_vdb_obj>)
target_link_libraries(paleo_services_vdb INTERFACE
  paleo_domain
  paleo_store
  $<LINK_ONLY:Paleo::vdb_exchange>
  Qt6::Core
  $<LINK_ONLY:Qt6::Network>)
if(WIN32)
  target_link_libraries(paleo_services_vdb INTERFACE $<LINK_ONLY:crypt32>)
endif()


# 契约测试默认起仓库钉住的模拟器子模块；PALEO_VDB_SIMULATOR_DIR 可以指到别的 checkout。
# PR-D Task 3：上传链路的用例从模拟器的状态库（sqlite）里数“平台上只有一份”，所以还链 Qt6::Sql。
add_paleo_test(tst_vdbgateway_contract LIBS paleo_services_vdb Qt6::Sql MODULE services_vdb)
target_compile_definitions(tst_vdbgateway_contract PRIVATE
  PALEO_VDB_SIMULATOR_DEFAULT="${CMAKE_SOURCE_DIR}/vendor/vdb-simulator")

add_paleo_test(tst_vdbwirequery_v28 LIBS paleo_services_vdb Qt6::Network MODULE services_vdb)


# PR-C Task 2：线格式记录 ↔ Paleo 表格文本的适配器。编进 paleo_io：分层表要调
# 同库的 writeWellLayerTable，尺子是同库的四个井文本解析器。
target_sources(paleo_io_obj PRIVATE
  src/io/vdbwellrecords.cpp
  src/io/vdb3dfaultrecords.cpp
  src/io/vdbpropertyrecords.cpp
  src/io/vdbgeologyrecords.cpp)

# 上传方向（PR-D Task 1）的尺子是真正的编解码器（VdbGateway::encode / decode），所以除了 paleo_io
# 还链 paleo_services_vdb：适配器本身仍然不认识引擎，只有测试拿它当尺子。
add_paleo_test(tst_vdbwellrecords LIBS paleo_io paleo_services_vdb MODULE io)

# PR-C Task 4：下载并导入编排。独立子库避免 paleo_workflow 回链成环。
# PR-D Task 2：上传编排在同库的两个文件里（_prefill 读工程、_upload 作业引擎），编排类不拆。
add_library(paleo_workflow_vdb INTERFACE)
add_library(paleo_workflow_vdb_obj OBJECT
  src/workflow/vdbbatchprogress.h
  src/workflow/vdbbatchprogress.cpp
  src/workflow/vdbexchangeworkflow.h
  src/workflow/vdbexchangeworkflow.cpp
  src/workflow/vdbexchangeworkflow_catalog.cpp
  src/workflow/vdbexchangeworkflow_download.cpp
  src/workflow/vdbexchangeworkflow_import.cpp
  src/workflow/vdbexchangeworkflow_prefill.cpp
  src/workflow/vdbexchangeworkflow_upload.cpp
  src/workflow/vdbexchangeworkflow_v28.cpp)
set_target_properties(paleo_workflow_vdb_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(paleo_workflow_vdb_obj PRIVATE PALEO_CORE_SHARED_BUILD=1)
target_include_directories(paleo_workflow_vdb_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_workflow_vdb_obj
  PUBLIC
    paleo_workflow_project
    paleo_workflow_ops
    paleo_services_projectdata
    paleo_services_well
    paleo_services_runtime
    paleo_services_vdb_obj
    paleo_io
    paleo_store
    paleo_domain
    Qt6::Core)
target_sources(paleo_workflow_vdb INTERFACE $<TARGET_OBJECTS:paleo_workflow_vdb_obj>)
target_link_libraries(paleo_workflow_vdb INTERFACE
  paleo_workflow_project
  paleo_workflow_ops
  paleo_services_projectdata
  paleo_services_well
  paleo_services_runtime
  paleo_services_vdb
  paleo_io
  paleo_store
  paleo_domain
  Qt6::Core)

# #980 第二十三批：4 个 VDB exchange workflow QTest 共享一个 runner；
# ctest 名称、逐项进程、输出文件、沙箱与 label 不变，只是不再重复链接 4 份
# paleo_workflow_vdb/paleo_workflow 静态闭包。合并资格已审计：测试类名唯一；
# helper 均在 anonymous namespace 或类/函数局部；无 QFINDTESTDATA/__FILE__/
# applicationFilePath 夹具依赖、compile definitions、perf/RUN_SERIAL 属性或自定义 main。
add_paleo_test_batch(tst_vdbexchangeworkflow_batch
  MODULE workflow_vdb
  LIBS paleo_workflow_vdb paleo_workflow
  TESTS
    tst_vdbexchangeworkflow
    tst_vdbexchangeworkflow_catalog
    tst_vdbexchangeworkflow_lifecycle
    tst_vdbexchangeworkflow_upload
  SOURCES
    tests/workflow/tst_vdbexchangeworkflow.cpp
    tests/workflow/tst_vdbexchangeworkflow_catalog.cpp
    tests/workflow/tst_vdbexchangeworkflow_lifecycle.cpp
    tests/workflow/tst_vdbexchangeworkflow_upload.cpp)
# PR-D Task 2：上传编排。假平台放在测试自己派生的子类里，所以单独一个测试文件，不撑大下载那份。

# PR-C Task 5：VDB 视图独立子库；测试只链它，不把主窗 paleo_ui 拉进链接闭包。
add_library(paleo_ui_vdb INTERFACE)
add_library(paleo_ui_vdb_obj OBJECT
  src/ui/vdb/vdbbatchprogressdialog.h
  src/ui/vdb/vdbbatchprogressdialog.cpp
  src/ui/vdb/vdbdatasettree.h
  src/ui/vdb/vdbdatasettree.cpp
  src/ui/vdb/vdberrortext.h
  src/ui/vdb/vdberrortext.cpp
  src/ui/vdb/vdbconnectiondialog.h
  src/ui/vdb/vdbconnectiondialog.cpp
  src/ui/vdb/vdbdownloadpage.h
  src/ui/vdb/vdbdownloadpage.cpp
  src/ui/vdb/vdbdownloadpage_datasets.cpp
  src/ui/vdb/vdbdownloadpage_packages.cpp
  src/ui/vdb/vdbconfirm.h
  src/ui/vdb/vdbconfirm.cpp
  src/ui/vdb/vdbexchangedialog.h
  src/ui/vdb/vdbexchangedialog.cpp
  src/ui/vdb/vdbpanelwiring.h
  src/ui/vdb/vdbpanelwiring.cpp
  src/ui/vdb/vdbpreviewdialog.h
  src/ui/vdb/vdbpreviewdialog.cpp
  src/ui/vdb/vdbprojectpicker.h
  src/ui/vdb/vdbprojectpicker.cpp
  src/ui/vdb/vdbreceiverdialog.h
  src/ui/vdb/vdbreceiverdialog.cpp
  src/ui/vdb/vdbresulttext.h
  src/ui/vdb/vdbresulttext.cpp
  src/ui/vdb/vdbtransferspage.h
  src/ui/vdb/vdbtransferspage.cpp
  src/ui/vdb/vdbuploadeditdialog.h
  src/ui/vdb/vdbuploadeditdialog.cpp
  src/ui/vdb/vdbuploadpage.h
  src/ui/vdb/vdbuploadpage.cpp
  src/ui/vdb/vdbuploadpage_list.cpp
  src/ui/vdb/vdbwidgets.h
  src/ui/vdb/vdbwidgets.cpp)
set_target_properties(paleo_ui_vdb_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(paleo_ui_vdb_obj PRIVATE PALEO_CORE_SHARED_BUILD=1)
target_include_directories(paleo_ui_vdb_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_vdb_obj
  PUBLIC
    paleo_ui_theme
    paleo_ui_notify
    paleo_domain
    paleo_workflow_vdb_obj
    Qt6::Widgets)
target_sources(paleo_ui_vdb INTERFACE $<TARGET_OBJECTS:paleo_ui_vdb_obj>)
target_link_libraries(paleo_ui_vdb INTERFACE
  paleo_ui_theme
  paleo_ui_notify
  paleo_domain
  paleo_workflow_vdb
  Qt6::Widgets)
# PR-D Task 4：上传页、工程选择、接收人、传输记录页的离线视图契约（tst_vdbpanel.cpp 加不下，另开一份）。
# PR-D Task 4：上传页、传输记录页 ⇄ 编排的接线（传输通道的作业攥在测试手里，在途的那一段看得见）。

# Phase 4 Pilot #2：VDB 插件完全脱离 paleo_ui_shell / paleo_app / paleo.exe 静态闭包，
# 改 UI/编排仅重链 plugins/paleo_plugin_vdb.dll，经 IPaleoAppContext / IPaleoShellHost 宿主契约挂载。
add_library(paleo_vdb_wiring INTERFACE)
add_library(paleo_vdb_wiring_obj OBJECT
  src/app/plugins/vdbhostwiring.h
  src/app/plugins/vdbhostwiring.cpp)
set_target_properties(paleo_vdb_wiring_obj PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_compile_definitions(paleo_vdb_wiring_obj PRIVATE PALEO_CORE_SHARED_BUILD=1)
target_include_directories(paleo_vdb_wiring_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_vdb_wiring_obj
  PUBLIC
    paleo_ui_vdb_obj
    paleo_workflow_vdb_obj
    paleo_services_vdb_obj
    paleo_ui_host
    paleo_services_host
    paleo_ui_common
    paleo_ui_data
    paleo_ui_docking
    paleo_ui_icons
    paleo_ui_notify
    paleo_qgis_map
    paleo_services_projectdata
    paleo_workflow_project
    Qt6::Widgets)
target_sources(paleo_vdb_wiring INTERFACE $<TARGET_OBJECTS:paleo_vdb_wiring_obj>)
target_link_libraries(paleo_vdb_wiring INTERFACE
  paleo_ui_vdb
  paleo_workflow_vdb
  paleo_services_vdb
  paleo_ui_host
  paleo_services_host
  paleo_ui_common
  paleo_ui_data
  paleo_ui_icons
  paleo_ui_notify
  paleo_qgis_map
  paleo_services_projectdata
  paleo_workflow_project
  Qt6::Widgets)

set(_paleo_vdb_plugin_private
  paleo_core_sdk
  paleo_store
  paleo_io
  paleo_runtime_host
  paleo_data_gis
  paleo_data_gis_gui
  paleo_ui_kit
  paleo_ui_host
  paleo_ui_data
  paleo_services_host
  paleo_services_projectdata
  paleo_services_well
  paleo_workflow_ops
  paleo_workflow_project
  Paleo::vdb_exchange
  Qt6::Core
  Qt6::Network
  Qt6::Widgets)
if(WIN32)
  list(APPEND _paleo_vdb_plugin_private crypt32)
endif()

paleo_add_feature_plugin(paleo_plugin_vdb
  OBJECT_LIBS
    paleo_services_vdb_obj
    paleo_workflow_vdb_obj
    paleo_ui_vdb_obj
    paleo_vdb_wiring_obj
  SOURCES
    src/app/plugins/vdbfeatureplugin.h
    src/app/plugins/vdbfeatureplugin.cpp
  LINK_PRIVATE
    ${_paleo_vdb_plugin_private}
)
install(TARGETS paleo_plugin_vdb
  LIBRARY DESTINATION plugins
  RUNTIME DESTINATION plugins)

# 真实壳上的装配回归：AppContext + PaleoMainWindow + VDB 宿主装配，不替换任何落点。
# PR-D Task 6：上传的端到端验收要数平台侧收到了几份（只读打开模拟器的状态库，同网关契约测试）。
add_paleo_test(tst_vdbshellwiring LIBS paleo_app paleo_vdb_wiring paleo_ui_vdb paleo_workflow_vdb paleo_services_vdb Qt6::Sql MODULE app)
# 最后两个用例对着仓库钉住的模拟器下载（Plan C Task 7 行为验收的无头版）；缺模拟器明确失败（设计 §9）。
target_compile_definitions(tst_vdbshellwiring PRIVATE
  PALEO_VDB_SIMULATOR_DEFAULT="${CMAKE_SOURCE_DIR}/vendor/vdb-simulator")
target_include_directories(tst_vdbshellwiring PRIVATE
  "${CMAKE_SOURCE_DIR}/vendor/Data_service/include")
