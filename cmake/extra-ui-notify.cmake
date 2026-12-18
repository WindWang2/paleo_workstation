# E8-0b：paleo_ui_notify —— 薄拆 PaleoNotify 族（统一错误/确认出口）。
# 含 paleonotify + NotificationCenter + ToastCard 三 TU（一组迁）。
# 动机：paleo_ui_seismic 与未来 wellsection 均引用 PaleoNotify；C3 只链
# seismic 时若 Notify 仍在 paleo_ui.a，GNU ld 单遍可能缺符号。提到公共
# STATIC，seismic PUBLIC 链之。errorhistorypanel 仍留 paleo_ui（壳侧面板）。
# 目录不挪；仅 CMake 挂源。
#
# 失败排查：
#   ninja -t explain paleo_ui_notify
#   nm -C libpaleo_ui_notify.a | rg 'PaleoNotify::|NotificationCenter::|ToastCard::'
#   python tools/check_module_sources.py --check

add_library(paleo_ui_notify INTERFACE)
add_library(paleo_ui_notify_obj OBJECT)

target_sources(paleo_ui_notify_obj PRIVATE
  src/ui/notifications/paleonotify.cpp
  src/ui/notifications/paleonotify.h
  src/ui/notifications/notificationcenter.cpp
  src/ui/notifications/notificationcenter.h
  src/ui/notifications/toastcard.cpp
  src/ui/notifications/toastcard.h
)


# P4b：巨库吸干
target_sources(paleo_ui_notify_obj PRIVATE
  src/ui/notifications/errorhistorypanel.cpp
)
target_sources(paleo_ui_notify_obj PRIVATE
  src/ui/notifications/errorhistorypanel.h
)
target_include_directories(paleo_ui_notify_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)

# Theme（ToastCard 样式）+ services（ErrorHub）；头文件 windowsizing_internal /
# uienv_internal 为 inline，无需再挂源。禁止回链 paleo_ui。
target_link_libraries(paleo_ui_notify_obj
  PUBLIC
    paleo_ui_theme_obj
    paleo_services_runtime
    Qt6::Widgets
)

target_link_libraries(paleo_ui INTERFACE paleo_ui_notify)
