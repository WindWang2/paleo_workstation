// 层：视图
#pragma once

#include <QPainter>
#include <QRectF>
#include <QString>

#include "wellcompositetrack.h"

namespace WellComposite
{

void paintVistaCurveHeader(QPainter &painter, const CurveTrack &track,
                           const QRectF &headerRect, double currentDepth,
                           const QString &windowStatus);

void paintVistaLogGrid(QPainter &painter, const QRectF &bodyRect,
                       double minScale, double maxScale, int gridDensity);

void paintVistaCurveFill(QPainter &painter, const CurveTrack &track,
                         const QRectF &bodyRect, double topDepth,
                         double bottomDepth, double pxPerMeter);

void paintVistaWrapContinuous(QPainter &painter, const CurveData &c,
                              const QRectF &bodyRect, double topDepth,
                              double bottomDepth, double pxPerMeter);

} // namespace WellComposite
