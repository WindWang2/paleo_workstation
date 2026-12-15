# E8-1：paleo_ui_wellsection —— 连井剖面 + 地层对比中央视图（方案 B）生产 STATIC 切分。
# 只改 CMake 归属，不挪 src/ui/wellsection/** / pages/stratigraphysectionview* 目录。
# 语义对照：复制 paleo_ui_seismic / paleo_ui_theme 的「主库 PUBLIC 链子库」模式；
# **不要**套用 paleo_batchjobpanel「故意不进 app」的实验旁路。
# 依据：docs/planning/E8_PALEO_UI_WELLSECTION_RFC.md（#1189）；前置 E8-0b（#1192）。
#
# 失败排查（E10 精神）：若 configure/链接后 wellsection 符号缺失或增量仍整库重链 paleo_ui，
# 下一条命令（在构建目录）：
#   ninja -t explain paleo_ui_wellsection
#   ninja -t targets all | rg 'paleo_ui_(wellsection|theme|icons|notify|patterns|seismic)'
#   nm -C libpaleo_ui_icons.a | rg 'PaleoIcons::'
#   nm -C libpaleo_ui_notify.a | rg 'PaleoNotify::'
#   nm -C libpaleo_ui_patterns.a | rg 'PatternCatalog::'
#   python tools/check_module_sources.py --check
#   python tools/check_layering.py --link-audit
# 核对 W/E/M/D 挂点是否仍有 wellsection*|stratigraphysectionview* 漏挂在裸 paleo_ui；
# Icons/Notify/PatternCatalog 缺失则先查 E8-0b 公共小件是否进入链接闭包。

add_library(paleo_ui_wellsection STATIC)

target_sources(paleo_ui_wellsection PRIVATE
  # ---- W 原 extra-wellsection.cmake（paleomainwindow_wellsection 留 paleo_ui）----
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
  # ---- E 原 extra-section-horizons.cmake（C2a 曾明确把本 TU 留 paleo_ui；E8-1 并入子库）----
  src/ui/wellsection/wellsection_horizons.cpp
  # ---- M 原 extra-m2-agent-wellsection-display-atoms.cmake（adapter/主窗粘合留 paleo_ui）----
  src/ui/wellsection/wellsection_agentdisplay.h
  src/ui/wellsection/wellsection_agentdisplay.cpp
  src/ui/wellsection/wellsection_agentdisplay_ops.cpp
  src/ui/wellsection/wellsection_agentdisplay_inspect.cpp
  # ---- D 原 extra-data-service.cmake（stratigraphypage* 页壳留 paleo_ui）----
  src/ui/pages/stratigraphysectionview.cpp
  src/ui/pages/stratigraphysectionview.h
  src/ui/pages/stratigraphysectionview_overlay.cpp
  src/ui/pages/stratigraphysectionview_links.cpp
)

# 显式挂常见 Q_OBJECT 头，避免 AUTOMOC 漏扫（与 C2a / agent 头挂法一致）。
target_sources(paleo_ui_wellsection PRIVATE
  src/ui/wellsection/wellsectionscene.h
  src/ui/wellsection/wellsectionpanel.h
  src/ui/wellsection/fencewidget.h
  src/ui/wellsection/wellsectiondialogs.h
)


# P2g：从 paleo_ui 吸干的 wellsection agent adapter + 壳粘合
target_sources(paleo_ui_wellsection PRIVATE
  src/ui/agentwellsectiondisplayadapter.cpp
  src/ui/agentwellsectiondisplayadapter.h
  src/ui/agentwellsectiondisplayadapter_ops.cpp
  src/ui/paleomainwindow_agent_wellsectiondisplay.cpp
  src/ui/paleomainwindow_wellsection.cpp
)
target_include_directories(paleo_ui_wellsection PUBLIC ${CMAKE_SOURCE_DIR}/src)

# 链接：公共小件（E8-0b）+ 下层功能层。禁止链回 paleo_ui（防环）。
# 跨域地震头（colormap/horizons）均为 inline / 无 Q_OBJECT → 无需链 paleo_ui_seismic。
# paleo_linkage：fence/panel 引用 SelectionContext（非 inline）。
target_link_libraries(paleo_ui_wellsection
  PUBLIC
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_patterns
    paleo_ui_deps
    paleo_services
    paleo_domain
    paleo_store
    paleo_workflow
    paleo_linkage
)

# 生产切分：子库必须进入应用链接闭包（经 paleo_ui → paleo_app）。
target_link_libraries(paleo_ui PUBLIC paleo_ui_wellsection)

# ---- 静态库符号环：paleo_ui_wellsection ⇄ paleo_ui（壳侧粘合）----
# Icons/Notify/PatternCatalog/Theme 已迁公共子库（E8-0b + C2a-theme）：C3/E8-2 只链
# paleo_ui_wellsection 即可经 PUBLIC 传递解析。此处 RESCAN 覆盖「paleo_ui 主窗/agent
# 适配器/页壳 ⇄ wellsection 符号」的剩余静态环。不写
# target_link_libraries(paleo_ui_wellsection ... paleo_ui)，CMake 目标图无环。
# 只挂在 paleo_ui 上；挂到子库会触发「SOURCES 依赖自身」。
# MSVC / 部分生成器不支持 LINK_GROUP:RESCAN：CMake 会在 Generate 阶段硬失败，
# 而非“退化为普通罗列”。仅在探测到支持时挂接；MSVC 靠已有 PUBLIC 子库边 +
# 链接器多遍扫描习惯覆盖剩余静态环（与 Linux ld.bfd RESCAN 同目的）。
if(CMAKE_CXX_LINK_GROUP_USING_RESCAN_SUPPORTED)
  set_property(TARGET paleo_ui APPEND PROPERTY INTERFACE_LINK_LIBRARIES
    "$<LINK_GROUP:RESCAN,$<TARGET_FILE:paleo_ui>,$<TARGET_FILE:paleo_ui_wellsection>>")
endif()
