# C2a：paleo_ui_seismic —— 地震域 UI（seismic3d + seismicsection）生产 STATIC 切分。
# 只改 CMake 归属，不挪 src/ui/seismic* 目录；壳侧 Agent/主窗粘合仍留 paleo_ui。
# 语义对照：复制 paleo_workflow_{results,tile,unitonnx} 的「主库 PUBLIC 链子库」模式；
# **不要**套用 paleo_batchjobpanel「故意不进 app」的实验旁路。
#
# 失败排查（E10 精神）：若 configure/链接后地震符号缺失或增量仍整库重链 paleo_ui，
# 下一条命令（在构建目录）：
#   ninja -t explain paleo_ui_seismic
#   ninja -t targets all | rg paleo_ui_seismic
#   python tools/check_module_sources.py --check
#   python tools/check_layering.py --link-audit
# 核对 A–I 挂点是否仍有 seismic3d|seismicsection 漏挂在裸 paleo_ui。

add_library(paleo_ui_seismic STATIC)

target_sources(paleo_ui_seismic PRIVATE
  # ---- A 原基座 paleo-modules-ui.cmake ----
  src/ui/seismic3d/seismiccameracontroller.cpp
  src/ui/seismic3d/seismicslicerenderer.cpp
  src/ui/seismic3d/volumeframerenderer.cpp
  src/ui/seismic3d/seismic3dviewportwidget.cpp
  src/ui/seismic3d/seismic3dviewportwidget_scene.cpp
  src/ui/seismic3d/seismic3dviewpanel.cpp
  src/ui/seismic3d/seismic3dviewpanel_volume.cpp
  src/ui/seismic3d/seismic3dviewpanel_sweep.cpp
  src/ui/seismicsection/seismicsectioncanvas.cpp
  src/ui/seismicsection/seismicsectiondockwidget.cpp
  # ---- B extra-seismic.cmake ----
  src/ui/seismic3d/seismic3dcolormap.cpp
  src/ui/seismic3d/seismic3dfallback.cpp
  src/ui/seismic3d/seismic3dtf.cpp
  src/ui/seismic3d/seismic3dtfeditor.cpp
  src/ui/seismic3d/horizonsurfacerenderer.cpp
  src/ui/seismicsection/seismicpickpanel.cpp
  src/ui/seismicsection/seismicattrpanel.cpp
  # ---- C extra-section-split.cmake ----
  src/ui/seismicsection/seismicsectiondock_setup.cpp
  src/ui/seismicsection/seismicsectiondock_bookmark.cpp
  src/ui/seismicsection/seismicsectiondock_attr.cpp
  src/ui/seismicsection/seismicsectiondock_interpret.cpp
  src/ui/seismicsection/seismicsectiondock_track.cpp
  src/ui/seismicsection/seismicsectiondock_wells.cpp
  src/ui/seismicsection/seismicsectiondock_inversion.cpp
  src/ui/seismicsection/seismicsectioncanvas_params.cpp
  src/ui/seismicsection/seismicsectioncanvas_nav.cpp
  src/ui/seismicsection/seismicsectioncanvas_render.cpp
  src/ui/seismicsection/seismicsectioncanvas_paint.cpp
  src/ui/seismicsection/seismicsectioncanvas_interact.cpp
  # ---- D extra-sections-alignment.cmake（壳侧 paleomainwindow_* 仍留 paleo_ui）----
  src/ui/seismicsection/timedepthalignmentdialog.cpp
  src/ui/seismicsection/sectionsetupdialog.cpp
  src/ui/seismicsection/sectionsetupdialog_order.cpp
  # ---- E extra-section-horizons.cmake（wellsection_horizons 仍留 paleo_ui）----
  src/ui/seismicsection/seismicsection_horizons.cpp
  src/ui/seismicsection/seismicsection_welltracks.cpp
  # ---- F extra-fault-surface.cmake ----
  src/ui/seismic3d/faultsurfacerenderer.cpp
  # ---- G extra-seismic-inversion.cmake ----
  src/ui/seismicsection/inversionpanel.cpp
  # ---- H extra-l2-agent-seismic-display-atoms.cmake（adapter/主窗粘合留 paleo_ui）----
  src/ui/seismicsection/seismicsectioncanvas_agent.cpp
  src/ui/seismicsection/seismicsection_agentdisplay.h
  src/ui/seismicsection/seismicsectiondock_agentdisplay.cpp
  # ---- I extra-m5-agent-seismic3d-display-atoms.cmake（adapter/主窗粘合留 paleo_ui）----
  src/ui/seismic3d/seismic3dviewpanel_agent.h
  src/ui/seismic3d/seismic3dviewpanel_agent.cpp
  src/ui/seismic3d/seismic3dviewpanel_agent_apply.cpp
  src/ui/seismic3d/seismic3dviewportwidget_agent.h
  src/ui/seismic3d/seismic3dviewportwidget_agent.cpp
  # ---- J 资源：shader 仅 3D 视口使用，随子库 AUTORCC ----
  resources/seismic_shaders.qrc
)

# 显式挂常见 Q_OBJECT 头，避免 AUTOMOC 漏扫（与既有 agent 头挂法一致）。
target_sources(paleo_ui_seismic PRIVATE
  src/ui/seismic3d/seismic3dfallback.h
  src/ui/seismic3d/seismic3dtfeditor.h
  src/ui/seismic3d/seismic3dviewpanel.h
  src/ui/seismic3d/seismic3dviewportwidget.h
  src/ui/seismicsection/inversionpanel.h
  src/ui/seismicsection/sectionsetupdialog.h
  src/ui/seismicsection/seismicattrpanel.h
  src/ui/seismicsection/seismicpickpanel.h
  src/ui/seismicsection/seismicsectioncanvas.h
  src/ui/seismicsection/seismicsectiondockwidget.h
  src/ui/seismicsection/timedepthalignmentdialog.h
)

target_include_directories(paleo_ui_seismic PUBLIC ${CMAKE_SOURCE_DIR}/src)

# 链接：对上游客体能 PRIVATE 尽量 PRIVATE；公共头若泄漏类型则 PUBLIC。
# 禁止链回 paleo_ui（防环）。paleo_services 已 PUBLIC 传递 domain/store/algorithms。
target_link_libraries(paleo_ui_seismic
  PUBLIC
    paleo_ui_deps
    paleo_services
    paleo_domain
    paleo_store
    paleo_workflow
)

# 生产切分：子库必须进入应用链接闭包（经 paleo_ui → paleo_app）。
target_link_libraries(paleo_ui PUBLIC paleo_ui_seismic)
