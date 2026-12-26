# Install the application and its assets. The portable packager adds the
# locked native closure and checks the relocated install tree.
include(GNUInstallDirs)
# ---- Office 编辑组件布线（构建树即跑即用）----
# 运行时仍由 OfficePreviewSession 按既有候选序查找。CI 的依赖准备和
# 夹具测试可在组件缺失时配置，安装树在写入任何应用文件前检查真实组件。
set(PALEO_OFFICE_EDITOR "" CACHE PATH "ranuts/document editor directory (empty = env or vendor)")
set(_paleo_office_src "${PALEO_OFFICE_EDITOR}")
if(NOT _paleo_office_src)
  set(_paleo_office_src "$ENV{PALEO_OFFICE_EDITOR}")
endif()
set(_paleo_office_override "${_paleo_office_src}")
if(NOT _paleo_office_src)
  set(_paleo_office_src "${CMAKE_SOURCE_DIR}/vendor/ranuts-document")
endif()
get_filename_component(_paleo_office_src "${_paleo_office_src}" ABSOLUTE
                       BASE_DIR "${CMAKE_SOURCE_DIR}")
set(_paleo_office_dst "${CMAKE_BINARY_DIR}/office-editor")
file(STRINGS "${CMAKE_SOURCE_DIR}/vendor/office-editor-required.txt" _paleo_office_assets)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
             "${CMAKE_SOURCE_DIR}/vendor/office-editor-required.txt")

function(_paleo_office_ready root out)
  set(${out} FALSE PARENT_SCOPE)
  foreach(asset IN LISTS _paleo_office_assets)
    set(path "${root}/${asset}")
    if(NOT EXISTS "${path}" OR IS_DIRECTORY "${path}")
      return()
    endif()
    file(SIZE "${path}" size)
    if(size EQUAL 0)
      return()
    endif()
  endforeach()
  set(${out} TRUE PARENT_SCOPE)
endfunction()

_paleo_office_ready("${_paleo_office_src}" _paleo_office_src_ready)
_paleo_office_ready("${_paleo_office_dst}" _paleo_office_dst_ready)
if(NOT _paleo_office_dst_ready AND _paleo_office_src_ready)
  if(NOT EXISTS "${_paleo_office_dst}")
    if(NOT WIN32)
      execute_process(
        COMMAND "${CMAKE_COMMAND}" -E create_symlink "${_paleo_office_src}" "${_paleo_office_dst}"
        RESULT_VARIABLE _paleo_office_link)
    else()
      # 固定批处理命令，路径由环境变量一次展开。空格与 cmd 元字符保留原样。
      set(_paleo_office_batch "${CMAKE_BINARY_DIR}/.paleo-office-mklink.cmd")
      file(WRITE "${_paleo_office_batch}"
        "@echo off\r\nmklink /J \"%PALEO_OFFICE_LINK%\" \"%PALEO_OFFICE_TARGET%\"\r\n")
      execute_process(
        COMMAND "${CMAKE_COMMAND}" -E env
          "PALEO_OFFICE_LINK=${_paleo_office_dst}" "PALEO_OFFICE_TARGET=${_paleo_office_src}"
          cmd /d /v:off /c .paleo-office-mklink.cmd
        WORKING_DIRECTORY "${CMAKE_BINARY_DIR}"
        RESULT_VARIABLE _paleo_office_link OUTPUT_QUIET ERROR_QUIET)
    endif()
    if(NOT _paleo_office_link EQUAL 0)
      message(WARNING "office-editor: 自动接线失败——请手动执行 "
        "mklink /J \"${_paleo_office_dst}\" \"${_paleo_office_src}\"，"
        "或设 PALEO_OFFICE_EDITOR 指向组件目录")
    endif()
  endif()
  _paleo_office_ready("${_paleo_office_dst}" _paleo_office_dst_ready)
endif()
if(_paleo_office_dst_ready)
  message(STATUS "office-editor: <build>/office-editor 已就绪")
elseif(NOT _paleo_office_src_ready)
  message(WARNING
    "office-editor 组件缺失或不完整。请运行 bash vendor/fetch-ranuts-document.sh，"
    "或设置 PALEO_OFFICE_EDITOR 指向完整的编辑器目录。")
else()
  message(WARNING "office-editor: <build>/office-editor 未就绪，请接入完整组件目录。")
endif()

set(_paleo_office_install_src "${_paleo_office_src}")
if(NOT _paleo_office_src_ready AND NOT _paleo_office_override AND _paleo_office_dst_ready)
  set(_paleo_office_install_src "${_paleo_office_dst}")
endif()
string(CONFIGURE [=[
  foreach(asset IN ITEMS @_paleo_office_assets@)
    set(path "@_paleo_office_install_src@/${asset}")
    if(NOT EXISTS "${path}" OR IS_DIRECTORY "${path}")
      message(FATAL_ERROR "office-editor: missing ${path}. Prepare the editor before installing.")
    endif()
    file(SIZE "${path}" size)
    if(size EQUAL 0)
      message(FATAL_ERROR "office-editor: empty ${path}. Prepare the editor before installing.")
    endif()
  endforeach()
  # Install the children of the editor root. On Windows, installing a directory
  # junction itself can retain its absolute link to the development checkout.
  set(editor_destination "${CMAKE_INSTALL_PREFIX}/libexec/office-editor")
  file(GLOB editor_entries "@_paleo_office_install_src@/*")
  foreach(entry IN LISTS editor_entries)
    if(IS_DIRECTORY "${entry}")
      file(INSTALL DESTINATION "${editor_destination}" TYPE DIRECTORY FILES "${entry}")
    else()
      file(INSTALL DESTINATION "${editor_destination}" TYPE FILE FILES "${entry}")
    endif()
  endforeach()
]=] _paleo_office_install_script @ONLY)
install(CODE "${_paleo_office_install_script}")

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

# ranuts/document 的 dist 产物本身不带上游 LICENSE/NOTICE；从钉版源码树
# 冻结这些证据，保证二进制包读者能看到 AGPL、Section 7 附加条款、
# 修改清单、商标/Logo 约束和字体许可说明。
install(FILES vendor/office-editor-NOTICE.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/office-editor
        RENAME NOTICE.txt)
install(FILES vendor/ONLYOFFICE-AGPL-3.0.txt
              vendor/ONLYOFFICE-NOTICE.txt
              vendor/ONLYOFFICE-FONT-LICENSES.md
              vendor/CC-BY-SA-4.0.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/office-editor)
install(FILES vendor/licenses/embedded/sheetjs/LICENSE
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/office-editor
        RENAME sheetjs-Apache-2.0.txt)
install(FILES vendor/licenses/embedded/sheetjs/ATTRIBUTION.txt
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses/office-editor
        RENAME sheetjs-ATTRIBUTION.txt)

install(FILES vendor/licenses/README.md vendor/licenses/components.json
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses)
install(DIRECTORY vendor/licenses/office-fonts
        DESTINATION ${CMAKE_INSTALL_DATADIR}/paleo/licenses)
install(DIRECTORY vendor/licenses/office-webjs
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
