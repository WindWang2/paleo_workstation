// 层：组装根
#pragma once

#include "../../services/host/pluginshelldeclaration.h"

namespace paleo::host {
class IPaleoAppContext;
class IPaleoShellHost;
}

namespace paleo::vdb {
class VdbExchangeWorkflow;

paleo::host::PluginShellDeclaration vdbShellDeclaration();
VdbExchangeWorkflow *ensureVdbExchangeWorkflow(paleo::host::IPaleoAppContext &app);
void attachVdbExchangeWindow(paleo::host::IPaleoAppContext &app, paleo::host::IPaleoShellHost &shell);
void detachVdbExchangeWindow(paleo::host::IPaleoShellHost &shell);
void installVdbExchangeOnHost(paleo::host::IPaleoAppContext &app, paleo::host::IPaleoShellHost &shell);

} // namespace paleo::vdb
