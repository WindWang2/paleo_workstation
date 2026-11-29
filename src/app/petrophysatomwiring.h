// 层：组装根
// app/petrophysatomwiring.h — J1 原生测井岩石物理曲线原子（well.petrophysics_curve @ 1）
// 的产品装配（aiwiring::bindChatToolRunner 单点调用）。
//
// 注册的适配器持有受控 provider（catalog/document 代次快照）与安全存活期：换工程、
// 清空工程或嵌套重绑时 alive() 失效，旧准备不再向新工程提交；重绑后 aiwiring 再次
// 调用本函数覆盖注册（registerExecutionAdapter 自带该能力旧准备的失效语义）。
// 来源解析只经 DocumentSession（SourceRef → 实际对象/精确版本），不接收工具路径。
#pragma once

#include <QString>
#include <functional>

class DataCatalog;
namespace paleo::capability
{
class CapabilityHost;
}
namespace paleo::document
{
class DocumentSession;
}

// currentBinding：aiwiring 的绑定代次谓词（异步回调里复核装配仍当前）。
void installPetrophysCurveCapability( paleo::capability::CapabilityHost *host, DataCatalog *catalog,
                                      paleo::document::DocumentSession *document,
                                      const std::function<bool()> &currentBinding );
