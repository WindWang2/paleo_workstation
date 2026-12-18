# goal/well-trajectory — 井轨迹空间化：测斜域模型、最小曲率 MD↔TVD、
# 定向井贯穿消费面（剖面/平面/属性建模）。
# tst_deviation 已并入 #980 第十二批 tst_domain_batch，保留 ctest 逻辑名不变。
# tst_deviation_import 已并入 #980 第二十四批 tst_io_core_batch，保留 ctest 逻辑名不变。
target_sources(paleo_domain_obj PRIVATE src/domain/deviationsurvey.cpp)
# P3h：ops 源已迁 paleo_workflow_ops

# tst_welllogset_tvd 已并入 extra-well-logset.cmake 的 #980 第四十四批 runner。
add_paleo_test(tst_deviation_realarea LIBS paleo_workflow) # 真工区回退面（PALEO_REAL_PROJECT_AREA 门控，未设跳过）
