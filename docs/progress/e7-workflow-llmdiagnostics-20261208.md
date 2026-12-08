# E7 第三刀：paleo_workflow_llmdiagnostics（2026-12-08）

- 依据：`docs/planning/E7_WORKFLOW_SPLIT_RFC.md` 候选 C（llmdiagnostics，3 cpp）。
- 改动：只改 CMake / module-sources / test-modules；不挪 `src/workflow/llm*`。
- 子库 PUBLIC：`paleo_ai` + `Qt6::Core` + `Qt6::Network`；主库 `paleo_workflow` PUBLIC 链子库。
- 测例：`tst_h6_modeldiagnostics` 改链 `paleo_workflow_llmdiagnostics`；`tst_h6_llmconfiguration` 仍链 `paleo_ui`（面板在 ui）。
- UI 面板 `llmdiagnosticspanel.cpp` 仍留 `paleo_ui`（本刀不做 ui 拆分）。
