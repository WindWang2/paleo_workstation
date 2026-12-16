# P2：wellcomposite UI 源已迁 cmake/extra-ui-wellcomposite.cmake；本文件仅保留测试挂载。
# cmake/extra-wellcomposite.cmake — wave/wellcomposite-deep 新增源文件/测试挂载点
#（CMakeLists.txt 模块表禁改惯例；本文件由根 CMakeLists GLOB 自动 include）。
#
# 深度升级交付：D1 道系统框架 / D2 深度交互 / D3 编辑套件 / D4 视觉输出 /
# D5 多井对比 / D6 深度变换 / D7 打磨可达性 / D8 测试与文档。

# ---- D8.x 测试注册 ----
add_paleo_test(tst_wellcomposite_framework LIBS paleo_ui)
add_paleo_test(tst_wellcomposite_depth LIBS paleo_ui)
add_paleo_test(tst_wellcomposite_editing LIBS paleo_ui paleo_io)
add_paleo_test(tst_wellcomposite_visual LIBS paleo_ui)
target_compile_definitions(tst_wellcomposite_visual PRIVATE
  PATTERNS_JSON_PATH="${CMAKE_SOURCE_DIR}/src/ui/wellcomposite/resources/faciespatterns.json"
  WELLGOLDEN_DIR="${CMAKE_SOURCE_DIR}/tests/golden/wellcomposite")
add_paleo_test(tst_wellcomposite_multiwell LIBS paleo_ui)
add_paleo_test(tst_wellcomposite_perf LIBS paleo_ui)
add_paleo_test(tst_wellcomposite_a11y LIBS paleo_ui)
add_paleo_test(tst_welllog_defaultview LIBS paleo_ui)
