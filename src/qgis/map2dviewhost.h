// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"
#include "domain/workspace/dataitemref.h"
#include <QPoint>

#include <QElapsedTimer>
#include <QPointer>
#include <QString>
#include <QVector>
#include <QWidget>

class QDialog;
class QgisCanvasController;
class QgisProjectService;
class PreviewIdentifyCore;
class PreviewMapToolManager;
class QgsLayerTreeMapCanvasBridge;
class QgsMapCanvas;
class QgsProject;
class QgsRubberBand;

// 独立只读/可导航的 2D 地图画布宿主，供多实例 Map2DView（分屏 / 独立标签页）复用。
// 头文件不暴露任何 QGIS 类型，避免视图层引入 qgs*.h（保持 qgs-audit / qgis-spread 基线不涨）。
class PALEO_DATA_GIS_GUI_EXPORT Map2DViewHost final : public QWidget {
  Q_OBJECT
public:
  explicit Map2DViewHost(QgisProjectService *projectSvc,
                         QgisCanvasController *referenceCanvasCtl = nullptr,
                         QWidget *parent = nullptr);
  ~Map2DViewHost() override;

  void activatePanTool();
  void activateTool(const QString &toolId);
  QString activeToolId() const;
  void openNativeLayerProperties(const QString &layerId);
  bool hasLayerPropertiesListener() const;
  void notifyLayerPropertiesRequested(const QString &layerId);
  void notifyAttributeTableRequested(const QString &layerId);
  void notifyNewSourceSinkLayerRequested(const QString &kind);
  void notifyLiveStylingRequested();
  void zoomIn();
  void zoomOut();
  void zoomToFullExtent();

  void setExtentRect(double minX,
                     double minY,
                     double maxX,
                     double maxY,
                     const QString &crsAuthId = {});
  bool currentExtent(double *minX, double *minY, double *maxX, double *maxY) const;
  void centerOnPoint(double x, double y, const QString &crsAuthId = {});
  bool ensureExtentVisible(double minX,
                           double minY,
                           double maxX,
                           double maxY,
                           const QString &crsAuthId = {});

  void showRemoteCursor(double x, double y, const QString &crsAuthId = {});
  void clearRemoteCursor();

  QString crsAuthId() const;
  double scale() const;
  int layerCount() const;
  QString formatCursorReadout(double x, double y) const;

  QString activeMapTheme() const { return m_activeTheme; }
  QStringList availableMapThemes() const;
  bool setMapTheme(const QString &themeName);
  QString captureCurrentVisibilityAsTheme(const QString &themeName = {});

  struct LayerEntry {
    QString layerId;
    QString name;
    bool visible = true;
    bool isBasemap = false;
  };
  QVector<LayerEntry> layerEntries() const;
  bool setLayerVisible(const QString &layerId, bool visible);
  // 构建与 QGIS 原生一致的图层树管理控件（含组、图例、拖拽排序、筛选、工具条与右键菜单）。
  QWidget *createLayerTreeWidget(QWidget *parent);
  QWidget *createLiveStylingWidget(QWidget *parent);
  QWidget *messageBar() const { return m_messageBar; }

signals:
  void cursorMoved(double worldX, double worldY, const QString &crsAuthId, double scale);
  void extentChanged(double minX,
                     double minY,
                     double maxX,
                     double maxY,
                     const QString &crsAuthId,
                     double scale);
  void stateChanged();
  void activeToolChanged(const QString &toolId);
  void measurementTextChanged(const QString &text);
  void identifySummaryReady(const QString &summary);
  void layerPropertiesRequested(const QString &layerId);
  void liveStylingRequested();
  void liveStylingCloseRequested();
  void attributeTableRequested(const QString &layerId);
  void newSourceSinkLayerRequested(const QString &kind);
  void layerListChanged();
  void mapThemeChanged(const QString &themeName);
  void availableMapThemesChanged();
  void overlayDropped(const QStringList &assetIds,
                      const QStringList &declaredLayerIds,
                      const QStringList &localFiles);
  void companionObjectClicked(const paleo::workspace::DataItemRef &objectRef);
  void companionObjectDoubleClicked(const paleo::workspace::DataItemRef &objectRef);

protected:
  bool eventFilter(QObject *watched, QEvent *event) override;

private:
  void bindProject();
  void setupMapToolsAndContextMenu();
  void showCanvasContextMenu(const QPoint &pos);
  void runIdentifyAtPoint(double x, double y);
  void runIdentifyInRect(double minX, double minY, double maxX, double maxY);
  void presentIdentifyResults(const QString &summary);
  void applyProjectCrs(QgsProject *project);
  void applyInitialExtent(QgsProject *project);
  void emitCurrentExtent();
  void handleMapConfigurationChanged();
  void connectThemeCollection(QgsProject *project);
  void connectLayerTree(QgsProject *project);
  void applyThemeLayers(QgsProject *project, const QString &themeName);

  QPointer<QgisProjectService> m_projectSvc;
  QPointer<QgisCanvasController> m_referenceCanvasCtl;
  QgsMapCanvas *m_canvas = nullptr;
  QgsLayerTreeMapCanvasBridge *m_bridge = nullptr;
  PreviewMapToolManager *m_tools = nullptr;
  PreviewIdentifyCore *m_identifyCore = nullptr;
  QPointer<QDialog> m_identifyDialog;
  QPointer<QWidget> m_messageBar;
  QPointer<QWidget> m_layerTreeView;
  QPointer<QWidget> m_liveStyling;
  QPointer<QgsRubberBand> m_cursorMarker;
  double m_lastMouseX = 0.0;
  double m_lastMouseY = 0.0;
  bool m_hasLastMousePos = false;
  QString m_activeTheme;
  QMetaObject::Connection m_themesConn;
  QMetaObject::Connection m_treeVisConn;
  QMetaObject::Connection m_treeAddConn;
  QMetaObject::Connection m_treeRemConn;
  QElapsedTimer m_cursorTimer;
  qint64 m_lastCursorMs = 0;
  bool m_suppressExtentEmit = false;
  bool m_teardown = false;
  bool m_pressing = false;
  QPoint m_pressPos;
};
