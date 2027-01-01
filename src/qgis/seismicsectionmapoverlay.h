// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"

#include "domain/seismic/seismicsectionobject.h"
#include "domain/wellsection.h"
#include "domain/workspace/dataitemref.h"

#include <QHash>
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QVector>

class QEvent;
class QGraphicsItem;
class QgsMapCanvas;
class QgsRubberBand;
class QgsVertexMarker;
class SeismicSectionTool;

// qgis/seismicsectionmapoverlay — 地震剖面平面测线与特殊点位/区间标注在主地图画布的叠加渲染、画线捕获器。
// 职责边界：仅负责 QgsRubberBand / QgsVertexMarker / 端标注记绘制与画布交互工具；不持有业务模型或存储。
class PALEO_DATA_GIS_GUI_EXPORT SeismicSectionMapOverlay : public QObject {
  Q_OBJECT
public:
  explicit SeismicSectionMapOverlay(QgsMapCanvas *canvas, QObject *parent = nullptr);
  ~SeismicSectionMapOverlay() override;

  void setSections(const paleo::seismicobj::SeismicSectionCollection &collection,
                   const QString &activeSectionId,
                   const QString &activeMarkerId = QString(),
                   const QString &activeZoneId = QString());
  void setOverlayVisible(bool visible);
  bool overlayVisible() const { return m_visible; }
  void setCompanionLayerMode(bool enabled);
  bool companionLayerMode() const { return m_companionLayerMode; }
  void setCompanionSectionIds(const QSet<QString> &sectionIds);
  QSet<QString> companionSectionIds() const { return m_companionSectionIds; }
  void clear();

  void setSectionCursor(bool visible, double mapX, double mapY, const QString &crs);
  void focusMapPoint(double mapX, double mapY, const QString &crs);
  void highlightMapPoint(double mapX, double mapY, const QString &crs, bool panOnlyIfOutside = true);
  void focusSectionExtent(const paleo::seismicobj::SeismicSectionObject &section);
  bool ensureSectionVisible(const paleo::seismicobj::SeismicSectionObject &section);

  void startSectionLineDraw(const QVector<wellsection::Well> &snapWells,
                            const QString &targetCrs = QString());
  void cancelSectionLineDraw();
  bool isDrawingSection() const;

  int sectionBandCount() const { return m_sectionBands.size(); }
  int zoneBandCount() const { return m_zoneBands.size(); }
  int markerItemCount() const { return m_markerItems.size(); }
  int labelItemCount() const { return m_labelItems.size(); }
  bool cursorMarkerVisible() const;

signals:
  void mapPointHovered(double mapX, double mapY, double toleranceM);
  void mapHoverLeft();
  void mapPointClicked(double mapX, double mapY, double toleranceM);
  void mapPointDoubleClicked(double mapX, double mapY, double toleranceM);
  void companionObjectClicked(const paleo::workspace::DataItemRef &objectRef);
  void companionObjectDoubleClicked(const paleo::workspace::DataItemRef &objectRef);
  void sectionLineDrawn(const paleo::seismicobj::SectionPlanarGeometry &planar,
                        const QStringList &wellIds);
  void sectionDrawCancelled();
  void sectionDrawActiveChanged(bool active);
  void sectionDrawMetricsChanged(int vertexCount, double totalLengthM, double azimuthDeg);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  bool mapPointToSectionCrs(const QPoint &widgetPos, double *outX, double *outY, double *outTolM) const;
  bool sectionPointToCanvas(double x, double y, const QString &crs, double *outX, double *outY) const;
  paleo::workspace::DataItemRef pickCompanionObjectAt(const QPoint &widgetPos) const;
  void releaseGraphics();

  QPointer<QgsMapCanvas> m_canvas;
  QHash<QString, QgsRubberBand *> m_sectionBands;
  QVector<QgsRubberBand *> m_zoneBands;
  QVector<QgsVertexMarker *> m_markerItems;
  QVector<QGraphicsItem *> m_labelItems;
  QgsVertexMarker *m_cursorMarker = nullptr;
  SeismicSectionTool *m_drawTool = nullptr;
  QString m_drawTargetCrs;
  QString m_activeSectionCrs;
  QSet<QString> m_companionSectionIds;
  bool m_companionLayerMode = false;
  bool m_visible = true;
  bool m_pressing = false;
  QPoint m_pressPos;
};
