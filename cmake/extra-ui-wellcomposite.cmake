# P2：paleo_ui_wellcomposite —— 单井综合柱状图 UI 生产 STATIC 切分。
# 只改 CMake 归属，不挪 src/ui/wellcomposite/** 目录；壳侧主窗粘合仍留 paleo_ui。
# patterncatalog/trackpatterns 仍留 paleo_ui_patterns。

add_library(paleo_ui_wellcomposite STATIC)

target_sources(paleo_ui_wellcomposite PRIVATE
  # ---- 原 paleo-modules-ui.cmake ----
  src/ui/wellcomposite/wellcompositetrack.cpp
  src/ui/wellcomposite/trackcolumns.cpp
  src/ui/wellcomposite/trackcurves.cpp
  src/ui/wellcomposite/trackcompound.cpp
  src/ui/wellcomposite/wellcompositecanvas.cpp
  src/ui/wellcomposite/compositeheader.cpp
  src/ui/wellcomposite/compositebody.cpp
  src/ui/wellcomposite/wellcompositepanel.cpp
  src/ui/wellcomposite/panelsetup.cpp
  src/ui/wellcomposite/paneldata.cpp
  src/ui/wellcomposite/paneltracks.cpp
  src/ui/wellcomposite/panelfacieschrome.cpp
  src/ui/wellcomposite/paneldepth.cpp
  src/ui/wellcomposite/paneledit.cpp
  src/ui/wellcomposite/curveconfigdialog.cpp
  src/ui/wellcomposite/wellpositionlegendwidget.cpp
  # ---- 原 extra-wellcomposite.cmake ----
  src/ui/wellcomposite/panelpreviewchrome.cpp
  src/ui/wellcomposite/trackregistry.cpp
  src/ui/wellcomposite/trackops.cpp
  src/ui/wellcomposite/standardcurvetracks.cpp
  src/ui/wellcomposite/defaultlayout.cpp
  src/ui/wellcomposite/wellcompositestore.cpp
  src/ui/wellcomposite/hiddentrackbar.cpp
  src/ui/wellcomposite/trackconfigdialog.cpp
  src/ui/wellcomposite/depthtools.cpp
  src/ui/wellcomposite/intervalstatistics.cpp
  src/ui/wellcomposite/editstack.cpp
  src/ui/wellcomposite/editsession.cpp
  src/ui/wellcomposite/topseditor.cpp
  src/ui/wellcomposite/intervaleditor.cpp
  src/ui/wellcomposite/stratassignment.cpp
  src/ui/wellcomposite/chronostratcolors.cpp
  src/ui/wellcomposite/exportengine.cpp
  src/ui/wellcomposite/depthtransform.cpp
  src/ui/wellcomposite/multiwellview.cpp
  # ---- 原 extra-deepen-d / extra-data-service / extra-k2 ----
  src/ui/wellcomposite/derivedsink.cpp
  src/ui/wellcomposite/multiwellview_range.cpp
  src/ui/wellcomposite/panelagentdisplay.cpp
  src/ui/wellcomposite/panelagentdisplay_persist.cpp
)

target_sources(paleo_ui_wellcomposite PRIVATE
  src/ui/wellcomposite/editstack.h
  src/ui/wellcomposite/wellcompositepanel.h
  src/ui/wellcomposite/multiwellview.h
  src/ui/wellcomposite/stratassignment.h
  src/ui/wellcomposite/wellcompositecanvas.h
  src/ui/wellcomposite/derivedsink.h
  src/ui/wellcomposite/hiddentrackbar.h
  src/ui/wellcomposite/depthtools.h
  src/ui/wellcomposite/trackconfigdialog.h
  src/ui/wellcomposite/curveconfigdialog.h
  src/ui/wellcomposite/intervaleditor.h
  src/ui/wellcomposite/editsession.h
  src/ui/wellcomposite/wellpositionlegendwidget.h
)


# P4c：巨库吸干
target_sources(paleo_ui_wellcomposite PRIVATE
  src/ui/crossplot/crossplotpanel.cpp
  src/ui/welltops/welltopseditordialog.cpp
  src/ui/welltops/welltopsmergedialog.cpp
)
target_sources(paleo_ui_wellcomposite PRIVATE
  src/ui/crossplot/crossplotpanel.h
  src/ui/welltops/welltopseditordialog.h
  src/ui/welltops/welltopsmergedialog.h
)
target_include_directories(paleo_ui_wellcomposite PUBLIC ${CMAKE_SOURCE_DIR}/src)

target_link_libraries(paleo_ui_wellcomposite
  PUBLIC
    paleo_ui_common
    paleo_ui_theme
    paleo_ui_icons
    paleo_ui_notify
    paleo_ui_patterns
    paleo_ui_deps
    paleo_workflow_ops
    paleo_services_well
    paleo_services_preview
    paleo_domain
    paleo_store
    paleo_linkage
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_wellcomposite)

