# Install the application and its assets. The portable packager adds the
# locked native closure and checks the relocated install tree.
include(GNUInstallDirs)

# 项目自身许可与第三方归属必须随安装树交付。
install(FILES LICENSE NOTICE.md docs/licensing.md
  DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses)

# 字体已嵌入程序；安装树同时保留可独立阅读的许可与来源清单。
install(FILES resources/fonts/OFL-IBMPlex.txt resources/fonts/OFL.txt
              resources/fonts/README.md resources/fonts/ibm-plex.lock.json
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/fonts)

# 静态编入 paleo 二进制的 vendored 源码不会出现在 PE/ELF 依赖闭包里；
# 其许可文本必须显式随安装树交付。无许可的 SBM/MAMCL 不在这里“补齐文本”，
# 由正式包闸门继续按未裁决组件拦截。
install(FILES vendor/segyio/License.md vendor/segyio/PATCHES.md
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/segyio)
install(FILES vendor/glm/copying.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/glm)
install(FILES vendor/qgis_attribute_table/COPYING
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/qgis_attribute_table)
install(FILES vendor/qgis_editing/COPYING
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/qgis_editing)
install(FILES vendor/licenses/embedded/zstd/LICENSE vendor/licenses/embedded/zstd/COPYING
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/zstd)

# SBM/Data_service 当前没有可核验再分发许可；这些文件不是授权替代品，
# 只是内部诊断包也必须携带的上游/修改证据。正式外发仍由 release gate 阻断。
install(FILES vendor/sbm/README.md vendor/sbm/PATCHES.md
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/sbm)
install(FILES vendor/Data_service/THIRD_PARTY_NOTICES.md
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/data-service)
install(FILES vendor/Data_service/vendor/delaunator/LICENSE
              vendor/Data_service/vendor/delaunator/NOTICE.txt
              vendor/Data_service/vendor/delaunator/THIRD-PARTY-NOTICES
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/delaunator)
install(FILES vendor/Data_service/vendor/paleo_io/NOTICE.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/paleo_io)

install(FILES vendor/licenses/README.md vendor/licenses/components.json
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses)
install(DIRECTORY vendor/licenses/mamcl
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses)

if(NOT WIN32)
  # 安装树只用 $ORIGIN 相对 RUNPATH：不把源码树/构建树绝对路径带进安装产物。
  # 构建树的 BUILD_RPATH（vendor 绝对路径）不受影响。
  set(_paleo_install_rpath
    "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}"
    "$ORIGIN/../lib")
  list(REMOVE_DUPLICATES _paleo_install_rpath)
  set_target_properties(paleo paleo_selfcheck paleo_data_snapshot_worker PROPERTIES
    INSTALL_RPATH "${_paleo_install_rpath}"
    INSTALL_RPATH_USE_LINK_PATH FALSE)
endif()

install(TARGETS paleo paleo_selfcheck
  RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(TARGETS paleo_data_snapshot_worker RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})

if(WIN32)
  install(FILES ${PALEO_WINDOWS_RUNTIME_DLLS} DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(TARGET paleo_freexl_runtime)
  get_target_property(_paleo_freexl_runtime paleo_freexl_runtime PALEO_RUNTIME_FILE)
  install(FILES "${_paleo_freexl_runtime}" DESTINATION ${CMAKE_INSTALL_BINDIR})
endif()

if(TARGET paleo_freexl_runtime)
  install(FILES vendor/Data_service/vendor/freexl/NOTICE.txt
    vendor/Data_service/vendor/freexl/LGPL-2.1.txt
    vendor/Data_service/vendor/freexl/spreadsheet_compat.patch
    vendor/Data_service/vendor/freexl/freexl-2.0.0/COPYING
    DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/freexl)
endif()

if(PALEO_HAVE_ORT)
  set(_paleo_ort_root "${PALEO_ORT_PREFIX}")
  if(NOT _paleo_ort_root OR NOT EXISTS "${_paleo_ort_root}")
    set(_paleo_ort_root "${CMAKE_SOURCE_DIR}/vendor/onnxruntime")
  endif()
  if(NOT WIN32)
    file(GLOB _paleo_ort_libs "${_paleo_ort_root}/lib/libonnxruntime*.so*")
    if(_paleo_ort_libs)
      install(FILES ${_paleo_ort_libs} DESTINATION ${CMAKE_INSTALL_LIBDIR})
    endif()
  else()
    install(FILES ${_paleo_ort_binary} DESTINATION ${CMAKE_INSTALL_BINDIR})
    get_filename_component(_paleo_ort_bin_dir "${_paleo_ort_binary}" DIRECTORY)
    if(EXISTS "${_paleo_ort_bin_dir}/onnxruntime_providers_shared.dll")
      install(FILES "${_paleo_ort_bin_dir}/onnxruntime_providers_shared.dll"
              DESTINATION ${CMAKE_INSTALL_BINDIR})
    endif()
  endif()
  foreach(_ort_notice IN ITEMS LICENSE ThirdPartyNotices.txt)
    if(EXISTS "${_paleo_ort_root}/${_ort_notice}")
      install(FILES "${_paleo_ort_root}/${_ort_notice}"
              DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/onnxruntime)
    endif()
  endforeach()
endif()
