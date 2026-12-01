// 层：组装根
// app/synthetictracewiring.h — L1 受管井曲线合成地震记录原子（well.synthetic_trace @ 1）的组装根接线。
#pragma once

#include <functional>

class DataCatalog;
namespace paleo::capability { class CapabilityHost; }
namespace paleo::document { class DocumentSession; }

// 注册 well.synthetic_trace 执行适配器到 CapabilityHost（带受控 provider 与绑定代次）。
void installSyntheticTraceCapability( paleo::capability::CapabilityHost *host, DataCatalog *catalog,
                                      paleo::document::DocumentSession *document,
                                      const std::function<bool()> &currentBinding );
