// 层：QGIS 封装
#pragma once
#include "domain/paleoexport.h"
#include "maplinkiface.h"
#include <QObject>
#include <QString>
#include <QStringList>
#include <QHash>
#include <QPointF>
#include <functional>

#include <qgssnappingconfig.h>

class QgsMapCanvas;
class QgsMapLayer;
class QgsMapTool;
class QgsLayerTreeMapCanvasBridge;
class QgsProject;
class QWidget;

// P0 spine service — owns the QgsMapCanvas and map-tool lifecycle.
// Esc deactivates current tool (§42.15); re-entrancy guard on selection broadcasts (§41.3).
class PALEO_DATA_GIS_GUI_EXPORT QgisCanvasController : public QObject, public paleo::maplink::MapNavigator
{
  Q_OBJECT
  public:
    explicit QgisCanvasController(QObject *parent = nullptr);
    ~QgisCanvasController() override;

    QgsMapCanvas *canvas();                       // created lazily; QWidget* for embedding
    // I3/I4：只读观察缝——返回已创建的画布（未创建返回 nullptr，绝不触发
    // 惰性创建）；Agent 显示/导航快照与定位前置判定用它如实报 canvas_present。
    QgsMapCanvas *canvasIfCreated() const { return m_canvas; }
    QWidget *canvasWidget();
    QString coordinateClipboardText(const QPointF &point, bool geographic,
                                    QString *error = nullptr);
    // 捕捉原生配置（docs/QGIS_NATIVE_ADOPTION.md）：enabled + AllLayers +
    // VertexAndSegment + 10px。canvas() 创建时装到 snappingUtils；工程打开
    // 时再镜像进 project->setSnappingConfig（随 .qgz 持久化）——capture 与
    // 编辑工具经 QgsMapCanvas::snappingUtils() 原生拾取，工具零改动。
    static QgsSnappingConfig nativeSnappingConfig(QgsProject *project = nullptr);
    void setMapTool(QgsMapTool *tool);            // deactivates previous
    QgsMapTool *activeTool() const;
    void deactivateTool();                        // Esc path

    void zoomToFullExtent();
    // 画布当前是否装有图层（未创建画布 = 无图层；不触发惰性创建）——视图层
    // 门控用，免直接 include qgsmapcanvas.h（qgis-spread 闸，#472）。
    bool hasLayers() const;
    // Resolves a manifest layer id to the service-owned QgsMapLayer.
    // No QgsProject::instance() fallback — unset/null resolution is a no-op.
    using LayerResolver = std::function<QgsMapLayer *(const QString &layerId)>;
    void setLayerResolver(LayerResolver resolver);
    void zoomToLayer(const QString &layerId) override;
    // Start a blank draft in the current view, or bring its chosen boundary into view.
    bool prepareDrawingExtent(const QString &boundaryLayerId = {});
    // 把视野中心移到工程网格点 (x,y)（局部米）：保留当前视野宽高，
    // 视野为空时落一个 ~1km 的窗口。验证问题定位用它——井点坐标直接
    // 可用时绝不整幅栅格缩放（§4 预览壳重排）。
    void zoomToPoint(double x, double y) override;

    // Selection broadcast guard (§41.3): while a broadcast is in flight, incoming
    // selection echoes are swallowed; a coalesced re-broadcast fires at settle.
    void beginSelectionBroadcast();
    void endSelectionBroadcast();
    bool broadcasting() const { return m_broadcasting; }

  signals:
    void selectionBroadcast(const QStringList &featureIds, const QString &origin);
    void overlayDropped(const QStringList &assetIds,
                        const QStringList &declaredLayerIds,
                        const QStringList &localFiles);

  protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

  private:
    // Attach a QgsLayerTreeMapCanvasBridge between the canvas and the resolved
    // project tree, and pin the datum-free engineering CRS on project + canvas.
    void bindProject();
    void applyProjectCrs(QgsProject *project);

    QgsMapCanvas *m_canvas = nullptr;
    QgsLayerTreeMapCanvasBridge *m_bridge = nullptr;
    bool m_broadcasting = false;
    // §41.3 broadcast 守卫状态——实例成员而非全局表（全局 QHash 无同步，
    // 任何跨线程调用都让 rehash 与 find/erase 竞态）。
    struct BroadcastGuard
    {
        int depth = 0;        // unmatched beginSelectionBroadcast() calls
        bool pending = false; // a nested begin was swallowed → owe one re-broadcast
    };
    BroadcastGuard m_guard;
    LayerResolver m_layerResolver;
};
