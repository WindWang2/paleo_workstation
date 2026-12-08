# C3 遗留测例（2026-12-08）

## 已瘦链
- 地震第一/第二撮：经 #1181 内容（合入 #1188）与 #1188
- `tst_seismic_sectionui`：已链 `paleo_ui_seismic`（master `cmake/extra-seismic.cmake`）
- wellsection：#1197 → `paleo_ui_wellsection`

## 故意留下
### `tst_seismic_3dui` → 仍 `LIBS paleo_ui`
- 直接 `#include "ui/datapreview/timeslicereadcontrols.h"`
- 同文件还被 `datapreviewtabseismic.cpp`（裸 `paleo_ui` / datapreview）使用
- `timeslicereadcontrols.{h,cpp}` 很小，但**共享**在资料预览与 3D UI 测例之间；若只下沉到 `paleo_ui_seismic`，会让 datapreview → seismic 反依赖或再拆第三库
- 结论：**本轮不改链**；保留 `# paleo_ui_link_reason:`。下一刀可选：`paleo_ui_datapreview_controls` 小 STATIC（Theme/Qt Widgets only）再让 3dui 与 datapreview 共链

### PCH
- 详案默认不做；本轮不实施。
