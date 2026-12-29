// 层：QGIS 封装
#include "sourcesinkbridge.h"
#include "sourcesinkfaciesimport.h"
#include "sourcesinklayerops.h"
#include "sourcesinknativesession.h"
#include "qgiscanvascontroller.h"

namespace SourceSink
{

bool SourceSinkNativeSession::attachObject(const QString &unitId,
                                           const QString &sourcesLayerId,
                                           const QString &sinksLayerId,
                                           QObject *canvasCtl,
                                           bool readOnly)
{
  return attach(unitId, sourcesLayerId, sinksLayerId,
                qobject_cast<QgisCanvasController *>(canvasCtl), readOnly);
}

namespace
{
paleo::Result<LoadedLayerIds> loadIntoProjectAdapter(
    const QString &gpkgPath, const QString &title, const QString &unitId,
    QObject *canvasCtl, QgisLayerService *layerSvc, bool asReference)
{
  return loadIntoProject(gpkgPath, title, unitId,
                         qobject_cast<QgisCanvasController *>(canvasCtl),
                         layerSvc, asReference);
}

bool removeFromProjectAdapter(const QString &unitId, QObject *canvasCtl)
{
  return removeFromProject(unitId, qobject_cast<QgisCanvasController *>(canvasCtl));
}

paleo::Result<QVector<SelectedFaciesSinkSeed>> extractSinksAdapter(
    QObject *canvasCtl, const DataCatalog *catalog,
    const QString &projectDir, const QString &localGridCrsWkt)
{
  return extractSinksFromSelectedFacies(qobject_cast<QgisCanvasController *>(canvasCtl),
                                        catalog, projectDir, localGridCrsWkt);
}

SourceSinkSessionBridge *createSessionAdapter(QObject *parent)
{
  return new SourceSinkNativeSession(parent);
}

const SourceSinkGuiHooks kGuiHooks{
    &loadIntoProjectAdapter,
    &removeFromProjectAdapter,
    &extractSinksAdapter,
    &createSessionAdapter,
};

struct SourceSinkGuiAutoRegister
{
  SourceSinkGuiAutoRegister() { installSourceSinkGuiHooks(&kGuiHooks); }
};
const SourceSinkGuiAutoRegister s_autoRegister{};
} // namespace

void registerSourceSinkGuiHooks()
{
  installSourceSinkGuiHooks(&kGuiHooks);
}

} // namespace SourceSink
