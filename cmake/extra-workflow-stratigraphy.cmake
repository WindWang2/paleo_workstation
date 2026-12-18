# E7 第一刀：paleo_workflow_stratigraphy —— 对比组（stratigraphy*）生产 STATIC 切分。
# 只改 CMake 归属，不挪 src/workflow/stratigraphy* 目录；不改产品行为。
# 语义对照：复制 paleo_workflow_{results,tile,unitonnx} 的「子库只链下层 → 主库
# PUBLIC 链子库」模式；**不要**套用 paleo_batchqueue「故意不进 app」的实验旁路。
# 依据：docs/planning/E7_WORKFLOW_SPLIT_RFC.md（#1190）。
#
# 失败排查（E10 精神）：若 configure/链接后对比组符号缺失或增量仍整库重链 paleo_workflow，
# 下一条命令（在构建目录）：
#   ninja -t explain paleo_workflow_stratigraphy
#   ninja -t targets all | rg 'paleo_workflow_stratigraphy'
#   python tools/check_module_sources.py --check
#   python tools/check_layering.py --link-audit
# 核对挂点是否仍有 stratigraphy*workflow|webadapter|sectionlinks|geometry 漏挂在裸 paleo_workflow。

add_library(paleo_workflow_stratigraphy STATIC)

target_sources(paleo_workflow_stratigraphy PRIVATE
  # ---- A 原 extra-data-service.cmake ----
  src/workflow/stratigraphyworkflow.cpp
  src/workflow/stratigraphyworkflow_edit.cpp
  src/workflow/stratigraphyworkflow_versions.cpp
  src/workflow/stratigraphygeometry.cpp
  src/workflow/stratigraphyworkflow_settings.cpp
  src/workflow/stratigraphyworkflow_templates.cpp
  src/workflow/stratigraphyworkflow_preview.cpp
  # ---- B 原 extra-stratigraphy-web.cmake ----
  src/workflow/stratigraphywebadapter.cpp
  src/workflow/stratigraphywebadapter_anchor.cpp
  src/workflow/stratigraphysectionlinks.cpp
  src/workflow/stratigraphywebworkflow.cpp
  src/workflow/stratigraphyworkflow_web.cpp
  src/workflow/stratigraphyworkflow_seqref.cpp
  src/workflow/stratigraphyworkflow_sequence.cpp
  src/workflow/stratigraphyworkflow_crosswell.cpp
)

# 显式挂 Q_OBJECT 头，避免 AUTOMOC 漏扫（与 C2a / 既有 agent 头挂法一致）。
target_sources(paleo_workflow_stratigraphy PRIVATE
  src/workflow/stratigraphyworkflow.h
  src/workflow/stratigraphywebworkflow.h
)

target_sources(paleo_workflow_stratigraphy PRIVATE
  src/workflow/stratigraphywebadapter_internal.h
  src/workflow/stratigraphywebanchor.h
  src/workflow/stratigraphyworkflow_state.h
)
target_include_directories(paleo_workflow_stratigraphy PUBLIC ${CMAKE_SOURCE_DIR}/src)

# 子库只链下层：services / algorithms / io / store / domain / vendor。
# 禁止链回 paleo_workflow（防环；C2a PaleoTheme 教训）。
# paleo_domain：头/源 include domain/*；paleo_store：catalog/*；paleo_io：areamodel。
target_link_libraries(paleo_workflow_stratigraphy
  PUBLIC
    paleo_services_preview
    paleo_services_stratigraphy
    paleo_services_well
    paleo_algorithms
    paleo_io
    paleo_store
    paleo_domain
    Paleo::paleo_data_service
    Paleo::paleo_stratigraphy_service
    Qt6::Core
)

# 生产切分：主库 PUBLIC 链子库，经 paleo_ui → paleo_app 进入应用链接闭包。
target_link_libraries(paleo_workflow INTERFACE paleo_workflow_stratigraphy)
