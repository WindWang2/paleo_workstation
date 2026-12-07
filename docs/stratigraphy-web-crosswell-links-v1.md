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
- 剖面图渲染消费持久连接（待办：WellSectionPanel 按 link 对象绘制，
  人工改接写回 controlOffset，manual 优先）。
