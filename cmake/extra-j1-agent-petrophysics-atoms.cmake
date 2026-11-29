# 并行方向挂点：codex/paleo-j1-agent-petrophysics-atoms-20261128（J1 原生测井岩石物理计算与成果原子）
# well.petrophysics_curve @ 1（工具 paleo.petrophysics_curve）与只读 typed 读取
# paleo.petrophysics_curve_read。专属实现文件与测试都在本文件登记；共享注册缝只有
# 根 manifest 一行与本文件内的 target_sources 追加（约定见 CMakeLists.txt「并行开发挂点」）。
#
# 目标归属：
#   · services/petrophyscapabilityspec — 身份/公式合同单一来源 + Capability/Algorithm
#     Spec 工厂（capabilityspec.cpp / algorithmspec.cpp 各追加一行工厂调用）；
#   · services/petrophysatom{contract,plan} — 严格解码、单位词表、冻结计划 JSON/校验/估算；
#   · services/petrophysatominputs — SDK 有界读窗（DataService::readCurveWindow，maxLegacyBytes=0）、
#     MD 轴对齐归一化、内容寻址冻结快照；
#   · services/petrophysatomresult — 八个既有核的调用、QC JSON、LasWriter 写出 +
#     LasParser 反读、typed 行页；
#   · workflow/petrophysatomoperation — CapabilityExecutionAdapter（capture/prepare 物化/
#     compute/恢复/validateFrozen）；
#   · workflow/aichattoolrunner_petrophys — runner 精确名分支（compute + typed read）；
#   · ai/chat/petrophystools — 两个工具的描述、嵌套 schema、严格校验、就绪委托；
#   · app/petrophysatomwiring — 产品装配（aiwiring::bindChatToolRunner 单点调用）。
target_sources(paleo_services PRIVATE
  src/services/petrophyscapabilityspec.cpp
  src/services/petrophysatomcontract.cpp
  src/services/petrophysatomplan.cpp
  src/services/petrophysatominputs.cpp
  src/services/petrophysatomresult.cpp)
target_sources(paleo_workflow PRIVATE
  src/workflow/petrophysatomoperation.cpp
  src/workflow/aichattoolrunner_petrophys.cpp)
target_sources(paleo_ai PRIVATE src/ai/chat/petrophystools.cpp)
target_sources(paleo_app PRIVATE src/app/petrophysatomwiring.cpp)

# 合同/解码/单位/冻结计划往返/工具 schema 投影一致性（纯值，无模型 I/O、无 QGIS 运行时）。
add_paleo_test(tst_j1_petrophys_contract LIBS paleo_ai Paleo::paleo_data_service)
# SDK 有界读窗 + 轴对齐 + 冻结快照 + LAS/QC 写出反读：真实 DataService 模型目录
#（documentsourcefixture 的会话/目录夹具需 workflow/store 面，同 tst_wellbore_curve_window）。
add_paleo_test(tst_j1_petrophys_inputs LIBS paleo_workflow paleo_services paleo_store paleo_algorithms
  Paleo::paleo_data_service Qt6::Sql)
# 生产链端到端：真实工具解码 → 宿主适配器 → 持久 prepare/compute/publish/重放/恢复
#（走生产 bindChatToolRunner 装配，与产品同源）。
add_paleo_test(tst_j1_petrophys_operations LIBS paleo_app paleo_ai Paleo::paleo_data_service)
# 成果 typed 读取：认证分页 + 有界行页 + 错误端口/伪路径/损坏成果的拒绝。
add_paleo_test(tst_j1_petrophys_result_read LIBS paleo_app paleo_ai Paleo::paleo_data_service)
# 真实 Pi 进程完整回合：受控模型端点 → 生产工具列表/Controller/Runner/Host → 实际服务。
add_paleo_test(tst_j1_petrophys_pi LIBS paleo_app paleo_ai Paleo::paleo_data_service)
if(PALEO_TEST_PI_NATIVE AND PALEO_TEST_PI_NATIVE_ROOT AND PALEO_TEST_PI_NATIVE_SHA256)
  # 与 tst_piprocess_native 同一显式验收运行时（否则用随构建交付的 bundledRuntime）。
  set_property(TEST tst_j1_petrophys_pi APPEND PROPERTY ENVIRONMENT
    "PALEO_TEST_PI_NATIVE_ROOT=${PALEO_TEST_PI_NATIVE_ROOT}"
    "PALEO_TEST_PI_NATIVE_SHA256=${PALEO_TEST_PI_NATIVE_SHA256}")
endif()
