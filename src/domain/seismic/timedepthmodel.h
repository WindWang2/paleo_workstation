// 层：数据
#pragma once

#include <vector>
#include <string>

namespace seismic {

struct TdPoint {
    double depthM = 0.0;  // True vertical depth (TVD) or MD in meters
    double timeMs = 0.0;  // Two-way travel time (TWT) in milliseconds
};

// Pure domain model for time-to-depth and depth-to-time conversion.
// Supports both a simple velocity model (constant v in m/s) and
// piecewise-linear calibrated time-depth checkshot tables.
class TimeDepthModel {
public:
    TimeDepthModel();
    explicit TimeDepthModel(double velocityMPerS);

    void setVelocity(double velocityMPerS);
    double velocity() const { return m_velocity; }

    // Strict checkshots preserve file order and never extrapolate. Rejection
    // leaves the model unchanged.
    bool setCheckshots(const std::vector<TdPoint> &points);
    // Lenient: drops non-finite/negative points, sorts by depth, and drops
    // points whose time does not strictly increase with depth (#218) so both
    // conversion directions stay monotone and mutually inverse.
    void setPoints(const std::vector<TdPoint> &points);
    const std::vector<TdPoint>& points() const { return m_points; }
    bool hasCheckshots() const { return !m_points.empty(); }

    // 与导入期建框架同一套时深归一化（Data_service buildSeismicStratigraphicFramework →
    // extractWellTdCurve）：剔除非有限/负深度/负时间点 → 按深度稳定排序 → 同深
    //（≤1e-4 m）先取均值，再按深度序贪心保留时间严格递增的点。回落混排表归一化后可
    // 直接过 setCheckshots；时间持平的相邻点保留并由严格接口拒绝，不靠剔除来伪造
    // 可逆校准。dropped 收被剔除（含并入同深）的点数。显示/连井/就绪装配前都先过它，
    // 同一张表在导入期与显示期得到同一条曲线，时间回落不再整表被拒。
    // 两处算法须同步修改：tst_timedepthmodel 与 Data_service 的
    // stratigraphic_framework_tests 用同一组数值钉住等价。
    static std::vector<TdPoint> normalizeCheckshots(const std::vector<TdPoint> &points,
                                                    std::size_t *dropped = nullptr);

    // Bidirectional conversion
    double DepthToTwtMs(double depthM) const;
    double TwtMsToDepth(double twtMs) const;

    // Checks whether the model produces valid non-zero finite results
    bool isValid() const;

private:
  bool m_strict = false;
  double m_velocity = 2500.0; // Default seismic velocity: 2500 m/s
  std::vector<TdPoint> m_points;
};

} // namespace seismic
