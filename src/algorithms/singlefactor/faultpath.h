// 层：数据
#pragma once

#include "types.h"

#include <memory>
#include <optional>
#include <span>
#include <utility>
#include <vector>

// continuous_metric.FaultPathMetric + surfer_idw 移植（haiyou-visualization 27fdb99）。
// 有限断层绕行：以图上最短路（绕过障碍的测地距离）替代「不可见即丢弃样本」。
// 标准全局 IDW：各向异性权重 + 断层路径距离，无脊线输运、无井晕、无平滑。
// 上游节点集取 shapely epsilon-buffer 外环顶点；本实现用等价的解析拐点
// （线段端点 ± 垂向偏移），位置差 O(epsilon)，不改变绕行拓扑。
// 层：数据
namespace paleo::singlefactor
{

struct FaultLine
{
  std::vector<Point2> points;
};

// 屏障线段 (first=起点, second=终点)。
using FaultSegment = std::pair<Point2, Point2>;

// a→b 射线被线段 cd 横越则阻断（允许相切：端点接触不算）。
bool segmentBlocksSight( Point2 a, Point2 b, Point2 c, Point2 d );

class FaultPathMetric
{
public:
  // 按屏障几何与各向异性参数预构建的可共享绕行图（含线段包围盒与全对最短路），
  // 供多连通分量与克里金/IDW 引擎复用，避免每分量重复 O(n³) Floyd-Warshall。
  struct SharedBarrierGraph
  {
    struct BBox
    {
      double minX = 0.0;
      double maxX = 0.0;
      double minY = 0.0;
      double maxY = 0.0;
    };

    std::vector<FaultSegment> segments;
    std::vector<BBox> segmentBoxes;
    BBox allBarriersBox;
    bool hasBarriersBox = false;
    double ratio = 1.0;
    double angleRadians = 0.0;
    std::vector<Point2> nodes;
    std::vector<double> allPairs; // 节点间最短路（行主序 N×N）
    bool budgetExceeded = false;
  };

  // 构建共享屏障绕行图（referencePoints 仅用于确定 epsilon 的域跨度）。
  static std::shared_ptr<const SharedBarrierGraph> buildSharedBarrierGraph(
      std::span<const FaultLine> barriers,
      std::span<const Point2> referencePoints = {},
      double ratio = 1.0, double angleDegrees = 0.0 );

  // ratio/angleDegrees：可选各向异性度量（u 沿轴 / v 跨轴，
  // d2 = u²/ratio² + v²·ratio²，与 ConstraintIDW 无屏障口径一致）；1/0 即欧氏。
  FaultPathMetric( std::span<const Point2> wells, std::span<const FaultLine> barriers,
                   double ratio = 1.0, double angleDegrees = 0.0 );

  // 复用预构建的共享屏障绕行图，只计算本组井的节点→井出口最短路。
  FaultPathMetric( std::span<const Point2> wells,
                   std::shared_ptr<const SharedBarrierGraph> sharedGraph );

  // 行主序 points.size() × wells.size() 距离矩阵；被阻 pair 取绕行最短路。
  // control 非空且 cancelled() 为真时提前返回空向量（调用方按取消处理）。
  std::vector<double> distances( std::span<const Point2> points,
                                 const Control *control = nullptr ) const;

  bool hasDetourNodes() const { return mShared && !mShared->nodes.empty() && !mToWells.empty(); }
  // #393：节点/段超预算（未建图）——调用方应拒绝而不是拿欧氏距离冒充绕行。
  bool budgetExceeded() const { return mBudgetExceeded; }

private:
  std::vector<Point2> mWells;
  double mRatio = 1.0;
  double mAngleRadians = 0.0;
  std::shared_ptr<const SharedBarrierGraph> mShared;
  std::vector<double> mToWells; // 节点→井（经可见出口），行主序 N×wells
  bool mBudgetExceeded = false; // #393

  void buildToWells();
  double metricDistance( Point2 a, Point2 b ) const;
};

struct SurferIdwOptions
{
  double power = 2;
  double anisotropyRatio = 1;
  double anisotropyAngleDegrees = 0;
  int minPoints = 1;
  int maxPoints = 0; // 0 = 全部可达样本
  std::optional<double> searchRadius; // 与权重同一度量（路径/各向异性距离）下的半径
};

struct SurferIdwResult
{
  Status status = Status::Ok;
  std::string message;
  std::vector<double> values; // NaN = 缺失
};

// 标准全局 IDW 点查询。保留观测值域；完全隔离的无井仓保持 NaN。
SurferIdwResult interpolateGlobalIdw( std::span<const Point2> points,
                                      std::span<const Point2> wellXy,
                                      std::span<const double> wellValues,
                                      const SurferIdwOptions &options,
                                      std::span<const FaultLine> barriers,
                                      const Control *control = nullptr );

} // namespace paleo::singlefactor
