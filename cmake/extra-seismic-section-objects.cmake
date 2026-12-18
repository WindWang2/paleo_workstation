# 地震剖面数据对象（domain/metadata/workflow/qgis/ui_seismic/ui/app + 4 tests）
target_sources(paleo_domain PRIVATE
  src/domain/seismic/seismicsectionobject.cpp
)

target_sources(paleo_store PRIVATE
  src/metadata/seismicsectionobjectstore.cpp
)

target_sources(paleo_workflow_seismic PRIVATE
  src/workflow/seismicsectionobjectcontroller.h
  src/workflow/seismicsectionobjectcontroller.cpp
)

target_sources(paleo_qgis_map PRIVATE
  src/qgis/seismicsectionmapoverlay.h
  src/qgis/seismicsectionmapoverlay.cpp
)

target_sources(paleo_ui_seismic PRIVATE
  src/ui/seismicsection/seismicsectionobjectdialogs.h
  src/ui/seismicsection/seismicsectionobjectdialogs.cpp
  src/ui/seismicsection/seismicsectionobjectpanel.h
  src/ui/seismicsection/seismicsectionobjectpanel.cpp
)

target_sources(paleo_ui_shell PRIVATE
  # paleo_ui_source_reason: 主窗成员函数，主窗在主库
  src/ui/paleomainwindow_sectionobjects.cpp
)

target_sources(paleo_app PRIVATE
  src/app/seismicsectionobjectwiring.cpp
)

add_paleo_test(tst_seismicsectionobject
  LIBS paleo_domain
  MODULE domain
)

add_paleo_test(tst_seismicsectionobjectstore
  LIBS paleo_store paleo_domain
  MODULE metadata
)

add_paleo_test(tst_seismicsectionobjectcontroller
  LIBS paleo_workflow_seismic paleo_store paleo_domain
  MODULE workflow
)

add_paleo_test(tst_seismicsectionobjectui
  LIBS paleo_ui_seismic paleo_qgis_map paleo_workflow_seismic paleo_store paleo_domain
  MODULE ui_seismic
)
