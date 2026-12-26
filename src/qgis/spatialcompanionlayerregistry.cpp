// 层：QGIS 封装
#include "spatialcompanionlayerregistry.h"

#include "constraintcrs.h"
#include "qgiscanvascontroller.h"
#include "qgislayerorganizer.h"
#include "qgisprojectservice.h"

#include <qgis.h>
#include <qgscoordinatereferencesystem.h>
#include <qgscoordinatetransform.h>
#include <qgsexception.h>
#include <qgsfeature.h>
#include <qgsfeaturerequest.h>
#include <qgspallabeling.h>
#include <qgsrectangle.h>
#include <qgsrenderer.h>
#include <qgstextformat.h>
#include <qgsvectorlayerlabeling.h>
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

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>

namespace {

using paleo::workspace::CompanionFeature;
using paleo::workspace::CompanionGeometryKind;
using paleo::workspace::CompanionVisualState;
namespace DataItemKinds = paleo::workspace::DataItemKinds;
using paleo::workspace::DataItemRef;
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
const QString kPropObjKind = QStringLiteral("paleo.companionObjectKind");
const QString kPropObjId = QStringLiteral("paleo.companionObjectId");
const QString kPropVisualState = QStringLiteral("paleo.companionVisualState");

QString sourceKeyFor(const QString &viewInstanceId, const QString &footprintId) {
  return viewInstanceId.trimmed() + QLatin1Char('\x1f') + footprintId.trimmed();
}

int visualStateRank(CompanionVisualState st) {
  return static_cast<int>(st);
}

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
  return QStringLiteral("%1|%2|%3|%4|%5|%6")
      .arg(static_cast<int>(fp.geometryKind))
      .arg(stroke, defaultFillColor(fp))
      .arg(fp.strokeWidthMm, 0, 'f', 2)
      .arg(fp.dashed ? 1 : 0)
      .arg(static_cast<int>(fp.visualState));
}

void applyCompanionStyle(QgsVectorLayer *layer, const SpatialCompanionFootprint &fp) {
  if (!layer) return;
  const QString strokeHex = fp.strokeColorHex.trimmed().isEmpty()
                                ? defaultStrokeColor(fp)
                                : fp.strokeColorHex.trimmed();
  QColor stroke(strokeHex);
  if (!stroke.isValid()) {
    stroke = QColor(QStringLiteral("#D94E28"));
  }
  double widthMm = fp.strokeWidthMm > 0.05 ? fp.strokeWidthMm : 0.6;
  Qt::PenStyle penStyle = fp.dashed ? Qt::DashLine : Qt::SolidLine;
  double markerSizeMm = 3.0;
  if (fp.visualState == CompanionVisualState::Active) {
    if (fp.geometryKind == CompanionGeometryKind::Polyline && fp.objectRef.isValid()) {
      widthMm = std::max(widthMm, 1.1);
    }
    markerSizeMm = 3.4;
  } else if (fp.visualState == CompanionVisualState::OpenInactive) {
    if (fp.strokeColorHex.trimmed().isEmpty()) {
      stroke = QColor(QStringLiteral("#4A89C8"));
    }
    stroke.setAlpha(205);
    widthMm = std::min(widthMm, 0.7);
    penStyle = Qt::SolidLine;
    markerSizeMm = 2.8;
  } else if (fp.visualState == CompanionVisualState::ReferenceVisible) {
    if (fp.strokeColorHex.trimmed().isEmpty()) {
      stroke = QColor(QStringLiteral("#6C7A89"));
    }
    stroke.setAlpha(175);
    widthMm = std::min(widthMm, 0.55);
    penStyle = Qt::DashLine;
    markerSizeMm = 2.4;
  }

  if (fp.geometryKind == CompanionGeometryKind::Point) {
    auto *marker = new QgsSimpleMarkerSymbolLayer(Qgis::MarkerShape::Circle);
    marker->setSize(markerSizeMm);
    marker->setSizeUnit(Qgis::RenderUnit::Millimeters);
    marker->setColor(stroke);
    marker->setStrokeColor(Qt::white);
    marker->setStrokeWidth(0.5);
    marker->setStrokeWidthUnit(Qgis::RenderUnit::Millimeters);
    QgsSymbolLayerList layers{marker};
    layer->setRenderer(new QgsSingleSymbolRenderer(new QgsMarkerSymbol(layers)));
    layer->setLabelsEnabled(false);
    return;
  }
  if (fp.geometryKind == CompanionGeometryKind::Polygon) {
    auto *fill = new QgsSimpleFillSymbolLayer();
    const QColor fillColor(defaultFillColor(fp));
    fill->setColor(fillColor.isValid() ? fillColor : QColor(46, 125, 50, 56));
    fill->setStrokeColor(stroke);
    fill->setStrokeWidth(widthMm);
    fill->setStrokeWidthUnit(Qgis::RenderUnit::Millimeters);
    fill->setStrokeStyle(penStyle);
    QgsSymbolLayerList layers{fill};
    layer->setRenderer(new QgsSingleSymbolRenderer(new QgsFillSymbol(layers)));
    layer->setLabelsEnabled(false);
    return;
  }
  auto *line = new QgsSimpleLineSymbolLayer();
  line->setColor(stroke);
  line->setWidth(widthMm);
  line->setWidthUnit(Qgis::RenderUnit::Millimeters);
  line->setPenStyle(penStyle);
  QgsSymbolLayerList layers{line};
  layer->setRenderer(new QgsSingleSymbolRenderer(new QgsLineSymbol(layers)));
  if (fp.visualState == CompanionVisualState::Active && fp.objectRef.isValid()) {
    QgsPalLayerSettings pal;
    pal.fieldName = QStringLiteral("label");
    QgsTextFormat fmt;
    fmt.setSize(8.5);
    fmt.setColor(stroke);
    pal.setFormat(fmt);
    layer->setLabeling(new QgsVectorLayerSimpleLabeling(pal));
    layer->setLabelsEnabled(true);
  } else {
    layer->setLabelsEnabled(false);
  }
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
  fields.append(QgsField(QStringLiteral("paleo_object_kind"), QMetaType::QString));
  fields.append(QgsField(QStringLiteral("paleo_object_id"), QMetaType::QString));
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
    QString objKind = fp.objectRef.isValid()
                          ? fp.objectRef.kind
                          : src.attributes.value(QStringLiteral("paleo_object_kind")).toString();
    QString objId = fp.objectRef.isValid()
                        ? fp.objectRef.id
                        : src.attributes.value(QStringLiteral("paleo_object_id")).toString();
    if (objKind.isEmpty() && objId.isEmpty()) {
      const QString secId = src.attributes.value(QStringLiteral("sectionId")).toString();
      if (!secId.isEmpty()) {
        objKind = QString::fromLatin1(DataItemKinds::kSeismicSectionObject);
        objId = secId;
      }
    }
    feat.setAttribute(QStringLiteral("paleo_object_kind"), objKind);
    feat.setAttribute(QStringLiteral("paleo_object_id"), objId);
    const QJsonObject extraObj = QJsonObject::fromVariantMap(src.attributes);
    feat.setAttribute(QStringLiteral("extraJson"),
                      QString::fromUtf8(QJsonDocument(extraObj).toJson(QJsonDocument::Compact)));
    out.append(feat);
  }
  return out;
}

bool geometryKindMatches(const QgsVectorLayer *layer, CompanionGeometryKind kind) {
  if (!layer) return false;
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
  if (!root) return nullptr;
  for (QgsLayerTreeNode *node : root->children()) {
    if (QgsLayerTree::isGroup(node) && node->customProperty(kPropCompanionGroup).toBool()) {
      return QgsLayerTree::toGroup(node);
    }
  }
  return nullptr;
}

QgsLayerTreeGroup *ensureCompanionGroup(QgsLayerTree *root) {
  if (!root) return nullptr;
  if (QgsLayerTreeGroup *existing = findCompanionGroup(root)) {
    return existing;
  }
  QgsLayerTreeGroup *grp = root->insertGroup(0, SpatialCompanionLayerRegistry::tr("联动参考"));
  grp->setCustomProperty(kPropCompanionGroup, true);
  grp->setItemVisibilityChecked(true);
  return grp;
}

QgsLayerTreeGroup *ensureReferenceGroup(QgsLayerTree *root) {
  if (!root) return nullptr;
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
  if (fp.objectRef.isValid()) {
    layer->setCustomProperty(kPropObjKind, fp.objectRef.kind);
    layer->setCustomProperty(kPropObjId, fp.objectRef.id);
  }
  layer->setCustomProperty(kPropVisualState,
                           paleo::workspace::companionVisualStateName(fp.visualState));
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
  const auto attachLayerRemoval = [this] {
    if (m_layersWillRemoveConn) QObject::disconnect(m_layersWillRemoveConn);
    if (QgsProject *proj = activeProject(m_projectSvc)) {
      m_layersWillRemoveConn = connect(
          proj, qOverload<const QStringList &>(&QgsProject::layersWillBeRemoved), this,
          [this](const QStringList &ids) {
            if (m_removingInternally) return;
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
  };
  if (m_projectSvc) {
    connect(m_projectSvc, &QgisProjectService::projectOpened, this, [this, attachLayerRemoval] {
      attachLayerRemoval();
      m_layerIds.clear();
      m_styleSig.clear();
      reconcileAll();
    });
    connect(m_projectSvc, &QgisProjectService::projectClosed, this, [this] {
      m_layerIds.clear();
      m_styleSig.clear();
    });
  }
  attachLayerRemoval();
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
  const QStringList keys = m_sourcesByKey.keys();
  for (const QString &key : keys) {
    reconcileCanonicalKey(key);
  }
}

void SpatialCompanionLayerRegistry::upsertFootprint(const SpatialCompanionFootprint &rawFootprint) {
  if (!rawFootprint.isValid()) return;
  SpatialCompanionFootprint footprint = rawFootprint;
  footprint.viewInstanceId = footprint.viewInstanceId.trimmed();
  footprint.footprintId = footprint.footprintId.trimmed();
  if (footprint.viewInstanceId.isEmpty()) {
    if (const QString objKey = footprint.resolvedObjectKey(); !objKey.isEmpty())
      footprint.viewInstanceId = QStringLiteral("object:") + objKey;
  }
  const QString key = footprint.canonicalKey();
  const QString srcKey = sourceKeyFor(footprint.viewInstanceId, footprint.footprintId);
  const QString prevKey = m_sourceToCanonical.value(srcKey);
  if (!prevKey.isEmpty() && prevKey != key) {
    auto prevIt = m_sourcesByKey.find(prevKey);
    if (prevIt != m_sourcesByKey.end()) {
      prevIt.value().remove(srcKey);
      if (prevIt.value().isEmpty()) {
        m_sourcesByKey.erase(prevIt);
      }
    }
    reconcileCanonicalKey(prevKey);
  }
  m_sourceToCanonical.insert(srcKey, key);
  m_sourcesByKey[key].insert(srcKey, footprint);
  reconcileCanonicalKey(key);
}

void SpatialCompanionLayerRegistry::reconcileCanonicalKey(const QString &key) {
  const auto bucketIt = m_sourcesByKey.constFind(key);
  if (bucketIt == m_sourcesByKey.cend() || bucketIt.value().isEmpty()) {
    const SpatialCompanionFootprint prev = m_footprints.take(key);
    const bool hadLive = m_layerIds.contains(key);
    removeLiveLayerForKey(key);
    pruneEmptyCompanionGroup();
    if (hadLive && !prev.viewInstanceId.isEmpty()) emit companionLayerRemoved(prev.viewInstanceId, prev.footprintId);
    return;
  }

  std::optional<SpatialCompanionFootprint> selected;
  if (m_targetChannel != LinkageChannel::None) {
    for (auto it = bucketIt.value().constBegin(); it != bucketIt.value().constEnd(); ++it) {
      const SpatialCompanionFootprint &cand = it.value();
      if (cand.channel != m_targetChannel) {
        continue;
      }
      if (!selected.has_value() ||
          visualStateRank(cand.visualState) < visualStateRank(selected->visualState) ||
          (visualStateRank(cand.visualState) == visualStateRank(selected->visualState) &&
           cand.viewInstanceId < selected->viewInstanceId)) {
        selected = cand;
      }
    }
  }

  if (!selected.has_value()) {
    const SpatialCompanionFootprint prev = m_footprints.take(key);
    const bool hadLive = m_layerIds.contains(key);
    removeLiveLayerForKey(key);
    pruneEmptyCompanionGroup();
    if (hadLive && !prev.viewInstanceId.isEmpty()) {
      emit companionLayerRemoved(prev.viewInstanceId, prev.footprintId);
    }
    return;
  }

  const SpatialCompanionFootprint &footprint = *selected;
  m_footprints.insert(key, footprint);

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
    existing->setCustomProperty(kPropVisualState,
                                paleo::workspace::companionVisualStateName(footprint.visualState));
    if (footprint.objectRef.isValid()) {
      existing->setCustomProperty(kPropObjKind, footprint.objectRef.kind);
      existing->setCustomProperty(kPropObjId, footprint.objectRef.id);
    }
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
    if (QgsMapCanvas *c = m_canvasCtl->canvasIfCreated()) c->refresh();
  }
  emit companionLayerUpserted(footprint.viewInstanceId, footprint.footprintId, raw->id());
}

void SpatialCompanionLayerRegistry::removeFootprint(const QString &viewInstanceId,
                                                    const QString &footprintId) {
  const QString viewId = viewInstanceId.trimmed();
  const QString fpId = footprintId.trimmed();
  const QString srcKey = sourceKeyFor(viewId, fpId);
  const QString key = m_sourceToCanonical.contains(srcKey)
                          ? m_sourceToCanonical.take(srcKey)
                          : QStringLiteral("companion.%1.%2").arg(viewId, fpId);
  bool bucketEmptied = false;
  auto bucketIt = m_sourcesByKey.find(key);
  if (bucketIt != m_sourcesByKey.end()) {
    bucketIt.value().remove(srcKey);
    if (bucketIt.value().isEmpty()) {
      m_sourcesByKey.erase(bucketIt);
      bucketEmptied = true;
    }
  } else {
    bucketEmptied = m_footprints.contains(key) || m_layerIds.contains(key);
  }
  if (!bucketEmptied) {
    reconcileCanonicalKey(key);
    return;
  }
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
  QVector<QString> fpIds;
  const QString prefix = viewId + QLatin1Char('\x1f');
  for (auto it = m_sourceToCanonical.constBegin(); it != m_sourceToCanonical.constEnd(); ++it) {
    if (it.key().startsWith(prefix)) {
      fpIds.append(it.key().mid(prefix.size()));
    }
  }
  for (const QString &fpId : fpIds) {
    removeFootprint(viewId, fpId);
  }
}

void SpatialCompanionLayerRegistry::syncFromFootprints(
    const QVector<SpatialCompanionFootprint> &footprints) {
  QSet<QString> keepSources;
  for (const SpatialCompanionFootprint &fp : footprints) {
    if (fp.isValid()) {
      keepSources.insert(sourceKeyFor(fp.viewInstanceId, fp.footprintId));
    }
  }
  QVector<QPair<QString, QString>> stale;
  for (auto it = m_sourceToCanonical.constBegin(); it != m_sourceToCanonical.constEnd(); ++it) {
    if (!keepSources.contains(it.key())) {
      const int sep = it.key().indexOf(QLatin1Char('\x1f'));
      if (sep > 0) {
        stale.append({it.key().left(sep), it.key().mid(sep + 1)});
      }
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
    if (QgsMapCanvas *c = m_canvasCtl->canvasIfCreated()) c->refresh();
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

paleo::Result<QString> SpatialCompanionLayerRegistry::pinLayerToReference(const QString &layerKey) {
  QgsProject *proj = activeProject(m_projectSvc);
  QgsVectorLayer *src = resolveLayerByKey(proj, layerKey);
  if (!proj || !proj->layerTreeRoot() || !src ||
      !src->customProperty(kPropCompanion).toBool()) {
    return paleo::Result<QString>::error(
        QStringLiteral("companion.pin_not_found"),
        tr("未找到可固定的伴生参考图层"));
  }

  const QString suffix = tr("（固定参考）");
  QString title = src->name().trimmed();
  if (!title.endsWith(suffix)) {
    title += suffix;
  }

  auto pinned = std::make_unique<QgsVectorLayer>(
      cloneMemoryUri(src), title, QStringLiteral("memory"));
  if (!pinned->isValid()) {
    return paleo::Result<QString>::error(
        QStringLiteral("companion.pin_create_failed"),
        tr("创建固定参考图层失败"));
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
  pinned->setCustomProperty(kPropObjKind, src->customProperty(kPropObjKind).toString());
  pinned->setCustomProperty(kPropObjId, src->customProperty(kPropObjId).toString());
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
    if (QgsMapCanvas *c = m_canvasCtl->canvasIfCreated()) c->refresh();
  }
  const QString pinnedId = raw->id();
  emit companionLayerPinned(src->id(), pinnedId);
  return paleo::Result<QString>::ok(pinnedId);
}

QString SpatialCompanionLayerRegistry::companionLayerId(const QString &viewInstanceId,
                                                        const QString &footprintId) const {
  const QString srcKey = sourceKeyFor(viewInstanceId, footprintId);
  const QString key = m_sourceToCanonical.contains(srcKey)
                          ? m_sourceToCanonical.value(srcKey)
                          : QStringLiteral("companion.%1.%2").arg(viewInstanceId.trimmed(),
                                                                  footprintId.trimmed());
  return m_layerIds.value(key);
}

QString SpatialCompanionLayerRegistry::companionLayerIdForObject(
    const DataItemRef &objectRef, const QString &footprintId) const {
  if (!objectRef.isValid() || footprintId.trimmed().isEmpty()) return {};
  SpatialCompanionFootprint probe;
  probe.objectRef = objectRef;
  probe.footprintId = footprintId.trimmed();
  return m_layerIds.value(probe.canonicalKey());
}

int SpatialCompanionLayerRegistry::activeCompanionLayerCount() const {
  return static_cast<int>(m_layerIds.size());
}

std::optional<SpatialCompanionLayerRegistry::CompanionPickHit>
SpatialCompanionLayerRegistry::pickCompanionObjectAt(
    double x, double y, const QString &crsSpec, double toleranceMapUnits) const {
  QgsProject *proj = activeProject(m_projectSvc);
  if (!proj || !std::isfinite(x) || !std::isfinite(y) ||
      !std::isfinite(toleranceMapUnits) || toleranceMapUnits <= 0.0) {
    return std::nullopt;
  }
  const QgsCoordinateReferenceSystem srcCrs = resolveFootprintCrs(crsSpec, proj);
  QgsLayerTree *root = proj->layerTreeRoot();

  std::optional<CompanionPickHit> best; double bestNormDist = std::numeric_limits<double>::infinity();
  const auto allLayers = proj->mapLayers();
  for (auto it = allLayers.constBegin(); it != allLayers.constEnd(); ++it) {
    auto *vl = qobject_cast<QgsVectorLayer *>(it.value());
    if (!vl) continue;
    const bool isCompanion = vl->customProperty(kPropCompanion).toBool();
    const bool isPinned = vl->customProperty(kPropPinned).toBool();
    if (!isCompanion && !isPinned) continue;
    if (root) {
      if (QgsLayerTreeLayer *node = root->findLayer(vl->id())) {
        if (!node->isVisible()) continue;
      }
    }
    QgsPointXY queryPt(x, y);
    double layerTol = toleranceMapUnits;
    if (srcCrs.isValid() && vl->crs().isValid() && srcCrs != vl->crs()) {
      try {
        QgsCoordinateTransform xform(srcCrs, vl->crs(), proj->transformContext());
        if (!xform.isValid()) continue;
        queryPt = xform.transform(queryPt);
        const QgsPointXY stepX = xform.transform(QgsPointXY(x + toleranceMapUnits, y));
        const double dx = std::hypot(stepX.x() - queryPt.x(), stepX.y() - queryPt.y());
        if (std::isfinite(dx) && dx > 0.0) layerTol = dx;
      } catch (const QgsCsException &) {
        continue;
      }
    }
    const QgsRectangle rect(queryPt.x() - layerTol, queryPt.y() - layerTol,
                            queryPt.x() + layerTol, queryPt.y() + layerTol);
    const QgsGeometry ptGeom = QgsGeometry::fromPointXY(queryPt);
    QgsFeatureIterator fit = vl->getFeatures(QgsFeatureRequest().setFilterRect(rect));
    QgsFeature feat;
    while (fit.nextFeature(feat)) {
      if (!feat.hasGeometry()) continue;
      const double dist = feat.geometry().distance(ptGeom);
      if (!std::isfinite(dist) || dist > layerTol) continue;
      QString kind = feat.attribute(QStringLiteral("paleo_object_kind")).toString().trimmed();
      QString id = feat.attribute(QStringLiteral("paleo_object_id")).toString().trimmed();
      if (kind.isEmpty() || id.isEmpty()) {
        kind = vl->customProperty(kPropObjKind).toString().trimmed();
        id = vl->customProperty(kPropObjId).toString().trimmed();
      }
      if (kind.isEmpty() || id.isEmpty()) {
        const QString secId = feat.attribute(QStringLiteral("sectionId")).toString().trimmed();
        if (!secId.isEmpty()) {
          kind = QString::fromLatin1(DataItemKinds::kSeismicSectionObject);
          id = secId;
        }
      }
      if (kind.isEmpty() || id.isEmpty()) continue;
      const double normDist = (layerTol > 0.0) ? (dist / layerTol) : dist;
      if (!std::isfinite(normDist)) continue;
      if (!best.has_value() || normDist < bestNormDist) {
        bestNormDist = normDist;
        best = CompanionPickHit{{kind, id, {}, {}}, vl->customProperty(kPropCompanionFpId).toString(),
                                vl->id(), feat.attribute(QStringLiteral("featureKey")).toString(), dist};
      }
    }
  }
  return best;
}
