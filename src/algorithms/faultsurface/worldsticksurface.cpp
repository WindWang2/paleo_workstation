// 层：数据
#include "worldsticksurface.h"

#include <algorithm>
#include <cmath>

namespace paleo::faultsurf {
namespace {

struct OrderedStick {
    QString stickId;
    double strikeKey = 0.0;
    double meanX = 0.0;
    double meanY = 0.0;
    QVector<WorldFaultPoint> points;
};

bool allFinite(const WorldFaultPoint &p)
{
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

void stitchAdjacentSticks(const QVector<int> &a, const QVector<int> &b,
                          QVector<paleo::fault::FaultSurfaceTriangle> *triangles)
{
    const int na = a.size();
    const int nb = b.size();
    if (na < 2 || nb < 2 || !triangles)
        return;
    int i = 0;
    int j = 0;
    while (i + 1 < na || j + 1 < nb) {
        const double fa = static_cast<double>(i) / static_cast<double>(std::max(1, na - 1));
        const double fb = static_cast<double>(j) / static_cast<double>(std::max(1, nb - 1));
        if (i + 1 < na && (j + 1 == nb || fa <= fb)) {
            triangles->append({a[i], b[j], a[i + 1]});
            ++i;
        } else {
            triangles->append({a[i], b[j], b[j + 1]});
            ++j;
        }
    }
}

} // namespace

SurfaceBuildResult buildFaultSurfaceFromWorldSticks(const QVector<WorldFaultStick> &sticks,
                                                    double maxStickGap)
{
    SurfaceBuildResult res;
    if (sticks.size() < 2) {
        res.status = SurfaceBuildStatus::TooFewSections;
        res.message = QStringLiteral("至少需要 2 根三维断层棒才能构建断面");
        return res;
    }

    QVector<OrderedStick> ordered;
    ordered.reserve(sticks.size());
    double sumX = 0.0;
    double sumY = 0.0;
    for (const WorldFaultStick &raw : sticks) {
        if (raw.points.size() < 2)
            continue;
        OrderedStick os;
        os.stickId = raw.stickId;
        for (const WorldFaultPoint &p : raw.points) {
            if (!allFinite(p)) {
                res.status = SurfaceBuildStatus::EmptyStick;
                res.message = QStringLiteral("断层棒 %1 含非有限坐标").arg(raw.stickId);
                return res;
            }
            os.points.append(p);
            os.meanX += p.x;
            os.meanY += p.y;
        }
        os.meanX /= static_cast<double>(os.points.size());
        os.meanY /= static_cast<double>(os.points.size());
        sumX += os.meanX;
        sumY += os.meanY;
        // 统一按高程 Z 降序排列（浅 → 深），确保相邻断棒连网不绞拧。
        std::sort(os.points.begin(), os.points.end(),
                  [](const WorldFaultPoint &a, const WorldFaultPoint &b) { return a.z > b.z; });
        ordered.append(std::move(os));
    }

    if (ordered.size() < 2) {
        res.status = SurfaceBuildStatus::TooFewSections;
        res.message = QStringLiteral("有效三维断层棒不足 2 根");
        return res;
    }

    // 2D 质心协方差主特征向量作为走向投影轴，兼容任意方位断层。
    const double cx = sumX / static_cast<double>(ordered.size());
    const double cy = sumY / static_cast<double>(ordered.size());
    double cxx = 0.0, cxy = 0.0, cyy = 0.0;
    for (const OrderedStick &os : ordered) {
        const double dx = os.meanX - cx;
        const double dy = os.meanY - cy;
        cxx += dx * dx;
        cxy += dx * dy;
        cyy += dy * dy;
    }
    const double angle = 0.5 * std::atan2(2.0 * cxy, cxx - cyy);
    const double dirX = std::cos(angle);
    const double dirY = std::sin(angle);
    for (OrderedStick &os : ordered)
        os.strikeKey = (os.meanX - cx) * dirX + (os.meanY - cy) * dirY;
    std::sort(ordered.begin(), ordered.end(),
              [](const OrderedStick &a, const OrderedStick &b) { return a.strikeKey < b.strikeKey; });

    QVector<QVector<int>> stickVertexIds(ordered.size());
    for (int s = 0; s < ordered.size(); ++s) {
        const OrderedStick &os = ordered[s];
        res.mesh.stickOrder.append(os.stickId);
        stickVertexIds[s].reserve(os.points.size());
        for (int k = 0; k < os.points.size(); ++k) {
            const WorldFaultPoint &p = os.points[k];
            paleo::fault::FaultSurfaceVertex v;
            v.x = p.x;
            v.y = p.y;
            v.z = p.z;
            v.stickId = os.stickId;
            v.pointIndex = k;
            stickVertexIds[s].append(res.mesh.vertices.size());
            res.mesh.vertices.append(v);
        }
    }

    const bool filterGap = std::isfinite(maxStickGap) && maxStickGap > 0.0;
    for (int s = 1; s < ordered.size(); ++s) {
        if (filterGap) {
            const double d = std::hypot(ordered[s].meanX - ordered[s - 1].meanX,
                                        ordered[s].meanY - ordered[s - 1].meanY);
            if (d > maxStickGap)
                continue;
        }
        stitchAdjacentSticks(stickVertexIds[s - 1], stickVertexIds[s], &res.mesh.triangles);
    }

    if (res.mesh.triangles.isEmpty()) {
        res.status = SurfaceBuildStatus::DegenerateMesh;
        res.message = QStringLiteral("相邻断层棒均超出最大间距，未生成有效三角网");
        res.mesh = {};
        return res;
    }
    res.status = SurfaceBuildStatus::Ok;
    return res;
}

} // namespace paleo::faultsurf
