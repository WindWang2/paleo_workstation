// 层：数据
#pragma once

#include "faultsurface.h"

namespace paleo::faultsurf {

struct WorldFaultPoint {
    double x = 0.0;
    double y = 0.0;
    double z = 0.0;
};

struct WorldFaultStick {
    QString stickId;
    QVector<WorldFaultPoint> points;
};

// 从世界坐标 (X, Y, Z) 断层棒点列直接构建三维断面三角网（如 VDB_302 深度域三维断层）。
// 主走向通过各断棒质心 2D 协方差主方向自动估计，支持任意走向；
// 相邻断棒质心间距超过 maxStickGap 时跳过连网，避免跨断层或离群棒拉出伪三角面。
SurfaceBuildResult buildFaultSurfaceFromWorldSticks(const QVector<WorldFaultStick> &sticks,
                                                    double maxStickGap = 1500.0);

} // namespace paleo::faultsurf
