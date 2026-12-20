// 层：测试壳
#pragma once

namespace PaleoTestBatch
{
// qexec-bare 家族（手写 QgsApplication app(argc,argv,false) main）的批次共享壳：
// 惰性进程级单例——批内首个用例创建 QgsApplication 并 initQgis/processingRegistry/
// GDALAllRegister，后续用例复用（QCoreApplication 单例不可重建，这正是该家族
// 此前无法入批的原因）。进程退出不调 exitQgis：断言型测试无写出面，进程回收即清理；
// 独立形态仍保留原 main 的 exitQgis 逐字语义（见 paleo_qtest_qgsapp_main.h）。
void ensureQgsAppShell( int argc, char **argv );
// GUI 模式变体（QgsApplication(argc,argv,true) 家族）：仅可入全 GUI 成员的 runner——
// 与 false 壳同进程互斥（QCoreApplication 单例不可换型重建），cmake 层按 runner 分组保证。
void ensureQgsGuiAppShell( int argc, char **argv );
} // namespace PaleoTestBatch
