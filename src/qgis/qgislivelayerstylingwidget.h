// 层：QGIS 封装
#pragma once

#include "domain/paleoexport.h"

#include <QMetaObject>
#include <QPointer>
#include <QTimer>
#include <QWidget>

class QCheckBox;
class QLabel;
class QPushButton;
class QTabWidget;
class QVBoxLayout;

class QgsLabelingWidget;
class QgsLayerTreeView;
class QgsMapCanvas;
class QgsMapLayer;
class QgsMapLayerStyleManagerWidget;
class QgsMessageBar;
class QgsPanelWidgetStack;
class QgsPointCloudRendererPropertiesWidget;
class QgsRendererMeshPropertiesWidget;
class QgsRendererPropertiesDialog;
class QgsRendererRasterPropertiesWidget;

// 非模态实时图层样式侧栏（替代本机 OSGeo4W 缺失的 qgslayerstylingwidget.h）：
// 基于 QGIS 原生 QgsPanelWidgetStack + 渲染器控件 + QgsLabelingWidget +
// QgsMapLayerStyleManagerWidget 构建。头文件不引入任何 qgs*.h，
// 避免视图层新增 qgis-spread 依赖。
class PALEO_DATA_GIS_GUI_EXPORT QgisLiveLayerStylingWidget : public QWidget
{
    Q_OBJECT

  public:
    explicit QgisLiveLayerStylingWidget(QWidget *parent = nullptr);
    ~QgisLiveLayerStylingWidget() override;

    void setCanvasWidget(QWidget *canvasWidget);
    void setMessageBar(QWidget *bar);
    void bindLayerTreeView(QWidget *treeViewWidget);

    void setLayer(QgsMapLayer *layer);
    QgsMapLayer *currentLayer() const;

    bool isLiveUpdate() const;
    void setLiveUpdate(bool enabled);
    void setShowCloseButton(bool show);

    void apply();

  signals:
    void styleApplied(QgsMapLayer *layer);
    void fullPropertiesRequested(const QString &layerId);
    void closeRequested();

  private:
    void clearPanels();
    void rebuildForLayer(QgsMapLayer *layer);
    void scheduleApply();
    void openFullProperties();
    QString currentLayerKey() const;

    QPointer<QWidget> m_canvas;
    QPointer<QWidget> m_messageBar;
    QPointer<QWidget> m_treeView;
    QPointer<QObject> m_layer;
    QMetaObject::Connection m_treeConn;
    QMetaObject::Connection m_layerDestroyConn;

    QLabel *m_layerLabel = nullptr;
    QPushButton *m_fullPropsBtn = nullptr;
    QPushButton *m_closeBtn = nullptr;
    QLabel *m_emptyLabel = nullptr;
    QTabWidget *m_tabs = nullptr;
    QgsPanelWidgetStack *m_symbologyStack = nullptr;
    QgsPanelWidgetStack *m_labelStack = nullptr;
    QWidget *m_styleMgrContainer = nullptr;
    QVBoxLayout *m_styleMgrLay = nullptr;
    QCheckBox *m_liveCheck = nullptr;
    QPushButton *m_applyBtn = nullptr;

    QgsRendererPropertiesDialog *m_vectorRenderer = nullptr;
    QgsRendererRasterPropertiesWidget *m_rasterRenderer = nullptr;
    QgsRendererMeshPropertiesWidget *m_meshRenderer = nullptr;
    QgsPointCloudRendererPropertiesWidget *m_pcRenderer = nullptr;
    QgsLabelingWidget *m_labelingWidget = nullptr;
    QgsMapLayerStyleManagerWidget *m_styleManagerWidget = nullptr;

    QTimer m_debounceTimer;
    bool m_dirty = false;
    bool m_applying = false;
};
