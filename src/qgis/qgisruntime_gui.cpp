// 层：QGIS 封装
#include "qgisruntime_gui.h"
#include "evidencemapadapter.h"
#include "maplinkops.h"
#include "qgisruntime.h"
#include "sourcesinklayerops.h"

#include <qgseditorwidgetregistry.h>
#include <qgsgui.h>

#include <mutex>

namespace QgisGuiRuntime
{
void initEditors()
{
  paleo::maplink::registerMapLinkGuiBackend();
  registerEvidenceMapGuiBackend();
  SourceSink::registerSourceSinkGuiHooks();
  if (!QgisRuntime::isInitialized())
    return;
  static std::once_flag s_once;
  std::call_once(s_once, [] {
    // Embedding applications must register QGIS's native attribute editors;
    // initQgis() initializes providers, while QgisApp normally does this step.
    QgsGui::editorWidgetRegistry()->initEditors();
  });
}
} // namespace QgisGuiRuntime
