// 层：QGIS 封装
#include "spatialcompanionlayerregistry.h"

#include "constraintcrs.h"
#include "qgiscanvascontroller.h"
#include "qgislayerorganizer.h"
#include "qgisprojectservice.h"

#include <qgis.h>
#include <qgscoordinatereferencesystem.h>
#include <qgsfeature.h>
#include <qgsrenderer.h>
#include <qgsfield.h>
#include <qgsfields.h>
#include <qgsfillsymbol.h>
#include <qgsfillsymbollayer.h>
#include <qgsgeometry.h>
#include <qgslayertree.h>
#include <qgslayertreegroup.h>
#include <qgslayertreelayer.h>
#include <qgslinesymbol.h>
#include <qgslinesymbollayer.h>
#include <qgsmapcanvas.h>
#include <qgsmarkersymbol.h>
#include <qgsmarkersymbollayer.h>
#include <qgspointxy.h>
#include <qgsproject.h>
#include <qgssinglesymbolrenderer.h>
#include <qgsvectordataprovider.h>
#include <qgsvectorlayer.h>

#include <QColor>
#include <QCryptographicHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaType>
#include <QScopedValueRollback>
#include <QSet>

#include <cmath>
#include <memory>

namespace {

using paleo::workspace::CompanionFeature;
using paleo::workspace::CompanionGeometryKind;
using paleo::workspace::LinkageChannel;
using paleo::workspace::SpatialCompanionFootprint;

const QString kRefGroup = QStringLiteral("06_Reference");
const QString kPropPaleoId = QStringLiteral("paleoLayerId");
const QString kPropLocked = QStringLiteral("paleo.locked");
const QString kPropSnapEnabled = QStringLiteral("paleo.snapEnabled");
const QString kPropCompanion = QStringLiteral("paleo.companionLayer");
const QString kPropCompanionGroup = QStringLiteral("paleo.companionGroup");
const QString kPropCompanionViewId = QStringLiteral("paleo.companionViewId");
const QString kPropCompanionFpId = QStringLiteral("paleo.companionFootprintId");
const QString kPropCompanionType = QStringLiteral("paleo.companionSourceViewType");
const QString kPropAuxOverlay = QStringLiteral("paleo.auxiliaryOverlay");
const QString kPropPinned = QStringLiteral("paleo.pinnedFromCompanion");

bool isFinitePoint(const QPointF &pt) {
  return std::isfinite(pt.x()) && std::isfinite(pt.y());
}

QgsCoordinateReferenceSystem resolveFootprintCrs(const QString &crsSpec,
                                                 const QgsProject *project) {
  const QString trimmed = crsSpec.trimmed();
  if (!trimmed.isEmpty()) {
    const QgsCoordinateReferenceSystem parsed =
        trimmed.contains(QLatin1Char('['))
            ? QgsCoordinateReferenceSystem::fromWkt(trimmed)
            : QgsCoordinateReferenceSystem(trimmed);
    if (parsed.isValid()) {
      return parsed;
    }
  }
  if (project && project->crs().isValid()) {
    return project->crs();
  }
  return paleo::constraintcrs::storeCrs();
}

QString memoryUriFor(CompanionGeometryKind kind, const QgsCoordinateReferenceSystem &crs) {
  const QString geom = paleo::workspace::companionGeometryKindName(kind);
  const QString auth = crs.authid().trimmed();
  if (!auth.isEmpty()) {
    return QStringLiteral("%1?crs=%2").arg(geom, auth);
  }
  return geom;
}

QString defaultStrokeColor(const SpatialCompanionFootprint &fp) {
  if (fp.footprintId == QLatin1String("section_line")) {
    return QStringLiteral("#1B73D0");
  }
  const QString low = fp.sourceViewType.toLower();
  if (low.contains(QStringLiteral("well"))) {
    return QStringLiteral("#1B73D0");
  }
  if (fp.geometryKind == CompanionGeometryKind::Polygon) {
    return QStringLiteral("#2E7D32");
  }
  return QStringLiteral("#D94E28");
}

QString defaultFillColor(const SpatialCompanionFootprint &fp) {
  if (!fp.fillColorHex.trimmed().isEmpty()) {
    return fp.fillColorHex.trimmed();
  }
  return QStringLiteral("#2E7D3238");
}

QString styleSignature(const SpatialCompanionFootprint &fp) {
  const QString stroke = fp.strokeColorHex.trimmed().isEmpty()
                             ? defaultStrokeColor(fp)
                             : fp.strokeColorHex.trimmed();
  return QStringLiteral("%1|%2|%3|%4|%5")
      .arg(static_cast<int>(fp.geometryKind))
      .arg(stroke, defaultFillColor(fp))
      .arg(fp.strokeWidthMm, 0, 'f', 2)
      .arg(fp.dashed ? 1 : 0);
}

void applyCompanionStyle(QgsVectorLayer *layer, const SpatialCompanionFootprint &fp) {
  if (!layer) {
    return;
  }
  const QString strokeHex = fp.strokeColorHex.trimmed().isEmpty()
                                ? defaultStrokeColor(fp)
                                : fp.strokeColorHex.trimmed();
  const QColor stroke(strokeHex);
  const double widthMm = fp.strokeWidthMm > 0.05 ? fp.strokeWidthMm : 0.6;
  if (fp.geometryKind == CompanionGeometryKind::Point) {
    auto *marker = new QgsSimpleMarkerSymbolLayer(Qgis::MarkerShape::Circle);
    marker->setSize(3.0);
    marker->setSizeUnit(Qgis::RenderUnit::Millimeters);
    marker->setColor(stroke.isValid() ? stroke : QColor(QStringLiteral("#D94E28")));
    marker->setStrokeColor(Qt::white);
    marker->setStrokeWidth(0.5);
    marker->setStrokeWidthUnit(Qgis::RenderUnit::Millimeters);
    QgsSymbolLayerList layers{marker};
    layer->setRenderer(new QgsSingleSymbolRenderer(new QgsMarkerSymbol(layers)));
    return;
  }
  if (fp.geometryKind == CompanionGeometryKind::Polygon) {
    auto *fill = new QgsSimpleFillSymbolLayer();
    const QColor fillColor(defaultFillColor(fp));
    fill->setColor(fillColor.isValid() ? fillColor : QColor(46, 125, 50, 56));
    fill->setStrokeColor(stroke.isValid() ? stroke : QColor(QStringLiteral("#2E7D32")));
    fill->setStrokeWidth(widthMm);
    fill->setStrokeWidthUnit(Qgis::RenderUnit::Millimeters);
    fill->setStrokeStyle(fp.dashed ? Qt::DashLine : Qt::SolidLine);
    QgsSymbolLayerList layers{fill};
    layer->setRenderer(new QgsSingleSymbolRenderer(new QgsFillSymbol(layers)));
    return;
  }
  auto *line = new QgsSimpleLineSymbolLayer();
  line->setColor(stroke.isValid() ? stroke : QColor(QStringLiteral("#D94E28")));
  line->setWidth(widthMm);
  line->setWidthUnit(Qgis::RenderUnit::Millimeters);
  line->setPenStyle(fp.dashed ? Qt::DashLine : Qt::SolidLine);
  QgsSymbolLayerList layers{line};
  layer->setRenderer(new QgsSingleSymbolRenderer(new QgsLineSymbol(layers)));
}

QgsFields companionFields() {
  QgsFields fields;
  fields.append(QgsField(QStringLiteral("featureKey"), QMetaType::QString));
  fields.append(QgsField(QStringLiteral("label"), QMetaType::QString));
  fields.append(QgsField(QStringLiteral("role"), QMetaType::QString));
  fields.append(QgsField(QStringLiteral("sectionId"), QMetaType::QString));
  fields.append(QgsField(QStringLiteral("markerId"), QMetaType::QString));
  fields.append(QgsField(QStringLiteral("wellId"), QMetaType::QString));
  fields.append(QgsField(QStringLiteral("unitId"), QMetaType::QString));
  fields.append(QgsField(QStringLiteral("twtMs"), QMetaType::Double));
  fields.append(QgsField(QStringLiteral("extraJson"), QMetaType::QString));
  return fields;
}

QgsGeometry buildGeometry(CompanionGeometryKind kind, const QVector<QPointF> &vertices) {
  if (kind == CompanionGeometryKind::Point) {
    for (const QPointF &pt : vertices) {
      if (isFinitePoint(pt)) {
        return QgsGeometry::fromPointXY(QgsPointXY(pt.x(), pt.y()));
      }
    }
    return {};
  }
  if (kind == CompanionGeometryKind::Polygon) {
    QgsPolylineXY ring;
    ring.reserve(vertices.size() + 1);
    for (const QPointF &pt : vertices) {
      if (isFinitePoint(pt)) {
        ring.append(QgsPointXY(pt.x(), pt.y()));
      }
    }
    if (ring.size() < 3) {
      return {};
    }
    if (ring.first() != ring.last()) {
      ring.append(ring.first());
    }
    if (ring.size() < 4) {
      return {};
    }
    return QgsGeometry::fromPolygonXY(QgsPolygonXY{ring});
  }
  QgsPolylineXY line;
  line.reserve(vertices.size());
  for (const QPointF &pt : vertices) {
    if (isFinitePoint(pt)) {
      line.append(QgsPointXY(pt.x(), pt.y()));
    }
  }
  if (line.size() < 2) {
    return {};
  }
  return QgsGeometry::fromPolylineXY(line);
}

QgsFeatureList buildFeatures(const QgsFields &fields, const SpatialCompanionFootprint &fp) {
  QgsFeatureList out;
  for (const CompanionFeature &src : fp.features) {
    const QgsGeometry geom = buildGeometry(fp.geometryKind, src.vertices);
    if (geom.isNull() || geom.isEmpty()) {
      continue;
    }
    QgsFeature feat(fields);
    feat.setGeometry(geom);
    feat.setAttribute(QStringLiteral("featureKey"), src.featureKey);
    feat.setAttribute(QStringLiteral("label"), src.label);
    feat.setAttribute(QStringLiteral("role"), src.role);
    feat.setAttribute(QStringLiteral("sectionId"),
                      src.attributes.value(QStringLiteral("sectionId")).toString());
    feat.setAttribute(QStringLiteral("markerId"),
                      src.attributes.value(QStringLiteral("markerId")).toString());
    feat.setAttribute(QStringLiteral("wellId"),
                      src.attributes.value(QStringLiteral("wellId")).toString());
    feat.setAttribute(QStringLiteral("unitId"),
                      src.attributes.value(QStringLiteral("unitId")).toString());
    bool twtOk = false;
    const double twt = src.attributes.value(QStringLiteral("twtMs")).toDouble(&twtOk);
    if (twtOk && std::isfinite(twt)) {
      feat.setAttribute(QStringLiteral("twtMs"), twt);
    }
    const QJsonObject extraObj = QJsonObject::fromVariantMap(src.attributes);
    feat.setAttribute(QStringLiteral("extraJson"),
                      QString::fromUtf8(QJsonDocument(extraObj).toJson(QJsonDocument::Compact)));
    out.append(feat);
  }
  return out;
}

bool geometryKindMatches(const QgsVectorLayer *layer, CompanionGeometryKind kind) {
  if (!layer) {
    return false;
  }
  switch (kind) {
  case CompanionGeometryKind::Point:
    return layer->geometryType() == Qgis::GeometryType::Point;
  case CompanionGeometryKind::Polyline:
    return layer->geometryType() == Qgis::GeometryType::Line;
  case CompanionGeometryKind::Polygon:
    return layer->geometryType() == Qgis::GeometryType::Polygon;
  }
  return false;
}

QgsLayerTreeGroup *findCompanionGroup(QgsLayerTree *root) {
  if (!root) {
    return nullptr;
  }
  for (QgsLayerTreeNode *node : root->children()) {
    if (QgsLayerTree::isGroup(node) && node->customProperty(kPropCompanionGroup).toBool()) {
      return QgsLayerTree::toGroup(node);
    }
  }
  return nullptr;
}

QgsLayerTreeGroup *ensureCompanionGroup(QgsLayerTree *root) {
  if (!root) {
    return nullptr;
  }
  if (QgsLayerTreeGroup *existing = findCompanionGroup(root)) {
    return existing;
  }
  QgsLayerTreeGroup *grp = root->insertGroup(0, SpatialCompanionLayerRegistry::tr("联动参考"));
  grp->setCustomProperty(kPropCompanionGroup, true);
  grp->setItemVisibilityChecked(true);
  return grp;
}

QgsLayerTreeGroup *ensureReferenceGroup(QgsLayerTree *root) {
  if (!root) {
    return nullptr;
  }
  if (QgsLayerTreeGroup *existing = root->findGroup(kRefGroup)) {
    return existing;
  }
  const int insertAt = findCompanionGroup(root) ? 1 : 0;
  QgsLayerTreeGroup *grp = root->insertGroup(insertAt, kRefGroup);
  grp->setItemVisibilityChecked(true);
  return grp;
}

QgsVectorLayer *resolveLayerByKey(QgsProject *proj, const QString &layerKey) {
  if (!proj || layerKey.trimmed().isEmpty()) {
    return nullptr;
  }
  if (QgsVectorLayer *direct = qobject_cast<QgsVectorLayer *>(proj->mapLayer(layerKey))) {
    return direct;
  }
  const auto all = proj->mapLayers();
  for (auto it = all.constBegin(); it != all.constEnd(); ++it) {
    if (it.value() && it.value()->customProperty(kPropPaleoId).toString() == layerKey) {
      return qobject_cast<QgsVectorLayer *>(it.value());
    }
  }
  return nullptr;
}

QString cloneMemoryUri(const QgsVectorLayer *src) {
  QString geom = QStringLiteral("LineString");
  switch (src->geometryType()) {
  case Qgis::GeometryType::Point:
    geom = QStringLiteral("Point");
    break;
  case Qgis::GeometryType::Polygon:
    geom = QStringLiteral("Polygon");
    break;
  default:
    geom = QStringLiteral("LineString");
    break;
  }
  const QString auth = src->crs().authid().trimmed();
  if (!auth.isEmpty()) {
    return QStringLiteral("%1?crs=%2").arg(geom, auth);
  }
  return geom;
}

QString shortHashHex(const QString &text) {
  const QByteArray digest = QCryptographicHash::hash(text.toUtf8(), QCryptographicHash::Sha1);
  return QString::fromLatin1(digest.toHex().left(10));
}

QString footprintDisplayTitle(const SpatialCompanionFootprint &fp) {
  const QString clean = fp.title.trimmed();
  return clean.isEmpty() ? fp.footprintId.trimmed() : clean;
}

void stampCompanionProperties(QgsVectorLayer *layer,
                              const QString &canonicalKey,
                              const SpatialCompanionFootprint &fp) {
  layer->setCustomProperty(kPropPaleoId, canonicalKey);
  layer->setCustomProperty(kPropCompanion, true);
  layer->setCustomProperty(kPropCompanionViewId, fp.viewInstanceId);
  layer->setCustomProperty(kPropCompanionFpId, fp.footprintId);
  layer->setCustomProperty(kPropCompanionType, fp.sourceViewType);
  layer->setCustomProperty(kPropLocked, true);
  layer->setCustomProperty(kPropSnapEnabled, fp.snappable);
  layer->setReadOnly(true);
}

QgsProject *activeProject(QgisProjectService *projectSvc) {
  return projectSvc ? projectSvc->project() : QgsProject::instance();
}

} // namespace

SpatialCompanionLayerRegistry::SpatialCompanionLayerRegistry(QgisProjectService *projectSvc,
                                                             QgisCanvasController *canvasCtl,
                                                             QObject *parent)
    : QObject(parent), m_projectSvc(projectSvc), m_canvasCtl(canvasCtl) {
  bindProjectSignals();
}

SpatialCompanionLayerRegistry::~SpatialCompanionLayerRegistry() {
  unbindProjectSignals();
}

void SpatialCompanionLayerRegistry::setProjectService(QgisProjectService *projectSvc) {
  if (m_projectSvc == projectSvc) {
    return;
  }
  clearAllLiveLayers();
  unbindProjectSignals();
  m_projectSvc = projectSvc;
  m_layerIds.clear();
  m_styleSig.clear();
  bindProjectSignals();
  reconcileAll();
}

void SpatialCompanionLayerRegistry::setCanvasController(QgisCanvasController *canvasCtl) {
  m_canvasCtl = canvasCtl;
}

void SpatialCompanionLayerRegistry::setTargetChannel(LinkageChannel channel) {
  if (m_targetChannel == channel) {
    return;
  }
  m_targetChannel = channel;
  reconcileAll();
}

void SpatialCompanionLayerRegistry::bindProjectSignals() {
  if (m_projectSvc) {
    connect(m_projectSvc, &QgisProjectService::projectOpened, this, [this] {
      if (m_layersWillRemoveConn) {
        QObject::disconnect(m_layersWillRemoveConn);
      }
      if (QgsProject *proj = activeProject(m_projectSvc)) {
        m_layersWillRemoveConn =
            connect(proj, qOverload<const QStringList &>(&QgsProject::layersWillBeRemoved), this,
                    [this](const QStringList &ids) {
                      if (m_removingInternally) {
                        return;
                      }
                      const QSet<QString> removedSet(ids.cbegin(), ids.cend());
                      for (auto it = m_layerIds.begin(); it != m_layerIds.end();) {
                        if (removedSet.contains(it.value())) {
                          m_styleSig.remove(it.key());
                          it = m_layerIds.erase(it);
                        } else {
                          ++it;
                        }
                      }
                    });
      }
      m_layerIds.clear();
      m_styleSig.clear();
      reconcileAll();
    });
    connect(m_projectSvc, &QgisProjectService::projectClosed, this, [this] {
      m_layerIds.clear();
      m_styleSig.clear();
    });
  }
  if (QgsProject *proj = activeProject(m_projectSvc)) {
    m_layersWillRemoveConn =
        connect(proj, qOverload<const QStringList &>(&QgsProject::layersWillBeRemoved), this,
                [this](const QStringList &ids) {
                  if (m_removingInternally) {
                    return;
                  }
                  const QSet<QString> removedSet(ids.cbegin(), ids.cend());
                  for (auto it = m_layerIds.begin(); it != m_layerIds.end();) {
                    if (removedSet.contains(it.value())) {
                      m_styleSig.remove(it.key());
                      it = m_layerIds.erase(it);
                    } else {
                      ++it;
                    }
                  }
                });
  }
}

void SpatialCompanionLayerRegistry::unbindProjectSignals() {
  if (m_layersWillRemoveConn) {
    QObject::disconnect(m_layersWillRemoveConn);
    m_layersWillRemoveConn = {};
  }
  if (m_projectSvc) {
    disconnect(m_projectSvc, nullptr, this, nullptr);
  }
}

void SpatialCompanionLayerRegistry::reconcileAll() {
  const QVector<SpatialCompanionFootprint> snapshot = m_footprints.values().toVector();
  for (const SpatialCompanionFootprint &fp : snapshot) {
    upsertFootprint(fp);
  }
}

void SpatialCompanionLayerRegistry::upsertFootprint(const SpatialCompanionFootprint &footprint) {
  if (!footprint.isValid()) {
    return;
  }
  const QString key = footprint.canonicalKey();
  m_footprints.insert(key, footprint);

  if (m_targetChannel == LinkageChannel::None || footprint.channel != m_targetChannel) {
    const bool hadLive = m_layerIds.contains(key);
    removeLiveLayerForKey(key);
    pruneEmptyCompanionGroup();
    if (hadLive) {
      emit companionLayerRemoved(footprint.viewInstanceId, footprint.footprintId);
    }
    return;
  }

  QgsProject *proj = activeProject(m_projectSvc);
  if (!proj || !proj->layerTreeRoot()) {
    return;
  }
  const QgsCoordinateReferenceSystem crs = resolveFootprintCrs(footprint.crsWktOrAuthId, proj);
  const QString displayTitle = footprintDisplayTitle(footprint);
  const QString newStyleSig = styleSignature(footprint);

  const QString existingId = m_layerIds.value(key);
  QgsVectorLayer *existing =
      existingId.isEmpty() ? nullptr : qobject_cast<QgsVectorLayer *>(proj->mapLayer(existingId));

  if (existing && geometryKindMatches(existing, footprint.geometryKind)) {
    if (existing->name() != displayTitle) {
      existing->setName(displayTitle);
    }
    if (crs.isValid() && existing->crs() != crs) {
      existing->setCrs(crs);
    }
    if (QgsVectorDataProvider *provider = existing->dataProvider()) {
      provider->truncate();
      QgsFeatureList feats = buildFeatures(existing->fields(), footprint);
      if (!feats.isEmpty()) {
        provider->addFeatures(feats);
      }
      existing->updateExtents();
    }
    existing->setCustomProperty(kPropSnapEnabled, footprint.snappable);
    if (m_styleSig.value(key) != newStyleSig) {
      applyCompanionStyle(existing, footprint);
      m_styleSig.insert(key, newStyleSig);
    }
    existing->triggerRepaint();
    if (m_canvasCtl) {
      if (QgsMapCanvas *c = m_canvasCtl->canvasIfCreated()) {
        c->refresh();
      }
    }
    emit companionLayerUpserted(footprint.viewInstanceId, footprint.footprintId, existing->id());
    return;
  }

  if (existing) {
    removeLiveLayerForKey(key);
  }

  auto layer = std::make_unique<QgsVectorLayer>(
      memoryUriFor(footprint.geometryKind, crs), displayTitle, QStringLiteral("memory"));
  if (!layer->isValid()) {
    return;
  }
  if (crs.isValid()) {
    layer->setCrs(crs);
  }
  const QgsFields fields = companionFields();
  if (QgsVectorDataProvider *provider = layer->dataProvider()) {
    provider->addAttributes(fields.toList());
    layer->updateFields();
    QgsFeatureList feats = buildFeatures(layer->fields(), footprint);
    if (!feats.isEmpty()) {
      provider->addFeatures(feats);
    }
    layer->updateExtents();
  }
  applyCompanionStyle(layer.get(), footprint);
  stampCompanionProperties(layer.get(), key, footprint);

  QgsVectorLayer *raw = layer.release();
  proj->addMapLayer(raw, false);
  QgsLayerTree *root = proj->layerTreeRoot();
  QgsLayerTreeGroup *grp = ensureCompanionGroup(root);
  if (grp) {
    QgsLayerTreeLayer *node = grp->insertLayer(0, raw);
    if (node) {
      node->setItemVisibilityChecked(footprint.visibleByDefault);
    }
  }
  QgisLayerOrganizer::slotIntoCustomOrder(root, raw);
  m_layerIds.insert(key, raw->id());
  m_styleSig.insert(key, newStyleSig);
  if (m_canvasCtl) {
    if (QgsMapCanvas *c = m_canvasCtl->canvasIfCreated()) {
      c->refresh();
    }
  }
  emit companionLayerUpserted(footprint.viewInstanceId, footprint.footprintId, raw->id());
}

void SpatialCompanionLayerRegistry::removeFootprint(const QString &viewInstanceId,
                                                    const QString &footprintId) {
  const QString viewId = viewInstanceId.trimmed();
  const QString fpId = footprintId.trimmed();
  const QString key = QStringLiteral("companion.%1.%2").arg(viewId, fpId);
  const bool existed = m_footprints.remove(key) > 0 || m_layerIds.contains(key);
  removeLiveLayerForKey(key);
  pruneEmptyCompanionGroup();
  if (existed) {
    if (m_canvasCtl) {
      if (QgsMapCanvas *c = m_canvasCtl->canvasIfCreated()) {
        c->refresh();
      }
    }
    emit companionLayerRemoved(viewId, fpId);
  }
}

void SpatialCompanionLayerRegistry::clearViewFootprints(const QString &viewInstanceId) {
  const QString viewId = viewInstanceId.trimmed();
  QVector<QPair<QString, QString>> removed;
  for (auto it = m_footprints.begin(); it != m_footprints.end();) {
    if (it.value().viewInstanceId == viewId) {
      removed.append({it.key(), it.value().footprintId});
      it = m_footprints.erase(it);
    } else {
      ++it;
    }
  }
  for (const auto &entry : removed) {
    removeLiveLayerForKey(entry.first);
  }
  pruneEmptyCompanionGroup();
  if (!removed.isEmpty() && m_canvasCtl) {
    if (QgsMapCanvas *c = m_canvasCtl->canvasIfCreated()) {
      c->refresh();
    }
  }
  for (const auto &entry : removed) {
    emit companionLayerRemoved(viewId, entry.second);
  }
}

void SpatialCompanionLayerRegistry::syncFromFootprints(
    const QVector<SpatialCompanionFootprint> &footprints) {
  QSet<QString> keep;
  for (const SpatialCompanionFootprint &fp : footprints) {
    if (fp.isValid()) {
      keep.insert(fp.canonicalKey());
    }
  }
  QVector<QPair<QString, QString>> stale;
  for (auto it = m_footprints.constBegin(); it != m_footprints.constEnd(); ++it) {
    if (!keep.contains(it.key())) {
      stale.append({it.value().viewInstanceId, it.value().footprintId});
    }
  }
  for (const auto &entry : stale) {
    removeFootprint(entry.first, entry.second);
  }
  for (const SpatialCompanionFootprint &fp : footprints) {
    upsertFootprint(fp);
  }
}

void SpatialCompanionLayerRegistry::clearAllLiveLayers() {
  const QStringList keys = m_layerIds.keys();
  for (const QString &key : keys) {
    removeLiveLayerForKey(key);
  }
  pruneEmptyCompanionGroup();
  if (m_canvasCtl) {
    if (QgsMapCanvas *c = m_canvasCtl->canvasIfCreated()) {
      c->refresh();
    }
  }
}

void SpatialCompanionLayerRegistry::removeLiveLayerForKey(const QString &canonicalKey) {
  m_styleSig.remove(canonicalKey);
  const QString layerId = m_layerIds.take(canonicalKey);
  if (layerId.isEmpty()) {
    return;
  }
  QgsProject *proj = activeProject(m_projectSvc);
  if (!proj || !proj->mapLayer(layerId)) {
    return;
  }
  QScopedValueRollback<bool> guard(m_removingInternally, true);
  proj->removeMapLayer(layerId);
}

void SpatialCompanionLayerRegistry::pruneEmptyCompanionGroup() {
  QgsProject *proj = activeProject(m_projectSvc);
  QgsLayerTree *root = proj ? proj->layerTreeRoot() : nullptr;
  if (!root) {
    return;
  }
  if (QgsLayerTreeGroup *grp = findCompanionGroup(root)) {
    if (grp->children().isEmpty()) {
      root->removeChildNode(grp);
    }
  }
}

bool SpatialCompanionLayerRegistry::pinLayerToReference(const QString &layerKey,
                                                        QString *outPinnedLayerId,
                                                        QString *error) {
  QgsProject *proj = activeProject(m_projectSvc);
  QgsVectorLayer *src = resolveLayerByKey(proj, layerKey);
  if (!proj || !proj->layerTreeRoot() || !src ||
      !src->customProperty(kPropCompanion).toBool()) {
    if (error) {
      *error = tr("未找到可固定的伴生参考图层");
    }
    return false;
  }

  const QString suffix = tr("（固定参考）");
  QString title = src->name().trimmed();
  if (!title.endsWith(suffix)) {
    title += suffix;
  }

  auto pinned = std::make_unique<QgsVectorLayer>(
      cloneMemoryUri(src), title, QStringLiteral("memory"));
  if (!pinned->isValid()) {
    if (error) {
      *error = tr("创建固定参考图层失败");
    }
    return false;
  }
  if (src->crs().isValid()) {
    pinned->setCrs(src->crs());
  }
  if (QgsVectorDataProvider *provider = pinned->dataProvider()) {
    provider->addAttributes(src->fields().toList());
    pinned->updateFields();
    QgsFeatureList cloned;
    QgsFeatureIterator it = src->getFeatures();
    QgsFeature feat;
    while (it.nextFeature(feat)) {
      QgsFeature copy(pinned->fields());
      copy.setGeometry(feat.geometry());
      copy.setAttributes(feat.attributes());
      cloned.append(copy);
    }
    if (!cloned.isEmpty()) {
      provider->addFeatures(cloned);
    }
    pinned->updateExtents();
  }
  if (src->renderer()) {
    pinned->setRenderer(src->renderer()->clone());
  }
  pinned->setOpacity(src->opacity());
  pinned->setBlendMode(src->blendMode());

  int seq = 0;
  QString pinnedKey;
  do {
    const QString seed = QStringLiteral("%1|%2|%3").arg(src->id(), title).arg(seq++);
    pinnedKey = QStringLiteral("pinned.companion.%1").arg(shortHashHex(seed));
  } while (resolveLayerByKey(proj, pinnedKey) != nullptr);

  pinned->setCustomProperty(kPropPaleoId, pinnedKey);
  pinned->setCustomProperty(kPropCompanion, false);
  pinned->setCustomProperty(kPropAuxOverlay, true);
  pinned->setCustomProperty(kPropPinned, true);
  pinned->setCustomProperty(kPropLocked, true);
  pinned->setCustomProperty(kPropSnapEnabled,
                            src->customProperty(kPropSnapEnabled, true).toBool());
  pinned->setReadOnly(true);

  QgsVectorLayer *raw = pinned.release();
  proj->addMapLayer(raw, false);
  QgsLayerTree *root = proj->layerTreeRoot();
  if (QgsLayerTreeGroup *refGroup = ensureReferenceGroup(root)) {
    QgsLayerTreeLayer *node = refGroup->insertLayer(0, raw);
    if (node) {
      node->setItemVisibilityChecked(true);
    }
  }
  QgisLayerOrganizer::slotIntoCustomOrder(root, raw);
  if (m_canvasCtl) {
    if (QgsMapCanvas *c = m_canvasCtl->canvasIfCreated()) {
      c->refresh();
    }
  }
  if (outPinnedLayerId) {
    *outPinnedLayerId = raw->id();
  }
  emit companionLayerPinned(src->id(), raw->id());
  return true;
}

QString SpatialCompanionLayerRegistry::companionLayerId(const QString &viewInstanceId,
                                                        const QString &footprintId) const {
  const QString key =
      QStringLiteral("companion.%1.%2").arg(viewInstanceId.trimmed(), footprintId.trimmed());
  return m_layerIds.value(key);
}

int SpatialCompanionLayerRegistry::activeCompanionLayerCount() const {
  return static_cast<int>(m_layerIds.size());
}
