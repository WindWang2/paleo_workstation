// 层：QGIS 封装
#pragma once

#include "../domain/paleoexport.h"
#include "../domain/result.h"
#include "../domain/sourcesink/sourcesinksystem.h"
#include "sourcesinkbridge.h"

#include <QObject>
#include <QPointF>
#include <QPolygonF>
#include <QVector>
#include <QPair>
#include <QString>
#include <functional>

class QgisCanvasController;
class QgisEditingService;
class QgisLayerService;

// qgis/ — 源汇系统 QGIS 图层加载、符号（源点箭头由 azimuthDeg 属性驱动、汇面样式）、
// CRS 显式变换与画布交互绘制封装。
// 对外头文件不暴露任何 Qgs* 类型，保持 workflow/ui 层零 Qgs 散布。
namespace SourceSink
{

// 显式 CRS 变换到工程本地网格 DataCatalog::localGridCrsWkt()（复用 constraintcrs 策略）。
// 来源 CRS 无效或跨系无转换路径时拒绝写入并返回错误，不按「同为米」静默等价。
PALEO_DATA_GIS_GUI_EXPORT paleo::Result<QPointF> transformPointToLocalGrid(
    const QPointF &srcPoint, const QString &sourceCrsWkt );

PALEO_DATA_GIS_GUI_EXPORT paleo::Result<QPolygonF> transformPolygonToLocalGrid(
    const QPolygonF &srcPoly, const QString &sourceCrsWkt );

PALEO_DATA_GIS_GUI_EXPORT paleo::Result<QPointF> transformPointFromCanvas(
    QgisCanvasController *canvasCtl, const QPointF &canvasPoint );

PALEO_DATA_GIS_GUI_EXPORT paleo::Result<QPolygonF> transformPolygonFromCanvas(
    QgisCanvasController *canvasCtl, const QPolygonF &canvasPoly );

// 加载 GPKG 的 sources（点 + azimuthDeg 驱动箭头符号）与 sinks（半透明多边形样式）到 QgsProject。
PALEO_DATA_GIS_GUI_EXPORT paleo::Result<LoadedLayerIds> loadIntoProject(
    const QString &gpkgPath, const QString &title, const QString &unitId,
    QgisCanvasController *canvasCtl = nullptr,
    QgisLayerService *layerSvc = nullptr,
    bool asReference = false );

PALEO_DATA_GIS_GUI_EXPORT bool removeFromProject( const QString &unitId,
                                              QgisCanvasController *canvasCtl = nullptr );

// 查询已加载 sources 图层符号是否已将 azimuthDeg 字段绑定到箭头旋转属性（供测试与诊断验证）。
PALEO_DATA_GIS_GUI_EXPORT bool verifySourceArrowSymbolBinding(
    const QString &sourcesLayerId, QString *boundFieldOut = nullptr );

// 离屏渲染 GPKG（带源箭头与汇多边形符号）到 PNG，供预览或验收截图。
PALEO_DATA_GIS_GUI_EXPORT paleo::VoidResult renderGpkgPreviewPng(
    const QString &gpkgPath, const QString &outPngPath,
    int width = 960, int height = 640 );

// 画布交互绘制适配器：封装 QgsMapTool，对外只发本地网格坐标信号（零 Qgs* 泄漏）。
class PALEO_DATA_GIS_GUI_EXPORT SourceSinkCanvasToolHost : public QObject
{
  Q_OBJECT
  public:
    explicit SourceSinkCanvasToolHost( QObject *parent = nullptr );
    ~SourceSinkCanvasToolHost() override;

    void setEditingService( QgisEditingService *editingSvc );
    void setManagedEditStarter( std::function<bool( const QString &layerId )> starter );

    paleo::VoidResult startSourceCapture( QgisCanvasController *canvasCtl,
                                          const QString &unitId = QString() );
    paleo::VoidResult startSinkCapture( QgisCanvasController *canvasCtl,
                                        const QString &unitId = QString() );
    void stopCapture();
    bool isCapturing() const;

    // 编辑模式旋转手柄：进入后画布装上源汇编辑工具；点击已有源点显示手柄，
    // 拖曳手柄或双击度数标签修改该源点的 azimuthDeg（由控制器写回工作流）。
    paleo::VoidResult startEditSession( QgisCanvasController *canvasCtl );
    void stopEditSession();
    bool isEditSessionActive() const;
    // 以本地工程网格坐标给出当前文档的源点；内部转换到画布坐标系。
    void setEditSources( const QVector<QPair<QString, QPointF>> &idsAndLocalPoints,
                         const QVector<double> &azimuths );
    QString selectedEditSourceId() const;
    void selectEditSource( const QString &sourceId );
    bool rotationHandleVisible() const;
    QPointF rotationHandlePixelPosition() const;

  signals:
    void sourceCaptured( const QPointF &localPoint, double azimuthDeg );
    void sourceCapturedWithOrigin( const QPointF &localPoint, double azimuthDeg,
                                   const SourceSink::SourceOriginProvenance &origin );
    void sinkCaptured( const QPolygonF &localPolygon );
    void sinkPartsCaptured( const QVector<SourceSink::SinkPolygonPart> &localParts );
    void captureAborted();
    void captureError( const QString &message );
    void editAzimuthChanged( const QString &sourceId, double azimuthDeg );
    void editPositionChanged( const QString &sourceId, const QPointF &localPoint );
    void editNumericAzimuthRequested( const QString &sourceId );
    void editSelectionChanged( const QString &sourceId );
    void editSessionEnded();

  private:
    struct Impl;
    Impl *m_impl = nullptr;
};

PALEO_DATA_GIS_GUI_EXPORT void registerSourceSinkGuiHooks();

} // namespace SourceSink
