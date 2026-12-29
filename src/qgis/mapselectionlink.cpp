// 层：QGIS 封装
#include "mapselectionlink.h"
#include "maplinkiface.h"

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
#include <qgsmaplayer.h>
#include <qgsvectorlayer.h>

#include <atomic>

namespace paleo::maplink
{
namespace
{
std::atomic<CanvasCursorFactory> s_cursorFactory{nullptr};

class NullCanvasCursorBackend final : public CanvasCursorBackend
{
public:
  bool hasCanvas() const override { return false; }
  void hide() override {}
  void showAt(double, double, const QString &) override {}
  void centerAt(double, double, const QString &) override {}
  bool transformCanvasPointsToSource(const QVector<QPointF> &, const QString &,
                                     QVector<QPointF> *) const override
  {
    return false;
  }
};
} // namespace

void installCanvasCursorFactory(CanvasCursorFactory factory)
{
  s_cursorFactory.store(factory, std::memory_order_release);
}

std::unique_ptr<CanvasCursorBackend> createCanvasCursorBackend(QObject *canvas)
{
  if (const auto factory = s_cursorFactory.load(std::memory_order_acquire))
    if (auto backend = factory(canvas))
      return backend;
  return std::make_unique<NullCanvasCursorBackend>();
}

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

} // namespace paleo::maplink
