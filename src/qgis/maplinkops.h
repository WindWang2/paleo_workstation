// 层：QGIS 封装
#pragma once

#include <QObject>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QVector>

#include <functional>
#include <memory>

class QObject;
class QgsMapCanvas;

namespace paleo::maplink
{

// Helper for callers that only forward-declare QgsMapCanvas.
QObject *canvasAsObject(QgsMapCanvas *canvas);

// Vector-layer <-> business ID selection sync with cached ID->FID index.
// Keeps all Qgs* headers and symbols inside src/qgis/ so src/linkage/ stays QGIS-free.
class LayerSelectionLink
{
public:
  struct Callbacks
  {
    std::function<bool()> isBroadcasting;
    std::function<void(const QStringList &ids)> layerSelectionChanged;
    std::function<void()> dataReloaded;
  };

  explicit LayerSelectionLink(QObject *owner, Callbacks callbacks);
  ~LayerSelectionLink();

  void setLayer(QObject *layer, const QString &idField);
  QObject *layer() const;
  int selectedFeatureCount() const;
  int identityIndexBuilds() const;
  void applyBusinessSelection(const QStringList &ids);

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};

// Map-canvas cursor marker + CRS transform helpers for SeismicMapLink.
class CanvasCursorLink
{
public:
  explicit CanvasCursorLink(QObject *canvas);
  ~CanvasCursorLink();

  bool hasCanvas() const;
  void hide();
  void showAt(double mapX, double mapY, const QString &sourceCrs);
  void centerAt(double mapX, double mapY, const QString &sourceCrs);
  bool transformCanvasPointsToSource(const QVector<QPointF> &canvasPoints,
                                     const QString &sourceCrs,
                                     QVector<QPointF> *outLocal) const;

private:
  struct Impl;
  std::unique_ptr<Impl> m_impl;
};

} // namespace paleo::maplink
