// 层：视图
#pragma once

#include "domain/paleoexport.h"
#include "services/workspace/viewdescriptor.h"

#include <functional>

namespace paleo::workspace {
class ViewRegistry;
} // namespace paleo::workspace

struct BuiltinViewCallbacks {
  std::function<bool(const paleo::workspace::ViewOpenRequest &)> openInHost;
};

// Idempotently registers the 9 core geological view descriptors into ViewRegistry.
PALEO_DOMAIN_UI_WELLS_EXPORT void registerBuiltinViewFactories(
    paleo::workspace::ViewRegistry *registry,
    BuiltinViewCallbacks callbacks = {});
