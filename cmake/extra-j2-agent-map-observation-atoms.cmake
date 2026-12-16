# J2：受管地图只读观测与空间证据原子（paleo.map_observation_schema /
# paleo.map_identify_features / paleo.map_feature_get / paleo.map_sample_raster）。
target_sources(paleo_ai PRIVATE
  src/ai/chat/mapobservationtools.cpp)
target_sources(paleo_workflow PRIVATE
  src/workflow/agentmapobservation.cpp
  src/workflow/aichattoolrunner_observation.cpp)
target_sources(paleo_qgis PRIVATE
  src/qgis/agentmapobservationadapter.cpp
  src/qgis/agentmapobservation_vector.cpp
  src/qgis/agentmapobservation_raster.cpp)
target_sources(paleo_app PRIVATE
  src/app/agentmapobservationwiring.cpp)

add_paleo_test(tst_j2_map_observation_atoms LIBS paleo_workflow paleo_qgis paleo_ai paleo_ui)
add_paleo_test(tst_j2_map_observation_pi_wire LIBS paleo_workflow paleo_qgis paleo_ai paleo_ui)
target_sources(tst_j2_map_observation_pi_wire PRIVATE src/app/agentmapobservationwiring.cpp)
if(PALEO_TEST_PI_NATIVE)
  target_compile_definitions(tst_j2_map_observation_pi_wire PRIVATE PALEO_TEST_PI_NATIVE=1)
endif()
