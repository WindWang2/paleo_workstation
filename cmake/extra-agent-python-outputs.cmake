# Versioned three-port output sets; host alone encodes PNG. Runtime/deploy stays QtCore.
target_sources(paleo_services_pythonanalysis_obj PRIVATE
  src/services/pythonimageoutput.cpp src/services/pythongeneratedoutputschema.cpp)
target_link_libraries(paleo_services_pythonanalysis_obj PRIVATE Qt6::Gui)
target_sources(paleo_services_core_obj PRIVATE )
# P3g：python workflow 源已迁 paleo_workflow_python
# tst_pythonimageoutput 已并入 extra-agent-python-generated.cmake 的 #980 第四十一批 runner。
option(PALEO_TEST_PYTHON_GENERATED_OUTPUTS_NATIVE "Register real SDK/Python three-port output acceptance" OFF)
if(PALEO_TEST_PYTHON_GENERATED_OUTPUTS_NATIVE)
  add_paleo_test(tst_pythongeneratedoutputs_native LIBS paleo_app_agentproviders Qt6::Concurrent Qt6::Gui)
endif()
option(PALEO_TEST_PI_GENERATED_OUTPUTS_NATIVE "Register actual Pi/Host/SDK/Python output acceptance" OFF)
if(PALEO_TEST_PI_GENERATED_OUTPUTS_NATIVE)
  add_paleo_test(tst_pigeneratedoutputs_native LIBS paleo_app_agentproviders Qt6::Concurrent Qt6::Gui Qt6::Network)
  if(WIN32)
    # AppContainer creates its ephemeral profile in the real per-user registry.
    set_property(TEST tst_pigeneratedoutputs_native APPEND PROPERTY
      ENVIRONMENT_MODIFICATION "PALEO_TEST_REGISTRY_HIVE=set:native")
  endif()
endif()
