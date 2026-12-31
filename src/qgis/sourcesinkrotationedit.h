// 层：QGIS 封装
#pragma once

#include "../domain/paleoexport.h"

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QString>
#include <QVector>
#include <functional>

class QgsMapCanvas;
class QgsVectorLayer;

// qgis/ — 源汇系统「编辑模式」画布旋转手柄。
// 选中已有源点后，在其箭头尖端外侧显示旋转手柄与方位角度数标签（均为画布覆盖物，不写入几何）；
// 拖曳手柄绕源点旋转，按「正北 0°、顺时针」计算方位角；双击手柄或度数标签请求输入度数。
// 对外只暴露 Qt 值类型，不含 Qgs* 符号。
namespace SourceSink
{

struct PALEO_DATA_GIS_GUI_EXPORT RotationEditSource
{
  QString id;
  QString name;
  QPointF canvasPoint; // 画布坐标系下的源点位置
  double azimuthDeg = 0.0;
};

// 纯函数：手柄相对源点的屏幕像素偏移（屏幕 y 向下；0° 向上，90° 向右）。
PALEO_DATA_GIS_GUI_EXPORT QPointF rotationHandlePixelOffset( double azimuthDeg, double radiusPx );

// 纯函数：由源点与指针的屏幕像素位置求方位角 [0, 360)，正北 0° 顺时针。
// 指针与源点几乎重合（< 1 px）时返回 fallbackDeg 的归一化值。
PALEO_DATA_GIS_GUI_EXPORT double azimuthFromScreenDrag( const QPointF &sourcePx, const QPointF &pointerPx,
                                                    double fallbackDeg );

// 纯函数：Shift 吸附到 stepDeg 的整数倍（结果仍在 [0, 360)）。
PALEO_DATA_GIS_GUI_EXPORT double snapAzimuthDeg( double azimuthDeg, double stepDeg = 15.0 );

class SourceSinkRotationEditTool;

// 编辑会话：持有编辑工具并把它装到画布上；工具被其它工具替换或移除时自动结束会话。
class PALEO_DATA_GIS_GUI_EXPORT SourceSinkRotationEditSession : public QObject
{
    Q_OBJECT
  public:
    explicit SourceSinkRotationEditSession( QObject *parent = nullptr );
    ~SourceSinkRotationEditSession() override;

    bool start( QgsMapCanvas *canvas );
    void stop();
    bool isActive() const;
    void setLayerEditStarter( std::function<bool( QgsVectorLayer * )> starter );

    void setSources( const QVector<RotationEditSource> &sources );
    QString selectedSourceId() const;
    void selectSource( const QString &sourceId );
    bool handleVisible() const;
    // 手柄当前屏幕像素位置（不可见时返回无效点）。
    QPointF handlePixelPosition() const;
    bool isStopping() const { return m_stopping; }

    // 由编辑工具调用，信号只由会话自身发出（signal-ownership）。
    void notifyAzimuthEdited( const QString &sourceId, double azimuthDeg );
    void notifyPositionEdited( const QString &sourceId, const QPointF &canvasPoint );
    void notifyNumericAzimuthRequested( const QString &sourceId );
    void notifySelectionChanged( const QString &sourceId );
    void notifySessionEnded();

  signals:
    // 拖曳结束（或键盘微调结束）时发出，调用方写入 azimuthDeg 属性。
    void azimuthEdited( const QString &sourceId, double azimuthDeg );
    void positionEdited( const QString &sourceId, const QPointF &canvasPoint );
    // 双击手柄 / 度数标签，调用方弹出度数输入。
    void numericAzimuthRequested( const QString &sourceId );
    void selectionChanged( const QString &sourceId );
    void sessionEnded();

  private:
    // QgsMapTool 是画布 QObject 子对象，画布先销毁时裸指针悬垂（QG-07-F05）。
    QPointer<SourceSinkRotationEditTool> m_tool;
    QPointer<QgsMapCanvas> m_canvas;
    std::function<bool( QgsVectorLayer * )> m_editStarter;
    bool m_stopping = false;
};

} // namespace SourceSink
