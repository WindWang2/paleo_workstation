// 层：功能
// 相栅格转面既有 qgs-audit/qgis-spread 债面计算 TU：worker 上独立打开栅格/
// 矢量层并执行 paleo:paleo_facies_polygonize 或聚类面四连通提取。prepare、
// commit、JobRunner 单槽与工程世代已收进 MappingPolygonizeService（#978 批 6）。
#include "mappingpolygonizeservice.h"

#include "../qgis/mappingartifactwriter.h"
#include "../qgis/mappingfeatureidentity.h"
#include "../qgis/qgisprocessingservice.h"
#include "../qgis/seismicclusterpatches.h"

#include <qgscoordinatereferencesystem.h>
#include <qgsrasterlayer.h>
#include <qgsvectorlayer.h>

bool MappingPolygonizeService::computePolygonize(
    PolygonizeJob &job, const std::function<bool()> &cancelled,
    const std::function<void(double)> &progress,
    QgisProcessingService *processing) {
  if (job.rawClusters) {
    const auto input = DerivedFileFingerprint::read(job.rasterUri, cancelled, &job.error);
    if (input.sha256.isEmpty()) return false;
    if (input.sha256 != job.rawClusterSha256) {
      job.error = tr("聚类栅格文件与登记版本不一致，请重新生成");
      return false;
    }
    if (!SeismicClusterPatches::polygonize(job.rasterUri, job.outputPath, job.crsWkt,
                                           &job.error, cancelled, progress)) return false;
    if (!input.matches(job.rasterUri)) {
      job.error = tr("聚类栅格在转面期间已改变，请重新生成");
      return false;
    }
    {
      QgsVectorLayer patches(job.outputPath + "|layername=cluster_patches", "patches", "ogr");
      if (!MappingFeatureIdentity::ensure(&patches, &job.error)) return false;
    }
    job.fingerprint = DerivedFileFingerprint::read(job.outputPath, cancelled, &job.error);
    return !job.fingerprint.sha256.isEmpty();
  }
  if (!processing) {
    job.error = tr("处理服务不可用");
    return false;
  }
  // 相栅格转面默认开平滑+聚合：逐像元聚类的椒盐噪点若直接多边形化会碎成
  // 噪声图斑（用户要求——「一定要做平滑和聚合，不然太细了」）。MIN_FRACTION
  // 按有效区占比吸收小斑块进最大邻斑——大栅格上固定像元数兜不住的碎斑
  // 都能并掉（2026-10-11 用户反馈相面小斑块太多）。
  QgsRasterLayer raster(job.rasterUri, QStringLiteral("facies"),
                        QStringLiteral("gdal"));
  if (!raster.isValid()) {
    job.error = tr("无法读取相栅格：%1").arg(job.rasterUri);
    return false;
  }
  if (!raster.crs().isValid() && !job.crsWkt.isEmpty())
    raster.setCrs(QgsCoordinateReferenceSystem::fromWkt(job.crsWkt));
  QgisProcessingService::ProcessingHooks hooks;
  hooks.cancelled = cancelled;
  hooks.progress = [progress](double p) {
    if (progress)
      progress(p * 0.9); // 末 10% 留给相属性同步
  };
  QString runErr;
  const auto output = processing->run(
      "paleo:paleo_facies_polygonize",
      {{"INPUT", QVariant::fromValue(static_cast<QgsMapLayer *>(&raster))},
       {"OUTPUT", job.outputPath},
       {"SMOOTH", 1},
       {"MIN_CELLS", 4},
       {"MIN_FRACTION", 0.0025},
       {"MIN_AREA", 0.0},
       {"SIMPLIFY", 0.0},
       {"BOUNDARY_SMOOTH", 2},
       {"VALUE_RANGES", job.valueRanges}},
      &runErr, hooks);
  if (output.isEmpty()) {
    job.error = runErr.isEmpty() ? tr("相栅格转面未返回结果") : runErr;
    return false;
  }
  // 算法 PROVENANCE（平滑/聚合/格网口径戳）：随版本落库，供归因与跨期对比
  // 自证同源；不改变既有读者。
  job.provenance = output.value("PROVENANCE");
  if (cancelled && cancelled())
    return false;
  {
    QgsVectorLayer outputLayer(job.outputPath + "|layername=facies_polygons",
                               "facies", "ogr");
    QString syncErr;
    if (!MappingFeatureIdentity::ensure(&outputLayer, &syncErr)) {
      job.error = syncErr; return false;
    }
    if (!MappingArtifactWriter::syncFaciesAttributes(&outputLayer, job.facies,
                                                     &syncErr)) {
      job.error = syncErr;
      return false;
    }
  }
  job.fingerprint =
      DerivedFileFingerprint::read(job.outputPath, cancelled, &job.error);
  if (job.fingerprint.sha256.isEmpty())
    return false;
  if (progress)
    progress(100.0);
  return true;
}
