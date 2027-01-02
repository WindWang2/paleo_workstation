// 层：数据
#include "services/seismictaskservice.h"
#include "io/cachebudget.h"   // A-W5：预算注册面（本 TU 直接 include，重头不出闸）
#include "io/cachecore.h"     // A-W5：CacheStats（同上）
#include "services/seismictaskservice_internal.h"
#include "domain/fspathutils.h"
#include "metadata/atomicfile.h"
#include "services/paleotaskservice.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutexLocker>
#include <QRandomGenerator>
#include <QStringList>
#include <mutex>

#if defined(Q_OS_UNIX)
#include <unistd.h>
#elif defined(Q_OS_WINDOWS)
#include <windows.h>
#endif

#include <filesystem>

namespace seismic {

// 条目键：路径 + 后端枚举（同一 .sgy 的 Auto 直读与显式 .sf3p 并存）。
QString entryKey(const QString &path, sdk::Backend backend)
{
  const QFileInfo source(path);
  return path + QLatin1Char('|') + QString::number(static_cast<int>(backend)) +
      QStringLiteral("|%1:%2:%3").arg(source.size()).arg(source.lastModified().toMSecsSinceEpoch()).arg(source.metadataChangeTime().toMSecsSinceEpoch());
}

// Slice2D → SgySliceImage 的字段平移（values/rgba 保有 NaN 语义）。
std::shared_ptr<SgySliceImage> toSliceImage(const engine::Slice2D &slice)
{
  auto image = std::make_shared<SgySliceImage>();
  image->width = slice.width;
  image->height = slice.height;
  image->valueMin = slice.valueMin;
  image->valueMax = slice.valueMax;
  image->values = slice.values;
  image->rgba = slice.rgba;
  return image;
}

SeismicBackendStatus statusFromDataset(const sdk::Dataset &dataset)
{
  SeismicBackendStatus status;
  status.ok = dataset.IsOpen();
  status.backendName = QString::fromLatin1(dataset.BackendName());
  status.fellBackToDirect = dataset.FellBackToDirect();
  status.quality = QString::fromStdString(dataset.QualityName());
  status.geometry = QString::fromStdString(dataset.GeometryDescription());
  status.lodLevels = dataset.LodLevelCount();
  status.activeLod = dataset.ActiveLodLevel();
  return status;
}

// 按需打开并缓存条目。registry 以值参 shared_ptr 传入：worker 与服务共用，
// 生命周期自动延伸过任何在途 worker。
std::shared_ptr<SeismicDatasetEntry> datasetEntryFor(
    const std::shared_ptr<SeismicDatasetRegistry> &registry,
    const QString &path, sdk::Backend backend)
{
  const QString key = entryKey(path, backend);
  {
    QMutexLocker lock(&registry->mutex);
    auto it = registry->entries.find(key);
    if (it != registry->entries.end())
    {
      it.value()->lastUse = ++registry->clock;
      return it.value();
    }
  }

  sdk::OpenOptions options;
  options.backend = backend;
  if (backend == sdk::Backend::Paged)
    options.progressiveLod = true; // 兄弟层级发现 + 从最粗层起步
  engine::Status openStatus;
  auto dataset = sdk::Dataset::Open(paleo::toFsPath(path), options, openStatus);
  if (!dataset || !openStatus.ok())
    return nullptr;

  auto entry = std::make_shared<SeismicDatasetEntry>();
  entry->dataset = std::move(dataset);

  QMutexLocker lock(&registry->mutex);
  entry->lastUse = ++registry->clock;
  registry->entries.insert(key, entry);

  // 有界缓存：超出 8 个时淘汰最久未用
  while (registry->entries.size() > 8)
  {
    QString oldestKey;
    quint64 oldestUse = ~0ull;
    for (auto eit = registry->entries.begin(); eit != registry->entries.end(); ++eit)
    {
      if (eit.value()->lastUse < oldestUse)
      {
        oldestUse = eit.value()->lastUse;
        oldestKey = eit.key();
      }
    }
    if (oldestKey.isEmpty())
      break;
    registry->entries.remove(oldestKey);
  }
  return entry;
}

QString sha256OfFile(const QString &path)
{
  QFile f(path);
  if (!f.open(QIODevice::ReadOnly))
    return QString();
  QCryptographicHash hash(QCryptographicHash::Sha256);
  if (!hash.addData(&f))
    return QString();
  return QString::fromLatin1(hash.result().toHex());
}

// A-W5（#974）：宿主地震缓存 → 统一预算的适配器（本 TU 内部类）。
// bytes/capacity/hits/misses/evictions 全部取自 SgyDataCache 实值；LRU
// 收缩经 SetBudget 目标收缩后复原配置容量（被渲染端持有的图片不驱逐——
// 预算是软政策，可能暂时超预算，如实上报释放差值）；lastAccess 由生产
// 缓存路径 noteDataCacheAccess() 打点。实例身份 sgy-data-cache-<序号>：
// 稳定且不跨实例复用。注销等 manager 的 eviction 引用归零（防边驱逐边
// 析构悬空）；收缩/复原序列持独立互斥（并发 enforce 不得把临时收缩值当
// 配置容量复原）。
class SeismicCacheBudgetAdapter final : public EvictableCache
{
public:
  explicit SeismicCacheBudgetAdapter(SgyDataCache &cache)
      : m_cache(cache),
        m_id(QStringLiteral("sgy-data-cache-%1").arg(s_instanceSeq.fetch_add(1) + 1))
  {
    CacheBudgetManager::instance()->registerCache(this);
  }
  ~SeismicCacheBudgetAdapter() override
  {
    CacheBudgetManager::instance()->unregisterCache(this);
  }
  SeismicCacheBudgetAdapter(const SeismicCacheBudgetAdapter &) = delete;
  SeismicCacheBudgetAdapter &operator=(const SeismicCacheBudgetAdapter &) = delete;
  QString cacheId() const override { return m_id; }
  qint64 bytes() const override { return qint64(m_cache.UsedBytes()); }
  qint64 capacity() const override { return qint64(m_cache.Budget()); }
  qint64 evictLRUEntries(qint64 targetBytes) override
  {
    const qint64 target = qMax<qint64>(0, targetBytes);
    const qint64 used = bytes();
    if (used <= target)
      return 0;
    QMutexLocker evictLock(&m_evictMutex); // 串行「读配置→收缩→复原」
    const qint64 configured = capacity();
    m_cache.SetBudget(std::size_t(target));
    const qint64 freed = used - bytes();
    m_cache.SetBudget(std::size_t(qMax<qint64>(0, configured)));
    noteAccess();
    return freed;
  }
  CacheStats stats() const override
  {
    CacheStats out;
    out.hits = m_cache.Hits();
    out.misses = m_cache.Misses();
    out.evictions = m_cache.Evictions();
    // diskHits/diskWrites/selfHeals 不适用（纯内存）；pinnedSkips 供应商
    // 缓存无该口径（Evictions 已含全部实际驱逐）。
    return out;
  }
  qint64 lastAccessMs() const override
  {
    QMutexLocker lock(&m_accessMutex);
    return m_lastAccessMs;
  }
  void noteAccess()
  {
    QMutexLocker lock(&m_accessMutex);
    m_lastAccessMs = QDateTime::currentMSecsSinceEpoch();
  }

private:
  SgyDataCache &m_cache;
  const QString m_id;
  mutable QMutex m_accessMutex;
  qint64 m_lastAccessMs = 0;
  QMutex m_evictMutex; // 独立于 m_accessMutex（evict 尾部调 noteAccess）
  static std::atomic<quint64> s_instanceSeq;
};
std::atomic<quint64> SeismicCacheBudgetAdapter::s_instanceSeq{0};

void SeismicTaskService::noteDataCacheAccess() { cacheBudgetAdapter_->noteAccess(); }

SeismicTaskService::~SeismicTaskService() = default; // cacheBudgetAdapter_ 先于 dataCache_ 析构（注销预算注册）


int SeismicTaskService::activeTaskCount() const
{
  return gate_ ? gate_->active.load() : 0;
}

void SeismicTaskService::resetForProject()
{
  const auto cancelMap = [](QHash<QString, QPointer<PaleoTask>> &tasks) {
    for (auto it = tasks.begin(); it != tasks.end(); ++it)
      if (PaleoTask *t = it.value().data(); t && t->running())
        t->requestCancel();
    tasks.clear();
  };
  const auto supersede = [](QHash<QString, std::shared_ptr<std::atomic_bool>> &flags) {
    for (auto it = flags.begin(); it != flags.end(); ++it)
      if (it.value())
        it.value()->store(true);
    flags.clear();
  };
  cancelMap(inFlightTiledTasks_);
  cancelMap(inFlightPropagation_);
  cancelMap(inFlightAttrScans_);
  supersede(tiledSuperseded_);
  supersede(propagationSuperseded_);
  supersede(attrScanSuperseded_);
  {
    QMutexLocker lock(&registry_->mutex);
    registry_->entries.clear();
  }
  dataCache_.Clear();
  sectionCache_.clear();
  sectionCacheClock_ = 0;
  if (cacheBudgetAdapter_)
    cacheBudgetAdapter_->noteAccess();
}

void SeismicTaskService::invalidateDataset(const QString &path)
{
  // 3D 切片以 .sf3c.meta 路径作 Dataset 注册键，转码完成按 workspace base
  // 失效——两种键同时清（反向亦然），避免旧 Dataset 条目/句柄滞留。
  const QString metaSuffix = QStringLiteral(".sf3c.meta");
  QStringList paths{path};
  if (path.endsWith(metaSuffix, Qt::CaseInsensitive))
    paths << path.left(path.size() - metaSuffix.size());
  else
    paths << path + metaSuffix;
  QMutexLocker lock(&registry_->mutex);
  for (const QString &p : paths)
  {
    // 条目键含 size/mtime/ctime：转码重写文件后按当前 stat 重算键对不上旧条目，
    // 必须按路径前缀清除该路径下所有后端的条目。
    const QString prefix = p + QLatin1Char('|');
    for (auto it = registry_->entries.begin(); it != registry_->entries.end();) {
      if (it.key().startsWith(prefix))
        it = registry_->entries.erase(it);
      else
        ++it;
    }
  }
  // #391：切片 LRU 同步清——转码/重写后 dataCache_ 的旧切片不得继续供
  // 图（键虽含 mtime，注册表失效语义要求同时归还预算）。
  lock.unlock();
  dataCache_.Clear();
  cacheBudgetAdapter_->noteAccess(); // A-W5：失效也是缓存访问（访问时钟如实）
}

SeismicTaskService::SeismicTaskService(PaleoTaskService *taskService,
                                       std::size_t dataCacheBudgetMb,
                                       QObject *parent)
  : QObject(parent),
    taskService_(taskService),
    dataCache_(dataCacheBudgetMb * 1024ull * 1024ull),
    cacheBudgetAdapter_(std::make_unique<SeismicCacheBudgetAdapter>(dataCache_)),
    registry_(std::make_shared<SeismicDatasetRegistry>()),
    gate_(std::make_shared<SeismicConcurrencyGate>(kMaxConcurrentTasks))
{
}

// ---- D6 性能与可靠性 -----------------------------------------------------------

SeismicTaskService::SeismicErrorCategory SeismicTaskService::SeismicErrorCategory::classify(
    const QString &error, bool glContextFailed)
{
  SeismicErrorCategory out;
  if (glContextFailed)
  {
    out.kind = Kind::GlUnavailable;
    out.userText = QStringLiteral("OpenGL 不可用（驱动/软渲染缺失）——三维视口已回退 2D 拼接视图");
    return out;
  }
  if (error.isEmpty())
  {
    out.kind = Kind::None;
    return out;
  }
  if (error.contains(QStringLiteral("不存在")) || error.contains(QStringLiteral("无法打开")) ||
      error.contains(QStringLiteral("No such file")) || error.contains(QStringLiteral("cannot open")))
  {
    out.kind = Kind::FileMissing;
    out.userText = QStringLiteral("地震文件缺失或不可读：%1").arg(error);
    return out;
  }
  if (error.contains(QStringLiteral("索引")) || error.contains(QStringLiteral("index")) ||
      error.contains(QStringLiteral("corrupt")) || error.contains(QStringLiteral("损坏")))
  {
    out.kind = Kind::IndexCorrupt;
    out.userText = QStringLiteral("索引损坏或不完整（将自动重建）：%1").arg(error);
    return out;
  }
  if (error.contains(QStringLiteral("内存")) || error.contains(QStringLiteral("memory")) ||
      error.contains(QStringLiteral("bad_alloc")))
  {
    out.kind = Kind::MemoryBudget;
    out.userText = QStringLiteral("内存预算超限——建议启用 .sf3p 分页通道（按页取数）");
    return out;
  }
  if (error.contains(QStringLiteral("取消")))
  {
    out.kind = Kind::Cancelled;
    out.userText = error;
    return out;
  }
  out.kind = Kind::Other;
  out.userText = error;
  return out;
}

qint64 SeismicTaskService::totalRamBytes()
{
#if defined(Q_OS_UNIX)
  const long pages = sysconf(_SC_PHYS_PAGES);
  const long pageSize = sysconf(_SC_PAGESIZE);
  if (pages > 0 && pageSize > 0)
    return qint64(pages) * pageSize;
  return 0;
#elif defined(Q_OS_WINDOWS)
  MEMORYSTATUSEX status{};
  status.dwLength = sizeof(status);
  if (GlobalMemoryStatusEx(&status))
    return qint64(status.ullTotalPhys);
  return 0;
#else
  return 0;
#endif
}

SeismicTaskService::SeismicMemoryReport SeismicTaskService::assessMemoryBudget(
    qint64 volumeBytes, qint64 totalRamOverride)
{
  SeismicMemoryReport report;
  report.volumeBytes = volumeBytes;
  report.totalRamBytes = totalRamOverride > 0 ? totalRamOverride : totalRamBytes();
  report.budgetBytes = report.totalRamBytes / 2;
  report.overBudget = report.totalRamBytes > 0 && volumeBytes > report.budgetBytes;
  if (report.overBudget)
    report.recommendation = QStringLiteral(
        "体 %1 GB 超过内存预算（RAM/2 ≈ %2 GB）——建议转码 .sf3p 分页工作区并启用分页通道")
        .arg(volumeBytes / 1073741824.0, 0, 'f', 1)
        .arg(report.budgetBytes / 1073741824.0, 0, 'f', 1);
  return report;
}

qint64 SeismicTaskService::estimatedMemoryBytes() const
{
  qint64 total = 0;
  // 数据缓存按预算上限估（LRU 上界）
  total += qint64(dataCache_.Budget());
  // 任意线缓存按实占
  for (const SectionCacheEntry &e : sectionCache_)
    if (e.image)
      total += qint64(e.image->values.size()) * 4 + qint64(e.image->rgba.size());
  // 数据集条目：每条 chunk 256MB + slice 64MB 缓存预算（引擎契约上限）
  QMutexLocker lock(&registry_->mutex);
  total += qint64(registry_->entries.size()) * (256 + 64) * 1024 * 1024;
  return total;
}

// D6.4 并发闸：≤4 个地震任务同时执行（信号量槽位；排队者阻塞在信号量上
// 不耗 CPU，获取后先查取消再干活——取消不悬挂）。闸以 shared_ptr 由 worker
// 携带：服务析构时在途 worker 安全退出（同 registry 析构竞态模式）。
PaleoTask *SeismicTaskService::startBounded(const QString &title,
                                            const std::function<QString(PaleoTask *)> &work,
                                            const QString &layerId, bool quiet)
{
  if (!taskService_)
    return nullptr; // 公开扩展面（头注文档化）：setTaskService 允许空，
                    // 其余 start* 入口都判空，此处不得裸解引用。
  const auto gate = gate_; // shared_ptr：析构安全
  const std::function<QString(PaleoTask *)> gated =
      [gate, work](PaleoTask *task) -> QString {
        gate->slotSemaphore.acquire();
        struct SemaphoreGuard {
          QSemaphore &sem;
          ~SemaphoreGuard() { sem.release(); }
        } guard{gate->slotSemaphore};

        return (task && task->cancelRequested()) ? QString() : (work ? work(task) : QString());
      };
  PaleoTask *task = taskService_->start(title, gated, layerId, quiet);
  if (!task)
    return nullptr; // 创建失败（taskAdded/tasksChanged 观察者销毁任务等）：不占在途计数
  gate->active.fetch_add(1);
  QObject::connect(task, &PaleoTask::finished, task, [gate]() {
    gate->active.fetch_sub(1);
  });
  return task;
}

QString makeUniqueTempPath(const QString &finalPath)
{
  const QFileInfo fi(finalPath);
  return QStringLiteral("%1/.%2.tmp.%3-%4")
      .arg(fi.absolutePath(), fi.fileName())
      .arg(QCoreApplication::applicationPid())
      .arg(QRandomGenerator::global()->generate64(), 16, 16, QChar('0'));
}

paleo::VoidResult publishStagedAttrFile(const QString &writePath, const QString &finalPath,
                                        PaleoTask *task, const std::atomic_bool &superseded)
{
  static std::mutex s_publishMutex;
  std::lock_guard<std::mutex> publishLock(s_publishMutex);
  if (task->cancelRequested() || superseded.load())
  {
    QFile::remove(writePath);
    return paleo::VoidResult::error(QStringLiteral("cancelled"), QString());
  }
  if (!paleoReplaceFile(writePath, finalPath))
  {
    QFile::remove(writePath);
    return paleo::VoidResult::error(QStringLiteral("publish_failed"),
                                    QStringLiteral("缓存产物落名失败：%1").arg(finalPath));
  }
  return paleo::VoidResult::ok({});
}

bool writeProvSidecar(const QString &provPath, const QString &paramHash,
                      const QString &attrId, const QString &scope)
{
  QJsonObject o{{QStringLiteral("paramHash"), paramHash},
                {QStringLiteral("attrId"), attrId},
                {QStringLiteral("scope"), scope}};
  const QString partial = makeUniqueTempPath(provPath);
  QFile f(partial);
  if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
    return false;
  const QByteArray provBytes = QJsonDocument(o).toJson(QJsonDocument::Compact);
  if (f.write(provBytes) != provBytes.size() || !f.flush())
  {
    f.close();
    f.remove();
    return false;
  }
  f.close();
  if (!paleoReplaceFile(partial, provPath))
  {
    f.remove();
    return false;
  }
  return true;
}

QString readProvSidecarHash(const QString &provPath)
{
  QFile f(provPath);
  if (!f.open(QIODevice::ReadOnly) || f.size() > 16LL * 1024 * 1024)
    return QString();
  const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
  return o.value(QStringLiteral("paramHash")).toString();
}

} // namespace seismic
