// 层：功能
// MappingComposeService 的既有 Qgs 债面计算 TU（#978 批 4）：compute 按作业
// 快照恢复 QgsRasterLayer/QgsVectorLayer 并调用 MappingArtifactWriter。本文件
// 保留原文件名，避免拆分扩大 qgs-audit/qgis-spread 文件数；宿主 hook 注入、
// façade 转发与 factor 别名发布见 mappingworkbench_composeadapter.cpp。
#include "mappingcomposeservice.h"

#include "../qgis/mappingartifactwriter.h"

#include <QSet>

#include <memory>
#include <vector>

#include <qgscoordinatereferencesystem.h>
#include <qgsmaplayer.h>
#include <qgsrasterlayer.h>
#include <qgsvectorlayer.h>

bool MappingComposeService::computeCompose(
    ComposeJob &job, const std::function<bool()> &cancel,
    const std::function<void(double)> &progress) {
  std::vector<std::unique_ptr<QgsMapLayer>> owned;
  QList<QgsMapLayer *> layers;
  QSet<QString> continuous;
  for (const auto &entry : job.sources) {
    if (cancel && cancel())
      return false;
    const auto source = entry.toMap();
    std::unique_ptr<QgsMapLayer> layer;
    if (source.value("type").toString() == "raster")
      layer = std::make_unique<QgsRasterLayer>(
          source.value("source").toString(), "compose", "gdal");
    else
      layer = std::make_unique<QgsVectorLayer>(
          source.value("source").toString(), "compose",
          source.value("provider", "ogr").toString());
    layer->setCrs(
        QgsCoordinateReferenceSystem::fromWkt(source.value("crs").toString()));
    if (source.value("continuous").toBool())
      continuous.insert(layer->id());
    layers << layer.get();
    owned.push_back(std::move(layer));
  }
  if (!MappingArtifactWriter::composeRaster(job.outputPath, layers, job.facies,
                                            job.thresholds, continuous,
                                            &job.error, cancel, progress,
                                            &job.receipt))
    return false;
  job.fingerprint =
      DerivedFileFingerprint::read(job.outputPath, cancel, &job.error);
  return !job.fingerprint.sha256.isEmpty();
}
