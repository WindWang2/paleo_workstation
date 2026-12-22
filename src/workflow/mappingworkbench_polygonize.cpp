// 层：功能
// 相栅格转面计算 TU：委托 paleo::qgis::runFaciesPolygonize 或聚类面四连通提取。
// prepare、commit、JobRunner 单槽与工程世代已收进 MappingPolygonizeService（#978 批 6）。
#include "mappingpolygonizeservice.h"

#include "../qgis/mappingjobops.h"
#include "../qgis/seismicclusterpatches.h"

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
    if (const auto r = paleo::qgis::ensureClusterPatchIdentity(job.outputPath); !r) {
      job.error = r.message();
      return false;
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
  if (const auto r = paleo::qgis::runFaciesPolygonize(job.rasterUri, job.crsWkt, job.outputPath,
                                                      job.valueRanges, job.facies, processing,
                                                      cancelled, progress, &job.provenance); !r) {
    job.error = r.message();
    return false;
  }
  job.fingerprint =
      DerivedFileFingerprint::read(job.outputPath, cancelled, &job.error);
  if (job.fingerprint.sha256.isEmpty())
    return false;
  if (progress)
    progress(100.0);
  return true;
}
