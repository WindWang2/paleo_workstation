# cmake/paleo-modules-data.cmake — 模块库：依赖伞 + 数据层 + QGIS 封装层
# 由根 CMakeLists.txt 按顺序 include()（纯结构拆分，语义与拆分前逐行一致）。
# 注意：include() 不开新作用域，CMAKE_SOURCE_DIR 仍是仓库根。
# 文件名刻意不用 extra- 前缀——extra-*.cmake 受 _paleo_extra_manifest 防漏对账。

# ---- 模块化分层库（按 UI_LAYER_PLAN 层契约拆分）----
# DAG（按实测 include 边与 target_link_libraries 边排序，单向无环，由 check_layering --link-audit 校验）：
#   数据层：domain ── algorithms · store(catalog+metadata) ── io ── services
#   封装层：qgis（← domain · algorithms · store · io · services）
#   功能层：ai（← domain · store · services[, ai_onnx]）· linkage（← domain · services · qgis）
#           ── workflow（← domain · algorithms · store · io · services · qgis · linkage · ai）
#   视图/装配：ui ── app
# catalog↔metadata 互有 include（datacatalog→atomicfile / mapversionstore→datacatalog），
# 同层环合并为 paleo_store。paleo_core 降为 INTERFACE 伞，旧链接方零改动。
add_library(paleo_deps INTERFACE)
target_link_libraries(paleo_deps INTERFACE paleo_qgis_core_deps ${GDAL_LIB} ${GEOS_C_LIB})
target_include_directories(paleo_deps INTERFACE ${CMAKE_SOURCE_DIR}/src ${GDAL_INCLUDE_DIR} ${GEOS_INCLUDE_DIR})

# ---- 数据层 ----
add_library(paleo_domain INTERFACE)
add_library(paleo_domain_obj OBJECT
  src/domain/documentsource.cpp
  src/domain/documentrelation.cpp
  src/domain/singlefactorrequest.cpp
  src/domain/types.cpp
  src/domain/litholexicon.cpp
  src/domain/wellcompositemodel.cpp
  src/domain/lithologystyle.cpp
  src/domain/wellrecords.cpp                        # 井文本记录类型 + XML 嗅探（自 io 下沉）
  src/domain/timedeptool.cpp                       # TVD/MD ↔ TIME(ms) 纯数值插值（#1027：io→domain）
  src/domain/welltopsedit.cpp                       # 方向 32：分层校验/差异/合并/批量纯函数
  src/domain/projectclassifier.cpp                  # §3 path/extension classifier + xml sniff
  src/domain/arearules.cpp                          # 工程级参数 seam（docs/AREA_PARAMETERS.md）
  src/domain/wellsitingplan.cpp                     # 方向34：布井方案纯值类型（指标快照往返）
  src/domain/seismic/nicestep.cpp
  src/domain/seismic/timedepthmodel.cpp
  src/domain/sequenceframework.cpp                  # 方向28：层序格架模型（单元/标志层 + JSON）
  src/domain/sourcesink/sourcesinksystem.cpp        # 源汇系统领域模型（点+方位属性、汇面、格架绑定）
  src/domain/sourcesink/sourcesinkbinding.cpp       # 源汇系统两级地震层段绑定与序列化
  src/domain/frameworkdiagnostics.cpp               # 方向28：格架一致性诊断（悬空/空洞/重名/无归属）
  src/domain/seismic/sectionwellprojector.cpp
  src/domain/singlefactordef.cpp                    # m2：单因素定义注册表（自 services 下沉 Pure Core）
  src/domain/workspace/dataitemref.h
  src/domain/workspace/spatialcompanionfootprint.h
  src/domain/workspace/viewlayoutnode.h
  src/domain/workspace/viewlinkageevent.h
  src/domain/workspace/workspacetypes.cpp
  src/domain/paleoexport.h
  # sgy*.h 已隔离进 paleo_seismic_sbm_facade（INTERFACE），paleo_domain 不再传毒 SBM/SEG-Y。
)
target_link_libraries(paleo_domain_obj PUBLIC paleo_deps paleo_glm)

# 纯转发头门面：封装指向 vendor/sbm 与 vendor/segyio 的 10 个地震头，
# 仅由真实消费 SEG-Y 体的模块显式链接（Stage 1A-1）。
add_library(paleo_seismic_sbm_facade INTERFACE)
target_sources(paleo_seismic_sbm_facade INTERFACE
  src/domain/seismic/sgycoordinatemapper.h
  src/domain/seismic/sgydatacache.h
  src/domain/seismic/sgyindex.h
  src/domain/seismic/sgyindexbuilder.h
  src/domain/seismic/sgyindexcache.h
  src/domain/seismic/sgyio.h
  src/domain/seismic/sgysectionbuilder.h
  src/domain/seismic/sgyvolume.h
  src/domain/seismic/welltracelocate.h
)
target_link_libraries(paleo_seismic_sbm_facade INTERFACE paleo_domain paleo_sbm paleo_segyio)

add_library(paleo_algorithms INTERFACE)
# PR-1.4：paleo_algorithms_obj（81 TU）按学科拆为 5 个原子算法 OBJECT 子模块；
# 仍全部汇总进 paleo_core_sdk（cmake/paleo-core-shared.cmake），ABI 不变。
# paleo_algorithms_obj 保留为空 OBJECT 目标，仅承载原有 usage requirements
# （paleo_deps / paleo_domain_obj / paleo_stratigraphy_core），供既有门禁沿用。
add_library(paleo_algorithms_obj OBJECT)
add_library(paleo_algo_singlefactor_obj OBJECT
  src/algorithms/singlefactor/curvekernel.cpp
  src/algorithms/constraintbarriers_grid.cpp        # P6：纯 supercover 栅格遍历（无 QGIS 适配依赖）
  src/algorithms/singlefactor/support.cpp
  src/algorithms/singlefactor/localidw.cpp
  src/algorithms/singlefactor/samples.cpp
  src/algorithms/singlefactor/corridor.cpp
  src/algorithms/singlefactor/partition.cpp
  src/algorithms/singlefactor/faultpath.cpp
  src/algorithms/singlefactor/buffertransition.cpp
  src/algorithms/singlefactor/regionalcontours.cpp
  src/algorithms/singlefactor/contouravoidance.cpp
  src/algorithms/singlefactor/wellacquisition.cpp    # 上游 _extract_current_wells 移植
  src/algorithms/singlefactor/curvesandratio.cpp
  src/algorithms/singlefactor/structural.cpp         # 上游 structural_idw 面核（GEOS C API）
  src/algorithms/singlefactor/cartographicsmooth.cpp # 上游制图平滑折线辅助（纯数学）
  src/algorithms/singlefactor/fieldcontours.cpp      # 上游 field_contours/contour_work_field 移植
  src/algorithms/singlefactor/contourlevels.cpp      # 上游等值线级别助手（_nice_number 等）
)
add_library(paleo_algo_geostat_obj OBJECT
)
add_library(paleo_algo_facies_obj OBJECT
  # P6：Qgs 适配 → paleo_algorithms_qgs
  src/algorithms/faciessliver.cpp                   # A11：小图斑吸收（并查集 + 小顶堆，可取消）
)
add_library(paleo_algo_seismic_obj OBJECT
  src/algorithms/seismicattr.cpp
  src/algorithms/seisattrgroup.cpp
  src/algorithms/depthbatch.cpp
)
add_library(paleo_algo_well_obj OBJECT
  src/algorithms/frameworksuggester.cpp              # 方向28：井间格架建议核（只出候选，不写库）
  src/algorithms/wellsiting/wellsiting.cpp           # 方向34：井网覆盖诊断/候选/评估纯核
)
target_link_libraries(paleo_algorithms_obj PUBLIC paleo_deps paleo_domain_obj)
target_link_libraries(paleo_algo_singlefactor_obj PUBLIC paleo_algorithms_obj)
target_link_libraries(paleo_algo_geostat_obj PUBLIC paleo_algorithms_obj)
target_link_libraries(paleo_algo_facies_obj PUBLIC paleo_algorithms_obj)
target_link_libraries(paleo_algo_seismic_obj PUBLIC paleo_algorithms_obj)
target_link_libraries(paleo_algo_well_obj PUBLIC paleo_algorithms_obj)

# catalog + metadata 同库（互依环）
# paleo_store is assembled directly as a SHARED runtime library in cmake/paleo-core-shared.cmake (PR-4.3).
add_library(paleo_store_obj OBJECT
  src/catalog/datacatalog_projection.cpp
  src/catalog/datacatalog_publications.cpp
  src/catalog/publicationreceipt.cpp
  src/catalog/importledger.cpp
  src/catalog/areasource_delta.cpp
  src/catalog/areasource_delta_apply.cpp
  src/catalog/documentsourceprojection.cpp
  src/metadata/documentsourcestore.cpp
  src/catalog/purgelease.cpp
  src/catalog/catalog_ids.h
  src/catalog/well_catalog_types.h
  src/catalog/seismic_catalog_types.h
  src/catalog/mapping_catalog_types.h
  src/catalog/icatalogreader.h
  src/catalog/icatalogwriter.h
  src/catalog/datacatalog.cpp                       # 生命周期/open/落盘面（方向 99 拆分主 TU）
  src/catalog/catalogquery.cpp                      # #977：视图侧只读 catalog 能力句柄
  src/catalog/datacatalog_read.cpp                  # 模块化 P1：DataCatalogRead 只读转发代理
  src/catalog/datacatalog_entities.cpp              # 实体族：add/查询/井名匹配/前缀 id
  src/catalog/datacatalog_pages.cpp
  src/catalog/catalogindex_pages.cpp
  src/catalog/catalogindex_metadata.cpp
  src/catalog/datacatalog_assets.cpp                # 资产族：add/查询/物理删除/ast-N id
  src/catalog/datacatalog_links.cpp                 # 链接族：mutator×4/查询/role 诊断面
  src/catalog/datacatalog_versions.cpp              # 版本族：add(supersede)/extra 就地更新/sha/路径
  src/catalog/datacatalog_derivation.cpp            # 派生族：下游闭包/staleness-lite 标记
  src/catalog/datacatalog_export.cpp                # 导出族：catalog.json 快照/井位/测区 GeoJSON
  src/catalog/roleregistry.cpp                      # RoleDef/RoleRegistry 词表 + project_area.json 覆盖
  src/catalog/catalogroles.cpp                      # 方向92：树/AI 角色词表单源（分组/树序/显示名）
  src/catalog/entityview.cpp                        # RoleSlot/EntityView 纯查询门面
  src/metadata/managedpath.cpp                      # 受管路径/SHA 原语（自 DataCatalog 下沉，削 catalog⇄metadata 环）
  src/metadata/paleoprojectstore.cpp
  src/metadata/paleoprojectfile.cpp
  src/metadata/layermanifest.cpp
  src/metadata/releasestore.cpp
  src/metadata/mapversionstore.cpp                  # 版本/发布状态机落表（meta sqlite）
  src/metadata/layouttemplatestore.cpp              # 版式模板库语义索引（方向 25；catalog 存内容）
  src/metadata/metastore.cpp                        # project.sqlite user_version 门
  src/metadata/constraintstore.cpp                   # 约束 GPKG 持久化（#1027：io→metadata）
  src/catalog/frameworkstore.cpp                    # 方向28：格架落库（catalog 资产 + 受管版本）
  src/catalog/sourcesinkstore.cpp                   # 源汇系统受管 GPKG 落库与矢量导出
  src/catalog/sourcesinkstore_export.cpp            # 源汇系统矢量导出（GPKG / SHP / GeoJSON）
  src/metadata/wellsitingstore.cpp                  # 方向34：布井方案集单行文档表
  src/metadata/projectlock.cpp                      # 两实例同开一工程写互斥（QLockFile）
  src/metadata/processprobe.cpp                     # 方向81：锁持有者 pid 存活探测 + 同机判据（Qt 陈旧锁回收兜底）
)
target_link_libraries(paleo_store_obj PUBLIC paleo_deps paleo_domain)

# ---- QGIS 封装层 ----
add_library(paleo_qgis_map INTERFACE)
add_library(paleo_qgis_map_obj OBJECT
  # P7：map/core；edit/layout 见 extra-domain-mapping.cmake
  src/qgis/paleomapfacies.cpp
  src/qgis/provisionalvector.cpp
  src/qgis/paleomapsource.cpp
  src/qgis/mappingartifactwriter.cpp
  src/qgis/seismicwellcalibration.cpp
  src/qgis/factorwellcoordinates.cpp
  src/qgis/qgisruntime.cpp
  src/qgis/qgisinitwatchdog.cpp                      # #872：Windows 初始化分步看门狗（仅 PALEO_QGIS_INIT_TRACE）
  src/qgis/qgisprojectservice.cpp
  src/qgis/qgisprojectservice_async.cpp
  src/qgis/qgisprojectservice_map.cpp
  src/qgis/projectmapreference.cpp
  src/qgis/onlinebasemap.cpp
  src/qgis/qgislayerservice.cpp
  src/qgis/layerassetlink.cpp
  src/qgis/layerassetlink.h
  src/qgis/frozenconstraintidw.cpp
  src/qgis/frozenconstraintidw.h
  src/qgis/layereditrollback.h  # P7：map<-edit 窄回滚接口，打断环
  src/qgis/samplepointstyle.h  # P7：井点标注属 map
  src/qgis/standardelements_text.cpp
  src/qgis/standardelements_text.h
  src/qgis/faciespartitionstate.cpp
  src/qgis/faciespartitionstate.h
  src/qgis/faciespartitionvalidation.cpp
  src/qgis/faciespartitionvalidation.h
  src/qgis/mappingfeatureidentity.h
  src/qgis/qgislayerservice_presentation.cpp
  src/qgis/qgisprocessingservice.cpp
  src/qgis/qgisstyleservice.cpp
  src/qgis/seismicclusterstyle.cpp
  src/qgis/seismicclusterpatches.cpp
  src/qgis/seismicpatchassignment.cpp
  src/qgis/geopatterns.cpp                           # 方向31：地质符号语义注册表（花纹/线型词表 + 符号构造）
  src/qgis/semanticlegend.cpp                        # 方向31：语义图例自动生成（渲染器类目→swatch+词面，增删/renderer 联动）
  src/qgis/dataexportwriter.cpp
  src/qgis/manifestprojection.cpp
  src/qgis/factorstylewriter.cpp                    # m2(B)：单因素色带 .qml 落盘
  src/qgis/factorcontour.cpp                        # m2(B)：等值线 GDAL C API
  src/qgis/qgislayerprofile.cpp                     # 页面档案：QgsMapThemeCollection 封装 + 组档案表
  src/qgis/qgislabelzorder.cpp                      # 标注随图层 z 序：给每层钉 rendering/labelsWithLayer（vendored QGIS 补丁）
  src/qgis/qgislayerorganizer.cpp                   # 图层树布局器：00_Data 置顶共享 + 层位组 + 组秩归位
  src/qgis/wktlineparts.cpp
  src/qgis/wktlineparts.h
  src/qgis/facieslayerops.cpp
  src/qgis/facieslayerops.h
  src/qgis/workflowlayerops.cpp
  src/qgis/workflowlayerops.h
  src/qgis/mappingjobops.cpp
  src/qgis/mappingjobops.h
  src/qgis/constraintdataops.cpp
  src/qgis/constraintdataops.h
  src/qgis/mappingimpactops.cpp
  src/qgis/mappingimpactops.h
  src/qgis/mapversionlayerops.cpp
  src/qgis/mapversionlayerops.h
  src/qgis/mappingeditops.cpp
  src/qgis/mappingeditops.h
  src/qgis/constraintlayerops.cpp
  src/qgis/constraintlayerops.h
  src/qgis/mappingstyleops.cpp
  src/qgis/mappingstyleops.h
  src/qgis/faciesanalysisops.cpp
  src/qgis/faciesanalysisops.h
  src/qgis/mappingevidenceops.cpp
  src/qgis/mappingevidenceops.h
  src/qgis/maplinkiface.h
  src/qgis/mapselectionlink.cpp
  src/qgis/mapselectionlink.h
  src/qgis/evidencemapiface.cpp
  src/qgis/evidencemapiface.h
  src/qgis/sourcesinkbridge.cpp
  src/qgis/sourcesinkbridge.h
  src/qgis/agentmapdisplayiface.h
  src/qgis/compositionlayerops.cpp
  src/qgis/compositionlayerops.h
  src/qgis/factorjobops.cpp
  src/qgis/factorjobops.h
  src/qgis/geostatjobops.cpp
  src/qgis/geostatjobops.h
  src/qgis/mappinglocalgrid.cpp
  src/qgis/mappinglocalgrid.h
  src/qgis/projectscope.cpp                        # 工程级 UI 状态作用域键（视图层不直连 qgsproject.h）
  src/qgis/previewrasteranalysis.cpp                # P2 D2.2/D5.x 预览栅格分析（统计/拉伸/直方图/剖面/极值）
  src/qgis/previewidentify.cpp                      # P2 D7 identify 查询核心（空间索引缓存+栅格插值）
  src/qgis/previewrendercache.cpp                   # P2 D6.2/D6.6 渲染结果缓存（内存 LRU + QTemporaryDir PNG）
  src/qgis/wellattributestore.cpp
  src/qgis/geostatrasterio.cpp                      # algo-atom P2：geostat 适配器 CRS 句柄 + Float32 写口
  src/qgis/commandlocatorentry.h
  src/qgis/layervocabulary.h
  src/qgis/mappingreferenceloader.h
  src/qgis/qgisdeferreddelete.h
  src/qgis/referenceview.h
)
target_link_libraries(paleo_qgis_map_obj PUBLIC paleo_deps paleo_store paleo_algorithms paleo_algorithms_qgs paleo_io paleo_services_runtime)
# qgis_core 的 qgsapplication.h 继承 QApplication（Qt6::Widgets），但无 qgis_gui；
# 仅 qgisruntime/qgisprocessingservice/frozenconstraintidw 三个 .cpp 需该头文件，保持 PRIVATE 不外泄。
target_link_libraries(paleo_qgis_map_obj PRIVATE Qt6::Widgets)

# PR-1.3：GUI-dependent QGIS wrappers (canvas, map tools, dialogs, live styling).
add_library(paleo_qgis_gui INTERFACE)
add_library(paleo_qgis_gui_obj OBJECT
  src/qgis/wellpointnavigation.cpp
  src/qgis/basemaplayer.cpp
  src/qgis/qgiscanvascontroller.cpp
  src/qgis/qgiscanvasnavigation.cpp
  src/qgis/qgiscanvasnavigation.h
  src/qgis/clusterpatchpicker.cpp
  src/qgis/qgisauxiliarylayerhelper.cpp             # 图层控制栏与统一辅助/参考图层引入封装
  src/qgis/qgisauxiliarylayerhelper_paleomap.cpp    # 古地理图可编辑矢量层定位/解锁封装
  src/qgis/qgisauxiliarylayerhelper.h
  src/qgis/qgisnativelayerops.cpp                   # 原生图层属性对话框、样式剪贴板、过滤、CRS、编辑与右键菜单封装
  src/qgis/qgisnativelayerops.h
  src/qgis/qgislivelayerstylingwidget.cpp           # 非模态实时图层样式面板（符号化/标注/样式管理）
  src/qgis/qgislivelayerstylingwidget.h
  src/qgis/spatialcompanionlayerregistry.cpp        # 伴生空间足迹→真实矢量参考层注册表
  src/qgis/spatialcompanionlayerregistry.h
  src/qgis/previewmapcanvas.cpp                     # P2 D1.1 预览画布封装（私有层容器+CRS+历史栈+渐进渲染）
  src/qgis/map2dviewhost.cpp
  src/qgis/map2dviewhost_layertree.cpp
  src/qgis/map2dviewhost_tools.cpp
  src/qgis/map2dviewhost.h
  src/qgis/sourcesinklayerops.cpp
  src/qgis/sourcesinklayerops.h
  src/qgis/sourcesinkguihooks.cpp
  src/qgis/sourcesinkrotationedit.cpp
  src/qgis/sourcesinkrotationedit.h
  src/qgis/sourcesinknativesession.cpp
  src/qgis/sourcesinknativesession.h
  src/qgis/sourcesinkfaciesimport.cpp
  src/qgis/sourcesinkfaciesimport.h
  src/qgis/maplinkops.cpp
  src/qgis/maplinkops.h
  src/qgis/qgisuiutils.cpp
  src/qgis/qgisuiutils.h
  src/qgis/dashboardsurveymap.cpp                   # PW-004 看板工区地图 QGIS 面（自 ui 收口）
  src/qgis/mappingreferencecanvas.cpp
  src/qgis/previewmaptools.cpp                      # P2 D1.2 预览工具注册表（量测/identify/剖面线）
  src/qgis/identifytool.cpp                         # 主画布识别浏览（经 IdentifyPresenter 驱动视图弹层）
  src/qgis/seismicsectiontool.cpp
  src/qgis/collapsiblegroup.cpp                     # 可折叠分组封装（ui 不直连 QgsCollapsibleGroupBox）
  src/qgis/qgisruntime_gui.cpp
  src/qgis/qgisruntime_gui.h
  src/qgis/qgisprocessingdialog.cpp
  src/qgis/qgisprocessingdialog.h
  src/qgis/projectmapreference_canvas.cpp
  src/qgis/projectmapreference_canvas.h
  src/qgis/onlinebasemap_canvas.cpp
  src/qgis/onlinebasemap_canvas.h
  src/qgis/layoutpreview.cpp
  src/qgis/layoutpreview.h
  src/qgis/sourcesinkfeatureeditutils.cpp
  src/qgis/sourcesinkfeatureeditutils.h
)
target_include_directories(paleo_qgis_gui_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_qgis_gui_obj PUBLIC paleo_qgis_map_obj paleo_ui_deps)

# P7：兼容旧链接名的 INTERFACE 伞
add_library(paleo_qgis INTERFACE)
target_link_libraries(paleo_qgis INTERFACE paleo_qgis_map paleo_qgis_gui) # #483 qgislayerservice→ErrorHub
if(WIN32)
  # #872 看门狗：EnumProcessModules/GetModuleInformation（PSAPI_VERSION=1 时不在 kernel32）。
  target_link_libraries(paleo_qgis_map_obj PRIVATE psapi)
endif()

# QGIS 4.2.2 original attribute table dialog, embedded with a small app host.
# App-only source is vendored because libqgis_app requires a QgisApp singleton.
# Core5Compat 已在 cmake/paleo-dependencies.cmake 顶部 find_package(Qt6 REQUIRED ...) 里一并 REQUIRED，此处不再重复探测。
add_library(paleo_qgis_attribute_table INTERFACE)
add_library(paleo_qgis_attribute_table_obj OBJECT
  vendor/qgis_attribute_table/qgsattributetabledialog.cpp
  vendor/qgis_attribute_table/qgsattributetabledialog.h
  vendor/qgis_attribute_table/qgsclipboard.cpp
  vendor/qgis_attribute_table/qgsclipboard.h
  vendor/qgis_attribute_table/qgsdelattrdialog.cpp
  vendor/qgis_attribute_table/qgsdelattrdialog.h
  src/qgis/nativeattributetablehost.cpp
  src/qgis/nativeattributetablehost.h)
target_include_directories(paleo_qgis_attribute_table_obj PUBLIC
  ${CMAKE_SOURCE_DIR}/vendor/qgis_attribute_table
  ${CMAKE_SOURCE_DIR}/src/qgis
  ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_qgis_attribute_table_obj PUBLIC paleo_qgis_gui_obj paleo_qgis_edit_obj Qt6::Core5Compat)

# QGIS 4.2.3 original vector editing tools (GPL-2.0-or-later), embedded through
# the QgisApp shim in src/qgis/nativeeditinghost.cpp. App-only sources are
# vendored because libqgis_app requires the QgisApp singleton; see
# vendor/qgis_editing/README.md for the exact upstream file list and every
# embedding change. Our shim/host sources live here too so the vendored tools
# never leak into other modules.
add_library(paleo_qgis_editing INTERFACE)
add_library(paleo_qgis_editing_obj OBJECT
  vendor/qgis_editing/qgisapp.h  # AUTOMOC: shim Q_OBJECT has no same-named cpp
  vendor/qgis_editing/maptools/qgsavoidintersectionsoperation.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshapecircle2points.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshapecircle2tangentspoint.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshapecircle3points.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshapecircle3tangents.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshapecircleabstract.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshapecirclecenterpoint.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshapecircularstringabstract.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshapecircularstringradius.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshapeellipseabstract.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshapeellipsecenter2points.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshapeellipsecenterpoint.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshapeellipseextent.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshapeellipsefoci.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshaperectangle3points.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshaperectangleabstract.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshaperectanglecenter.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshaperectangleextent.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshaperegularpolygon2points.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshaperegularpolygonabstract.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshaperegularpolygoncentercorner.cpp
  vendor/qgis_editing/maptools/qgsmaptoolshaperegularpolygoncenterpoint.cpp
  vendor/qgis_editing/vertextool/qgslockedfeature.cpp
  vendor/qgis_editing/vertextool/qgsvertexeditor.cpp
  vendor/qgis_editing/vertextool/qgsvertextool.cpp
  vendor/qgis_editing/qgsmaptooladdpart.cpp
  vendor/qgis_editing/qgsmaptooladdring.cpp
  vendor/qgis_editing/qgsmaptooldeletepart.cpp
  vendor/qgis_editing/qgsmaptooldeletering.cpp
  vendor/qgis_editing/qgsmaptoolfillring.cpp
  vendor/qgis_editing/qgsmaptoolmovefeature.cpp
  vendor/qgis_editing/qgsmaptooloffsetcurve.cpp
  vendor/qgis_editing/qgsmaptoolreshape.cpp
  vendor/qgis_editing/qgsmaptoolreverseline.cpp
  vendor/qgis_editing/qgsmaptoolrotatefeature.cpp
  vendor/qgis_editing/qgsmaptoolscalefeature.cpp
  vendor/qgis_editing/qgsmaptoolsimplify.cpp
  vendor/qgis_editing/qgsmaptoolsplitfeatures.cpp
  vendor/qgis_editing/qgsmaptoolsplitparts.cpp
  vendor/qgis_editing/qgsmaptooltrimextendfeature.cpp
  vendor/qgis_editing/qgsmergeattributesdialog.cpp
  src/qgis/nativelayertools.cpp
  src/qgis/nativelayertools.h
  src/qgis/nativeeditinghost.cpp
  src/qgis/nativeeditinghost.h
  src/qgis/nativeedittools.cpp
  src/qgis/nativeedittools.h
  src/qgis/editgesturejournal.cpp
  src/qgis/editgesturejournal.h)
target_include_directories(paleo_qgis_editing_obj PUBLIC
  ${CMAKE_SOURCE_DIR}/vendor/qgis_editing
  ${CMAKE_SOURCE_DIR}/vendor/qgis_editing/maptools
  ${CMAKE_SOURCE_DIR}/vendor/qgis_editing/vertextool
  ${CMAKE_SOURCE_DIR}/src/qgis
  ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_qgis_editing_obj PUBLIC paleo_qgis_gui_obj paleo_qgis_edit_obj paleo_qgis_attribute_table_obj Qt6::Core5Compat)


# #1027：纯格式解析/字节读写子库。这里不放 catalog/metadata 持久化、
# DataImportService 编排、缓存索引或 areamodel；那些消费者继续留在 paleo_io，
# 由 paleo_io PUBLIC 依赖本子库。历史核心源随 target 定义保留在本文件；
# 并行方向挂点文件仍登记在对应 extra-*.cmake。
add_library(paleo_io_parse INTERFACE)
add_library(paleo_io_parse_obj OBJECT
  src/io/boundedread.h
  src/io/dlisparser.h
  src/io/dlisparser.cpp
  src/io/ioerrors_internal.h
  src/io/lasdoc.h
  src/io/lasparser.h
  src/io/lasparser.cpp
  src/io/lisparser.h
  src/io/lisparser.cpp
  src/io/parserissues_internal.h
  src/io/recordchecksum.h
  src/io/sourceprobe.h
  src/io/sourceprobe.cpp
  src/io/wellcompositexml.h
  src/io/wellcompositexml.cpp
  src/io/wellfileparsers.h
  src/io/wellfileparsers.cpp
  src/io/welllogread.h
  src/io/welllogread.cpp
  src/io/sattrio.cpp                                # #1027 批3：SATR/SATV 属性容器读写（纯字节格式）
  src/io/geojsonaffine.cpp                          # #1027 批3：GeoJSON 仿射变换读写（纯 Qt）
)
target_include_directories(paleo_io_parse_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_io_parse_obj PUBLIC paleo_qt_core paleo_domain_obj PRIVATE ZLIB::ZLIB)
target_compile_definitions(paleo_io_parse_obj PRIVATE PALEO_HAVE_ZLIB=1)

# paleo_io is assembled directly as a SHARED runtime library in cmake/paleo-core-shared.cmake (PR-4.3).
add_library(paleo_io_obj OBJECT
  src/io/projectcopy.cpp
  src/io/projectcopylayers.cpp
  src/io/areamodelpublication.cpp
  src/io/nativesourcesnapshot.cpp
  src/io/sourcefingerprint.cpp
  src/io/dataimportservice.cpp                      # 方向57：生命周期 + 入口 wrapper
  src/io/dataimport_session.cpp                     # 方向57：会话/登记基座（plan/RAW/commit 面）
  src/io/dataimport_file.cpp                        # 方向57：单文件导入编排（importOneFile 壳+分派）
  src/io/dataimport_wells.cpp                       # 方向57：井族分支（well_head/log/tops/deviation）
  src/io/dataimport_geodata.cpp                     # 方向57：地物族分支（horizon/seismic/辅助参考）
  src/io/dataimport_folder.cpp                      # 方向57：文件夹导入/预览/plan 执行面
  src/io/dataimport_pyramids.cpp                    # 方向57：栅格金字塔/概览族
  src/io/dataimport_document.cpp                    # 外链源重定位（relocateVersionSource）
  src/io/wellsitinglayerstore.cpp
  src/io/horizonbinner.cpp                          # horizon scatter -> binned time raster
  src/io/attrgridout.cpp                            # goal/attr-volume：时间切片属性网格 → 地理参考 GeoTIFF
  src/io/ingestplan.cpp                             # C 包：纯 plan + 幂等执行器
  src/io/paleomapfiles.cpp                          # 古地理图文件族发现/复制（自 services 下沉，削 io⇄services 环）
)
target_link_libraries(paleo_io_obj PUBLIC paleo_deps paleo_domain paleo_seismic_sbm_facade paleo_store_obj paleo_algorithms paleo_io_parse) # #984：attrgridout/horizonbinner/faciescoveragereader 显式声明 algorithms 依赖

add_library(paleo_services_hostcontext INTERFACE)
add_library(paleo_services_hostcontext_obj OBJECT src/services/hostcallcontext.cpp)
target_include_directories(paleo_services_hostcontext_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_services_hostcontext_obj PUBLIC Qt6::Core)

add_library(paleo_services_artifactreader INTERFACE)
add_library(paleo_services_artifactreader_obj OBJECT src/services/authenticatedartifactreader.cpp)
target_include_directories(paleo_services_artifactreader_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_services_artifactreader_obj PUBLIC Qt6::Core)

add_library(paleo_services_core INTERFACE)
add_library(paleo_services_core_obj OBJECT
  # P5：services 核心壳（projectdata/algorithmspec/datagraph 等）；功能源已迁各 paleo_services_*
  # P4：seismic*/preview* → paleo_services_{seismic,preview}
  src/services/documentsourceprobe.cpp
  src/services/documentrelationresolver.cpp
  src/services/timedepthdependencies.cpp
  src/services/datagraph_layout.cpp
  src/services/dataexport.cpp
  src/services/datagraph.cpp
  src/services/frozenrasterinput.cpp
  src/services/algorithmportcontract.cpp            # 端口类型/基数/显式语义兼容
  # 能力目录（引用 AlgorithmSpec，不复制默认值）
  src/services/nativerunners.cpp                    # algo-atom：hztrack 等 services 侧 native 包装
  # D1/D2 异步任务框架
  # 同步测试执行器（与生产终态同一入口）
  # 方向20：统一三段式 JobRunner（作业框架）
  # 致命信号 fd 落盘 + .running 旗标
  src/services/frameworkservice.cpp                 # 方向28：格架读侧门面 + 建议/诊断编排
  # goal/perf-systematize 簇1：启动分段仪表
  src/services/operationretention.cpp
  src/services/storagegovernance.cpp
  src/services/cataloghealth.cpp                    # 方向30：工区资产体检（快速面 + 外链 SHA 复验）
  # 方向64（方向76 合流后唯一实现）：统一错误通道（去重/聚合/环形历史）
  src/services/imagelod.cpp                         # 方向79：图片道装载 LOD（缩略两级 + EXIF + 原图 LRU）
  src/services/evidenceindex.cpp                    # G08/G12：证据反向索引（可重建检索结构，非第二事实源）
)
target_link_libraries(paleo_services_core_obj PUBLIC paleo_deps paleo_io_obj paleo_domain paleo_seismic_sbm_facade paleo_store_obj paleo_algorithms paleo_services_hostcontext_obj paleo_services_artifactreader_obj)

# P5：兼容旧链接名的 INTERFACE 伞
add_library(paleo_services INTERFACE)
target_link_libraries(paleo_services INTERFACE paleo_services_core)
# #984：paleo_ai（功能层，定义于 paleo-dependencies.cmake）直接 include services/* 契约头
# （artifactversioncapability/capabilityspec 等），去伞化后仅链接精确消费的 services 子库
# （services 不依赖 ai，无环）。
target_link_libraries(paleo_ai_obj PUBLIC paleo_services_seismic_obj paleo_services_well_obj paleo_services_capability paleo_services_preview_obj paleo_services_projectdata_obj paleo_services_pythonruntime)
