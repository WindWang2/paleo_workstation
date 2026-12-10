// 层：数据
#include "cachebudget.h"
#include "largeallocationaudit.h"

#include <QSettings>

#include <algorithm>

static_assert(CacheBudgetManager::kLargeAllocThreshold == paleo::io::kLargeAllocationThreshold);

CacheBudgetManager *CacheBudgetManager::instance()
{
  // 泄漏式单例：见头注（析构序）。
  static CacheBudgetManager *inst = new CacheBudgetManager();
  return inst;
}

void CacheBudgetManager::registerCache(EvictableCache *cache)
{
  if (!cache)
    return;
  QMutexLocker lock(&m_mutex);
  if (!m_caches.contains(cache))
    m_caches.append(cache);
}

void CacheBudgetManager::unregisterCache(EvictableCache *cache)
{
  if (!cache)
    return;
  QMutexLocker lock(&m_mutex);
  while (cache->activeEvictionRefs() > 0)
  {
    m_evictionZeroCond.wait(&m_mutex);
  }
  const int i = m_caches.indexOf(cache);
  if (i >= 0)
    m_caches.remove(i);
}

void CacheBudgetManager::setBudgetBytes(qint64 bytes)
{
  {
    QMutexLocker lock(&m_mutex);
    m_budgetBytes = qMax<qint64>(1, bytes);
  }
  // #400：enforce() 内部自己加锁——「手工 unlock 再重获 + 读出即弃」的
  // 反模式删掉，不给后续编辑留锁序陷阱。
  enforce();
}

qint64 CacheBudgetManager::usedBytes() const
{
  qint64 total = 0;
  QMutexLocker lock(&m_mutex);
  for (const EvictableCache *c : m_caches)
    total += c->bytes();
  return total;
}

int CacheBudgetManager::usedPercent() const
{
  QMutexLocker lock(&m_mutex);
  if (m_budgetBytes <= 0)
    return 0;
  qint64 total = 0;
  for (const EvictableCache *c : m_caches)
    total += c->bytes();
  return static_cast<int>(total * 100 / m_budgetBytes);
}

void CacheBudgetManager::loadFromSettings()
{
  QSettings settings(QStringLiteral("paleo"), QStringLiteral("paleo"));
  const qint64 mib = settings.value(QStringLiteral("cache/budgetMiB"),
                                    QVariant::fromValue<qlonglong>(kDefaultBudgetMiB))
                         .toLongLong();
  if (mib >= 1)
    setBudgetBytes(mib * 1024 * 1024);
}

qint64 CacheBudgetManager::enforce()
{
  qint64 budget = 0;
  QVector<EvictableCache *> snapshot;
  {
    QMutexLocker lock(&m_mutex);
    budget = m_budgetBytes;
    snapshot = m_caches;
    for (EvictableCache *c : snapshot)
      c->addEvictionRef();
  }

  // RAII Guard to ensure eviction refs are always decremented and waiters woken
  struct EvictionRefScope
  {
    QMutex &mutex;
    QWaitCondition &cond;
    const QVector<EvictableCache *> &caches;
    bool released = false;

    void release()
    {
      if (!released)
      {
        QMutexLocker lock(&mutex);
        for (EvictableCache *c : caches)
          c->releaseEvictionRef();
        cond.wakeAll();
        released = true;
      }
    }

    ~EvictionRefScope()
    {
      release();
    }
  } evictionScope{m_mutex, m_evictionZeroCond, snapshot};

  qint64 used = 0;
  for (const EvictableCache *c : snapshot)
    used += c->bytes();
  if (used <= budget)
  {
    evictionScope.release();
    QMutexLocker lock(&m_mutex);
    m_lastNotifiedTier = 0;
    return 0;
  }

  // D6.3：目标压到 90% 预算；「最远未用」的缓存先收缩。
  const qint64 target = budget - (budget / 10);
  qint64 need = used - target;
  qint64 freed = 0;
  std::sort(snapshot.begin(), snapshot.end(),
            [](const EvictableCache *a, const EvictableCache *b) {
              return a->lastAccessMs() < b->lastAccessMs();
            });
  for (EvictableCache *c : snapshot)
  {
    if (need <= 0)
      break;
    const qint64 cacheBytes = c->bytes();
    if (cacheBytes <= 0)
      continue;
    // 从该缓存最多拿 need 字节（LRU 端逐出，pinned 不动）。
    const qint64 got = c->evictLRUEntries(qMax<qint64>(0, cacheBytes - need));
    freed += got;
    need -= got;
  }
  evictionScope.release();
  notifyPressure();
  return freed;
}

quint64 CacheBudgetManager::addPressureHandler(PressureHandler handler)
{
  QMutexLocker lock(&m_mutex);
  const quint64 id = m_nextHandlerId++;
  m_handlers.insert(id, std::move(handler));
  return id;
}

void CacheBudgetManager::removePressureHandler(quint64 id)
{
  QMutexLocker lock(&m_mutex);
  m_handlers.remove(id);
}

void CacheBudgetManager::notifyPressure()
{
  const int pct = usedPercent();
  const int tier = pct >= 90 ? 2 : (pct >= 75 ? 1 : 0);
  QVector<PressureHandler> toCall;
  {
    QMutexLocker lock(&m_mutex);
    if (tier <= m_lastNotifiedTier)
      return; // 未跨档不重复广播（同档内再超限由 enforce 的逐出兜底）
    m_lastNotifiedTier = tier;
    toCall = m_handlers.values();
  }
  for (const PressureHandler &h : toCall)
    h(pct);
}

QVector<CacheBudgetManager::NamedStats> CacheBudgetManager::allStats() const
{
  QVector<NamedStats> out;
  QMutexLocker lock(&m_mutex);
  for (const EvictableCache *c : m_caches)
    out.append({c->cacheId(), c->stats(), c->bytes(), c->capacity()});
  return out;
}

void CacheBudgetManager::noteLargeAllocation(const QString &where, qint64 bytes)
{
  paleo::io::noteLargeAllocation(where, bytes);
}

QVector<CacheBudgetManager::LargeAlloc> CacheBudgetManager::largeAllocations(int maxCount) const
{
  const auto entries = paleo::io::largeAllocations(maxCount);
  QVector<LargeAlloc> out;
  out.reserve(entries.size());
  for (const auto &entry : entries)
  {
    LargeAlloc copy;
    copy.where = entry.where;
    copy.bytes = entry.bytes;
    copy.whenMs = entry.whenMs;
    out.append(copy);
  }
  return out;
}

void CacheBudgetManager::clearLargeAllocations()
{
  paleo::io::clearLargeAllocations();
}
