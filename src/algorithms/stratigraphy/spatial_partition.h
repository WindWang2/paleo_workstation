// 层：数据
#pragma once

#include <vector>

namespace paleo::stratigraphy_web {

struct Point2 {
  double x = 0.0;
  double y = 0.0;
};

struct Ring {
  std::vector<Point2> points;
};

struct Polygon {
  Ring exterior;
  std::vector<Ring> holes;
};

// 不与 crosswell.h 的带 id SpatialWell 重名：同 namespace ODR 会在合并链接时变成类型混淆。
struct PartitionWell {
  double x = 0.0;
  double y = 0.0;
};

struct Geometry {
  std::vector<Polygon> polygons;
  double area = 0.0;
};

struct PartitionCell {
  int cluster = 0;
  double confidence = 0.0;
  bool extrapolated = false;
  Geometry geometry;
};

struct PartitionRegion {
  int cluster = 0;
  Geometry geometry;
};

struct SpatialPartitionResult {
  std::vector<PartitionCell> cells;
  std::vector<PartitionRegion> regions;
  std::vector<int> medoids;
  double extrapolatedAreaRatio = 0.0;
};

// Web partition.spatial_cells: IDW soft membership, exact polygon clipping,
// distant extrapolation flag and per-cluster unary union.
SpatialPartitionResult spatialCells(const Polygon &polygon,
                                    const std::vector<PartitionWell> &wells,
                                    const std::vector<int> &labels,
                                    const std::vector<std::vector<double>> &matrix,
                                    int grid = 40);

} // namespace paleo::stratigraphy_web
