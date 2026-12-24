// 层：数据
#include "spatial_partition.h"
#include "internal.h"

#include <geos_c.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <stdexcept>

namespace paleo::stratigraphy_web {
namespace {

struct GeosContext {
  GEOSContextHandle_t handle = nullptr;
  GeosContext() : handle(GEOS_init_r()) {
    if (!handle)
      throw std::runtime_error("GEOS_init_r failed");
  }
  ~GeosContext() {
    if (handle)
      GEOS_finish_r(handle);
  }
  GeosContext(const GeosContext &) = delete;
  GeosContext &operator=(const GeosContext &) = delete;
};

struct GeomDeleter {
  GEOSContextHandle_t handle = nullptr;
  void operator()(GEOSGeometry *geometry) const {
    if (geometry)
      GEOSGeom_destroy_r(handle, geometry);
  }
};
using GeomPtr = std::unique_ptr<GEOSGeometry, GeomDeleter>;

GeomPtr makeGeom(GEOSContextHandle_t handle, GEOSGeometry *geometry) {
  return GeomPtr(geometry, GeomDeleter{handle});
}

GEOSCoordSequence *makeCoordSeq(GEOSContextHandle_t handle,
                                const std::vector<Point2> &points) {
  auto *sequence = GEOSCoordSeq_create_r(handle, static_cast<unsigned int>(points.size()), 2);
  if (!sequence)
    return nullptr;
  for (unsigned int i = 0; i < points.size(); ++i)
    GEOSCoordSeq_setXY_r(handle, sequence, i, points[i].x, points[i].y);
  return sequence;
}

GeomPtr makeRing(GEOSContextHandle_t handle, const Ring &ring) {
  return makeGeom(handle, GEOSGeom_createLinearRing_r(handle, makeCoordSeq(handle, ring.points)));
}

GeomPtr makePolygon(GEOSContextHandle_t handle, const Polygon &polygon) {
  GeomPtr shell = makeRing(handle, polygon.exterior);
  if (!shell)
    return nullptr;
  std::vector<GEOSGeometry *> holes;
  for (const auto &ring : polygon.holes) {
    GeomPtr hole = makeRing(handle, ring);
    if (!hole)
      return nullptr;
    holes.push_back(hole.release());
  }
  return makeGeom(handle, GEOSGeom_createPolygon_r(handle, shell.release(), holes.data(),
                                                    static_cast<unsigned int>(holes.size())));
}

GeomPtr makeBox(GEOSContextHandle_t handle, double x0, double y0,
                double x1, double y1) {
  GEOSCoordSequence *sequence = GEOSCoordSeq_create_r(handle, 5, 2);
  if (!sequence)
    return nullptr;
  const Point2 points[5]{{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}, {x0, y0}};
  for (unsigned int i = 0; i < 5; ++i)
    GEOSCoordSeq_setXY_r(handle, sequence, i, points[i].x, points[i].y);
  GeomPtr ring = makeGeom(handle, GEOSGeom_createLinearRing_r(handle, sequence));
  if (!ring)
    return nullptr;
  return makeGeom(handle, GEOSGeom_createPolygon_r(handle, ring.release(), nullptr, 0));
}

Ring readRing(GEOSContextHandle_t handle, const GEOSGeometry *geometry) {
  Ring result;
  const GEOSCoordSequence *sequence = GEOSGeom_getCoordSeq_r(handle, geometry);
  unsigned int count = 0;
  if (sequence && GEOSCoordSeq_getSize_r(handle, sequence, &count)) {
    result.points.resize(count);
    for (unsigned int i = 0; i < count; ++i)
      GEOSCoordSeq_getXY_r(handle, sequence, i, &result.points[i].x, &result.points[i].y);
  }
  return result;
}

void collectPolygons(GEOSContextHandle_t handle, const GEOSGeometry *geometry,
                     std::vector<Polygon> &polygons) {
  if (!geometry)
    return;
  const int type = GEOSGeomTypeId_r(handle, geometry);
  if (type == GEOS_POLYGON) {
    Polygon polygon;
    polygon.exterior = readRing(handle, GEOSGetExteriorRing_r(handle, geometry));
    const int holes = GEOSGetNumInteriorRings_r(handle, geometry);
    for (int i = 0; i < holes; ++i)
      polygon.holes.push_back(readRing(handle, GEOSGetInteriorRingN_r(handle, geometry, i)));
    polygons.push_back(std::move(polygon));
    return;
  }
  if (type == GEOS_MULTIPOLYGON || type == GEOS_GEOMETRYCOLLECTION) {
    const int count = GEOSGetNumGeometries_r(handle, geometry);
    for (int i = 0; i < count; ++i)
      collectPolygons(handle, GEOSGetGeometryN_r(handle, geometry, i), polygons);
  }
}

Geometry readGeometry(GEOSContextHandle_t handle, const GEOSGeometry *geometry) {
  Geometry result;
  collectPolygons(handle, geometry, result.polygons);
  if (geometry && !GEOSArea_r(handle, geometry, &result.area))
    throw std::runtime_error("GEOSArea_r failed");
  return result;
}

GeomPtr unaryUnion(GEOSContextHandle_t handle, const std::vector<GeomPtr> &geometries) {
  std::vector<GEOSGeometry *> owned;
  owned.reserve(geometries.size());
  for (const auto &geometry : geometries)
    if (geometry)
      owned.push_back(GEOSGeom_clone_r(handle, geometry.get()));
  GeomPtr collection = makeGeom(handle, GEOSGeom_createCollection_r(
      handle, GEOS_GEOMETRYCOLLECTION, owned.data(), static_cast<unsigned int>(owned.size())));
  if (!collection)
    throw std::runtime_error("GEOS collection creation failed");
  return makeGeom(handle, GEOSUnaryUnion_r(handle, collection.get()));
}

} // namespace

SpatialPartitionResult spatialCells(const Polygon &polygon,
                                    const std::vector<PartitionWell> &wells,
                                    const std::vector<int> &labels,
                                    const std::vector<std::vector<double>> &matrix,
                                    int grid) {
  if (polygon.exterior.points.size() < 3 || grid < 1)
    throw std::invalid_argument("invalid polygon or grid size");
  const std::size_t n = wells.size();
  if (labels.size() != n || matrix.size() != n)
    throw std::invalid_argument("wells, labels and matrix size mismatch");
  if (n == 0)
    throw std::invalid_argument("wells must not be empty");
  for (const auto &row : matrix)
    if (row.size() != n)
      throw std::invalid_argument("distance matrix must be square");
  std::map<int, int> counts;
  for (int label : labels)
    ++counts[label];
  const int clusters = static_cast<int>(counts.size());
  for (int i = 0; i < clusters; ++i)
    if (!counts.contains(i))
      throw std::invalid_argument("cluster labels must be contiguous from zero");

  GeosContext geos;
  GeomPtr domain = makePolygon(geos.handle, polygon);
  if (!domain)
    throw std::runtime_error("GEOS polygon creation failed");
  domain = makeGeom(geos.handle, GEOSBuffer_r(geos.handle, domain.get(), 0.0, 8));
  if (!domain)
    throw std::runtime_error("GEOS polygon repair failed");

  std::vector<int> medoids;
  for (int cluster = 0; cluster < clusters; ++cluster) {
    double best = std::numeric_limits<double>::infinity();
    int chosen = -1;
    for (std::size_t i = 0; i < n; ++i) {
      if (labels[i] != cluster)
        continue;
      double sum = 0.0;
      for (std::size_t j = 0; j < n; ++j)
        if (labels[j] == cluster)
          sum += matrix[i][j];
      if (sum < best) {
        best = sum;
        chosen = static_cast<int>(i);
      }
    }
    if (chosen < 0)
      throw std::runtime_error("empty cluster");
    medoids.push_back(chosen);
  }

  std::vector<std::vector<double>> soft(n, std::vector<double>(static_cast<std::size_t>(clusters)));
  for (std::size_t i = 0; i < n; ++i) {
    double total = 0.0;
    for (int cluster = 0; cluster < clusters; ++cluster) {
      const double value = 1.0 / std::pow(matrix[i][static_cast<std::size_t>(medoids[cluster])] + 0.05, 2);
      soft[i][static_cast<std::size_t>(cluster)] = value;
      total += value;
    }
    for (int cluster = 0; cluster < clusters; ++cluster) {
      double &value = soft[i][static_cast<std::size_t>(cluster)];
      value = 0.3 * value / total +
              0.7 * (labels[i] == cluster ? 1.0 : 0.0);
    }
  }

  std::vector<double> nearest(n, std::numeric_limits<double>::infinity());
  std::vector<int> duplicates(n, 0);
  for (std::size_t i = 0; i < n; ++i) {
    for (std::size_t j = 0; j < n; ++j) {
      const double distance = std::hypot(wells[i].x - wells[j].x, wells[i].y - wells[j].y);
      if (distance < 1.0) {
        ++duplicates[i];
        continue;
      }
      nearest[i] = std::min(nearest[i], distance);
    }
  }
  std::vector<double> finiteNearest;
  for (double value : nearest)
    if (std::isfinite(value))
      finiteNearest.push_back(value);
  const double reach = finiteNearest.empty() ? 0.0 : 2.0 * detail::median(finiteNearest);

  double minX = 0.0, maxX = 0.0, minY = 0.0, maxY = 0.0;
  if (!GEOSGeom_getXMin_r(geos.handle, domain.get(), &minX) ||
      !GEOSGeom_getXMax_r(geos.handle, domain.get(), &maxX) ||
      !GEOSGeom_getYMin_r(geos.handle, domain.get(), &minY) ||
      !GEOSGeom_getYMax_r(geos.handle, domain.get(), &maxY))
    throw std::runtime_error("GEOS bounds read failed");
  const double dx = (maxX - minX) / static_cast<double>(grid);
  const double dy = (maxY - minY) / static_cast<double>(grid);

  SpatialPartitionResult result;
  result.medoids = medoids;
  std::vector<std::vector<GeomPtr>> regionGeometries(static_cast<std::size_t>(clusters));
  double totalArea = 0.0;
  double farArea = 0.0;
  for (int i = 0; i < grid; ++i) {
    for (int j = 0; j < grid; ++j) {
      GeomPtr box = makeBox(geos.handle, minX + i * dx, minY + j * dy,
                            minX + (i + 1) * dx, minY + (j + 1) * dy);
      GeomPtr intersection = makeGeom(geos.handle, GEOSIntersection_r(
          geos.handle, domain.get(), box.get()));
      if (!intersection)
        throw std::runtime_error("GEOS intersection failed");
      intersection = makeGeom(geos.handle, GEOSBuffer_r(
          geos.handle, intersection.get(), 0.0, 8));
      if (!intersection || GEOSisEmpty_r(geos.handle, intersection.get()) == 1)
        continue;
      const Geometry geometry = readGeometry(geos.handle, intersection.get());
      if (geometry.area <= 0.0)
        continue;
      GeomPtr center = makeGeom(geos.handle, GEOSPointOnSurface_r(geos.handle, intersection.get()));
      if (!center)
        throw std::runtime_error("GEOS representative point failed");
      double x = 0.0, y = 0.0;
      if (!GEOSGeomGetX_r(geos.handle, center.get(), &x) ||
          !GEOSGeomGetY_r(geos.handle, center.get(), &y))
        throw std::runtime_error("GEOS representative point read failed");

      std::vector<double> weights(n);
      double weightTotal = 0.0;
      double minimumDistance = std::numeric_limits<double>::infinity();
      for (std::size_t k = 0; k < n; ++k) {
        const double distance = std::hypot(x - wells[k].x, y - wells[k].y);
        minimumDistance = std::min(minimumDistance, distance);
        weights[k] = 1.0 / (std::pow(distance + 10.0, 2) * duplicates[k]);
        weightTotal += weights[k];
      }
      std::vector<double> probability(static_cast<std::size_t>(clusters), 0.0);
      for (std::size_t k = 0; k < n; ++k)
        for (int cluster = 0; cluster < clusters; ++cluster)
          probability[static_cast<std::size_t>(cluster)] +=
              weights[k] * soft[k][static_cast<std::size_t>(cluster)] / weightTotal;
      const int chosen = static_cast<int>(std::max_element(
          probability.begin(), probability.end()) - probability.begin());
      auto sorted = probability;
      std::sort(sorted.begin(), sorted.end(), std::greater<double>());
      const double confidence = clusters > 1 ? sorted[0] - sorted[1] : 1.0;
      const bool extrapolated = minimumDistance > reach;
      result.cells.push_back({chosen, confidence, extrapolated, geometry});
      regionGeometries[static_cast<std::size_t>(chosen)].push_back(std::move(intersection));
      totalArea += geometry.area;
      if (extrapolated)
        farArea += geometry.area;
    }
  }

  for (int cluster = 0; cluster < clusters; ++cluster) {
    auto &geometries = regionGeometries[static_cast<std::size_t>(cluster)];
    if (geometries.empty())
      continue;
    GeomPtr united = unaryUnion(geos.handle, geometries);
    result.regions.push_back({cluster, readGeometry(geos.handle, united.get())});
  }
  result.extrapolatedAreaRatio = totalArea > 0.0 ? farArea / totalArea : 0.0;
  return result;
}

} // namespace paleo::stratigraphy_web
