// 层：组装根
// app/wellclusterwiring.h — M1 受管多曲线原生聚类模型原子（well.cluster_model @ 1）的组装根接线。
#pragma once

#include <functional>

class DataCatalog;
namespace paleo::capability { class CapabilityHost; }
namespace paleo::document { class DocumentSession; }

// 注册 well.cluster_model 执行适配器到 CapabilityHost（带受控 provider 与绑定代次）。
void installWellClusterCapability( paleo::capability::CapabilityHost *host, DataCatalog *catalog,
                                   paleo::document::DocumentSession *document, const std::function<bool()> &currentBinding );
