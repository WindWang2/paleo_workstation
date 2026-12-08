# stratigraphy-web/crosswell-links/v1 —— 连井连接持久化格式

连井关系是一等公民数据，不是运行期临时几何。本格式对齐 Web 工作台
`interpretation-workspace/v1` 的 `scenarios[].links[]` 语义，落地在
Data_service 解释文档（`InterpretationDocument.links`）内，随文档修订版本化。

## 对象模型

```
InterpretationLink {
  id, name
  left/right: InterpretationLinkEndpoint {
    wellId
    type: "cycles" | "boundaries" | "depth"
    objectId    // type != depth 时引用目标井内旋回/界面对象 id
    depth       // type == depth 时的自由深度
  }
  status: "review" | "confirmed"
  source: "algorithm" | "manual"
  score           // 算法匹配分
  controlOffset   // 人工连线弯折控制量（路由用）
  locked, dangling
  reviewReason    // 几何失效/降级原因
  level: "L3" | "L4" | "local"
  runId           // 产生该连接的算法运行
}
```

## 持久化与版本兼容

- 序列化进解释文档 payload（sqlite `interpretation_revisions`，sha256 校验）。
- 文档 schema：**无连接时写 1（与旧版完全兼容）；含连接时写 3**。
  旧版程序按 `schema>2` 显式拒绝——不静默丢数据。
- 文档级校验：id 唯一、端点类型/状态/来源/层级词表、对象端点必须引用
  存在的对象（`dangling` 除外）、自由深度端点必须有限。

## 生命周期（对齐 review_changes）

| 事件 | 行为 |
|---|---|
| 界面拖动/几何编辑 | 触及该界面或其旋回的 confirmed 连接降级 review，记 `reviewReason`；不静默改、不静默删 |
| 合并旋回（删除公共界面） | 被删界面/旋回的连接标记 `dangling`、降级 review；合并幸存旋回上的连接降级 review |
| 算法重算替换旋回 | 对象 id 复用时连接自然存活（复用语义的核心收益）；id 消失的连接经 `reconcileLinkEndpoints` 标记 dangling；id 重新出现时复活为 review |
| 算法重跑连井 | 范围内 review 态 algorithm 连接被新一代替换；manual/confirmed 永不重写、永不重复 |

## 生产链路

- `computeCrosswell`：MST 井序（井口坐标齐全时）或调用方给定顺序；
  L3/L4/local 多层级 `ordered_interval_matches`；连接 id 由端点对象 id
  派生（`weblink-<left>-<right>`），跨运行稳定；payload 携带
  `schema/ordering/createdLinkCount/persistedLinkCount`。

## 消费链路（已实现）

- **解析**：`workflow/stratigraphysectionlinks.cpp` 的
  `resolveSectionLinks(document, leftWellId, rightWellId)` 把持久连接解析
  成显示几何——cycles 端点取旋回顶界深度、boundaries 端点取当前 md、
  depth 端点自由深度原样；对象缺失按 dangling 保留（绝不静默丢）；
  NaN 端点排尾保持严格弱序；同深 manual 优先。
- **渲染**：产品路径是地层对比页的 `StratigraphySectionView`
  （`stratigraphypage_preview.cpp` 灌入 `CorrelationLinkSet`）；
  `MultiWellView` overlay（`setCorrelationLinkSets`）同步支持持久连接绘制，
  是测试/平行面（见下文「剩余缺口」订正）。
  任一井对存在持久连接即不再回退同名标志层匹配——持久模型权威；
  无持久连接的井对保持 legacy 行为。样式按 DESIGN.md token：
  review = warning `#F29900` 点划线；dangling = error `#E53935` 虚线；
  confirmed 沿用 `#B45309`；manual 实线加粗（人工优先级）；
  `controlOffset` 按缝宽比例弯折二次贝塞尔控制点。
- **编辑生命周期**：界面拖动/属性改深（move/properties 共用
  demoteLinksForBoundaryMove）→ 触及连接降级 review；旋回合并 →
  被删对象连接 dangling + 幸存侧降级；算法重算 → reconcile 复活/悬挂。

## 剩余缺口

- 交互式人工改接（拖出新手动连接、拖拽调整 controlOffset 弯折量）尚未
  实现——overlay 当前鼠标透明，渲染消费与生命周期已闭环，写回路径只
  覆盖几何编辑触发的降级/悬挂/复活。手动连接的创建入口属新增交互
  特性，不在 Web 对齐口径内。

  > **订正（2026-12-08）**：上条是 #1177 早期轮次的快照，只对
  > `MultiWellView` overlay 平行面成立。产品路径已接：地层对比页主视图
  > `StratigraphySectionView` 支持 Ribbon「地层对比 → 改接与编辑 →
  > 连井编辑」（`stratigraphy.linkEdit`）进入连井编辑模态，拖画人工连接、
  > 拖动弯折、右键确认/删除，经 `stratigraphypage_preview.cpp` 写回
  > workflow `addManualLink` / `setLinkControlOffset` / `removeLink`。
  > `MultiWellView` overlay 组件内也有 `setLinkEditMode`，但默认关闭
  > （保持 `WA_TransparentForMouseEvents`），且 `src/` 无生产调用方接入。
  > 另：地层对比经 `showPage("correlation")` →
  > `showSurface("correlation")` 已是中央标签条上的**面标签**；若有缺口，
  > 是「面模型 vs 可关文档」的产品取舍，不是「没进标签条」。
  > 两条路径对照见
  > [Web 对齐进展的订正节](progress/stratigraphy-web-align-20261212.md#订正产品路径与-multiwell-平行面2026-12-08)。
