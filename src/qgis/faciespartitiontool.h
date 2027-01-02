// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"
#include "faciespartitiontoolfactory.h"
#include <qgsmaptoolcapture.h>
#include <QPointer>
#include <functional>
#include <memory>
class QgsRubberBand;
class QgsVectorLayer;
class QgsAdvancedDigitizingDockWidget;
// Native capture supplies snapping, CAD and layer-CRS geometry. No raster math.
class PALEO_DATA_GIS_GUI_EXPORT FaciesPartitionTool final : public QgsMapToolCapture {
  Q_OBJECT
public:
  enum Operation { Split, Paint };
  FaciesPartitionTool(QgsMapCanvas *canvas, QgsAdvancedDigitizingDockWidget *cad,
                      QgsVectorLayer *layer, Operation operation,
                      std::function<int()> targetCode);
  ~FaciesPartitionTool() override;
  void activate() override;
  void deactivate() override;
signals:
  void featureEdited(const QString &layerId);
  void editAborted();
protected:
  void keyPressEvent(QKeyEvent *event) override;
  void cadCanvasReleaseEvent(QgsMapMouseEvent *event) override;
private:
  QPointer<QgsVectorLayer> m_layer;
  Operation m_operation;
  std::function<int()> m_targetCode;
  // QgsRubberBand 的生命周期归画布（scene + QObject 父子链）：用 QPointer
  // 观察，画布先销毁时自动置空，避免 unique_ptr 二次释放（QG-01-F02）。
  QPointer<QgsRubberBand> m_kept, m_cut, m_issueMarker;
  QByteArray m_previewStroke, m_previewArea;
  QgsFeatureIds m_splitTargets;
  bool m_repairing = false, m_applying = false;
  bool previewCut(const QgsGeometry &stroke);
  QgsGeometry strokeGeometry() const;
  void clearPreview();
  void discardStroke();
  QString snapDescription() const;
  void updateHint(const QString &next = {}, Qgis::MessageLevel level = Qgis::MessageLevel::Info);
  void markIssue(const QgsGeometry &geometry);
  void finish(const QgsGeometry &geometry);
};

// FaciesPartitionEditor::createCaptureTool 声明见 faciespartitiontoolfactory.h。
