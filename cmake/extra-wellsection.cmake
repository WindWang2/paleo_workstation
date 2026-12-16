# goal/wellsection — 连井剖面（well correlation）：domain 数据核 + workflow
# 取数编排 + ui 图件面板/壳层装配。
# tst_wellsection 已并入 #980 第十二批 tst_domain_batch，保留 ctest 逻辑名不变。
target_sources(paleo_domain PRIVATE src/domain/wellsection.cpp)
target_sources(paleo_workflow PRIVATE src/workflow/wellsectionworkflow.cpp)
# #977：PreviewDocService 注入构造（视图不持可写 catalog；file-budget 小 TU）。
target_sources(paleo_workflow PRIVATE src/workflow/wellsectionworkflow_previewdoc.cpp)
# #729：剖面 CSV 原子落位收口（ui 层 io/* 白名单仅 lasdoc.h，写点经功能层）。
target_sources(paleo_workflow PRIVATE src/workflow/wellsectionexport.cpp)
# 方向 69 第二解释源：岩屑录井（cuttings）表读取面（先例 extra-sf-kriging.cmake）。
# #1027：纯表格式解析，编入可独立链接的 paleo_io_parse。
target_sources(paleo_io_parse PRIVATE src/io/cuttingsdoc.h src/io/cuttingsdoc.cpp)
target_sources(paleo_store PRIVATE src/metadata/wellsectionstore.cpp)
target_sources(paleo_qgis PRIVATE src/qgis/wellsectionmapband.cpp)
target_link_libraries(paleo_store PUBLIC paleo_domain)
# 方向 98 ⑤：wellsectionscene 按域分 TU（columns/images/seismicgap/faults，
# 共享 internal.h——零改动拆分）。
# E8-1：wellsectionstyle/scene*/panel*/dialogs/fencewidget → paleo_ui_wellsection
# （cmake/extra-ui-wellsection.cmake）；壳侧主窗粘合仍留 paleo_ui。
target_sources(paleo_ui PRIVATE
  src/ui/paleomainwindow_wellsection.cpp)

# E8-2 先行：纯渲染核测例瘦链到子库（经 PUBLIC 可解析 Theme/Icons/Notify/Patterns）。
# C3 wellsection 测例瘦链：tst_wellsection_ui 直接 include 的 ui 头仅 wellsection 子库
# （fence/dialogs/panel/scene/style）+ paleotheme（paleo_ui_theme）；qgis/wellsectionmapband
# 在 paleo_qgis，经 paleo_linkage/paleo_workflow PUBLIC 传递进入链接闭包。故改链子库。

add_paleo_test(tst_wellsection_workflow LIBS paleo_workflow paleo_store)
target_link_libraries(tst_wellsection_workflow PRIVATE Paleo::paleo_data_service)
add_paleo_test(tst_wellsection_ui LIBS paleo_ui_wellsection)

# 方向 79：图片道深化——LOD 装载/缓存键代际失效/放大全载/锚双击 + 面板 CRUD。
add_paleo_test(tst_wellsection_imagetrack LIBS paleo_ui_wellsection)
