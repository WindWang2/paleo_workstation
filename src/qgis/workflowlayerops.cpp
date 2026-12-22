// 层：QGIS 封装
#include "workflowlayerops.h"

#include "../algorithms/rasterout.h"
#include "qgislayerservice.h"
#include "qgisstyleservice.h"
#include "wellattributestore.h"

#include <QCoreApplication>
#include <QObject>
#include <QVariantMap>

#include <qgscoordinatereferencesystem.h>
#include <qgsfillsymbol.h>
#include <qgslinesymbol.h>
#include <qgsmaplayer.h>
#include <qgsmarkersymbol.h>
#include <qgssinglesymbolrenderer.h>
#include <qgsvectorlayer.h>

namespace paleo::qgis {

paleo::VoidResult applyProvisionalVectorStyle(QgisLayerService *layers,
                                              const QString &layerId) {
  QString derr;
  QgsMapLayer *ml = layers ? layers->instantiate(layerId, &derr) : nullptr;
  auto *vl = qobject_cast<QgsVectorLayer *>(ml);
  if (!vl) {
    return paleo::VoidResult::error(
        QStringLiteral("mapping_layer_unavailable"),
        derr.isEmpty() ? QCoreApplication::translate("RegistrationWorkflow", "图层实例化失败") : derr,
        QVariantMap{{QStringLiteral("operation"), QStringLiteral("applyProvisionalVectorStyle")},
                    {QStringLiteral("layerId"), layerId}});
  }
  QVariantMap symProps;
  symProps.insert(QStringLiteral("color"),
                  QStringLiteral("242,153,0,60")); // warning 25%
  symProps.insert(QStringLiteral("outline_color"), QStringLiteral("#F29900"));
  symProps.insert(QStringLiteral("outline_width"), QStringLiteral("0.8"));
  symProps.insert(QStringLiteral("outline_style"), QStringLiteral("dash"));
  QgsSymbol *sym = nullptr;
  switch (vl->geometryType()) {
  case Qgis::GeometryType::Line:
    symProps.remove(QStringLiteral("color"));
    symProps.insert(QStringLiteral("line_color"), QStringLiteral("#F29900"));
    symProps.insert(QStringLiteral("line_width"), QStringLiteral("0.8"));
    symProps.insert(QStringLiteral("line_style"), QStringLiteral("dash"));
    sym = QgsLineSymbol::createSimple(symProps).release();
    break;
  case Qgis::GeometryType::Point:
    symProps.insert(QStringLiteral("name"), QStringLiteral("triangle"));
    symProps.insert(QStringLiteral("size"), QStringLiteral("4"));
    sym = QgsMarkerSymbol::createSimple(symProps).release();
    break;
  default:
    sym = QgsFillSymbol::createSimple(symProps).release();
    break;
  }
  if (sym) {
    vl->setRenderer(new QgsSingleSymbolRenderer(sym));
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

void *createFloatRasterNoCrs(const QString &outPath,
                             int nCols,
                             int nRows,
                             const double geoTransform[6],
                             double nodata) {
  return PaleoRasterOut::createFloatRaster(
      outPath, nCols, nRows, geoTransform, QgsCoordinateReferenceSystem(), nodata);
}

paleo::Result<QObject *> openWellAttributeLayer(DataCatalog *catalog,
                                                const QString &dir,
                                                QgisLayerService *layers,
                                                bool factors,
                                                bool create) {
  QString errorText;
  QObject *const layer = WellAttributeStore::open(catalog, dir, layers, factors, create, &errorText);
  if (layer) return paleo::Result<QObject *>::ok(layer);
  return paleo::Result<QObject *>::error(
      QStringLiteral("mapping_layer_unavailable"), errorText,
      QVariantMap{{QStringLiteral("operation"), QStringLiteral("openWellAttributeLayer")}});
}

paleo::VoidResult openWellFormationLayer(DataCatalog *catalog,
                                         const QString &dir,
                                         QgisLayerService *layers,
                                         bool create) {
  QString errorText;
  QObject *const layer = WellAttributeStore::open(
      catalog, dir, layers, WellAttributeStore::Table::Formations, create, &errorText);
  if (layer) return paleo::VoidResult::ok(paleo::Unit{});
  return paleo::VoidResult::error(
      QStringLiteral("mapping_layer_unavailable"), errorText,
      QVariantMap{{QStringLiteral("operation"), QStringLiteral("openWellFormationLayer")}});
}

bool isVectorLayerEditable(const QObject *layerObj) {
  const auto *layer = qobject_cast<const QgsVectorLayer *>(layerObj);
  return layer && layer->isEditable();
}

bool observeVectorLayerEdits(QObject *layerObj,
                             QObject *receiver,
                             const std::function<void()> &onEditingChanged,
                             const std::function<void()> &onAfterCommit) {
  auto *layer = qobject_cast<QgsVectorLayer *>(layerObj);
  if (!layer || !receiver) {
    return false;
  }
  if (onEditingChanged) {
    QObject::connect(layer, &QgsVectorLayer::editingStarted, receiver, onEditingChanged);
    QObject::connect(layer, &QgsVectorLayer::editingStopped, receiver, onEditingChanged);
  }
  if (onAfterCommit) {
    QObject::connect(layer, &QgsVectorLayer::afterCommitChanges, receiver, onAfterCommit);
  }
  return true;
}

paleo::VoidResult refreshAndStyleWellSitingLayer(QgisLayerService *layers,
                                                 const QString &layerId,
                                                 WellSitingLayerStyle style) {
  QString errorText;
  QString *const error = &errorText;
  auto *layer = layers ? qobject_cast<QgsVectorLayer *>(layers->instantiate(layerId, error)) : nullptr;
  if (!layer) {
    return paleo::VoidResult::error(
        QStringLiteral("mapping_layer_unavailable"), errorText,
        QVariantMap{{QStringLiteral("operation"), QStringLiteral("refreshAndStyleWellSitingLayer")},
                    {QStringLiteral("layerId"), layerId}});
  }
  layer->reload();
  layer->updateExtents(true);
  if (style == WellSitingLayerStyle::Holes) {
    QgisStyleService::applyHoleLayerStyle(layer);
  } else {
    QgisStyleService::applyPlannedWellLayerStyle(layer);
  }
  layer->triggerRepaint();
  return paleo::VoidResult::ok(paleo::Unit{});
}

} // namespace paleo::qgis
