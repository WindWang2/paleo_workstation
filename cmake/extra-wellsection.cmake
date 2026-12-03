# goal/wellsection — 连井剖面（well correlation）：domain 数据核 + workflow
# 取数编排 + ui 图件面板/壳层装配。
target_sources(paleo_domain PRIVATE src/domain/wellsection.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/wellsectionworkflow.cpp)
# #729：剖面 CSV 原子落位收口（ui 层 io/* 白名单仅 lasdoc.h，写点经功能层）。
target_sources(paleo_workflow PRIVATE src/workflow/wellsectionexport.cpp)
# 方向 69 第二解释源：岩屑录井（cuttings）表读取面（先例 extra-sf-kriging.cmake）。
target_sources(paleo_io PRIVATE src/io/cuttingsdoc.cpp)
target_sources(paleo_store PRIVATE src/metadata/wellsectionstore.cpp)
target_sources(paleo_qgis PRIVATE src/qgis/wellsectionmapband.cpp)
target_link_libraries(paleo_store PUBLIC paleo_domain)
# 方向 98 ⑤：wellsectionscene 按域分 TU（columns/images/seismicgap/faults，
# 共享 internal.h——零改动拆分）。
target_sources(paleo_ui PRIVATE
  src/ui/wellsection/wellsectionstyle.cpp
  src/ui/wellsection/wellsectionscene.cpp
  src/ui/wellsection/wellsectionscene_columns.cpp
  src/ui/wellsection/wellsectionscene_images.cpp
  src/ui/wellsection/wellsectionscene_seismicgap.cpp
  src/ui/wellsection/wellsectionscene_faults.cpp
  src/ui/wellsection/wellsectionpanel.cpp
  src/ui/wellsection/wellsectionpanel_preferences.cpp
  src/ui/wellsection/wellsectiondialogs.cpp
  src/ui/wellsection/fencewidget.cpp
  src/ui/paleomainwindow_wellsection.cpp)

add_paleo_test(tst_wellsection LIBS paleo_domain)
add_paleo_test(tst_wellsection_workflow LIBS paleo_workflow paleo_store)
target_link_libraries(tst_wellsection_workflow PRIVATE Paleo::paleo_data_service)
add_paleo_test(tst_wellsection_ui LIBS paleo_ui)

# 方向 79：图片道深化——LOD 装载/缓存键代际失效/放大全载/锚双击 + 面板 CRUD。
add_paleo_test(tst_wellsection_imagetrack LIBS paleo_ui)
