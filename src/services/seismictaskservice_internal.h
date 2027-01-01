// 层：数据
#pragma once

#include "domain/result.h"
#include "services/seismictaskservice.h"
#include "services/paleotask.h"
#include "Engine/Sdk.h"
#include "Engine/Types.h"

#include <QHash>
#include <QMutex>
#include <QString>
#include <atomic>
#include <memory>

namespace seismic {

// 条目：一个已打开的 sdk::Dataset 及其并发互斥锁与 LRU 计数
struct SeismicDatasetEntry {
  std::shared_ptr<sdk::Dataset> dataset;
  QMutex mutex;          // engine 契约：一次一个线程使用 Dataset
  quint64 lastUse = 0;
};

// 条目注册表：以 shared_ptr 持有（服务与各 worker 各持引用）。worker 在
// 服务析构后仍可能排队在 registry->mutex 上——注册表必须活到最后一个
// 使用者退出，否则出现「锁在等待者手中被销毁」的析构竞态（挂死/UAF）。
struct SeismicDatasetRegistry {
  QMutex mutex;
  QHash<QString, std::shared_ptr<SeismicDatasetEntry>> entries;
  quint64 clock = 0;
};

// 条目键：路径 + 后端枚举（同一 .sgy 的 Auto 直读与显式 .sf3p 并存）。
QString entryKey(const QString &path, sdk::Backend backend);

// Slice2D → SgySliceImage 的字段平移（values/rgba 保有 NaN 语义）。
std::shared_ptr<SgySliceImage> toSliceImage(const engine::Slice2D &slice);

// 从已打开的 Dataset 提取后端状态
SeismicBackendStatus statusFromDataset(const sdk::Dataset &dataset);

// 按需打开并缓存条目。registry 以值参 shared_ptr 传入：worker 与服务共用，
// 生命周期自动延伸过任何在途 worker。
std::shared_ptr<SeismicDatasetEntry> datasetEntryFor(
    const std::shared_ptr<SeismicDatasetRegistry> &registry,
    const QString &path, sdk::Backend backend);

// 计算磁盘文件的 SHA-256 十六进制摘要
QString sha256OfFile(const QString &path);

// 去重缓存产物名：<attrId>_<scope>_<hash12>.<ext>
QString attrCacheFilePath(const QString &outputDir, const QString &attrId,
                          const QString &scope, const QString &paramHash,
                          const QString &ext);

// 独占暂存路径与原子发布/sidecar 读写（同参数并发重发互不覆盖半成品）。
QString makeUniqueTempPath(const QString &finalPath);
paleo::VoidResult publishStagedAttrFile(const QString &writePath, const QString &finalPath,
                                        PaleoTask *task, const std::atomic_bool &superseded);
bool writeProvSidecar(const QString &provPath, const QString &paramHash,
                      const QString &attrId, const QString &scope);
QString readProvSidecarHash(const QString &provPath);

// F5-8：失败结果统一回填——work 显式错误为空时取任务 errorText（runTaskBody
// 捕获的异常文案），避免 UI 收到空失败提示。
template <typename Result>
Result withTaskError(Result result, const PaleoTask *task)
{
  if (result.error.isEmpty() && task)
    result.error = task->errorText();
  return result;
}

inline SeismicTaskService::SeismicAttrTimeSliceResult
attrTimeSliceSubmitFailure(const SeismicTaskService::SeismicAttrTimeSliceResult &src)
{
  SeismicTaskService::SeismicAttrTimeSliceResult r; r.attrId = src.attrId; r.sampleIndex = src.sampleIndex;
  r.error = QStringLiteral("任务提交失败"); return r;
}
inline SeismicTaskService::SeismicAttrVolumeResult
attrVolumeSubmitFailure(const SeismicTaskService::SeismicAttrVolumeResult &src)
{
  SeismicTaskService::SeismicAttrVolumeResult r; r.attrId = src.attrId; r.error = QStringLiteral("任务提交失败"); return r;
}

} // namespace seismic
