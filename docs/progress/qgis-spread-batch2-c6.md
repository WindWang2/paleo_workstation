# 批 2 进度记录（horizonbatchexport 下沉 src/qgis）

- 日期：2026-12-20
- 变更：新增 `src/qgis/horizonlayoutbatch.{h,cpp}`（`// 层：QGIS 封装`，挂入 `paleo_qgis_layout_obj`），将 `src/workflow/horizonbatchexport.cpp` 中全部 11 条 `#include <qgs*.h>`（`QgsPrintLayout` / `QgsLayoutItemMap` / `QgsLayoutItemLabel` / `QgsCoordinateTransform` / `QgsReadWriteContext` / `QgsCsException` / `QgsRectangle` / `QgsProject` / `QgsMapLayer` 及 `QPointer` 守护）下沉至封装层，并复用 `PaleoLayoutExport::{ProjectHandle,LayoutHandle}`。
- 公共接口：`src/workflow/horizonbatchexport.h` 签名零变动。
- 基线变化：
  - `tools/qgs-audit-baseline.txt`：删除 1 行（`src/workflow/horizonbatchexport.cpp`），剩余 **`127 → 126`**。
  - `tools/file-budget-baseline.txt`：收紧 `src/workflow/horizonbatchexport.cpp:fn:startAsync` **`235 → 225`**。
  - `tools/qgis-spread-baseline.txt`：保持 **`165`**（`horizonbatchexport.cpp` 仍因公共头签名含 `QgsMapLayer` / `QgsPrintLayout` 指针参数而留册；后续接口句柄化后再删）。
