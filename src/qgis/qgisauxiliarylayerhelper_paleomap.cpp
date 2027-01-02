// 层：QGIS 封装
#include "qgisauxiliarylayerhelper.h"

#include "qgiscanvascontroller.h"
#include "qgislayerservice.h"
#include "qgisprojectservice.h"
#include "projectmapreference_canvas.h"

#include "../catalog/datacatalog.h"

#include <qgslayertree.h>
#include <qgslayertreelayer.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsproject.h>
#include <qgsvectorlayer.h>

#include <QDir>
#include <QFileInfo>
#include <QSet>

#include <algorithm>

namespace {

bool isPaleomapAssetType(const QString &type)
{
  static const QSet<QString> kTypes{
      QStringLiteral("paleogeographic_map"),
      QStringLiteral("existing_paleomap"),
      QStringLiteral("facies_polygons"),
      QStringLiteral("edited_facies"),
      QStringLiteral("composed_facies")};
  return kTypes.contains(type);
}

QString resolveDiskPathLocal(const CatalogVersion &ver, const QString &projectDir)
{
  if (ver.path.trimmed().isEmpty())
    return {};
  const QFileInfo fi(ver.path);
  if (fi.isAbsolute() && fi.exists())
    return fi.absoluteFilePath();
  if (!projectDir.isEmpty())
  {
    const QFileInfo rel(QDir(projectDir).filePath(ver.path));
    if (rel.exists())
      return rel.absoluteFilePath();
  }
  return fi.absoluteFilePath();
}

QgsMapLayer *findLayerForAsset(QgsProject *project,
                               DataCatalog *catalog,
                               const QString &projectDir,
                               const QString &assetId)
{
  if (!project || assetId.isEmpty())
    return nullptr;
  const CatalogVersion ver = catalog ? catalog->currentVersion(assetId) : CatalogVersion{};
  const QString declaredId = ver.extra.value(QStringLiteral("layer_id")).toString();
  const QString diskPath = resolveDiskPathLocal(ver, projectDir);
  const QString normDisk = diskPath.isEmpty() ? QString() : QDir::cleanPath(QFileInfo(diskPath).absoluteFilePath());
  for (QgsMapLayer *layer : project->mapLayers())
  {
    if (!layer)
      continue;
    if (layer->customProperty(QStringLiteral("paleoAssetId")).toString() == assetId)
      return layer;
    if (!declaredId.isEmpty() && layer->customProperty(QStringLiteral("paleoLayerId")).toString() == declaredId)
      return layer;
    if (!normDisk.isEmpty())
    {
      const QString srcFile = layer->source().section(QLatin1Char('|'), 0, 0);
      if (QDir::cleanPath(QFileInfo(srcFile).absoluteFilePath()).compare(normDisk, Qt::CaseInsensitive) == 0)
        return layer;
    }
  }
  return nullptr;
}

bool isPaleomapVectorLayer(QgsMapLayer *layer, DataCatalog *catalog)
{
  auto *vl = qobject_cast<QgsVectorLayer *>(layer);
  if (!vl || !vl->isValid())
    return false;
  const QString paleoId = vl->customProperty(QStringLiteral("paleoLayerId")).toString();
  if (paleoId.startsWith(QLatin1String("facies.")) ||
      paleoId.startsWith(QLatin1String("composed.")) ||
      paleoId.startsWith(QLatin1String("draft.")) ||
      paleoId.startsWith(QLatin1String("edited.")))
    return true;
  if (catalog)
  {
    const QString aid = vl->customProperty(QStringLiteral("paleoAssetId")).toString();
    if (!aid.isEmpty() && isPaleomapAssetType(catalog->assetById(aid).type))
      return true;
  }
  const QString name = vl->name();
  return name.contains(QStringLiteral("古地理")) || name.contains(QStringLiteral("相面")) ||
         name.contains(QStringLiteral("沉积相"));
}

void activateEditableLayer(QgsProject *project, QgsMapCanvas *canvas, QgsVectorLayer *vl)
{
  if (!project || !vl)
    return;
  (void)QgisAuxiliaryLayerHelper::setLayerLocked(project, vl->id(), false);
  if (QgsLayerTree *root = project->layerTreeRoot())
  {
    if (QgsLayerTreeLayer *node = root->findLayer(vl->id()))
    {
      node->setItemVisibilityChecked(true);
      QgsLayerTreeNode *p = node->parent();
      while (p && p != root)
      {
        p->setItemVisibilityChecked(true);
        p = p->parent();
      }
    }
  }
  if (canvas)
  {
    canvas->setCurrentLayer(vl);
    const QgsRectangle ext = vl->extent();
    if (!ext.isNull() && !ext.isEmpty() && ext.isFinite())
    {
      // 图层 CRS 的 extent 不得直接当画布坐标用：与 zoomToLayer 同口径先
      // 换算到画布 CRS，转换不可得时保持原视野。
      const QgsRectangle mapped = paleo::mapreference::mapExtent(
          canvas, ext.buffered(std::max(ext.width(), ext.height()) * 0.05), vl->crs());
      if (!mapped.isEmpty())
        canvas->setExtent(mapped);
    }
    canvas->refresh();
  }
}

bool layerMatchesStratContext(QgsMapLayer *layer,
                              DataCatalog *catalog,
                              const QString &activeHorizon,
                              const QString &activeUnitId)
{
  if (!layer || (activeHorizon.isEmpty() && activeUnitId.isEmpty()))
    return false;
  const QString h = layer->customProperty(QStringLiteral("paleoHorizon")).toString();
  const QString u = layer->customProperty(QStringLiteral("paleoUnitId")).toString();
  const QString pid = layer->customProperty(QStringLiteral("paleoLayerId")).toString();
  if (!activeUnitId.isEmpty() && (u == activeUnitId || pid.contains(activeUnitId)))
    return true;
  if (!activeHorizon.isEmpty() && (h == activeHorizon || pid.contains(activeHorizon) || layer->name().contains(activeHorizon)))
    return true;
  if (catalog)
  {
    const QString aid = layer->customProperty(QStringLiteral("paleoAssetId")).toString();
    if (!aid.isEmpty())
    {
      const auto ex = catalog->currentVersion(aid).extra;
      if (!activeUnitId.isEmpty() && ex.value(QStringLiteral("unitId")).toString() == activeUnitId)
        return true;
      if (!activeHorizon.isEmpty() && ex.value(QStringLiteral("horizon")).toString() == activeHorizon)
        return true;
    }
  }
  return false;
}

} // namespace

paleo::Result<QString> QgisAuxiliaryLayerHelper::ensureCatalogAssetEditableOnMap(
    QgisProjectService *projectSvc,
    QgisCanvasController *canvasCtl,
    QgisLayerService *layerSvc,
    DataCatalog *catalog,
    const QString &projectDir,
    const QString &assetId)
{
  using R = paleo::Result<QString>;
  QgsProject *project = projectSvc ? projectSvc->project() : nullptr;
  QgsMapCanvas *canvas = canvasCtl ? canvasCtl->canvas() : nullptr;
  if (!project || !canvas || !catalog || assetId.trimmed().isEmpty())
    return R::error(QStringLiteral("paleomap.invalid_context"), QObject::tr("工程或古地理图资产无效"));

  QgsMapLayer *layer = findLayerForAsset(project, catalog, projectDir, assetId);
  if (!layer)
  {
    const auto added = addCatalogAssetAsOverlay(project, canvas, layerSvc, catalog,
                                                projectDir, assetId, /*markLocked=*/false);
    if (!added)
      return R::error(added.code(), added.message());
    layer = findLayerForAsset(project, catalog, projectDir, assetId);
  }
  if (!layer)
    return R::error(QStringLiteral("paleomap.load_failed"), QObject::tr("古地理图加载后未出现在当前工程中"));

  auto *vl = qobject_cast<QgsVectorLayer *>(layer);
  if (!vl)
    return R::error(
        QStringLiteral("paleomap.not_vector"),
        QObject::tr("「%1」是栅格图件，不能直接编辑多边形；请先「转为相多边形」或将其作为辅助参考叠加。")
            .arg(layer->name()));
  if (vl->customProperty(QStringLiteral("paleoAssetId")).toString().isEmpty())
    vl->setCustomProperty(QStringLiteral("paleoAssetId"), assetId);
  activateEditableLayer(project, canvas, vl);
  return R::ok(vl->id());
}

paleo::Result<QString> QgisAuxiliaryLayerHelper::resolveEditablePaleomapLayer(
    QgisProjectService *projectSvc,
    QgisCanvasController *canvasCtl,
    QgisLayerService *layerSvc,
    DataCatalog *catalog,
    const QString &projectDir,
    const QString &activeHorizon,
    const QString &activeUnitId)
{
  using R = paleo::Result<QString>;
  QgsProject *project = projectSvc ? projectSvc->project() : nullptr;
  QgsMapCanvas *canvas = canvasCtl ? canvasCtl->canvas() : nullptr;
  if (!project || !canvas)
    return R::error(QStringLiteral("paleomap.invalid_context"), QObject::tr("请先打开工程"));

  if (QgsMapLayer *cur = canvas->currentLayer(); isPaleomapVectorLayer(cur, catalog))
  {
    auto *vl = static_cast<QgsVectorLayer *>(cur);
    activateEditableLayer(project, canvas, vl);
    return R::ok(vl->id());
  }
  const auto layers = project->mapLayers();
  QgsVectorLayer *fallbackLoaded = nullptr;
  for (QgsMapLayer *l : layers)
  {
    if (!isPaleomapVectorLayer(l, catalog))
      continue;
    auto *vl = static_cast<QgsVectorLayer *>(l);
    if (layerMatchesStratContext(vl, catalog, activeHorizon, activeUnitId))
    {
      activateEditableLayer(project, canvas, vl);
      return R::ok(vl->id());
    }
    if (!fallbackLoaded)
      fallbackLoaded = vl;
  }
  if (fallbackLoaded)
  {
    activateEditableLayer(project, canvas, fallbackLoaded);
    return R::ok(fallbackLoaded->id());
  }
  if (catalog)
  {
    QString bestAssetId;
    QString firstAssetId;
    for (const CatalogAsset &a : catalog->assets())
    {
      if (!isPaleomapAssetType(a.type))
        continue;
      const QString fmt = a.format.toLower();
      if (fmt == QLatin1String("tif") || fmt == QLatin1String("tiff") ||
          fmt == QLatin1String("png") || fmt == QLatin1String("jpg"))
        continue;
      if (firstAssetId.isEmpty())
        firstAssetId = a.id;
      const auto ex = catalog->currentVersion(a.id).extra;
      if ((!activeUnitId.isEmpty() && ex.value(QStringLiteral("unitId")).toString() == activeUnitId) ||
          (!activeHorizon.isEmpty() && ex.value(QStringLiteral("horizon")).toString() == activeHorizon))
      {
        bestAssetId = a.id;
        break;
      }
    }
    const QString target = bestAssetId.isEmpty() ? firstAssetId : bestAssetId;
    if (!target.isEmpty())
      return ensureCatalogAssetEditableOnMap(projectSvc, canvasCtl, layerSvc, catalog, projectDir, target);
  }
  return R::ok(QString());
}
