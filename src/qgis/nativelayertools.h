// 层：QGIS 封装
#pragma once
#include <QPointer>
#include <QCoreApplication>
#include <qgsvectorlayertools.h>
#include <qgsfeature.h>
#include <qgsgeometry.h>
#include <functional>

class QgsClipboard;
class QgsVectorLayer;

// Shared QgsVectorLayerTools implementation for the embedded native QGIS
// dialogs and editing tools (attribute table host, editing host). Routing is
// injected so both hosts feed edits through their own edit-service paths.
// Extracted from nativeattributetablehost.cpp so the two hosts share one
// implementation instead of duplicating it.
class PaleoNativeLayerTools final : public QgsVectorLayerTools
{
public:
  struct Routing
  {
    std::function<bool(QgsVectorLayer *)> startEditing;
    std::function<bool(QgsVectorLayer *, bool)> stopEditing;
    std::function<bool(QgsVectorLayer *)> saveEdits;
    // Returns the created feature; invalid feature = failure.
    std::function<QgsFeature(QgsVectorLayer *, const QgsAttributeMap &, const QgsGeometry &, QWidget *)> addFeature;
  };

  explicit PaleoNativeLayerTools(Routing routing) : m_routing(std::move(routing)) {}

  bool startEditing(QgsVectorLayer *layer) const override
  { return m_routing.startEditing ? m_routing.startEditing(layer) : false; }
  bool stopEditing(QgsVectorLayer *layer, bool allowCancel = true) const override
  { return m_routing.stopEditing ? m_routing.stopEditing(layer, allowCancel) : false; }
  bool saveEdits(QgsVectorLayer *layer) const override
  { return m_routing.saveEdits ? m_routing.saveEdits(layer) : false; }
  bool addFeature(QgsVectorLayer *layer, const QgsAttributeMap &attributes,
                  const QgsGeometry &geometry, QgsFeature *feature, QWidget *parent,
                  bool, bool) const override
  {
    if (!m_routing.addFeature) return false;
    const QgsFeature result = m_routing.addFeature(layer, attributes, geometry, parent);
    if (feature) *feature = result;
    return result.isValid();
  }

private:
  Routing m_routing;
};

// The process-wide shared clipboard instance (in upstream QGIS there is exactly
// one, owned by QgisApp). Parented to qApp on first use.
QgsClipboard *paleoSharedClipboard();
