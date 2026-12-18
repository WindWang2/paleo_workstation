// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"

#include "domain/seismic/seismicsectionobject.h"

#include <QHash>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QVector>

class QEvent;
class QgsMapCanvas;
class QgsRubberBand;
class QgsVertexMarker;

// qgis/seismicsectionmapoverlay — 地震剖面平面测线与特殊点位标注在主地图画布的叠加渲染与捕获器。
// 职责边界：仅负责 QgsRubberBand / QgsVertexMarker 绘制与画布鼠标事件换算信号；不持有业务模型或存储。
class PALEO_DATA_GIS_EXPORT SeismicSectionMapOverlay : public QObject {
  Q_OBJECT
public:
  explicit SeismicSectionMapOverlay(QgsMapCanvas *canvas, QObject *parent = nullptr);
  ~SeismicSectionMapOverlay() override;

  void setSections(const paleo::seismicobj::SeismicSectionCollection &collection,
                   const QString &activeSectionId,
                   const QString &activeMarkerId = QString());
  void setOverlayVisible(bool visible);
  bool overlayVisible() const { return m_visible; }
  void clear();

  void setSectionCursor(bool visible, double mapX, double mapY, const QString &crs);
  void focusMapPoint(double mapX, double mapY, const QString &crs);
  void focusSectionExtent(const paleo::seismicobj::SeismicSectionObject &section);

  int sectionBandCount() const { return m_sectionBands.size(); }
  int markerItemCount() const { return m_markerItems.size(); }
  bool cursorMarkerVisible() const;

signals:
  void mapPointHovered(double mapX, double mapY, double toleranceM);
  void mapHoverLeft();
  void mapPointClicked(double mapX, double mapY, double toleranceM);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  bool mapPointToSectionCrs(const QPoint &widgetPos, double *outX, double *outY, double *outTolM) const;
  bool sectionPointToCanvas(double x, double y, const QString &crs, double *outX, double *outY) const;
  void releaseGraphics();

  QPointer<QgsMapCanvas> m_canvas;
  QHash<QString, QgsRubberBand *> m_sectionBands;
  QVector<QgsVertexMarker *> m_markerItems;
  QgsVertexMarker *m_cursorMarker = nullptr;
  QString m_activeSectionCrs;
  bool m_visible = true;
  bool m_pressing = false;
  QPoint m_pressPos;
};
