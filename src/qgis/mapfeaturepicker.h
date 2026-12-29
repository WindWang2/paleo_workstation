// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"
#include <QObject>
#include <qgis.h>
#include <QPoint>
#include <QPointer>
#include <functional>
#include <memory>

class QgsHighlight;
class QgsMapCanvas;
class QgsMapTool;
class QgsVectorLayer;
class QMenu;

// Point picking and delete share the same map-space search and preview.
class PALEO_DATA_GIS_GUI_EXPORT MapFeaturePicker : public QObject {
  Q_OBJECT
public:
  static QgsMapTool *createSelectionTool(QgsMapCanvas *canvas);
  enum class Result { Empty, Handled, Failed };
  explicit MapFeaturePicker(QgsMapCanvas *canvas, QgsMapTool *owner);
  ~MapFeaturePicker() override;
  void hover(QgsVectorLayer *layer, const QPoint &position);
  Result choose(QgsVectorLayer *layer, const QPoint &position, bool modifying,
                const std::function<void(qint64)> &apply);
  void clear();

signals:
  // #989：messageEmitted 归宿主工具自己发——picker 只发自己的转发信号，
  // 构造函数里信号对信号接到宿主（Qt 转发惯例），不替宿主伪发。
  void messageRequested(const QString &message, Qgis::MessageLevel level);

private:
  void highlight(QgsVectorLayer *layer, qint64 id);
  QPointer<QgsMapCanvas> m_canvas;
  QPointer<QgsMapTool> m_owner;
  QPointer<QMenu> m_menu;
  std::unique_ptr<QgsHighlight> m_highlight;
};
