// 层：组装根
// app/curveexpressionwiring.h — M4 受管测井曲线受限表达式原子的产品装配单点。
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

void installCurveExpressionCapability( paleo::capability::CapabilityHost *host, DataCatalog *catalog,
                                      paleo::document::DocumentSession *document,
                                      const std::function<bool()> &currentBinding );
