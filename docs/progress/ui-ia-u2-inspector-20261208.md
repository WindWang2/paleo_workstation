# UI-IA U2：右栏选中上下文检查器试点（2026-12-08）

基线 `origin/master` @ `9ffd714c`。方案 **A**：扩大 / 复用已有图斑检查器（`ClusterPatchInspector`），把右栏入口说清楚为「选中上下文」，并保证文档条入口不把首屏让给整页任务表单。不改 cmake / C2a，不搬属性表进中央，不大改 Ribbon。

依据：

- [`docs/designs/WORKSPACE_FIRST_UI_PLAN.md`](../designs/WORKSPACE_FIRST_UI_PLAN.md)（点选后右栏首屏回答「选中了什么、依据是什么、下一步能做什么」）
- [`docs/progress/workspace-first-windows.md`](workspace-first-windows.md)（Windows 原生已有图斑检查器证据）
- 既有接线：`PaleoMainWindow::attachClusterInspector`、`tst_mockseismicunit` 中的 `verifyMapPatchInspector`

## 一、现状（改前）

| 项 | 现状 | 问题 |
| --- | --- | --- |
| 右栏 Tab | 「任务」+「对象属性」 | 「对象属性」偏泛，未对齐设计用语「选中上下文」 |
| 空态 | 标题「对象属性」；说明「点选…查看微相和井证据」 | 未显式覆盖三问里的「下一步」 |
| 选中态 | 已有簇/图斑标题、版本来源、当前微相、井证据、改相控件 | 「下一步」只隐含在按钮上 |
| 文档条按钮 | 文案「属性」；有选中时才切到检查器 Tab | 无选中或停在「任务」时，点入口仍可能先看到整页工作流表单 |
| 测试 | `verifyMapPatchInspector` 已覆盖点选显栏、preferTask、只读、整簇草稿 | 未钉住空态文案与「选中」入口始终打开上下文页 |

## 二、本 PR 改动

1. **入口文案**：右栏 Tab「选中上下文」；文档条按钮「选中」，提示说明三问。
2. **空态**：标题「未选中对象」；说明点选图斑；`clusterInspectorNext` 写明选中后会回答三问。
3. **选中态**：增加「下一步」提示（可写 / 只读两套文案）。
4. **行为**：文档条「选中」**始终**切到选中上下文页，并清除 `preferTask`，避免任务表单抢首屏。用户主动停在「任务」时，点选仍尊重 `preferTask`（既有契约保留）。
5. **测试**：在 `verifyMapPatchInspector` 钉住 Tab 文案、空态、选中后「下一步」、以及「选中」按钮始终 `currentIndex==1`。
6. **翻译**：同步 `paleo_zh_CN.ts` / `paleo_en.ts` 相关 source。

## 三、缺口（未做，供后续）

| # | 缺口 | 说明 |
| --- | --- | --- |
| 1 | 非图斑选中 | 井点、断层、普通矢量要素点选尚未进入同一「选中上下文」壳 |
| 2 | 其它中央文档 | 地层对比 / 地震 / 资料预览的右栏仍以任务参数为主（设计稿阶段 4） |
| 3 | Dock 外框标题 | `pageDockTitles()` 仍是「编图参数」等页级标题；仅内层 Tab 改为「选中上下文」 |
| 4 | 空条 promote / 属性表中央 | 明确非目标 |
| 5 | Windows 人工走查本切片 | 盒子无 GUI；依赖既有 `tst_mockseismicunit` 与合并后本机回归 |

## 四、验证

盒子无完整 Qt/QGIS GUI 时：静态核对上述文件；能编则跑 `tst_mockseismicunit`（`verifyMapPatchInspector`）。Windows 本机建议：编图页打开聚类图斑 → 点选 → 右栏「选中上下文」；收起后点文档条「选中」应回到该页而非「任务」。
