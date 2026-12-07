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

## 未完成（按优先级）

1. **全量构建 + ctest 验证**（后台构建完成后）。
2. **adapter 锚点分段编排**（todo 6）：makeSequenceInput 目前整段单框架；
   需按 Web `internal_cycles` 锚点排序、逐段预测+refine、拼接、对象复用
   （len 匹配复用 cycle id、同深度复用 boundary id、replaceCycleIds、
   bottomIsObservedLimit）。
3. **连井 link 持久化格式 v1**（todo 7，用户明确要求）：设计已核清 Web 语义
   ——link={id, left/right{wellId,type,objectId|depth}, status review/confirmed,
   source algorithm/manual, score, controlOffset, locked, dangling, reviewReason}，
   编辑失效降级 review、对象删除保留 dangling、人工优先+弯折路由。
   Paleo 需新增 schema 版本化持久模型并接 WellSectionPanel。
4. **连井 MST 井序 + L3/L4/local 多层级**（todo 8）。
5. sequencePayload 写入 refine 诊断与引擎版本指纹。
