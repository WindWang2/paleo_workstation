# P6 地图版本保存保护与空间编辑增量历史。
target_sources(paleo_workflow PRIVATE
  src/workflow/mapediteventhistory.cpp)
# P2j：mapping UI 源已迁 paleo_ui_mapping
add_paleo_test(tst_p6_mapsave LIBS paleo_workflow paleo_ui)
