# 方向63（goal/shortcuts-help）——快捷键中央注册表 + 快捷键总表 + 帮助面。
# 挂点约定见 cmake/README.md：本方向不改 CMakeLists.txt 模块源列表。
# P4b：shortcutregistry → paleo_services_runtime

# bindShortcut 被 paleo_ui_seismic 的 seismicsectiondock_setup.cpp 引用。
# 目录仍挂 paleo_ui 时，只链子库的 tst_seismic_3d 在 MSVC 上 LNK2019。
# 提到公共 STATIC，供 paleo_ui / paleo_ui_seismic 共用；目录不挪。
add_library(paleo_ui_shortcuts INTERFACE)
add_library(paleo_ui_shortcuts_obj OBJECT)
target_sources(paleo_ui_shortcuts_obj PRIVATE
  src/ui/shortcuts/shortcutcatalog.cpp    # 全仓键位唯一真源 + QShortcut/QAction 绑定入口
  src/ui/shortcuts/shortcutcatalog.h
)
target_include_directories(paleo_ui_shortcuts_obj PUBLIC ${CMAKE_SOURCE_DIR}/src)
target_link_libraries(paleo_ui_shortcuts_obj
  PUBLIC
    paleo_ui_theme_obj
    paleo_services_runtime
    Qt6::Widgets
)
target_link_libraries(paleo_ui INTERFACE paleo_ui_shortcuts)
target_link_libraries(paleo_ui_seismic PUBLIC paleo_ui_shortcuts)

target_sources(paleo_ui_shortcuts_obj PRIVATE
  src/ui/shortcuts/shortcutsheetdialog.cpp # F1 快捷键总表（分组/搜索/复制单条）
  src/ui/help/helpsurface.cpp             # 帮助菜单：总表 / 这是什么？ / 关于
)
# P4b：whatsThis 清单仍可后续迁入；快捷键总表/帮助面已入 shortcuts 子库

# tst_shortcutregistry（注册/查重/上下文优先级）已并入 extra-services-runtime.cmake 的 #980 第四十五批 runner。
add_paleo_test(tst_shortcuthelp LIBS paleo_ui)           # 目录零冲突+变异/R0 收编/总表/帮助面（offscreen）
target_compile_definitions(tst_shortcuthelp PRIVATE PALEO_SOURCE_DIR="${CMAKE_SOURCE_DIR}") # 源码闸
add_paleo_test(tst_shortcuts_shell)                      # 真实主窗：键位行为回归 + F1/Shift+F1 + whatsThis 落点
