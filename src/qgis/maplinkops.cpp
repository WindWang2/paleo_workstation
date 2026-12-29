// 层：QGIS 封装
#include "maplinkops.h"

#include "catalog/datacatalog.h"
#include "projectmapreference.h"
#include "projectmapreference_canvas.h"

#include <QColor>
#include <QHash>
#include <QPointer>
#include <QSignalBlocker>
#include <QTimer>

#include <qgscoordinatereferencesystem.h>
#include <qgsfeature.h>
#include <qgsfeatureid.h>
#include <qgsfeatureiterator.h>
#include <qgsfeaturerequest.h>
#include <qgsfields.h>
#include <qgsmapcanvas.h>
#include <qgsmaplayer.h>
#include <qgspointxy.h>
#include <qgsvectorlayer.h>
#include <qgsvertexmarker.h>

#include <cmath>

namespace paleo::maplink
{

QObject *canvasAsObject(QgsMapCanvas *canvas)
{
  return canvas;
}

namespace
{
// PW-064（缓解）：悬停/点击每次 fromWkt 解析本地测网 CRS 代价高——按 WKT 文本
// 缓存（GUI 线程调用；thread_local 保证跨线程也安全）。
QgsCoordinateReferenceSystem cachedLocalGridCrs()
{
  thread_local QString wkt;
  thread_local QgsCoordinateReferenceSystem crs;
  const QString now = DataCatalog::localGridCrsWkt();
  if (now != wkt || !crs.isValid())
  {
    wkt = now;
    crs = QgsCoordinateReferenceSystem::fromWkt(now);
  }
  return crs;
}

QgsCoordinateReferenceSystem resolveSourceCrs(const QString &sourceCrs)
{
  return sourceCrs.isEmpty() ? cachedLocalGridCrs() : QgsCoordinateReferenceSystem(sourceCrs);
}
} // namespace

struct LayerSelectionLink::Impl
{
  QPointer<QObject> owner;
  Callbacks callbacks;
  QPointer<QgsVectorLayer> layer;
  QString idField;
  QHash<QString, QgsFeatureIds> identityIndex;
  bool indexDirty = true;
  int indexBuilds = 0;
  bool restorePending = false;

  void invalidate() { indexDirty = true; }

  void rebuildIndex()
  {
    if (!indexDirty || !layer)
      return;
    identityIndex.clear();
    const int index = layer->fields().indexOf(idField);
    if (index < 0)
      return;
    ++indexBuilds;
    QgsFeatureRequest request;
    request.setSubsetOfAttributes(QgsAttributeList{index});
    request.setFlags(Qgis::FeatureRequestFlag::NoGeometry);
    QgsFeatureIterator features = layer->getFeatures(request);
    QgsFeature feature;
    while (features.nextFeature(feature))
      identityIndex[feature.attribute(index).toString()].insert(feature.id());
    indexDirty = false;
  }

  void disconnectLayer()
  {
    if (layer && owner)
      QObject::disconnect(layer.data(), nullptr, owner.data(), nullptr);
  }
};

LayerSelectionLink::LayerSelectionLink(QObject *owner, Callbacks callbacks)
  : m_impl(std::make_unique<Impl>())
{
  m_impl->owner = owner;
  m_impl->callbacks = std::move(callbacks);
}

LayerSelectionLink::~LayerSelectionLink()
{
  m_impl->disconnectLayer();
}

void LayerSelectionLink::setLayer(QObject *rawLayer, const QString &idField)
{
  auto *vectorLayer = qobject_cast<QgsVectorLayer *>(rawLayer);
  if (m_impl->layer == vectorLayer && m_impl->idField == idField)
    return;
  m_impl->disconnectLayer();
  m_impl->layer = vectorLayer;
  m_impl->idField = idField;
  m_impl->identityIndex.clear();
  m_impl->indexDirty = true;
  m_impl->indexBuilds = 0;
  if (!m_impl->layer || !m_impl->owner)
    return;

  Impl *impl = m_impl.get();
  QObject *ctx = impl->owner.data();
  QObject::connect(impl->layer, &QgsVectorLayer::selectionChanged, ctx,
                   [impl](const QgsFeatureIds &, const QgsFeatureIds &, bool) {
                     if (!impl->layer || !impl->callbacks.layerSelectionChanged)
                       return;
                     if (impl->callbacks.isBroadcasting && impl->callbacks.isBroadcasting())
                       return;
                     const int idx = impl->layer->fields().indexOf(impl->idField);
                     if (idx < 0)
                       return;
                     const QgsFeatureIds sel = impl->layer->selectedFeatureIds();
                     if (sel.isEmpty())
                     {
                       impl->callbacks.layerSelectionChanged({});
                       return;
                     }
                     QgsFeatureRequest req;
                     req.setFilterFids(sel);
                     req.setSubsetOfAttributes(QgsAttributeList{idx});
                     req.setFlags(Qgis::FeatureRequestFlag::NoGeometry);
                     QStringList ids;
                     QgsFeature f;
                     QgsFeatureIterator it = impl->layer->getFeatures(req);
                     while (it.nextFeature(f))
                       ids << f.attribute(idx).toString();
                     impl->callbacks.layerSelectionChanged(ids);
                   });

  const auto invalidate = [impl] { impl->invalidate(); };
  QObject::connect(impl->layer, &QgsVectorLayer::featureAdded, ctx, invalidate);
  QObject::connect(impl->layer, &QgsVectorLayer::featureDeleted, ctx, invalidate);
  QObject::connect(impl->layer, &QgsVectorLayer::updatedFields, ctx, invalidate);
  QObject::connect(impl->layer, &QgsVectorLayer::attributeValueChanged, ctx,
                   [impl](QgsFeatureId, int field, const QVariant &) {
                     if (impl->layer && field == impl->layer->fields().indexOf(impl->idField))
                       impl->invalidate();
                   });
  QObject::connect(impl->layer, &QgsVectorLayer::editingStopped, ctx, invalidate);
  QObject::connect(impl->layer, &QgsVectorLayer::afterRollBack, ctx, invalidate);

  if (impl->callbacks.dataReloaded)
  {
    const auto restore = [impl, ctx] {
      impl->invalidate();
      if (impl->restorePending)
        return;
      impl->restorePending = true;
      QTimer::singleShot(0, ctx, [impl] {
        impl->restorePending = false;
        if (impl->callbacks.dataReloaded)
          impl->callbacks.dataReloaded();
      });
    };
    QObject::connect(impl->layer, &QgsMapLayer::dataChanged, ctx, restore);
    QObject::connect(impl->layer, &QgsMapLayer::dataSourceChanged, ctx, restore);
    impl->callbacks.dataReloaded();
  }
}

QObject *LayerSelectionLink::layer() const
{
  return m_impl->layer.data();
}

int LayerSelectionLink::selectedFeatureCount() const
{
  return m_impl->layer ? int(m_impl->layer->selectedFeatureCount()) : -1;
}

int LayerSelectionLink::identityIndexBuilds() const
{
  return m_impl->indexBuilds;
}

void LayerSelectionLink::applyBusinessSelection(const QStringList &ids)
{
  if (!m_impl->layer)
    return;
  const int idx = m_impl->layer->fields().indexOf(m_impl->idField);
  if (idx < 0)
    return;
  m_impl->rebuildIndex();
  QgsFeatureIds fids;
  for (const QString &id : ids)
    fids.unite(m_impl->identityIndex.value(id));
  {
    const QSignalBlocker blocker(m_impl->layer);
    m_impl->layer->selectByIds(fids);
  }
  m_impl->layer->triggerRepaint();
}

struct CanvasCursorLink::Impl
{
  QPointer<QgsMapCanvas> canvas;
  QgsVertexMarker *cursorMarker = nullptr;
  QMetaObject::Connection destroyConn;
};

CanvasCursorLink::CanvasCursorLink(QObject *rawCanvas)
  : m_impl(std::make_unique<Impl>())
{
  m_impl->canvas = qobject_cast<QgsMapCanvas *>(rawCanvas);
  if (m_impl->canvas)
  {
    Impl *impl = m_impl.get();
    impl->destroyConn = QObject::connect(impl->canvas.data(), &QObject::destroyed,
                                         [impl]() { impl->cursorMarker = nullptr; });
  }
}

CanvasCursorLink::~CanvasCursorLink()
{
  if (m_impl->destroyConn)
    QObject::disconnect(m_impl->destroyConn);
  if (m_impl->canvas)
    delete m_impl->cursorMarker;
}

bool CanvasCursorLink::hasCanvas() const
{
  return m_impl->canvas != nullptr;
}

void CanvasCursorLink::hide()
{
  if (m_impl->cursorMarker)
    m_impl->cursorMarker->hide();
}

void CanvasCursorLink::showAt(double mapX, double mapY, const QString &sourceCrs)
{
  if (!m_impl->canvas)
    return;
  if (!std::isfinite(mapX) || !std::isfinite(mapY))
  {
    hide();
    return;
  }
  if (!m_impl->cursorMarker)
  {
    m_impl->cursorMarker = new QgsVertexMarker(m_impl->canvas);
    m_impl->cursorMarker->setIconType(QgsVertexMarker::ICON_CROSS);
    m_impl->cursorMarker->setColor(QColor(QStringLiteral("#1B73D0")));
    m_impl->cursorMarker->setIconSize(14);
    m_impl->cursorMarker->setPenWidth(2);
  }
  QgsPointXY mapped(mapX, mapY);
  const auto destCrs = m_impl->canvas->mapSettings().destinationCrs();
  if (destCrs.isValid())
  {
    if (!paleo::mapreference::transformPoint(m_impl->canvas, QgsPointXY(mapX, mapY),
                                             resolveSourceCrs(sourceCrs), destCrs, &mapped))
    {
      m_impl->cursorMarker->hide();
      return;
    }
  }
  m_impl->cursorMarker->setCenter(mapped);
  m_impl->cursorMarker->show();
}

void CanvasCursorLink::centerAt(double mapX, double mapY, const QString &sourceCrs)
{
  if (!m_impl->canvas || !std::isfinite(mapX) || !std::isfinite(mapY))
    return;
  QgsPointXY mapped(mapX, mapY);
  const auto destCrs = m_impl->canvas->mapSettings().destinationCrs();
  if (destCrs.isValid())
  {
    if (!paleo::mapreference::transformPoint(m_impl->canvas, QgsPointXY(mapX, mapY),
                                             resolveSourceCrs(sourceCrs), destCrs, &mapped))
      return;
  }
  m_impl->canvas->setCenter(mapped);
  m_impl->canvas->refresh();
}

bool CanvasCursorLink::transformCanvasPointsToSource(const QVector<QPointF> &canvasPoints,
                                                     const QString &sourceCrs,
                                                     QVector<QPointF> *outLocal) const
{
  if (!m_impl->canvas || !outLocal)
    return false;
  outLocal->clear();
  outLocal->reserve(canvasPoints.size());
  const auto destCrs = m_impl->canvas->mapSettings().destinationCrs();
  const auto srcCrs = resolveSourceCrs(sourceCrs);
  for (const QPointF &pt : canvasPoints)
  {
    QgsPointXY transformed;
    if (!paleo::mapreference::transformPoint(m_impl->canvas, QgsPointXY(pt.x(), pt.y()),
                                             destCrs, srcCrs, &transformed))
      return false;
    outLocal->append(QPointF(transformed.x(), transformed.y()));
  }
  return true;
}

} // namespace paleo::maplink
