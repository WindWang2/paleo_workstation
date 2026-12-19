// 层：组装根
#pragma once

namespace paleo::host {
class IPaleoAppContext;
class IPaleoShellHost;
}

namespace paleo::vdb {
class VdbExchangeWorkflow;

VdbExchangeWorkflow *ensureVdbExchangeWorkflow(paleo::host::IPaleoAppContext &app);
void attachVdbExchangeWindow(paleo::host::IPaleoAppContext &app, paleo::host::IPaleoShellHost &shell);
void detachVdbExchangeWindow(paleo::host::IPaleoShellHost &shell);
void installVdbExchangeOnHost(paleo::host::IPaleoAppContext &app, paleo::host::IPaleoShellHost &shell);

} // namespace paleo::vdb
