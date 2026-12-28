## 摘要

<!-- 做了什么、为什么。关联 issue 用 #编号。 -->

## 构建组件归属（Gate，阻断档）

> 规则与豁免格式见 [docs/build-gate.md](../docs/build-gate.md)。本地自查：
> `python tools/check_ui_target_sources.py && python tools/check_test_link_policy.py && python tools/check_giant_lib_sources.py && python tools/check_plugin_self_containment.py`

- [ ] **巨库源冻结**：本 PR 未向裸 `paleo_ui` / `paleo_workflow` / `paleo_services` 追加新源；新功能进 `paleo_*_<feature>`（见 docs/build-gate.md 巨库源冻结）
- [ ] **target 归属**：本 PR 新增/改挂的 `src/ui/**` 源文件 → 所属 `paleo_*` target：
  <!-- 例：src/ui/seismic3d/foo.cpp → paleo_ui_seismic；无新增写「无」 -->
  - 若挂到裸 `paleo_ui`，写明为何不能进具名域子库 `paleo_ui_<domain>`：
- [ ] **测试链接**：本 PR 新增的 `add_paleo_test` 若 LIBS 含裸 `paleo_ui` / `paleo_core`，写明原因
  （并在 cmake 加 `# paleo_ui_link_reason: ...` / `# paleo_core_link_reason: ...`）：
  <!-- 无新增重链写「无」；paleo_ui_deps 不算重链 -->
- [ ] **构建拓扑变化**（新增/拆分 target、改链接边）时，本地需重跑：configure +
  `python tools/check_module_sources.py`（更新 `cmake/module-sources.json`）+
  `python tools/check_layering.py --link-audit`；回滚方法：

## 验证

- [ ] 已 `git fetch && git rebase origin/master`，并重跑 Source gates / 无标签闸门（`ctest -LE 'core|perf'`）
- [ ] 构建与测试并行度 ≤ `-j8`
<!-- 贴关键命令与结果摘要；增量相关改动附 measure_incremental 摘要与日志路径 -->
