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

## 未完成（按优先级）

1. **ctest 全组对拍验证**（最终增量构建完成后）。
2. **WellSectionPanel 消费持久连接**（按 link 对象绘制、人工改接写回
   controlOffset、manual 优先路由）——目前是数据层完整、渲染层未接。
3. sequencePayload 写入引擎版本指纹；28 井黄金按需重生成覆盖 refine。
