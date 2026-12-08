# Web 对齐进展（wavelet 路径重选 + 输入归一化）2026-12-12

worktree `paleo_workstation-stratalign`，分支 `codex/stratigraphy-web-align`，基于 master af6f661f。

## 已完成并探针验证

1. **wavelet mexh CWT 精确移植**（`src/algorithms/stratigraphy/wavelet.{h,cpp}`）：
   pywt 1.8 conv 方法索引、reflect 填充、有效性掩码、幅值/持续性融合——
   C++ 输出与 Python 参考逐位一致（feature、qc、cwt 中间行）。
2. **refineSequencePath**（`sequence_refinement.{h,cpp}`）：`refine_internal_path`
   默认 runtime_wavelet_fusion 选择器完整移植。端到端探针通过：黄金案例深度
   [270,399,570,729,930]、changed、pathCount=96、selector 名全部一致。
3. **pathHypotheses 导出**：引擎输出全部 beam/censored 路径的深度+finalScore
   及 censoringActive 标记。
4. **输入归一化**（`normalize.{h,cpp}`）：哨兵/有效范围/排序去重(后者替换)/
   超 8000 点 round-half-even 均匀抽稀。
5. **adapter 缺陷修复**：孤儿 webseq 界线清理、聚类标签错位（evidence 携带
   wellId）、inputFingerprint 改为真实 SHA-256 输入指纹。
6. 黄金夹具扩至 17 案例并已重生成；C++ 测试已扩展（未运行——构建中）。

## 验证状态

- 直接 cl.exe 编译探针：wavelet/normalize/sequence_refinement/sequence_engine/
  adapter 全部零错误。
- 数值：wavelet 与 refine 探针通过；其余依赖全量构建（后台进行中，
  完成后须跑 `ctest -R stratigraphy_web` 全组）。
- 构建环境注意：`build-env.local.sh` 的 PATH 条目必须用 `/c/...` 形式
  （`C:/...` 会被 MSYS 错误转换导致 freexl 的 powershell 找不到 cl.exe）。

## 第二轮完成（编排 + 连井格式）

7. **adapter 锚点分段编排**（`sequence_orchestration.{h,cpp}` +
   `stratigraphywebadapter_anchor.cpp`）：predictAnchoredSegments 逐锚点段
   硬约束预测+refine+拼接；buildAnchoredSequencePlan 实现保护点校验
   （计数不符/链不连续/保护点无模板序位/框架切穿旋回全部拒绝）；
   applyAnchoredSequence 对象复用（锚点深度复用、计数匹配时内部链 id 复用、
   他级端点排除、孤儿 webseq 清理保留复用候选）、证据回写保拖动吸附。
8. **stratigraphy-web/crosswell-links/v1 持久化格式**：SDK 文档对象 +
   序列化（schema 3 条件升级、旧版显式拒绝）、文档校验、生命周期
   （编辑降级/删除 dangling/复活/reconcile）、人工编辑接线（move/merge/adopt）。
   格式文档 `docs/stratigraphy-web-crosswell-links-v1.md`。
9. **computeCrosswell 重写**：持久 link 对象、L3/L4/local 多层级、
   MST 井序（坐标齐全）或给定顺序、review 算法连接替换、manual/confirmed
   永不重写、对象 id 派生稳定连接 id。
10. **旋回端点解析修复**：按对象 id 查找（生产 uuid id 不再落空）。

## 第三轮完成（验证闭环 + 渲染消费）

11. **ctest 全组 9/9 通过**（numeric/cluster/spatial/sequence/crosswell/
    store/adapter/workflow/real）。修复 FeatureBank 默认成员初始化即抛、
    黄金布尔序列化（Python bool 是 int 子类）、旋回端点按 id 解析。
    测试 DLL 解析序：osgeo4w apps/qgis/bin + apps/Qt6/bin + bin。
12. **28 井真实黄金 refine 口径闭合**：生成器对每井 predict 后跑
    refine_internal_path（PredictionConfig 默认），C++ 侧
    refineSequencePath 逐值对拍——8/28 井小波重选改径，
    selector/pathCount/changed/深度全部一致，7.7 秒。
13. **properties() 深度编辑接线降级**（与 move 共用
    demoteLinksForBoundaryMove）。
14. **渲染消费闭环**：resolveSectionLinks（workflow 解析器）+
    MultiWellView overlay 持久连接绘制——持久连接权威的井对不再回退
    同名匹配；review/dangling/manual/controlOffset 样式按 DESIGN.md
    token；resolver/overlay 均有测试。
15. **paleo-data-include 闸门合规**：workflow 新头文件改走
    paleo_stratigraphy/core.h sanctioned 入口（#970）。

## 剩余缺口（诚实清单，记录于本轮）

> 订正（2026-12-08）：第 1 条是本轮第三轮时点的快照，且只针对
> `MultiWellView` overlay 这条平行面。同一 PR #1177 后续提交已把
> 交互式人工改接接到产品路径 `StratigraphySectionView`。两条路径的区分见
> 文末「订正：产品路径与 MultiWell 平行面」。

1. 交互式人工改接（拖出手动连接、交互调 controlOffset）未实现——
   overlay 鼠标透明；写回路径覆盖几何编辑降级/悬挂/复活，不含手动
   连接创建。属新增交互特性，非 Web 对齐口径。
2. sequencePayload 未写引擎版本指纹。
3. 编辑服务 link 生命周期目前靠编译验证 + SDK 单测，缺 services 层
   直接集成测试（move/properties/merge 的降级/悬挂断言）。

## 订正：产品路径与 MultiWell 平行面（2026-12-08）

上文「剩余缺口」第 1 条容易被读成「地层对比的人工改接还没做」或
「对比还没进中央标签条」。以 `master`（`9ffd714c`，#1177）源码为准，
两条路径要分开看：

| 路径 | 组件 | 人工改接 | 中央标签条 |
|---|---|---|---|
| **产品路径** | `StratigraphySectionView`（`src/ui/pages/stratigraphysectionview*.cpp`），地层对比页 `StratigraphyPage::m_section` | **已接**：Ribbon「地层对比 → 改接与编辑 → 连井编辑」（`stratigraphy.linkEdit`）先 `showPage("correlation")`，再 `cmdSetLinkEditMode`；`manualLinkDragged` / `linkBendDragged` / `linkMenuRequested` 在 `stratigraphypage_preview.cpp` 写回 workflow `addManualLink` / `setLinkControlOffset` / 删除、确认 | **已在**：`showPage("correlation")` → `WorkspaceDockDocuments::showSurface("correlation", …)`，中央标签条补出「地层对比」**固定面标签**，内容在 `m_workspaceStack` 第 2 页 |
| **平行面** | `MultiWellView` correlation overlay（`src/ui/wellcomposite/multiwellview.cpp`，`correlationOverlay`） | 组件内已有 `MultiWellView::setLinkEditMode`（开启后 overlay 不再鼠标穿透，可拖画/弯折/右键并转发信号）；**默认关闭**，此时 overlay 保持 `WA_TransparentForMouseEvents`。`src/` 内没有生产调用方接入该模式或消费这些信号，仅 `tests/tst_wellcomposite_multiwell.cpp` 使用该组件 | 不在产品中央区路径上 |

结论：

- 第 1 条对 **MultiWell overlay 平行面**（默认鼠标穿透、未接产品壳）仍可字面成立；
  对**产品路径 SectionView** 已不成立。
- 地层对比经 `showSurface("correlation")` 已经是中央标签条上的**面标签**。
  它不是连井/地震那种 dock→`open` 升格的可关文档；若有后续缺口，是
  「面模型 vs 可关文档」的产品取舍（另议），**不是**「没进标签条」。
- DESIGN.md「Decisions Log」2026-12-08 条与本节一致。
