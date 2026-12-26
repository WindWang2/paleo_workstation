// 层：QGIS 封装
#include "qgisauxiliarylayerhelper.h"

#include "constraintcrs.h"
#include "qgiscanvascontroller.h"
#include "qgislayerorganizer.h"
#include "qgislayerservice.h"
#include "qgisprojectservice.h"

#include "../catalog/datacatalog.h"
#include "../metadata/layermanifest.h"

#include <qgis.h>
#include <qgsfillsymbol.h>
#include <qgsfillsymbollayer.h>
#include <qgslayertree.h>
#include <qgslayertreelayer.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgsmarkersymbol.h>
#include <qgsmarkersymbollayer.h>
#include <qgsproject.h>
#include <qgsproperty.h>
#include <qgsrasterlayer.h>
#include <qgssinglesymbolrenderer.h>
#include <qgssnappingconfig.h>
#include <qgssnappingutils.h>
#include <qgssymbollayer.h>
#include <qgsvectorlayer.h>

#include <QCryptographicHash>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMimeData>
#include <QPainter>
#include <QRegularExpression>
#include <QSet>
#include <QUrl>

#include <algorithm>
#include <memory>

namespace
{

const QString kRefGroup = QStringLiteral("06_Reference");
const QString kPropPaleoId = QStringLiteral("paleoLayerId");
const QString kPropLocked = QStringLiteral("paleo.locked");
const QString kPropSnapEnabled = QStringLiteral("paleo.snapEnabled");
const QString kPropCompanion = QStringLiteral("paleo.companionLayer");
const QString kPropAuxOverlay = QStringLiteral("paleo.auxiliaryOverlay");

QgsMapLayer *resolveLayer(QgsProject *project, const QString &layerKey)
{
  if (!project || layerKey.trimmed().isEmpty())
    return nullptr;
  if (QgsMapLayer *direct = project->mapLayer(layerKey))
    return direct;
  const auto all = project->mapLayers();
  for (auto it = all.constBegin(); it != all.constEnd(); ++it)
  {
    if (it.value() && it.value()->customProperty(kPropPaleoId).toString() == layerKey)
      return it.value();
  }
  return nullptr;
}

QgsLayerTreeGroup *ensureReferenceGroup(QgsProject *project)
{
  if (!project || !project->layerTreeRoot())
    return nullptr;
  QgsLayerTree *root = project->layerTreeRoot();
  if (QgsLayerTreeGroup *existing = root->findGroup(kRefGroup))
    return existing;
  return root->insertGroup(0, kRefGroup);
}

void finalizeOverlayPlacement(QgsProject *project, QgsMapCanvas *canvas,
                              QgsMapLayer *layer, bool markLocked)
{
  if (!project || !layer)
    return;
  layer->setCustomProperty(kPropAuxOverlay, true);
  if (markLocked)
    QgisAuxiliaryLayerHelper::setLayerLocked(project, layer->id(), true, nullptr);
  if (QgsLayerTree *root = project->layerTreeRoot())
  {
    if (QgsLayerTreeLayer *node = root->findLayer(layer->id()))
      node->setItemVisibilityCheckedParentRecursive(true);
    QgisLayerOrganizer::slotIntoCustomOrder(root, layer);
  }
  if (canvas)
    canvas->refresh();
}

bool isRasterExtension(const QString &extLower)
{
  static const QSet<QString> kRasterExts{
      QStringLiteral("tif"), QStringLiteral("tiff"), QStringLiteral("img"),
      QStringLiteral("asc"), QStringLiteral("vrt"),  QStringLiteral("png"),
      QStringLiteral("jpg"), QStringLiteral("jpeg"), QStringLiteral("bmp")};
  return kRasterExts.contains(extLower);
}

bool isVectorExtension(const QString &extLower)
{
  static const QSet<QString> kVectorExts{
      QStringLiteral("gpkg"), QStringLiteral("shp"), QStringLiteral("geojson"),
      QStringLiteral("json"), QStringLiteral("kml"), QStringLiteral("gml"),
      QStringLiteral("dxf")};
  return kVectorExts.contains(extLower);
}

QString sanitizeLayerSlug(const QString &raw)
{
  QString out = raw.trimmed().toLower();
  out.replace(QRegularExpression(QStringLiteral("[^a-z0-9_]+")), QStringLiteral("_"));
  out.remove(QRegularExpression(QStringLiteral("^_+|_+$")));
  if (out.isEmpty())
    out = QStringLiteral("layer");
  return out.left(24);
}

QString shortHashHex(const QString &text)
{
  const QByteArray digest = QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha1);
  return QString::fromLatin1(digest.toHex().left(8));
}

QString resolveAssetDiskPath(const CatalogVersion &ver, const QString &projectDir)
{
  QString path = ver.path.trimmed();
  if (path.isEmpty())
    path = ver.sourceUri.trimmed();
  if (path.isEmpty())
    return {};
  const QFileInfo fi(path);
  if (fi.isAbsolute() || projectDir.trimmed().isEmpty())
    return QDir::cleanPath(path);
  return QDir::cleanPath(QDir(projectDir).filePath(path));
}

void applySourceArrowStyle(QgsVectorLayer *layer)
{
  if (!layer)
    return;
  auto *arrow = new QgsSimpleMarkerSymbolLayer(Qgis::MarkerShape::Arrow);
  arrow->setSize(8.0);
  arrow->setSizeUnit(Qgis::RenderUnit::Millimeters);
  arrow->setColor(QColor(QStringLiteral("#D94E28")));
  arrow->setStrokeColor(QColor(QStringLiteral("#6E220E")));
  arrow->setStrokeWidth(0.45);
  arrow->setDataDefinedProperty(QgsSymbolLayer::Property::Angle,
                                QgsProperty::fromField(QStringLiteral("azimuthDeg")));

  auto *anchor = new QgsSimpleMarkerSymbolLayer(Qgis::MarkerShape::Circle);
  anchor->setSize(2.6);
  anchor->setSizeUnit(Qgis::RenderUnit::Millimeters);
  anchor->setColor(QColor(QStringLiteral("#FFFFFF")));
  anchor->setStrokeColor(QColor(QStringLiteral("#6E220E")));
  anchor->setStrokeWidth(0.5);

  QgsSymbolLayerList layers;
  layers.append(arrow);
  layers.append(anchor);
  layer->setRenderer(new QgsSingleSymbolRenderer(new QgsMarkerSymbol(layers)));
}

void applySinkPolygonStyle(QgsVectorLayer *layer)
{
  if (!layer)
    return;
  auto *fill = new QgsSimpleFillSymbolLayer();
  fill->setColor(QColor(43, 124, 179, 72));
  fill->setStrokeColor(QColor(QStringLiteral("#1B5E8A")));
  fill->setStrokeWidth(0.7);
  fill->setStrokeWidthUnit(Qgis::RenderUnit::Millimeters);

  QgsSymbolLayerList layers;
  layers.append(fill);
  layer->setRenderer(new QgsSingleSymbolRenderer(new QgsFillSymbol(layers)));
}

bool addSourceSinkAssetOverlay(QgsProject *project, QgsMapCanvas *canvas,
                               const CatalogAsset &asset, const QString &gpkgPath,
                               bool markLocked, QString *error)
{
  if (!QFileInfo::exists(gpkgPath))
  {
    if (error)
      *error = QObject::tr("找不到源汇系统文件：%1").arg(gpkgPath);
    return false;
  }
  const QString baseTitle = asset.displayName.trimmed().isEmpty()
                                ? QStringLiteral("源汇系统")
                                : asset.displayName.trimmed();
  const QString sinkKey = QStringLiteral("aux.source_sink.%1.sinks").arg(asset.id);
  const QString srcKey = QStringLiteral("aux.source_sink.%1.sources").arg(asset.id);
  QgsMapLayer *oldSnk = resolveLayer(project, sinkKey);
  QgsMapLayer *oldSrc = resolveLayer(project, srcKey);
  if (oldSnk && oldSrc)
  {
    finalizeOverlayPlacement(project, nullptr, oldSnk, markLocked);
    finalizeOverlayPlacement(project, canvas, oldSrc, markLocked);
    return true;
  }

  std::unique_ptr<QgsVectorLayer> sinks;
  std::unique_ptr<QgsVectorLayer> sources;
  if (!oldSnk)
  {
    sinks = std::make_unique<QgsVectorLayer>(
        gpkgPath + QStringLiteral("|layername=sinks"),
        baseTitle + QObject::tr(" · 汇（参考）"), QStringLiteral("ogr"));
    if (!sinks->isValid())
    {
      if (error)
        *error = QObject::tr("无法读取源汇 GeoPackage 图层：%1").arg(gpkgPath);
      return false;
    }
    if (!sinks->crs().isValid())
      sinks->setCrs(paleo::constraintcrs::storeCrs());
    applySinkPolygonStyle(sinks.get());
    sinks->setCustomProperty(kPropPaleoId, sinkKey);
  }
  if (!oldSrc)
  {
    sources = std::make_unique<QgsVectorLayer>(
        gpkgPath + QStringLiteral("|layername=sources"),
        baseTitle + QObject::tr(" · 源（参考）"), QStringLiteral("ogr"));
    if (!sources->isValid())
    {
      if (error)
        *error = QObject::tr("无法读取源汇 GeoPackage 图层：%1").arg(gpkgPath);
      return false;
    }
    if (!sources->crs().isValid())
      sources->setCrs(paleo::constraintcrs::storeCrs());
    applySourceArrowStyle(sources.get());
    sources->setCustomProperty(kPropPaleoId, srcKey);
  }

  QgsLayerTreeGroup *group = ensureReferenceGroup(project);
  QgsMapLayer *sinksPtr = oldSnk;
  if (sinks)
  {
    QgsVectorLayer *rawSnk = sinks.release();
    project->addMapLayer(rawSnk, group == nullptr);
    if (group)
      group->insertLayer(0, rawSnk);
    sinksPtr = rawSnk;
  }
  QgsMapLayer *sourcesPtr = oldSrc;
  if (sources)
  {
    QgsVectorLayer *rawSrc = sources.release();
    project->addMapLayer(rawSrc, group == nullptr);
    if (group)
      group->insertLayer(0, rawSrc); // 源箭头压在汇多边形之上
    sourcesPtr = rawSrc;
  }
  finalizeOverlayPlacement(project, nullptr, sinksPtr, markLocked);
  finalizeOverlayPlacement(project, canvas, sourcesPtr, markLocked);
  return true;
}

bool isOverlayableAssetType(const QString &type)
{
  static const QSet<QString> kTypes{
      QStringLiteral("source_sink_system"),   QStringLiteral("paleogeographic_map"),
      QStringLiteral("existing_paleomap"),    QStringLiteral("facies_polygons"),
      QStringLiteral("edited_facies"),        QStringLiteral("composed_facies"),
      QStringLiteral("single_factor_raster"), QStringLiteral("contour_lines"),
      QStringLiteral("seismic_prediction"),   QStringLiteral("facies_fusion_raster"),
      QStringLiteral("horizon"),              QStringLiteral("boundary"),
      QStringLiteral("fault_set"),            QStringLiteral("well_head"),
      QStringLiteral("geojson"),              QStringLiteral("vector"),
      QStringLiteral("raster"),               QStringLiteral("shapefile")};
  return kTypes.contains(type);
}

QString categoryLabelForType(const QString &category)
{
  if (category == QLatin1String("source_sink"))
    return QObject::tr("源汇系统");
  if (category == QLatin1String("paleomap"))
    return QObject::tr("古地理 / 相图");
  if (category == QLatin1String("factor"))
    return QObject::tr("单因素图");
  if (category == QLatin1String("contour"))
    return QObject::tr("等值线");
  if (category == QLatin1String("seismic"))
    return QObject::tr("地震 / 剖面");
  if (category == QLatin1String("raster"))
    return QObject::tr("栅格图层");
  return QObject::tr("矢量图层");
}

QString classifyCandidateCategory(const QString &typeOrId, const QString &groupOrKind)
{
  const QString low = (typeOrId + QLatin1Char(' ') + groupOrKind).toLower();
  if (low.contains(QStringLiteral("source_sink")))
    return QStringLiteral("source_sink");
  if (low.contains(QStringLiteral("contour")))
    return QStringLiteral("contour");
  if (low.contains(QStringLiteral("factor")) || low.contains(QStringLiteral("04_singlefactor")))
    return QStringLiteral("factor");
  if (low.contains(QStringLiteral("paleomap")) || low.contains(QStringLiteral("facies")) ||
      low.contains(QStringLiteral("05_paleomap")))
    return QStringLiteral("paleomap");
  if (low.contains(QStringLiteral("seismic")) || low.contains(QStringLiteral("horizon")))
    return QStringLiteral("seismic");
  if (low.contains(QStringLiteral("raster")))
    return QStringLiteral("raster");
  return QStringLiteral("vector");
}

bool isLayerVisibleInProject(QgsProject *project, const QString &layerKey)
{
  if (!project || !project->layerTreeRoot())
    return false;
  QgsMapLayer *layer = resolveLayer(project, layerKey);
  if (!layer)
    return false;
  if (QgsLayerTreeLayer *node = project->layerTreeRoot()->findLayer(layer->id()))
    return node->itemVisibilityChecked();
  return false;
}

bool isHorizonMatched(const QString &candidateHorizon, const QString &activeHorizon)
{
  return !activeHorizon.isEmpty() && !candidateHorizon.isEmpty() &&
         candidateHorizon.compare(activeHorizon, Qt::CaseInsensitive) == 0;
}

QString assetHorizonOrUnit(const CatalogVersion &ver, QString *outUnitId)
{
  const QString unitId = ver.extra.value(QStringLiteral("unit_id")).toString();
  if (outUnitId)
    *outUnitId = unitId;
  const QString unitPath = ver.extra.value(QStringLiteral("unit_path")).toString();
  if (!unitPath.isEmpty())
    return unitPath;
  const QString horizon = ver.extra.value(QStringLiteral("horizon")).toString();
  if (!horizon.isEmpty())
    return horizon;
  const QString top = ver.extra.value(QStringLiteral("top_horizon")).toString();
  const QString base = ver.extra.value(QStringLiteral("base_horizon")).toString();
  if (!top.isEmpty() && !base.isEmpty())
    return QStringLiteral("%1–%2").arg(top, base);
  return !top.isEmpty() ? top : base;
}

} // namespace

QgisAuxiliaryLayerHelper::LayerControlState
QgisAuxiliaryLayerHelper::inspectLayer(QgsProject *project, const QString &layerKey)
{
  LayerControlState st;
  QgsMapLayer *layer = resolveLayer(project, layerKey);
  if (!layer)
    return st;
  st.valid = true;
  st.layerName = layer->name();
  st.opacityPercent = std::clamp(qRound(layer->opacity() * 100.0), 0, 100);
  st.blendMode = static_cast<int>(layer->blendMode());
  st.locked = layer->customProperty(kPropLocked).toBool();
  if (auto *vl = qobject_cast<QgsVectorLayer *>(layer))
  {
    st.isVector = true;
    if (vl->readOnly())
      st.locked = true;
  }
  const QVariant snapProp = layer->customProperty(kPropSnapEnabled);
  st.snapEnabled = snapProp.isValid() ? snapProp.toBool() : true;
  st.isCompanion = layer->customProperty(kPropCompanion).toBool();
  st.isAuxiliary = layer->customProperty(kPropAuxOverlay).toBool();
  return st;
}

bool QgisAuxiliaryLayerHelper::setLayerOpacity(QgsProject *project, QgsMapCanvas *canvas,
                                               const QString &layerKey, int percent)
{
  QgsMapLayer *layer = resolveLayer(project, layerKey);
  if (!layer)
    return false;
  const int clamped = std::clamp(percent, 0, 100);
  layer->setOpacity(clamped / 100.0);
  layer->triggerRepaint();
  if (canvas)
    canvas->refresh();
  return true;
}

bool QgisAuxiliaryLayerHelper::setLayerBlendMode(QgsProject *project, QgsMapCanvas *canvas,
                                                 const QString &layerKey, int compositionModeInt)
{
  QgsMapLayer *layer = resolveLayer(project, layerKey);
  if (!layer)
    return false;
  layer->setBlendMode(static_cast<QPainter::CompositionMode>(compositionModeInt));
  layer->triggerRepaint();
  if (canvas)
    canvas->refresh();
  return true;
}

bool QgisAuxiliaryLayerHelper::setLayerLocked(QgsProject *project, const QString &layerKey,
                                              bool locked, QString *error)
{
  QgsMapLayer *layer = resolveLayer(project, layerKey);
  if (!layer)
  {
    if (error)
      *error = QObject::tr("未找到目标图层");
    return false;
  }
  if (auto *vl = qobject_cast<QgsVectorLayer *>(layer))
  {
    if (locked && vl->isEditable())
    {
      if (error)
        *error = QObject::tr("图层「%1」正在编辑，请先保存或放弃编辑后再锁定").arg(vl->name());
      return false;
    }
    vl->setReadOnly(locked);
  }
  layer->setCustomProperty(kPropLocked, locked);
  return true;
}

bool QgisAuxiliaryLayerHelper::setLayerSnapParticipation(QgsProject *project, QgsMapCanvas *canvas,
                                                         const QString &layerKey, bool enabled)
{
  QgsMapLayer *layer = resolveLayer(project, layerKey);
  auto *vl = qobject_cast<QgsVectorLayer *>(layer);
  if (!vl)
    return false;
  vl->setCustomProperty(kPropSnapEnabled, enabled);
  if (project)
  {
    QgsSnappingConfig cfg = project->snappingConfig();
    if (cfg.mode() == Qgis::SnappingMode::AdvancedConfiguration)
    {
      QgsSnappingConfig::IndividualLayerSettings settings = cfg.individualLayerSettings(vl);
      settings.setEnabled(enabled);
      cfg.setIndividualLayerSettings(vl, settings);
      project->setSnappingConfig(cfg);
      if (canvas && canvas->snappingUtils())
        canvas->snappingUtils()->setConfig(cfg);
    }
  }
  return true;
}

bool QgisAuxiliaryLayerHelper::addDeclaredLayerAsOverlay(QgsProject *project, QgsMapCanvas *canvas,
                                                         QgisLayerService *layerSvc,
                                                         const QString &layerId, bool markLocked,
                                                         QString *error)
{
  if (!project || !layerSvc || layerId.trimmed().isEmpty())
  {
    if (error)
      *error = QObject::tr("图层服务或目标图层标识无效");
    return false;
  }
  QgsMapLayer *layer = layerSvc->instantiate(layerId, error);
  if (!layer)
    return false;
  finalizeOverlayPlacement(project, canvas, layer, markLocked);
  return true;
}

bool QgisAuxiliaryLayerHelper::addExternalFileAsOverlay(QgsProject *project, QgsMapCanvas *canvas,
                                                        QgisLayerService *layerSvc,
                                                        const QString &filePath,
                                                        const QString &displayTitle,
                                                        bool markLocked,
                                                        QString *error)
{
  if (!project || filePath.trimmed().isEmpty())
  {
    if (error)
      *error = QObject::tr("工程未就绪或文件路径为空");
    return false;
  }
  const QString trimmed = filePath.trimmed();
  const int pipePos = trimmed.indexOf(QLatin1Char('|'));
  const QString diskPath = pipePos >= 0 ? trimmed.left(pipePos) : trimmed;
  const QFileInfo fi(diskPath);
  if (!fi.exists() || !fi.isFile())
  {
    if (error)
      *error = QObject::tr("找不到文件：%1").arg(diskPath);
    return false;
  }
  const QString ext = fi.suffix().toLower();
  const bool isVec = (pipePos >= 0) || isVectorExtension(ext);
  const bool isRas = !isVec && isRasterExtension(ext);
  if (!isVec && !isRas)
  {
    if (error)
      *error = QObject::tr("暂不支持的辅助图层格式：.%1").arg(ext);
    return false;
  }
  const QString title = displayTitle.trimmed().isEmpty() ? fi.completeBaseName() : displayTitle.trimmed();
  const QString layerId = QStringLiteral("aux.%1.%2")
                              .arg(sanitizeLayerSlug(fi.completeBaseName()), shortHashHex(trimmed));
  if (layerSvc)
  {
    LayerDeclaration decl;
    decl.layerId = layerId;
    decl.horizon.clear();
    decl.type = isVec ? QStringLiteral("vector") : QStringLiteral("raster");
    decl.source = trimmed;
    decl.group = kRefGroup;
    decl.title = title;
    if (!layerSvc->declare(decl, error))
      return false;
    QgsMapLayer *layer = layerSvc->instantiate(layerId, error);
    if (!layer)
      return false;
    finalizeOverlayPlacement(project, canvas, layer, markLocked);
    return true;
  }

  std::unique_ptr<QgsMapLayer> layer;
  if (isVec)
    layer = std::make_unique<QgsVectorLayer>(trimmed, title, QStringLiteral("ogr"));
  else
    layer = std::make_unique<QgsRasterLayer>(trimmed, title, QStringLiteral("gdal"));
  if (!layer || !layer->isValid())
  {
    if (error)
      *error = QObject::tr("无法加载辅助图层文件：%1").arg(trimmed);
    return false;
  }
  if (!layer->crs().isValid())
  {
    const QgsCoordinateReferenceSystem projCrs = project->crs();
    layer->setCrs(projCrs.isValid() ? projCrs : paleo::constraintcrs::storeCrs());
  }
  layer->setCustomProperty(kPropPaleoId, layerId);
  QgsMapLayer *raw = layer.release();
  QgsLayerTreeGroup *group = ensureReferenceGroup(project);
  project->addMapLayer(raw, group == nullptr);
  if (group)
    group->insertLayer(0, raw);
  finalizeOverlayPlacement(project, canvas, raw, markLocked);
  return true;
}

bool QgisAuxiliaryLayerHelper::addXyzBasemapAsOverlay(QgsProject *project, QgsMapCanvas *canvas,
                                                      const QString &title,
                                                      const QString &urlTemplate, int maxZoom,
                                                      QString *error)
{
  if (!project)
  {
    if (error)
      *error = QObject::tr("工程未就绪");
    return false;
  }
  const QString url = urlTemplate.trimmed();
  if (!url.startsWith(QLatin1String("http://")) && !url.startsWith(QLatin1String("https://")))
  {
    if (error)
      *error = QObject::tr("XYZ 底图地址必须以 http:// 或 https:// 开头");
    return false;
  }
  const QString name = title.trimmed().isEmpty() ? QObject::tr("XYZ 在线底图") : title.trimmed();
  const int zmax = std::clamp(maxZoom, 1, 22);
  const QString encoded = QString::fromLatin1(QUrl::toPercentEncoding(url));
  const QString uri = QStringLiteral("type=xyz&url=%1&zmax=%2&zmin=0").arg(encoded).arg(zmax);
  auto layer = std::make_unique<QgsRasterLayer>(uri, name, QStringLiteral("wms"));
  if (!layer->isValid())
  {
    if (error)
      *error = QObject::tr("无法创建 XYZ 在线底图图层：%1").arg(name);
    return false;
  }
  layer->setCustomProperty(kPropPaleoId, QStringLiteral("aux.xyz.%1").arg(shortHashHex(url)));
  QgsMapLayer *raw = layer.release();
  QgsLayerTreeGroup *group = ensureReferenceGroup(project);
  project->addMapLayer(raw, group == nullptr);
  if (group)
    group->insertLayer(-1, raw); // 底图放在参考组底部，避免遮挡参考矢量
  finalizeOverlayPlacement(project, canvas, raw, false);
  return true;
}

bool QgisAuxiliaryLayerHelper::addCatalogAssetAsOverlay(QgsProject *project, QgsMapCanvas *canvas,
                                                        QgisLayerService *layerSvc,
                                                        DataCatalog *catalog,
                                                        const QString &projectDir,
                                                        const QString &assetId, bool markLocked,
                                                        QString *error)
{
  if (!project || !catalog || assetId.trimmed().isEmpty())
  {
    if (error)
      *error = QObject::tr("数据目录或资产标识无效");
    return false;
  }
  const CatalogAsset asset = catalog->assetById(assetId);
  if (asset.id.isEmpty())
  {
    if (error)
      *error = QObject::tr("未找到资产：%1").arg(assetId);
    return false;
  }
  const CatalogVersion ver = catalog->currentVersion(assetId);
  const QString declaredId = ver.extra.value(QStringLiteral("layer_id")).toString();
  if (asset.type == QLatin1String("source_sink_system"))
  {
    const QString gpkg = resolveAssetDiskPath(ver, projectDir);
    return addSourceSinkAssetOverlay(project, canvas, asset, gpkg, markLocked, error);
  }
  if (!declaredId.isEmpty() && layerSvc && !layerSvc->declaration(declaredId).layerId.isEmpty())
    return addDeclaredLayerAsOverlay(project, canvas, layerSvc, declaredId, markLocked, error);
  const QString diskPath = resolveAssetDiskPath(ver, projectDir);
  if (diskPath.isEmpty())
  {
    if (error)
      *error = QObject::tr("资产「%1」没有可叠加的空间文件路径").arg(asset.displayName);
    return false;
  }
  return addExternalFileAsOverlay(project, canvas, layerSvc, diskPath,
                                  asset.displayName, markLocked, error);
}

QVector<QgisAuxiliaryLayerHelper::AuxiliaryCandidate>
QgisAuxiliaryLayerHelper::collectCandidates(QgsProject *project, QgisLayerService *layerSvc,
                                            DataCatalog *catalog, const QString &activeHorizon,
                                            const QString &activeUnitId)
{
  QVector<AuxiliaryCandidate> out;
  QSet<QString> seenKeys;
  if (layerSvc)
  {
    for (const LayerDeclaration &d : layerSvc->declared())
    {
      if (d.layerId.isEmpty())
        continue;
      AuxiliaryCandidate c;
      c.id = d.layerId;
      c.title = d.title.trimmed().isEmpty() ? d.layerId : d.title;
      c.category = classifyCandidateCategory(d.layerId + QLatin1Char(' ') + d.type, d.group);
      c.groupLabel = categoryLabelForType(c.category);
      c.horizonOrUnit = d.horizon;
      c.sourcePath = d.source;
      c.kind = QStringLiteral("declared");
      c.alreadyLoaded = isLayerVisibleInProject(project, d.layerId);
      c.recommended = isHorizonMatched(d.horizon, activeHorizon) ||
                      d.layerId == QLatin1String("seismic.section_markers") ||
                      d.layerId.startsWith(QLatin1String("source_sink."));
      out.append(c);
      seenKeys.insert(QStringLiteral("declared:") + d.layerId);
    }
  }
  if (catalog)
  {
    for (const CatalogAsset &asset : catalog->assets())
    {
      if (!isOverlayableAssetType(asset.type))
        continue;
      const CatalogVersion ver = catalog->currentVersion(asset.id);
      const QString declaredId = ver.extra.value(QStringLiteral("layer_id")).toString();
      if (!declaredId.isEmpty() && seenKeys.contains(QStringLiteral("declared:") + declaredId))
        continue;
      QString unitId;
      const QString label = assetHorizonOrUnit(ver, &unitId);
      const QString topH = ver.extra.value(QStringLiteral("top_horizon")).toString();
      const QString baseH = ver.extra.value(QStringLiteral("base_horizon")).toString();
      const QString assetH = ver.extra.value(QStringLiteral("horizon")).toString();
      AuxiliaryCandidate c;
      c.id = asset.id;
      c.title = asset.displayName.trimmed().isEmpty() ? asset.id : asset.displayName;
      c.category = classifyCandidateCategory(asset.type, asset.format);
      c.groupLabel = categoryLabelForType(c.category);
      c.horizonOrUnit = label;
      c.sourcePath = ver.path.isEmpty() ? ver.sourceUri : ver.path;
      c.kind = asset.type == QLatin1String("source_sink_system")
                   ? QStringLiteral("sourcesink")
                   : QStringLiteral("asset");
      c.alreadyLoaded = (c.kind == QLatin1String("sourcesink"))
                            ? isLayerVisibleInProject(
                                  project, QStringLiteral("aux.source_sink.%1.sources").arg(asset.id))
                            : (!declaredId.isEmpty() && isLayerVisibleInProject(project, declaredId));
      const bool unitHit = !activeUnitId.isEmpty() && unitId == activeUnitId;
      const bool horHit = isHorizonMatched(assetH, activeHorizon) ||
                          isHorizonMatched(topH, activeHorizon) ||
                          isHorizonMatched(baseH, activeHorizon);
      c.recommended = unitHit || horHit;
      out.append(c);
    }
  }
  return out;
}

QVector<QgisAuxiliaryLayerHelper::AuxiliaryCandidate>
QgisAuxiliaryLayerHelper::collectCandidates(QgisProjectService *projectSvc,
                                            QgisLayerService *layerSvc,
                                            DataCatalog *catalog, const QString &activeHorizon,
                                            const QString &activeUnitId)
{
  return collectCandidates(projectSvc ? projectSvc->project() : nullptr,
                           layerSvc, catalog, activeHorizon, activeUnitId);
}

bool QgisAuxiliaryLayerHelper::addCandidateAsOverlay(QgisProjectService *projectSvc,
                                                     QgisCanvasController *canvasCtl,
                                                     QgisLayerService *layerSvc,
                                                     DataCatalog *catalog,
                                                     const QString &projectDir,
                                                     const AuxiliaryCandidate &candidate,
                                                     bool markLocked,
                                                     QString *error)
{
  QgsProject *proj = projectSvc ? projectSvc->project() : nullptr;
  QgsMapCanvas *canvas = canvasCtl ? canvasCtl->canvasIfCreated() : nullptr;
  if (candidate.kind == QLatin1String("declared"))
    return addDeclaredLayerAsOverlay(proj, canvas, layerSvc, candidate.id, markLocked, error);
  return addCatalogAssetAsOverlay(proj, canvas, layerSvc, catalog, projectDir,
                                  candidate.id, markLocked, error);
}

bool QgisAuxiliaryLayerHelper::addExternalFileAsOverlay(QgisProjectService *projectSvc,
                                                        QgisCanvasController *canvasCtl,
                                                        QgisLayerService *layerSvc,
                                                        const QString &filePath,
                                                        const QString &displayTitle,
                                                        bool markLocked,
                                                        QString *error)
{
  QgsProject *proj = projectSvc ? projectSvc->project() : nullptr;
  QgsMapCanvas *canvas = canvasCtl ? canvasCtl->canvasIfCreated() : nullptr;
  return addExternalFileAsOverlay(proj, canvas, layerSvc, filePath, displayTitle, markLocked, error);
}

bool QgisAuxiliaryLayerHelper::addXyzBasemapAsOverlay(QgisProjectService *projectSvc,
                                                      QgisCanvasController *canvasCtl,
                                                      const XyzOverlayRequest &request,
                                                      QString *error)
{
  QgsProject *proj = projectSvc ? projectSvc->project() : nullptr;
  QgsMapCanvas *canvas = canvasCtl ? canvasCtl->canvasIfCreated() : nullptr;
  return addXyzBasemapAsOverlay(proj, canvas, request.title, request.urlTemplate,
                                request.maxZoom, error);
}

bool QgisAuxiliaryLayerHelper::addCatalogAssetAsOverlay(QgisProjectService *projectSvc,
                                                        QgisCanvasController *canvasCtl,
                                                        QgisLayerService *layerSvc,
                                                        DataCatalog *catalog,
                                                        const QString &projectDir,
                                                        const QString &assetId, bool markLocked,
                                                        QString *error)
{
  QgsProject *proj = projectSvc ? projectSvc->project() : nullptr;
  QgsMapCanvas *canvas = canvasCtl ? canvasCtl->canvasIfCreated() : nullptr;
  return addCatalogAssetAsOverlay(proj, canvas, layerSvc, catalog, projectDir,
                                  assetId, markLocked, error);
}

QgisAuxiliaryLayerHelper::DropPayload
QgisAuxiliaryLayerHelper::parseOverlayDrop(const QMimeData *mime)
{
  DropPayload out;
  if (!mime)
    return out;
  static constexpr const char *kAssetIdsMime = "application/x-paleo-asset-ids";
  static constexpr const char *kDataItemMime = "application/x-paleo-dataitem";
  if (mime->hasFormat(QLatin1String(kAssetIdsMime)))
  {
    const QString raw = QString::fromUtf8(mime->data(QLatin1String(kAssetIdsMime)));
    for (const QString &id : raw.split(QLatin1Char(';'), Qt::SkipEmptyParts))
    {
      const QString clean = id.trimmed();
      if (!clean.isEmpty() && !out.assetIds.contains(clean))
        out.assetIds.append(clean);
    }
  }
  if (mime->hasFormat(QLatin1String(kDataItemMime)))
  {
    const QJsonDocument doc = QJsonDocument::fromJson(mime->data(QLatin1String(kDataItemMime)));
    if (doc.isObject())
    {
      const QJsonObject obj = doc.object();
      const QString kind = obj.value(QStringLiteral("kind")).toString();
      const QString id = obj.value(QStringLiteral("id")).toString().trimmed();
      if (!id.isEmpty())
      {
        if (kind == QLatin1String("catalog_asset") && !out.assetIds.contains(id))
          out.assetIds.append(id);
        else if (kind == QLatin1String("qgis_layer") && !out.declaredLayerIds.contains(id))
          out.declaredLayerIds.append(id);
      }
    }
  }
  if (mime->hasUrls())
  {
    for (const QUrl &url : mime->urls())
    {
      if (!url.isLocalFile())
        continue;
      const QString path = url.toLocalFile();
      const QString ext = QFileInfo(path).suffix().toLower();
      if ((isVectorExtension(ext) || isRasterExtension(ext)) && !out.localFiles.contains(path))
        out.localFiles.append(path);
    }
  }
  return out;
}

bool QgisAuxiliaryLayerHelper::canAcceptOverlayDrop(const QMimeData *mime)
{
  return !parseOverlayDrop(mime).isEmpty();
}

int QgisAuxiliaryLayerHelper::applyOverlayDrop(QgisProjectService *projectSvc,
                                               QgisCanvasController *canvasCtl,
                                               QgisLayerService *layerSvc,
                                               DataCatalog *catalog,
                                               const QString &projectDir,
                                               const QStringList &assetIds,
                                               const QStringList &declaredLayerIds,
                                               const QStringList &localFiles,
                                               bool markLocked,
                                               QStringList *errorsOut)
{
  int added = 0;
  auto recordErr = [&](const QString &e) {
    if (errorsOut && !e.isEmpty())
      errorsOut->append(e);
  };
  for (const QString &assetId : assetIds)
  {
    QString err;
    if (addCatalogAssetAsOverlay(projectSvc, canvasCtl, layerSvc, catalog,
                                 projectDir, assetId, markLocked, &err))
      ++added;
    else
      recordErr(err);
  }
  QgsProject *proj = projectSvc ? projectSvc->project() : nullptr;
  QgsMapCanvas *canvas = canvasCtl ? canvasCtl->canvasIfCreated() : nullptr;
  for (const QString &layerId : declaredLayerIds)
  {
    QString err;
    if (addDeclaredLayerAsOverlay(proj, canvas, layerSvc, layerId, markLocked, &err))
      ++added;
    else
      recordErr(err);
  }
  for (const QString &file : localFiles)
  {
    QString err;
    if (addExternalFileAsOverlay(projectSvc, canvasCtl, layerSvc, file, QString(),
                                 markLocked, &err))
      ++added;
    else
      recordErr(err);
  }
  return added;
}
