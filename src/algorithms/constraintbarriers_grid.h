// 层：数据
#pragma once

#include <QPointF>
#include <QVector>

#include <functional>

namespace paleo::algorithms
{

// 单条折线（多部件已拆）的 supercover 格网遍历：每段先按闭矩形裁剪到
// 计算域，再整数误差项遍历，对每个途经格调用 visit(col,row)。纯数值实现，
// 供不含 QGIS 适配层的栅格核复用。
void supercoverPolylineCells( const QVector<QPointF> &vertices, double originX, double originYTop,
                              double pixelWidth, double pixelHeight, int cols, int rows,
                              const std::function<void( int, int )> &visit );

} // namespace paleo::algorithms
