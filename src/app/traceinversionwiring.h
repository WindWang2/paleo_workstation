// 层：组装根
// app/traceinversionwiring.h — K1 单道相对阻抗反演原子的宿主适配器装配。
#pragma once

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

void installTraceInversionCapability( paleo::capability::CapabilityHost *host, DataCatalog *catalog,
                                      paleo::document::DocumentSession *document,
                                      const std::function<bool()> &currentBinding );
