// 层：QGIS 封装
#include "mappingimpactops.h"

#include "composeattribution.h"

#include <QHash>
#include <QSet>

#include <algorithm>
#include <cmath>
#include <memory>

#include <qgscoordinatereferencesystem.h>
#include <qgsfeature.h>
#include <qgsfeatureiterator.h>
#include <qgsfeaturerequest.h>
#include <qgsgeometry.h>
#include <qgsmaplayer.h>
#include <qgsrasterblock.h>
#include <qgsrasterdataprovider.h>
#include <qgsrasterlayer.h>
#include <qgsrectangle.h>
#include <qgsspatialindex.h>
#include <qgsvectorlayer.h>

namespace paleo::qgis {
namespace {

std::shared_ptr<QgsMapLayer> asMapLayer(const std::shared_ptr<QObject> &hold) {
  if (!hold) return {};
  auto *layer = qobject_cast<QgsMapLayer *>(hold.get());
  return layer ? std::shared_ptr<QgsMapLayer>(hold, layer) : std::shared_ptr<QgsMapLayer>{};
}

QList<paleo::attribution::ResolvedInput> toResolved(const QList<ImpactReplayInputSpec> &specs) {
  QList<paleo::attribution::ResolvedInput> out;
  out.reserve(specs.size());
  for (const auto &spec : specs) {
    paleo::attribution::ResolvedInput input;
    input.layerId = spec.layerId;
    input.versionId = spec.versionId;
    input.title = spec.title;
    input.assetId = spec.assetId;
    input.priority = spec.priority;
    input.continuous = spec.continuous;
    input.raster = spec.raster;
    input.missing = spec.missing;
    input.catalogMissing = spec.catalogMissing;
    input.missingReason = spec.missingReason;
    input.hold = asMapLayer(spec.hold);
    input.layer = input.hold.get();
    out << input;
  }
  return out;
}

} // namespace

ImpactGridDiff diffImpactReplayGrids(
    const QList<ImpactReplayInputSpec> &baseInputs,
    const QList<ImpactReplayInputSpec> &subInputs,
    const QVariantList &facies,
    const QList<double> &thresholds,
    qint64 maxCells,
    const paleo::attribution::FrozenGrid &frozen) {
  const auto before = paleo::attribution::replayGrid(toResolved(baseInputs), facies, thresholds, maxCells, frozen);
  const auto after = paleo::attribution::replayGrid(
      toResolved(subInputs), facies, thresholds, maxCells, paleo::attribution::FrozenGrid{});
  ImpactGridDiff diff;
  if (!before.valid || !after.valid || before.cols != after.cols ||
      before.rows != after.rows || before.extent != after.extent) {
    return diff;
  }
  diff.valid = true;
  diff.totalCells = qint64(before.cols) * before.rows;
  const double cw = before.extent.width() / before.cols;
  const double ch = before.extent.height() / before.rows;
  const int stride = std::max<int>(1, int(std::sqrt(double(before.cols * before.rows) / 20000.0)));
  bool firstSeeded = false;
  QgsRectangle changedExtent;
  for (int y = 0; y < before.rows; ++y) {
    for (int x = 0; x < before.cols; ++x) {
      const int i = y * before.cols + x;
      if (before.codes[i] == after.codes[i]) continue;
      ++diff.changedCells;
      if ((x % stride == 0 && y % stride == 0) || !firstSeeded) {
        firstSeeded = true;
        const double cx = before.extent.xMinimum() + (x + 0.5) * cw;
        const double cy = before.extent.yMaximum() - (y + 0.5) * ch;
        diff.changedCenters.append({cx, cy});
        changedExtent.combineExtentWith(QgsRectangle(cx - cw / 2, cy - ch / 2, cx + cw / 2, cy + ch / 2));
      }
    }
  }
  diff.xMin = changedExtent.xMinimum();
  diff.yMin = changedExtent.yMinimum();
  diff.xMax = changedExtent.xMaximum();
  diff.yMax = changedExtent.yMaximum();
  diff.samplingStride = stride;
  return diff;
}

void scanVectorInterpretationRows(
    const std::shared_ptr<QObject> &hold,
    int maxScan,
    int *scannedSoFar,
    bool *truncatedOut,
    const std::function<void(const ImpactFeatureMeta &)> &onRow) {
  const auto layerHold = asMapLayer(hold);
  auto *layer = qobject_cast<QgsVectorLayer *>(layerHold.get());
  if (!layer) return;
  QgsFeatureRequest request;
  request.setFlags(Qgis::FeatureRequestFlag::NoGeometry);
  QgsFeature f;
  auto it = layer->getFeatures(request);
  while (it.nextFeature(f)) {
    if (scannedSoFar && ++(*scannedSoFar) > maxScan) {
      if (truncatedOut) *truncatedOut = true;
      return;
    }
    ImpactFeatureMeta meta;
    meta.fid = f.id();
    const int uidField = f.fields().indexOf(QStringLiteral("paleo_feature_uid"));
    meta.hasUidField = uidField >= 0;
    meta.uid = uidField < 0 ? QString() : f.attribute(uidField).toString();
    meta.interpretationRaw = f.attribute(QStringLiteral("paleo_interpretation")).toString();
    if (onRow) onRow(meta);
  }
}

bool locateImpactFeaturesAtCenters(
    const std::shared_ptr<QObject> &hold,
    const QVector<ImpactPoint> &centers,
    const std::function<bool()> &cancel,
    const std::function<bool(const ImpactFeatureMeta &)> &onHit,
    bool *openedOut,
    bool *cancelledOut) {
  if (openedOut) *openedOut = false;
  if (cancelledOut) *cancelledOut = false;
  const auto layerHold = asMapLayer(hold);
  auto *layer = qobject_cast<QgsVectorLayer *>(layerHold.get());
  if (!layer) return false;
  if (openedOut) *openedOut = true;

  struct FeatureInfo {
    ImpactFeatureMeta meta;
    QgsGeometry geometry;
  };
  QgsSpatialIndex index;
  QHash<QgsFeatureId, FeatureInfo> infos;
  {
    QgsFeature f;
    auto it = layer->getFeatures();
    while (it.nextFeature(f)) {
      if (cancel && cancel()) {
        if (cancelledOut) *cancelledOut = true;
        return false;
      }
      if (f.geometry().isEmpty()) continue;
      QgsFeature indexed(f.id());
      indexed.setGeometry(f.geometry());
      index.addFeature(indexed);
      FeatureInfo info;
      info.meta.fid = f.id();
      const int field = f.fields().indexOf(QStringLiteral("paleo_feature_uid"));
      info.meta.hasUidField = field >= 0;
      info.meta.uid = field < 0 ? QString() : f.attribute(field).toString();
      info.meta.interpretationRaw = f.attribute(QStringLiteral("paleo_interpretation")).toString();
      info.geometry = f.geometry();
      infos.insert(f.id(), info);
    }
  }
  for (const ImpactPoint &center : centers) {
    const auto candidates = index.intersects(QgsRectangle(center.x, center.y, center.x, center.y));
    for (const auto id : candidates) {
      const auto info = infos.value(id);
      if (!info.geometry.contains(center.x, center.y)) continue;
      if (onHit && !onHit(info.meta)) {
        return true; // 调用方触发截断上限，正常停止
      }
    }
  }
  return true;
}

paleo::VoidResult compareVersionRasterLayers(
    const std::shared_ptr<QObject> &beforeHold,
    const std::shared_ptr<QObject> &afterHold,
    qint64 maxCells,
    const std::function<bool()> &cancel,
    const std::function<void(double, const QString &)> &progress,
    QVariantMap *statsOut) {
  const auto failKey = [](const QString &key) {
    return paleo::VoidResult::error(
        QStringLiteral("mapping_operation_failed"), QString(),
        QVariantMap{{QStringLiteral("operation"), QStringLiteral("compareVersionRasterLayers")},
                    {QStringLiteral("errorKey"), key}});
  };
  const auto bHold = asMapLayer(beforeHold);
  const auto aHold = asMapLayer(afterHold);
  auto *before = qobject_cast<QgsRasterLayer *>(bHold.get());
  auto *after = qobject_cast<QgsRasterLayer *>(aHold.get());
  if (!before || !after) {
    return failKey(QStringLiteral("need_raster"));
  }
  if (before->crs() != after->crs()) {
    return failKey(QStringLiteral("crs_mismatch"));
  }
  if (before->width() != after->width() || before->height() != after->height() ||
      before->extent() != after->extent()) {
    return failKey(QStringLiteral("grid_mismatch"));
  }
  const int cols = before->width(), rows = before->height();
  if (qint64(cols) * rows > maxCells) {
    return failKey(QStringLiteral("grid_too_large"));
  }
  std::unique_ptr<QgsRasterBlock> beforeBlock(
      before->dataProvider()->block(1, before->extent(), cols, rows));
  std::unique_ptr<QgsRasterBlock> afterBlock(
      after->dataProvider()->block(1, after->extent(), cols, rows));
  if (!beforeBlock || !beforeBlock->isValid() || !afterBlock || !afterBlock->isValid()) {
    return failKey(QStringLiteral("read_failed"));
  }
  qint64 changed = 0, unchanged = 0, total = 0;
  QHash<QString, qint64> matrix;
  const qint64 blockCells = qint64(beforeBlock->width()) * beforeBlock->height();
  for (qint64 i = 0; i < blockCells; ++i) {
    if (cancel && ((i & 0xFFFF) == 0) && cancel()) {
      return failKey(QStringLiteral("cancelled"));
    }
    if ((i & 0x3FFFF) == 0 && progress) {
      progress(blockCells > 0 ? 100.0 * i / blockCells : 0.0, QStringLiteral("scan"));
    }
    const double rawBefore = beforeBlock->value(i);
    const double rawAfter = afterBlock->value(i);
    const bool nodataBefore = beforeBlock->isNoData(i) || !std::isfinite(rawBefore);
    const bool nodataAfter = afterBlock->isNoData(i) || !std::isfinite(rawAfter);
    if (nodataBefore && nodataAfter) continue;
    ++total;
    const int codeBefore = nodataBefore ? -9999 : int(std::round(rawBefore));
    const int codeAfter = nodataAfter ? -9999 : int(std::round(rawAfter));
    if (codeBefore == codeAfter) {
      ++unchanged;
      continue;
    }
    ++changed;
    matrix[QStringLiteral("%1>%2").arg(codeBefore).arg(codeAfter)]++;
  }
  QVariantList codeMatrix;
  for (auto it = matrix.cbegin(); it != matrix.cend(); ++it) {
    codeMatrix << QVariantMap{{"transition", it.key()},
                              {"cells", QVariant::fromValue(it.value())}};
  }
  if (statsOut) {
    statsOut->insert(QStringLiteral("cells_changed"), QVariant::fromValue(changed));
    statsOut->insert(QStringLiteral("cells_unchanged"), QVariant::fromValue(unchanged));
    statsOut->insert(QStringLiteral("total_cells"), QVariant::fromValue(total));
    statsOut->insert(QStringLiteral("code_matrix"), codeMatrix);
  }
  return paleo::VoidResult::ok(paleo::Unit{});
}

int vectorLayerFeatureCountObj(const std::shared_ptr<QObject> &hold) {
  const auto layerHold = asMapLayer(hold);
  auto *layer = qobject_cast<QgsVectorLayer *>(layerHold.get());
  return layer ? int(layer->featureCount()) : -1;
}

std::shared_ptr<QObject> openVersionLayerHandle(const QString &path,
                                                bool rasterFirst,
                                                const QString &localGridCrsWkt) {
  const auto open = [&path](bool raster) -> std::unique_ptr<QgsMapLayer> {
    if (raster) {
      return std::make_unique<QgsRasterLayer>(path, QStringLiteral("attribution"), QStringLiteral("gdal"));
    }
    return std::make_unique<QgsVectorLayer>(path, QStringLiteral("attribution"), QStringLiteral("ogr"));
  };
  auto layer = open(rasterFirst);
  if (!layer->isValid()) layer = open(!rasterFirst);
  if (!layer->isValid()) return {};
  if (!layer->crs().isValid()) {
    layer->setCrs(QgsCoordinateReferenceSystem::fromWkt(localGridCrsWkt));
  }
  return std::shared_ptr<QgsMapLayer>(std::move(layer));
}

} // namespace paleo::qgis
