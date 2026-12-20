// 层：功能
// MappingComposeService 的计算 TU（#978 批 4）：按作业快照委托
// paleo::qgis::composeRasterFromSources 调用 MappingArtifactWriter。
// 宿主 hook 注入、façade 转发与 factor 别名发布见 mappingworkbench_composeadapter.cpp。
#include "mappingcomposeservice.h"

#include "../qgis/mappingartifactwriter.h"
#include "../qgis/mappingjobops.h"

bool MappingComposeService::computeCompose(
    ComposeJob &job, const std::function<bool()> &cancel,
    const std::function<void(double)> &progress) {
  if (!paleo::qgis::composeRasterFromSources(job.outputPath, job.sources,
                                             job.facies, job.thresholds,
                                             &job.error, cancel, progress,
                                             &job.receipt))
    return false;
  job.fingerprint =
      DerivedFileFingerprint::read(job.outputPath, cancel, &job.error);
  return !job.fingerprint.sha256.isEmpty();
}
