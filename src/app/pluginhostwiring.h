// 层：组装根
#pragma once

#include "../domain/paleoexport.h"

class AppContext;
class PaleoMainWindow;

namespace paleo::host {
class PaleoPluginHost;
}

namespace paleo::app {

// Bootstraps, initializes, and attaches runtime feature plugins onto AppContext + PaleoMainWindow.
PALEO_SHELL_EXPORT void installRuntimePlugins(AppContext *ctx, PaleoMainWindow *window);
PALEO_SHELL_EXPORT void shutdownRuntimePlugins(AppContext *ctx, PaleoMainWindow *window);
PALEO_SHELL_EXPORT paleo::host::PaleoPluginHost *runtimePluginHost(AppContext *ctx);

} // namespace paleo::app
