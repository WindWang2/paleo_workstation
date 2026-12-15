# C2a：paleo_ui_seismic —— 地震域 UI（seismic3d + seismicsection）生产 STATIC 切分。
# 只改 CMake 归属，不挪 src/ui/seismic* 目录；壳侧 Agent/主窗粘合仍留 paleo_ui。
# 语义对照：复制 paleo_workflow_{results,tile,unitonnx} 的「主库 PUBLIC 链子库」模式；
# **不要**套用 paleo_batchjobpanel「故意不进 app」的实验旁路。
#
# 失败排查（E10 精神）：若 configure/链接后地震符号缺失或增量仍整库重链 paleo_ui，
# 下一条命令（在构建目录）：
#   ninja -t explain paleo_ui_seismic
#   ninja -t targets all | rg 'paleo_ui_(seismic|theme|notify|icons|patterns)'
#   nm -C libpaleo_ui_theme.a | rg 'PaleoTheme::'
#   nm -C libpaleo_ui_notify.a | rg 'PaleoNotify::'
#   python tools/check_module_sources.py --check
#   python tools/check_layering.py --link-audit
# 核对 A–I 挂点是否仍有 seismic3d|seismicsection 漏挂在裸 paleo_ui；
# Theme/Notify 缺失则先查 paleo_ui_theme / paleo_ui_notify 是否进入链接闭包。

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


# P2f：从 paleo_ui 吸干的 seismic/fault/agent adapter + 壳粘合
target_sources(paleo_ui_seismic PRIVATE
  src/ui/agentseismic3ddisplayadapter.cpp
  src/ui/agentseismic3ddisplayadapter.h
  src/ui/agentseismic3ddisplayadapter_apply.cpp
  src/ui/agentseismicdisplayadapter.cpp
  src/ui/dialogs/seismicclusterinterpretation.cpp
  src/ui/faults/faultmanagerpanel.cpp
  src/ui/paleomainwindow_agent_seismic3ddisplay.cpp
  src/ui/paleomainwindow_agent_seismicdisplay.cpp
  src/ui/paleomainwindow_faults.cpp
  src/ui/paleomainwindow_seismic.cpp
  src/ui/agentseismicdisplayadapter.h
  src/ui/dialogs/seismicclusterinterpretation.h
  src/ui/faults/faultmanagerpanel.h
)
target_include_directories(paleo_ui_seismic PUBLIC ${CMAKE_SOURCE_DIR}/src)

# 链接：对上游客体能 PRIVATE 尽量 PRIVATE；公共头若泄漏类型则 PUBLIC。
# 禁止链回 paleo_ui（防环）。paleo_services 已 PUBLIC 传递 domain/store/algorithms。
target_link_libraries(paleo_ui_seismic
  PUBLIC
    paleo_ui_theme
    paleo_ui_notify
    paleo_ui_deps
    paleo_services
    paleo_domain
    paleo_store
    paleo_workflow
)

# 生产切分：子库必须进入应用链接闭包（经 paleo_ui → paleo_app）。
target_link_libraries(paleo_ui PUBLIC paleo_ui_seismic)

# ---- 静态库符号环：paleo_ui_seismic ⇄ paleo_ui（壳侧粘合，非 Theme）----
# Theme/Notify 已迁 paleo_ui_theme / paleo_ui_notify（C2a-theme + E8-0b）：C3 只链
# paleo_ui_seismic 即可经 PUBLIC 传递解析 PaleoTheme/PaleoNotify。此处 RESCAN
# 仍保留，覆盖「paleo_ui 主窗/agent 适配器 ⇄ seismic 符号」的剩余静态环。不写
# target_link_libraries(paleo_ui_seismic ... paleo_ui)，CMake 目标图无环。
# 只挂在 paleo_ui 上；挂到 paleo_ui_seismic 会触发「SOURCES 依赖自身」。
# MSVC / 部分生成器不支持 LINK_GROUP:RESCAN：CMake 会在 Generate 阶段硬失败，
# 而非“退化为普通罗列”。仅在探测到支持时挂接；MSVC 靠已有 PUBLIC 子库边 +
# 链接器多遍扫描习惯覆盖剩余静态环（与 Linux ld.bfd RESCAN 同目的）。
if(CMAKE_CXX_LINK_GROUP_USING_RESCAN_SUPPORTED)
  set_property(TARGET paleo_ui APPEND PROPERTY INTERFACE_LINK_LIBRARIES
    "$<LINK_GROUP:RESCAN,$<TARGET_FILE:paleo_ui>,$<TARGET_FILE:paleo_ui_seismic>>")
endif()
