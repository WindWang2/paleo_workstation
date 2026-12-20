# qgs-audit 批 2 推进记录（Phase C4-2b，2026-12-20）

按 [AGENTS.md](../../AGENTS.md) 批 2 计划（`workflow/` 导出与版面族下沉 `src/qgis/`）完成首批两个文件去直连 `qgs*` 头文件：

- 下沉能力至 `src/qgis/layoutexport.{h,cpp}`：
  - 新增 `captureLayout(QgsLayout *, ...)`（原 `QgsPrintLayout *` 重载委托复用）
  - 新增 `deleteLayout(QgsPrintLayout *)`（析构留在封装层，避免调用方依赖完整类型）
  - 新增 `saveLayoutTemplate(QgsLayout *, ...)`（原 `QgsPrintLayout *` 重载委托复用）
  - 新增 `loadLayoutTemplate(QgsLayout *, const QDomDocument &, bool, QString *)`
- 收敛 `workflow/` 调用方（零 `#include <qgs*.h>`，公开签名不变）：
  - `src/workflow/layouttemplatelibrary.cpp`：删去 `qgslayout.h`、`qgsreadwritecontext.h`
  - `src/workflow/mapexport.cpp`：删去 `qgslayout.h`、`qgsmessagelog.h`、`qgsproject.h`、`qgsreadwritecontext.h`、`qgsprintlayout.h`，改调 `captureLayout` / `rebuildProjectHandle` / `rebuildLayout` / `deleteLayout`

## 基线变化

| 闸门 | 变更前 | 变更后 | 删行数 | 说明 |
| --- | ---: | ---: | ---: | --- |
| `tools/qgs-audit-baseline.txt` | 129 | **127** | **-2** | 删除 `src/workflow/{layouttemplatelibrary,mapexport}.cpp` |
| `tools/file-budget-baseline.txt` | 317 | **316** | **-1** | 快照/模板助手迁至 `src/qgis/layoutexport_template.cpp`，`layoutexport.cpp` 降至 993 行 |
| `tools/qgis-spread-baseline.txt` | 165 | 165 | 0 | 公开函数签名仍保留不透明 `QgsLayout *` / `QgsPrintLayout *` 前向指针，属下一步句柄化收口面 |

## 剩余同族项（后续批次）

- `src/workflow/horizonbatchexport.{h,cpp}`（仍含 11 个 `qgs*` 头文件直连）
- `src/workflow/mapbookqueue.{h,cpp}`（已无 `qgs*` 头文件直连，仅保留 `QgsMapLayer *` / `QgsProject *` 前向符号）
